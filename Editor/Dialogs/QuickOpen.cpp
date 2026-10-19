#include "Editor/App/EditorApp.h"
#include "Editor/Content/AssetTypes.h"
#include "Editor/Panels/AssetPanel.h"
#include "Editor/UI/EditorTheme.h"
#include "Editor/UI/EditorWidgets.h"
#include "Scene/Hierarchy.h"
#include "Scene/Scene.h"
#include <imgui.h>
#include <algorithm>
#include <filesystem>
#include "Editor/App/EditorAppInternal.h"

// ════════════════════════════════════════════════════════════════════════════
//  EditorApp — Hızlı Aç (Ctrl/⌘+P) ve Dosyalarda Ara (Ctrl/⌘+Shift+F), C2.4.
//  Hızlı Aç dosya adlarını bulanık eşleştirir; "@" ile başlayan arama açık
//  sahnedeki nesneleri bulur ve seçer.
// ════════════════════════════════════════════════════════════════════════════
using namespace EditorAppInternal;
using namespace AssetTypes;
namespace fs = std::filesystem;

void EditorApp::openProjectFile(const std::string& rel) {
    const fs::path full = fs::path(m_projectRoot) / fs::u8path(rel);
    const std::string path = full.string();
    const std::string ext = lowerExtension(full);
    if (AssetPanel::isSceneFile(path)) {
        requestOpenScene(path);   // sahne ve prefab: sekmede
    } else if (isText(ext)) {
        m_code.openFile(path);
        m_showCode = true;
        m_focusCodePanel = true;
    } else if (m_assets.reveal(full)) {
        m_focusProjectPanel = true;
        m_status = "Proje panelinde: " + rel;
    } else {
        m_status = "Açılamadı: " + rel;
    }
}

void EditorApp::drawQuickOpen() {
    const char* kTitle = "Hızlı Aç";
    if (m_openQuickOpen) {
        m_quickFilter[0] = '\0';
        m_quickSelection = 0;
        m_quickFiles = m_hasProject ? TextSearch::listProjectFiles(fs::path(m_projectRoot)) : std::vector<std::string>{};
        ImGui::OpenPopup(kTitle);
        m_openQuickOpen = false;
    }
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.38f));
    ImGui::SetNextWindowSize(ImVec2(std::min(620.f, viewport->WorkSize.x - 32.f),
                                    std::min(440.f, viewport->WorkSize.y - 32.f)), ImGuiCond_Appearing);
    bool open = true;
    if (!ImGui::BeginPopupModal(kTitle, &open, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings)) return;
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1.f);
    if (ImGui::InputTextWithHint("##quick", "Dosya adı (örn. oyuncu, level1)  •  @ ile sahnedeki nesne",
                                 m_quickFilter, sizeof(m_quickFilter)))
        m_quickSelection = 0;

    // Sonuçlar: (puan, gösterilen, açılacak dosya ya da nesne).
    struct Row { int score; std::string label; std::string file; entt::entity entity = entt::null; };
    std::vector<Row> rows;
    const std::string query = m_quickFilter;
    if (!query.empty() && query[0] == '@') {
        if (m_editScene) {
            auto& reg = m_editScene->getRegistry();
            const std::string q = query.substr(1);
            for (const entt::entity e : reg.view<TagComponent>()) {
                std::string path;
                for (entt::entity n = e; n != entt::null; n = Hierarchy::parent(reg, n))
                    path = reg.get<TagComponent>(n).name + (path.empty() ? "" : "/" + path);
                const int score = TextSearch::fuzzyScore(q, path);
                if (score >= 0) rows.push_back({ score, path, {}, e });
            }
        }
    } else {
        for (const std::string& f : m_quickFiles) {
            const int score = TextSearch::fuzzyScore(query, f);
            if (score >= 0) rows.push_back({ score, f, f });
        }
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.score > b.score; });
    if (rows.size() > 60) rows.resize(60);
    const bool keyNav = ImGui::IsKeyPressed(ImGuiKey_DownArrow, true) || ImGui::IsKeyPressed(ImGuiKey_UpArrow, true);
    if (!rows.empty()) {
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true))
            m_quickSelection = std::min(m_quickSelection + 1, static_cast<int>(rows.size()) - 1);
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true)) m_quickSelection = std::max(m_quickSelection - 1, 0);
    }
    m_quickSelection = std::clamp(m_quickSelection, 0, std::max(0, static_cast<int>(rows.size()) - 1));

    ImGui::Spacing();
    ImGui::BeginChild("##quick_results", ImVec2(0.f, -34.f), false);
    int chosen = -1;
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        const Row& r = rows[static_cast<std::size_t>(i)];
        ImGui::PushID(i);
        const fs::path p = fs::u8path(r.label);
        const std::string name = r.entity != entt::null ? p.filename().u8string() : p.filename().u8string();
        const EditorUI::Icon icon = r.entity != entt::null ? EditorUI::Icon::Box
                                  : AssetPanel::isSceneFile((fs::path(m_projectRoot) / p).string()) ? EditorUI::Icon::Scene
                                  : isScriptSource(lowerExtension(p)) || isScriptHeader(lowerExtension(p)) ? EditorUI::Icon::Code
                                  : EditorUI::Icon::File;
        if (EditorUI::RowSelectable("##row", name.c_str(), i == m_quickSelection, &icon)) chosen = i;
        if (ImGui::IsItemHovered()) m_quickSelection = i;
        const std::string dir = p.parent_path().generic_u8string();
        EditorUI::RowTrailingText(dir.c_str());
        ImGui::PopID();
        if (i == m_quickSelection && keyNav && !ImGui::IsItemVisible()) ImGui::SetScrollHereY(0.5f);   // klavyeyle gezerken görünür kalsın
    }
    if (rows.empty()) {
        ImGui::Spacing();
        ImGui::TextDisabled(m_hasProject ? "Eşleşen yok." : "Önce bir proje aç.");
    }
    ImGui::EndChild();
    if (!rows.empty() && ImGui::IsKeyPressed(ImGuiKey_Enter, false)) chosen = m_quickSelection;
    ImGui::TextDisabled("↑↓ seç  •  Enter aç  •  @ nesne  •  Esc kapat");
    if (chosen >= 0 || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();

    if (chosen < 0) return;
    const Row& r = rows[static_cast<std::size_t>(chosen)];
    if (r.entity != entt::null) {
        if (m_editScene && m_editScene->getRegistry().valid(r.entity) && !m_playing) {
            m_selected = r.entity;
            focusSelected();
        }
    } else {
        openProjectFile(r.file);
    }
}

void EditorApp::drawFindInFiles() {
    if (!m_showFindInFiles) return;
    ImGui::SetNextWindowSize(ImVec2(620.f, 420.f), ImGuiCond_FirstUseEver);
    if (m_focusFindInFiles) ImGui::SetNextWindowFocus();
    if (!ImGui::Begin("Dosyalarda Ara", &m_showFindInFiles)) {
        ImGui::End();
        return;
    }
    const auto& pal = EditorTheme::pal();
    if (m_focusFindInFiles) {
        ImGui::SetKeyboardFocusHere();
        m_focusFindInFiles = false;
    }
    ImGui::SetNextItemWidth(-140.f);
    const bool enter = ImGui::InputTextWithHint("##findfiles", "Projede aranacak metin (Enter)", m_findFilesQuery,
                                                sizeof(m_findFilesQuery), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    const bool caseChanged = ImGui::Checkbox("Aa", &m_findFilesCase);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Büyük/küçük harf duyarlı");
    ImGui::SameLine();
    if ((ImGui::Button("Ara", ImVec2(-1.f, 0.f)) || enter || (caseChanged && !m_findFilesDone.empty())) && m_hasProject) {
        m_findFilesHits = TextSearch::searchFiles(fs::path(m_projectRoot), m_findFilesQuery, m_findFilesCase);
        m_findFilesDone = m_findFilesQuery;
    }
    if (!m_findFilesDone.empty())
        ImGui::TextColored(pal.textDim, "\"%s\": %zu sonuç%s", m_findFilesDone.c_str(), m_findFilesHits.size(),
                           m_findFilesHits.size() >= 500 ? " (ilk 500)" : "");
    ImGui::BeginChild("##findfiles_results");
    std::string lastFile;
    for (std::size_t i = 0; i < m_findFilesHits.size(); ++i) {
        const TextSearch::FileHit& h = m_findFilesHits[i];
        if (h.path != lastFile) {   // dosya başlığı
            ImGui::TextColored(pal.accent, "%s", h.path.c_str());
            lastFile = h.path;
        }
        ImGui::PushID(static_cast<int>(i));
        char label[64];
        std::snprintf(label, sizeof(label), "%5d", h.line);
        if (ImGui::Selectable(label, false, ImGuiSelectableFlags_SpanAllColumns)) {
            m_code.openFileAt((fs::path(m_projectRoot) / fs::u8path(h.path)).string(), h.line, h.column);
            m_showCode = true;
            m_focusCodePanel = true;
        }
        ImGui::SameLine(64.f);
        ImGui::TextUnformatted(h.snippet.c_str());
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::End();
}
