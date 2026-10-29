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
//  EditorApp — Proje: açma/değiştirme, proje yöneticisi, çeviri tabloları.
//  (Faz B10c: EditorApp.cpp alanlarına bölündü; sınıf Editor/App/EditorApp.h.)
// ════════════════════════════════════════════════════════════════════════════
using namespace EditorAppInternal;
using namespace Picking;

// ════════════════════════════════════════════════════════════════════════════
//  Projeler
// ════════════════════════════════════════════════════════════════════════════
bool EditorApp::checkProjectRoot(const std::string& root, std::string& error,
                                 std::string& note) {
    namespace fs = std::filesystem;
    error.clear();
    note.clear();
    if (m_playing) {
        error = "Oynarken proje değiştirilemez; önce oyunu durdurun.";
        return false;
    }
    // Kaydedilmemiş SAHNE burada reddedilmez: geçiş isteği onu "Kaydet /
    // Kaydetme / Vazgeç" sorusuyla ele alır (eskiden bu satır soruyu hiç
    // göstermeden reddediyordu). Kod editörünün sekmeleri ayrıca kaydedilmeli.
    if (m_code.anyDirty()) {
        error = "Önce kod editöründeki değişiklikleri kaydedin.";
        return false;
    }
    std::error_code ec;
    const fs::path path = fs::weakly_canonical(fs::u8path(root), ec);
    if (ec || path.empty() || !fs::is_directory(path, ec)) {
        error = "Klasör bulunamadı: " + root;
        return false;
    }
    // Paketlenmiş uygulamada şablonlar uygulamanın içindedir: düzenlemek
    // imzayı bozar ve güncellemede kaybolur. Kullanıcı kopyasıyla çalışır.
    const fs::path engine = PlatformPaths::engineDataDirectory();
    const fs::path resources = PlatformPaths::resourceDirectory();
    if (!engine.empty() && !resources.empty() && FileUtil::isInside(engine, resources) &&
        FileUtil::isInside(path, engine)) {
        error = "Bu bir şablon ve uygulamanın içinde durur, değiştirilemez. "
                "Proje Yöneticisi'nde bu şablonla yeni bir proje oluşturun.";
        return false;
    }
    if (!ProjectSettings::isProject(path.string())) {
        // project.json'u olmayan eski proje (v3: sahneler kök klasörde): projeye
        // çevrilir. Yalnız kökteki sahnelere bakılır — alt klasörlerinde sahne
        // olan her klasör (ör. motorun kaynak ağacı) proje sayılmasın.
        const std::vector<std::string> scenes = ProjectSettings::findSceneFiles(path.string());
        const bool rootScene = std::any_of(scenes.begin(), scenes.end(), [](const std::string& s) {
            return s.find('/') == std::string::npos;
        });
        if (!rootScene) {
            error = "Bu klasör bir MyEngine projesi değil (project.json yok).";
            return false;
        }
        ProjectInfo info;
        ProjectSettings::load(path.string(), info);
        info.formatVersion = ProjectSettings::kFormatVersion;
        info.engineVersion = ProjectSettings::engineVersion();
        info.game.title = info.name;
        info.game.bundleId = "com.myengine." + ProjectSettings::slug(info.name);
        std::string saveError;
        if (!ProjectSettings::save(path.string(), info, &saveError)) {
            error = "project.json oluşturulamadı: " + saveError;
            return false;
        }
        note = "Klasör projeye çevrildi (project.json oluşturuldu).";
        return true;
    }
    std::string message;
    switch (ProjectSettings::prepareForOpen(path.string(), message)) {
        case ProjectSettings::OpenResult::Ok:
            return true;
        case ProjectSettings::OpenResult::Upgraded:
        case ProjectSettings::OpenResult::NewerFormat:
            note = message;
            return true;
        case ProjectSettings::OpenResult::Invalid:
            break;
    }
    error = message;
    return false;
}

bool EditorApp::openProject(const std::string& root, std::string& error) {
    namespace fs = std::filesystem;
    std::string note;
    if (!checkProjectRoot(root, error, note)) return false;
    std::error_code ec;
    const fs::path path = fs::weakly_canonical(fs::u8path(root), ec);
    m_assets.setRoot(path.string());
    // Kaydedilmemiş sahne ya da güven sorusu: pencere açıldı, geçiş yanıttan sonra.
    if (!m_pendingProjectRoot.empty() || !m_pendingTrustRoot.empty()) return true;
    const bool opened = m_hasProject && fs::weakly_canonical(m_projectRoot, ec) == path;
    if (!opened) {
        error = "Proje açılamadı.";
        return false;
    }
    m_showProjectManager = false;
    if (!note.empty()) m_status = note;
    markDirty(m_dirty);
    persistEditorPreferences();
    return true;
}

// ════════════════════════════════════════════════════════════════════════════
//  Proje güveni (C2.12)
//  Projenin C++ script'leri editörün içinde kullanıcının yetkisiyle çalışır.
//  Listede olmayan, kodlu bir proje açılırken sorulur; kısıtlı modda hiçbir
//  proje kodu derlenmez ya da yüklenmez (hazır derlenmiş modül dahil), Oynat
//  ve dışa aktarma kapalıdır.
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::answerTrust(TrustAnswer answer) {
    const std::string root = std::exchange(m_pendingTrustRoot, std::string{});
    if (root.empty() || answer == TrustAnswer::Cancel) return;
    if (answer == TrustAnswer::Trust) m_trust.trust(root);
    else m_trustDecision = ProjectTrust::key(root);
    std::string error;
    if (!openProject(root, error)) {
        m_trustDecision.clear();
        m_status = "Proje açılamadı: " + error;
        m_projectManager.setMessage(m_status, true);
    }
}

void EditorApp::setProjectTrusted(bool trusted) {
    if (!m_hasProject || m_playing || trusted == !m_restricted) return;
    if (trusted) m_trust.trust(m_projectRoot);
    else m_trust.revoke(m_projectRoot);
    m_restricted = !trusted;
    switchScriptProject(m_projectRoot);
    m_status = trusted ? "Projeye güvenildi; script'ler derlenip yükleniyor."
                       : "Projeye güven kaldırıldı: script'ler bırakıldı, kısıtlı moddasın.";
}

bool EditorApp::refuseRestricted(const char* what) {
    if (!m_restricted) return false;
    m_status = std::string(what) + " kısıtlı modda kapalı: bu projenin script'leri çalıştırılmıyor. "
               "Projeye güveniyorsan üstteki şeritten güvenebilirsin.";
    return true;
}

void EditorApp::drawTrustPopup() {
    namespace fs = std::filesystem;
    const char* kTitle = "Bu projeye güveniyor musun?";
    static std::string name, where, detail;
    if (m_openTrustPopup && !m_pendingTrustRoot.empty()) {
        ImGui::OpenPopup(kTitle);
        m_openTrustPopup = false;
        const fs::path root = fs::u8path(m_pendingTrustRoot);
        ProjectInfo info;
        ProjectSettings::load(m_pendingTrustRoot, info);
        name = info.name.empty() ? root.filename().u8string() : info.name;
        where = root.u8string();
        const std::size_t sources = ScriptBuilder::findSources(root).size();
        std::error_code ec;
        const bool module = fs::is_directory(root / ".myengine" / "build", ec);
        detail = sources ? "Scripts/ klasöründe " + std::to_string(sources) + " C++ kaynak dosyası" : std::string();
        if (module) detail += std::string(detail.empty() ? "H" : " ve h") + "azır derlenmiş script modülü";
        detail += " var.";
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(kTitle, nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
        return;
    const auto& pal = EditorTheme::pal();
    const float W = ImGui::GetFontSize() * 34.f;
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + W);
    ImGui::Text("\"%s\" bu bilgisayarda ilk kez açılıyor.", name.c_str());
    ImGui::TextColored(pal.textDim, "%s", where.c_str());
    ImGui::Spacing();
    ImGui::Text("%s Güvenirsen editör bunları derleyip senin kullanıcı yetkinle çalıştırır; "
                "script'ler bilgisayarındaki dosyalara ve ağa erişebilir.", detail.c_str());
    ImGui::Spacing();
    ImGui::TextColored(pal.textDim, "Projeyi kendin oluşturmadıysan ya da güvendiğin bir kaynaktan "
                                    "almadıysan kısıtlı modda aç: sahneleri ve dosyaları inceleyip "
                                    "düzenleyebilirsin, ama script'ler derlenmez, oyun oynatılmaz ve "
                                    "dışa aktarılmaz. Sonra üstteki şeritten güvenebilirsin.");
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    ImGui::Spacing();

    const float bw = ImGui::GetFontSize() * 9.5f, gap = 8.f;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + W - bw * 2.f - gap * 2.f - ImGui::GetFontSize() * 6.f);
    TrustAnswer answer = TrustAnswer::Cancel;
    bool answered = false;
    if (ImGui::Button("Vazgeç", ImVec2(ImGui::GetFontSize() * 6.f, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
        answered = true;
    ImGui::SameLine(0.f, gap);
    if (ImGui::Button("Kısıtlı modda aç", ImVec2(bw, 0))) { answer = TrustAnswer::Restricted; answered = true; }
    ImGui::SameLine(0.f, gap);
    ImGui::PushStyleColor(ImGuiCol_Button, pal.accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accentHi);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal.accentLo);
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::onAccent());
    if (ImGui::Button("Güven ve aç", ImVec2(bw, 0))) { answer = TrustAnswer::Trust; answered = true; }
    ImGui::PopStyleColor(4);
    // Görsel doğrulama: soruyu kendiliğinden yanıtla (trust|restricted|cancel).
    if (const char* auto_ = std::getenv("MYENGINE_EDITOR_TRUST_ANSWER"); auto_ && !answered &&
        ImGui::GetFrameCount() % 60 == 0) {
        answered = true;
        answer = std::strcmp(auto_, "trust") == 0        ? TrustAnswer::Trust
                 : std::strcmp(auto_, "restricted") == 0 ? TrustAnswer::Restricted
                                                         : TrustAnswer::Cancel;
    }
    if (answered) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        answerTrust(answer);
        return;
    }
    ImGui::EndPopup();
}

void EditorApp::drawRestrictedBanner() {
    if (!m_hasProject || !m_restricted) return;
    const auto& pal = EditorTheme::pal();
    const ImVec4 amber = EditorTheme::rgba(236, 172, 52);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const float h = ImGui::GetFrameHeight() + 10.f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), EditorTheme::U32(EditorTheme::mix(pal.bg1, amber, 0.22f)));
    dl->AddRectFilled(p, ImVec2(p.x + 4.f, p.y + h), EditorTheme::U32(amber));
    const float textY = p.y + (h - ImGui::GetTextLineHeight()) * 0.5f;
    ImGui::SetCursorScreenPos(ImVec2(p.x + 16.f, textY));
    ImGui::TextUnformatted("Kısıtlı mod");
    ImGui::SameLine(0.f, 10.f);
    ImGui::TextColored(pal.textDim, "Bu projenin script'leri derlenmiyor ve çalıştırılmıyor; "
                                    "Oynat ve dışa aktarma kapalı.");
    const char* label = "Bu projeye güven";
    const float bw = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.f;
    ImGui::SetCursorScreenPos(ImVec2(std::max(ImGui::GetItemRectMax().x + 16.f, p.x + w - bw - 12.f),
                                     p.y + (h - ImGui::GetFrameHeight()) * 0.5f));
    if (ImGui::Button(label) && !m_playing) setProjectTrusted(true);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
        ImGui::SetTooltip("Script'ler derlenip editörde senin kullanıcı yetkinle çalışır.\n"
                          "Yalnız kaynağını bildiğin projelere güven.");
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h));
}

void EditorApp::openUrl(const std::string& url) {
    if (url.empty()) return;
    if (SDL_OpenURL(url.c_str()) != 0) m_status = "Bağlantı açılamadı: " + url;
}

std::filesystem::path EditorApp::autosavePath(const std::string& scenePath) const {
    std::string rel = relativeToProject(scenePath);
    if (rel.empty()) return {};
    for (char& c : rel) if (c == '/' || c == '\\' || c == ':') c = '_';
    return std::filesystem::path(m_projectRoot) / ".myengine" / "autosave" / rel;
}

void EditorApp::autosaveTick() {
    using Clock = std::chrono::steady_clock;
    if (!m_hasProject || !m_dirty || m_playing || !m_editScene || m_scenePath.empty()) {
        if (!m_dirty) m_lastAutosave = Clock::now();
        return;
    }
    if (Clock::now() - m_lastAutosave < std::chrono::seconds(60)) return;
    m_lastAutosave = Clock::now();
    const std::filesystem::path path = autosavePath(m_scenePath);
    std::string text;
    AnimationPanel::Suspend noPreview(m_animation, m_editScene.get());
    if (path.empty() || !SceneSerializer::serializeToString(*m_editScene, text)) return;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (FileUtil::writeFileAtomically(path, text))
        m_status = "Otomatik kaydedildi (kurtarma kopyası)";
}

void EditorApp::clearAutosave() {
    const std::filesystem::path path = autosavePath(m_scenePath);
    std::error_code ec;
    if (!path.empty()) std::filesystem::remove(path, ec);
}

void EditorApp::checkAutosave() {
    namespace fs = std::filesystem;
    const fs::path path = autosavePath(m_scenePath);
    std::error_code ec;
    if (path.empty() || !fs::is_regular_file(path, ec)) return;
    const auto saved = fs::last_write_time(path, ec);
    if (ec) return;
    // Hiç kaydedilmemiş sahnenin dosyası yoktur: kopya her zaman daha yenidir
    // (eskiden zaman okunamayınca kopya siliniyordu).
    std::error_code sceneEc;
    const bool sceneExists = fs::is_regular_file(m_scenePath, sceneEc);
    const auto scene = sceneExists ? fs::last_write_time(m_scenePath, sceneEc)
                                   : fs::file_time_type::min();
    if (!sceneExists || (!sceneEc && saved > scene)) {
        m_recoverPath = path.string();
        m_openRecoverPopup = true;
    } else {
        fs::remove(path, ec);   // sahne daha yeni: kopya eskidi
    }
}

void EditorApp::drawRecoverPopup() {
    const char* kTitle = "Kaydedilmemiş değişiklikler";
    if (m_openRecoverPopup) {
        ImGui::OpenPopup(kTitle);
        m_openRecoverPopup = false;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(kTitle, nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
        return;
    const auto& pal = EditorTheme::pal();
    const float W = 460.f;
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + W);
    ImGui::Text("%s için otomatik kaydedilmiş, son kayıttan daha yeni bir kopya var.",
                relativeToProject(m_scenePath).c_str());
    ImGui::TextColored(pal.textDim, "Editör beklenmedik şekilde kapanmış ya da değişiklikler "
                                    "kaydedilmeden çıkılmış olabilir.");
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    const float bw = 140.f;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + W - bw * 2.f - 8.f);
    if (ImGui::Button("Yok say", ImVec2(bw, 0))) {
        std::error_code ec;
        std::filesystem::remove(m_recoverPath, ec);
        m_recoverPath.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine(0.f, 8.f);
    ImGui::PushStyleColor(ImGuiCol_Button, pal.accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accentHi);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal.accentLo);
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::onAccent());
    if (ImGui::Button("Geri yükle", ImVec2(bw, 0))) {
        std::string text;
        auto scene = std::make_shared<Scene>("Editor");
        if (FileUtil::readFile(m_recoverPath, text) &&
            SceneSerializer::deserializeFromString(*scene, text)) {
            m_animation.reset();   // eski sahnenin önizlemesi sahneyle birlikte gider
            m_editScene = scene;
            m_selected = entt::null;
            m_history.reset(*m_editScene, /*saved=*/false);
            markDirty(true);   // diske yazılmadı: kullanıcı kaydedince kalıcı olur
            m_status = "Kurtarma kopyası geri yüklendi — kaydetmeyi unutmayın";
        } else {
            m_status = "Kurtarma kopyası okunamadı";
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::PopStyleColor(4);
    ImGui::EndPopup();
}

void EditorApp::showProjectManager() {
    m_projectManager.setMessage({}, false);
    m_showProjectManager = true;
}

std::string EditorApp::savedRenderer() {
    EditorPreferences preferences;
    if (!loadEditorPreferences(preferences)) return "auto";
    return preferences.renderer.empty() ? "auto" : preferences.renderer;
}

bool EditorApp::restartRequested() { return g_restartRequested; }

void EditorApp::applyProjectSettings(const ProjectInfo& info) {
    // Girdi eylemleri: projenin input.json'u, eksikler motorun varsayılanı.
    InputMap::clearAll();
    if (m_hasProject)
        InputMap::load((std::filesystem::u8path(m_projectRoot) / "input.json").u8string());
    InputMap::setupDefaults();
    m_inspector.setLayerNames(info.layers);
    PhysicsWorld::setScriptPixelUnits(info.layers.scriptUnits == "pixels");
    PhysicsWorld::setInterpolationEnabled(info.layers.interpolation);
    AudioEngine::applyMix(info.audio);   // editörün dinlemesi de projenin yollarından geçer
    Application::setScreenScaling(info.game.screenScaling());   // Oynat ve Oyun önizlemesi
    UI::setReferenceSize({ static_cast<float>(info.game.width), static_cast<float>(info.game.height) });
}

void EditorApp::openSettings(SettingsWindow::Page page) {
    m_settings.editorRenderer = m_editorRenderer;
    m_settings.runningRenderer = RHI::backendKey(m_window.getBackend());
    m_settings.rendererSource = m_window.backendSource();
    m_settings.rendererFallbackReason = m_window.backendFallbackReason();
    m_settings.open(m_hasProject ? m_projectRoot : std::string(), page);
}

void EditorApp::createScriptForSelected() {
    if (!m_editScene || !m_hasProject || m_selected == entt::null) return;
    auto& reg = m_editScene->getRegistry();
    if (!reg.valid(m_selected)) return;
    const auto* tag = reg.try_get<TagComponent>(m_selected);
    std::string registry, error;
    const std::filesystem::path file = ScriptTemplates::create(std::filesystem::u8path(m_projectRoot),
                                                               tag ? tag->name : "Yeni", registry, error);
    if (file.empty()) {
        m_status = "Script oluşturulamadı: " + error;
        return;
    }
    // Ad hemen bağlanır: derleme bitince script kendiliğinden çalışır.
    ScriptRegistry::bindTo(reg, m_selected, registry);
    pushHistory();
    m_code.openFile(file.u8string());
    m_showCode = true;
    m_focusCodePanel = true;
    m_hotReload.requestBuild();
    m_status = "Script oluşturuldu: Scripts/" + file.filename().u8string() +
               (m_restricted ? " — kısıtlı mod: projeye güvenene kadar derlenmez; nesneye \""
                             : " — kaydettikçe derlenir; nesneye \"") + registry + "\" olarak bağlandı.";
}

void EditorApp::openScriptSource(const std::string& registryName) {
    const std::filesystem::path file =
        ScriptTemplates::findSource(std::filesystem::u8path(m_projectRoot), registryName);
    if (file.empty()) {
        m_status = "\"" + registryName + "\" script'inin kaynağı Scripts/ içinde bulunamadı.";
        return;
    }
    m_code.openFile(file.u8string());
    m_showCode = true;
    m_focusCodePanel = true;
}

void EditorApp::persistEditorPreferences() const {
    EditorPreferences preferences;
    preferences.layoutVersion = kLayoutVersion;
    // Açık proje yokken (açılış ekranı) son proje bilgisi silinmez.
    EditorPreferences previous;
    const bool hadPrevious = loadEditorPreferences(previous);
    preferences.projectRoot  = m_hasProject ? m_projectRoot : (hadPrevious ? previous.projectRoot : "");
    preferences.scenePath    = m_hasProject ? m_scenePath : (hadPrevious ? previous.scenePath : "");
    preferences.theme        = static_cast<int>(m_theme);
    preferences.gradient     = m_showGradient;
    preferences.showConsole  = m_showConsole;
    preferences.showProfiler = m_showProfiler;
    preferences.showTiles    = m_showTiles;
    preferences.showHistory  = m_showHistory;
    preferences.showAnimTree = m_showAnimTree;
    preferences.snap         = m_snap;
    preferences.snapMove     = m_snapMove;
    preferences.snapAngle    = m_snapAngle;
    preferences.showGrid     = m_showGrid;
    preferences.showRulers   = m_showRulers;
    preferences.snapObjects  = m_snapObjects;
    preferences.showCode     = m_showCode;
    preferences.showGameView = m_showGameView;
    preferences.codeTheme    = static_cast<int>(m_code.theme());
    preferences.codeFontName = m_code.fontName();
    preferences.codeFontSize = EditorUI::CodeFontSize();
    preferences.checkUpdates = m_checkUpdates;
    preferences.renderer = m_editorRenderer;
    preferences.lastUpdateCheck = m_lastUpdateCheck;
    preferences.knownVersion = m_updates.latestVersion();
    preferences.knownPage = m_updates.releasePage();
    saveEditorPreferences(preferences);
}

void EditorApp::markDirty(bool dirty) {
    if(dirty && m_editScene) {
        auto& registry=m_editScene->getRegistry();
        for(auto entity:registry.view<RenderTrackingState>()) RenderChanges::mark(registry,entity);
    }
    m_dirty = dirty;
    if (!m_hasProject) {
        SDL_SetWindowTitle(m_window.getSDLWindow(), "MyEngine 2D");
        return;
    }
    const std::string scene = std::filesystem::path(m_scenePath).filename().string();
    const std::string project = std::filesystem::path(m_projectRoot).filename().string();
    std::string title = scene.empty() ? "Adsız Sahne" : scene;
    if (dirty) title += "  ●";
    if (!project.empty() && project != ".") title += " — " + project;
    title += " — MyEngine 2D";
    SDL_SetWindowTitle(m_window.getSDLWindow(), title.c_str());
}

void EditorApp::savePrefabOfSelected() {
    if (m_selected == entt::null || !m_editScene) return;
    auto& reg = m_editScene->getRegistry();
    if (!reg.valid(m_selected)) return;

    // Dosya adı = nesnenin adı. Türkçe harfler korunur; yalnız dosya adında
    // sorun çıkaran karakterler "_" olur.
    std::string name = "Nesne";
    if (auto* tag = reg.try_get<TagComponent>(m_selected)) name = tag->name;
    std::string safe;
    for (char c : name) {
        const unsigned char u = static_cast<unsigned char>(c);
        safe += (u < 0x20 || std::strchr("/\\:*?\"<>| .", c)) ? '_' : c;
    }
    if (safe.empty()) safe = "Nesne";
    // Başka bir prefab'ın üstüne yazılmaz: ad çakışırsa sayı eklenir. Nesne
    // zaten bu dosyanın örneğiyse aynı dosya güncellenir.
    namespace fs = std::filesystem;
    std::string currentSource;
    if (const auto* inst = reg.try_get<PrefabInstanceComponent>(m_selected))
        currentSource = inst->source;
    fs::path path = fs::path(m_projectRoot) / (safe + ".prefab.json");
    std::error_code ec;
    for (int n = 2; fs::exists(path, ec) && relativeToProject(path.string()) != currentSource; ++n)
        path = fs::path(m_projectRoot) / (safe + "_" + std::to_string(n) + ".prefab.json");

    if (SceneSerializer::saveEntityAsPrefab(*m_editScene, m_selected, path.string())) {
        pushHistory(/*force=*/true);   // nesne artık prefab örneği
        m_sceneListDirty = true;
        m_status = "Prefab kaydedildi: " + relativeToProject(path.string()) +
                   " — nesne artık onun örneği; Proje panelinden başka sahnelere sürükleyebilirsin";
    } else {
        m_status = "Prefab kaydedilemedi (Konsol'a bakın)";
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  Çeviri tabloları
// ════════════════════════════════════════════════════════════════════════════
namespace EditorAppInternal {
// Menülerde dilin adı ("en" → "İngilizce (en)"); bilinmeyen kod olduğu gibi.
std::string languageLabel(const std::string& code) {
    static const std::unordered_map<std::string, const char*> names = {
        { "tr", "Türkçe" }, { "en", "İngilizce" }, { "de", "Almanca" }, { "fr", "Fransızca" },
        { "es", "İspanyolca" }, { "it", "İtalyanca" }, { "pt", "Portekizce" }, { "ru", "Rusça" },
        { "ja", "Japonca" }, { "zh", "Çince" }, { "ko", "Korece" }, { "ar", "Arapça" },
        { "pl", "Lehçe" }, { "nl", "Felemenkçe" }, { "az", "Azerbaycanca" }, { "uk", "Ukraynaca" },
    };
    const auto it = names.find(code.substr(0, code.find('_')));
    return it == names.end() ? code : std::string(it->second) + " (" + code + ")";
}
} // namespace EditorAppInternal

void EditorApp::refreshTranslations(bool force) {
    namespace fs = std::filesystem;
    std::vector<fs::path> files;
    std::string sig = m_hasProject ? m_projectRoot : std::string();
    if (m_hasProject) {
        std::error_code ec;
        const fs::path root = fs::u8path(m_projectRoot);
        if (fs::is_regular_file(root / "translations.csv", ec)) files.push_back(root / "translations.csv");
        if (fs::is_directory(root / "translations", ec)) {
            for (auto it = fs::recursive_directory_iterator(root / "translations", ec);
                 !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                std::string ext = it->path().extension().string();
                std::transform(ext.begin(), ext.end(), ext.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (it->is_regular_file(ec) && ext == ".csv") files.push_back(it->path());
            }
        }
        std::sort(files.begin(), files.end());
        for (const fs::path& f : files) {
            const long long stamp = static_cast<long long>(fs::last_write_time(f, ec).time_since_epoch().count());
            sig += "|" + f.generic_u8string() + ":" + std::to_string(stamp) + ":" +
                   std::to_string(static_cast<unsigned long long>(fs::file_size(f, ec)));
        }
    }
    if (!force && sig == m_translationSig) return;
    const bool first = m_translationSig.empty();
    m_translationSig = sig;
    Localization::clear();
    if (!m_hasProject) return;
    ProjectInfo info;
    ProjectSettings::load(m_projectRoot, info);
    m_gameLanguage = info.game.language.empty() ? "auto" : info.game.language;
    // Arayüz, oyunun pencere boyutuna göre tasarlanır (Sahne görüntüsünde de).
    UI::setReferenceSize({ static_cast<float>(info.game.width), static_cast<float>(info.game.height) });
    int loaded = 0;
    for (const fs::path& f : files) {
        std::string error;
        if (Localization::loadCsv(f.u8string(), &error)) ++loaded;
        else LOG_WARN(error);
    }
    if (!m_playing) Localization::setLanguage(m_gameLanguage);
    if (loaded > 0 && !first)
        m_status = "Çeviriler yenilendi: " + std::to_string(Localization::languages().size()) + " dil";
}

void EditorApp::setGameLanguage(const std::string& code) {
    m_gameLanguage = code.empty() ? "auto" : code;
    Localization::setLanguage(m_gameLanguage);
    ProjectInfo info;
    ProjectSettings::load(m_projectRoot, info);
    info.game.language = m_gameLanguage;
    if (info.formatVersion == 0) info.formatVersion = ProjectSettings::kFormatVersion;
    if (ProjectSettings::save(m_projectRoot, info))
        m_status = "Oyun dili: " + (m_gameLanguage == "auto" ? std::string("otomatik (sistem dili)")
                                                             : languageLabel(m_gameLanguage));
    else
        m_status = "project.json yazılamadı";
}

void EditorApp::drawLanguageMenu() {
    if (!ImGui::BeginMenu("Oyun dili", m_hasProject)) {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Metinler translations.csv tablosundan bu dilde gösterilir;\n"
                              "dışa aktarılan oyun da bu dille açılır.");
        return;
    }
    const std::string system = Localization::systemLanguage();
    const std::string autoLabel = "Otomatik (oyuncunun dili" +
        (system.empty() ? std::string(")") : ": " + system + ")");
    if (ImGui::MenuItem(autoLabel.c_str(), nullptr, m_gameLanguage == "auto"))
        setGameLanguage("auto");
    const std::vector<std::string> langs = Localization::languages();
    if (!langs.empty()) ImGui::Separator();
    for (const std::string& code : langs)
        if (ImGui::MenuItem(languageLabel(code).c_str(), nullptr, m_gameLanguage == code))
            setGameLanguage(code);
    if (langs.empty()) {
        ImGui::Separator();
        ImGui::TextDisabled("Projede çeviri tablosu yok.\n"
                            "Proje köküne translations.csv ekleyin:\n"
                            "  anahtar,tr,en\n"
                            "  MENU_START,Başla,Start");
    }
    ImGui::EndMenu();
}
