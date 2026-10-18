#include "Editor/Panels/ConsolePanel.h"
#include "Editor/UI/EditorWidgets.h"
#include <imgui.h>
#include <SDL2/SDL.h>
#include <algorithm>
#include <cstring>

// ════════════════════════════════════════════════════════════════════════════
void ConsolePanel::attach() {
    Log::setSink([this](Log::Level lvl, const std::string& msg) {
        std::lock_guard<std::mutex> lock(m_pendingMutex);
        m_pending.emplace_back(lvl, msg);
    });
    add(Log::Level::Info, "Konsol bağlı — motor logları burada görünür.");
}

void ConsolePanel::detach() { Log::setSink(nullptr); }

void ConsolePanel::drainPending() {
    std::vector<std::pair<Log::Level, std::string>> pending;
    {
        std::lock_guard<std::mutex> lock(m_pendingMutex);
        pending.swap(m_pending);
    }
    for (auto& [lvl, msg] : pending) add(lvl, msg);
}

void ConsolePanel::clear() {
    m_items.clear();
    m_counts[0] = m_counts[1] = m_counts[2] = 0;
}

void ConsolePanel::add(Log::Level lvl, const std::string& msg) {
    m_items.push_back({ lvl, msg, SDL_GetTicks() });
    m_counts[(int)lvl]++;
    while (m_items.size() > MAX_ITEMS) {
        m_counts[(int)m_items.front().lvl]--;
        m_items.pop_front();
    }
}

// ════════════════════════════════════════════════════════════════════════════
void ConsolePanel::draw(bool* open) {
    drainPending();
    if (open && !*open) return;
    EditorUI::BeginPanel("Konsol", open);

    // ── Araç çubuğu ─────────────────────────────────────────────────────
    // Bütün öğeler aynı yükseklikte (çerçeve yüksekliği): düğmeler, seviye
    // filtreleri, oto-kaydırma ve arama kutusu tek bir hizada durur.
    const float rowH = ImGui::GetFrameHeight();
    if (EditorUI::ToolButton("con_clear", EditorUI::Icon::Trash, false, true,
                             "Günlüğü temizle",
                             ImVec2(ImGui::CalcTextSize("Temizle").x + rowH + 10.f, rowH), 0,
                             "Temizle"))
        clear();
    ImGui::SameLine();

    static const ImVec4 kCol[3] = {
        { 0.75f, 0.78f, 0.82f, 1.f },   // Info  — gri
        { 0.98f, 0.80f, 0.30f, 1.f },   // Warn  — sarı
        { 0.96f, 0.42f, 0.38f, 1.f },   // Error — kırmızı
    };
    static const char* kName[3] = { "Bilgi", "Uyarı", "Hata" };

    // Seviye filtreleri: açıkken seviyenin renginde yazı ve hafif zemin.
    for (int i = 0; i < 3; i++) {
        char lbl[48];
        std::snprintf(lbl, sizeof(lbl), "%s (%d)###lvl%d", kName[i], m_counts[i], i);
        const ImVec4 tint(kCol[i].x, kCol[i].y, kCol[i].z, 0.14f);
        ImGui::PushStyleColor(ImGuiCol_Text, m_show[i] ? kCol[i]
                                                       : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        if (m_show[i]) ImGui::PushStyleColor(ImGuiCol_Button, tint);
        if (ImGui::Button(lbl)) m_show[i] = !m_show[i];
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
            ImGui::SetTooltip(m_show[i] ? "Gizlemek için tıkla" : "Göstermek için tıkla");
        ImGui::PopStyleColor(m_show[i] ? 2 : 1);
        ImGui::SameLine();
    }

    EditorUI::ToggleChip("Oto-kaydır", &m_autoScroll,
                         ImGui::CalcTextSize("Oto-kaydır").x + 20.f);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("Yeni satır gelince en alta kaydır");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##confilter", "Ara...", m_filter, sizeof(m_filter));

    ImGui::Separator();

    // ── Log listesi ─────────────────────────────────────────────────────
    ImGui::BeginChild("##conscroll", ImVec2(0, 0), false,
                      ImGuiWindowFlags_HorizontalScrollbar);

    // Günlük kendi okunaklı, eşit genişlikli yüzüyle çizilir (varsayılan
    // JetBrains Mono): zaman sütunu hizalı kalır ve kod editöründe seçilen
    // yüz ya da punto konsolu etkilemez. Font yoksa arayüz fontuna düşer.
    ImFont* const logFont = EditorUI::ConsoleFont();
    ImGui::PushFont(logFont, 14.f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                        ImVec2(ImGui::GetStyle().ItemSpacing.x, 4.f));
    const ImVec4 timeCol = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);

    const bool filtering = m_filter[0] != '\0';
    std::string needle = m_filter;
    std::transform(needle.begin(), needle.end(), needle.begin(), ::tolower);

    for (const auto& it : m_items) {
        if (!m_show[(int)it.lvl]) continue;
        if (filtering) {
            std::string low = it.msg;
            std::transform(low.begin(), low.end(), low.begin(), ::tolower);
            if (low.find(needle) == std::string::npos) continue;
        }
        // Sabit genişlikli dk:sn.salise — "%7.2f" biçimi ilk saniyelerde
        // köşeli parantezin içini boşlukla doldurup dengesiz görünüyordu.
        // Zaman damgası soluk, mesaj seviye renginde: göz önce mesajı okur.
        const unsigned int ms = it.timeMs;
        ImGui::TextColored(timeCol, "%02u:%02u.%02u",
                           ms / 60000u, (ms / 1000u) % 60u, (ms / 10u) % 100u);
        ImGui::SameLine(0.f, 10.f);
        ImGui::PushStyleColor(ImGuiCol_Text, kCol[(int)it.lvl]);
        ImGui::TextWrapped("%s", it.msg.c_str());
        ImGui::PopStyleColor();
        // Derleyici hatası: tıklayınca kod editöründe o satır açılır.
        if (onLocation && ImGui::IsItemHovered() && onLocation(it.msg, false)) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddLine(ImVec2(a.x, b.y), ImVec2(b.x, b.y),
                                                ImGui::GetColorU32(kCol[(int)it.lvl]), 1.0f);
            ImGui::SetTooltip("Tıkla: dosyada bu satıra git");
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) onLocation(it.msg, true);
        }
    }

    if (m_autoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4.f)
        ImGui::SetScrollHereY(1.0f);

    ImGui::PopStyleVar();
    ImGui::PopFont();
    ImGui::EndChild();
    ImGui::End();
}
