#include "Editor/App/EditorApp.h"
#include "Editor/ImGuiBackend/ImGuiBackend.h"
#include "Editor/Tools/CodeCompletion.h"
#include "Editor/Content/AssetTypes.h"
#include "Editor/Content/ScriptTemplates.h"
#include "Platform/InputMap.h"
#include "Renderer/ShaderLibrary.h"
#include <chrono>
#include "Editor/Tools/NativeFileDialog.h"
#include "Editor/Content/EntityTemplates.h"
#include "Editor/UI/EditorAnim.h"
#include "Editor/UI/EditorTheme.h"
#include "Editor/UI/CodeTheme.h"
#include "Scene/Scene.h"
#include "Runtime/SceneManager.h"
#include "Scene/SceneSerializer.h"
#include "Scene/Hierarchy.h"
#include "Scene/Components/Components.h"
#include "Renderer/Renderer2D.h"
#include "SceneRender/DebugDraw.h"
#include "Renderer/Font.h"
#include "Platform/Input.h"
#include "Core/Log.h"
#include "Runtime/RuntimeScene.h"
#include "Audio/AudioEngine.h"
#include "Scene/ProjectSettings.h"
#include "Scene/GameData.h"
#include "SceneRender/SceneRenderer.h"
#include "Scene/Import/TiledImporter.h"
#include "Assets/AssetManager.h"
#include "Platform/PlatformPaths.h"
#include "Core/FileUtil.h"
#include "Core/Localization.h"
#include "Platform/Process.h"
#include "Systems/ParticleSystem.h"
#include "Systems/UISystem.h"
#include "Editor/UI/EditorWidgets.h"
#include "Gameplay/ScriptModule.h"
#include "Editor/Tools/ScriptBuilder.h"
#include "Gameplay/ScriptRegistry.h"
#include "Editor/Tools/GameExporter.h"
#include "nlohmann/json.hpp"
#include <imgui.h>
#include <imgui_internal.h>   // DockBuilder API
#include <imgui_impl_sdl2.h>
#include <SDL2/SDL.h>
#include "RHI/GraphicsDevice.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cstring>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <system_error>
#include <unordered_map>
#include <fstream>
#include <limits>
#include <iterator>
#include <utility>
#include <vector>
#include "Editor/App/EditorAppInternal.h"
#include "Editor/Viewport/Picking.h"

// ════════════════════════════════════════════════════════════════════════════
//  EditorApp — Oynatma: Oynat/Durdur, script hot reload, ayrı pencerede oyna, stres testi.
//  (Faz B10c: EditorApp.cpp alanlarına bölündü; sınıf Editor/App/EditorApp.h.)
// ════════════════════════════════════════════════════════════════════════════
using namespace EditorAppInternal;
using namespace Picking;

// ════════════════════════════════════════════════════════════════════════════
//  Play / Stop
// ════════════════════════════════════════════════════════════════════════════
// ════════════════════════════════════════════════════════════════════════════
//  Script hot reload — derlenen modülü çalışırken yükle
//  Modülün kodu (script sınıfları, fabrika fonksiyonları, zamanlayıcı ve olay
//  geri çağrıları) kapanmadan önce hiçbir yerde kalmamalı: oynanıyorsa oyun
//  durdurulur, düzenleme sahnesindeki bağlar bırakılır; yeni modül
//  yüklendikten sonra script'ler adlarıyla yeniden bağlanır ve oyun
//  yeniden başlatılır.
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::unloadScripts() {
    if (!ScriptModule::loaded()) return;
    if (m_playing) stopPlay();
    SceneManager::processPending();
    if (m_editScene) ScriptRegistry::releaseBindings(m_editScene->getRegistry());
    ScriptModule::unload();
}

void EditorApp::switchScriptProject(const std::string& root) {
    if (!m_hotReload.enabled()) return;
    // Süren derleme önce biter: bitiş geri çağrısı modülü yükler, bu yüzden
    // bırakmadan ÖNCE beklenir (yoksa eski projenin kodu yeni projede kalırdı).
    m_hotReload.wait();
    unloadScripts();
    // Kısıtlı mod (C2.12): proje izlenmez, derlenmez, hazır modülü de yüklenmez;
    // kod editörünün sözdizimi denetimi de derleyiciyi çalıştırdığı için kapalı.
    const bool run = !root.empty() && !m_restricted;
    m_hotReload.setProject(run ? std::filesystem::path(root) : std::filesystem::path{});
    if (!root.empty() && m_restricted)
        LOG_INFO("Kısıtlı mod: projenin script'leri derlenmiyor ve yüklenmiyor (" << root << ")");
    // Kod editörü: yazarken denetim bu projenin derleme ayarlarıyla.
    if (!run) {
        m_code.setSyntaxChecker({});
    } else {
        m_code.setSyntaxChecker([projectRoot = std::filesystem::path(root)](
                                    const std::string& path, const std::string& text,
                                    std::vector<CodeDiagnostic>& out) {
            const std::filesystem::path file = std::filesystem::u8path(path);
            if (!FileUtil::isInside(file, projectRoot)) return false;   // başka projenin dosyası
            const ScriptBuilder::CheckResult result = ScriptBuilder::checkSyntax(projectRoot, file, text);
            if (!result.ran) return false;
            out = diagnosticsForFile(result.diagnostics, file);
            return true;
        });
    }
    if (!run) return;
    // Güncel modül varsa beklemeden yüklenir; arka plandaki derleme yine doğrular.
    ScriptBuilder::Request request;
    request.projectRoot = root;
    if (ScriptBuilder::upToDate(request)) {
        reloadScripts(/*announce=*/false);
        return;
    }
    // Derleyici yok ama hazır derlenmiş modül var (şablonla gelen): yüklenir;
    // script'leri değiştirmek için derleyici gerekir.
    ScriptBuilder::Toolchain toolchain;
    std::string error;
    std::error_code ec;
    if (!ScriptBuilder::findToolchain(toolchain, error) &&
        ScriptBuilder::moduleCompatible(m_hotReload.moduleFile())) {
        reloadScripts(/*announce=*/false);
        m_status = "Script'ler hazır derlenmiş haliyle yüklendi. Değiştirmek için derleyici "
                   "gerekir (durum çubuğundaki DERLEYİCİ YOK).";
    }
}

void EditorApp::installScriptCompiler() {
    m_openInstallCompilerPopup = true;   // önce ne kurulacağı söylenir
}

void EditorApp::drawInstallCompilerPopup() {
    const char* kTitle = "Script derleyicisi kurulsun mu?";
    if (m_openInstallCompilerPopup) { ImGui::OpenPopup(kTitle); m_openInstallCompilerPopup = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.f);
    ImGui::TextUnformatted("Oyun script'leri (C++) bir derleyiciyle derlenir. Bu bilgisayarda henüz yok.");
    ImGui::Spacing();
#if defined(_WIN32)
    ImGui::TextUnformatted("Kurulacak: Microsoft Visual Studio Build Tools 2022 (yalnız C++ derleyicisi).");
    ImGui::TextDisabled("İndirme yaklaşık 2-6 GB. Windows yönetici izni ister; kurulum kendi "
                        "penceresinde ilerler. Bitince editörü yeniden açmanız gerekmez.");
#elif defined(__APPLE__)
    ImGui::TextUnformatted("Kurulacak: Apple Xcode Komut Satırı Araçları (Xcode'un tamamı değil).");
    ImGui::TextDisabled("İndirme yaklaşık 1-2 GB. Apple'ın kurulum penceresi açılır; onay "
                        "verince kurulum orada ilerler.");
#else
    ImGui::TextUnformatted("Dağıtımınızın paket yöneticisiyle clang ya da g++ kurun.");
#endif
    ImGui::TextDisabled("Script'ler kurulum bitince kendiliğinden derlenir.");
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    if (ImGui::Button("Kurulumu başlat", ImVec2(150, 0))) {
        startScriptCompilerInstall();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Vazgeç", ImVec2(100, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void EditorApp::startScriptCompilerInstall() {
    ScriptBuilder::requestToolchainInstall();
#if defined(_WIN32)
    m_status = "Visual Studio Build Tools (C++) kurulumu başlatıldı; indirme birkaç GB "
               "sürebilir. Kurulum bitince script'ler kendiliğinden derlenir.";
#else
    m_status = "Xcode Komut Satırı Araçları kurulumu açıldı. Kurulum bitince script'ler "
               "kendiliğinden derlenir.";
#endif
    LOG_INFO(m_status);
}

void EditorApp::reloadScripts(bool announce) {
    const bool wasPlaying = m_playing;
    if (wasPlaying) stopPlay();
    // Durdur, oyun sahnelerini bir sonraki karede siler; modül kapanmadan ÖNCE
    // silinmeleri gerekir (script örnekleri ve fabrikaları modülün kodudur).
    // onUpdate sahne güncellemesinin dışında çalıştığı için burada güvenlidir.
    SceneManager::processPending();
    if (m_editScene) ScriptRegistry::releaseBindings(m_editScene->getRegistry());
    ScriptModule::unload();

    std::string error;
    ScriptModule::setModulePath(m_hotReload.moduleFile());
    if (!ScriptModule::load(error)) {
        m_status = "Script modülü yüklenemedi: " + error;
        LOG_ERROR(m_status);
        return;
    }
    if (m_editScene) {
        auto& reg = m_editScene->getRegistry();
        std::vector<std::pair<entt::entity, std::string>> bound;
        reg.view<NativeScriptComponent>().each([&](entt::entity e, NativeScriptComponent& ns) {
            if (!ns.scriptName.empty()) bound.emplace_back(e, ns.scriptName);
        });
        for (const auto& [e, name] : bound) ScriptRegistry::bindTo(reg, e, name);
    }
    ScriptRegistry::logRegistered();
    if (wasPlaying) startPlay();
    if (!announce) return;
    char secs[32];
    std::snprintf(secs, sizeof(secs), "%.1f", m_hotReload.lastBuildSeconds());
    m_status = std::string("Script'ler güncellendi (") + secs + " sn)" +
               (wasPlaying ? " — oyun yeni kodla yeniden başladı" : "");
}

void EditorApp::startPlay() {
    m_paused = false; m_stepOnce = false;
    if (m_playing || !m_editScene || refuseRestricted("Oynat")) return;
    m_animation.endPreview(m_editScene.get());   // oyun önizlemesiz sahneyle başlar
    namespace fs = std::filesystem;
    // Düzenlenen sahne (kaydedilmemiş değişiklikler dahil) gizli bir klasöre
    // AYNI dosya adıyla yazılır ve oyundaki gibi RuntimeScene olarak açılır.
    // Klasör Durdur'a kadar yaşar: script'in reloadScene'i düzenlenen hali
    // yeniden yükler. Diğer sahnelere geçişler (loadScene) diskteki dosyalardır.
    std::error_code ec;
    const fs::path playDir = fs::path(m_projectRoot) / kPlayTempDir;
    fs::create_directories(playDir, ec);
    std::string fileName = fs::path(m_scenePath).filename().string();
    if (fileName.empty()) fileName = "Sahne.json";
    const fs::path playFile = playDir / fileName;
    if (!SceneSerializer::serialize(*m_editScene, playFile.string())) {
        m_status = "Oynatılamadı: sahne yazılamadı";
        return;
    }

    // Dışarıda (çizim programında) değişen resimler oyunda güncel görünsün.
    if (const int changed = AssetManager::reloadChanged())
        LOG_INFO("Değişen " << changed << " doku yeniden yüklendi.");
    RuntimeScene::setMusicEnabled(m_playMusic);
    // Her Oynat taze bir oyun oturumudur (sahne kurulmadan önce: tohum, girdi,
    // boş GameData). Oyun kayıtları editörde projenin içinde kalır.
    GameSession::Options session;
    session.saveDirectory = std::filesystem::path(m_projectRoot) / ".myengine" / "saves";
    m_playSession = std::make_unique<GameSession>(session);
    auto scene = std::make_shared<RuntimeScene>(playFile.string());
    if (!scene->isLoaded()) {
        m_playSession.reset();
        fs::remove_all(playDir, ec);
        m_status = "Oynatılamadı: sahne kurulamadı (Konsol'a bakın)";
        return;
    }
    SceneManager::pushScene(scene);
    m_playing = true;
    m_selected = entt::null;
    m_status = "Oynanıyor";
    LOG_INFO("Editor: PLAY");
}

void EditorApp::onQuitRequested() {
    // Oyunun "Çıkış" düğmesi editörü kapatmaz: oynatma durur, sahne düzenlemeye döner.
    if (m_playing) {
        stopPlay();
        m_status = "Oyun çıkış istedi: oynatma durduruldu";
    }
}

// Pencere odakta değilken (kullanıcı başka programda) düzenleme ekranı saniyede
// ~10 kez çizilir (Godot'nun odak dışı düşük işlemci kipi gibi). Fare ya da
// klavye olayı beklemeyi hemen bitirir. Oynatma, ayrı penceredeki oyunun canlı
// bağlantısı ve otomasyon (ekran görüntüsü) tam hızda sürer.
int EditorApp::idleWaitMs() {
    static const bool automation = std::getenv("MYENGINE_SCREENSHOT") || std::getenv("MYENGINE_EDITOR_SWEEP");
    if (automation || m_playing || m_debugClient.connected() || getWindow().hasInputFocus()) return 0;
    return 100;
}

void EditorApp::stopPlay() {
    m_paused = false; m_stepOnce = false; m_scenePaused = false;
    if (!m_playing) return;
    // Oturum biter: oyunun sahneleri hemen kapanır (bir kare daha güncellenmez),
    // sesler susar; GameData, girdi, fare, dil, ses düzeyi ve tohum geri gelir.
    m_playSession.reset();
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::path(m_projectRoot) / kPlayTempDir, ec);
    m_playing = false;
    m_selected = entt::null;
    m_status = "Düzenleme";
    LOG_INFO("Editor: STOP");
}

// ════════════════════════════════════════════════════════════════════════════
//  v3 — Stres testi (performans gösterimi)
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::spawnStressTest(int count) {
    if (!m_editScene) return;
    if (m_playing) {
        m_status = "Stres testi için önce Play modunu durdurun.";
        return;
    }

    // Her çalıştırma bağımsız bir ölçüm üretir. Önceki test sprite'larını
    // sessizce değiştir; 2.500 ardından 10.000 seçildiğinde toplam 12.500
    // nesne ölçülmesi FPS sonucunu yanıltmasın.
    auto& registry = m_editScene->getRegistry();
    std::vector<entt::entity> previous;
    registry.view<TagComponent>().each(
        [&](entt::entity entity, const TagComponent& tag) {
            if (tag.name == "__stress") previous.push_back(entity);
        });
    for (entt::entity entity : previous)
        m_editScene->destroyEntity(Entity(entity, m_editScene.get()));

    static const glm::vec4 palette[6] = {
        { 0.95f, 0.45f, 0.40f, 1.f }, { 0.98f, 0.75f, 0.30f, 1.f },
        { 0.45f, 0.85f, 0.50f, 1.f }, { 0.35f, 0.70f, 0.95f, 1.f },
        { 0.70f, 0.55f, 0.95f, 1.f }, { 0.95f, 0.55f, 0.80f, 1.f },
    };
    int side = (int)std::ceil(std::sqrt((double)count));
    const float spacing = 56.f;
    const float off = side * spacing * 0.5f;

    for (int i = 0; i < count; i++) {
        Entity e = m_editScene->createEntity("__stress");
        auto& t = e.getComponent<TransformComponent>();
        t.position = { (i % side) * spacing - off,
                       (i / side) * spacing - off, 0.f };
        auto& sp = e.addComponent<SpriteComponent>();
        sp.textureID = Renderer2D::getWhiteTextureID();
        sp.size  = { 40.f, 40.f };
        sp.color = palette[i % 6];
        sp.layer = 1;
    }
    pushHistory(/*force=*/true);
    m_status = std::to_string(count) +
        " sprite üretildi — Profiler'a ve Culled sayacına bak, sonra zoom out yap";
    LOG_INFO("Stres testi: " << count << " sprite. Kamerayı gezdirerek culling'i izleyin.");
}

void EditorApp::clearStressTest() {
    if (!m_editScene || m_playing) return;
    auto& reg = m_editScene->getRegistry();
    std::vector<entt::entity> victims;
    reg.view<TagComponent>().each([&](entt::entity e, const TagComponent& tag) {
        if (tag.name == "__stress") victims.push_back(e);
    });
    for (auto e : victims)
        m_editScene->destroyEntity(Entity(e, m_editScene.get()));
    if (victims.empty()) {
        m_status = "Temizlenecek stres sprite'ı yok.";
        return;
    }
    pushHistory(/*force=*/true);
    m_status = std::to_string(victims.size()) + " stres sprite'ı silindi";
}
