#include "Editor/UI/EditorAnim.h"

#include <cmath>
#include <unordered_map>
#include <vector>

namespace EditorAnim {
namespace {

struct State {
    float value = 0.f;
    int   lastFrame = 0;
};

std::unordered_map<ImGuiID, State> g_states;
int   g_frame = 0;
float g_time  = 0.f;

// Bu kadar kare boyunca dokunulmayan durum atılır (~4 saniye @60Hz).
constexpr int kStaleFrames = 240;

}  // namespace

void newFrame() {
    ++g_frame;
    g_time += ImGui::GetIO().DeltaTime;

    // Sözlük her karede taranmaz: seyrek temizlik yeterli ve ucuzdur.
    if ((g_frame % 120) != 0 || g_states.empty()) return;
    for (auto it = g_states.begin(); it != g_states.end();) {
        if (g_frame - it->second.lastFrame > kStaleFrames) it = g_states.erase(it);
        else ++it;
    }
}

float approach(ImGuiID id, float target, float speed) {
    State& state = g_states[id];
    state.lastFrame = g_frame;

    const float dt = ImGui::GetIO().DeltaTime;
    if (dt <= 0.f || speed <= 0.f) {
        state.value = target;
        return state.value;
    }

    // Kare hızından bağımsız üstel yaklaşma.
    const float k = 1.f - std::exp(-speed * dt);
    state.value += (target - state.value) * k;

    // Hedefe yeterince yaklaşınca oturt: sonsuza dek titreyen artık kalmasın.
    if (std::fabs(target - state.value) < 0.001f) state.value = target;
    return state.value;
}

float itemHover(float speed) {
    const ImGuiID id = ImGui::GetItemID();
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    return approach(id, hovered ? 1.f : 0.f, speed);
}

float itemActive(float speed) {
    // Basılı durumun kendi kimliği olmalı; hover ile aynı id çakışırdı.
    const ImGuiID id = ImGui::GetItemID() ^ 0x9E3779B9u;
    return approach(id, ImGui::IsItemActive() ? 1.f : 0.f, speed);
}

float toggle(ImGuiID id, bool on, float speed) {
    return approach(id ^ 0x85EBCA6Bu, on ? 1.f : 0.f, speed);
}

float smoothstep(float t) {
    t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
    return t * t * (3.f - 2.f * t);
}

float pulse(float periodSeconds) {
    if (periodSeconds <= 0.f) return 1.f;
    const float phase = std::fmod(g_time, periodSeconds) / periodSeconds;
    return 0.5f - 0.5f * std::cos(phase * 6.2831853f);
}

ImVec4 mix(const ImVec4& a, const ImVec4& b, float t) {
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t,
                  a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}

ImU32 mixU32(ImU32 a, ImU32 b, float t) {
    return ImGui::ColorConvertFloat4ToU32(mix(ImGui::ColorConvertU32ToFloat4(a),
                                              ImGui::ColorConvertU32ToFloat4(b), t));
}

int activeCount() { return static_cast<int>(g_states.size()); }

}  // namespace EditorAnim
