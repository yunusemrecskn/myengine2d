#include "Editor/App/EditorApp.h"
#include "Core/FileUtil.h"
#include "Editor/UI/EditorTheme.h"
#include "Editor/Viewport/Picking.h"
#include "Scene/Hierarchy.h"
#include "nlohmann/json.hpp"
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include "Editor/App/EditorAppInternal.h"

// ════════════════════════════════════════════════════════════════════════════
//  EditorApp — cetvel, kılavuz çizgileri ve hizalama (C2.7)
//
//  Sahne görünümünün üst ve sol kenarında dünya koordinatlı cetvel. Cetvelden
//  sürüklemek kılavuz çizgisi bırakır (soldan dikey, üstten yatay); kılavuz
//  sürüklenerek taşınır, cetvele geri bırakılınca silinir. Kılavuzlar sahne
//  başına .myengine/guides.json'da durur (sahne dosyasına girmez). Serbest
//  sürüklemede seçim diğer nesnelerin kenar/merkezlerine ve kılavuzlara oturur.
// ════════════════════════════════════════════════════════════════════════════
using namespace EditorAppInternal;

namespace {
constexpr float kRulerSize = 18.f;
constexpr int   kNoGuide = -1;
constexpr int   kNewGuide = -2;
constexpr float kAlignPixels = 7.f;   // hizaya oturma eşiği (ekran pikseli)
} // namespace

float EditorApp::rulerInset() const { return m_showRulers && !m_playing ? kRulerSize : 0.f; }

// ── Kılavuzların saklanması ──────────────────────────────────────────────────
std::vector<Snapping::Line>& EditorApp::sceneGuides() {
    if (m_guidesRoot != m_projectRoot) {
        m_guidesRoot = m_projectRoot;
        m_guides.clear();
        std::string text;
        if (!m_projectRoot.empty() &&
            FileUtil::readFile(std::filesystem::path(m_projectRoot) / ".myengine" / "guides.json", text)) {
            try {
                const nlohmann::json data = nlohmann::json::parse(text);
                for (auto it = data.begin(); it != data.end(); ++it) {
                    std::vector<Snapping::Line>& lines = m_guides[it.key()];
                    for (const char* axis : { "vertical", "horizontal" })
                        for (const auto& v : it.value().value(axis, nlohmann::json::array()))
                            if (v.is_number()) lines.push_back({ axis[0] == 'v', v.get<float>() });
                }
            } catch (...) {
                m_guides.clear();   // bozuk dosya: kılavuzsuz başla
            }
        }
    }
    return m_guides[m_scenePath.empty() ? std::string() : relativeToProject(m_scenePath)];
}

void EditorApp::saveGuides() {
    if (m_projectRoot.empty()) return;
    nlohmann::json data = nlohmann::json::object();
    for (const auto& [scene, lines] : m_guides) {
        if (scene.empty() || lines.empty()) continue;   // kaydedilmemiş sahnenin kılavuzu oturumluk
        nlohmann::json entry = { { "vertical", nlohmann::json::array() }, { "horizontal", nlohmann::json::array() } };
        for (const Snapping::Line& l : lines) entry[l.vertical ? "vertical" : "horizontal"].push_back(l.at);
        data[scene] = std::move(entry);
    }
    const std::filesystem::path dir = std::filesystem::path(m_projectRoot) / ".myengine";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    FileUtil::writeFileAtomically(dir / "guides.json", data.dump(2) + "\n");
}

// ── Fare: cetvel ve kılavuzlar ───────────────────────────────────────────────
bool EditorApp::guideInput(const glm::vec2& mouseLocal) {
    if (m_playing || !m_showRulers || !m_editScene) {
        m_guideDrag = kNoGuide;
        return false;
    }
    const ImGuiIO& io = ImGui::GetIO();
    const bool inImage = mouseLocal.x >= 0.f && mouseLocal.y >= 0.f && mouseLocal.x < m_viewportSize.x &&
                         mouseLocal.y < m_viewportSize.y;
    const bool overTop = inImage && mouseLocal.y < kRulerSize && mouseLocal.x >= kRulerSize;
    const bool overLeft = inImage && mouseLocal.x < kRulerSize && mouseLocal.y >= kRulerSize;
    std::vector<Snapping::Line>& guides = sceneGuides();
    const glm::vec2 world = screenToWorld(mouseLocal);

    if (m_guideDrag != kNoGuide) {
        float at = m_guideVertical ? world.x : world.y;
        at = (m_snap != io.KeyCtrl) && m_snapMove > 0.f ? std::round(at / m_snapMove) * m_snapMove : std::round(at);
        m_guideAt = at;
        ImGui::SetMouseCursor(m_guideVertical ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
        const bool valid = m_guideDrag == kNewGuide || m_guideDrag < static_cast<int>(guides.size());
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const bool remove = overTop || overLeft || !inImage;   // cetvele / dışarı bırakıldı
            if (m_guideDrag == kNewGuide) {
                if (!remove) guides.push_back({ m_guideVertical, at });
            } else if (valid) {
                if (remove) guides.erase(guides.begin() + m_guideDrag);
                else guides[static_cast<std::size_t>(m_guideDrag)].at = at;
            }
            if (remove && m_guideDrag != kNewGuide) m_status = "Kılavuz silindi";
            m_guideDrag = kNoGuide;
            saveGuides();
        } else if (m_guideDrag >= 0 && valid) {
            guides[static_cast<std::size_t>(m_guideDrag)].at = at;
        } else if (!valid) {
            m_guideDrag = kNoGuide;
        }
        return true;
    }
    // Başka bir sürükleme (nesne, kutu seçimi) cetvelin üstünden geçerken bölünmez.
    const bool busy = ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    if (busy || mouseOverViewOverlay() || !ImGui::IsWindowHovered() ||
        ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
        m_rulerHover = 0.f;
        return false;
    }
    if (overTop || overLeft) {
        ImGui::SetMouseCursor(overTop ? ImGuiMouseCursor_ResizeNS : ImGuiMouseCursor_ResizeEW);
        m_rulerHover += io.DeltaTime;
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            m_guideDrag = kNewGuide;
            m_guideVertical = overLeft;
            m_guideAt = overLeft ? world.x : world.y;
        } else if (m_rulerHover > 0.6f) {
            ImGui::SetTooltip("Sürükle: kılavuz çizgisi\nKılavuzu cetvele geri bırakınca silinir.");
        }
        return true;
    }
    m_rulerHover = 0.f;
    if (!inImage) return false;
    for (std::size_t i = 0; i < guides.size(); ++i) {
        const Snapping::Line& g = guides[i];
        const glm::vec2 s = worldToScreen(g.vertical ? glm::vec2(g.at, 0.f) : glm::vec2(0.f, g.at));
        const float distance = g.vertical ? std::abs(io.MousePos.x - s.x) : std::abs(io.MousePos.y - s.y);
        if (distance > 4.f) continue;
        ImGui::SetMouseCursor(g.vertical ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            m_guideDrag = static_cast<int>(i);
            m_guideVertical = g.vertical;
            m_guideAt = g.at;
        }
        return true;
    }
    return false;
}

// ── Hizalama ─────────────────────────────────────────────────────────────────
Snapping::Box EditorApp::selectionBox() const {
    const auto& reg = m_editScene->getRegistry();
    Snapping::Box box;
    bool any = false;
    for (const entt::entity e : m_selection.roots(reg)) {
        if (!reg.all_of<TransformComponent>(e) || Picking::isScreenSpace(reg, e)) continue;
        Picking::VisualBounds vb;
        const Snapping::Box b = Picking::visualBounds(reg, e, vb)
            ? Snapping::bounds(vb.center, vb.size, vb.rotationDeg)
            : Snapping::Box{ Hierarchy::world(reg, e).position, Hierarchy::world(reg, e).position };
        box = any ? Snapping::unite(box, b) : b;
        any = true;
    }
    return box;
}

glm::vec2 EditorApp::alignDrag(const glm::vec2& delta) {
    m_alignLines.clear();
    const std::vector<Snapping::Line>& guides = sceneGuides();
    if (!m_snapObjects && (guides.empty() || !m_showRulers)) return glm::vec2(0.f);
    const auto& reg = m_editScene->getRegistry();
    const float ppu = std::max(1e-4f, worldToScreen({ 1.f, 0.f }).x - worldToScreen({ 0.f, 0.f }).x);
    const float threshold = kAlignPixels / ppu;
    const Snapping::Box moving{ m_dragBox.min + delta, m_dragBox.max + delta };

    // Görünen alandaki diğer nesneler (seçimin kendisi ve alt ağacı hariç).
    std::vector<Snapping::Box> targets;
    if (m_snapObjects) {
        const glm::vec2 a = screenToWorld({ 0.f, 0.f }), b = screenToWorld({ m_viewportSize.x, m_viewportSize.y });
        const glm::vec2 viewMin = glm::min(a, b), viewMax = glm::max(a, b);
        const std::vector<entt::entity> roots = m_selection.roots(reg);
        for (const entt::entity e : reg.view<const TransformComponent>()) {
            if (reg.all_of<HiddenTag>(e) || Picking::isScreenSpace(reg, e)) continue;
            if (std::any_of(roots.begin(), roots.end(),
                            [&](entt::entity r) { return Hierarchy::isAncestorOrSelf(reg, r, e); }))
                continue;
            Picking::VisualBounds vb;
            if (!Picking::visualBounds(reg, e, vb)) continue;
            const Snapping::Box box = Snapping::bounds(vb.center, vb.size, vb.rotationDeg);
            if (box.max.x < viewMin.x || box.min.x > viewMax.x || box.max.y < viewMin.y || box.min.y > viewMax.y)
                continue;
            targets.push_back(box);
        }
    }
    const Snapping::Result r = Snapping::align(moving, targets, m_showRulers ? guides : std::vector<Snapping::Line>{},
                                               threshold);
    m_alignLines = r.lines;
    return r.offset;
}

// ── Cetvel ve çizgilerin çizimi ──────────────────────────────────────────────
void EditorApp::drawRulers() {
    if (m_playing || !m_editScene) return;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const auto& pal = EditorTheme::pal();
    const ImVec2 o(m_viewportTopLeft.x, m_viewportTopLeft.y);
    const ImVec2 end(o.x + m_viewportSize.x, o.y + m_viewportSize.y);
    dl->PushClipRect(o, end, true);

    // Hizalama çizgileri (sürüklerken) ve kılavuzlar: ekran uzayında 1 piksel.
    const ImU32 alignColor = IM_COL32(255, 92, 196, 230);
    for (const Snapping::Line& l : m_alignLines) {
        const glm::vec2 s = worldToScreen(l.vertical ? glm::vec2(l.at, 0.f) : glm::vec2(0.f, l.at));
        if (l.vertical) dl->AddLine(ImVec2(s.x, o.y), ImVec2(s.x, end.y), alignColor, 1.f);
        else dl->AddLine(ImVec2(o.x, s.y), ImVec2(end.x, s.y), alignColor, 1.f);
    }
    if (!m_showRulers) {
        dl->PopClipRect();
        return;
    }
    const ImU32 guideColor = EditorTheme::U32(EditorTheme::alpha(pal.accent2, 0.85f));
    std::vector<Snapping::Line> lines = sceneGuides();
    if (m_guideDrag >= 0 && m_guideDrag < static_cast<int>(lines.size())) lines[static_cast<std::size_t>(m_guideDrag)].at = m_guideAt;
    if (m_guideDrag == kNewGuide) lines.push_back({ m_guideVertical, m_guideAt });
    for (const Snapping::Line& g : lines) {
        const glm::vec2 s = worldToScreen(g.vertical ? glm::vec2(g.at, 0.f) : glm::vec2(0.f, g.at));
        if (g.vertical) dl->AddLine(ImVec2(s.x, o.y + kRulerSize), ImVec2(s.x, end.y), guideColor, 1.f);
        else dl->AddLine(ImVec2(o.x + kRulerSize, s.y), ImVec2(end.x, s.y), guideColor, 1.f);
    }

    // Cetvel zemini
    const ImU32 bg = EditorTheme::U32(EditorTheme::alpha(pal.bg1, 0.94f));
    const ImU32 border = EditorTheme::U32(pal.border);
    const ImU32 ink = EditorTheme::U32(pal.textDim);
    const ImU32 tick = EditorTheme::U32(EditorTheme::alpha(pal.textDim, 0.55f));
    dl->AddRectFilled(o, ImVec2(end.x, o.y + kRulerSize), bg);
    dl->AddRectFilled(ImVec2(o.x, o.y + kRulerSize), ImVec2(o.x + kRulerSize, end.y), bg);
    dl->AddLine(ImVec2(o.x + kRulerSize, o.y + kRulerSize - 0.5f), ImVec2(end.x, o.y + kRulerSize - 0.5f), border);
    dl->AddLine(ImVec2(o.x + kRulerSize - 0.5f, o.y + kRulerSize), ImVec2(o.x + kRulerSize - 0.5f, end.y), border);

    const float ppu = std::max(1e-4f, worldToScreen({ 1.f, 0.f }).x - worldToScreen({ 0.f, 0.f }).x);
    const float step = Snapping::rulerStep(ppu, 70.f);
    const float minor = step / 5.f;
    ImFont* font = ImGui::GetFont();
    const float fontSize = ImGui::GetFontSize() * 0.72f;

    // Üst cetvel: x
    {
        const float x0 = screenToWorld({ kRulerSize, 0.f }).x, x1 = screenToWorld({ m_viewportSize.x, 0.f }).x;
        for (float x = std::floor(x0 / minor) * minor; x <= x1; x += minor) {
            const float sx = worldToScreen({ x, 0.f }).x;
            if (sx < o.x + kRulerSize) continue;
            const bool major = std::abs(std::remainder(x, step)) < minor * 0.5f;
            dl->AddLine(ImVec2(sx, o.y + kRulerSize * (major ? 0.35f : 0.72f)), ImVec2(sx, o.y + kRulerSize), tick);
            if (major) {
                const std::string label = Snapping::rulerLabel(x, step);
                dl->AddText(font, fontSize, ImVec2(sx + 3.f, o.y + 1.f), ink, label.c_str());
            }
        }
    }
    // Sol cetvel: y (yazı karakter karakter alt alta)
    {
        const float yTop = screenToWorld({ 0.f, kRulerSize }).y, yBottom = screenToWorld({ 0.f, m_viewportSize.y }).y;
        const float y0 = std::min(yTop, yBottom), y1 = std::max(yTop, yBottom);
        for (float y = std::floor(y0 / minor) * minor; y <= y1; y += minor) {
            const float sy = worldToScreen({ 0.f, y }).y;
            if (sy < o.y + kRulerSize) continue;
            const bool major = std::abs(std::remainder(y, step)) < minor * 0.5f;
            dl->AddLine(ImVec2(o.x + kRulerSize * (major ? 0.35f : 0.72f), sy), ImVec2(o.x + kRulerSize, sy), tick);
            if (major) {
                const std::string label = Snapping::rulerLabel(y, step);
                float cy = sy + 2.f;
                for (const char c : label) {
                    const char glyph[2] = { c, 0 };
                    dl->AddText(font, fontSize, ImVec2(o.x + 2.f, cy), ink, glyph);
                    cy += fontSize * 0.86f;
                }
            }
        }
    }
    // İmlecin yeri ve kılavuzların işaretleri
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const ImU32 accent = EditorTheme::U32(pal.accent);
    if (mouse.x > o.x + kRulerSize && mouse.x < end.x && mouse.y > o.y && mouse.y < end.y) {
        dl->AddLine(ImVec2(mouse.x, o.y), ImVec2(mouse.x, o.y + kRulerSize), accent);
        dl->AddLine(ImVec2(o.x, mouse.y), ImVec2(o.x + kRulerSize, mouse.y), accent);
    }
    for (const Snapping::Line& g : lines) {
        const glm::vec2 s = worldToScreen(g.vertical ? glm::vec2(g.at, 0.f) : glm::vec2(0.f, g.at));
        if (g.vertical)
            dl->AddTriangleFilled(ImVec2(s.x - 4.f, o.y + kRulerSize - 6.f), ImVec2(s.x + 4.f, o.y + kRulerSize - 6.f),
                                  ImVec2(s.x, o.y + kRulerSize), guideColor);
        else
            dl->AddTriangleFilled(ImVec2(o.x + kRulerSize - 6.f, s.y - 4.f), ImVec2(o.x + kRulerSize - 6.f, s.y + 4.f),
                                  ImVec2(o.x + kRulerSize, s.y), guideColor);
    }
    dl->AddRectFilled(o, ImVec2(o.x + kRulerSize, o.y + kRulerSize), bg);   // köşe
    dl->PopClipRect();
}
