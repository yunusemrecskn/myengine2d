#include "Editor/Panels/AnimationTreePanel.h"
#include "Editor/UI/EditorWidgets.h"
#include "Editor/UI/EditorTheme.h"
#include "Scene/Scene.h"
#include "Scene/Components/Components.h"
#include "Systems/AnimationTree.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>

namespace {

// Nesnedeki oynatılabilir animasyonlar: AnimationPlayer'ınkiler, sonra sprite klipleri.
std::vector<std::string> animationNames(const entt::registry& reg, entt::entity e) {
    std::vector<std::string> out;
    if (const auto* ap = reg.try_get<AnimationPlayerComponent>(e))
        for (const AnimationClip& c : ap->animations) out.push_back(c.name);
    if (const auto* sprite = reg.try_get<SpriteAnimationComponent>(e))
        for (const SpriteClip& c : sprite->clips)
            if (std::find(out.begin(), out.end(), c.name) == out.end()) out.push_back(c.name);
    return out;
}

bool animationCombo(const char* id, std::string& value, const std::vector<std::string>& names) {
    bool changed = false;
    if (EditorUI::BeginCombo(id, value.empty() ? "—" : value.c_str())) {
        for (const std::string& n : names)
            if (ImGui::Selectable(n.c_str(), n == value)) { value = n; changed = true; }
        if (names.empty()) ImGui::TextDisabled("Nesnede animasyon ya da sprite klibi yok.");
        ImGui::EndCombo();
    }
    return changed;
}

std::string uniqueName(const std::string& base, const std::function<bool(const std::string&)>& taken) {
    if (!taken(base)) return base;
    for (int n = 2;; ++n)
        if (const std::string name = base + " " + std::to_string(n); !taken(name)) return name;
}

ImVec2 add(ImVec2 a, ImVec2 b) { return ImVec2(a.x + b.x, a.y + b.y); }
ImVec2 sub(ImVec2 a, ImVec2 b) { return ImVec2(a.x - b.x, a.y - b.y); }

float segmentDistance(ImVec2 p, ImVec2 a, ImVec2 b) {
    const ImVec2 ab = sub(b, a), ap = sub(p, a);
    const float len2 = ab.x * ab.x + ab.y * ab.y;
    const float t = len2 > 0.f ? std::clamp((ap.x * ab.x + ap.y * ab.y) / len2, 0.f, 1.f) : 0.f;
    const ImVec2 q(a.x + ab.x * t - p.x, a.y + ab.y * t - p.y);
    return std::sqrt(q.x * q.x + q.y * q.y);
}

// Kutunun kenarında, merkezden dir yönündeki nokta.
ImVec2 edgePoint(ImVec2 center, ImVec2 half, ImVec2 dir) {
    const float ax = std::fabs(dir.x), ay = std::fabs(dir.y);
    const float s = std::min(ax > 1e-5f ? half.x / ax : 1e9f, ay > 1e-5f ? half.y / ay : 1e9f);
    return ImVec2(center.x + dir.x * s, center.y + dir.y * s);
}

const char* compareLabel(AnimCompare op) {
    switch (op) {
        case AnimCompare::IsTrue:   return "açık";
        case AnimCompare::IsFalse:  return "kapalı";
        case AnimCompare::Greater:  return ">";
        case AnimCompare::Less:     return "<";
        case AnimCompare::Equal:    return "=";
        case AnimCompare::NotEqual: return "≠";
    }
    return "?";
}

const char* typeLabel(AnimParamType t) {
    switch (t) {
        case AnimParamType::Bool:    return "Bayrak";
        case AnimParamType::Float:   return "Sayı";
        case AnimParamType::Trigger: return "Tetik";
    }
    return "?";
}

std::string conditionText(const AnimationTreeComponent& tree, const AnimTransition& tr) {
    std::string out;
    for (const AnimCondition& c : tr.conditions) {
        if (!out.empty()) out += " ve ";
        out += c.param;
        const int i = tree.findParam(c.param);
        const bool number = i >= 0 && tree.params[static_cast<size_t>(i)].type == AnimParamType::Float;
        if (number) {
            char v[32];
            std::snprintf(v, sizeof(v), " %s %g", compareLabel(c.op), c.value);
            out += v;
        } else if (c.op == AnimCompare::IsFalse) {
            out += " değil";
        }
    }
    if (tr.atEnd) out += out.empty() ? "bitince" : " (bitince)";
    return out;
}

} // namespace

void AnimationTreePanel::select(int state, int transition) {
    m_state = state;
    m_transition = transition;
    m_stateNameFor = -1;
}

void AnimationTreePanel::removeState(AnimationTreeComponent& tree, int index) {
    if (index < 0 || index >= static_cast<int>(tree.states.size())) return;
    const std::string name = tree.states[static_cast<size_t>(index)].name;
    tree.states.erase(tree.states.begin() + index);
    tree.transitions.erase(std::remove_if(tree.transitions.begin(), tree.transitions.end(),
                                          [&](const AnimTransition& t) { return t.from == index || t.to == index; }),
                           tree.transitions.end());
    for (AnimTransition& t : tree.transitions) {
        if (t.from > index) --t.from;
        if (t.to > index) --t.to;
    }
    if (tree.start == name) tree.start = tree.states.empty() ? std::string() : tree.states.front().name;
    tree.current = -1;   // oynarken: başlangıçtan sürer
    select(-1, -1);
}

bool AnimationTreePanel::draw(Scene* scene, entt::entity selected, bool playing, bool* open) {
    if (open && !*open) return false;
    if (!EditorUI::BeginPanel("Durum Makinesi", open)) {
        ImGui::End();
        return false;
    }
    entt::registry* reg = scene ? &scene->getRegistry() : nullptr;
    AnimationTreeComponent* tree = reg && selected != entt::null && reg->valid(selected)
                                       ? reg->try_get<AnimationTreeComponent>(selected) : nullptr;
    if (!tree) {
        ImGui::TextDisabled("Animasyon Ağacı olan bir nesne seç.");
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("Inspector > Bileşen ekle > Görünüm > Animasyon Ağacı. Durumlar nesnenin "
                            "Animasyon Oynatıcı animasyonlarını ya da sprite kliplerini oynatır; script "
                            "yalnız parametreleri yazar (setAnimParam, setAnimFlag, fireAnimTrigger).");
        ImGui::PopTextWrapPos();
        ImGui::End();
        return false;
    }
    if (m_entity != selected) {
        m_entity = selected;
        select(-1, -1);
        m_paramNames.clear();
        m_frame = true;
        m_viewTouched = false;
    }
    if (m_testSelect[0] != -2) {
        select(m_testSelect[0], m_testSelect[1]);
        m_testSelect = { -2, -2 };
    }
    if (m_state >= static_cast<int>(tree->states.size())) select(-1, -1);
    if (m_transition >= static_cast<int>(tree->transitions.size())) select(-1, -1);

    bool changed = false;
    const float sideW = std::min(300.f, ImGui::GetContentRegionAvail().x * 0.4f);
    ImGui::BeginChild("##treeside", ImVec2(sideW, 0.f), ImGuiChildFlags_None);
    changed |= drawSidebar(*reg, selected, *tree, playing);
    ImGui::EndChild();
    ImGui::SameLine(0.f, 6.f);
    ImGui::BeginChild("##treecanvas", ImVec2(0.f, 0.f), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    changed |= drawCanvas(*tree, playing);
    ImGui::EndChild();
    ImGui::End();
    return changed;
}

bool AnimationTreePanel::drawSidebar(entt::registry& reg, entt::entity e, AnimationTreeComponent& tree, bool playing) {
    bool changed = drawParams(tree, playing);
    ImGui::Spacing();
    if (m_state >= 0) changed |= drawStateProps(reg, e, tree);
    else if (m_transition >= 0) changed |= drawTransitionProps(tree);
    else {
        ImGui::Separator();
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("Çift tık: yeni durum. Kutunun sağındaki noktadan başka kutuya sürükle: "
                            "geçiş. Kutuya ya da oka tıkla: ayarları burada. Delete: seçileni sil.");
        ImGui::PopTextWrapPos();
    }
    return changed;
}

bool AnimationTreePanel::drawParams(AnimationTreeComponent& tree, bool playing) {
    bool changed = false;
    if (!EditorUI::ComponentHeader("tree_params", EditorUI::Icon::Code, "Parametreler")) return false;
    if (m_paramNames.size() != tree.params.size()) {
        m_paramNames.assign(tree.params.size(), {});
        for (size_t i = 0; i < tree.params.size(); ++i)
            std::snprintf(m_paramNames[i].data(), m_paramNames[i].size(), "%s", tree.params[i].name.c_str());
    }
    if (playing) ImGui::TextDisabled("Oynarken: güncel değerler (denemek için değiştir).");
    int remove = -1;
    const float x = ImGui::GetFrameHeight();
    for (size_t i = 0; i < tree.params.size(); ++i) {
        AnimParam& p = tree.params[i];
        ImGui::PushID(static_cast<int>(i));
        const float avail = ImGui::GetContentRegionAvail().x;
        ImGui::SetNextItemWidth(avail * 0.42f);
        ImGui::InputText("##pn", m_paramNames[i].data(), m_paramNames[i].size());
        if (ImGui::IsItemDeactivatedAfterEdit() && m_paramNames[i][0] && p.name != m_paramNames[i].data()) {
            const std::string old = p.name;
            p.name = uniqueName(m_paramNames[i].data(), [&](const std::string& n) { return tree.findParam(n) >= 0; });
            std::snprintf(m_paramNames[i].data(), m_paramNames[i].size(), "%s", p.name.c_str());
            for (AnimTransition& t : tree.transitions)
                for (AnimCondition& c : t.conditions)
                    if (c.param == old) c.param = p.name;
            for (AnimState& s : tree.states)
                if (s.blendParam == old) s.blendParam = p.name;
            changed = true;
        }
        ImGui::SameLine(0.f, 4.f);
        ImGui::SetNextItemWidth(avail * 0.30f);
        if (EditorUI::BeginCombo("##pt", typeLabel(p.type))) {
            for (int t = 0; t < 3; ++t)
                if (ImGui::Selectable(typeLabel(static_cast<AnimParamType>(t)), static_cast<int>(p.type) == t)) {
                    p.type = static_cast<AnimParamType>(t);
                    if (p.type != AnimParamType::Float) p.value = p.value > 0.5f ? 1.f : 0.f;
                    changed = true;
                }
            ImGui::EndCombo();
        }
        ImGui::SameLine(0.f, 4.f);
        // Oynarken güncel değer, düzenlerken varsayılan.
        float* value = playing && i < tree.values.size() ? &tree.values[i] : &p.value;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - x - 4.f);
        if (p.type == AnimParamType::Float) {
            ImGui::DragFloat("##pv", value, 0.1f, 0.f, 0.f, "%.2f");
            changed |= !playing && ImGui::IsItemDeactivatedAfterEdit();
        } else {
            bool on = *value > 0.5f;
            if (ImGui::Checkbox("##pv", &on)) {
                *value = on ? 1.f : 0.f;
                changed |= !playing;
            }
        }
        ImGui::SameLine(0.f, 4.f);
        if (ImGui::Button("×", ImVec2(x, 0.f))) remove = static_cast<int>(i);
        ImGui::PopID();
    }
    if (remove >= 0) {
        tree.params.erase(tree.params.begin() + remove);
        if (remove < static_cast<int>(tree.values.size())) tree.values.erase(tree.values.begin() + remove);
        m_paramNames.clear();
        changed = true;
    }
    if (ImGui::Button("+ Parametre")) {
        AnimParam p;
        p.name = uniqueName("parametre", [&](const std::string& n) { return tree.findParam(n) >= 0; });
        tree.params.push_back(p);
        m_paramNames.clear();
        changed = true;
    }
    return changed;
}

bool AnimationTreePanel::drawStateProps(entt::registry& reg, entt::entity e, AnimationTreeComponent& tree) {
    bool changed = false;
    AnimState& s = tree.states[static_cast<size_t>(m_state)];
    if (!EditorUI::ComponentHeader("tree_state", EditorUI::Icon::Play, "Durum")) return false;
    if (m_stateNameFor != m_state) {
        m_stateNameFor = m_state;
        std::snprintf(m_stateName.data(), m_stateName.size(), "%s", s.name.c_str());
    }
    const std::vector<std::string> names = animationNames(reg, e);
    if (EditorUI::BeginProperties("##stateprops")) {
        EditorUI::Property("Ad");
        ImGui::InputText("##sn", m_stateName.data(), m_stateName.size());
        if (ImGui::IsItemDeactivatedAfterEdit() && m_stateName[0] && s.name != m_stateName.data()) {
            const std::string old = s.name;
            s.name = uniqueName(m_stateName.data(), [&](const std::string& n) { return tree.findState(n) >= 0; });
            std::snprintf(m_stateName.data(), m_stateName.size(), "%s", s.name.c_str());
            if (tree.start == old) tree.start = s.name;
            changed = true;
        }
        bool blend = !s.blendParam.empty();
        EditorUI::Property("1D karışım", "Durum bir sayı parametresine göre animasyonlar arasında karışır\n"
                                         "(ör. hız 0 → bekle, 120 → yürü, 300 → koş).");
        if (ImGui::Checkbox("##blend", &blend)) {
            s.blendParam.clear();
            if (blend) {
                for (const AnimParam& p : tree.params)
                    if (p.type == AnimParamType::Float) { s.blendParam = p.name; break; }
                if (s.blendParam.empty()) {
                    tree.params.push_back({ uniqueName("hiz", [&](const std::string& n) { return tree.findParam(n) >= 0; }),
                                            AnimParamType::Float, 0.f });
                    s.blendParam = tree.params.back().name;
                    m_paramNames.clear();
                }
                if (s.points.empty() && !s.animation.empty()) s.points.push_back({ 0.f, s.animation });
            }
            changed = true;
        }
        if (s.blendParam.empty()) {
            EditorUI::Property("Animasyon", "Önce Animasyon Oynatıcı'da bu adda animasyon aranır,\n"
                                            "yoksa Sprite Animasyonu'nda bu adda klip.");
            changed |= animationCombo("##anim", s.animation, names);
        } else {
            EditorUI::Property("Parametre");
            if (EditorUI::BeginCombo("##bp", s.blendParam.c_str())) {
                for (const AnimParam& p : tree.params)
                    if (p.type == AnimParamType::Float && ImGui::Selectable(p.name.c_str(), p.name == s.blendParam)) {
                        s.blendParam = p.name;
                        changed = true;
                    }
                ImGui::EndCombo();
            }
        }
        EditorUI::Property("Hız", "1 = normal. Animasyon Oynatıcı'nın hızı ve sprite kliplerinin çarpanı.");
        ImGui::DragFloat("##speed", &s.speed, 0.01f, 0.f, 10.f, "%.2f");
        changed |= ImGui::IsItemDeactivatedAfterEdit();
        EditorUI::EndProperties();
    }
    if (!s.blendParam.empty()) {
        ImGui::TextDisabled("Noktalar (%s değeri → animasyon)", s.blendParam.c_str());
        int remove = -1;
        const float x = ImGui::GetFrameHeight();
        for (size_t i = 0; i < s.points.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            ImGui::SetNextItemWidth(70.f);
            ImGui::DragFloat("##at", &s.points[i].at, 0.5f, 0.f, 0.f, "%.1f");
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                std::stable_sort(s.points.begin(), s.points.end(),
                                 [](const AnimBlendPoint& a, const AnimBlendPoint& b) { return a.at < b.at; });
                changed = true;
            }
            ImGui::SameLine(0.f, 4.f);
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - x - 4.f);
            changed |= animationCombo("##pa", s.points[i].animation, names);
            ImGui::SameLine(0.f, 4.f);
            if (ImGui::Button("×", ImVec2(x, 0.f))) remove = static_cast<int>(i);
            ImGui::PopID();
        }
        if (remove >= 0) {
            s.points.erase(s.points.begin() + remove);
            changed = true;
        }
        if (ImGui::Button("+ Nokta")) {
            const float at = s.points.empty() ? 0.f : s.points.back().at + 100.f;
            s.points.push_back({ at, names.empty() ? std::string() : names.front() });
            changed = true;
        }
    }
    ImGui::Spacing();
    const bool isStart = tree.start == s.name || (tree.start.empty() && m_state == 0);
    ImGui::BeginDisabled(isStart);
    if (ImGui::Button(isStart ? "Başlangıç durumu" : "Başlangıç durumu yap")) {
        tree.start = s.name;
        changed = true;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Durumu sil")) {
        removeState(tree, m_state);
        changed = true;
    }
    return changed;
}

bool AnimationTreePanel::drawTransitionProps(AnimationTreeComponent& tree) {
    bool changed = false;
    AnimTransition& tr = tree.transitions[static_cast<size_t>(m_transition)];
    if (!EditorUI::ComponentHeader("tree_transition", EditorUI::Icon::Redo, "Geçiş")) return false;
    const std::string from = tr.from < 0 ? "Herhangi durum" : tree.states[static_cast<size_t>(tr.from)].name;
    ImGui::Text("%s  →  %s", from.c_str(), tree.states[static_cast<size_t>(tr.to)].name.c_str());
    ImGui::PushTextWrapPos(0.f);
    ImGui::TextDisabled("Koşulların hepsi sağlanınca geçer (koşulsuz: hemen).");
    ImGui::PopTextWrapPos();
    int remove = -1;
    const float x = ImGui::GetFrameHeight();
    for (size_t i = 0; i < tr.conditions.size(); ++i) {
        AnimCondition& c = tr.conditions[i];
        ImGui::PushID(static_cast<int>(i));
        const int pi = tree.findParam(c.param);
        const AnimParamType type = pi >= 0 ? tree.params[static_cast<size_t>(pi)].type : AnimParamType::Bool;
        const float avail = ImGui::GetContentRegionAvail().x;
        ImGui::SetNextItemWidth(avail * 0.42f);
        if (EditorUI::BeginCombo("##cp", c.param.empty() ? "—" : c.param.c_str())) {
            for (const AnimParam& p : tree.params)
                if (ImGui::Selectable(p.name.c_str(), p.name == c.param)) {
                    c.param = p.name;
                    c.op = p.type == AnimParamType::Float ? AnimCompare::Greater : AnimCompare::IsTrue;
                    changed = true;
                }
            ImGui::EndCombo();
        }
        ImGui::SameLine(0.f, 4.f);
        const bool number = type == AnimParamType::Float;
        ImGui::SetNextItemWidth(number ? 52.f : ImGui::GetContentRegionAvail().x - x - 4.f);
        if (EditorUI::BeginCombo("##co", compareLabel(c.op))) {
            const AnimCompare boolOps[] = { AnimCompare::IsTrue, AnimCompare::IsFalse };
            const AnimCompare numOps[] = { AnimCompare::Greater, AnimCompare::Less, AnimCompare::Equal, AnimCompare::NotEqual };
            const AnimCompare* ops = number ? numOps : boolOps;
            const int count = number ? 4 : (type == AnimParamType::Trigger ? 1 : 2);
            for (int k = 0; k < count; ++k)
                if (ImGui::Selectable(compareLabel(ops[k]), ops[k] == c.op)) { c.op = ops[k]; changed = true; }
            ImGui::EndCombo();
        }
        if (number) {
            ImGui::SameLine(0.f, 4.f);
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - x - 4.f);
            ImGui::DragFloat("##cv", &c.value, 0.1f, 0.f, 0.f, "%.2f");
            changed |= ImGui::IsItemDeactivatedAfterEdit();
        }
        ImGui::SameLine(0.f, 4.f);
        if (ImGui::Button("×", ImVec2(x, 0.f))) remove = static_cast<int>(i);
        ImGui::PopID();
    }
    if (remove >= 0) {
        tr.conditions.erase(tr.conditions.begin() + remove);
        changed = true;
    }
    ImGui::BeginDisabled(tree.params.empty());
    if (ImGui::Button("+ Koşul")) {
        const AnimParam& p = tree.params.front();
        tr.conditions.push_back({ p.name, p.type == AnimParamType::Float ? AnimCompare::Greater : AnimCompare::IsTrue, 0.f });
        changed = true;
    }
    ImGui::EndDisabled();
    if (tree.params.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Önce yukarıda bir parametre ekleyin.");
    if (EditorUI::BeginProperties("##trprops")) {
        EditorUI::Property("Bitince geç", "Kaynak durumun animasyonu bitene kadar bekler\n"
                                          "(döngülü animasyonda bir tur).");
        changed |= ImGui::Checkbox("##atend", &tr.atEnd);
        EditorUI::Property("Geçiş süresi", "Animasyon Oynatıcı animasyonları bu sürede karışarak geçer;\n"
                                           "sprite klipleri hemen geçer.");
        ImGui::DragFloat("##fade", &tr.fade, 0.01f, 0.f, 2.f, "%.2f sn");
        changed |= ImGui::IsItemDeactivatedAfterEdit();
        EditorUI::EndProperties();
    }
    if (ImGui::Button("Geçişi sil")) {
        tree.transitions.erase(tree.transitions.begin() + m_transition);
        select(-1, -1);
        changed = true;
    }
    return changed;
}

bool AnimationTreePanel::drawCanvas(AnimationTreeComponent& tree, bool playing) {
    bool changed = false;
    const auto& pal = EditorTheme::pal();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x < 50.f || size.y < 50.f) return false;
    const ImGuiIO& io = ImGui::GetIO();

    const float fs = ImGui::GetFontSize();
    // Grafik birimleri (dosyadaki konumlar) yakınlaştırmayla ekrana ölçeklenir.
    const ImVec2 nodeG(fs * 9.f, fs * 2.6f);
    const float z = m_zoom;
    const ImVec2 nodeSize(nodeG.x * z, nodeG.y * z), half(nodeSize.x * 0.5f, nodeSize.y * 0.5f);
    // "Herhangi durum" kutusu durumların solunda durur (dosyaya yazılmaz).
    ImVec2 minPos(0.f, 0.f), maxPos(0.f, 0.f);
    for (size_t i = 0; i < tree.states.size(); ++i) {
        const glm::vec2 p = tree.states[i].position;
        if (i == 0) { minPos = maxPos = ImVec2(p.x, p.y); continue; }
        minPos = ImVec2(std::min(minPos.x, p.x), std::min(minPos.y, p.y));
        maxPos = ImVec2(std::max(maxPos.x, p.x), std::max(maxPos.y, p.y));
    }
    const ImVec2 anyPos(minPos.x - nodeG.x - fs * 4.f, minPos.y);
    // Panel ilk açılışta yerleşirken tuval boyu birkaç kare değişir: kullanıcı
    // görünüme dokunana kadar her boy değişiminde yeniden ortalanır.
    if (!m_viewTouched && (size.x != m_lastCanvas.x || size.y != m_lastCanvas.y)) m_frame = true;
    m_lastCanvas = size;
    if (m_frame) {
        // Bütün grafik sığsın (en çok 1:1).
        m_frame = false;
        const ImVec2 extent(maxPos.x + nodeG.x - anyPos.x, maxPos.y + nodeG.y - minPos.y);
        m_zoom = std::clamp(std::min((size.x - 40.f) / extent.x, (size.y - 70.f) / extent.y), 0.35f, 1.f);
        const ImVec2 center((anyPos.x + maxPos.x + nodeG.x) * 0.5f, (minPos.y + maxPos.y + nodeG.y) * 0.5f);
        m_pan = ImVec2(size.x * 0.5f - center.x * m_zoom, size.y * 0.5f + 10.f - center.y * m_zoom);
        return drawCanvas(tree, playing);   // yeni ölçekle çiz
    }
    auto graphPos = [&](int i) {
        if (i < 0) return anyPos;
        const glm::vec2 p = tree.states[static_cast<size_t>(i)].position;
        return ImVec2(p.x, p.y);
    };
    auto nodeMin = [&](int i) { const ImVec2 g = graphPos(i); return add(add(origin, m_pan), ImVec2(g.x * z, g.y * z)); };
    auto toGraph = [&](ImVec2 screen) { const ImVec2 v = sub(sub(screen, origin), m_pan); return ImVec2(v.x / z, v.y / z); };
    auto nodeCenter = [&](int i) { return add(nodeMin(i), half); };
    auto handlePos = [&](int i) { const ImVec2 mn = nodeMin(i); return ImVec2(mn.x + nodeSize.x, mn.y + half.y); };
    auto nodeAt = [&](ImVec2 p) -> int {
        for (int i = static_cast<int>(tree.states.size()) - 1; i >= -1; --i) {
            const ImVec2 mn = nodeMin(i);
            if (p.x >= mn.x && p.y >= mn.y && p.x <= mn.x + nodeSize.x && p.y <= mn.y + nodeSize.y) return i;
        }
        return -2;
    };
    auto handleAt = [&](ImVec2 p) -> int {
        for (int i = static_cast<int>(tree.states.size()) - 1; i >= -1; --i) {
            const ImVec2 h = handlePos(i);
            if ((p.x - h.x) * (p.x - h.x) + (p.y - h.y) * (p.y - h.y) <= 49.f) return i;
        }
        return -2;
    };
    // Geçişin çizgisi (iki yönlü çiftte yana kaydırılır, üst üste binmesin).
    auto transitionLine = [&](const AnimTransition& t, ImVec2& a, ImVec2& b) {
        const ImVec2 ca = nodeCenter(t.from), cb = nodeCenter(t.to);
        ImVec2 d = sub(cb, ca);
        const float len = std::max(1e-3f, std::sqrt(d.x * d.x + d.y * d.y));
        d = ImVec2(d.x / len, d.y / len);
        const bool pair = t.from >= 0 && std::any_of(tree.transitions.begin(), tree.transitions.end(),
                                                     [&](const AnimTransition& o) { return o.from == t.to && o.to == t.from; });
        const ImVec2 n = pair ? ImVec2(-d.y * 7.f * z, d.x * 7.f * z) : ImVec2(0.f, 0.f);
        a = add(edgePoint(ca, half, d), n);
        b = add(edgePoint(cb, half, ImVec2(-d.x, -d.y)), n);
    };

    // ── Girdi ────────────────────────────────────────────────────────────
    ImGui::InvisibleButton("##canvas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                                                 ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered();
    const ImVec2 mouse = io.MousePos;
    auto transitionAt = [&](ImVec2 p) -> int {
        for (int k = static_cast<int>(tree.transitions.size()) - 1; k >= 0; --k) {
            ImVec2 a, b;
            transitionLine(tree.transitions[static_cast<size_t>(k)], a, b);
            if (segmentDistance(p, a, b) < 6.f) return k;
        }
        return -1;
    };
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (const int h = handleAt(mouse); h != -2) {
            m_linkFrom = h;
        } else if (const int n = nodeAt(mouse); n != -2) {
            if (n >= 0) { select(n, -1); m_drag = n; m_dragMoved = false; }
        } else if (const int k = transitionAt(mouse); k >= 0) {
            select(-1, k);
        } else {
            select(-1, -1);
            m_panning = true;
        }
    }
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && nodeAt(mouse) == -2 && transitionAt(mouse) < 0) {
        AnimState s;
        s.name = uniqueName("Durum", [&](const std::string& n) { return tree.findState(n) >= 0; });
        const ImVec2 g = toGraph(mouse);
        s.position = { g.x - nodeG.x * 0.5f, g.y - nodeG.y * 0.5f };
        tree.states.push_back(s);
        if (tree.start.empty()) tree.start = s.name;
        select(static_cast<int>(tree.states.size()) - 1, -1);
        m_panning = false;
        changed = true;
    }
    if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.f)) {
        if (m_drag >= 0 && m_drag < static_cast<int>(tree.states.size())) {
            tree.states[static_cast<size_t>(m_drag)].position += glm::vec2(io.MouseDelta.x, io.MouseDelta.y) / z;
            m_dragMoved |= io.MouseDelta.x != 0.f || io.MouseDelta.y != 0.f;
            m_viewTouched = true;
        } else if (m_panning) {
            m_pan = add(m_pan, io.MouseDelta);
            m_viewTouched = true;
        }
    }
    if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.f)) {
        m_pan = add(m_pan, io.MouseDelta);
        m_viewTouched = true;
    }
    if (hovered && io.MouseWheel != 0.f) {   // imlecin altındaki nokta yerinde kalır
        const ImVec2 g = toGraph(mouse);
        m_zoom = std::clamp(m_zoom * (1.f + io.MouseWheel * 0.1f), 0.3f, 2.f);
        m_pan = ImVec2(mouse.x - origin.x - g.x * m_zoom, mouse.y - origin.y - g.y * m_zoom);
        m_viewTouched = true;
    }
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        if (m_linkFrom != -2) {
            const int target = nodeAt(mouse);
            if (target >= 0 && target != m_linkFrom) {
                AnimTransition t;
                t.from = m_linkFrom;
                t.to = target;
                tree.transitions.push_back(t);
                select(-1, static_cast<int>(tree.transitions.size()) - 1);
                changed = true;
            }
            m_linkFrom = -2;
        }
        if (m_drag >= 0 && m_dragMoved) changed = true;
        m_drag = -2;
        m_panning = false;
    }
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        m_menuAt = toGraph(mouse);
        m_menuState = nodeAt(mouse);
        if (m_menuState >= 0) select(m_menuState, -1);
        else if (const int k = transitionAt(mouse); k >= 0) select(-1, k);
        ImGui::OpenPopup("##treemenu");
    }
    if (ImGui::IsWindowFocused() && !ImGui::IsAnyItemActive() &&
        (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace))) {
        if (m_state >= 0) { removeState(tree, m_state); changed = true; }
        else if (m_transition >= 0) {
            tree.transitions.erase(tree.transitions.begin() + m_transition);
            select(-1, -1);
            changed = true;
        }
    }
    if (ImGui::BeginPopup("##treemenu")) {
        if (m_menuState >= 0 && m_menuState < static_cast<int>(tree.states.size())) {
            AnimState& s = tree.states[static_cast<size_t>(m_menuState)];
            if (ImGui::MenuItem("Buradan geçiş çiz")) m_linkFrom = m_menuState;
            if (ImGui::MenuItem("Başlangıç durumu yap", nullptr, tree.start == s.name)) { tree.start = s.name; changed = true; }
            if (ImGui::MenuItem("Sil")) { removeState(tree, m_menuState); changed = true; }
        } else if (m_menuState == -1) {
            if (ImGui::MenuItem("Buradan geçiş çiz (her durumdan geçerli)")) m_linkFrom = -1;
        } else if (m_transition >= 0) {
            if (ImGui::MenuItem("Geçişi sil")) {
                tree.transitions.erase(tree.transitions.begin() + m_transition);
                select(-1, -1);
                changed = true;
            }
        } else {
            if (ImGui::MenuItem("Yeni durum")) {
                AnimState s;
                s.name = uniqueName("Durum", [&](const std::string& n) { return tree.findState(n) >= 0; });
                s.position = { m_menuAt.x - nodeG.x * 0.5f, m_menuAt.y - nodeG.y * 0.5f };
                tree.states.push_back(s);
                if (tree.start.empty()) tree.start = s.name;
                select(static_cast<int>(tree.states.size()) - 1, -1);
                changed = true;
            }
            if (ImGui::MenuItem("Görünümü ortala")) m_frame = true;
        }
        ImGui::EndPopup();
    }
    // Menüden başlatılan geçiş: hedef kutuya tıklayıp bırakınca kurulur; Esc / sağ tık vazgeçer.
    if (m_linkFrom != -2 && (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)))
        m_linkFrom = -2;

    // ── Çizim ────────────────────────────────────────────────────────────
    dl->PushClipRect(origin, add(origin, size), true);
    dl->AddRectFilled(origin, add(origin, size), EditorTheme::U32(pal.bg0), 6.f);
    const float grid = fs * 2.f * z;
    const ImU32 gridCol = EditorTheme::U32(EditorTheme::alpha(pal.text, 0.05f));
    for (float gx = std::fmod(m_pan.x, grid); gx < size.x; gx += grid)
        dl->AddLine(ImVec2(origin.x + gx, origin.y), ImVec2(origin.x + gx, origin.y + size.y), gridCol);
    for (float gy = std::fmod(m_pan.y, grid); gy < size.y; gy += grid)
        dl->AddLine(ImVec2(origin.x, origin.y + gy), ImVec2(origin.x + size.x, origin.y + gy), gridCol);

    const ImU32 lineCol = EditorTheme::U32(EditorTheme::alpha(pal.text, 0.55f));
    const ImU32 selCol = EditorTheme::U32(pal.accentHi);
    for (size_t k = 0; k < tree.transitions.size(); ++k) {
        const AnimTransition& t = tree.transitions[k];
        if (t.to < 0 || t.to >= static_cast<int>(tree.states.size()) || t.from >= static_cast<int>(tree.states.size())) continue;
        ImVec2 a, b;
        transitionLine(t, a, b);
        const bool sel = static_cast<int>(k) == m_transition;
        const ImU32 col = sel ? selCol : lineCol;
        dl->AddLine(a, b, col, sel ? 2.5f : 1.5f);
        ImVec2 d = sub(b, a);
        const float len = std::max(1e-3f, std::sqrt(d.x * d.x + d.y * d.y));
        d = ImVec2(d.x / len, d.y / len);
        // Ok ucu hedefe yakın: yön hemen okunur, iki yönlü çiftte uçlar ayrı yerde durur.
        const ImVec2 mid(a.x + (b.x - a.x) * 0.72f, a.y + (b.y - a.y) * 0.72f);
        const float s = std::max(4.f, 7.f * z);
        dl->AddTriangleFilled(ImVec2(mid.x + d.x * s, mid.y + d.y * s),
                              ImVec2(mid.x - d.x * s - d.y * s * 0.8f, mid.y - d.y * s + d.x * s * 0.8f),
                              ImVec2(mid.x - d.x * s + d.y * s * 0.8f, mid.y - d.y * s - d.x * s * 0.8f), col);
        if (sel || (hovered && segmentDistance(mouse, a, b) < 6.f)) {
            const std::string label = conditionText(tree, t);
            if (!label.empty()) {
                const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
                const ImVec2 at(mid.x - ts.x * 0.5f, mid.y + 9.f);
                dl->AddRectFilled(ImVec2(at.x - 4.f, at.y - 2.f), ImVec2(at.x + ts.x + 4.f, at.y + ts.y + 2.f),
                                  EditorTheme::U32(EditorTheme::alpha(pal.bg2, 0.92f)), 4.f);
                dl->AddText(at, EditorTheme::U32(pal.text), label.c_str());
            }
        }
    }
    if (m_linkFrom != -2) {
        const ImVec2 from = handlePos(m_linkFrom);
        dl->AddLine(from, mouse, selCol, 2.f);
    }

    const int startIndex = std::max(0, tree.findState(tree.start));
    auto drawNode = [&](int i) {
        const ImVec2 mn = nodeMin(i), mx = add(mn, nodeSize);
        const bool any = i < 0;
        const bool sel = i == m_state && !any;
        const bool active = playing && i == tree.current;
        ImVec4 fill = any ? EditorTheme::mix(pal.bg2, pal.accent2, 0.18f) : pal.bg2;
        if (active) fill = EditorTheme::mix(pal.bg2, pal.accent, 0.45f);
        dl->AddRectFilled(mn, mx, EditorTheme::U32(fill), 7.f * z);
        dl->AddRect(mn, mx, sel ? selCol : EditorTheme::U32(pal.edge), 7.f * z, 0, sel ? 2.f : 1.f);
        if (!any && i == startIndex)   // başlangıç: solda yeşil şerit
            dl->AddRectFilled(mn, ImVec2(mn.x + 5.f * z, mx.y), IM_COL32(52, 178, 98, 255), 7.f * z, ImDrawFlags_RoundCornersLeft);
        const char* title = any ? "Herhangi durum" : tree.states[static_cast<size_t>(i)].name.c_str();
        std::string sub_;
        if (!any) {
            const AnimState& s = tree.states[static_cast<size_t>(i)];
            sub_ = s.blendParam.empty() ? (s.animation.empty() ? "animasyon yok" : s.animation)
                                        : "karışım: " + s.blendParam;
        }
        const float textSize = fs * z, lh = textSize * 1.15f;
        const float ty = any ? mn.y + (nodeSize.y - lh) * 0.5f : mn.y + nodeSize.y * 0.5f - lh;
        dl->PushClipRect(mn, ImVec2(mx.x - 10.f * z, mx.y), true);
        dl->AddText(ImGui::GetFont(), textSize, ImVec2(mn.x + 12.f * z, ty), EditorTheme::U32(pal.text), title);
        if (!any)
            dl->AddText(ImGui::GetFont(), textSize, ImVec2(mn.x + 12.f * z, ty + lh), EditorTheme::U32(pal.textDim), sub_.c_str());
        dl->PopClipRect();
        const ImVec2 h = handlePos(i);
        const bool hot = hovered && (mouse.x - h.x) * (mouse.x - h.x) + (mouse.y - h.y) * (mouse.y - h.y) <= 49.f;
        dl->AddCircleFilled(h, hot ? 6.f : 4.5f, hot ? selCol : EditorTheme::U32(pal.textDim));
    };
    drawNode(-1);
    for (int i = 0; i < static_cast<int>(tree.states.size()); ++i) drawNode(i);

    // Üst şerit: durum ve kısa ipucu.
    char status[160];
    if (playing && tree.currentState())
        std::snprintf(status, sizeof(status), "Şu an: %s  (%.2f sn)", tree.currentState()->name.c_str(), tree.stateTime);
    else
        std::snprintf(status, sizeof(status), "%zu durum · %zu geçiş", tree.states.size(), tree.transitions.size());
    dl->AddText(ImVec2(origin.x + 10.f, origin.y + 8.f), EditorTheme::U32(pal.textDim), status);
    dl->PopClipRect();
    return changed;
}
