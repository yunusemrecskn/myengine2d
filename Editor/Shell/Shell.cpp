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
//  EditorApp — Kabuk: etkinlik çubuğu, dock yerleşimi, tema menüsü, çıkış onayı, durum
//  çubuğu ve oyun önizleme paneli.
//  (Faz B10c: EditorApp.cpp alanlarına bölündü; sınıf Editor/App/EditorApp.h.)
// ════════════════════════════════════════════════════════════════════════════
using namespace EditorAppInternal;
using namespace Picking;

// ════════════════════════════════════════════════════════════════════════════
//  Etkinlik çubuğu — solda dikey gezinme (VS Code / Godot çalışma alanları)
//
//  Her öğe bir çalışma alanını öne getirir: panel kapalıysa açar, dock
//  sekmesini seçer ve odaklar. Aktif öğe, hedef paneli şu an görünür olandır.
// ════════════════════════════════════════════════════════════════════════════
namespace {
// Pencere bu karede görünür mü? (dock sekmesi seçili ve pencere çiziliyor)
bool isPanelShown(const char* name) {
    ImGuiWindow* w = ImGui::FindWindowByName(name);
    if (!w || !w->WasActive) return false;
    return !w->DockIsActive || w->DockTabIsVisible;
}
} // namespace

void EditorApp::drawActivityBar(float statusBarHeight) {
    using EditorUI::Icon;
    const auto& pal = EditorTheme::pal();
    constexpr float kBarW = 48.f;
    constexpr float kItem = 44.f;

    // Zemin uygulamanın tuvalidir (host penceresi); çubuk başlık ve durum
    // çubuğuyla tek bir çerçeve oluşturur, paneller bunun içinde kart gibi durur.
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.f, 0.f, 0.f, 0.f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.f, 2.f));
    ImGui::BeginChild("##ActivityBar", ImVec2(kBarW, -statusBarHeight), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const float x = (kBarW - kItem) * 0.5f;
    ImGui::SetCursorPos(ImVec2(x, 6.f));

    struct Item {
        const char* id;
        Icon        icon;
        const char* tip;
        bool        active;
    };
    const Item scene[] = {
        { "act_scene", Icon::Scene,  "Sahne\nNesneleri yerleştir ve düzenle",
          isPanelShown("Sahne###Viewport") },
        { "act_game",  Icon::Camera, "Oyun\nKameranın gördüğü canlı görüntü",
          m_showGameView && isPanelShown(kGameViewWindow) },
        { "act_code",  Icon::Code,   "Kod Editörü\nScript ve shader dosyaları",
          m_showCode && isPanelShown("Kod Editörü") },
    };
    const Item tools[] = {
        { "act_files", Icon::Folder,   "Dosyalar (Ctrl+P)\nProje klasörü",
          isPanelShown("Proje") },
        { "act_console", Icon::Terminal, "Konsol\nMotor günlükleri",
          m_showConsole && isPanelShown("Konsol") },
        { "act_perf",  Icon::Chart,    "Performans\nFPS, kare süresi, draw call",
          m_showProfiler && isPanelShown("Profiler") },
        { "act_tiles", Icon::Grid,     "Tile Paleti\nTilemap boyama",
          m_showTiles && isPanelShown("Tile Paleti") },
    };

    for (int i = 0; i < 3; ++i) {
        ImGui::SetCursorPosX(x);
        if (EditorUI::ActivityButton(scene[i].id, scene[i].icon, scene[i].active,
                                     scene[i].tip, kItem)) {
            if (i == 0) m_focusViewportPanel = true;
            if (i == 1) { m_showGameView = true; m_focusRequest = kGameViewWindow; }
            if (i == 2) { m_showCode = true;     m_focusCodePanel = true; }
        }
    }

    // Grup ayırıcı
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x + 12.f, p.y + 4.f),
                                            ImVec2(p.x + kBarW - 12.f, p.y + 4.f),
                                            EditorTheme::U32(pal.border), 1.f);
        ImGui::Dummy(ImVec2(kBarW, 10.f));
    }

    for (int i = 0; i < 4; ++i) {
        ImGui::SetCursorPosX(x);
        if (EditorUI::ActivityButton(tools[i].id, tools[i].icon, tools[i].active,
                                     tools[i].tip, kItem)) {
            if (i == 0) m_focusProjectPanel = true;
            if (i == 1) { m_showConsole = true;  m_focusRequest = "Konsol"; }
            if (i == 2) { m_showProfiler = true; m_focusProfilerPanel = true; }
            if (i == 3) { m_showTiles = true;    m_focusRequest = "Tile Paleti"; }
        }
    }

    // Altta: ayarlar (tema, yerleşim, yardım) — açılır liste çubuğun sağında.
    ImGui::SetCursorPos(ImVec2(x, ImGui::GetWindowHeight() - kItem - 8.f));
    if (EditorUI::ActivityButton("act_settings", Icon::Gear, ImGui::IsPopupOpen("##settings"),
                                 "Ayarlar\nTema, yerleşim, kısayollar", kItem)) {
        ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMax().x + 6.f,
                                       ImGui::GetItemRectMax().y),
                                ImGuiCond_Always, ImVec2(0.f, 1.f));
        ImGui::OpenPopup("##settings");
    }
    // Açılıştaki panel odaklamaları açık listeleri kapatır; istek birkaç kare bekler.
    if (m_openSettings && ImGui::GetFrameCount() > 5) {
        m_openSettings = false;
        ImGui::SetNextWindowPos(ImVec2(ImGui::GetWindowPos().x + kBarW + 6.f,
                                       ImGui::GetWindowPos().y + ImGui::GetWindowHeight() - 8.f),
                                ImGuiCond_Always, ImVec2(0.f, 1.f));
        ImGui::OpenPopup("##settings");
    }
    if (ImGui::BeginPopup("##settings")) {
        MenuSection("Tema");
        drawThemeGallery();
        ImGui::Separator();
        m_actions.menuItem("view.resetLayout");
        m_actions.menuItem("project.settings");
        if (m_updates.enabled() &&
            ImGui::MenuItem("Güncellemeleri denetle", nullptr, &m_checkUpdates)) {
            if (m_checkUpdates) m_updates.start();
            persistEditorPreferences();
        }
        ImGui::Separator();
        m_actions.menuItem("palette.open");
        m_actions.menuItem("help.about");
        ImGui::EndPopup();
    }

    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

// ════════════════════════════════════════════════════════════════════════════
//  Dock yerleşimi (ilk açılış)
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::setupDockLayout(unsigned int dockspaceId) {
    ImGui::DockBuilderRemoveNode(dockspaceId);
    ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->Size);

    //  ┌──────────┬──────────────────────────┬────────────┐
    //  │Hiyerarşi │  Sahne │ Oyun │ Kod      │ Inspector  │
    //  │          │                          │ (Tile      │
    //  │          ├──────────────────────────┤  Paleti)   │
    //  │          │  Proje │ Konsol │ ...    │            │
    //  └──────────┴──────────────────────────┴────────────┘
    // Sahneyle çalışan paneller yanlarda, dosyalarla çalışanlar altta; Sahne
    // görünümü daima en büyük alanı alır.
    ImGuiID center = dockspaceId;
    // Inspector özellik ızgarası (etiket + alan) için sağ sütun geniştir.
    ImGuiID left   = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left,  0.16f, nullptr, &center);
    ImGuiID right  = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.31f, nullptr, &center);
    ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down,  0.30f, nullptr, &center);

    ImGui::DockBuilderDockWindow("Hiyerarşi", left);
    ImGui::DockBuilderDockWindow("Inspector", right);
    ImGui::DockBuilderDockWindow("Tile Paleti", right);
    ImGui::DockBuilderDockWindow("Geçmiş", right);
    ImGui::DockBuilderDockWindow("Proje", bottom);
    ImGui::DockBuilderDockWindow("Konsol", bottom);
    ImGui::DockBuilderDockWindow("Canlı Oyun", bottom);
    ImGui::DockBuilderDockWindow("Profiler", bottom);
    ImGui::DockBuilderDockWindow("Animasyon", bottom);
    ImGui::DockBuilderDockWindow("Sahne###Viewport", center);
    ImGui::DockBuilderDockWindow(kGameViewWindow, center);
    ImGui::DockBuilderDockWindow("Kod Editörü", center);
    ImGui::DockBuilderDockWindow("Durum Makinesi", center);
    ImGui::DockBuilderFinish(dockspaceId);

    // Açılışta seçili sekmeler: ortada Sahne, altta Proje. Aynı karede kod
    // editörüne odak istendiyse (dosya açıldı) ortada o kalır.
    m_focusProjectPanel = true;
    if (!m_focusCodePanel) m_focusViewportPanel = true;
}

// ════════════════════════════════════════════════════════════════════════════
//  Tema menüsü / gradient / çıkış onayı
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawThemeMenu() {
    if (!ImGui::BeginMenu("Tema")) return;
    drawThemeGallery();
    ImGui::Separator();
    m_actions.menuItem("view.themeEditor");
    ImGui::EndMenu();
}

void EditorApp::openThemeEditor() {
    // Özel tema ilk kez düzenleniyorsa o anki temadan başlar.
    const int preset = m_theme == EditorTheme::Id::Custom ? -1 : static_cast<int>(m_theme);
    if (!EditorTheme::g_customBaseSet) {
        EditorTheme::g_customBase =
            EditorTheme::basePalette(m_theme == EditorTheme::Id::Custom ? EditorTheme::Id::Grafit : m_theme);
        EditorTheme::g_customBaseSet = true;
    }
    if (m_theme != EditorTheme::Id::Custom) {
        m_theme = EditorTheme::Id::Custom;
        EditorTheme::Apply(m_theme);
        persistEditorPreferences();
    }
    m_themeEditor.open(preset);
}

void EditorApp::drawThemeGallery() {
    // Galeri: her tema, kendi renkleriyle çizilmiş küçük bir editör
    // önizlemesidir. Tıklamak menüyü kapatmaz; temalar yan yana denenebilir.
    const auto& cur = EditorTheme::pal();
    const ImVec2 card(136.f, 70.f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int i = 0; i < static_cast<int>(EditorTheme::Id::COUNT); ++i) {
        const auto id = static_cast<EditorTheme::Id>(i);
        const EditorTheme::Palette p = EditorTheme::palette(id);
        if (i % 2) ImGui::SameLine(0.f, 10.f);
        ImGui::PushID(i);
        const bool clicked = ImGui::InvisibleButton("##theme", ImVec2(card.x, card.y + 24.f));
        const bool hov = ImGui::IsItemHovered();
        const bool sel = m_theme == id;
        const ImVec2 mn = ImGui::GetItemRectMin();
        const ImVec2 mx(mn.x + card.x, mn.y + card.y);
        auto col = [](const ImVec4& v) { return EditorTheme::U32(v); };

        dl->AddRectFilled(mn, mx, col(p.canvas), 10.f);
        // başlık: logo noktası + ortada Oynat hapı
        dl->AddCircleFilled(ImVec2(mn.x + 11.f, mn.y + 9.f), 3.5f, col(p.accent));
        dl->AddRectFilled(ImVec2(mn.x + card.x * 0.5f - 11.f, mn.y + 5.f),
                          ImVec2(mn.x + card.x * 0.5f + 11.f, mn.y + 13.f), col(p.accent2), 4.f);
        // sol panel: seçili satır aksan renginde
        const ImVec2 lp0(mn.x + 6.f, mn.y + 18.f), lp1(mn.x + 44.f, mx.y - 6.f);
        dl->AddRectFilled(lp0, lp1, col(p.bg0), 5.f);
        dl->AddRectFilled(ImVec2(lp0.x + 4.f, lp0.y + 6.f), ImVec2(lp1.x - 4.f, lp0.y + 12.f),
                          col(EditorTheme::alpha(p.accent, 0.85f)), 2.f);
        for (int r = 0; r < 3; ++r)
            dl->AddRectFilled(ImVec2(lp0.x + 5.f, lp0.y + 17.f + r * 8.f),
                              ImVec2(lp1.x - 8.f - r * 4.f, lp0.y + 20.f + r * 8.f),
                              col(EditorTheme::alpha(p.textDim, 0.7f)), 1.5f);
        // sahne görünümü: temanın degradesi + bir nesne
        const ImVec2 v0(mn.x + 48.f, mn.y + 18.f), v1(mx.x - 6.f, mx.y - 6.f);
        const ImU32 top = ImGui::ColorConvertFloat4ToU32(ImVec4(p.gradTop[0], p.gradTop[1], p.gradTop[2], 1.f));
        const ImU32 bot = ImGui::ColorConvertFloat4ToU32(ImVec4(p.gradBot[0], p.gradBot[1], p.gradBot[2], 1.f));
        dl->AddRectFilledMultiColor(v0, v1, top, top, bot, bot);
        const ImVec2 oc((v0.x + v1.x) * 0.5f, (v0.y + v1.y) * 0.5f + 2.f);
        dl->AddRectFilled(ImVec2(oc.x - 9.f, oc.y - 9.f), ImVec2(oc.x + 9.f, oc.y + 9.f),
                          col(p.accent), 3.f);
        dl->AddRect(ImVec2(oc.x - 12.f, oc.y - 12.f), ImVec2(oc.x + 12.f, oc.y + 12.f),
                    col(p.accentHi), 3.f, 0, 1.2f);

        dl->AddRect(mn, mx, col(sel ? cur.accent : (hov ? cur.textDim : cur.border)), 10.f, 0,
                    sel ? 2.f : 1.f);
        dl->AddText(ImVec2(mn.x + 3.f, mx.y + 5.f), col(sel || hov ? cur.text : cur.textDim),
                    EditorTheme::name(id));
        if (clicked && !sel) {
            m_theme = id;
            EditorTheme::Apply(m_theme);     // anında uygula
            m_status = std::string("Tema: ") + EditorTheme::name(id);
            persistEditorPreferences();
        }
        ImGui::PopID();
    }
}

void EditorApp::drawGradientBackground(float vw, float vh) {
    // Editör kamerasının gördüğü dünya dikdörtgenini kapla; tema gradient renkleri.
    EditorTheme::Palette p = EditorTheme::palette(m_theme);
    glm::vec4 top = { p.gradTop[0], p.gradTop[1], p.gradTop[2], 1.f };
    glm::vec4 bot = { p.gradBot[0], p.gradBot[1], p.gradBot[2], 1.f };

    float halfW = (vw * 0.5f) / m_zoom;
    float halfH = (vh * 0.5f) / m_zoom;
    glm::vec3 center = { m_camPos.x, m_camPos.y, 0.f };
    glm::vec2 size = { halfW * 2.2f, halfH * 2.2f };   // biraz taşır (kenar boşluğu olmasın)

    // alt köşeler = bot, üst köşeler = top (dikey degrade)
    Renderer2D::drawQuadGradient(center, size, bot, bot, top, top);
}

void EditorApp::requestQuit() {
    if (m_code.anyDirty() || anySceneDirty() || m_translationTable.dirty()) {
        m_quitRequested = true;
        m_openQuitPopup = true;
    }
    else quit();
}

void EditorApp::reloadSceneFromDisk() {
    auto sc = std::make_shared<Scene>("Editor");
    if (!SceneSerializer::deserialize(*sc, m_scenePath)) {
        m_status = "Sahne dosyası okunamadı: " + m_scenePath + " — " + SceneSerializer::lastError();
        return;
    }
    m_animation.reset();   // eski sahnenin önizlemesi sahneyle birlikte gider
    m_editScene = sc;
    m_selected = entt::null;
    m_history.reset(*m_editScene);   // diskteki hal = kaydedilmiş hal
    clearAutosave();
    markDirty(false);
    m_status = "Sahne JSON'dan tazelendi: " + m_scenePath;
}

void EditorApp::drawSceneChangedPopup() {
    const char* title = "Sahne dosyası değişti";
    if (m_openSceneChangedPopup) { ImGui::OpenPopup(title); m_openSceneChangedPopup = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextUnformatted("Açık sahnenin dosyası kod editöründe kaydedildi, ama sahnede");
    ImGui::TextUnformatted("kaydedilmemiş değişiklikler var.");
    ImGui::Separator();
    if (ImGui::Button("Dosyadaki hali yükle", ImVec2(170, 0))) {
        reloadSceneFromDisk();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Sahnedeki değişiklikleri koru", ImVec2(210, 0))) {
        // Sahne kirli kalır; kaydedilince dosyadaki metin değişikliklerinin üstüne yazar.
        m_status = "Sahnedeki değişiklikler korundu; kaydedince dosyanın üstüne yazılır.";
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void EditorApp::drawQuitConfirmPopup() {
    if (m_openQuitPopup) { ImGui::OpenPopup("Kaydedilmemiş Değişiklikler"); m_openQuitPopup = false; }

    // ortala
    ImVec2 cn = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(cn, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

    if (ImGui::BeginPopupModal("Kaydedilmemiş Değişiklikler", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Kaydedilmemiş değişiklikler var:");
        ImGui::Separator();
        if (m_dirty)
            ImGui::BulletText("Sahne: %s", m_scenePath.c_str());
        for (std::size_t i = 0; i < m_tabs.size(); ++i)   // diğer sekmeler
            if (static_cast<int>(i) != m_activeTab && m_tabs[i].dirty)
                ImGui::BulletText("Sahne: %s", m_tabs[i].path.c_str());
        for (auto& d : m_code.dirtyList())
            ImGui::BulletText("%s", d.c_str());
        if (m_translationTable.dirty())
            ImGui::BulletText("Çeviri tablosu: %s", m_translationTable.path().c_str());
        ImGui::Separator();

        if (ImGui::Button("Kaydet ve Çık", ImVec2(130, 0))) {
            const bool codeSaved = m_code.saveAll();
            const bool scenesSaved = saveAllScenes();
            const bool tableSaved = !m_translationTable.dirty() || m_translationTable.save();
            if (codeSaved && scenesSaved && tableSaved) {
                m_quitRequested = false;
                ImGui::CloseCurrentPopup();
                quit();
            } else {
                m_status = "Çıkış durduruldu: bazı değişiklikler kaydedilemedi.";
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Kaydetmeden Çık", ImVec2(140, 0))) {
            clearAllAutosaves();   // değişiklikler bilerek atıldı: kurtarma önerilmesin
            ImGui::CloseCurrentPopup();
            quit();
        }
        ImGui::SameLine();
        if (ImGui::Button("İptal", ImVec2(90, 0))) {
            m_quitRequested = false;
            g_restartRequested = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  DURUM ÇUBUĞU: sol=mod rozeti + durum mesajı, sağ=canlı metrikler
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawStatusBar() {
    const auto& pal = EditorTheme::pal();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.f, 0.f, 0.f, 0.f));
    ImGui::BeginChild("##StatusBar", ImVec2(0.f, 0.f), false,
                      ImGuiWindowFlags_NoScrollbar);

    // Bütün öğeler aynı orta çizgiye hizalanır: rozetler, durum yazısı, FPS
    // hapı ve metrikler. (AlignTextToFramePadding yazıyı rozetten aşağı itiyordu.)
    const float line = ImGui::GetTextLineHeight();
    const float midY = ImGui::GetWindowHeight() * 0.5f;
    const float badgeY = midY - (line + 6.f) * 0.5f;
    const float textY = midY - line * 0.5f;
    ImGui::SetCursorPos(ImVec2(14.f, badgeY));

    // mod rozeti
    if (m_playing) {
        if (m_paused)
            EditorUI::Badge("DURAKLATILDI", IM_COL32(236, 172, 52, 255),
                            IM_COL32(20, 20, 20, 255));
        else
            EditorUI::Badge("OYNANIYOR", IM_COL32(222, 72, 64, 255),
                            IM_COL32_WHITE, /*pulsing*/ true);
    } else {
        EditorUI::Badge("DÜZENLEME", EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.16f)),
                        EditorTheme::U32(pal.accent));
    }

    // Script derleme durumu (hot reload)
    if (m_hotReload.state() == ScriptHotReload::State::Building) {
        ImGui::SameLine(0.f, 8.f);
        ImGui::SetCursorPosY(badgeY);
        EditorUI::Badge("SCRIPT DERLENİYOR", EditorTheme::U32(EditorTheme::alpha(pal.accent2, 0.22f)),
                        EditorTheme::U32(pal.accent2), /*pulsing*/ true);
    } else if (m_hotReload.state() == ScriptHotReload::State::NoCompiler) {
        ImGui::SameLine(0.f, 8.f);
        ImGui::SetCursorPosY(badgeY);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        EditorUI::Badge("DERLEYİCİ YOK", EditorTheme::U32(EditorTheme::alpha(pal.accent2, 0.22f)),
                        EditorTheme::U32(pal.accent2));
        const ImVec2 end(ImGui::GetItemRectMax());
        if (ImGui::IsMouseHoveringRect(at, end)) {
            ImGui::SetTooltip("%s\nTıkla: kurulumu başlat", m_hotReload.lastError().c_str());
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) installScriptCompiler();
        }
    } else if (m_hotReload.state() == ScriptHotReload::State::Failed) {
        ImGui::SameLine(0.f, 8.f);
        ImGui::SetCursorPosY(badgeY);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        EditorUI::Badge("SCRIPT HATASI", IM_COL32(222, 72, 64, 255), IM_COL32_WHITE);
        const ImVec2 end(ImGui::GetItemRectMax());
        if (ImGui::IsMouseHoveringRect(at, end)) {
            ImGui::SetTooltip("%s\nTıkla: Konsol", m_hotReload.lastError().c_str());
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                m_showConsole = true;
                m_focusRequest = "Konsol";
            }
        }
    }

    if (m_updates.available()) {
        ImGui::SameLine(0.f, 8.f);
        ImGui::SetCursorPosY(badgeY);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        EditorUI::Badge("GÜNCELLEME", EditorTheme::U32(EditorTheme::alpha(pal.accent2, 0.22f)),
                        EditorTheme::U32(pal.accent2));
        const ImVec2 end(ImGui::GetItemRectMax());
        if (ImGui::IsMouseHoveringRect(at, end)) {
            ImGui::SetTooltip("MyEngine %s çıktı.\nTıkla: indirme sayfası", m_updates.latestVersion().c_str());
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) openUrl(m_updates.releasePage());
        }
    }

    ImGui::SameLine(0.f, 10.f);
    ImGui::SetCursorPosY(textY);
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::mix(pal.text, pal.textDim, 0.3f));
    ImGui::TextUnformatted(m_status.c_str());
    ImGui::PopStyleColor();

    // sağ blok: sade metrikler. FPS tıklanabilir → Profiler (ayrıntılı
    // kare süresi, draw call, culling ve sahne CPU grafikleri orada).
    {
        auto st = Renderer2D::getStats();
        Scene* sc = m_playing ? SceneManager::getCurrent() : m_editScene.get();
        int ents = sc ? (int)sc->getRegistry().view<TagComponent>().size() : 0;

        char fps[32];
        std::snprintf(fps, sizeof(fps), "%.0f FPS", getFPS());
        char right[128];
        std::snprintf(right, sizeof(right), "%u çizim   ·   %d nesne   ·   %%%d",
                      st.drawCalls, ents, (int)(m_zoom * 100.f));

        const float gap = 18.f;
        const float fpsW = ImGui::CalcTextSize(fps).x + 12.f;
        const float w = fpsW + gap + ImGui::CalcTextSize(right).x;
        ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 20.f,
                                 ImGui::GetWindowWidth() - w - 14.f));
        // FPS, Profiler'ı açıp kapatan küçük bir haptır (açıkken aksan tonunda).
        {
            const ImVec2 size(fpsW, line + 6.f);
            ImGui::SetCursorPosY(midY - size.y * 0.5f);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##fps", size)) {
                m_showProfiler = !m_showProfiler;
                m_focusProfilerPanel = m_showProfiler;
            }
            const bool hov = ImGui::IsItemHovered();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 mx(at.x + size.x, at.y + size.y);
            if (m_showProfiler || hov)
                dl->AddRectFilled(at, mx, EditorTheme::U32(m_showProfiler
                                          ? EditorTheme::alpha(pal.accent, 0.18f) : pal.bg2),
                                  size.y * 0.5f);
            const ImVec2 ts = ImGui::CalcTextSize(fps);
            dl->AddText(ImVec2(at.x + (size.x - ts.x) * 0.5f, at.y + (size.y - ts.y) * 0.5f),
                        EditorTheme::U32(m_showProfiler ? pal.accent : pal.textDim), fps);
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Profiler'ı aç/kapat\n%s",
                              getConfig().vsync ? "VSync açık: FPS ekran hızına kilitli."
                                                : "VSync kapalı: ham FPS ölçülüyor.");
        ImGui::SameLine(0.f, gap);
        ImGui::SetCursorPosY(textY);
        ImGui::TextDisabled("%s", right);
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();
}

// ════════════════════════════════════════════════════════════════════════════
//  v3.5 — OYUN ÖNİZLEME: primary kameranın CANLI görüntüsü (Unity 'Game')
//  Panel neyse oyuncunun çözünürlüğü odur — kamerayı editörde kaydır,
//  oyuncunun tam olarak ne göreceğini yan panelde izle.
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawGameView() {
    if (!m_showGameView) {
        m_gameViewVisible = false;
        return;
    }
    m_gameViewVisible = EditorUI::BeginPanel(kGameViewWindow, &m_showGameView);
    if (!m_gameViewVisible) { ImGui::End(); return; }

    if (m_playing) {
        ImGui::TextDisabled("Oynarken oyun Sahne sekmesinde görünür.");
        ImGui::End();
        return;
    }
    if (!m_editScene || m_editScene->getPrimaryCamera() == entt::null) {
        ImGui::TextWrapped("Sahnede ana kamera yok.");
        ImGui::TextDisabled("Sahnede + Ekle > Kamera ile ekleyin;\n"
                            "Inspector'da 'Ana kamera' işaretli olsun.");
        ImGui::End();
        return;
    }

    ImVec2 avail = ImGui::GetContentRegionAvail();
    avail.x = std::max(avail.x, 8.f);
    avail.y = std::max(avail.y, 8.f);
    m_gameViewSize = { avail.x, avail.y };   // GL fazı gelecek frame bu boyuta çizer

    ImGui::Image((ImTextureID)ImGuiBackend::textureId(m_gameFbo.getColorTexture()),
                 avail, ImVec2(0, 1), ImVec2(1, 0));

    // köşe: çözünürlük etiketi
    ImDrawList* dl = ImGui::GetWindowDrawList();
    char res[64];
    if (Application::screenScaling().mode == StretchMode::Disabled)
        std::snprintf(res, sizeof(res), "%dx%d", (int)avail.x, (int)avail.y);
    else   // ölçeklemede oyunun gördüğü (mantıksal) çözünürlük de
        std::snprintf(res, sizeof(res), "%dx%d · oyun %dx%d", (int)avail.x, (int)avail.y,
                      (int)std::lround(m_previewLayout.viewW), (int)std::lround(m_previewLayout.viewH));
    ImVec2 p(ImGui::GetItemRectMin().x + 8.f, ImGui::GetItemRectMax().y - 24.f);
    dl->AddRectFilled(p, ImVec2(p.x + ImGui::CalcTextSize(res).x + 12.f, p.y + 18.f),
                      IM_COL32(0, 0, 0, 140), 4.f);
    dl->AddText(ImVec2(p.x + 6.f, p.y + 2.f), IM_COL32(230, 230, 230, 220), res);

    ImGui::End();
}
