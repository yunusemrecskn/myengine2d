#define _CRT_SECURE_NO_WARNINGS
#include "Editor/SceneHierarchyPanel.h"
#include "Editor/EditorWidgets.h"
#include "Editor/EditorTheme.h"
#include "Editor/EntityTemplates.h"
#include "Scene/Scene.h"
#include "Scene/SceneSerializer.h"
#include "ECS/Components.h"
#include "Renderer/Renderer2D.h"
#include <imgui.h>
#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <vector>
#include <string>

namespace {

// Boş durumları yalnız metinle bırakmak geniş dock'larda kaybolmuş/yarım bir
// panel hissi veriyordu. Küçük, tema uyumlu bir vektör illüstrasyon ve kısa bir
// yönlendirme panelin amacını ilk bakışta anlatır.
void drawHierarchyEmptyState(EditorUI::Icon icon, const char* title,
                             const char* hintLine1, const char* hintLine2) {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    if (avail.x <= 1.f || avail.y <= 1.f) return;

    const auto& pal = EditorTheme::pal();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    constexpr float blockHeight = 112.f;
    const float top = origin.y + std::max(10.f, (avail.y - blockHeight) * 0.42f);
    const ImVec2 center(origin.x + avail.x * 0.5f, top + 25.f);

    ImVec4 halo = pal.accent; halo.w = 0.10f;
    ImVec4 ring = pal.accent; ring.w = 0.34f;
    dl->AddCircleFilled(center, 23.f, EditorTheme::U32(halo));
    dl->AddCircle(center, 23.f, EditorTheme::U32(ring), 0, 1.f);
    EditorUI::DrawIcon(dl, icon, center, 10.f,
                       EditorTheme::U32(pal.accent), 1.8f);

    auto centeredText = [&](const char* text, float y, ImU32 color) {
        if (!text || !text[0]) return;
        const ImVec2 size = ImGui::CalcTextSize(text);
        dl->AddText(ImVec2(origin.x + std::max(0.f, (avail.x - size.x) * 0.5f), y),
                    color, text);
    };
    centeredText(title, top + 56.f, EditorTheme::U32(pal.text));
    centeredText(hintLine1, top + 78.f, EditorTheme::U32(pal.textDim));
    centeredText(hintLine2, top + 96.f, EditorTheme::U32(pal.textDim));

}

} // namespace

// ════════════════════════════════════════════════════════════════════════════
void SceneHierarchyPanel::draw(Scene* scene, entt::entity& selected, bool* structuralChange) {
    ImGui::Begin("Hiyerarşi");

    if (!scene) {
        drawHierarchyEmptyState(EditorUI::Icon::Monitor, "Sahne hazır değil",
                                "Bir sahne açıldığında nesneler", "bu panelde görünecek.");
        ImGui::End();
        return;
    }
    auto& reg = scene->getRegistry();
    auto markChanged = [&] { if (structuralChange) *structuralChange = true; };

    // Hazır nesne menüsü: + düğmesi ve boş alana sağ tık aynı listeyi açar.
    auto drawCreateMenu = [&] {
        EntityTemplates::Kind kind{};
        if (EntityTemplates::drawMenu(kind)) {
            selected = EntityTemplates::create(*scene, kind, spawnPosition);
            markChanged();
        }
    };

    // ── Arama + ekle ────────────────────────────────────────────────────
    const float availableWidth = ImGui::GetContentRegionAvail().x;
    const float createWidth = ImGui::GetFrameHeight() + 6.f;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetNextItemWidth(std::max(1.f, availableWidth - createWidth - spacing));
    ImGui::InputTextWithHint("##hierfilter", "Nesne ara...", m_filter, sizeof(m_filter));
    ImGui::SameLine();
    const ImVec2 plusPos = ImGui::GetCursorScreenPos();
    if (EditorUI::ToolButton("##hier_create", EditorUI::Icon::Plus, false, true,
                             "Nesne ekle", ImVec2(createWidth, ImGui::GetFrameHeight()))) {
        ImGui::SetNextWindowPos(ImVec2(plusPos.x, plusPos.y + ImGui::GetFrameHeight() + 4.f));
        ImGui::OpenPopup("##create_entity");
    }
    if (ImGui::BeginPopup("##create_entity")) {
        drawCreateMenu();
        ImGui::EndPopup();
    }

    std::string needle = m_filter;
    std::transform(needle.begin(), needle.end(), needle.begin(), ::tolower);
    ImGui::Spacing();

    entt::entity toDelete = entt::null;
    entt::entity toDuplicate = entt::null;
    auto view = reg.view<TagComponent>();
    int shown = 0;
    for (auto e : view) {
        auto& tag = view.get<TagComponent>(e);
        if (!needle.empty()) {
            std::string low = tag.name;
            std::transform(low.begin(), low.end(), low.begin(), ::tolower);
            if (low.find(needle) == std::string::npos) continue;
        }
        ++shown;
        ImGui::PushID((int)(uint32_t)e);
        const bool isSel = (selected == e);

        // Yerinde yeniden adlandırma
        if (m_renaming == e) {
            if (m_focusRename) { ImGui::SetKeyboardFocusHere(); m_focusRename = false; }
            ImGui::SetNextItemWidth(-FLT_MIN);
            const bool done = ImGui::InputText("##rename", m_renameBuf, sizeof(m_renameBuf),
                                               ImGuiInputTextFlags_EnterReturnsTrue |
                                               ImGuiInputTextFlags_AutoSelectAll);
            if (done || ImGui::IsItemDeactivated()) {
                if (m_renameBuf[0] != '\0' && tag.name != m_renameBuf) {
                    tag.name = m_renameBuf;
                    markChanged();
                }
                m_renaming = entt::null;
            }
            ImGui::PopID();
            continue;
        }

        EditorUI::Icon icon = EditorUI::Icon::Box;
        if      (reg.all_of<CameraComponent>(e))          icon = EditorUI::Icon::Camera;
        else if (reg.all_of<TilemapComponent>(e))         icon = EditorUI::Icon::Grid;
        else if (reg.all_of<ParticleEmitterComponent>(e)) icon = EditorUI::Icon::Spark;
        else if (reg.all_of<TextComponent>(e))            icon = EditorUI::Icon::Text;
        else if (reg.all_of<SpriteComponent>(e))          icon = EditorUI::Icon::Scene;
        else if (reg.all_of<AudioSourceComponent>(e))     icon = EditorUI::Icon::Sound;

        if (EditorUI::RowSelectable("##row", tag.name.c_str(), isSel, &icon))
            selected = e;
        const bool startRename =
            (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) ||
            (isSel && ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_F2, false));

        // Sağda grup rozetleri: nesnenin ait olduğu kümeler.
        if (const auto* gc = reg.try_get<GroupComponent>(e); gc && !gc->groups.empty()) {
            std::string trailing;
            for (const std::string& g : gc->groups) {
                if (!trailing.empty()) trailing += " · ";
                trailing += g;
            }
            EditorUI::RowTrailingText(trailing.c_str());
        }

        bool renameFromMenu = false;
        if (ImGui::BeginPopupContextItem()) {
            selected = e;
            if (ImGui::MenuItem("Yeniden adlandır", "F2")) renameFromMenu = true;
            if (ImGui::MenuItem("Çoğalt", "Ctrl+D")) toDuplicate = e;
            ImGui::Separator();
            if (ImGui::MenuItem("Sil", "Del")) toDelete = e;
            ImGui::EndPopup();
        }
        if (startRename || renameFromMenu) {
            m_renaming = e;
            m_focusRename = true;
            std::snprintf(m_renameBuf, sizeof(m_renameBuf), "%s", tag.name.c_str());
        }
        ImGui::PopID();
    }

    if (shown == 0) {
        if (needle.empty())
            drawHierarchyEmptyState(EditorUI::Icon::Box, "Sahne boş",
                                    "+ düğmesiyle ya da sahnede", "sağ tıklayarak nesne ekle.");
        else
            drawHierarchyEmptyState(EditorUI::Icon::Crosshair, "Sonuç bulunamadı",
                                    "Arama metnini değiştirin", "veya temizleyin.");
    }

    // Boş alana sağ tık → hazır nesneler
    if (ImGui::BeginPopupContextWindow("##hierarchy_ctx",
            ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
        drawCreateMenu();
        ImGui::EndPopup();
    }

    if (toDuplicate != entt::null) {
        entt::entity h = SceneSerializer::duplicateEntity(*scene, toDuplicate);
        if (h != entt::null) { selected = h; markChanged(); }
    }
    if (toDelete != entt::null) {
        if (selected == toDelete) selected = entt::null;
        scene->destroyEntity(Entity(toDelete, scene));
        markChanged();
    }

    ImGui::End();
}
