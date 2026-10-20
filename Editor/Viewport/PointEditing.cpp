#include "Editor/App/EditorApp.h"
#include "Editor/UI/EditorTheme.h"
#include "Editor/Viewport/Picking.h"
#include "Scene/Hierarchy.h"
#include "Scene/PathMath.h"
#include "Scene/Components/Components.h"
#include <imgui.h>
#include <algorithm>
#include <cmath>

// ════════════════════════════════════════════════════════════════════════════
//  Sahnede nokta düzenleme (C3.3): yol, çokgen, çizgi, zincir çarpıştırıcı ve
//  ışık engelleyici noktaları sahnede sürüklenir. Eğriye/kenara çift tık nokta
//  ekler, sağ tık menüsü siler. Yolda (Path2D) seçili noktanın Bezier
//  tutamaçları görünür; Alt+sürükle noktadan tutamaç çeker, tutamaç Alt'la
//  sürüklenince karşısındaki tutamaçtan bağımsız döner.
// ════════════════════════════════════════════════════════════════════════════
using Picking::isScreenSpace;

namespace {

struct Editable {
    std::vector<glm::vec2>* points = nullptr;
    Path2DComponent* path = nullptr;   // eğri üstüne ekleme ve tutamaçlar
    bool closed = false;
    int  minCount = 2;
    explicit operator bool() const { return points != nullptr; }
};

// Nesnenin düzenlenen nokta listesi (birden çoksa ilk bulunan).
Editable editable(entt::registry& reg, entt::entity e) {
    Editable out;
    if (e == entt::null || !reg.valid(e)) return out;
    if (auto* p = reg.try_get<Path2DComponent>(e)) { out.points = &p->points; out.path = p; out.closed = p->closed; return out; }
    if (auto* p = reg.try_get<Polygon2DComponent>(e)) { out.points = &p->points; out.closed = true; out.minCount = 3; return out; }
    if (auto* p = reg.try_get<PolygonColliderComponent>(e)) { out.points = &p->points; out.closed = true; out.minCount = 3; return out; }
    if (auto* p = reg.try_get<LightOccluder2DComponent>(e)) { out.points = &p->points; out.closed = p->closed; return out; }
    if (auto* p = reg.try_get<ChainColliderComponent>(e)) { out.points = &p->points; out.closed = p->closed; return out; }
    if (auto* p = reg.try_get<Line2DComponent>(e)) { out.points = &p->points; out.closed = p->closed; return out; }
    return out;
}

// Kırık çizginin en yakın kenarı (i → i+1) ve üstündeki t. Uzaklık döner.
float nearestEdge(const std::vector<glm::vec2>& pts, bool closed, glm::vec2 q, int& edge, float& t) {
    float best = 1e30f;
    edge = -1;
    const int n = static_cast<int>(pts.size());
    const int edges = n < 2 ? 0 : (closed ? n : n - 1);
    for (int i = 0; i < edges; ++i) {
        const glm::vec2 a = pts[static_cast<size_t>(i)], b = pts[static_cast<size_t>((i + 1) % n)];
        const glm::vec2 d = b - a;
        const float len2 = glm::dot(d, d);
        const float u = len2 > 1e-12f ? std::clamp(glm::dot(q - a, d) / len2, 0.f, 1.f) : 0.f;
        const float dist = glm::distance(q, a + d * u);
        if (dist < best) { best = dist; edge = i; t = u; }
    }
    return best;
}

float screenDist(ImVec2 a, glm::vec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }

} // namespace

bool EditorApp::pointEditInput(const glm::vec2& mouseWorld, const glm::vec2&) {
    if (m_playing || !m_editScene) return false;
    auto& reg = m_editScene->getRegistry();
    if (m_pointEntity != m_selected) {
        m_pointEntity = m_selected;
        m_pointSelected = m_pointDrag = m_handleDrag = -1;
    }
    m_pointHover = -1;
    Editable ed = editable(reg, m_selected);
    if (!ed || isScreenSpace(reg, m_selected) || m_selection.multiple()) return false;
    const Hierarchy::World w = Hierarchy::world(reg, m_selected);
    if (!w.invertible()) return false;
    std::vector<glm::vec2>& pts = *ed.points;
    if (m_pointSelected >= static_cast<int>(pts.size())) m_pointSelected = -1;
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;
    auto screenOf = [&](glm::vec2 local) { return worldToScreen(w.apply(local)); };
    const bool snapOn = (m_snap != io.KeyCtrl) && m_snapMove > 0.f;
    auto snapped = [&](glm::vec2 world) { return snapOn ? glm::round(world / m_snapMove) * m_snapMove : world; };

    // Seçili noktanın tutamaçları (yolda).
    int handleHit = -1;
    const bool handles = ed.path && ed.path->hasHandles() && m_pointSelected >= 0;
    if (handles) {
        const glm::vec4 h = ed.path->handles[static_cast<size_t>(m_pointSelected)];
        const glm::vec2 p = pts[static_cast<size_t>(m_pointSelected)];
        if (glm::vec2(h.z, h.w) != glm::vec2(0.f) && screenDist(mouse, screenOf(p + glm::vec2(h.z, h.w))) < 6.f) handleHit = 1;
        else if (glm::vec2(h.x, h.y) != glm::vec2(0.f) && screenDist(mouse, screenOf(p + glm::vec2(h.x, h.y))) < 6.f) handleHit = 0;
    }
    for (int i = static_cast<int>(pts.size()) - 1; i >= 0 && handleHit < 0; --i)
        if (screenDist(mouse, screenOf(pts[static_cast<size_t>(i)])) < 7.f) { m_pointHover = i; break; }

    bool consumed = m_pointHover >= 0 || handleHit >= 0 || m_pointDrag >= 0;
    if (m_viewportHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (handleHit >= 0) {
            m_handleDrag = handleHit;
            m_pointDrag = m_pointSelected;
            m_pointMoved = false;
            m_leftPressInView = true;
        } else if (m_pointHover >= 0) {
            m_pointSelected = m_pointDrag = m_pointHover;
            m_pointMoved = false;
            m_pointPullHandles = ed.path && io.KeyAlt;
            if (m_pointPullHandles) PathMath::ensureHandles(*ed.path);
            m_leftPressInView = true;
        } else if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            // Çift tık eğriye/kenara yakınsa oraya nokta ekler.
            const glm::vec2 local = w.toLocal(mouseWorld);
            int segment = -1;
            float t = 0.f;
            glm::vec2 at;
            if (ed.path) {
                PathMath::nearestOnPath(*ed.path, local, segment, t);
                at = segment >= 0 ? PathMath::segmentPoint(*ed.path, segment, t) : local;
            } else {
                nearestEdge(pts, ed.closed, local, segment, t);
                at = segment >= 0 ? glm::mix(pts[static_cast<size_t>(segment)],
                                             pts[static_cast<size_t>((segment + 1) % pts.size())], t)
                                  : local;
            }
            if (segment >= 0 && screenDist(mouse, screenOf(at)) < 8.f) {
                if (ed.path) m_pointSelected = PathMath::insertPoint(*ed.path, segment, t);
                else {
                    pts.insert(pts.begin() + segment + 1, at);
                    m_pointSelected = segment + 1;
                }
                pushHistory();
                consumed = true;
            }
        } else {
            m_pointSelected = -1;
        }
    }
    if (m_pointDrag >= 0 && m_pointDrag < static_cast<int>(pts.size()) && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        consumed = true;
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.f) && (io.MouseDelta.x != 0.f || io.MouseDelta.y != 0.f)) {
            const size_t i = static_cast<size_t>(m_pointDrag);
            if (m_handleDrag >= 0 && ed.path && ed.path->hasHandles()) {
                glm::vec4& h = ed.path->handles[i];
                const glm::vec2 v = w.toLocal(mouseWorld) - pts[i];
                glm::vec2 other = m_handleDrag == 1 ? glm::vec2(h.x, h.y) : glm::vec2(h.z, h.w);
                // Karşı tutamaç aynı doğrultuda kalır (yumuşak nokta); Alt bağımsız döndürür.
                if (!io.KeyAlt && glm::length(v) > 1e-4f)
                    other = -glm::normalize(v) * (glm::length(other) > 1e-4f ? glm::length(other) : glm::length(v));
                h = m_handleDrag == 1 ? glm::vec4(other, v) : glm::vec4(v, other);
            } else if (m_pointPullHandles && ed.path && ed.path->hasHandles()) {
                const glm::vec2 v = w.toLocal(mouseWorld) - pts[i];
                ed.path->handles[i] = glm::vec4(-v, v);
            } else {
                pts[i] = w.toLocal(snapped(mouseWorld));
            }
            m_pointMoved = true;
        }
    }
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && m_pointDrag >= 0) {
        if (m_pointMoved) pushHistory();
        m_pointDrag = m_handleDrag = -1;
        m_pointPullHandles = false;
        consumed = true;
    }
    if (m_viewportHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && m_pointHover >= 0) {
        m_pointMenu = m_pointSelected = m_pointHover;
        ImGui::OpenPopup("##point_ctx");
        consumed = true;
    }
    return consumed;
}

bool EditorApp::deleteSelectedPoint() {
    if (m_playing || !m_editScene || m_pointSelected < 0 || m_pointEntity != m_selected) return false;
    Editable ed = editable(m_editScene->getRegistry(), m_selected);
    if (!ed || m_pointSelected >= static_cast<int>(ed.points->size())) return false;
    if (static_cast<int>(ed.points->size()) <= ed.minCount) {
        m_status = "En az " + std::to_string(ed.minCount) + " nokta kalmalı.";
        return true;
    }
    if (ed.path) PathMath::removePoint(*ed.path, m_pointSelected);
    else ed.points->erase(ed.points->begin() + m_pointSelected);
    m_pointSelected = -1;
    pushHistory();
    return true;
}

void EditorApp::drawPointMenu() {
    if (!ImGui::BeginPopup("##point_ctx")) return;
    Editable ed = m_editScene ? editable(m_editScene->getRegistry(), m_selected) : Editable{};
    if (!ed || m_pointMenu < 0 || m_pointMenu >= static_cast<int>(ed.points->size())) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    ImGui::TextDisabled("Nokta %d", m_pointMenu + 1);
    if (ImGui::MenuItem("Noktayı sil", "Delete", false, static_cast<int>(ed.points->size()) > ed.minCount)) {
        m_pointSelected = m_pointMenu;
        deleteSelectedPoint();
    }
    if (ed.path) {
        ImGui::Separator();
        if (ImGui::MenuItem("Yumuşat (tutamaç)")) {
            PathMath::ensureHandles(*ed.path);
            PathMath::smoothPoint(*ed.path, m_pointMenu);
            pushHistory();
        }
        if (ImGui::MenuItem("Köşe yap", nullptr, false, ed.path->hasHandles())) {
            PathMath::cornerPoint(*ed.path, m_pointMenu);
            pushHistory();
        }
    }
    ImGui::EndPopup();
}

void EditorApp::drawPointHandles(ImDrawList* dl) {
    if (m_playing || !m_editScene) return;
    auto& reg = m_editScene->getRegistry();
    Editable ed = editable(reg, m_selected);
    if (!ed || isScreenSpace(reg, m_selected) || m_selection.multiple()) return;
    const Hierarchy::World w = Hierarchy::world(reg, m_selected);
    const std::vector<glm::vec2>& pts = *ed.points;
    const auto& pal = EditorTheme::pal();
    const ImU32 accent = EditorTheme::U32(pal.accent), hi = EditorTheme::U32(pal.accentHi);
    const ImU32 dark = IM_COL32(0, 0, 0, 160);
    auto screenOf = [&](glm::vec2 local) { const glm::vec2 s = worldToScreen(w.apply(local)); return ImVec2(s.x, s.y); };

    // Çokgen/çizgi kenarları (yolun eğrisini yol çizimi zaten gösterir).
    if (!ed.path && pts.size() >= 2) {
        std::vector<ImVec2> line;
        for (const glm::vec2& p : pts) line.push_back(screenOf(p));
        dl->AddPolyline(line.data(), static_cast<int>(line.size()), EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.6f)),
                        ed.closed ? ImDrawFlags_Closed : ImDrawFlags_None, 1.5f);
    }
    // Seçili noktanın tutamaçları.
    if (ed.path && ed.path->hasHandles() && m_pointSelected >= 0 && m_pointSelected < static_cast<int>(pts.size())) {
        const glm::vec2 p = pts[static_cast<size_t>(m_pointSelected)];
        const glm::vec4 h = ed.path->handles[static_cast<size_t>(m_pointSelected)];
        for (const glm::vec2 off : { glm::vec2(h.x, h.y), glm::vec2(h.z, h.w) }) {
            if (off == glm::vec2(0.f)) continue;
            const ImVec2 a = screenOf(p), b = screenOf(p + off);
            dl->AddLine(a, b, EditorTheme::U32(EditorTheme::alpha(pal.text, 0.6f)), 1.f);
            dl->AddCircleFilled(b, 4.f, dark);
            dl->AddCircleFilled(b, 3.f, hi);
        }
    }
    for (size_t i = 0; i < pts.size(); ++i) {
        const ImVec2 s = screenOf(pts[i]);
        const bool sel = static_cast<int>(i) == m_pointSelected, hot = static_cast<int>(i) == m_pointHover;
        const float r = sel || hot ? 5.5f : 4.5f;
        dl->AddRectFilled(ImVec2(s.x - r - 1.f, s.y - r - 1.f), ImVec2(s.x + r + 1.f, s.y + r + 1.f), dark, 2.f);
        if (sel) dl->AddRectFilled(ImVec2(s.x - r, s.y - r), ImVec2(s.x + r, s.y + r), hi, 2.f);
        else dl->AddRect(ImVec2(s.x - r, s.y - r), ImVec2(s.x + r, s.y + r), hot ? hi : accent, 2.f, 0, 2.f);
    }
}
