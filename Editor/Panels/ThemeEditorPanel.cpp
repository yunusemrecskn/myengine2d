#include "Editor/Panels/ThemeEditorPanel.h"
#include "Editor/UI/EditorTheme.h"
#include "nlohmann/json.hpp"
#include <imgui.h>
#include <algorithm>

namespace {

struct ColorField {
    const char* key;     // dosyadaki ad
    const char* label;
    ImVec4 EditorTheme::Palette::*member;
};

const ColorField kColors[] = {
    { "canvas", "Tuval (en arka)", &EditorTheme::Palette::canvas },
    { "bg0", "Panel", &EditorTheme::Palette::bg0 },
    { "bg1", "Düğme", &EditorTheme::Palette::bg1 },
    { "bg2", "Kabarık yüzey", &EditorTheme::Palette::bg2 },
    { "bg3", "Üzerine gelince", &EditorTheme::Palette::bg3 },
    { "border", "Ayraç", &EditorTheme::Palette::border },
    { "text", "Metin", &EditorTheme::Palette::text },
    { "textDim", "Soluk metin", &EditorTheme::Palette::textDim },
    { "accent", "Vurgu", &EditorTheme::Palette::accent },
    { "accentHi", "Vurgu (açık)", &EditorTheme::Palette::accentHi },
    { "accentLo", "Vurgu (koyu)", &EditorTheme::Palette::accentLo },
    { "accent2", "İkinci vurgu", &EditorTheme::Palette::accent2 },
};

nlohmann::json colorJson(const ImVec4& c) { return nlohmann::json::array({ c.x, c.y, c.z }); }

bool readColor(const nlohmann::json& value, float* out, int n) {
    if (!value.is_array() || static_cast<int>(value.size()) < n) return false;
    for (int i = 0; i < n; ++i) {
        if (!value[static_cast<std::size_t>(i)].is_number()) return false;
        out[i] = std::clamp(value[static_cast<std::size_t>(i)].get<float>(), 0.f, 1.f);
    }
    return true;
}

} // namespace

std::string ThemeEditorPanel::toJson() {
    const EditorTheme::Palette& p = EditorTheme::basePalette(EditorTheme::Id::Custom);
    nlohmann::json colors = nlohmann::json::object();
    for (const ColorField& f : kColors) colors[f.key] = colorJson(p.*f.member);
    return nlohmann::json{ { "colors", colors }, { "light", p.light },
                           { "gradTop", { p.gradTop[0], p.gradTop[1], p.gradTop[2] } },
                           { "gradBot", { p.gradBot[0], p.gradBot[1], p.gradBot[2] } } }
        .dump(2);
}

bool ThemeEditorPanel::fromJson(const std::string& text) {
    const nlohmann::json data = nlohmann::json::parse(text, nullptr, false);
    if (!data.is_object()) return false;
    EditorTheme::Palette p = EditorTheme::basePalette(EditorTheme::Id::Grafit);   // eksik renkler için
    if (const auto colors = data.find("colors"); colors != data.end() && colors->is_object())
        for (const ColorField& f : kColors)
            if (const auto c = colors->find(f.key); c != colors->end()) {
                float v[3];
                if (readColor(*c, v, 3)) p.*f.member = ImVec4(v[0], v[1], v[2], 1.f);
            }
    p.light = data.value("light", p.light);
    if (const auto g = data.find("gradTop"); g != data.end()) readColor(*g, p.gradTop, 3);
    if (const auto g = data.find("gradBot"); g != data.end()) readColor(*g, p.gradBot, 3);
    EditorTheme::g_customBase = p;
    EditorTheme::g_customBaseSet = true;
    return true;
}

bool ThemeEditorPanel::draw() {
    if (!m_open) return false;
    if (m_focus) {
        ImGui::SetNextWindowFocus();
        m_focus = false;
    }
    ImGui::SetNextWindowSize(ImVec2(460.f, 560.f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Tema Renkleri", &m_open)) {
        ImGui::End();
        return false;
    }
    bool changed = false;
    EditorTheme::Palette p = EditorTheme::basePalette(EditorTheme::Id::Custom);

    // Hazır temadan başla
    const char* presetName = EditorTheme::name(static_cast<EditorTheme::Id>(m_preset));
    ImGui::SetNextItemWidth(170.f);
    if (ImGui::BeginCombo("##preset", presetName)) {
        for (int i = 0; i < static_cast<int>(EditorTheme::Id::Custom); ++i)
            if (ImGui::Selectable(EditorTheme::name(static_cast<EditorTheme::Id>(i)), i == m_preset)) m_preset = i;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Bu temadan başla")) {
        p = EditorTheme::basePalette(static_cast<EditorTheme::Id>(m_preset));
        changed = true;
    }
    ImGui::TextDisabled("Renkler anında uygulanır; alan zemini ve kenar tonları bunlardan hesaplanır.");
    ImGui::Separator();

    const auto section = [](const char* title) {
        ImGui::Dummy(ImVec2(0.f, 4.f));
        ImGui::TextDisabled("%s", title);
    };
    const auto colorRow = [&](const ColorField& f) {
        float v[3] = { (p.*f.member).x, (p.*f.member).y, (p.*f.member).z };
        if (ImGui::ColorEdit3(f.label, v, ImGuiColorEditFlags_DisplayHex)) {
            p.*f.member = ImVec4(v[0], v[1], v[2], 1.f);
            changed = true;
        }
    };
    section("ZEMİN");
    for (int i = 0; i < 6; ++i) colorRow(kColors[i]);
    section("YAZI");
    for (int i = 6; i < 8; ++i) colorRow(kColors[i]);
    section("VURGU");
    for (int i = 8; i < 12; ++i) colorRow(kColors[i]);
    section("SAHNE DEGRADESİ");
    changed |= ImGui::ColorEdit3("Üst", p.gradTop, ImGuiColorEditFlags_DisplayHex);
    changed |= ImGui::ColorEdit3("Alt", p.gradBot, ImGuiColorEditFlags_DisplayHex);
    ImGui::Dummy(ImVec2(0.f, 4.f));
    changed |= ImGui::Checkbox("Açık tema (beyaz alanlar, koyu kenar kuralı)", &p.light);

    if (changed) {
        EditorTheme::g_customBase = p;
        EditorTheme::g_customBaseSet = true;
    }
    ImGui::End();
    return changed;
}
