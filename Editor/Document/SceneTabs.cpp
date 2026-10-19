#include "Editor/App/EditorApp.h"
#include "Editor/UI/EditorTheme.h"
#include "Core/FileUtil.h"
#include "Scene/SceneSerializer.h"
#include <imgui.h>
#include <algorithm>
#include <filesystem>
#include <utility>
#include "Editor/App/EditorAppInternal.h"

// ════════════════════════════════════════════════════════════════════════════
//  EditorApp — sahne sekmeleri (C2.3): birden çok sahne/prefab açık, her biri
//  kendi geçmişi, seçimi ve görünümüyle. Etkin sekme EditorApp üyelerinde
//  yaşar; m_tabs[m_activeTab] o sırada eskidir ve takasta güncellenir.
// ════════════════════════════════════════════════════════════════════════════
using namespace EditorAppInternal;

namespace {
bool samePath(const std::string& a, const std::string& b) {
    if (a.empty() || b.empty()) return false;
    std::error_code ec;
    const auto ca = std::filesystem::weakly_canonical(std::filesystem::u8path(a), ec);
    const auto cb = std::filesystem::weakly_canonical(std::filesystem::u8path(b), ec);
    return ca == cb;
}
} // namespace

void EditorApp::ensureSceneTabs() {
    if (!m_tabs.empty()) return;
    SceneTab t;
    t.id = m_nextTabId++;
    m_tabs.push_back(std::move(t));
    m_activeTab = 0;
}

void EditorApp::stashActiveTab() {
    ensureSceneTabs();
    SceneTab& t = m_tabs[static_cast<std::size_t>(m_activeTab)];
    t.scene = m_editScene;
    t.path = m_scenePath;
    t.history = std::move(m_history);
    t.dirty = m_dirty;
    t.selected = m_selected;
    t.selection = m_selection;
    t.camPos = m_camPos;
    t.zoom = m_zoom;
}

void EditorApp::restoreSceneTab(int index) {
    SceneTab& t = m_tabs[static_cast<std::size_t>(index)];
    m_activeTab = index;
    m_animation.reset();   // önizleme sekmenin sahnesine aitti
    m_editScene = t.scene;
    m_scenePath = t.path;
    m_history = std::move(t.history);
    m_selected = t.selected;
    m_selection = t.selection;
    m_camPos = t.camPos;
    m_zoom = t.zoom;
    m_boxSelecting = false;
    m_tabSelectRequest = true;
    markDirty(t.dirty);
}

void EditorApp::switchSceneTab(int index) {
    ensureSceneTabs();
    if (m_playing || index == m_activeTab || index < 0 || index >= static_cast<int>(m_tabs.size())) return;
    m_animation.endPreview(m_editScene.get());
    stashActiveTab();
    restoreSceneTab(index);
    m_status = "Sekme: " + relativeToProject(m_scenePath);
}

int EditorApp::findSceneTab(const std::string& path) const {
    for (std::size_t i = 0; i < m_tabs.size(); ++i) {
        const std::string& p = static_cast<int>(i) == m_activeTab ? m_scenePath : m_tabs[i].path;
        if (samePath(p, path)) return static_cast<int>(i);
    }
    if (m_tabs.empty() && samePath(m_scenePath, path)) return 0;
    return -1;
}

void EditorApp::openSceneTab(const std::string& path) {
    ensureSceneTabs();
    if (const int found = findSceneTab(path); found >= 0) {
        switchSceneTab(found);
        return;
    }
    // Değişmemiş, diske hiç yazılmamış sahne (ilk boş sahne) sekme açtırmaz.
    std::error_code ec;
    if (!m_dirty && !std::filesystem::is_regular_file(std::filesystem::u8path(m_scenePath), ec)) {
        openScene(path, /*force=*/true);
        return;
    }
    m_animation.endPreview(m_editScene.get());
    const int previous = m_activeTab;
    stashActiveTab();
    SceneTab fresh;
    fresh.id = m_nextTabId++;
    m_tabs.push_back(std::move(fresh));
    m_activeTab = static_cast<int>(m_tabs.size()) - 1;
    m_dirty = false;
    m_zoom = 1.f;
    openScene(path, /*force=*/true);
    if (m_editScene != m_tabs[static_cast<std::size_t>(previous)].scene) {
        m_tabSelectRequest = true;
        return;
    }
    // Açılamadı (openScene sahneyi değiştirmedi): yeni sekme geri alınır.
    const std::string status = m_status;
    m_tabs.pop_back();
    restoreSceneTab(previous);
    m_status = status;
}

bool EditorApp::saveSceneTab(int index) {
    if (index == m_activeTab) {
        saveScene();
        return !m_dirty;
    }
    SceneTab& t = m_tabs[static_cast<std::size_t>(index)];
    if (!t.scene || !SceneSerializer::serialize(*t.scene, t.path)) return false;
    t.history.markSaved(*t.scene);
    t.dirty = false;
    std::error_code ec;
    if (const auto autosave = autosavePath(t.path); !autosave.empty()) std::filesystem::remove(autosave, ec);
    return true;
}

void EditorApp::requestCloseSceneTab(int index) {
    if (m_playing || index < 0 || index >= static_cast<int>(m_tabs.size())) return;
    const bool dirty = index == m_activeTab ? m_dirty : m_tabs[static_cast<std::size_t>(index)].dirty;
    if (dirty) {
        m_closeTabId = m_tabs[static_cast<std::size_t>(index)].id;
        m_openCloseTabPopup = true;
        return;
    }
    closeSceneTab(index);
}

void EditorApp::closeSceneTab(int index) {
    if (index < 0 || index >= static_cast<int>(m_tabs.size())) return;
    if (m_tabs.size() == 1) {   // son sekme: boş sahneye döner
        loadBlankScene();
        return;
    }
    if (index == m_activeTab) {
        m_animation.endPreview(m_editScene.get());
        m_tabs.erase(m_tabs.begin() + index);
        restoreSceneTab(std::min(index, static_cast<int>(m_tabs.size()) - 1));
    } else {
        m_tabs.erase(m_tabs.begin() + index);
        if (index < m_activeTab) --m_activeTab;
    }
}

bool EditorApp::anySceneDirty() const {
    if (m_dirty) return true;
    for (std::size_t i = 0; i < m_tabs.size(); ++i)
        if (static_cast<int>(i) != m_activeTab && m_tabs[i].dirty) return true;
    return false;
}

bool EditorApp::saveAllScenes() {
    bool ok = true;
    for (std::size_t i = 0; i < m_tabs.size(); ++i) {
        const int index = static_cast<int>(i);
        const bool dirty = index == m_activeTab ? m_dirty : m_tabs[i].dirty;
        if (dirty) ok = saveSceneTab(index) && ok;
    }
    if (m_tabs.empty() && m_dirty) {
        saveScene();
        ok = !m_dirty;
    }
    return ok;
}

void EditorApp::clearAllAutosaves() {
    clearAutosave();
    for (std::size_t i = 0; i < m_tabs.size(); ++i) {
        if (static_cast<int>(i) == m_activeTab) continue;
        std::error_code ec;
        if (const auto autosave = autosavePath(m_tabs[i].path); !autosave.empty()) std::filesystem::remove(autosave, ec);
    }
}

void EditorApp::resetSceneTabs() {
    m_tabs.clear();
    m_activeTab = 0;
}

// Sahne görünümünün üstünde: iki ya da daha çok sahne açıkken sekmeler.
void EditorApp::drawSceneTabs() {
    if (m_tabs.size() < 2) return;
    const auto& pal = EditorTheme::pal();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.f, 4.f));
    ImGui::PushStyleColor(ImGuiCol_Tab, EditorTheme::alpha(pal.bg1, 0.55f));
    ImGui::PushStyleColor(ImGuiCol_TabHovered, EditorTheme::alpha(pal.accent, 0.28f));
    ImGui::PushStyleColor(ImGuiCol_TabSelected, EditorTheme::alpha(pal.accent, 0.18f));
    ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline, pal.accent);
    ImGui::PushStyleColor(ImGuiCol_TabDimmed, EditorTheme::alpha(pal.bg1, 0.55f));
    ImGui::PushStyleColor(ImGuiCol_TabDimmedSelected, EditorTheme::alpha(pal.accent, 0.18f));
    ImGui::PushStyleColor(ImGuiCol_TabDimmedSelectedOverline, pal.accent);
    ImGui::BeginDisabled(m_playing);   // oynarken sahne değişmez
    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + 6.f, ImGui::GetCursorPosY() + 2.f));
    if (ImGui::BeginTabBar("##scene_tabs", ImGuiTabBarFlags_FittingPolicyScroll | ImGuiTabBarFlags_NoTooltip)) {
        int closeRequest = -1, selectRequest = -1;
        for (std::size_t i = 0; i < m_tabs.size(); ++i) {
            const int index = static_cast<int>(i);
            const bool active = index == m_activeTab;
            const std::string& path = active ? m_scenePath : m_tabs[i].path;
            std::string name = std::filesystem::u8path(path).filename().u8string();
            if (name.size() > 5 && name.compare(name.size() - 5, 5, ".json") == 0) name.resize(name.size() - 5);
            if (name.empty()) name = "Yeni sahne";
            const bool dirty = active ? m_dirty : m_tabs[i].dirty;
            ImGuiTabItemFlags flags = dirty ? ImGuiTabItemFlags_UnsavedDocument : 0;
            if (active && m_tabSelectRequest) flags |= ImGuiTabItemFlags_SetSelected;
            bool open = true;
            const std::string label = name + "###scenetab" + std::to_string(m_tabs[i].id);
            if (ImGui::BeginTabItem(label.c_str(), &open, flags)) {
                if (!active && !m_tabSelectRequest) selectRequest = index;
                ImGui::EndTabItem();
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                ImGui::SetTooltip("%s%s", relativeToProject(path).c_str(), dirty ? "\nKaydedilmemiş değişiklik var." : "");
            if (!open) closeRequest = index;
        }
        m_tabSelectRequest = false;
        ImGui::EndTabBar();
        if (closeRequest >= 0) requestCloseSceneTab(closeRequest);
        else if (selectRequest >= 0) switchSceneTab(selectRequest);
    }
    ImGui::EndDisabled();
    ImGui::PopStyleColor(7);
    ImGui::PopStyleVar();
}

void EditorApp::drawCloseTabPopup() {
    const char* kTitle = "Sekme kapatılsın mı?";
    if (m_openCloseTabPopup) { ImGui::OpenPopup(kTitle); m_openCloseTabPopup = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    int index = -1;
    for (std::size_t i = 0; i < m_tabs.size(); ++i)
        if (m_tabs[i].id == m_closeTabId) index = static_cast<int>(i);
    if (index < 0) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    const std::string& path = index == m_activeTab ? m_scenePath : m_tabs[static_cast<std::size_t>(index)].path;
    ImGui::Text("\"%s\" sahnesinde kaydedilmemiş değişiklikler var.",
                std::filesystem::u8path(path).filename().u8string().c_str());
    ImGui::Spacing();
    if (ImGui::Button("Kaydet ve kapat", ImVec2(140, 0))) {
        if (saveSceneTab(index)) {
            closeSceneTab(index);
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Kaydetmeden kapat", ImVec2(150, 0))) {
        std::error_code ec;   // değişiklikler bilerek atıldı: kurtarma önerilmesin
        if (const auto autosave = autosavePath(path); !autosave.empty()) std::filesystem::remove(autosave, ec);
        if (index == m_activeTab) markDirty(false);
        closeSceneTab(index);
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("İptal", ImVec2(90, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}
