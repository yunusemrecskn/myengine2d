#include "Systems/UISystem.h"
#include "Renderer/RichText.h"
#include "RHI/GraphicsDevice.h"
#include "Scene/Components/Components.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Assets/AssetManager.h"
#include "Audio/AudioEngine.h"
#include "Platform/Input.h"
#include "Core/Localization.h"
#include "Core/Utf8.h"
#include "Renderer/Font.h"
#include <SDL2/SDL.h>
#include <algorithm>
#include <cmath>

namespace UI {
namespace {

glm::vec2 g_reference{ 1280.f, 720.f };

// Düğme / onay kutusu iç boşluğu (UI birimi).
constexpr glm::vec2 kButtonPadding{ 18.f, 8.f };
constexpr float     kCheckGap = 10.f;
constexpr glm::vec2 kSliderMin{ 160.f, 28.f };

const UIRectComponent* rectOf(const entt::registry& reg, entt::entity e) {
    return reg.try_get<UIRectComponent>(e);
}

// Kapsayıcının dizdiği çocuklar: arayüz nesnesi olan ve görünür olanlar.
std::vector<entt::entity> layoutChildren(const entt::registry& reg, entt::entity e) {
    std::vector<entt::entity> out;
    for (entt::entity c : Hierarchy::children(reg, e)) {
        const auto* r = rectOf(reg, c);
        if (r && r->visible && !reg.all_of<HiddenTag>(c)) out.push_back(c);
    }
    return out;
}

glm::vec2 textMin(const std::string& fontPath, float fontSize, const std::string& text, float scale) {
    if (text.empty()) return { 0.f, 0.f };
    Font* font = fontFor(fontPath, fontSize, scale);
    if (!font) return { 0.f, fontSize };
    return measureText(*font, Localization::translate(text)) / scale;
}

void layoutNode(entt::registry& reg, entt::entity e, glm::vec2 parentMin, glm::vec2 parentMax,
                bool parentShown, bool placed, float scale);

// Kapsayıcı: çocukların dikdörtgenlerini yazar, sonra her çocuğun altını dizer.
void arrangeContainer(entt::registry& reg, entt::entity e, const UIRectComponent& r,
                      const UIContainerComponent& c, float scale) {
    const glm::vec2 innerMin{ r.rectMin.x + c.padding.x, r.rectMin.y + c.padding.w };
    const glm::vec2 innerMax{ r.rectMax.x - c.padding.z, r.rectMax.y - c.padding.y };
    const glm::vec2 inner = glm::max(innerMax - innerMin, glm::vec2(0.f));
    const std::vector<entt::entity> kids = layoutChildren(reg, e);
    std::vector<glm::vec2> mins;
    mins.reserve(kids.size());
    for (entt::entity k : kids) mins.push_back(minimumSize(reg, k, scale));

    auto place = [&](entt::entity k, glm::vec2 mn, glm::vec2 mx) {
        auto& kr = reg.get<UIRectComponent>(k);
        kr.rectMin = mn;
        kr.rectMax = mx;
    };

    using Type = UIContainerComponent::Type;
    const size_t n = kids.size();
    if (c.type == Type::VBox || c.type == Type::HBox) {
        const bool vertical = c.type == Type::VBox;
        const int axis = vertical ? 1 : 0;
        float total = 0.f;
        int expanders = 0;
        for (size_t i = 0; i < n; ++i) {
            total += mins[i][axis];
            const auto& kr = reg.get<UIRectComponent>(kids[i]);
            if (vertical ? kr.expandY : kr.expandX) ++expanders;
        }
        total += c.spacing * static_cast<float>(n > 0 ? n - 1 : 0);
        const float extra = std::max(0.f, inner[axis] - total);
        float lead = 0.f;
        if (expanders == 0) {
            if (c.align == UIAlign::Center) lead = extra * 0.5f;
            else if (c.align == UIAlign::End) lead = extra;
        }
        const float share = expanders > 0 ? extra / static_cast<float>(expanders) : 0.f;
        // Dikey kutu yukarıdan aşağı, yatay kutu soldan sağa dizer.
        float cursor = vertical ? innerMax.y - lead : innerMin.x + lead;
        for (size_t i = 0; i < n; ++i) {
            const auto& kr = reg.get<UIRectComponent>(kids[i]);
            const float len = mins[i][axis] + ((vertical ? kr.expandY : kr.expandX) ? share : 0.f);
            if (vertical) {
                place(kids[i], { innerMin.x, cursor - len }, { innerMax.x, cursor });
                cursor -= len + c.spacing;
            } else {
                place(kids[i], { cursor, innerMin.y }, { cursor + len, innerMax.y });
                cursor += len + c.spacing;
            }
        }
    } else if (c.type == Type::Grid) {
        const size_t cols = static_cast<size_t>(std::max(1, c.columns));
        const size_t rows = (n + cols - 1) / cols;
        std::vector<float> colW(cols, 0.f), rowH(rows, 0.f);
        std::vector<bool> colExpand(cols, false), rowExpand(rows, false);
        for (size_t i = 0; i < n; ++i) {
            const size_t col = i % cols, row = i / cols;
            colW[col] = std::max(colW[col], mins[i].x);
            rowH[row] = std::max(rowH[row], mins[i].y);
            const auto& kr = reg.get<UIRectComponent>(kids[i]);
            if (kr.expandX) colExpand[col] = true;
            if (kr.expandY) rowExpand[row] = true;
        }
        auto distribute = [&](std::vector<float>& sizes, const std::vector<bool>& expand, float avail) {
            float used = c.spacing * static_cast<float>(sizes.empty() ? 0 : sizes.size() - 1);
            int count = 0;
            for (size_t i = 0; i < sizes.size(); ++i) {
                used += sizes[i];
                if (expand[i]) ++count;
            }
            const float extra = std::max(0.f, avail - used);
            if (count > 0)
                for (size_t i = 0; i < sizes.size(); ++i)
                    if (expand[i]) sizes[i] += extra / static_cast<float>(count);
        };
        distribute(colW, colExpand, inner.x);
        distribute(rowH, rowExpand, inner.y);
        float y = innerMax.y;
        for (size_t row = 0; row < rows; ++row) {
            float x = innerMin.x;
            for (size_t col = 0; col < cols; ++col) {
                const size_t i = row * cols + col;
                if (i >= n) break;
                place(kids[i], { x, y - rowH[row] }, { x + colW[col], y });
                x += colW[col] + c.spacing;
            }
            y -= rowH[row] + c.spacing;
        }
    } else if (c.type == Type::Center) {
        const glm::vec2 mid = (innerMin + innerMax) * 0.5f;
        for (size_t i = 0; i < n; ++i) place(kids[i], mid - mins[i] * 0.5f, mid + mins[i] * 0.5f);
    } else {   // Margin
        for (size_t i = 0; i < n; ++i)
            place(kids[i], innerMin, glm::max(innerMax, innerMin + mins[i]));
    }

    for (entt::entity k : Hierarchy::children(reg, e))
        layoutNode(reg, k, r.rectMin, r.rectMax, r.shown,
                   std::find(kids.begin(), kids.end(), k) != kids.end(), scale);
}

void layoutNode(entt::registry& reg, entt::entity e, glm::vec2 parentMin, glm::vec2 parentMax,
                bool parentShown, bool placed, float scale) {
    auto* r = reg.try_get<UIRectComponent>(e);
    if (!r) {   // arayüz olmayan ara nesne: çocukları aynı dikdörtgene tutunur
        for (entt::entity c : Hierarchy::children(reg, e))
            layoutNode(reg, c, parentMin, parentMax, parentShown, false, scale);
        return;
    }
    if (!placed) {
        const glm::vec2 size = parentMax - parentMin;
        r->rectMin = parentMin + r->anchorMin * size + r->offsetMin;
        r->rectMax = parentMin + r->anchorMax * size + r->offsetMax;
        // En küçük boyut (içerik dahil): kutu tutunduğu yerin tersine büyür
        // (ortaya tutunan iki yana eşit, üste tutunan aşağı, sola tutunan sağa).
        const glm::vec2 need = minimumSize(reg, e, scale);
        for (int axis = 0; axis < 2; ++axis) {
            const float lack = need[axis] - (r->rectMax[axis] - r->rectMin[axis]);
            if (lack <= 0.f) continue;
            const float a = r->anchorMin[axis] == r->anchorMax[axis] ? r->anchorMin[axis] : 0.f;
            if (a > 0.75f) r->rectMin[axis] -= lack;
            else if (a >= 0.25f) { r->rectMin[axis] -= lack * 0.5f; r->rectMax[axis] += lack * 0.5f; }
            else r->rectMax[axis] += lack;
        }
    }
    r->shown = parentShown && r->visible && !reg.all_of<HiddenTag>(e);   // nesne gizliyse de (C1.1)
    if (const auto* c = reg.try_get<UIContainerComponent>(e)) {
        arrangeContainer(reg, e, *r, *c, scale);
        return;
    }
    const glm::vec2 mn = r->rectMin, mx = r->rectMax;
    const bool shown = r->shown;
    for (entt::entity c : Hierarchy::children(reg, e))
        layoutNode(reg, c, mn, mx, shown, false, scale);
}

void collect(const entt::registry& reg, entt::entity e, std::vector<entt::entity>& out) {
    if (const auto* r = rectOf(reg, e)) {
        if (!r->visible || reg.all_of<HiddenTag>(e)) return;   // gizli dal: çocukları da çizilmez
        out.push_back(e);
    }
    for (entt::entity c : Hierarchy::children(reg, e)) collect(reg, c, out);
}

bool enabledControl(const entt::registry& reg, entt::entity e) {
    if (const auto* b = reg.try_get<UIButtonComponent>(e)) return !b->disabled;
    if (const auto* s = reg.try_get<UISliderComponent>(e)) return !s->disabled;
    if (const auto* c = reg.try_get<UICheckBoxComponent>(e)) return !c->disabled;
    return false;
}

float stepSlider(UISliderComponent& s, float value) {
    value = std::clamp(value, std::min(s.minValue, s.maxValue), std::max(s.minValue, s.maxValue));
    if (s.step > 0.f) value = s.minValue + std::round((value - s.minValue) / s.step) * s.step;
    return std::clamp(value, std::min(s.minValue, s.maxValue), std::max(s.minValue, s.maxValue));
}

// Kaydırıcı değerini noktaya göre ayarlar; değiştiyse true.
bool dragSlider(UISliderComponent& s, const UIRectComponent& r, const glm::vec2& p) {
    const float knob = std::min(r.size().y, 24.f) * 0.5f;
    const float left = r.rectMin.x + knob, right = r.rectMax.x - knob;
    const float t = right > left ? std::clamp((p.x - left) / (right - left), 0.f, 1.f) : 0.f;
    const float v = stepSlider(s, s.minValue + (s.maxValue - s.minValue) * t);
    if (v == s.value) return false;
    s.value = v;
    return true;
}

} // namespace

// ══════════════════════════════════════════════════════════════════════════════
void setReferenceSize(const glm::vec2& size) {
    if (size.x >= 1.f && size.y >= 1.f) g_reference = size;
}
glm::vec2 referenceSize() { return g_reference; }

float scaleFor(const glm::vec2& targetPx) {
    if (targetPx.x <= 0.f || targetPx.y <= 0.f) return 1.f;
    return std::max(0.05f, std::min(targetPx.x / g_reference.x, targetPx.y / g_reference.y));
}

State& state(entt::registry& reg) {
    if (State* s = reg.ctx().find<State>()) return *s;
    return reg.ctx().emplace<State>();
}

const State* tryState(const entt::registry& reg) { return reg.ctx().find<State>(); }

Font* fontFor(const std::string& path, float fontSize, float scale) {
    if (path.empty()) return nullptr;
    // Piksel boyutu tamsayıya yuvarlanır: pencere boyutu değişirken her ara
    // ölçek için ayrı atlas oluşmasın.
    const float px = std::max(6.f, std::round(fontSize * scale));
    return AssetManager::loadFont(path, px);
}

glm::vec2 measureText(const Font& font, const std::string& text) {
    int lines = 1;
    for (char ch : text) if (ch == '\n') ++lines;
    const float lineH = font.getLineHeight();
    return { font.measureWidth(text), lineH * static_cast<float>(lines) };
}

std::vector<std::string> wrapText(const Font& font, const std::string& text, float maxWidth) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= text.size()) {
        const size_t nl = text.find('\n', start);
        const std::string para = text.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        std::string line;
        size_t i = 0;
        while (i < para.size()) {
            // Bir kelime (sonraki boşluğa kadar) ve önündeki boşluklar.
            size_t wordEnd = para.find(' ', i);
            if (wordEnd == std::string::npos) wordEnd = para.size();
            std::string word = para.substr(i, wordEnd - i);
            const std::string candidate = line.empty() ? word : line + " " + word;
            if (font.measureWidth(candidate) <= maxWidth || line.empty()) {
                if (line.empty() && font.measureWidth(word) > maxWidth) {
                    // Tek başına sığmayan kelime: kod noktası kod noktası bölünür.
                    std::string piece;
                    for (size_t k = 0; k < word.size();) {
                        const size_t before = k;
                        Utf8::next(word, k);
                        const std::string next = piece + word.substr(before, k - before);
                        if (!piece.empty() && font.measureWidth(next) > maxWidth) {
                            out.push_back(piece);
                            piece = word.substr(before, k - before);
                        } else {
                            piece = next;
                        }
                    }
                    line = piece;
                } else {
                    line = candidate;
                }
            } else {
                out.push_back(line);
                line = word;
            }
            i = wordEnd + 1;
        }
        out.push_back(line);
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    return out;
}

unsigned richImageTexture(const std::string& path) {
    return path.empty() ? 0u : AssetManager::loadTexture(path);
}

float richImageAspect(const std::string& path) {
    int w = 0, h = 0;
    const unsigned tex = richImageTexture(path);
    if (tex && RHI::device() && RHI::device()->getTextureSize(tex, w, h) && h > 0)
        return static_cast<float>(w) / static_cast<float>(h);
    return 1.f;
}

glm::vec2 minimumSize(const entt::registry& reg, entt::entity e, float scale) {
    const auto* r = rectOf(reg, e);
    if (!r) return { 0.f, 0.f };
    glm::vec2 content{ 0.f, 0.f };
    if (const auto* l = reg.try_get<UILabelComponent>(e)) {
        if (l->fit) {
            // Sığdırılan yazı kutuyu büyütmez: kutuya göre küçülür.
        } else if (l->rich) {
            if (Font* font = fontFor(l->fontPath, l->fontSize, scale)) {
                const auto spans = RichText::parse(Localization::translate(l->text), l->color, true);
                const float width = l->wrap ? std::max(r->size().x, r->minSize.x) * scale : 0.f;
                const RichText::Block block = RichText::layout(*font, spans, 1.f, width, &richImageAspect);
                content = { l->wrap ? 0.f : block.width / scale, block.height / scale };
            }
        } else if (l->wrap) {
            // Sarılan yazı: genişlik kutudan gelir, yükseklik o genişlikteki satırlar.
            if (Font* font = fontFor(l->fontPath, l->fontSize, scale)) {
                const float width = std::max(r->size().x, r->minSize.x);
                if (width > 0.f) {
                    const auto lines = wrapText(*font, Localization::translate(l->text), width * scale);
                    content.y = font->getLineHeight() * static_cast<float>(lines.size()) / scale;
                }
            }
        } else {
            content = textMin(l->fontPath, l->fontSize, l->text, scale);
        }
    }
    if (const auto* b = reg.try_get<UIButtonComponent>(e))
        content = glm::max(content, textMin(b->fontPath, b->fontSize, b->text, scale) + kButtonPadding * 2.f);
    if (const auto* cb = reg.try_get<UICheckBoxComponent>(e)) {
        const glm::vec2 t = textMin(cb->fontPath, cb->fontSize, cb->text, scale);
        const float box = cb->fontSize;
        content = glm::max(content, glm::vec2(box + (t.x > 0.f ? kCheckGap + t.x : 0.f),
                                              std::max(box, t.y)));
    }
    if (reg.all_of<UISliderComponent>(e)) content = glm::max(content, kSliderMin);
    if (const auto* p = reg.try_get<UIProgressBarComponent>(e))
        content = glm::max(content, p->vertical ? glm::vec2(12.f, 60.f) : glm::vec2(60.f, 12.f));
    if (const auto* c = reg.try_get<UIContainerComponent>(e)) {
        const std::vector<entt::entity> kids = layoutChildren(reg, e);
        glm::vec2 sum{ 0.f, 0.f }, widest{ 0.f, 0.f };
        using Type = UIContainerComponent::Type;
        if (c->type == Type::Grid) {
            const size_t cols = static_cast<size_t>(std::max(1, c->columns));
            const size_t rows = (kids.size() + cols - 1) / cols;
            std::vector<float> colW(cols, 0.f), rowH(rows, 0.f);
            for (size_t i = 0; i < kids.size(); ++i) {
                const glm::vec2 m = minimumSize(reg, kids[i], scale);
                colW[i % cols] = std::max(colW[i % cols], m.x);
                rowH[i / cols] = std::max(rowH[i / cols], m.y);
            }
            for (float w : colW) sum.x += w;
            for (float h : rowH) sum.y += h;
            const size_t usedCols = std::min(cols, kids.size());
            if (usedCols > 1) sum.x += c->spacing * static_cast<float>(usedCols - 1);
            if (rows > 1) sum.y += c->spacing * static_cast<float>(rows - 1);
            content = glm::max(content, sum);
        } else {
            for (entt::entity k : kids) {
                const glm::vec2 m = minimumSize(reg, k, scale);
                sum += m;
                widest = glm::max(widest, m);
            }
            const float gaps = c->spacing * static_cast<float>(kids.empty() ? 0 : kids.size() - 1);
            if (c->type == Type::VBox) content = glm::max(content, glm::vec2(widest.x, sum.y + gaps));
            else if (c->type == Type::HBox) content = glm::max(content, glm::vec2(sum.x + gaps, widest.y));
            else content = glm::max(content, widest);
        }
        content += glm::vec2(c->padding.x + c->padding.z, c->padding.y + c->padding.w);
    }
    return glm::max(r->minSize, content);
}

void layout(entt::registry& reg, const glm::vec2& rootSize, float scale) {
    State& st = state(reg);
    st.rootSize = rootSize;
    st.scale = scale;
    if (reg.view<UIRectComponent>().empty()) return;
    for (entt::entity root : Hierarchy::roots(reg))
        layoutNode(reg, root, { 0.f, 0.f }, rootSize, true, false, scale);
}

void collectDrawOrder(const entt::registry& reg, std::vector<entt::entity>& out) {
    out.clear();
    if (reg.view<UIRectComponent>().empty()) return;
    for (entt::entity root : Hierarchy::roots(reg)) collect(reg, root, out);
}

entt::entity pick(const entt::registry& reg, const glm::vec2& point) {
    std::vector<entt::entity> order;
    collectDrawOrder(reg, order);
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        const auto& r = reg.get<UIRectComponent>(*it);
        if (!r.shown || r.mouseFilter == UIMouseFilter::Ignore) continue;
        if (r.contains(point)) return *it;
    }
    return entt::null;
}

bool isInteractive(const entt::registry& reg, entt::entity e) {
    return reg.valid(e) && enabledControl(reg, e);
}

void focus(entt::registry& reg, entt::entity e) {
    State& st = state(reg);
    st.focused = (e != entt::null && isInteractive(reg, e)) ? e : entt::null;
}

bool pointerOverUI(const entt::registry& reg) {
    const State* st = tryState(reg);
    return st && st->pointerOver;
}

// ══════════════════════════════════════════════════════════════════════════════
//  Etkileşim
// ══════════════════════════════════════════════════════════════════════════════
void update(Scene& scene) {
    entt::registry& reg = scene.getRegistry();
    if (reg.view<UIRectComponent>().empty()) return;
    State& st = state(reg);

    // Geçen karenin tek karelik bayrakları.
    reg.view<UIButtonComponent>().each([](UIButtonComponent& b) { b.justPressed = false; });
    reg.view<UISliderComponent>().each([](UISliderComponent& s) { s.justChanged = false; });
    reg.view<UICheckBoxComponent>().each([](UICheckBoxComponent& c) { c.justToggled = false; });
    if (st.rootSize.x <= 0.f || st.rootSize.y <= 0.f) return;   // henüz çizilmedi

    std::vector<UIButtonPressed> pressedEvents;
    std::vector<UIValueChanged>  valueEvents;
    std::vector<UIToggled>       toggleEvents;

    auto shownRect = [&](entt::entity e) -> const UIRectComponent* {
        if (!reg.valid(e)) return nullptr;
        const auto* r = rectOf(reg, e);
        return r && r->shown ? r : nullptr;
    };
    auto activate = [&](entt::entity e) {
        if (auto* b = reg.try_get<UIButtonComponent>(e); b && !b->disabled) {
            if (b->toggleMode) {
                b->toggled = !b->toggled;
                toggleEvents.push_back({ e, b->toggled });
            }
            b->justPressed = true;
            pressedEvents.push_back({ e });
            if (!b->clickSound.empty()) AudioEngine::playSound(b->clickSound, 1.f, AudioBus::UI);
        } else if (auto* c = reg.try_get<UICheckBoxComponent>(e); c && !c->disabled) {
            c->checked = !c->checked;
            c->justToggled = true;
            toggleEvents.push_back({ e, c->checked });
        }
    };

    // ── Fare ────────────────────────────────────────────────────────────
    const glm::vec2 mouseN = Input::getGameMouse();
    const bool inView = Input::isMouseInGameView();
    const glm::vec2 pointer = mouseN * st.rootSize;
    const entt::entity top = inView ? pick(reg, pointer) : entt::null;
    st.pointerOver = top != entt::null && reg.get<UIRectComponent>(top).mouseFilter == UIMouseFilter::Stop;
    // Etkileşimli kontrol: en üstteki nesne ya da onun etkileşimli atası
    // (düğmenin içindeki resim fareyi geçirirse düğme yine basılır).
    entt::entity hoveredControl = entt::null;
    for (entt::entity e = top; e != entt::null; e = Hierarchy::parent(reg, e)) {
        if (isInteractive(reg, e)) { hoveredControl = e; break; }
        const auto* r = rectOf(reg, e);
        if (r && r->mouseFilter == UIMouseFilter::Stop && e != top) break;
    }
    st.hovered = hoveredControl;
    if (mouseN != st.lastMouse && st.lastMouse.x >= 0.f) st.keyboardFocus = false;
    st.lastMouse = mouseN;

    const bool down = Input::isMouseButtonPressed(SDL_BUTTON_LEFT);
    const bool held = Input::isMouseButtonHeld(SDL_BUTTON_LEFT);
    const bool up = Input::isMouseButtonReleased(SDL_BUTTON_LEFT);
    if (down && hoveredControl != entt::null) {
        st.pressedOn = hoveredControl;
        st.keyboardFocus = false;
        if (auto* s = reg.try_get<UISliderComponent>(hoveredControl)) {
            s->dragging = true;
            if (dragSlider(*s, reg.get<UIRectComponent>(hoveredControl), pointer)) {
                s->justChanged = true;
                valueEvents.push_back({ hoveredControl, s->value });
            }
        }
    }
    if (st.pressedOn != entt::null && reg.valid(st.pressedOn)) {
        if (auto* s = reg.try_get<UISliderComponent>(st.pressedOn); s && s->dragging && held && !down) {
            if (dragSlider(*s, reg.get<UIRectComponent>(st.pressedOn), pointer)) {
                s->justChanged = true;
                valueEvents.push_back({ st.pressedOn, s->value });
            }
        }
    }
    if (up) {
        if (st.pressedOn != entt::null && reg.valid(st.pressedOn) && st.pressedOn == hoveredControl &&
            !reg.all_of<UISliderComponent>(st.pressedOn))
            activate(st.pressedOn);
        reg.view<UISliderComponent>().each([](UISliderComponent& s) { s.dragging = false; });
        st.pressedOn = entt::null;
    }
    if (!held && !up) st.pressedOn = entt::null;

    reg.view<UIButtonComponent>().each([&](entt::entity e, UIButtonComponent& b) {
        b.hovered = e == hoveredControl;
        b.held = b.hovered && held && st.pressedOn == e;
    });
    reg.view<UISliderComponent>().each([&](entt::entity e, UISliderComponent& s) {
        s.hovered = e == hoveredControl || s.dragging;
    });
    reg.view<UICheckBoxComponent>().each([&](entt::entity e, UICheckBoxComponent& c) {
        c.hovered = e == hoveredControl;
    });

    // ── Klavye / gamepad odağı ──────────────────────────────────────────
    if (st.focused != entt::null && (!shownRect(st.focused) || !isInteractive(reg, st.focused)))
        st.focused = entt::null;

    std::vector<entt::entity> order;
    collectDrawOrder(reg, order);
    std::vector<entt::entity> focusable;
    for (entt::entity e : order)
        if (shownRect(e) && isInteractive(reg, e)) focusable.push_back(e);

    glm::vec2 dir{ 0.f, 0.f };
    if (Input::action("ui_up").pressed())    dir = { 0.f, 1.f };
    if (Input::action("ui_down").pressed())  dir = { 0.f, -1.f };
    if (Input::action("ui_left").pressed())  dir = { -1.f, 0.f };
    if (Input::action("ui_right").pressed()) dir = { 1.f, 0.f };
    const bool accept = Input::action("ui_accept").pressed();

    // Odak boşsa "Açılınca odaklan" işaretli ilk görünür kontrol alır.
    if (st.focused == entt::null)
        for (entt::entity e : focusable)
            if (reg.get<UIRectComponent>(e).autoFocus) { st.focused = e; break; }
    if (st.focused != entt::null && dir != glm::vec2(0.f)) {
        st.keyboardFocus = true;
        // Kaydırıcı sola/sağa değer değiştirir (adım yoksa aralığın %5'i).
        auto* slider = reg.try_get<UISliderComponent>(st.focused);
        if (slider && dir.y == 0.f) {
            const float stepSize = slider->step > 0.f ? slider->step : (slider->maxValue - slider->minValue) * 0.05f;
            const float v = stepSlider(*slider, slider->value + dir.x * stepSize);
            if (v != slider->value) {
                slider->value = v;
                slider->justChanged = true;
                valueEvents.push_back({ st.focused, v });
            }
        } else {
            // Yöndeki en yakın kontrol: ilerleme + yan sapmanın iki katı en küçük olan.
            const glm::vec2 from = reg.get<UIRectComponent>(st.focused).center();
            entt::entity best = entt::null;
            float bestScore = 1e30f;
            for (entt::entity e : focusable) {
                if (e == st.focused) continue;
                const glm::vec2 d = reg.get<UIRectComponent>(e).center() - from;
                const float along = glm::dot(d, dir);
                if (along <= 1.f) continue;
                const float side = std::abs(dir.x * d.y - dir.y * d.x);
                const float score = along + side * 2.f;
                if (score < bestScore) { bestScore = score; best = e; }
            }
            if (best != entt::null) st.focused = best;
        }
    }
    if (accept && st.focused != entt::null) {
        st.keyboardFocus = true;
        activate(st.focused);
    }

    // ── Olaylar (tarama bitti: işleyiciler nesne silebilir, sahne değiştirebilir)
    for (const UIButtonPressed& ev : pressedEvents)
        if (reg.valid(ev.button)) scene.events().emit(ev);
    for (const UIValueChanged& ev : valueEvents)
        if (reg.valid(ev.control)) scene.events().emit(ev);
    for (const UIToggled& ev : toggleEvents)
        if (reg.valid(ev.control)) scene.events().emit(ev);
}

}  // namespace UI
