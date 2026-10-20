#include "Editor/Panels/HistoryPanel.h"
#include "Editor/App/EditorHistory.h"
#include "Editor/UI/EditorWidgets.h"
#include <imgui.h>
#include <cstdio>
#include <ctime>
#include <string>

int HistoryPanel::draw(const EditorHistory& history, bool* open, bool enabled) {
    if (open && !*open) return -1;
    int picked = -1;
    if (!EditorUI::BeginPanel("Geçmiş", open)) {
        ImGui::End();
        return -1;
    }
    const std::size_t count = history.stepCount();
    const std::size_t current = history.currentStep();
    if (count <= 1) {
        ImGui::TextDisabled("Henüz düzenleme yok.");
        ImGui::TextDisabled("Sahnede yaptığın her değişiklik burada bir adım olur.");
    } else {
        ImGui::TextDisabled(enabled ? "Bir adıma tıkla: sahne o hale döner."
                                    : "Oyun çalışırken geçmiş yalnız gösterilir.");
    }
    ImGui::Separator();
    ImGui::BeginChild("##history_steps");
    const bool scroll = current != m_shownStep;
    m_shownStep = current;
    for (std::size_t i = 0; i < count; ++i) {
        const EditorHistory::Step& step = history.step(i);
        char id[32];
        std::snprintf(id, sizeof(id), "##step%zu", i);
        const bool undone = i > current;
        if (undone) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.45f);
        const EditorUI::Icon icon = i == 0 ? EditorUI::Icon::Scene : EditorUI::Icon::Undo;
        if (EditorUI::RowSelectable(id, step.label.c_str(), i == current, &icon) && enabled && i != current)
            picked = static_cast<int>(i);
        if (undone) ImGui::PopStyleVar();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
            ImGui::SetTooltip(undone ? "Geri alındı — tıkla: yinele" : i == current ? "Sahnenin şimdiki hali"
                                                                               : "Tıkla: bu adıma geri dön");
        char time[32] = "";
        if (step.time) std::strftime(time, sizeof(time), "%H:%M", std::localtime(&step.time));
        const std::string trailing = history.isSavedStep(i) ? std::string("kayıtlı · ") + time : std::string(time);
        EditorUI::RowTrailingText(trailing.c_str());
        if (scroll && i == current) ImGui::SetScrollHereY(1.f);
    }
    ImGui::EndChild();
    ImGui::End();
    return picked;
}
