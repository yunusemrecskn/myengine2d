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
//  EditorApp — Başlık çubuğu: menüler, sahne listesi, oynatma ve kaydetme grupları.
//  (Faz B10c: EditorApp.cpp alanlarına bölündü; sınıf Editor/App/EditorApp.h.)
// ════════════════════════════════════════════════════════════════════════════
using namespace EditorAppInternal;
using namespace Picking;

// ════════════════════════════════════════════════════════════════════════════
//  BAŞLIK ÇUBUĞU — tek satır
//    sol:  logo · Dosya Düzen Görünüm Yardım · sahne çipi (▾ sahneler)
//    orta: Oynat ▾ · Duraklat · Tek kare
//    sağ:  geri al · yinele · Kaydet ▾
//  Sahne araçları (seç/taşı/döndür/ölçekle, kenetleme, ekle) Sahne panelinin
//  üstündedir; başlıkta yalnız bütün editörü ilgilendiren eylemler durur.
// ════════════════════════════════════════════════════════════════════════════
namespace {
// Başlık çubuğu dar aralıkla çizilir; açılan listeler normal, ferah
// aralıkla çizilsin diye liste süresince stil geri alınır.
struct HeaderPopupStyle {
    HeaderPopupStyle() {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.f, 8.f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.f, 10.f));
    }
    ~HeaderPopupStyle() { ImGui::PopStyleVar(2); }
};
} // namespace

void EditorApp::drawToolbar() {
    using EditorUI::Icon;
    using EditorUI::ToolButton;
    const auto& pal = EditorTheme::pal();
    const ImVec2 BTN(30.f, 28.f);
    const float kBarH = 46.f;
    const bool edit = !m_playing;

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.f, 0.f, 0.f, 0.f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.f, 0.f));
    ImGui::BeginChild("##Header", ImVec2(0.f, kBarH), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos();
    const float y = (kBarH - BTN.y) * 0.5f;

    // ── Logo: aksan renginde yuvarlak kare, içinde ikinci renkte elmas ───
    {
        const ImVec2 mn(wp.x + 14.f, wp.y + (kBarH - 26.f) * 0.5f);
        const ImVec2 mx(mn.x + 26.f, mn.y + 26.f);
        dl->AddRectFilled(mn, mx, EditorTheme::U32(pal.accent), 8.f);
        const ImVec2 c((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f);
        dl->AddQuadFilled(ImVec2(c.x, c.y - 7.f), ImVec2(c.x + 7.f, c.y),
                          ImVec2(c.x, c.y + 7.f), ImVec2(c.x - 7.f, c.y),
                          EditorTheme::U32(EditorTheme::onAccent()));
        dl->AddCircleFilled(ImVec2(mx.x - 1.f, mn.y + 1.f), 4.f, EditorTheme::U32(pal.accent2));
    }
    ImGui::SetCursorPos(ImVec2(50.f, y));

    // ── Menüler: tıkla aç; biri açıkken diğerlerinin üstüne gelmek geçer ──
    struct HeaderMenu { const char* label; const char* button; const char* popup; };
    static const HeaderMenu menus[] = {
        { "Dosya",   "##hb_file", "##hm_file" },
        { "Düzen",   "##hb_edit", "##hm_edit" },
        { "Görünüm", "##hb_view", "##hm_view" },
        { "Yardım",  "##hb_help", "##hm_help" },
    };
    bool anyMenuOpen = false;
    for (const HeaderMenu& m : menus) anyMenuOpen |= ImGui::IsPopupOpen(m.popup);

    auto sceneListItems = [this] {
        const std::string current = relativeToProject(m_scenePath);
        if (m_sceneList.empty()) ImGui::TextDisabled("Projede sahne dosyası yok.");
        for (const std::string& rel : m_sceneList) {
            const bool isCurrent = rel == current;
            if (ImGui::MenuItem(rel.c_str(), rel == m_startScene ? "başlangıç" : nullptr,
                                isCurrent, !m_playing) && !isCurrent)
                requestOpenScene((std::filesystem::path(m_projectRoot) / rel).string());
        }
    };

    auto menuBody = [&](int index) {
        switch (index) {
        case 0:   // Dosya
            MenuSection("Proje");
            m_actions.menuItem("project.manager");
            m_actions.menuItem("project.open");
            m_actions.menuItem("project.settings");
            m_actions.menuItem(m_restricted ? "project.trust" : "project.untrust");
            MenuSection("Sahne");
            m_actions.menuItem("scene.new");
            if (ImGui::BeginMenu("Sahne aç", edit)) {
                if (ImGui::IsWindowAppearing()) refreshSceneList();
                sceneListItems();
                ImGui::EndMenu();
            }
            m_actions.menuItem("scene.save");
            m_actions.menuItem("scene.saveAs");
            m_actions.menuItem("scene.settings");
            MenuSection("İçe aktar");
            m_actions.menuItem("project.import");
            m_actions.menuItem("project.importTiled");
            MenuSection("Oyun");
            m_actions.menuItem("game.export");
            if (m_hotReload.enabled()) m_actions.menuItem("scripts.rebuild");
            ImGui::Separator();
            m_actions.menuItem("app.quit");
            break;
        case 1:   // Düzen
            MenuSection("Sahne");
            m_actions.menuItem("edit.undo");
            m_actions.menuItem("edit.redo");
            MenuSection("Seçili nesne");
            if (ImGui::BeginMenu("Nesne ekle", edit)) {
                EntityTemplates::Kind kind{};
                if (EntityTemplates::drawMenu(kind)) spawnTemplate(kind, m_camPos);
                ImGui::EndMenu();
            }
            m_actions.menuItem("edit.cut");
            m_actions.menuItem("edit.copy");
            m_actions.menuItem("edit.paste");
            m_actions.menuItem("edit.duplicate");
            m_actions.menuItem("edit.delete");
            m_actions.menuItem("edit.focus");
            m_actions.menuItem("edit.savePrefab");
            MenuSection("Sahne görünümü");
            ImGui::MenuItem("Izgaraya kenetle", nullptr, &m_snap, edit);
            break;
        case 2: { // Görünüm
            MenuSection("Paneller");
            bool changed = false;
            changed |= ImGui::MenuItem("Oyun", nullptr, &m_showGameView);
            changed |= ImGui::MenuItem("Kod Editörü", nullptr, &m_showCode);
            changed |= ImGui::MenuItem("Konsol", nullptr, &m_showConsole);
            changed |= ImGui::MenuItem("Profiler", nullptr, &m_showProfiler);
            if (ImGui::MenuItem("Animasyon", nullptr, &m_showAnimation) && m_showAnimation)
                m_focusAnimationPanel = true;
            changed |= ImGui::MenuItem("Tile Paleti", nullptr, &m_showTiles);
            changed |= ImGui::MenuItem("Geçmiş", nullptr, &m_showHistory);
            if (ImGui::MenuItem("Durum Makinesi", nullptr, &m_showAnimTree)) {
                if (m_showAnimTree) m_focusAnimTree = true;
                changed = true;
            }
            ImGui::MenuItem("Canlı Oyun (ayrı pencere)", nullptr, &m_showRemote);
            if (changed) m_prefsDirty = true;
            ImGui::Separator();
            drawThemeMenu();
            m_actions.menuItem("view.resetLayout");
            break;
        }
        case 3:   // Yardım
            m_actions.menuItem("palette.open");
            m_actions.menuItem("help.about");
            if (m_actions.find("scripts.installCompiler") && m_hotReload.enabled()) {
                ImGui::Separator();
                m_actions.menuItem("scripts.installCompiler");
            }
            break;
        default: break;
        }
    };

    for (int i = 0; i < 4; ++i) {
        if (i) ImGui::SameLine(0.f, 2.f);
        const ImVec2 sz(ImGui::CalcTextSize(menus[i].label).x + 20.f, BTN.y);
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton(menus[i].button, sz);
        const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
        const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup);
        const bool open = ImGui::IsPopupOpen(menus[i].popup);
        const bool requested = m_openHeaderMenu == i && ImGui::GetFrameCount() > 5;
        if (requested) m_openHeaderMenu = -1;
        if (!open && (clicked || requested || (hovered && anyMenuOpen)))
            ImGui::OpenPopup(menus[i].popup);

        const bool lit = ImGui::IsPopupOpen(menus[i].popup);
        if (lit || hovered)
            dl->AddRectFilled(pos, ImVec2(pos.x + sz.x, pos.y + sz.y),
                              EditorTheme::U32(lit ? pal.bg2 : pal.bg1), 7.f);
        const ImVec2 ts = ImGui::CalcTextSize(menus[i].label);
        dl->AddText(ImVec2(pos.x + (sz.x - ts.x) * 0.5f, pos.y + (sz.y - ts.y) * 0.5f),
                    EditorTheme::U32(lit || hovered ? pal.text
                                                    : EditorTheme::mix(pal.text, pal.textDim, 0.3f)),
                    menus[i].label);

        ImGui::SetNextWindowPos(ImVec2(pos.x, pos.y + sz.y + 6.f));
        if (HeaderPopupStyle popupStyle; ImGui::BeginPopup(menus[i].popup)) {
            menuBody(i);
            ImGui::EndPopup();
        }
    }

    // ── Sahne çipi: açık sahnenin adı; tıklayınca sahne listesi ──────────
    EditorUI::VSep(18.f);
    {
        std::string label = std::filesystem::path(m_scenePath).stem().string();
        if (label.empty()) label = "Adsız";
        if (label.size() > 24) label = label.substr(0, 23) + "…";
        const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
        const ImVec2 sz(std::clamp(ts.x + 66.f, 130.f, 280.f), BTN.y);
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##scene_chip", sz);
        const bool hovered = ImGui::IsItemHovered();
        const bool open = ImGui::IsPopupOpen("##scene_list");
        if ((ImGui::IsItemClicked(ImGuiMouseButton_Left) || m_openSceneList) && !open) {
            m_sceneListDirty = true;              // liste her açılışta tazelenir
            ImGui::OpenPopup("##scene_list");
        }
        m_openSceneList = false;                  // Ctrl/⌘+O isteği tüketildi
        const ImVec2 mx(pos.x + sz.x, pos.y + sz.y);
        dl->AddRectFilled(pos, mx, EditorTheme::U32(open ? pal.bg2 : (hovered ? pal.bg2 : pal.bg1)), 8.f);
        const float cy = pos.y + sz.y * 0.5f;
        EditorUI::DrawIcon(dl, Icon::Scene, ImVec2(pos.x + 17.f, cy), 6.f,
                           EditorTheme::U32(pal.accent), 1.6f);
        dl->AddText(ImVec2(pos.x + 32.f, cy - ts.y * 0.5f), EditorTheme::U32(pal.text), label.c_str());
        if (m_dirty)   // kaydedilmemiş değişiklik: adın yanında ikinci renkte nokta
            dl->AddCircleFilled(ImVec2(pos.x + 32.f + ts.x + 9.f, cy), 3.5f,
                                EditorTheme::U32(pal.accent2));
        EditorUI::DrawChevron(dl, ImVec2(mx.x - 14.f, cy + 0.5f), 3.6f,
                              EditorTheme::U32(pal.textDim));
        if (hovered && !open && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
            ImGui::SetTooltip("Sahne: %s%s\nTıkla: projedeki sahneler",
                              relativeToProject(m_scenePath).c_str(),
                              m_dirty ? "\nKaydedilmemiş değişiklik var." : "");

        ImGui::SetNextWindowPos(ImVec2(pos.x, mx.y + 6.f));
        if (HeaderPopupStyle popupStyle; ImGui::BeginPopup("##scene_list")) {
            if (m_sceneListDirty) refreshSceneList();
            MenuSection("Projedeki sahneler");
            sceneListItems();
            ImGui::Separator();
            m_actions.menuItem("scene.new");
            m_actions.menuItem("scene.saveAs");
            m_actions.menuItem("scene.makeStart", relativeToProject(m_scenePath) == m_startScene);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Oyun bu sahneyle açılır (dışa aktarılan oyun dahil).");
            m_actions.menuItem("scene.settings");
            ImGui::EndPopup();
        }
    }
    ImGui::SameLine();
    const float afterLeftX = ImGui::GetCursorPosX();

    // ── ORTA: oynatma grubu (hafif zeminli tek kontrol) ──────────────────
    {
        const ImVec2 PLAY(m_playing ? 100.f : 92.f, BTN.y);
        const float arrowW = 16.f;
        const float groupW = PLAY.x + 1.f + arrowW + 4.f + BTN.x + 4.f + BTN.x;
        const float cx = std::max((ImGui::GetWindowWidth() - groupW) * 0.5f, afterLeftX + 24.f);
        dl->AddRectFilled(ImVec2(wp.x + cx - 4.f, wp.y + y - 4.f),
                          ImVec2(wp.x + cx + groupW + 4.f, wp.y + y + BTN.y + 4.f),
                          EditorTheme::U32(pal.bg1), 11.f);

        ImGui::SetCursorPos(ImVec2(cx, y));
        const ImU32 GREEN = IM_COL32(52, 178, 98, 255);
        const ImU32 RED   = IM_COL32(222, 72, 64, 255);
        const ImU32 AMBER = IM_COL32(236, 172, 52, 255);
        if (EditorUI::FilledButton("tb_play", m_playing ? Icon::Stop : Icon::Play,
                                   m_playing ? "Durdur" : "Oynat", m_playing ? RED : GREEN, PLAY,
                                   m_playing ? "Durdur ve editöre dön  (F5)" : "Oynat  (F5)",
                                   m_playing || !m_restricted)) {
            if (m_playing) stopPlay(); else startPlay();
        }
        ImGui::SameLine(0.f, 1.f);
        EditorUI::DropdownArrow("tb_play_more", "##play_opts", wp.x + cx,
                                ImVec2(arrowW, BTN.y), true, "Oynatma ayarları");
        if (HeaderPopupStyle popupStyle; ImGui::BeginPopup("##play_opts")) {
            MenuSection("Oynatma");
            m_actions.menuItem("play.window");
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                ImGui::SetTooltip("Oyunu editörsüz, dışa aktarılmış gibi kendi penceresinde açar\n"
                                  "(Ayarlar > Görüntü'deki pencere boyutu ve çizim arka ucuyla).");
            ImGui::Separator();
            ImGui::MenuItem("Oynarken müzik çal", nullptr, &m_playMusic);
            {
                // GameData::save kayıtları (editörde projenin .myengine/saves klasörü).
                const std::filesystem::path saves =
                    std::filesystem::path(m_projectRoot) / ".myengine" / "saves";
                std::error_code ec;
                const bool anySave = m_hasProject && std::filesystem::is_directory(saves, ec) &&
                                     !std::filesystem::is_empty(saves, ec);
                if (ImGui::MenuItem("Oyun kayıtlarını ve ayarlarını sil", nullptr, false, edit && anySave)) {
                    std::filesystem::remove_all(saves, ec);
                    m_status = ec ? "Oyun kayıtları silinemedi: " + ec.message()
                                  : "Oyun kayıtları ve oyuncu ayarları silindi; oyun ilk kez açılıyormuş gibi başlar.";
                }
            }
            drawLanguageMenu();
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        if (ToolButton("tb_pause", Icon::Pause, m_paused, m_playing,
                       m_playing ? "Duraklat  (F6)\nSimülasyon donar, çizim sürer."
                                 : "Duraklat  (F6)\nÖnce Oynat'a basın.",
                       BTN, AMBER)) {
            m_paused = !m_paused;
            if (!m_paused) m_stepOnce = false;
        }
        ImGui::SameLine();
        if (ToolButton("tb_step", Icon::Step, false, m_playing && m_paused,
                       (m_playing && m_paused) ? "Tek kare ilerlet  (F7)"
                                               : "Tek kare ilerlet  (F7)\nÖnce oyunu duraklatın.",
                       BTN))
            m_stepOnce = true;
    }

    // ── SAĞ: geçmiş + kaydet ─────────────────────────────────────────────
    {
        const ImVec2 SAVE(96.f, BTN.y);
        const float groupW = BTN.x * 2.f + 4.f + 17.f + SAVE.x + 1.f + 16.f;
        ImGui::SameLine();
        ImGui::SetCursorPos(ImVec2(std::max(ImGui::GetCursorPosX() + 24.f,
                                            ImGui::GetWindowWidth() - groupW - 14.f), y));

        if (ToolButton("tb_undo", Icon::Undo, false,
                       edit && m_history.canUndo(), "Sahnede geri al  (Ctrl/⌘+Z)", BTN))
            doUndo();
        ImGui::SameLine();
        if (ToolButton("tb_redo", Icon::Redo, false,
                       edit && m_history.canRedo(), "Sahnede yinele  (Ctrl/⌘+Y)", BTN))
            doRedo();

        EditorUI::VSep(18.f);

        // Kaydedilmemiş değişiklik varken düğme aksan rengiyle dolar.
        const float saveX = ImGui::GetCursorScreenPos().x;
        if (EditorUI::FilledButton("tb_save", Icon::Save, "Kaydet",
                                   EditorTheme::U32(m_dirty ? pal.accent : pal.bg1), SAVE,
                                   m_dirty ? "Sahneyi kaydet  (Ctrl/⌘+S)\nKaydedilmemiş değişiklik var.\n"
                                             "Kod panelindeyken Ctrl/⌘+S açık dosyayı kaydeder."
                                           : "Sahneyi kaydet  (Ctrl/⌘+S)",
                                   edit))
            saveScene();
        ImGui::SameLine(0.f, 1.f);
        EditorUI::DropdownArrow("tb_save_more", "##save_opts", saveX,
                                ImVec2(16.f, BTN.y), edit, "Diğer kayıt seçenekleri");
        if (HeaderPopupStyle popupStyle; ImGui::BeginPopup("##save_opts")) {
            if (ImGui::MenuItem("Kaydet", "Ctrl/⌘+S")) saveScene();
            if (ImGui::MenuItem("Farklı kaydet...")) m_openSaveAsPopup = true;
            if (ImGui::MenuItem("Seçiliyi prefab olarak kaydet", nullptr, false,
                                m_selected != entt::null))
                savePrefabOfSelected();
            ImGui::EndPopup();
        }
    }

    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}
