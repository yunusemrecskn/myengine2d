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
//  EditorApp — Sahne belgesi: düzenleme eylemleri (geri al, çoğalt, sil, kaydet, otomatik
//  kayıt, kurtarma) ve sahne yönetimi (aç, yeni, farklı kaydet, ayarlar).
//  (Faz B10c: EditorApp.cpp alanlarına bölündü; sınıf Editor/App/EditorApp.h.)
// ════════════════════════════════════════════════════════════════════════════
using namespace EditorAppInternal;
using namespace Picking;

// ════════════════════════════════════════════════════════════════════════════
//  v3 — Düzenleme eylemleri
// ════════════════════════════════════════════════════════════════════════════
bool EditorApp::pushHistory(bool force) {
    if (m_playing || !m_editScene) return false;
    if (!force) {
        // Stres testi gibi devasa sahnelerde her etkileşimde MB'larca JSON
        // dump'lamak hissedilir takılma yaratır — otomatik kayıt askıya alınır.
        int ents = (int)m_editScene->getRegistry().view<TagComponent>().size();
        if (ents > 5000) {
            m_status = "Geçmiş askıda (>5000 entity — stres modu)";
            // Değişiklik karşılaştırılamaz ama kaybolmamalı: kapanışta soru
            // çıksın ve otomatik kayıt çalışsın.
            markDirty(true);
            return false;
        }
    }
    // Önizlemenin geçici değerleri geçmişe girmesin.
    AnimationPanel::Suspend noPreview(m_animation, m_editScene.get());
    if (m_history.push(*m_editScene)) { markDirty(!m_history.atSaved()); return true; }
    return false;
}

void EditorApp::doUndo() {
    if (m_playing) return;
    m_animation.endPreview(m_editScene.get());
    if (m_history.undo(m_editScene)) {
        m_animation.reset();
        m_selected = entt::null;      // handle'lar yeniden kuruldu
        markDirty(!m_history.atSaved());   // kaydedilmiş hale dönüldüyse temiz
        m_status = "Geri alındı";
    }
}

void EditorApp::doRedo() {
    if (m_playing) return;
    m_animation.endPreview(m_editScene.get());
    if (m_history.redo(m_editScene)) {
        m_animation.reset();
        m_selected = entt::null;
        markDirty(!m_history.atSaved());
        m_status = "Yinelendi";
    }
}

void EditorApp::jumpHistory(int step) {
    if (m_playing || step < 0) return;
    m_animation.endPreview(m_editScene.get());
    if (m_history.jump(m_editScene, static_cast<std::size_t>(step))) {
        m_animation.reset();
        m_selected = entt::null;
        markDirty(!m_history.atSaved());
        m_status = "Geçmiş: " + m_history.step(m_history.currentStep()).label;
    }
}

void EditorApp::duplicateSelected() {
    if (m_playing || m_selected == entt::null || !m_editScene) return;
    auto& reg = m_editScene->getRegistry();
    m_selection.sync(m_selected, reg);
    // Çoklu seçimde her en üstteki nesne bir kez çoğaltılır; kopyalar seçili kalır.
    std::vector<entt::entity> copies;
    for (const entt::entity source : m_selection.roots(reg)) {
        const entt::entity h = SceneSerializer::duplicateEntity(*m_editScene, source);
        if (h == entt::null) continue;
        Hierarchy::makeNameUnique(reg, h);   // "Coin" → "Coin 2"
        copies.push_back(h);
    }
    if (copies.empty()) return;
    m_selected = copies.back();
    m_selection.set(m_selected, copies);
    pushHistory();
    m_status = copies.size() > 1 ? std::to_string(copies.size()) + " nesne çoğaltıldı" : "Çoğaltıldı";
}

void EditorApp::copySelected(bool cut) {
    if (m_playing || m_selected == entt::null || !m_editScene) return;
    auto& reg = m_editScene->getRegistry();
    m_selection.sync(m_selected, reg);
    const std::vector<entt::entity> roots = m_selection.roots(reg);
    const std::string text = SceneSerializer::copyEntities(*m_editScene, roots);
    if (text.empty()) return;
    ImGui::SetClipboardText(text.c_str());
    const std::string what = roots.size() > 1 ? std::to_string(roots.size()) + " nesne" : "Nesne";
    if (cut) {
        deleteSelected();
        m_status = what + " kesildi (Ctrl/⌘+V ile yapıştır)";
    } else {
        m_status = what + " kopyalandı";
    }
}

void EditorApp::pasteClipboard(const glm::vec2* at) {
    if (m_playing || !m_editScene) return;
    const char* text = ImGui::GetClipboardText();
    if (!text) return;
    auto& reg = m_editScene->getRegistry();
    // Seçili nesnenin kardeşi olarak (aynı ebeveyn), seçim yoksa kök.
    const entt::entity parent = m_selected != entt::null && reg.valid(m_selected) ? Hierarchy::parent(reg, m_selected)
                                                                                   : entt::null;
    const std::vector<entt::entity> pasted = SceneSerializer::pasteEntities(*m_editScene, text, parent);
    if (pasted.empty()) {
        m_status = "Yapıştırılamadı: " + SceneSerializer::lastError();
        return;
    }
    if (at && reg.all_of<TransformComponent>(pasted.front())) {   // sağ tık "buraya yapıştır"
        const glm::vec2 shift = *at - Hierarchy::world(reg, pasted.front()).position;
        for (const entt::entity e : pasted)
            if (reg.all_of<TransformComponent>(e))
                Hierarchy::setWorldPosition(reg, e, Hierarchy::world(reg, e).position + shift);
    }
    m_selected = pasted.back();
    m_selection.sync(m_selected, reg);
    m_selection.set(m_selected, pasted);
    pushHistory();
    m_status = pasted.size() > 1 ? std::to_string(pasted.size()) + " nesne yapıştırıldı" : "Yapıştırıldı";
}

void EditorApp::deleteSelected() {
    if (m_playing || m_selected == entt::null || !m_editScene) return;
    auto& reg = m_editScene->getRegistry();
    m_selection.sync(m_selected, reg);
    const std::vector<entt::entity> victims = m_selection.roots(reg);
    for (const entt::entity e : victims)
        if (reg.valid(e)) m_editScene->destroyEntity(Entity(e, m_editScene.get()));
    m_selection.clear(m_selected);
    pushHistory();
    m_status = victims.size() > 1 ? std::to_string(victims.size()) + " nesne silindi" : "Silindi";
}

void EditorApp::focusSelected() {
    if (m_selected == entt::null || !m_editScene) return;
    auto& reg = m_editScene->getRegistry();
    if (!reg.valid(m_selected)) return;
    if (reg.all_of<TransformComponent>(m_selected)) {
        m_camPos = Hierarchy::world(reg, m_selected).position;
        m_status = "Odaklandı";
    }
}

bool EditorApp::saveScene() {
    if (m_playing || !m_editScene) return false;
    AnimationPanel::Suspend noPreview(m_animation, m_editScene.get());   // önizlemesiz kaydet
    if (SceneSerializer::serialize(*m_editScene, m_scenePath)) {
        clearAutosave();
        m_history.markSaved(*m_editScene);
        markDirty(false);
        m_status = "Kaydedildi: " + m_scenePath;
        persistEditorPreferences();
        return true;
    }
    m_status = "KAYDEDİLEMEDİ: " + m_scenePath;
    return false;
}

void EditorApp::openScene(const std::string& path, bool force) {
    if (m_dirty && !force) {
        m_status = "Sahne açılmadı: önce değişiklikleri kaydedin.";
        return;
    }
    auto sc = std::make_shared<Scene>("Editor");
    if (SceneSerializer::deserialize(*sc, path)) {
        m_animation.reset();   // eski sahnenin önizlemesi sahneyle birlikte gider
        m_editScene = sc;
        m_selected  = entt::null;
        m_scenePath = path;
        m_history.reset(*m_editScene);
        // Kamerayı sahnenin kamerasına getir: açılan sahne boş görünmesin.
        const entt::entity cam = m_editScene->getPrimaryCamera();
        if (cam != entt::null) {
            const auto& t = m_editScene->getRegistry().get<TransformComponent>(cam);
            m_camPos = { t.position.x, t.position.y };
        }
        markDirty(false);
        const std::string rel = relativeToProject(path);
        m_status = rel.size() > 12 && rel.compare(rel.size() - 12, 12, ".prefab.json") == 0
            ? "Prefab düzenleniyor: " + rel + " — kaydedince bütün örnekler güncellenir"
            : "Açıldı: " + rel;
        persistEditorPreferences();
        checkAutosave();
    } else {
        m_status = "Açılamadı: " + relativeToProject(path) + " — " + SceneSerializer::lastError();
    }
}

void EditorApp::newScene(bool force) {
    if (m_playing) return;
    if (m_dirty && !force) {
        m_status = "Yeni sahne oluşturulmadı: önce değişiklikleri kaydedin.";
        return;
    }
    m_openNewScenePopup = true;
}

void EditorApp::loadBlankScene() {
    m_animation.reset();
    m_editScene = std::make_shared<Scene>("Editor");
    // Her sahnenin bir kamerası olmalı; yoksa Oynat'ta hiçbir şey görünmez.
    EntityTemplates::buildScene(*m_editScene, EntityTemplates::SceneKind::Empty);
    m_selected = entt::null;
    m_camPos = { 0.f, 0.f };
    m_scenePath = (std::filesystem::path(m_projectRoot) / "Sahne.json").string();
    m_history.reset(*m_editScene);
    markDirty(false);
}

bool EditorApp::createScene(const std::string& name, int templateKind) {
    namespace fs = std::filesystem;
    if (m_playing || name.empty()) return false;
    const fs::path target = fs::path(m_projectRoot) / (name + ".json");
    std::error_code ec;
    if (fs::exists(target, ec)) return false;

    Scene scene("Editor");
    EntityTemplates::buildScene(scene, static_cast<EntityTemplates::SceneKind>(templateKind));
    if (!SceneSerializer::serialize(scene, target.string())) {
        m_status = "Sahne oluşturulamadı: " + target.filename().string();
        return false;
    }
    m_sceneListDirty = true;
    openSceneTab(target.string());

    // Projenin ilk sahnesi oyunun da başlangıç sahnesi olur.
    const std::string rel = relativeToProject(target.string());
    if (m_startScene.empty() && ProjectSettings::findSceneFiles(m_projectRoot).size() <= 1 &&
        ProjectSettings::setStartScene(target.string(), m_projectRoot))
        m_startScene = rel;
    m_status = "Yeni sahne: " + rel;
    return true;
}

void EditorApp::showSceneSettings() {
    // Seçim yokken Inspector sahnenin kendisini (yerçekimi, müzik,
    // başlangıç sahnesi) gösterir.
    m_selected = entt::null;
    m_focusRequest = "Inspector";
}

void EditorApp::drawNewScenePopup() {
    namespace fs = std::filesystem;
    using EntityTemplates::SceneKind;
    const char* kTitle = "Yeni Sahne";
    if (m_openNewScenePopup) {
        m_openNewScenePopup = false;
        std::error_code ec;
        std::string name = "YeniSahne";
        for (int n = 2; fs::exists(fs::path(m_projectRoot) / (name + ".json"), ec); ++n)
            name = "YeniSahne" + std::to_string(n);
        std::snprintf(m_newSceneName, sizeof(m_newSceneName), "%s", name.c_str());
        m_newSceneKind = 0;
        ImGui::OpenPopup(kTitle);
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(kTitle, nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
        return;

    const auto& pal = EditorTheme::pal();
    ImGui::TextDisabled("Bir başlangıç noktası seç; her şeyi sonra değiştirebilirsin.");
    ImGui::Spacing();

    // Şablon kartları (2 × 2). Çift tık doğrudan oluşturur.
    bool create = false;
    const ImVec2 card(272.f, 88.f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int i = 0; i < static_cast<int>(SceneKind::COUNT); ++i) {
        if (i % 2) ImGui::SameLine(0.f, 10.f);
        ImGui::PushID(i);
        const auto& info = EntityTemplates::sceneInfo(static_cast<SceneKind>(i));
        if (ImGui::InvisibleButton("##card", card)) m_newSceneKind = i;
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            m_newSceneKind = i;
            create = true;
        }
        const bool sel = m_newSceneKind == i;
        const bool hov = ImGui::IsItemHovered();
        const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
        const ImVec4 bg = sel ? EditorTheme::alpha(pal.accent, 0.14f) : (hov ? pal.bg2 : pal.bg1);
        dl->AddRectFilled(mn, mx, EditorTheme::U32(bg), 12.f);
        dl->AddRect(mn, mx, EditorTheme::U32(sel ? pal.accent : pal.border), 12.f, 0,
                    sel ? 2.f : 1.f);
        const ImVec2 ic(mn.x + 32.f, mn.y + 32.f);
        dl->AddCircleFilled(ic, 18.f, EditorTheme::U32(EditorTheme::alpha(pal.accent, sel ? 0.28f : 0.14f)));
        EditorUI::DrawIcon(dl, info.icon, ic, 8.f, EditorTheme::U32(pal.accent), 1.8f);
        dl->AddText(ImVec2(mn.x + 62.f, mn.y + 16.f), EditorTheme::U32(pal.text), info.title);
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(mn.x + 62.f, mn.y + 38.f),
                    EditorTheme::U32(pal.textDim), info.description, nullptr, card.x - 74.f);
        ImGui::PopID();
    }

    ImGui::Spacing();
    ImGui::Spacing();
    ImGui::TextUnformatted("Sahne adı");
    ImGui::SetNextItemWidth(card.x * 2.f + 10.f);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputText("##new_scene_name", m_newSceneName, sizeof(m_newSceneName),
                                        ImGuiInputTextFlags_EnterReturnsTrue);
    const std::string name = m_newSceneName;
    const bool validName = !name.empty() &&
        name.find_first_of("/\\\\:*?\"<>|") == std::string::npos && name[0] != '.';
    const fs::path target = fs::path(m_projectRoot) / (name + ".json");
    std::error_code ec;
    const bool exists = validName && fs::exists(target, ec);
    if (!validName)
        ImGui::TextColored(ImVec4(0.96f, 0.42f, 0.38f, 1.f), "Geçerli bir ad yazın.");
    else if (exists)
        ImGui::TextColored(ImVec4(0.98f, 0.80f, 0.30f, 1.f), "Bu adla bir sahne zaten var.");
    else
        ImGui::TextDisabled("Konum: %s", relativeToProject(target.string()).c_str());
    ImGui::Spacing();

    // Düğmeler sağa yaslı: İptal · Oluştur
    const float bw = 110.f;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + card.x * 2.f + 10.f - bw * 2.f - 8.f);
    if (ImGui::Button("İptal", ImVec2(bw, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
        ImGui::CloseCurrentPopup();
    ImGui::SameLine(0.f, 8.f);
    const bool canCreate = validName && !exists;
    if (!canCreate) ImGui::BeginDisabled();
    ImGui::PushStyleColor(ImGuiCol_Button, pal.accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accentHi);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal.accentLo);
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::onAccent());
    if (ImGui::Button("Oluştur", ImVec2(bw, 0))) create = true;
    ImGui::PopStyleColor(4);
    if (!canCreate) ImGui::EndDisabled();

    if ((create || enter) && canCreate && createScene(name, m_newSceneKind))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// ════════════════════════════════════════════════════════════════════════════
//  Sahne yönetimi — liste, geçiş onayı, farklı kaydet, sahne ayarları
// ════════════════════════════════════════════════════════════════════════════
std::string EditorApp::relativeToProject(const std::string& path) const {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root = fs::weakly_canonical(m_projectRoot, ec);
    const fs::path full = fs::weakly_canonical(path, ec);
    const fs::path rel = full.lexically_relative(root);
    if (!rel.empty() && *rel.begin() != "..") return rel.generic_string();
    return path;
}

void EditorApp::refreshSceneList() {
    m_sceneList = ProjectSettings::findSceneFiles(m_projectRoot);
    m_startScene = ProjectSettings::startScene(m_projectRoot);
    m_sceneListDirty = false;
}

void EditorApp::requestOpenScene(const std::string& path) {
    if (m_playing) {
        m_status = "Oynarken sahne değiştirilemez; önce Durdur'a basın.";
        return;
    }
    openSceneTab(path);   // sahne sekmeleri (C2.3): açık olanı kapatmaz
}

void EditorApp::openPrefab(const std::string& source) {
    namespace fs = std::filesystem;
    const fs::path p(source);
    const fs::path full = p.is_absolute() ? p : fs::path(m_projectRoot) / p;
    std::error_code ec;
    if (!fs::exists(full, ec)) {
        m_status = "Prefab bulunamadı: " + source;
        return;
    }
    requestOpenScene(full.string());
}

void EditorApp::requestNewScene() {
    if (m_playing) return;
    newScene(/*force=*/true);   // yeni sahne kendi sekmesinde açılır
}

void EditorApp::drawSceneSwitchPopup() {
    const char* kTitle = "Sahne değiştirilsin mi?";
    if (m_openSceneSwitchPopup) { ImGui::OpenPopup(kTitle); m_openSceneSwitchPopup = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    if (!m_pendingProjectRoot.empty() && anySceneDirty() && !m_dirty)
        ImGui::TextUnformatted("Açık sekmelerde kaydedilmemiş değişiklikler var.");
    else
        ImGui::Text("\"%s\" sahnesinde kaydedilmemiş değişiklikler var.",
                    std::filesystem::path(m_scenePath).filename().string().c_str());
    if (!m_pendingProjectRoot.empty())
        ImGui::TextDisabled("\"%s\" projesi açılmadan önce ne yapılsın?",
                            std::filesystem::path(m_pendingProjectRoot).filename().u8string().c_str());
    else
        ImGui::TextDisabled(m_pendingNewScene
            ? "Yeni sahneye geçmeden önce ne yapılsın?"
            : "\"%s\" açılmadan önce ne yapılsın?",
            relativeToProject(m_pendingScenePath).c_str());
    ImGui::Spacing();

    auto proceed = [this] {
        if (!m_pendingProjectRoot.empty()) {
            const std::string root = std::exchange(m_pendingProjectRoot, std::string{});
            m_forceProjectSwitch = true;
            m_assets.setRoot(root);
            m_forceProjectSwitch = false;
            persistEditorPreferences();
        } else if (m_pendingNewScene) {
            newScene(/*force=*/true);
        } else {
            openScene(m_pendingScenePath, /*force=*/true);
        }
        m_pendingScenePath.clear();
        m_pendingNewScene = false;
    };
    if (ImGui::Button("Kaydet ve geç", ImVec2(130, 0))) {
        if (!m_pendingProjectRoot.empty() ? saveAllScenes() : (saveScene(), !m_dirty)) {
            proceed();
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Kaydetmeden geç", ImVec2(140, 0))) {
        proceed();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("İptal", ImVec2(90, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        m_pendingScenePath.clear();
        m_pendingNewScene = false;
        m_pendingProjectRoot.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void EditorApp::drawSaveAsPopup() {
    namespace fs = std::filesystem;
    const char* kTitle = "Sahneyi Farklı Kaydet";
    if (m_openSaveAsPopup) {
        const std::string stem = fs::path(m_scenePath).stem().string();
        std::snprintf(m_saveAsName, sizeof(m_saveAsName), "%s", stem.c_str());
        ImGui::OpenPopup(kTitle);
        m_openSaveAsPopup = false;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    // Sahne, açık sahnenin klasörüne kaydedilir (yoksa proje köküne).
    fs::path dir = fs::path(m_scenePath).parent_path();
    if (dir.empty()) dir = m_projectRoot;
    std::string name = m_saveAsName;
    const bool validName = !name.empty() &&
        name.find_first_of("/\\\\:*?\"<>|") == std::string::npos && name[0] != '.';
    const fs::path target = dir / (name + ".json");
    std::error_code ec;
    const bool exists = validName && fs::exists(target, ec);

    ImGui::TextUnformatted("Sahne adı");
    ImGui::SetNextItemWidth(280.f);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputText("##scene_name", m_saveAsName, sizeof(m_saveAsName),
                                        ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::TextDisabled("Konum: %s", relativeToProject(target.string()).c_str());
    if (!validName) ImGui::TextColored(ImVec4(0.96f, 0.42f, 0.38f, 1.f), "Geçerli bir ad yazın.");
    else if (exists) ImGui::TextColored(ImVec4(0.98f, 0.80f, 0.30f, 1.f),
                                        "Bu adla bir sahne var; üzerine yazılacak.");
    ImGui::Spacing();

    if (!validName) ImGui::BeginDisabled();
    if (ImGui::Button("Kaydet", ImVec2(110, 0)) || (enter && validName)) {
        // Eski adın kurtarma kopyası kalmasın: o sahne açılınca bu oturumun
        // değişikliklerini "kurtarma" diye önerirdi.
        const std::string previous = m_scenePath;
        m_scenePath = target.string();
        if (!saveScene()) {
            // Yazılamadı (izin, disk dolu): sekme eski dosyasına bağlı kalır;
            // yoksa sonraki Ctrl+S de hiç oluşmamış yeni yola yazmayı denerdi.
            const std::string failed = m_status;
            m_scenePath = previous;
            m_status = failed;
        } else if (previous != m_scenePath) {
            std::error_code rm;
            if (const auto old = autosavePath(previous); !old.empty()) std::filesystem::remove(old, rm);
        }
        m_sceneListDirty = true;
        ImGui::CloseCurrentPopup();
    }
    if (!validName) ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("İptal", ImVec2(90, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

bool EditorApp::applyCodeFont(int catalogIndex, float size) {
    const std::vector<EditorUI::CodeFontEntry>& catalog = EditorUI::CodeFontCatalog();
    if (catalogIndex < 0 ||
        catalogIndex >= static_cast<int>(catalog.size())) {
        // Font yoksa kod editörü arayüz fontuna düşer; punto yine geçerlidir.
        EditorUI::SetCodeFonts(nullptr, nullptr, size);
        m_code.setFontName({});
        return false;
    }

    const EditorUI::CodeFontEntry& entry = catalog[static_cast<std::size_t>(catalogIndex)];
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    ImFont* regular = loadCachedFont(atlas, entry.regularPath, entry.regularFace, size);
    if (!regular) {
        LOG_WARN("Kod fontu yüklenemedi: " << entry.regularPath);
        EditorUI::SetCodeFonts(nullptr, nullptr, size);
        m_code.setFontName({});
        return false;
    }
    ImFont* bold = entry.boldPath.empty()
                       ? nullptr
                       : loadCachedFont(atlas, entry.boldPath, entry.boldFace, size);
    EditorUI::SetCodeFonts(regular, bold, size);
    m_code.setFontName(entry.name);
    LOG_INFO("Kod fontu: " << entry.name
             << (bold ? " (+kalın)" : " (kalın yüz yok)"));
    return true;
}

void EditorApp::applyPendingCodeFont() {
    // Yazı tipi alanlarının önizlemeleri (seçici listesinde kendi biçimleriyle).
    for (const std::string& path : EditorUI::TakePendingPreviewFonts())
        EditorUI::SetPreviewFont(path, loadCachedFont(ImGui::GetIO().Fonts, path, 0, 18.f));
    if (m_pendingCodeFont < 0) return;
    const int index = m_pendingCodeFont;
    m_pendingCodeFont = -1;
    applyCodeFont(index, EditorUI::CodeFontSize());
    m_prefsDirty = true;
}
