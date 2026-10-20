#include "Editor/Panels/RemoteGamePanel.h"
#include "Editor/Play/DebugClient.h"
#include "Editor/UI/EditorTheme.h"
#include "Editor/UI/EditorWidgets.h"
#include "Scene/Reflection/ComponentRegistry.h"
#include <imgui.h>
#include <algorithm>
#include <cctype>
#include <cstdio>

namespace {

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string componentTitle(const std::string& key) {
    if (key == "Tag") return "Nesne";
    if (key == "Transform") return "Dönüşüm";
    if (key == "Groups") return "Gruplar";
    if (const ComponentInfo* info = ComponentRegistry::find(key); info && !info->name.empty()) return info->name;
    return key;
}

// Oyunda canlı yazılabilen bileşen (SceneSerializer::applyComponent ile aynı kural).
bool editableComponent(const std::string& key) {
    if (key == "Tag" || key == "Transform") return true;
    const ComponentInfo* info = ComponentRegistry::find(key);
    return info && !info->fields.empty() && !info->read && info->find;
}

bool numbers(const nlohmann::json& value, std::size_t minSize, std::size_t maxSize) {
    if (!value.is_array() || value.size() < minSize || value.size() > maxSize) return false;
    return std::all_of(value.begin(), value.end(), [](const nlohmann::json& v) { return v.is_number(); });
}

} // namespace

void RemoteGamePanel::draw(DebugClient& client, bool* open) {
    if (open && !*open) return;
    if (!EditorUI::BeginPanel("Canlı Oyun", open)) {
        ImGui::End();
        return;
    }
    const auto& pal = EditorTheme::pal();
    if (!client.connected()) {
        ImGui::TextDisabled("%s", client.everConnected ? "Oyun kapandı." : "Bağlı oyun yok.");
        ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
        ImGui::TextUnformatted("\"Ayrı pencerede oyna\" ile başlatılan oyun buraya bağlanır: sahne ağacı, "
                               "nesnelerin bileşenleri (düzenlenebilir), günlük ve performans canlı görünür.");
        ImGui::PopTextWrapPos();
        if (ImGui::Button("Ayrı pencerede oyna") && onStart) onStart();
        ImGui::End();
        return;
    }

    // ── Üst satır: oyun, duraklat, hata ayıklayıcı, performans ────────────
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float h = ImGui::GetTextLineHeight();
        ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + 5.f, p.y + h * 0.5f + 1.f), 4.f,
                                                    client.paused ? IM_COL32(240, 180, 60, 255) : IM_COL32(80, 210, 120, 255));
        ImGui::Dummy(ImVec2(12.f, h));
        ImGui::SameLine();
        ImGui::Text("%s", client.title.empty() ? "Oyun" : client.title.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("· pid %lld · %s", client.pid, client.sceneName.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton(client.paused ? "Devam" : "Duraklat")) client.pause(!client.paused);
        ImGui::SameLine();
        if (ImGui::SmallButton("Hata ayıklayıcıyı iliştir") && onAttach) onAttach(client.pid);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
#if defined(__APPLE__)
            ImGui::SetTooltip("Terminal'de lldb -p %lld açılır (komut panoya da kopyalanır).\n"
                              "Kesme noktası: b DosyaAdi.cpp:satir, devam: c", client.pid);
#elif defined(_WIN32)
            ImGui::SetTooltip("Visual Studio'nun hata ayıklayıcısı bu sürece iliştirilir (vsjitdebugger -p %lld).",
                              client.pid);
#else
            ImGui::SetTooltip("gdb -p %lld komutu panoya kopyalanır.", client.pid);
#endif
        ImGui::TextDisabled("%.0f FPS · %.1f ms · %d çizim · %d nesne", client.perf.fps, client.perf.ms, client.perf.draws,
                            client.perf.entities);
        ImGui::SameLine();
        ImGui::Checkbox("Sistemler", &m_showSystems);
        if (m_showSystems && !client.perf.systems.empty()) {
            auto systems = client.perf.systems;
            std::sort(systems.begin(), systems.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
            for (std::size_t i = 0; i < systems.size() && i < 8; ++i)
                ImGui::TextDisabled("    %-18s %.2f ms", systems[i].first.c_str(), systems[i].second);
        }
        if (!client.lastSetError.empty())
            ImGui::TextColored(ImVec4(0.96f, 0.42f, 0.38f, 1.f), "Yazılamadı: %s", client.lastSetError.c_str());
    }
    ImGui::Separator();

    if (ImGui::BeginTable("##remote_split", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("ağaç", ImGuiTableColumnFlags_WidthStretch, 0.4f);
        ImGui::TableSetupColumn("bileşenler", ImGuiTableColumnFlags_WidthStretch, 0.6f);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        drawTree(client);
        ImGui::TableSetColumnIndex(1);
        drawInspector(client);
        ImGui::EndTable();
    }
    (void)pal;
    ImGui::End();
}

void RemoteGamePanel::drawTree(DebugClient& client) {
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##remote_filter", "Nesne ara...", m_filter, sizeof(m_filter));
    ImGui::BeginChild("##remote_tree", ImVec2(0.f, 0.f));
    const std::string needle = lower(m_filter);
    for (const DebugClient::Item& item : client.items) {
        if (!needle.empty() && lower(item.name).find(needle) == std::string::npos) continue;
        char id[32];
        std::snprintf(id, sizeof(id), "##r%lld", item.id);
        const bool dim = !item.enabled || !item.visible;
        if (dim) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.5f);
        if (EditorUI::RowSelectable(id, item.name.c_str(), item.id == client.watched, nullptr, 0,
                                    needle.empty() ? item.depth * 14.f : 0.f))
            client.watch(item.id);
        if (dim) ImGui::PopStyleVar();
    }
    ImGui::EndChild();
}

void RemoteGamePanel::drawInspector(DebugClient& client) {
    ImGui::BeginChild("##remote_inspector", ImVec2(0.f, 0.f));
    if (client.watched < 0) {
        ImGui::TextDisabled("Soldan bir nesne seç: bileşenleri burada canlı görünür.");
    } else if (client.watchedGone) {
        ImGui::TextDisabled("Bu nesne oyunda artık yok.");
    } else if (!client.watchedJson.is_object()) {
        ImGui::TextDisabled("Yükleniyor...");
    } else {
        for (auto it = client.watchedJson.begin(); it != client.watchedJson.end(); ++it) {
            const std::string key = it.key();
            if (!it.value().is_object()) continue;
            bool& open = m_open.try_emplace(key, true).first->second;
            ImGui::PushID(key.c_str());
            const std::string title = componentTitle(key);
            if (EditorUI::SectionHeader("##card", title.c_str(), &open) && EditorUI::BeginProperties("##props")) {
                const bool editable = editableComponent(key);
                nlohmann::json& component = it.value();
                bool changed = false;
                for (auto field = component.begin(); field != component.end(); ++field)
                    changed |= editValue(field.key(), field.value(), editable);
                EditorUI::EndProperties();
                if (changed) client.set(client.watched, key, component);
                if (!editable) ImGui::TextDisabled("Bu bileşen yalnız okunur (canlı düzenlenemez).");
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
}

bool RemoteGamePanel::editValue(const std::string& field, nlohmann::json& value, bool editable) {
    EditorUI::Property(field.c_str());
    ImGui::PushID(field.c_str());
    ImGui::BeginDisabled(!editable);
    bool changed = false;
    if (value.is_boolean()) {
        bool b = value.get<bool>();
        if (ImGui::Checkbox("##v", &b)) { value = b; changed = true; }
    } else if (value.is_number_integer()) {
        int i = value.get<int>();
        if (ImGui::DragInt("##v", &i)) { value = i; changed = true; }
    } else if (value.is_number()) {
        float f = value.get<float>();
        if (ImGui::DragFloat("##v", &f, 0.1f)) { value = f; changed = true; }
    } else if (value.is_string()) {
        char text[512];
        std::snprintf(text, sizeof(text), "%s", value.get<std::string>().c_str());
        ImGui::SetNextItemWidth(-1.f);
        ImGui::InputText("##v", text, sizeof(text));
        if (ImGui::IsItemDeactivatedAfterEdit()) { value = std::string(text); changed = true; }
    } else if (numbers(value, 2, 4)) {
        float v[4] = {};
        const int n = static_cast<int>(value.size());
        for (int k = 0; k < n; ++k) v[k] = value[static_cast<std::size_t>(k)].get<float>();
        const bool color = lower(field).find("color") != std::string::npos && n >= 3;
        if (color ? (n == 4 ? ImGui::ColorEdit4("##v", v) : ImGui::ColorEdit3("##v", v))
                  : ImGui::DragScalarN("##v", ImGuiDataType_Float, v, n, 0.1f)) {
            for (int k = 0; k < n; ++k) value[static_cast<std::size_t>(k)] = v[k];
            changed = true;
        }
    } else {
        std::string text = value.dump();
        if (text.size() > 80) text = text.substr(0, 77) + "...";
        ImGui::TextDisabled("%s", text.c_str());
    }
    ImGui::EndDisabled();
    ImGui::PopID();
    return changed && editable;
}
