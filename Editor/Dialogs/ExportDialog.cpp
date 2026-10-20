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
//  EditorApp — Dışa aktarma penceresi.
//  (Faz B10c: EditorApp.cpp alanlarına bölündü; sınıf Editor/App/EditorApp.h.)
// ════════════════════════════════════════════════════════════════════════════
using namespace EditorAppInternal;
using namespace Picking;

// ════════════════════════════════════════════════════════════════════════════
//  v3.5 — DIŞA AKTARMA diyaloğu
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawExportPopup() {
    namespace fs = std::filesystem;
    const char* kTitle = "Oyunu Dışa Aktar";
    static std::string lastErr;
    if (m_openExportPopup && refuseRestricted("Dışa aktarma")) m_openExportPopup = false;   // script'leri derler
    if (m_openExportPopup) {
        ImGui::OpenPopup(kTitle);
        m_openExportPopup = false;
        m_exportFinished = false;
        lastErr.clear();
        // Ayarlar projenin kendisinden (project.json → game); her dışa aktarmada
        // aynı değerlerle başlanır.
        ProjectInfo info;
        ProjectSettings::load(m_projectRoot, info);
        const std::string defaultScene = m_startScene.empty()
            ? relativeToProject(m_scenePath) : m_startScene;
        std::snprintf(m_expScene, sizeof(m_expScene), "%s", defaultScene.c_str());
        std::string appName;
        for (char c : info.name)
            if (std::string("/\\:*?\"<>|").find(c) == std::string::npos) appName += c;
        std::snprintf(m_expName, sizeof(m_expName), "%s", appName.empty() ? "Oyun" : appName.c_str());
        std::snprintf(m_expTitle, sizeof(m_expTitle), "%s",
                      (info.game.title.empty() ? info.name : info.game.title).c_str());
        std::snprintf(m_expVersion, sizeof(m_expVersion), "%s", info.game.version.c_str());
        std::snprintf(m_expIcon, sizeof(m_expIcon), "%s", info.game.icon.c_str());
        m_expLanguage = info.game.language.empty() ? "auto" : info.game.language;
        m_expW = info.game.width;
        m_expH = info.game.height;
        m_expFull = info.game.fullscreen;
        m_sceneListDirty = true;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(600.f, 0.f), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal(kTitle, nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
        return;
    if (m_sceneListDirty) refreshSceneList();

    const auto& pal = EditorTheme::pal();
    const float W = 576.f;
    const bool running = m_exportJob && !m_exportJob->done.load();

    // İş bittiyse sonucu al.
    if (m_exportJob && m_exportJob->done.load()) {
        if (m_exportJob->thread.joinable()) m_exportJob->thread.join();
        if (m_exportJob->ok) {
            m_exportFinished = true;
            m_status = "Dışa aktarıldı: " + m_exportJob->summary;
            LOG_INFO(m_status);
        } else {
            lastErr = m_exportJob->error;
            LOG_ERROR("Dışa aktarma başarısız: " << lastErr);
        }
    }

    auto accentButton = [&](const char* label, ImVec2 size, bool enabled = true) {
        if (!enabled) ImGui::BeginDisabled();
        ImGui::PushStyleColor(ImGuiCol_Button, pal.accent);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accentHi);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal.accentLo);
        ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::onAccent());
        const bool clicked = ImGui::Button(label, size);
        ImGui::PopStyleColor(4);
        if (!enabled) ImGui::EndDisabled();
        return clicked;
    };

    // ── Sonuç görünümü ───────────────────────────────────────────────────
    if (m_exportFinished && m_exportJob) {
        const ExportReport& rep = m_exportJob->report;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        dl->AddCircleFilled(ImVec2(p.x + 22.f, p.y + 22.f), 22.f,
                            EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.18f)));
        dl->AddLine(ImVec2(p.x + 12.f, p.y + 23.f), ImVec2(p.x + 19.f, p.y + 30.f),
                    EditorTheme::U32(pal.accent), 3.f);
        dl->AddLine(ImVec2(p.x + 19.f, p.y + 30.f), ImVec2(p.x + 33.f, p.y + 14.f),
                    EditorTheme::U32(pal.accent), 3.f);
        ImGui::SetCursorScreenPos(ImVec2(p.x + 60.f, p.y + 2.f));
        ImGui::BeginGroup();
        ImGui::PushFont(nullptr, 18.f);
        ImGui::TextUnformatted("Oyun hazır");
        ImGui::PopFont();
        ImGui::TextDisabled("%s", m_exportJob->summary.c_str());
        ImGui::EndGroup();
        ImGui::Dummy(ImVec2(W, 8.f));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + W);
        ImGui::TextColored(pal.textDim, "Oynamak için: %s", rep.app.string().c_str());
        if (!rep.zip.empty())
            ImGui::TextColored(pal.textDim, "Paylaşmak için: %s", rep.zip.filename().string().c_str());
#if defined(__APPLE__)
        ImGui::Spacing();
        ImGui::TextColored(pal.accent2,
            "Uygulama Apple'a kayıtlı (notarize) değil: indiren kişi ilk açılışta "
            "uygulamaya sağ tıklayıp \"Aç\"ı seçmeli (Sistem Ayarları > Gizlilik ve "
            "Güvenlik > \"Yine de Aç\").");
#endif
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        const float bw = 150.f;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + W - bw * 3.f - 16.f);
        const fs::path reveal = rep.zip.empty() ? rep.app : rep.zip;
        if (ImGui::Button("Klasörde göster", ImVec2(bw, 0))) {
#if defined(__APPLE__)
            std::thread([reveal] { Process::run({ "/usr/bin/open", "-R", reveal.string() }); }).detach();
#elif defined(_WIN32)
            std::thread([reveal] { Process::run({ "explorer.exe", "/select," + reveal.string() }); }).detach();
#endif
        }
        ImGui::SameLine(0.f, 8.f);
        if (ImGui::Button("Oyunu aç", ImVec2(bw, 0))) {
            const fs::path app = rep.app;
#if defined(__APPLE__)
            std::thread([app] { Process::run({ "/usr/bin/open", app.string() }); }).detach();
#else
            std::thread([app] { Process::run({ app.string() }); }).detach();
#endif
        }
        ImGui::SameLine(0.f, 8.f);
        if (accentButton("Tamam", ImVec2(bw, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            m_exportJob.reset();
            m_exportFinished = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
        return;
    }

    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + W);
    ImGui::TextDisabled("Tek dosyalık, dağıtılabilir bir oyun üretir: oyun çalıştırıcısı, "
                        "bütün varlıklar (tek pakette) ve derlenmiş script'ler. Oynayan kişi "
                        "motoru kurmaz; dosyaya çift tıklar.");
    ImGui::PopTextWrapPos();
    ImGui::Spacing();

    if (running) ImGui::BeginDisabled();
    ImGui::PushItemWidth(-FLT_MIN);
    if (ImGui::BeginTable("##export_props", 2, ImGuiTableFlags_SizingFixedFit, ImVec2(W, 0.f))) {
        ImGui::TableSetupColumn("##l", ImGuiTableColumnFlags_WidthFixed, 150.f);
        ImGui::TableSetupColumn("##v", ImGuiTableColumnFlags_WidthStretch);
        auto label = [&](const char* text) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(pal.textDim, "%s", text);
            ImGui::TableSetColumnIndex(1);
            ImGui::SetNextItemWidth(-FLT_MIN);
        };
        auto browseRow = [&](const char* id, char* buf, size_t size, bool folder) {
            const float browseW = ImGui::CalcTextSize("Seç...").x + 24.f;
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - browseW - 4.f);
            ImGui::InputText(id, buf, size);
            ImGui::SameLine(0.f, 4.f);
            ImGui::PushID(id);
            if (ImGui::Button("Seç...", ImVec2(browseW, 0.f))) {
                if (folder) {
                    if (auto dir = NativeFileDialog::chooseFolder("Dışa aktarma klasörü", m_projectRoot))
                        std::snprintf(buf, size, "%s", dir->string().c_str());
                } else if (auto file = NativeFileDialog::chooseFile("Oyunun ikonu (PNG)", m_projectRoot)) {
                    std::snprintf(buf, size, "%s", relativeToProject(file->string()).c_str());
                }
            }
            ImGui::PopID();
        };

        label("Uygulama adı");
        ImGui::InputText("##exp_name", m_expName, sizeof(m_expName));
        label("Pencere başlığı");
        ImGui::InputText("##exp_title", m_expTitle, sizeof(m_expTitle));
        label("Sürüm");
        ImGui::InputText("##exp_version", m_expVersion, sizeof(m_expVersion));
        label("Başlangıç sahnesi");
        if (EditorUI::BeginCombo("##exp_scene", m_expScene[0] ? m_expScene : "Seç...")) {
            for (const std::string& rel : m_sceneList)
                if (ImGui::Selectable(rel.c_str(), rel == m_expScene))
                    std::snprintf(m_expScene, sizeof(m_expScene), "%s", rel.c_str());
            ImGui::EndCombo();
        }
        label("Pencere boyutu");
        {
            const float half = (ImGui::GetContentRegionAvail().x - 4.f) * 0.5f;
            ImGui::SetNextItemWidth(half);
            ImGui::DragInt("##expw", &m_expW, 4, kMinGameSize, 7680, "Genişlik %d");
            ImGui::SameLine(0.f, 4.f);
            ImGui::SetNextItemWidth(half);
            ImGui::DragInt("##exph", &m_expH, 4, kMinGameSize, 4320, "Yükseklik %d");
        }
        label("Tam ekran");
        ImGui::Checkbox("##exp_full", &m_expFull);
        label("İkon (PNG)");
        browseRow("##exp_icon", m_expIcon, sizeof(m_expIcon), false);
        if (const std::vector<std::string> langs = Localization::languages(); !langs.empty()) {
            label("Dil");
            const std::string current = m_expLanguage == "auto"
                ? std::string("Otomatik (oyuncunun sistem dili)") : languageLabel(m_expLanguage);
            if (EditorUI::BeginCombo("##exp_lang", current.c_str())) {
                if (ImGui::Selectable("Otomatik (oyuncunun sistem dili)", m_expLanguage == "auto"))
                    m_expLanguage = "auto";
                for (const std::string& code : langs)
                    if (ImGui::Selectable(languageLabel(code).c_str(), m_expLanguage == code))
                        m_expLanguage = code;
                ImGui::EndCombo();
            }
        }
        label("Hedef klasör");
        browseRow("##exp_dir", m_expDir, sizeof(m_expDir), true);
        label("Sprite atlası");
        ImGui::Checkbox("Küçük görselleri birleştir##exp_atlas", &m_expAtlas);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Yalnız Sprite dokusu olarak kullanılan küçük PNG'ler (en çok 512 px)\n"
                              "atlas sayfalarına paketlenir; aynı katmanda çok farklı görsel olan\n"
                              "sahnelerde çizim çağrısı azalır. Sahne dosyaları değişmez.");
#if defined(__APPLE__)
        label("Paylaşım dosyası");
        ImGui::Checkbox("Ayrıca .zip oluştur##exp_zip", &m_expZip);
#endif
        ImGui::EndTable();
    }
    ImGui::PopItemWidth();
    if (running) ImGui::EndDisabled();

    if (running) {
        std::string progress;
        {
            std::lock_guard<std::mutex> lock(m_exportJob->mutex);
            progress = m_exportJob->progress;
        }
        ImGui::Spacing();
        const ImVec2 c = ImGui::GetCursorScreenPos();
        const float t = static_cast<float>(ImGui::GetTime());
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->PathArcTo(ImVec2(c.x + 9.f, c.y + 9.f), 7.f, t * 6.f, t * 6.f + 4.2f, 20);
        dl->PathStroke(EditorTheme::U32(pal.accent), 0, 2.2f);
        ImGui::SetCursorScreenPos(ImVec2(c.x + 26.f, c.y));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + W - 30.f);
        ImGui::TextColored(pal.textDim, "%s", progress.empty() ? "Hazırlanıyor..." : progress.c_str());
        ImGui::PopTextWrapPos();
    } else if (!lastErr.empty()) {
        ImGui::Spacing();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + W);
        ImGui::TextColored(ImVec4(0.96f, 0.42f, 0.38f, 1.f), "%s", lastErr.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::Spacing();

    // Düğmeler sağa yaslı: İptal · Dışa aktar (ana eylem aksan renginde)
    const float bw = 120.f;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + W - bw * 2.f - 8.f);
    if (running) ImGui::BeginDisabled();
    if (ImGui::Button("İptal", ImVec2(bw, 0)) || (!running && ImGui::IsKeyPressed(ImGuiKey_Escape))) {
        lastErr.clear();
        m_exportJob.reset();
        ImGui::CloseCurrentPopup();
    }
    if (running) ImGui::EndDisabled();
    ImGui::SameLine(0.f, 8.f);
    if (accentButton(running ? "Çalışıyor..." : "Dışa aktar", ImVec2(bw, 0), !running)) {
        lastErr.clear();
        startExport();
    }
    ImGui::EndPopup();
}

void EditorApp::startExport() {
    if (m_exportJob && m_exportJob->thread.joinable()) m_exportJob->thread.join();
    UI::setReferenceSize({ static_cast<float>(m_expW), static_cast<float>(m_expH) });
    // Değerler projeye yazılır: bir sonraki dışa aktarma aynı ayarlarla başlar.
    ProjectInfo info;
    ProjectSettings::load(m_projectRoot, info);
    info.game.title = m_expTitle;
    info.game.version = m_expVersion[0] ? m_expVersion : "1.0.0";
    info.game.width = m_expW;
    info.game.height = m_expH;
    info.game.fullscreen = m_expFull;
    info.game.icon = m_expIcon;
    info.game.language = m_expLanguage;
    if (info.formatVersion == 0) info.formatVersion = ProjectSettings::kFormatVersion;
    ProjectSettings::save(m_projectRoot, info);
    if (m_gameLanguage != m_expLanguage) {
        m_gameLanguage = m_expLanguage;
        if (!m_playing) Localization::setLanguage(m_gameLanguage);
    }

    ExportOptions o;
    o.projectRoot = m_projectRoot;
    o.outDir   = m_expDir;
    o.exeName  = m_expName[0] ? m_expName : "Oyun";
    o.scene    = m_expScene;
    o.title    = m_expTitle;
    o.width    = m_expW;
    o.height   = m_expH;
    o.fullscreen = m_expFull;
    o.version  = info.game.version;
    o.bundleId = info.game.bundleId;
    o.icon     = m_expIcon;
    o.language = m_expLanguage;
    o.renderer = info.game.renderer;
    o.scriptUnits = info.layers.scriptUnits;
    o.interpolation = info.layers.interpolation;
    o.audio = info.audio;
    o.screen = info.game.screenScaling();
    o.windowWidth = info.game.windowWidth;
    o.windowHeight = info.game.windowHeight;
    o.zip      = m_expZip;
    o.atlas    = m_expAtlas;

    m_exportJob = std::make_unique<ExportJob>();
    ExportJob* job = m_exportJob.get();
    o.onLine = [job](const std::string& line) {
        if (line.empty()) return;
        std::lock_guard<std::mutex> lock(job->mutex);
        job->progress = line;
    };
    job->thread = std::thread([job, o] {
        std::string summary, error;
        ExportReport report;
        const bool ok = GameExporter::run(o, summary, error, &report);
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->ok = ok;
            job->summary = summary;
            job->error = error;
            job->report = report;
        }
        job->done = true;
    });
}

void EditorApp::playInSeparateWindow() {
    namespace fs = std::filesystem;
    if (!m_hasProject || refuseRestricted("Ayrı pencerede oynatma")) return;
    if (m_dirty) saveScene();   // çalıştırıcı diskteki sahneyi okur
    fs::path player = GameExporter::playerTemplate();
#if defined(__APPLE__)
    if (!player.empty()) player = player / "Contents" / "MacOS" / "MyEnginePlayer";
#endif
    if (player.empty()) player = PlatformPaths::executablePath();   // gömülü script'li motor
    const std::string root = m_projectRoot;
    // Canlı hata ayıklayıcı (C2.8): oyun editörün yerel portuna bağlanır.
    std::vector<std::string> args = { player.string(), "--project", root };
    if (m_debugClient.listen()) {
        args.push_back("--debug-port");
        args.push_back(std::to_string(m_debugClient.port()));
        m_showRemote = true;
        m_focusRequest = "Canlı Oyun";
    }
    // Oyun temiz bir açılış gibi başlar: editörün otomasyon değişkenleri
    // (ekran görüntüsü, _FOCUS kancaları) ona geçmez.
    Process::Options options;
    for (std::string& entry : Process::currentEnvironment())
        if (entry.rfind("MYENGINE_SCREENSHOT", 0) != 0 && entry.rfind("MYENGINE_EDITOR_", 0) != 0)
            options.environment.push_back(std::move(entry));
    std::thread([args, options] { Process::run(args, options); }).detach();
    m_status = "Oyun ayrı pencerede başlatıldı (dışa aktarılmış hali gibi)";
}

void EditorApp::attachDebugger(long long pid) {
    if (pid <= 0) return;
    const std::string id = std::to_string(pid);
    bool launched = false;
#if defined(__APPLE__)
    const std::string command = "lldb -p " + id;
    launched = Process::launchDetached({ "/usr/bin/osascript", "-e",
                                         "tell application \"Terminal\" to do script \"" + command + "\"", "-e",
                                         "tell application \"Terminal\" to activate" });
#elif defined(_WIN32)
    const std::string command = "vsjitdebugger.exe -p " + id;
    launched = Process::launchDetached({ "vsjitdebugger.exe", "-p", id });
#else
    const std::string command = "gdb -p " + id;
#endif
    ImGui::SetClipboardText(command.c_str());
    m_status = launched ? "Hata ayıklayıcı açılıyor: " + command + " (komut panoda)"
                        : "Komut panoya kopyalandı: " + command;
}
