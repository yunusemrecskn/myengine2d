#include "Editor/Panels/TranslationTablePanel.h"
#include "Core/FileUtil.h"
#include "Core/Localization.h"
#include "Editor/UI/EditorTheme.h"
#include <imgui.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>

namespace {

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// std::string'i doğrudan düzenleyen hücre (yeniden boyutlanır).
bool cellInput(const char* id, std::string& text) {
    const auto resize = [](ImGuiInputTextCallbackData* data) -> int {
        if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
            auto* str = static_cast<std::string*>(data->UserData);
            str->resize(static_cast<std::size_t>(data->BufTextLen));
            data->Buf = str->data();
        }
        return 0;
    };
    ImGui::SetNextItemWidth(-1.f);
    return ImGui::InputText(id, text.data(), text.capacity() + 1, ImGuiInputTextFlags_CallbackResize, resize, &text);
}

} // namespace

bool TranslationTablePanel::open(const std::string& path, std::string* error) {
    std::string text;
    if (!FileUtil::readFile(std::filesystem::u8path(path), text)) {
        if (error) *error = "Dosya okunamadı: " + path;
        return false;
    }
    m_rows = Localization::parseCsv(text);
    if (m_rows.empty()) m_rows.push_back({ "anahtar", "tr" });
    std::size_t columns = 0;
    for (const auto& row : m_rows) columns = std::max(columns, row.size());
    columns = std::max<std::size_t>(columns, 2);
    for (auto& row : m_rows) row.resize(columns);
    m_path = path;
    m_open = true;
    m_dirty = false;
    m_focus = true;
    m_askClose = false;
    m_message.clear();
    return true;
}

bool TranslationTablePanel::save() {
    // Sondaki tamamen boş satırlar yazılmaz.
    std::vector<std::vector<std::string>> rows = m_rows;
    while (rows.size() > 1 && std::all_of(rows.back().begin(), rows.back().end(), [](const std::string& c) { return c.empty(); }))
        rows.pop_back();
    std::string error;
    if (!FileUtil::writeFileAtomically(std::filesystem::u8path(m_path), Localization::writeCsv(rows), &error)) {
        m_message = "Kaydedilemedi: " + error;
        m_messageError = true;
        return false;
    }
    m_dirty = false;
    m_message = "Kaydedildi: " + std::filesystem::u8path(m_path).filename().u8string();
    m_messageError = false;
    return true;
}

void TranslationTablePanel::addLanguage() {
    std::string code = m_language;
    code.erase(std::remove_if(code.begin(), code.end(), [](unsigned char c) { return std::isspace(c); }), code.end());
    if (code.empty()) return;
    for (std::size_t i = 1; i < m_rows[0].size(); ++i)
        if (lower(m_rows[0][i]) == lower(code)) {
            m_message = code + " zaten var.";
            m_messageError = true;
            return;
        }
    for (std::size_t r = 0; r < m_rows.size(); ++r) m_rows[r].push_back(r == 0 ? code : std::string());
    m_language[0] = '\0';
    m_dirty = true;
}

void TranslationTablePanel::draw() {
    if (!m_open) return;
    const auto& pal = EditorTheme::pal();
    const std::string title = std::string("Çeviri Tablosu — ") + std::filesystem::u8path(m_path).filename().u8string() +
                              (m_dirty ? " ●" : "") + "###translation_table";
    ImGui::SetNextWindowSize(ImVec2(820.f, 520.f), ImGuiCond_FirstUseEver);
    if (m_focus) {
        ImGui::SetNextWindowFocus();
        m_focus = false;
    }
    bool keepOpen = true;
    if (!ImGui::Begin(title.c_str(), &keepOpen)) {
        ImGui::End();
        return;
    }
    if (!keepOpen) {
        if (m_dirty) m_askClose = true;
        else m_open = false;
    }

    // ── Araç satırı ─────────────────────────────────────────────────────
    if (ImGui::Button(m_dirty ? "Kaydet" : "Kaydedildi") && m_dirty) save();
    ImGui::SameLine();
    if (ImGui::Button("+ Anahtar")) {
        std::vector<std::string> row(m_rows[0].size());
        row[0] = "yeni_anahtar";
        m_rows.push_back(std::move(row));
        m_dirty = true;
        ImGui::SetScrollY(ImGui::GetScrollMaxY() + 1000.f);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90.f);
    const bool submitLanguage = ImGui::InputTextWithHint("##lang", "dil kodu", m_language, sizeof(m_language),
                                                         ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("+ Dil") || submitLanguage) addLanguage();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(220.f);
    ImGui::InputTextWithHint("##filter", "Ara...", m_filter, sizeof(m_filter));
    if (!m_message.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(m_messageError ? ImVec4(0.96f, 0.42f, 0.38f, 1.f) : pal.textDim, "%s", m_message.c_str());
    }

    // ── Izgara ──────────────────────────────────────────────────────────
    const int columns = static_cast<int>(m_rows[0].size());
    const std::string needle = lower(m_filter);
    int removeRow = -1;
    const float footer = ImGui::GetFrameHeightWithSpacing() + 4.f;
    if (ImGui::BeginTable("##table", columns + 1,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable |
                              ImGuiTableFlags_ScrollY | ImGuiTableFlags_ScrollX,
                          ImVec2(0.f, -footer))) {
        ImGui::TableSetupScrollFreeze(1, 1);
        for (int c = 0; c < columns; ++c)
            ImGui::TableSetupColumn(c == 0 ? "Anahtar" : m_rows[0][static_cast<std::size_t>(c)].c_str(),
                                    ImGuiTableColumnFlags_WidthFixed, c == 0 ? 200.f : 240.f);
        ImGui::TableSetupColumn("##del", ImGuiTableColumnFlags_WidthFixed, 26.f);
        // Başlık satırı da düzenlenir (dil kodları).
        ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
        for (int c = 0; c < columns; ++c) {
            ImGui::TableSetColumnIndex(c);
            ImGui::PushID(c);
            if (c == 0) ImGui::TextDisabled("anahtar");
            else if (cellInput("##head", m_rows[0][static_cast<std::size_t>(c)])) m_dirty = true;
            ImGui::PopID();
        }
        for (std::size_t r = 1; r < m_rows.size(); ++r) {
            std::vector<std::string>& row = m_rows[r];
            if (!needle.empty() && std::none_of(row.begin(), row.end(), [&](const std::string& cell) {
                    return lower(cell).find(needle) != std::string::npos;
                }))
                continue;
            ImGui::TableNextRow();
            ImGui::PushID(static_cast<int>(r));
            for (int c = 0; c < columns; ++c) {
                ImGui::TableSetColumnIndex(c);
                std::string& cell = row[static_cast<std::size_t>(c)];
                if (c > 0 && cell.empty())   // eksik çeviri
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg,
                                           ImGui::GetColorU32(ImVec4(0.96f, 0.42f, 0.38f, 0.16f)));
                ImGui::PushID(c);
                if (cellInput("##cell", cell)) m_dirty = true;
                ImGui::PopID();
            }
            ImGui::TableSetColumnIndex(columns);
            if (ImGui::SmallButton("×")) removeRow = static_cast<int>(r);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Bu anahtarı sil");
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (removeRow > 0) {
        m_rows.erase(m_rows.begin() + removeRow);
        m_dirty = true;
    }

    // ── Özet: her dilde eksik sayısı ────────────────────────────────────
    std::string summary = std::to_string(m_rows.size() - 1) + " anahtar";
    for (int c = 1; c < columns; ++c) {
        int missing = 0;
        for (std::size_t r = 1; r < m_rows.size(); ++r) missing += m_rows[r][static_cast<std::size_t>(c)].empty() ? 1 : 0;
        summary += "  ·  " + m_rows[0][static_cast<std::size_t>(c)] + ": " +
                   (missing ? std::to_string(missing) + " eksik" : std::string("tam"));
    }
    ImGui::TextDisabled("%s", summary.c_str());

    if (m_askClose) {
        ImGui::OpenPopup("Kaydedilmemiş çeviriler");
        m_askClose = false;
    }
    if (ImGui::BeginPopupModal("Kaydedilmemiş çeviriler", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Tablodaki değişiklikler kaydedilsin mi?");
        if (ImGui::Button("Kaydet ve kapat") && save()) {
            m_open = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Kaydetmeden kapat")) {
            m_open = false;
            m_dirty = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Vazgeç")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::End();
}
