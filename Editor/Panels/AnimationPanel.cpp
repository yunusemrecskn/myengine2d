#include "Editor/Panels/AnimationPanel.h"
#include "Editor/UI/EditorTheme.h"
#include "Editor/UI/EditorWidgets.h"
#include "Scene/Components/Components.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Systems/AnimationSystem.h"
#include "Renderer/ShaderLibrary.h"
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

using EditorUI::Icon;
using Animation::ValueType;

constexpr float kLabelWidth = 250.f;   // iz adı sütunu
constexpr float kRowHeight  = 26.f;
constexpr float kRulerHeight = 26.f;
constexpr float kPad = 10.f;           // zaman çizelgesinin sol boşluğu

const char* kEaseNames[] = { "Doğrusal", "Yavaş başla", "Yavaş bitir", "Yumuşak",
                             "Atlama", "Aşıp dön", "Sekme" };
const char* kLoopNames[] = { "Döngü yok", "Döngü", "İleri-geri" };

// Araç çubuğu grubu sığmıyorsa alt satıra geçer (dar panelde üst üste binmesin).
void sameLineOrWrap(float groupWidth, float spacing = 14.f) {
    ImGui::SameLine(0.f, spacing);
    if (ImGui::GetCursorPosX() + groupWidth > ImGui::GetWindowContentRegionMax().x) ImGui::NewLine();
}

std::string targetLabel(const std::string& target) {
    return target.empty() ? std::string("Kendisi") : target;
}

std::string trackLabel(const AnimTrack& t) {
    if (t.events) return targetLabel(t.target) + " • Olaylar";
    return targetLabel(t.target) + " • " + Animation::propertyLabel(t.property);
}

void collectSubtree(const entt::registry& reg, entt::entity e, int depth,
                    std::vector<std::pair<entt::entity, int>>& out) {
    out.push_back({ e, depth });
    for (entt::entity c : Hierarchy::children(reg, e)) collectSubtree(reg, c, depth + 1, out);
}

}  // namespace

// ══════════════════════════════════════════════════════════════════════════════
//  Önizleme
// ══════════════════════════════════════════════════════════════════════════════
void AnimationPanel::applyPreview(entt::registry& reg, const AnimationClip& clip) {
    if (m_player == entt::null || !reg.valid(m_player)) return;
    // Önizlemeden önceki değerler (ilk kez dokunulan her özellik için bir kez).
    for (const AnimTrack& track : clip.tracks) {
        if (track.events || !track.enabled || track.keys.empty()) continue;
        const entt::entity target = Animation::resolve(reg, m_player, track.target);
        if (target == entt::null) continue;
        const bool known = std::any_of(m_saved.begin(), m_saved.end(), [&](const Saved& s) {
            return s.entity == target && s.property == track.property; });
        glm::vec4 value;
        if (!known && Animation::getProperty(reg, target, track.property, value))
            m_saved.push_back({ target, track.property, value });
    }
    m_preview = true;
    Animation::apply(reg, m_player, clip, m_time);
}

void AnimationPanel::endPreview(Scene* scene) {
    if (scene && m_preview) {
        auto& reg = scene->getRegistry();
        for (const Saved& s : m_saved)
            if (reg.valid(s.entity)) Animation::setProperty(reg, s.entity, s.property, s.value);
    }
    m_saved.clear();
    m_preview = false;
    m_previewPlaying = false;
}

void AnimationPanel::reset() {
    m_saved.clear();
    m_preview = false;
    m_previewPlaying = false;
    m_player = entt::null;
    m_selTrack = m_selKey = m_dragTrack = m_dragKey = -1;
}

AnimationPanel::Suspend::Suspend(AnimationPanel& panel, Scene* scene) : m_panel(panel), m_scene(scene) {
    if (!m_scene || !m_panel.m_preview) return;
    auto& reg = m_scene->getRegistry();
    for (const Saved& s : m_panel.m_saved) {
        glm::vec4 now(0.f);
        if (reg.valid(s.entity)) {
            Animation::getProperty(reg, s.entity, s.property, now);
            Animation::setProperty(reg, s.entity, s.property, s.value);
        }
        m_current.push_back(now);
    }
}

AnimationPanel::Suspend::~Suspend() {
    if (!m_scene || m_current.empty()) return;
    auto& reg = m_scene->getRegistry();
    for (size_t i = 0; i < m_current.size() && i < m_panel.m_saved.size(); ++i) {
        const Saved& s = m_panel.m_saved[i];
        if (reg.valid(s.entity)) Animation::setProperty(reg, s.entity, s.property, m_current[i]);
    }
}

// ══════════════════════════════════════════════════════════════════════════════
entt::entity AnimationPanel::choosePlayer(const entt::registry& reg, entt::entity selected) const {
    if (selected == entt::null || !reg.valid(selected)) {
        return (m_player != entt::null && reg.valid(m_player)) ? m_player : entt::null;
    }
    if (reg.all_of<AnimationPlayerComponent>(selected)) return selected;
    // Düzenlenen oynatıcının çocuğu seçildi: aynı oynatıcı kalır (iz eklemek için).
    if (m_player != entt::null && reg.valid(m_player) &&
        Hierarchy::isAncestorOrSelf(reg, m_player, selected))
        return m_player;
    for (entt::entity e = Hierarchy::parent(reg, selected); e != entt::null; e = Hierarchy::parent(reg, e))
        if (reg.all_of<AnimationPlayerComponent>(e)) return e;
    return entt::null;
}

float AnimationPanel::snapTime(float t) const {
    if (m_snap > 0.f && !ImGui::GetIO().KeyAlt) t = std::round(t / m_snap) * m_snap;
    return std::max(0.f, t);
}

void AnimationPanel::addKeyAt(entt::registry& reg, AnimationClip& clip, int trackIndex, float time) {
    AnimTrack& track = clip.tracks[static_cast<size_t>(trackIndex)];
    AnimKey key;
    key.time = std::clamp(time, 0.f, clip.length);
    if (track.events) {
        key.name = "olay";
    } else {
        const entt::entity target = Animation::resolve(reg, m_player, track.target);
        glm::vec4 value(0.f);
        // Önizlemede değer şu an sahnede görünendir (Inspector'da değiştirildiyse o).
        if (target == entt::null || !Animation::getProperty(reg, target, track.property, value)) {
            ValueType type;
            if (Animation::propertyType(track.property, type))
                Animation::sample(track, key.time, type, value);
        }
        key.value = value;
    }
    // Aynı zamanda anahtar varsa üzerine yazılır.
    for (size_t i = 0; i < track.keys.size(); ++i) {
        if (std::abs(track.keys[i].time - key.time) < 1e-3f) {
            track.keys[i].value = key.value;
            m_selTrack = trackIndex;
            m_selKey = static_cast<int>(i);
            changed();
            return;
        }
    }
    track.keys.push_back(key);
    track.sortKeys();
    for (size_t i = 0; i < track.keys.size(); ++i)
        if (track.keys[i].time == key.time) m_selKey = static_cast<int>(i);
    m_selTrack = trackIndex;
    changed();
}

// ══════════════════════════════════════════════════════════════════════════════
//  Çizim
// ══════════════════════════════════════════════════════════════════════════════
void AnimationPanel::draw(Scene* scene, entt::entity selected, bool playing, bool* open) {
    ImGui::SetNextWindowSize(ImVec2(900.f, 300.f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Animasyon", open)) {
        ImGui::End();
        return;
    }
    const auto& pal = EditorTheme::pal();
    auto emptyState = [&](const char* title, const char* line) {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::max(8.f, avail.y * 0.30f));
        const float w1 = ImGui::CalcTextSize(title).x, w2 = ImGui::CalcTextSize(line).x;
        ImGui::SetCursorPosX(std::max(8.f, (avail.x - w1) * 0.5f));
        ImGui::TextUnformatted(title);
        ImGui::SetCursorPosX(std::max(8.f, (avail.x - w2) * 0.5f));
        ImGui::TextColored(pal.textDim, "%s", line);
    };
    m_scene = scene;
    if (!scene) {
        emptyState("Sahne yok", "Bir sahne açıldığında animasyonlar burada düzenlenir.");
        ImGui::End();
        return;
    }
    auto& reg = scene->getRegistry();

    if (playing) {
        // Oynarken düzenleme yok: çalışan sahnedeki oynatıcının durumu.
        const entt::entity p = choosePlayer(reg, selected);
        if (p == entt::null) {
            emptyState("Oyun çalışıyor", "Animasyonları izlemek için Animasyon Oynatıcılı bir nesne seç.");
        } else {
            const auto& ap = reg.get<AnimationPlayerComponent>(p);
            const AnimationClip* clip = ap.currentClip();
            ImGui::TextColored(pal.textDim, "Çalan:");
            ImGui::SameLine();
            ImGui::Text("%s  %.2f / %.2f s%s", clip ? clip->name.c_str() : "-", ap.time,
                        clip ? clip->length : 0.f, ap.playing ? "" : "  (durdu)");
            if (clip) ImGui::ProgressBar(clip->length > 0.f ? ap.time / clip->length : 0.f, ImVec2(-FLT_MIN, 6.f), "");
        }
        ImGui::End();
        return;
    }

    const entt::entity player = choosePlayer(reg, selected);
    if (player != m_player) {
        endPreview(scene);
        m_player = player;
        m_clip = 0;
        m_time = 0.f;
        m_selTrack = m_selKey = -1;
    }
    if (m_player == entt::null) {
        if (selected != entt::null && reg.valid(selected)) {
            emptyState("Bu nesnede Animasyon Oynatıcı yok",
                       "Ekleyince konum, renk, kare, arayüz ve shader değerleri zamanla değişebilir.");
            const float bw = 220.f;
            ImGui::SetCursorPosX(std::max(8.f, (ImGui::GetContentRegionAvail().x - bw) * 0.5f));
            if (ImGui::Button("Animasyon Oynatıcı ekle", ImVec2(bw, 0.f))) {
                auto& ap = reg.emplace<AnimationPlayerComponent>(selected);
                AnimationClip clip;
                clip.name = "animasyon";
                ap.animations.push_back(clip);
                m_player = selected;
                changed();
            }
        } else {
            emptyState("Nesne seçilmedi", "Animasyonunu düzenlemek istediğin nesneyi seç.");
        }
        ImGui::End();
        return;
    }

    auto& ap = reg.get<AnimationPlayerComponent>(m_player);
    if (ap.animations.empty()) {
        emptyState("Animasyon yok", "İlk animasyonu oluştur; sonra + İz ile özellik ekle.");
        const float bw = 200.f;
        ImGui::SetCursorPosX(std::max(8.f, (ImGui::GetContentRegionAvail().x - bw) * 0.5f));
        if (ImGui::Button("Animasyon oluştur", ImVec2(bw, 0.f))) {
            AnimationClip clip;
            clip.name = "animasyon";
            ap.animations.push_back(clip);
            m_clip = 0;
            changed();
        }
        ImGui::End();
        return;
    }
    m_clip = std::clamp(m_clip, 0, static_cast<int>(ap.animations.size()) - 1);
    AnimationClip& clip = ap.animations[static_cast<size_t>(m_clip)];
    if (m_selTrack >= static_cast<int>(clip.tracks.size())) m_selTrack = m_selKey = -1;
    if (m_selTrack >= 0 && m_selKey >= static_cast<int>(clip.tracks[m_selTrack].keys.size())) m_selKey = -1;

    drawToolbar(reg, ap, clip);
    if (static_cast<size_t>(m_clip) >= ap.animations.size()) {   // animasyon silindi
        ImGui::End();
        return;
    }
    AnimationClip& current = ap.animations[static_cast<size_t>(m_clip)];
    drawTimeline(reg, current);
    drawKeyEditor(reg, current);

    // ▶ önizleme
    if (m_previewPlaying) {
        const float length = std::max(current.length, 0.01f);
        const float dt = ImGui::GetIO().DeltaTime * ap.speed;
        if (current.loop == AnimLoop::PingPong) {
            m_time += m_previewBackwards ? -dt : dt;
            if (m_time >= length) { m_time = length; m_previewBackwards = true; }
            if (m_time <= 0.f) { m_time = 0.f; m_previewBackwards = false; }
        } else {
            m_time += dt;
            if (m_time >= length) {
                if (current.loop == AnimLoop::Loop) m_time = std::fmod(m_time, length);
                else { m_time = length; m_previewPlaying = false; }
            }
        }
        m_needApply = true;
    }
    if (m_needApply) {
        applyPreview(reg, current);
        m_needApply = false;
    }
    ImGui::End();
}

void AnimationPanel::drawToolbar(entt::registry& reg, AnimationPlayerComponent& ap, AnimationClip& clip) {
    const auto& pal = EditorTheme::pal();
    (void)reg;
    // Animasyon seçimi
    ImGui::SetNextItemWidth(170.f);
    if (EditorUI::BeginCombo("##clip", clip.name.c_str())) {
        for (size_t i = 0; i < ap.animations.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(ap.animations[i].name.c_str(), static_cast<int>(i) == m_clip)) {
                if (static_cast<int>(i) != m_clip) {
                    endPreview(m_scene);
                    m_clip = static_cast<int>(i);
                    m_time = 0.f;
                    m_selTrack = m_selKey = -1;
                }
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine(0.f, 4.f);
    const ImVec2 btn(28.f, ImGui::GetFrameHeight());
    if (EditorUI::ToolButton("##newclip", Icon::Plus, false, true, "Yeni animasyon", btn)) {
        AnimationClip fresh;
        int n = static_cast<int>(ap.animations.size()) + 1;
        do { fresh.name = "animasyon " + std::to_string(n++); } while (ap.find(fresh.name) >= 0);
        ap.animations.push_back(fresh);
        m_clip = static_cast<int>(ap.animations.size()) - 1;
        m_time = 0.f;
        m_selTrack = m_selKey = -1;
        changed();
        return;
    }
    ImGui::SameLine(0.f, 4.f);
    if (EditorUI::ToolButton("##rename", Icon::File, false, true, "Yeniden adlandır", btn)) {
        std::snprintf(m_rename, sizeof(m_rename), "%s", clip.name.c_str());
        ImGui::OpenPopup("##renameclip");
    }
    if (ImGui::BeginPopup("##renameclip")) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(200.f);
        const bool enter = ImGui::InputText("##name", m_rename, sizeof(m_rename),
                                            ImGuiInputTextFlags_EnterReturnsTrue);
        if ((enter || ImGui::Button("Tamam")) && m_rename[0]) {
            if (ap.autoplay == clip.name) ap.autoplay = m_rename;
            clip.name = m_rename;
            changed();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::SameLine(0.f, 4.f);
    if (EditorUI::ToolButton("##delclip", Icon::Trash, false, true, "Animasyonu sil", btn)) {
        if (ap.autoplay == clip.name) ap.autoplay.clear();
        ap.animations.erase(ap.animations.begin() + m_clip);
        m_clip = std::max(0, m_clip - 1);
        m_selTrack = m_selKey = -1;
        changed();
        return;
    }

    // Süre, döngü, otomatik başlat
    sameLineOrWrap(ImGui::CalcTextSize("Süre").x + 78.f + 110.f + ImGui::CalcTextSize("Açılışta çal").x + 60.f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(pal.textDim, "Süre");
    ImGui::SameLine(0.f, 6.f);
    ImGui::SetNextItemWidth(78.f);
    if (ImGui::DragFloat("##length", &clip.length, 0.01f, 0.05f, 600.f, "%.2f s")) m_needApply = true;
    if (ImGui::IsItemDeactivatedAfterEdit()) changed();
    ImGui::SameLine(0.f, 6.f);
    ImGui::SetNextItemWidth(110.f);
    if (EditorUI::BeginCombo("##loop", kLoopNames[static_cast<int>(clip.loop)])) {
        for (int i = 0; i < 3; ++i)
            if (ImGui::Selectable(kLoopNames[i], static_cast<int>(clip.loop) == i)) {
                clip.loop = static_cast<AnimLoop>(i);
                changed();
            }
        ImGui::EndCombo();
    }
    ImGui::SameLine(0.f, 8.f);
    bool autoplay = ap.autoplay == clip.name;
    if (ImGui::Checkbox("Açılışta çal", &autoplay)) {
        ap.autoplay = autoplay ? clip.name : std::string();
        changed();
    }

    // Önizleme: başa, oynat/durdur, zaman
    sameLineOrWrap(btn.x * 2.f + 80.f + (m_preview ? ImGui::CalcTextSize("Önizlemeyi bitir").x + 20.f : 0.f));
    if (EditorUI::ToolButton("##tostart", Icon::Back, false, true, "Başa sar", btn)) {
        m_time = 0.f;
        m_needApply = true;
    }
    ImGui::SameLine(0.f, 4.f);
    if (EditorUI::ToolButton("##preview", m_previewPlaying ? Icon::Pause : Icon::Play, m_previewPlaying,
                             true, m_previewPlaying ? "Önizlemeyi duraklat" : "Önizle (sahnede oynat)", btn)) {
        m_previewPlaying = !m_previewPlaying;
        if (m_previewPlaying && m_time >= clip.length && clip.loop == AnimLoop::None) m_time = 0.f;
        m_needApply = true;
    }
    ImGui::SameLine(0.f, 8.f);
    ImGui::AlignTextToFramePadding();
    ImGui::Text("%.2f s", m_time);
    if (m_preview) {
        ImGui::SameLine(0.f, 8.f);
        if (ImGui::SmallButton("Önizlemeyi bitir")) endPreview(m_scene);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Animasyonun değiştirdiği değerler eski hallerine döner.");
    }

    // İz ekle, adım
    sameLineOrWrap(ImGui::CalcTextSize("Adım").x + 70.f + 80.f + 20.f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(pal.textDim, "Adım");
    ImGui::SameLine(0.f, 6.f);
    ImGui::SetNextItemWidth(70.f);
    ImGui::DragFloat("##snap", &m_snap, 0.005f, 0.f, 1.f, m_snap > 0.f ? "%.2f s" : "serbest");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Anahtarlar bu aralığa oturur (Alt basılıyken serbest).");
    ImGui::SameLine(0.f, 8.f);
    if (ImGui::Button("+ İz", ImVec2(80.f, 0.f))) {
        m_addTarget = m_player;
        ImGui::OpenPopup("##addtrack");
    }
    drawAddTrackPopup(reg, clip);
}

void AnimationPanel::drawAddTrackPopup(entt::registry& reg, AnimationClip& clip) {
    if (!ImGui::BeginPopup("##addtrack")) return;
    const auto& pal = EditorTheme::pal();
    if (m_addTarget == entt::null || !reg.valid(m_addTarget)) m_addTarget = m_player;
    // Hedef: oynatıcı ve altındakiler
    std::vector<std::pair<entt::entity, int>> nodes;
    collectSubtree(reg, m_player, 0, nodes);
    ImGui::TextColored(pal.textDim, "Hedef");
    ImGui::BeginChild("##targets", ImVec2(220.f, 220.f), true);
    for (const auto& [e, depth] : nodes) {
        const auto* tag = reg.try_get<TagComponent>(e);
        std::string label = std::string(static_cast<size_t>(depth) * 2, ' ') +
                            (e == m_player ? "Kendisi" : (tag ? tag->name : "?"));
        ImGui::PushID(static_cast<int>(entt::to_integral(e)));
        if (ImGui::Selectable(label.c_str(), e == m_addTarget)) m_addTarget = e;
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::TextColored(pal.textDim, "Özellik");
    ImGui::BeginChild("##props", ImVec2(250.f, 220.f), true);
    const std::string path = Animation::pathTo(reg, m_player, m_addTarget);
    auto add = [&](const std::string& property, bool events) {
        AnimTrack track;
        track.target = events ? std::string() : path;
        track.property = property;
        track.events = events;
        clip.tracks.push_back(track);
        const int index = static_cast<int>(clip.tracks.size()) - 1;
        if (!events) addKeyAt(reg, clip, index, m_time);   // ilk anahtar: şu anki değer
        else changed();
        m_selTrack = index;
        ImGui::CloseCurrentPopup();
    };
    const char* lastGroup = nullptr;
    for (const Animation::PropertyInfo& p : Animation::properties()) {
        if (!Animation::hasProperty(reg, m_addTarget, p.id)) continue;
        if (!lastGroup || std::strcmp(lastGroup, p.group) != 0) {
            ImGui::TextColored(pal.textDim, "%s", p.group);
            lastGroup = p.group;
        }
        const bool exists = std::any_of(clip.tracks.begin(), clip.tracks.end(), [&](const AnimTrack& t) {
            return !t.events && t.target == path && t.property == p.id; });
        if (ImGui::Selectable((std::string("  ") + p.label).c_str(), false,
                              exists ? ImGuiSelectableFlags_Disabled : 0))
            add(p.id, false);
    }
    // Shader parametreleri (doku olmayanlar)
    if (const auto* m = reg.try_get<ShaderMaterialComponent>(m_addTarget); m && !m->shaderPath.empty()) {
        if (const ShaderLibrary::Shader* sh = ShaderLibrary::load(m->shaderPath); sh && sh->compiled) {
            ImGui::TextColored(pal.textDim, "Shader");
            for (const ShaderParam& p : sh->info.params) {
                if (p.type == ShaderParamType::Sampler) continue;
                const std::string id = "shader:" + p.name;
                const bool exists = std::any_of(clip.tracks.begin(), clip.tracks.end(), [&](const AnimTrack& t) {
                    return !t.events && t.target == path && t.property == id; });
                if (ImGui::Selectable(("  " + p.name).c_str(), false, exists ? ImGuiSelectableFlags_Disabled : 0))
                    add(id, false);
            }
        }
    }
    ImGui::TextColored(pal.textDim, "Script");
    if (ImGui::Selectable("  Olay izi (adım sesi, vuruş anı)")) add("", true);
    ImGui::EndChild();
    ImGui::EndGroup();
    ImGui::EndPopup();
}

void AnimationPanel::drawTimeline(entt::registry& reg, AnimationClip& clip) {
    const auto& pal = EditorTheme::pal();
    const ImGuiIO& io = ImGui::GetIO();
    const float keyEditorH = ImGui::GetFrameHeightWithSpacing() + 10.f;
    const ImVec2 areaMin = ImGui::GetCursorScreenPos();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float areaH = std::max(80.f, avail.y - keyEditorH);
    const float canvasX = areaMin.x + kLabelWidth;
    const float canvasW = std::max(50.f, avail.x - kLabelWidth);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    auto timeToX = [&](float t) { return canvasX + kPad + (t - m_scroll) * m_pxPerSec; };
    auto xToTime = [&](float x) { return (x - canvasX - kPad) / m_pxPerSec + m_scroll; };

    // ── Cetvel ──────────────────────────────────────────────────────────
    const ImVec2 rulerMin(canvasX, areaMin.y), rulerMax(canvasX + canvasW, areaMin.y + kRulerHeight);
    dl->AddRectFilled(ImVec2(areaMin.x, areaMin.y), rulerMax, EditorTheme::U32(pal.bg1));
    dl->AddText(ImVec2(areaMin.x + 8.f, areaMin.y + 5.f), EditorTheme::U32(pal.textDim),
                clip.tracks.empty() ? "İz yok: + İz ile ekle" : "İzler");
    {
        // Etiketli çizgiler en az 60 piksel arayla.
        static const float steps[] = { 0.01f, 0.02f, 0.05f, 0.1f, 0.25f, 0.5f, 1.f, 2.f, 5.f, 10.f, 30.f, 60.f };
        float step = steps[0];
        for (float s : steps) { step = s; if (s * m_pxPerSec >= 60.f) break; }
        dl->PushClipRect(rulerMin, rulerMax, true);
        const float first = std::floor(m_scroll / step) * step;
        for (float t = first; timeToX(t) < rulerMax.x; t += step) {
            if (t < -1e-4f) continue;
            const float x = timeToX(t);
            dl->AddLine(ImVec2(x, rulerMax.y - 7.f), ImVec2(x, rulerMax.y), EditorTheme::U32(pal.textDim));
            char label[16];
            std::snprintf(label, sizeof(label), step < 0.1f ? "%.2f" : (step < 1.f ? "%.1f" : "%.0f"), t);
            dl->AddText(ImVec2(x + 3.f, rulerMin.y + 3.f), EditorTheme::U32(pal.textDim), label);
            const float half = step * 0.5f;
            const float hx = timeToX(t + half);
            dl->AddLine(ImVec2(hx, rulerMax.y - 4.f), ImVec2(hx, rulerMax.y), EditorTheme::U32(EditorTheme::alpha(pal.textDim, 0.5f)));
        }
        dl->PopClipRect();
    }
    ImGui::SetCursorScreenPos(rulerMin);
    ImGui::InvisibleButton("##ruler", ImVec2(canvasW, kRulerHeight));
    if (ImGui::IsItemActivated()) m_scrubbing = true;
    if (m_scrubbing) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            m_time = std::clamp(snapTime(xToTime(io.MousePos.x)), 0.f, clip.length);
            m_previewPlaying = false;
            m_needApply = true;
        } else {
            m_scrubbing = false;
        }
    }

    // ── İz satırları ────────────────────────────────────────────────────
    const ImVec2 rowsMin(areaMin.x, areaMin.y + kRulerHeight);
    ImGui::SetCursorScreenPos(rowsMin);
    ImGui::BeginChild("##rows", ImVec2(avail.x, areaH - kRulerHeight), false);
    ImDrawList* rdl = ImGui::GetWindowDrawList();
    const float childTop = ImGui::GetCursorScreenPos().y;
    const float endX = timeToX(clip.length);
    int removeTrack = -1;
    for (size_t i = 0; i < clip.tracks.size(); ++i) {
        AnimTrack& track = clip.tracks[i];
        ImGui::PushID(static_cast<int>(i));
        const float y = childTop + static_cast<float>(i) * kRowHeight;
        const bool rowSelected = static_cast<int>(i) == m_selTrack;
        // Satır zemini
        rdl->AddRectFilled(ImVec2(areaMin.x, y), ImVec2(canvasX + canvasW, y + kRowHeight),
                           EditorTheme::U32(rowSelected ? EditorTheme::alpha(pal.accent, 0.10f)
                                                        : (i % 2 ? pal.bg0 : EditorTheme::alpha(pal.bg1, 0.45f))));
        // Sol sütun: açık/kapalı, ad, ◆ ve sil
        ImGui::SetCursorScreenPos(ImVec2(areaMin.x + 6.f, y + (kRowHeight - ImGui::GetFrameHeight()) * 0.5f));
        if (ImGui::Checkbox("##on", &track.enabled)) { m_needApply = true; changed(); }
        ImGui::SameLine(0.f, 6.f);
        const std::string label = trackLabel(track);
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, track.enabled ? pal.text : pal.textDim);
        ImGui::TextUnformatted(label.c_str());
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", label.c_str());
        const ImVec2 small(22.f, ImGui::GetFrameHeight());
        ImGui::SetCursorScreenPos(ImVec2(canvasX - 52.f, y + (kRowHeight - small.y) * 0.5f));
        if (EditorUI::ToolButton("##addkey", Icon::Plus, false, true,
                                 track.events ? "Çizginin yerine olay ekle" : "Çizginin yerine anahtar ekle\n(şu anki değerle)",
                                 small))
            addKeyAt(reg, clip, static_cast<int>(i), m_time);
        ImGui::SameLine(0.f, 2.f);
        if (EditorUI::ToolButton("##deltrack", Icon::Trash, false, true, "İzi sil", small)) removeTrack = static_cast<int>(i);

        // Sağ: anahtarlar
        const ImVec2 cmin(canvasX, y), cmax(canvasX + canvasW, y + kRowHeight);
        rdl->PushClipRect(cmin, cmax, true);
        if (endX < cmax.x)
            rdl->AddRectFilled(ImVec2(std::max(endX, cmin.x), cmin.y), cmax,
                               EditorTheme::U32(EditorTheme::alpha(pal.bg0, 0.55f)));
        const float cy = y + kRowHeight * 0.5f;
        int hoveredKey = -1;
        for (size_t k = 0; k < track.keys.size(); ++k) {
            const float x = timeToX(track.keys[k].time);
            if (std::abs(io.MousePos.x - x) <= 6.f && std::abs(io.MousePos.y - cy) <= 8.f)
                hoveredKey = static_cast<int>(k);
        }
        for (size_t k = 0; k < track.keys.size(); ++k) {
            const AnimKey& key = track.keys[k];
            const float x = timeToX(key.time);
            const bool sel = rowSelected && static_cast<int>(k) == m_selKey;
            const ImU32 col = EditorTheme::U32(sel ? pal.accent
                                                   : (static_cast<int>(k) == hoveredKey ? pal.text
                                                   : (track.events ? pal.accent2 : EditorTheme::alpha(pal.text, 0.75f))));
            if (track.events) {
                rdl->AddTriangleFilled(ImVec2(x, cy - 7.f), ImVec2(x + 6.f, cy + 6.f), ImVec2(x - 6.f, cy + 6.f), col);
            } else {
                const float r = sel ? 6.5f : 5.5f;
                rdl->AddQuadFilled(ImVec2(x, cy - r), ImVec2(x + r, cy), ImVec2(x, cy + r), ImVec2(x - r, cy), col);
                if (key.ease == AnimEase::Step)   // atlama: kare uç
                    rdl->AddLine(ImVec2(x, cy), ImVec2(x + 10.f, cy), col, 1.5f);
            }
            if (track.events && !key.name.empty())
                rdl->AddText(ImVec2(x + 8.f, cy - 8.f), EditorTheme::U32(pal.textDim), key.name.c_str());
        }
        rdl->PopClipRect();

        ImGui::SetCursorScreenPos(cmin);
        ImGui::InvisibleButton("##canvas", ImVec2(canvasW, kRowHeight));
        const bool rowHovered = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
            m_selTrack = static_cast<int>(i);
            m_selKey = hoveredKey;
            if (hoveredKey >= 0) { m_dragTrack = static_cast<int>(i); m_dragKey = hoveredKey; }
        }
        if (rowHovered && hoveredKey < 0 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            addKeyAt(reg, clip, static_cast<int>(i), snapTime(xToTime(io.MousePos.x)));
        if (rowHovered && hoveredKey >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            m_ctxTrack = static_cast<int>(i);
            m_ctxKey = hoveredKey;
            m_selTrack = m_ctxTrack;
            m_selKey = m_ctxKey;
            ImGui::OpenPopup("##keyctx");
        }
        ImGui::PopID();
    }
    ImGui::Dummy(ImVec2(1.f, static_cast<float>(clip.tracks.size()) * kRowHeight + 4.f));
    if (removeTrack >= 0) {
        clip.tracks.erase(clip.tracks.begin() + removeTrack);
        m_selTrack = m_selKey = m_dragTrack = m_dragKey = -1;
        m_needApply = true;
        changed();
    }

    // Sağ tık: eğri ve sil
    if (ImGui::BeginPopup("##keyctx")) {
        if (m_ctxTrack >= 0 && m_ctxTrack < static_cast<int>(clip.tracks.size()) && m_ctxKey >= 0 &&
            m_ctxKey < static_cast<int>(clip.tracks[m_ctxTrack].keys.size())) {
            AnimTrack& track = clip.tracks[m_ctxTrack];
            AnimKey& key = track.keys[m_ctxKey];
            if (!track.events) {
                ImGui::TextDisabled("Sonraki anahtara geçiş");
                for (int e = 0; e < 7; ++e)
                    if (ImGui::MenuItem(kEaseNames[e], nullptr, static_cast<int>(key.ease) == e)) {
                        key.ease = static_cast<AnimEase>(e);
                        m_needApply = true;
                        changed();
                    }
                ImGui::Separator();
            }
            if (ImGui::MenuItem("Sil", "Del")) {
                track.keys.erase(track.keys.begin() + m_ctxKey);
                m_selKey = -1;
                m_needApply = true;
                changed();
            }
        }
        ImGui::EndPopup();
    }

    // Anahtar sürükleme
    if (m_dragTrack >= 0 && m_dragTrack < static_cast<int>(clip.tracks.size())) {
        AnimTrack& track = clip.tracks[m_dragTrack];
        if (m_dragKey >= 0 && m_dragKey < static_cast<int>(track.keys.size())) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.f)) {
                    track.keys[m_dragKey].time = std::clamp(snapTime(xToTime(io.MousePos.x)), 0.f, clip.length);
                    m_needApply = true;
                }
            } else {
                // Bırakıldı: sırala, seçimi taşı.
                const float t = track.keys[m_dragKey].time;
                const std::string name = track.keys[m_dragKey].name;
                track.sortKeys();
                for (size_t k = 0; k < track.keys.size(); ++k)
                    if (track.keys[k].time == t && track.keys[k].name == name) m_selKey = static_cast<int>(k);
                m_dragTrack = m_dragKey = -1;
                m_needApply = true;
                changed();
            }
        }
    } else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        m_dragTrack = m_dragKey = -1;
    }

    // Seçili anahtarı sil (Del / Backspace), yakınlık (Ctrl + tekerlek), kaydırma (Shift + tekerlek)
    const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
    if (hovered && m_selTrack >= 0 && m_selKey >= 0 &&
        (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)) &&
        !ImGui::GetIO().WantTextInput) {
        auto& keys = clip.tracks[m_selTrack].keys;
        if (m_selKey < static_cast<int>(keys.size())) {
            keys.erase(keys.begin() + m_selKey);
            m_selKey = -1;
            m_needApply = true;
            changed();
        }
    }
    ImGui::EndChild();

    if (ImGui::IsMouseHoveringRect(ImVec2(canvasX, areaMin.y), ImVec2(canvasX + canvasW, areaMin.y + areaH)) &&
        io.MouseWheel != 0.f) {
        if (io.KeyCtrl || io.KeySuper) {
            const float anchor = xToTime(io.MousePos.x);
            m_pxPerSec = std::clamp(m_pxPerSec * std::pow(1.15f, io.MouseWheel), 20.f, 4000.f);
            m_scroll = std::max(0.f, anchor - (io.MousePos.x - canvasX - kPad) / m_pxPerSec);
        } else if (io.KeyShift) {
            m_scroll = std::max(0.f, m_scroll - io.MouseWheel * 60.f / m_pxPerSec);
        }
    }
    if (io.MouseWheelH != 0.f &&
        ImGui::IsMouseHoveringRect(ImVec2(canvasX, areaMin.y), ImVec2(canvasX + canvasW, areaMin.y + areaH)))
        m_scroll = std::max(0.f, m_scroll - io.MouseWheelH * 60.f / m_pxPerSec);

    // Oynatma çizgisi ve sonu (cetvel + satırlar)
    ImDrawList* top = ImGui::GetWindowDrawList();
    top->PushClipRect(ImVec2(canvasX, areaMin.y), ImVec2(canvasX + canvasW, areaMin.y + areaH), true);
    if (endX > canvasX)
        top->AddLine(ImVec2(endX, areaMin.y), ImVec2(endX, areaMin.y + areaH),
                     EditorTheme::U32(EditorTheme::alpha(pal.textDim, 0.6f)), 1.f);
    const float px = timeToX(m_time);
    top->AddLine(ImVec2(px, areaMin.y), ImVec2(px, areaMin.y + areaH), EditorTheme::U32(pal.accent), 2.f);
    top->AddTriangleFilled(ImVec2(px - 6.f, areaMin.y), ImVec2(px + 6.f, areaMin.y),
                           ImVec2(px, areaMin.y + 8.f), EditorTheme::U32(pal.accent));
    top->PopClipRect();
    ImGui::SetCursorScreenPos(ImVec2(areaMin.x, areaMin.y + areaH + 4.f));
}

void AnimationPanel::drawKeyEditor(entt::registry& reg, AnimationClip& clip) {
    const auto& pal = EditorTheme::pal();
    (void)reg;
    if (m_selTrack < 0 || m_selTrack >= static_cast<int>(clip.tracks.size()) || m_selKey < 0 ||
        m_selKey >= static_cast<int>(clip.tracks[m_selTrack].keys.size())) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(pal.textDim, "Çift tık: anahtar  ·  sürükle: zaman  ·  sağ tık: eğri  ·  Ctrl+tekerlek: yakınlaş");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Çift tık: o zamana anahtar ekler (şu anki değerle)\n"
                              "Sürükle: anahtarın zamanını değiştirir (Alt: adımsız)\n"
                              "Sağ tık: geçiş eğrisi, sil  ·  Del: seçili anahtarı siler\n"
                              "Ctrl + tekerlek: yakınlaş  ·  Shift + tekerlek: kaydır");
        return;
    }
    AnimTrack& track = clip.tracks[m_selTrack];
    AnimKey& key = track.keys[m_selKey];
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(pal.textDim, "Anahtar");
    ImGui::SameLine(0.f, 10.f);
    ImGui::SetNextItemWidth(90.f);
    if (ImGui::DragFloat("##ktime", &key.time, 0.01f, 0.f, clip.length, "%.2f s")) m_needApply = true;
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        const float t = key.time;
        track.sortKeys();
        for (size_t k = 0; k < track.keys.size(); ++k) if (track.keys[k].time == t) m_selKey = static_cast<int>(k);
        changed();
        return;
    }
    ImGui::SameLine(0.f, 10.f);
    if (track.events) {
        ImGui::SetNextItemWidth(220.f);
        char buf[128];
        std::snprintf(buf, sizeof(buf), "%s", key.name.c_str());
        if (ImGui::InputText("##kname", buf, sizeof(buf))) key.name = buf;
        if (ImGui::IsItemDeactivatedAfterEdit()) changed();
        ImGui::SameLine(0.f, 8.f);
        ImGui::TextColored(pal.textDim, "Script: onAnimationEvent(\"ad\", ...)  ·  \"ses:dosya.wav\" sesi çalar");
        return;
    }
    ValueType type = ValueType::Float;
    Animation::propertyType(track.property, type);
    bool edited = false;
    ImGui::SetNextItemWidth(220.f);
    switch (type) {
    case ValueType::Float: edited = ImGui::DragFloat("##kval", &key.value.x, 0.05f); break;
    case ValueType::Vec2:  edited = ImGui::DragFloat2("##kval", &key.value.x, 0.5f); break;
    case ValueType::Color: edited = EditorUI::ColorField("##kval", &key.value.x, 220.f); break;
    case ValueType::Bool: {
        bool on = key.value.x > 0.5f;
        if (ImGui::Checkbox("##kval", &on)) { key.value.x = on ? 1.f : 0.f; edited = true; }
        break;
    }
    case ValueType::Int: {
        int v = static_cast<int>(key.value.x);
        if (ImGui::DragInt("##kval", &v, 0.2f)) { key.value.x = static_cast<float>(v); edited = true; }
        break;
    }
    }
    if (edited) m_needApply = true;
    if (ImGui::IsItemDeactivatedAfterEdit() || (edited && (type == ValueType::Bool || type == ValueType::Color)))
        changed();
    ImGui::SameLine(0.f, 10.f);
    ImGui::SetNextItemWidth(130.f);
    if (EditorUI::BeginCombo("##kease", kEaseNames[static_cast<int>(key.ease)])) {
        for (int e = 0; e < 7; ++e)
            if (ImGui::Selectable(kEaseNames[e], static_cast<int>(key.ease) == e)) {
                key.ease = static_cast<AnimEase>(e);
                m_needApply = true;
                changed();
            }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Bu anahtardan bir sonrakine geçişin eğrisi.");
}
