#include "Editor/Panels/SceneHierarchyPanel.h"
#include <unordered_map>
#include "Editor/UI/EditorWidgets.h"
#include "Editor/UI/EditorTheme.h"
#include "Editor/Content/EntityTemplates.h"
#include "Editor/App/Selection.h"
#include "Editor/UI/ComponentIcons.h"
#include "Scene/Scene.h"
#include "Scene/SceneSerializer.h"
#include "Scene/Hierarchy.h"
#include "Scene/Components/Components.h"
#include "Renderer/Renderer2D.h"
#include <imgui.h>
#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <cstring>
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
//  Bir çizimin ortak durumu: satırlar ertelenmiş işleri buraya yazar; ağaç
//  çizilirken registry'yi değiştirmemek için işler kare sonunda uygulanır.
// ════════════════════════════════════════════════════════════════════════════
struct SceneHierarchyPanel::Frame {
    Scene*          scene = nullptr;
    entt::registry* reg = nullptr;
    entt::entity*   selected = nullptr;
    Selection*      selection = nullptr;   // çoklu seçim (yoksa tekli)
    std::string     needle;
    int             shown = 0;
    entt::entity    toDelete = entt::null;
    entt::entity    toDuplicate = entt::null;
    entt::entity    toUnparent = entt::null;
    entt::entity    toUnpack = entt::null;
    // Sürükle-bırak: dragged → target (entt::null = köke), index (-1 = sona).
    entt::entity    dragged = entt::null;
    entt::entity    dropParent = entt::null;
    int             dropIndex = -1;
    bool            dropRequested = false;
    // "Alt nesne ekle": ebeveyn + şablon
    entt::entity    addChildTo = entt::null;
    EntityTemplates::Kind addKind{};
};

namespace {
constexpr float kIndent = 16.f;       // derinlik başına girinti
constexpr const char* kDragPayload = "HIER_ENTITY";
} // namespace

void SceneHierarchyPanel::drawNode(Frame& f, entt::entity e, int depth) {
    auto& reg = *f.reg;
    if (!reg.valid(e)) return;
    // Prefab'dan gelen iç nesneler gösterilmez: örnek tek bir düğümdür.
    if (reg.all_of<PrefabPartComponent>(e)) return;
    auto& tag = reg.get<TagComponent>(e);
    const auto& kids = Hierarchy::children(reg, e);
    const bool filtering = !f.needle.empty();
    const auto* instance = reg.try_get<PrefabInstanceComponent>(e);
    const bool hasKids = !filtering &&
        std::any_of(kids.begin(), kids.end(), [&](entt::entity c) {
            return reg.valid(c) && !reg.all_of<PrefabPartComponent>(c);
        });
    const bool collapsed = m_collapsed.count(static_cast<std::uint32_t>(e)) != 0;

    bool matches = true;
    if (filtering) {
        std::string low = tag.name;
        std::transform(low.begin(), low.end(), low.begin(), ::tolower);
        matches = low.find(f.needle) != std::string::npos;
    }

    if (matches) {
        ++f.shown;
        m_order.push_back(e);
        ImGui::PushID(static_cast<int>(static_cast<std::uint32_t>(e)));
        const bool isSel = (*f.selected == e) || (f.selection && f.selection->contains(e));
        const float indent = filtering ? 0.f : static_cast<float>(depth) * kIndent + kIndent;

        if (m_renaming == e) {
            // Yerinde yeniden adlandırma
            if (m_focusRename) { ImGui::SetKeyboardFocusHere(); m_focusRename = false; }
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + indent);
            ImGui::SetNextItemWidth(-FLT_MIN);
            const bool done = ImGui::InputText("##rename", m_renameBuf, sizeof(m_renameBuf),
                                               ImGuiInputTextFlags_EnterReturnsTrue |
                                               ImGuiInputTextFlags_AutoSelectAll);
            if (done || ImGui::IsItemDeactivated()) {
                if (m_renameBuf[0] != '\0' && tag.name != m_renameBuf) {
                    // Kardeşte aynı ad varsa numaralanır ("Coin" → "Coin 2").
                    tag.name = Hierarchy::uniqueName(reg, Hierarchy::parent(reg, e), m_renameBuf, e);
                    m_renamed = true;   // değişiklik kare sonunda bildirilir
                }
                m_renaming = entt::null;
            }
        } else {
            const EditorUI::Icon icon = instance ? EditorUI::Icon::Copy : ComponentIcons::forEntity(reg, e);
            const auto& palRow = EditorTheme::pal();
            const ImU32 iconColor = !instance ? 0u
                : instance->missing ? IM_COL32(236, 96, 88, 255)
                                    : EditorTheme::U32(palRow.accent2);
            const bool clicked = EditorUI::RowSelectable("##row", tag.name.c_str(), isSel, &icon,
                                                         iconColor, indent);
            const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
            const float cy = (mn.y + mx.y) * 0.5f;
            // Adın bittiği yer (simge + ad); sağdaki rozetler buna binmez.
            const float nameEnd = mn.x + indent + 30.f + ImGui::CalcTextSize(tag.name.c_str()).x;
            const bool duplicateName = m_duplicateNames.count(static_cast<std::uint32_t>(e)) != 0;
            if (duplicateName) {
                // Kardeşiyle aynı ad: adın sağında ikinci renkte işaret.
                const auto& palDup = EditorTheme::pal();
                const float textX = nameEnd + 8.f;
                ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(textX, cy), 3.5f,
                                                            EditorTheme::U32(palDup.accent2));
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                    ImGui::SetTooltip("Aynı ebeveynde bu adda başka nesne var.\n"
                                      "find(\"%s\") hangisini bulacağını bilemez.", tag.name.c_str());
            }

            // Açma/kapama oku (girintinin içinde)
            const ImVec2 arrowC(mn.x + 8.f + indent - kIndent * 0.5f, cy);
            bool arrowClicked = false;
            if (hasKids) {
                const auto& pal = EditorTheme::pal();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const bool overArrow = ImGui::IsMouseHoveringRect(
                    ImVec2(arrowC.x - 7.f, mn.y), ImVec2(arrowC.x + 7.f, mx.y));
                const ImU32 col = EditorTheme::U32(overArrow ? pal.text : pal.textDim);
                if (collapsed) {   // sağa bakan ok
                    dl->AddTriangleFilled(ImVec2(arrowC.x - 2.f, cy - 4.f),
                                          ImVec2(arrowC.x + 3.f, cy),
                                          ImVec2(arrowC.x - 2.f, cy + 4.f), col);
                } else {           // aşağı bakan ok
                    dl->AddTriangleFilled(ImVec2(arrowC.x - 4.f, cy - 2.f),
                                          ImVec2(arrowC.x + 4.f, cy - 2.f),
                                          ImVec2(arrowC.x, cy + 3.f), col);
                }
                arrowClicked = overArrow && clicked;
                if (arrowClicked) {
                    if (collapsed) m_collapsed.erase(static_cast<std::uint32_t>(e));
                    else m_collapsed.insert(static_cast<std::uint32_t>(e));
                }
            }
            // Görünürlük gözü (C1.1): gizli/kapalı nesnede hep, diğerlerinde üzerine
            // gelince görünür; tıklamak gizler/gösterir (seçimi değiştirmez).
            bool eyeClicked = false;
            {
                const auto* st = reg.try_get<EntityStateComponent>(e);
                const bool selfVisible = !st || st->visible;
                const bool shownInTree = f.scene && f.scene->isVisibleInTree(e);
                const ImVec2 eyeC(mx.x - 14.f, cy);
                const bool overEye = ImGui::IsMouseHoveringRect(ImVec2(eyeC.x - 10.f, mn.y), ImVec2(eyeC.x + 10.f, mx.y));
                const auto& palEye = EditorTheme::pal();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                if (!shownInTree)   // soluk satır: çizilmiyor
                    dl->AddRectFilled(mn, mx, EditorTheme::U32(EditorTheme::alpha(palEye.bg1, 0.45f)));
                if (!selfVisible || overEye || ImGui::IsItemHovered())
                    EditorUI::DrawIcon(dl, selfVisible ? EditorUI::Icon::Eye : EditorUI::Icon::EyeOff, eyeC, 6.f,
                                       EditorTheme::U32(overEye ? palEye.text : palEye.textDim), 1.4f);
                if (overEye && clicked && f.scene) {
                    f.scene->setVisible(e, !selfVisible);
                    eyeClicked = true;
                    m_renamed = true;   // sahne değişti: kare sonunda bildirilir
                }
                if (overEye && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                    ImGui::SetTooltip(selfVisible ? "Gizle (yalnız çizim)" : "Göster");
            }
            if (clicked && !arrowClicked && !eyeClicked) {
                const ImGuiIO& io = ImGui::GetIO();
                if (f.selection && (io.KeyCtrl || io.KeySuper)) {
                    f.selection->toggle(*f.selected, e);
                    m_anchor = e;
                } else if (f.selection && io.KeyShift && m_anchor != entt::null) {
                    // Geçen karenin satır sırasında çapa ile bu satır arası.
                    const auto a = std::find(m_prevOrder.begin(), m_prevOrder.end(), m_anchor);
                    const auto b = std::find(m_prevOrder.begin(), m_prevOrder.end(), e);
                    if (a != m_prevOrder.end() && b != m_prevOrder.end()) {
                        std::vector<entt::entity> range(std::min(a, b), std::max(a, b) + 1);
                        *f.selected = e;
                        f.selection->set(*f.selected, range);
                    } else {
                        *f.selected = e;
                    }
                } else {
                    *f.selected = e;
                    m_anchor = e;
                }
            }

            const bool startRename =
                (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) ||
                (isSel && ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_F2, false));

            // Sağda: prefab bilgisi ya da grup rozetleri.
            if (instance) {
                EditorUI::RowTrailingText(instance->missing ? "prefab kayıp" : "prefab",
                                          nameEnd + (duplicateName ? 24.f : 12.f));
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
                    ImGui::SetTooltip("Prefab örneği: %s%s", instance->source.c_str(),
                                      instance->missing ? "\nKaynak dosya bulunamadı." :
                                      "\nİçini düzenlemek için sağ tık > Prefab'ı aç.");
            } else if (const auto* gc = reg.try_get<GroupComponent>(e); gc && !gc->groups.empty()) {
                std::string trailing;
                for (const std::string& g : gc->groups) {
                    if (!trailing.empty()) trailing += " · ";
                    trailing += g;
                }
                EditorUI::RowTrailingText(trailing.c_str(), nameEnd + (duplicateName ? 24.f : 12.f));
            }

            // ── Sürükle: satırı taşı ────────────────────────────────────
            if (ImGui::BeginDragDropSource()) {
                const std::uint32_t id = static_cast<std::uint32_t>(e);
                ImGui::SetDragDropPayload(kDragPayload, &id, sizeof(id));
                ImGui::TextUnformatted(tag.name.c_str());
                ImGui::EndDragDropSource();
            }
            // ── Bırak: üst/alt kenar → kardeş, orta → çocuk ─────────────
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload(
                        kDragPayload, ImGuiDragDropFlags_AcceptBeforeDelivery |
                                      ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
                    entt::entity dragged = entt::null;
                    std::memcpy(&dragged, pl->Data, sizeof(std::uint32_t));
                    const float my = ImGui::GetIO().MousePos.y;
                    const float h = mx.y - mn.y;
                    const entt::entity parent = Hierarchy::parent(reg, e);
                    const bool before = my < mn.y + h * 0.25f;
                    const bool after = my > mx.y - h * 0.25f && !(hasKids && !collapsed);
                    const bool valid = dragged != e && reg.valid(dragged) &&
                                       !Hierarchy::isAncestorOrSelf(reg, dragged, e);
                    const auto& pal = EditorTheme::pal();
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    const ImU32 lineCol = EditorTheme::U32(pal.accent);
                    entt::entity targetParent = e;
                    int targetIndex = -1;
                    if ((before || after) && valid) {
                        // Kardeş: aynı ebeveynde, bu satırın önüne/arkasına.
                        targetParent = parent;
                        if (parent != entt::null) {
                            const auto& sib = Hierarchy::children(reg, parent);
                            const auto it = std::find(sib.begin(), sib.end(), e);
                            targetIndex = static_cast<int>(it - sib.begin()) + (after ? 1 : 0);
                        }
                        const float y = before ? mn.y : mx.y;
                        dl->AddLine(ImVec2(mn.x + indent, y), ImVec2(mx.x, y), lineCol, 2.f);
                    } else if (valid) {
                        dl->AddRect(mn, mx, lineCol, 6.f, 0, 2.f);
                    }
                    if (valid && pl->IsDelivery()) {
                        f.dragged = dragged;
                        f.dropParent = targetParent;
                        f.dropIndex = targetIndex;
                        f.dropRequested = true;
                    }
                }
                ImGui::EndDragDropTarget();
            }

            bool renameFromMenu = false;
            if (ImGui::BeginPopupContextItem()) {
                *f.selected = e;
                if (ImGui::BeginMenu("Alt nesne ekle")) {
                    EntityTemplates::Kind kind{};
                    if (EntityTemplates::drawMenu(kind)) {
                        f.addChildTo = e;
                        f.addKind = kind;
                    }
                    ImGui::EndMenu();
                }
                if (Hierarchy::hasParent(reg, e) && ImGui::MenuItem("Ebeveynden ayır"))
                    f.toUnparent = e;
                if (instance) {
                    ImGui::Separator();
                    if (ImGui::MenuItem("Prefab'ı aç", nullptr, false, !instance->missing) &&
                        onOpenPrefab)
                        onOpenPrefab(instance->source);
                    if (ImGui::MenuItem("Bağlantıyı kopar"))
                        f.toUnpack = e;
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
                        ImGui::SetTooltip("Örnek sıradan nesnelere döner: içi düzenlenebilir,\n"
                                          "ama prefab'daki değişiklikler artık gelmez.");
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Yeniden adlandır", "F2")) renameFromMenu = true;
                if (ImGui::MenuItem("Çoğalt", "Ctrl+D")) f.toDuplicate = e;
                ImGui::Separator();
                if (ImGui::MenuItem("Sil", "Del")) f.toDelete = e;
                ImGui::EndPopup();
            }
            if (startRename || renameFromMenu) {
                m_renaming = e;
                m_focusRename = true;
                std::snprintf(m_renameBuf, sizeof(m_renameBuf), "%s", tag.name.c_str());
            }
        }
        ImGui::PopID();
    }

    // Aramada ağaç düzleşir: eşleşen her nesne kendi satırında görünür.
    if (filtering || !collapsed) {
        const std::vector<entt::entity> copy = kids;   // çizim sırasında değişmez ama güvenli
        for (const entt::entity child : copy) drawNode(f, child, depth + 1);
    }
}

// ════════════════════════════════════════════════════════════════════════════
void SceneHierarchyPanel::draw(Scene* scene, entt::entity& selected, bool* structuralChange,
                               Selection* selection) {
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
            selected = EntityTemplates::createFor(*scene, kind, spawnPosition, selected);
            markChanged();
        }
    };

    // ── Aynı adlar (eski sahneler): birkaç karede bir taranır ───────────
    if (runtimeScene) {
        m_duplicateNames.clear();
    } else if (ImGui::GetFrameCount() - m_duplicateScanFrame > 20) {
        m_duplicateScanFrame = ImGui::GetFrameCount();
        m_duplicateNames.clear();
        // Tek geçiş: (ebeveyn, ad) başına sayı; sonra sayısı 1'den büyükler.
        std::unordered_map<std::uint32_t, std::unordered_map<std::string, int>> counts;
        reg.view<TagComponent>().each([&](entt::entity e, const TagComponent& tag) {
            const entt::entity p = Hierarchy::parent(reg, e);
            ++counts[p == entt::null ? 0xFFFFFFFFu : static_cast<std::uint32_t>(p)][tag.name];
        });
        reg.view<TagComponent>().each([&](entt::entity e, const TagComponent& tag) {
            const entt::entity p = Hierarchy::parent(reg, e);
            if (counts[p == entt::null ? 0xFFFFFFFFu : static_cast<std::uint32_t>(p)][tag.name] > 1)
                m_duplicateNames.insert(static_cast<std::uint32_t>(e));
        });
    }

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
    ImGui::Spacing();
    if (!m_duplicateNames.empty()) {
        // Uyarı bandı: aynı adlar tek tıkla numaralanır ("Coin", "Coin 2"...).
        const auto& pal = EditorTheme::pal();
        ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorTheme::alpha(pal.accent2, 0.12f));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.f, 8.f));
        ImGui::BeginChild("##dup_names", ImVec2(-FLT_MIN, 0.f),
                          ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextColored(pal.accent2, "%d nesne kardeşiyle aynı adı taşıyor.",
                           static_cast<int>(m_duplicateNames.size()));
        ImGui::PopTextWrapPos();
        if (ImGui::Button("Numaralandır", ImVec2(-FLT_MIN, 0.f))) {
            if (Hierarchy::makeAllNamesUnique(reg) > 0) markChanged();
            m_duplicateScanFrame = -1000;
        }
        ImGui::EndChild();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();
        ImGui::Spacing();
    }

    Frame f;
    f.scene = scene;
    f.reg = &reg;
    f.selected = &selected;
    f.selection = selection;
    m_order.clear();
    f.needle = m_filter;
    std::transform(f.needle.begin(), f.needle.end(), f.needle.begin(), ::tolower);
    m_renamed = false;

    // Seçili nesnenin ataları açılır: sahnede seçilen çocuk ağaçta görünsün.
    if (selected != entt::null && reg.valid(selected) && selected != m_lastSelected) {
        for (entt::entity p = Hierarchy::parent(reg, selected); p != entt::null;
             p = Hierarchy::parent(reg, p))
            m_collapsed.erase(static_cast<std::uint32_t>(p));
    }
    m_lastSelected = selected;

    for (const entt::entity root : Hierarchy::roots(reg)) drawNode(f, root, 0);
    m_prevOrder.swap(m_order);
    if (m_renamed) markChanged();

    if (f.shown == 0) {
        if (f.needle.empty())
            drawHierarchyEmptyState(EditorUI::Icon::Box, "Sahne boş",
                                    "+ düğmesiyle ya da sahnede", "sağ tıklayarak nesne ekle.");
        else
            drawHierarchyEmptyState(EditorUI::Icon::Crosshair, "Sonuç bulunamadı",
                                    "Arama metnini değiştirin", "veya temizleyin.");
    } else {
        // Listenin altındaki boş alan: buraya bırakılan nesne köke taşınır.
        const float rest = std::max(ImGui::GetContentRegionAvail().y, 24.f);
        ImGui::InvisibleButton("##hier_root_drop", ImVec2(ImGui::GetContentRegionAvail().x, rest));
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload(
                    kDragPayload, ImGuiDragDropFlags_AcceptBeforeDelivery |
                                  ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
                const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddLine(
                    ImVec2(mn.x, mn.y + 1.f), ImVec2(mx.x, mn.y + 1.f),
                    EditorTheme::U32(EditorTheme::pal().accent), 2.f);
                if (pl->IsDelivery()) {
                    std::memcpy(&f.dragged, pl->Data, sizeof(std::uint32_t));
                    f.dropParent = entt::null;
                    f.dropIndex = -1;
                    f.dropRequested = true;
                }
            }
            ImGui::EndDragDropTarget();
        }
    }

    // Boş alana sağ tık → hazır nesneler
    if (ImGui::BeginPopupContextWindow("##hierarchy_ctx",
            ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
        drawCreateMenu();
        ImGui::EndPopup();
    }

    // ── Ertelenen işler (ağaç çizildikten sonra) ───────────────────────
    if (f.dropRequested && reg.valid(f.dragged) &&
        Hierarchy::setParent(reg, f.dragged, f.dropParent, /*keepWorld=*/true, f.dropIndex)) {
        Hierarchy::makeNameUnique(reg, f.dragged);   // yeni kardeşleri arasında
        if (f.dropParent != entt::null) m_collapsed.erase(static_cast<std::uint32_t>(f.dropParent));
        selected = f.dragged;
        markChanged();
    }
    if (f.addChildTo != entt::null && reg.valid(f.addChildTo)) {
        const glm::vec2 at = Hierarchy::world(reg, f.addChildTo).position;
        const entt::entity child = EntityTemplates::create(*scene, f.addKind, at);
        Hierarchy::setParent(reg, child, f.addChildTo, /*keepWorld=*/true);
        Hierarchy::makeNameUnique(reg, child);
        m_collapsed.erase(static_cast<std::uint32_t>(f.addChildTo));
        selected = child;
        markChanged();
    }
    if (f.toUnpack != entt::null && SceneSerializer::unpackPrefab(*scene, f.toUnpack))
        markChanged();
    if (f.toUnparent != entt::null &&
        Hierarchy::setParent(reg, f.toUnparent, entt::null, /*keepWorld=*/true)) {
        Hierarchy::makeNameUnique(reg, f.toUnparent);
        markChanged();
    }
    // Çoklu seçimdeki bir satırda çoğalt/sil: bütün seçime (en üstteki nesnelere).
    auto targets = [&](entt::entity e) {
        if (selection && selection->multiple() && selection->contains(e)) return selection->roots(reg);
        return std::vector<entt::entity>{ e };
    };
    if (f.toDuplicate != entt::null) {
        std::vector<entt::entity> copies;
        for (const entt::entity source : targets(f.toDuplicate)) {
            const entt::entity h = SceneSerializer::duplicateEntity(*scene, source);
            if (h == entt::null) continue;
            Hierarchy::makeNameUnique(reg, h);   // "Coin" → "Coin 2"
            copies.push_back(h);
        }
        if (!copies.empty()) {
            selected = copies.back();
            if (selection) selection->set(selected, copies);
            markChanged();
        }
    }
    if (f.toDelete != entt::null) {
        for (const entt::entity victim : targets(f.toDelete)) {
            if (!reg.valid(victim)) continue;
            if (selected != entt::null && Hierarchy::isAncestorOrSelf(reg, victim, selected)) selected = entt::null;
            scene->destroyEntity(Entity(victim, scene));
        }
        if (selection) selection->clear(selected);
        markChanged();
    }

    ImGui::End();
}
