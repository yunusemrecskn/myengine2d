#include "Systems/UISystem.h"
#include "Systems/UITheme.h"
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
#include <chrono>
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

// Kaydırma kutularının görünen alanı (iç içe kutularda kesişim).
struct Clip {
    bool      on = false;
    glm::vec2 min{ 0.f }, max{ 0.f };
    Clip within(glm::vec2 mn, glm::vec2 mx) const {
        if (!on) return { true, mn, mx };
        return { true, glm::max(min, mn), glm::min(max, mx) };
    }
};

void layoutNode(entt::registry& reg, entt::entity e, glm::vec2 parentMin, glm::vec2 parentMax,
                bool parentShown, bool placed, float scale, const Clip& clip);

// Kaydırma kutusu: çocuklar kutudan büyük olabilen içerik alanına tutunur.
void arrangeScroll(entt::registry& reg, entt::entity e, const UIRectComponent& r, UIScrollComponent& sc,
                   float scale, const Clip& clip) {
    glm::vec2 view = glm::max(r.size(), glm::vec2(0.f));
    glm::vec2 need{ 0.f, 0.f };
    for (entt::entity k : layoutChildren(reg, e)) need = glm::max(need, minimumSize(reg, k, scale));
    // Dikey çubuk görünecekse içerik onun payı kadar daralır (yatay kaydırma yoksa).
    const float bar = sc.barWidth + 4.f;
    const bool needV = sc.vertical && need.y > view.y + 0.5f;
    const bool needH = sc.horizontal && need.x > view.x - (needV ? bar : 0.f) + 0.5f;
    if (needV) view.x = std::max(0.f, view.x - bar);
    if (needH) view.y = std::max(0.f, view.y - bar);
    sc.viewSize = view;
    sc.contentSize = { sc.horizontal ? std::max(view.x, need.x) : view.x,
                       sc.vertical ? std::max(view.y, need.y) : view.y };
    sc.scroll = glm::clamp(sc.scroll, glm::vec2(0.f), sc.maxScroll());
    // İçerik sol üstten kayar: y yukarı olduğundan içerik aşağı iner.
    const glm::vec2 top{ r.rectMin.x, r.rectMax.y };
    const glm::vec2 contentMin{ top.x - sc.scroll.x, top.y + sc.scroll.y - sc.contentSize.y };
    const glm::vec2 contentMax{ top.x - sc.scroll.x + sc.contentSize.x, top.y + sc.scroll.y };
    const Clip inner = clip.within({ r.rectMin.x, r.rectMax.y - view.y }, { r.rectMin.x + view.x, r.rectMax.y });
    for (entt::entity k : Hierarchy::children(reg, e))
        layoutNode(reg, k, contentMin, contentMax, r.shown, false, scale, inner);
}

// Sekmeler: başlıklar çocukların adlarından; yalnız seçili sayfa görünür ve
// sekme çubuğunun altındaki alana tutunur.
constexpr float kTabPadding = 16.f;
void arrangeTabs(entt::registry& reg, entt::entity e, const UIRectComponent& r, UITabsComponent& tabs,
                 float scale, const Clip& clip) {
    const std::vector<entt::entity> pages = layoutChildren(reg, e);
    if (!pages.empty()) tabs.current = std::clamp(tabs.current, 0, static_cast<int>(pages.size()) - 1);
    tabs.titles.clear();
    tabs.tabRects.clear();
    UITabsComponent themedTabs;
    const UITabsComponent& look = UIThemes::themed(reg, e, tabs, themedTabs);
    Font* font = fontFor(look.fontPath, look.fontSize, scale);
    float x = r.rectMin.x;
    const float top = r.rectMax.y, bottom = r.rectMax.y - tabs.tabHeight;
    for (entt::entity page : pages) {
        const auto* tag = reg.try_get<TagComponent>(page);
        const std::string title = Localization::translate(tag ? tag->name : std::string("Sayfa"));
        const float w = (font ? font->measureWidth(title) / scale : look.fontSize * 0.6f * static_cast<float>(title.size())) +
                        kTabPadding * 2.f;
        tabs.titles.push_back(title);
        tabs.tabRects.push_back({ x, bottom, x + w, top });
        x += w + 2.f;
    }
    const glm::vec2 contentMin = r.rectMin, contentMax{ r.rectMax.x, bottom };
    for (entt::entity k : Hierarchy::children(reg, e)) {
        const auto it = std::find(pages.begin(), pages.end(), k);
        const bool current = it != pages.end() && static_cast<int>(it - pages.begin()) == tabs.current;
        layoutNode(reg, k, contentMin, contentMax, r.shown && current, false, scale, clip);
    }
}

// Kapsayıcı: çocukların dikdörtgenlerini yazar, sonra her çocuğun altını dizer.
void arrangeContainer(entt::registry& reg, entt::entity e, const UIRectComponent& r,
                      const UIContainerComponent& c, float scale, const Clip& clip) {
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
                   std::find(kids.begin(), kids.end(), k) != kids.end(), scale, clip);
}

void layoutNode(entt::registry& reg, entt::entity e, glm::vec2 parentMin, glm::vec2 parentMax,
                bool parentShown, bool placed, float scale, const Clip& clip) {
    auto* r = reg.try_get<UIRectComponent>(e);
    if (!r) {   // arayüz olmayan ara nesne: çocukları aynı dikdörtgene tutunur
        for (entt::entity c : Hierarchy::children(reg, e))
            layoutNode(reg, c, parentMin, parentMax, parentShown, false, scale, clip);
        return;
    }
    r->clipped = clip.on;
    r->clipMin = clip.min;
    r->clipMax = clip.max;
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
    if (auto* sc = reg.try_get<UIScrollComponent>(e)) {
        arrangeScroll(reg, e, *r, *sc, scale, clip);
        return;
    }
    if (auto* tabs = reg.try_get<UITabsComponent>(e)) {
        arrangeTabs(reg, e, *r, *tabs, scale, clip);
        return;
    }
    if (const auto* c = reg.try_get<UIContainerComponent>(e)) {
        arrangeContainer(reg, e, *r, *c, scale, clip);
        return;
    }
    const glm::vec2 mn = r->rectMin, mx = r->rectMax;
    const bool shown = r->shown;
    for (entt::entity c : Hierarchy::children(reg, e))
        layoutNode(reg, c, mn, mx, shown, false, scale, clip);
}

void collect(const entt::registry& reg, entt::entity e, std::vector<entt::entity>& out) {
    if (const auto* r = rectOf(reg, e)) {
        if (!r->visible || reg.all_of<HiddenTag>(e)) return;   // gizli dal: çocukları da çizilmez
        out.push_back(e);
    }
    for (entt::entity c : Hierarchy::children(reg, e)) collect(reg, c, out);
}

bool enabledControl(const entt::registry& reg, entt::entity e) {
    if (const auto* le = reg.try_get<UILineEditComponent>(e)) return !le->disabled;
    if (const auto* d = reg.try_get<UIDropdownComponent>(e)) return !d->disabled;
    if (reg.all_of<UITabsComponent>(e)) return true;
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

// ── Metin kutusu ─────────────────────────────────────────────────────────────
constexpr float kEditPadding = kLineEditPadding;

double nowSeconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::size_t codepointCount(const std::string& s) {
    std::size_t n = 0;
    for (std::size_t i = 0; i < s.size();) { Utf8::next(s, i); ++n; }
    return n;
}

// Önceki / sonraki harf sınırı.
std::size_t prevBoundary(const std::string& s, std::size_t i) {
    if (i == 0) return 0;
    --i;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
    return i;
}
std::size_t nextBoundary(const std::string& s, std::size_t i) {
    if (i >= s.size()) return s.size();
    Utf8::next(s, i);
    return i;
}

// Yazının imlece kadarki genişliği (piksel; parola ise • ile).
float caretPixels(const Font& font, const UILineEditComponent& le) {
    std::size_t caret = 0;
    const std::string shown = lineEditDisplay(le, caret);
    return font.measureWidth(shown.substr(0, caret));
}

// İmleç kutunun içinde görünsün: yatay kayma ayarlanır.
void keepCaretVisible(const Font& font, UILineEditComponent& le, const UIRectComponent& r, float scale) {
    const float inner = std::max(1.f, (r.size().x - kEditPadding * 2.f) * scale);
    const float x = caretPixels(font, le);
    if (x - le.scrollX > inner) le.scrollX = x - inner;
    if (x < le.scrollX) le.scrollX = x;
    le.scrollX = std::max(0.f, le.scrollX);
}

// Tıklanan noktaya en yakın harf sınırı.
std::size_t caretFromPoint(const Font& font, const UILineEditComponent& le, const UIRectComponent& r,
                           float scale, float pointerX) {
    const float local = (pointerX - r.rectMin.x - kEditPadding) * scale + le.scrollX;
    std::size_t best = 0;
    float bestDist = 1e30f;
    for (std::size_t i = 0;;) {
        UILineEditComponent probe = le;
        probe.caret = i;
        const float d = std::abs(caretPixels(font, probe) - local);
        if (d < bestDist) { bestDist = d; best = i; }
        if (i >= le.text.size()) break;
        i = nextBoundary(le.text, i);
    }
    return best;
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

State::~State() {
    if (editing != entt::null) {
        Input::setKeyboardCaptured(false);
        Input::setTextInput(false);
    }
    for (const std::string& action : virtualActions) Input::setVirtualAction(action, 0.f);   // basılı kalmasın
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
                // Satır biter; kelime boş satırda yeniden denenir (sığmazsa orada bölünür).
                out.push_back(line);
                line.clear();
                continue;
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
    UILabelComponent labelT;
    UIButtonComponent buttonT;
    UICheckBoxComponent checkT;
    UIDropdownComponent dropT;
    UILineEditComponent editT;
    if (const auto* l0 = reg.try_get<UILabelComponent>(e)) {
        const UILabelComponent* l = &UIThemes::themed(reg, e, *l0, labelT);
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
    if (const auto* b0 = reg.try_get<UIButtonComponent>(e)) {
        const UIButtonComponent* b = &UIThemes::themed(reg, e, *b0, buttonT);
        content = glm::max(content, textMin(b->fontPath, b->fontSize, b->text, scale) + kButtonPadding * 2.f);
    }
    if (const auto* cb0 = reg.try_get<UICheckBoxComponent>(e)) {
        const UICheckBoxComponent* cb = &UIThemes::themed(reg, e, *cb0, checkT);
        const glm::vec2 t = textMin(cb->fontPath, cb->fontSize, cb->text, scale);
        const float box = cb->fontSize;
        content = glm::max(content, glm::vec2(box + (t.x > 0.f ? kCheckGap + t.x : 0.f),
                                              std::max(box, t.y)));
    }
    if (reg.all_of<UISliderComponent>(e)) content = glm::max(content, kSliderMin);
    if (const auto* le0 = reg.try_get<UILineEditComponent>(e)) {
        const UILineEditComponent* le = &UIThemes::themed(reg, e, *le0, editT);
        content = glm::max(content, glm::vec2(kEditPadding * 2.f + 80.f, le->fontSize + 14.f));
    }
    if (const auto* p = reg.try_get<UIProgressBarComponent>(e))
        content = glm::max(content, p->vertical ? glm::vec2(12.f, 60.f) : glm::vec2(60.f, 12.f));
    if (const auto* d0 = reg.try_get<UIDropdownComponent>(e)) {
        const UIDropdownComponent* d = &UIThemes::themed(reg, e, *d0, dropT);
        float widest = 0.f;
        for (const std::string& item : d->itemList())
            widest = std::max(widest, textMin(d->fontPath, d->fontSize, item, scale).x);
        content = glm::max(content, glm::vec2(widest + kButtonPadding.x * 2.f + d->fontSize, d->fontSize + kButtonPadding.y * 2.f));
    }
    if (const auto* tabs = reg.try_get<UITabsComponent>(e)) {
        glm::vec2 page{ 0.f, 0.f };
        for (entt::entity k : layoutChildren(reg, e)) page = glm::max(page, minimumSize(reg, k, scale));
        float bar = 0.f;
        for (const glm::vec4& t : tabs->tabRects) bar += t.z - t.x + 2.f;
        return glm::max(r->minSize, glm::max(content, glm::vec2(std::max(page.x, bar), page.y + tabs->tabHeight)));
    }
    if (reg.all_of<UIScrollComponent>(e)) return glm::max(r->minSize, content);   // içerik kaydırılır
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

void dropdownList(const UIRectComponent& r, const UIDropdownComponent& d, const glm::vec2& rootSize,
                  glm::vec2& listMin, glm::vec2& listMax, float& rowHeight) {
    rowHeight = d.fontSize + 14.f;
    const float pad = 4.f;
    const int count = std::max(1, static_cast<int>(d.itemList().size()));
    const float height = rowHeight * static_cast<float>(count) + pad * 2.f;
    listMin = { r.rectMin.x, r.rectMin.y - 3.f - height };
    listMax = { r.rectMax.x, r.rectMin.y - 3.f };
    if (listMin.y < 0.f && r.rectMax.y + 3.f + height <= rootSize.y) {   // altta yer yok: üstte
        listMin.y = r.rectMax.y + 3.f;
        listMax.y = listMin.y + height;
    }
}

bool scrollBar(const UIRectComponent& r, const UIScrollComponent& sc, int axis,
               glm::vec2& trackMin, glm::vec2& trackMax, glm::vec2& thumbMin, glm::vec2& thumbMax) {
    const glm::vec2 maxScroll = sc.maxScroll();
    if (maxScroll[axis] <= 0.f || sc.barWidth <= 0.f || sc.contentSize[axis] <= 0.f) return false;
    const float w = sc.barWidth, inset = 2.f;
    if (axis == 1) {
        trackMin = { r.rectMax.x - inset - w, r.rectMax.y - sc.viewSize.y + inset };
        trackMax = { r.rectMax.x - inset, r.rectMax.y - inset };
    } else {
        trackMin = { r.rectMin.x + inset, r.rectMin.y + inset };
        trackMax = { r.rectMin.x + sc.viewSize.x - inset, r.rectMin.y + inset + w };
    }
    const float track = trackMax[axis] - trackMin[axis];
    const float thumb = std::clamp(track * sc.viewSize[axis] / sc.contentSize[axis], std::min(track, 20.f), track);
    const float t = sc.scroll[axis] / maxScroll[axis];
    thumbMin = trackMin;
    thumbMax = trackMax;
    if (axis == 1) {   // dikey: kayma arttıkça tutamaç aşağı iner
        thumbMax.y = trackMax.y - (track - thumb) * t;
        thumbMin.y = thumbMax.y - thumb;
    } else {
        thumbMin.x = trackMin.x + (track - thumb) * t;
        thumbMax.x = thumbMin.x + thumb;
    }
    return true;
}

void scrollIntoView(entt::registry& reg, entt::entity e) {
    const auto* target = rectOf(reg, e);
    if (!target) return;
    for (entt::entity a = Hierarchy::parent(reg, e); a != entt::null; a = Hierarchy::parent(reg, a)) {
        auto* sc = reg.try_get<UIScrollComponent>(a);
        const auto* r = rectOf(reg, a);
        if (!sc || !r || !sc->followFocus) continue;
        const float top = r->rectMax.y, bottom = r->rectMax.y - sc->viewSize.y;
        const float left = r->rectMin.x, right = r->rectMin.x + sc->viewSize.x;
        if (sc->vertical) {
            if (target->rectMax.y > top) sc->scroll.y -= target->rectMax.y - top;
            else if (target->rectMin.y < bottom) sc->scroll.y += bottom - target->rectMin.y;
        }
        if (sc->horizontal) {
            if (target->rectMin.x < left) sc->scroll.x -= left - target->rectMin.x;
            else if (target->rectMax.x > right) sc->scroll.x += target->rectMax.x - right;
        }
        sc->scroll = glm::clamp(sc->scroll, glm::vec2(0.f), sc->maxScroll());
    }
}

std::string tooltipFont(const entt::registry& reg, entt::entity e, float& fontSize) {
    if (const UITheme* theme = UIThemes::forEntity(reg, e); theme && !theme->font.empty()) {
        fontSize = theme->fontSize > 0.f ? theme->fontSize : fontSize;
        return theme->font;
    }
    auto fromEntity = [&](entt::entity x) -> std::string {
        if (const auto* l = reg.try_get<UILabelComponent>(x); l && !l->fontPath.empty()) { fontSize = l->fontSize; return l->fontPath; }
        if (const auto* b = reg.try_get<UIButtonComponent>(x); b && !b->fontPath.empty()) { fontSize = b->fontSize; return b->fontPath; }
        if (const auto* c = reg.try_get<UICheckBoxComponent>(x); c && !c->fontPath.empty()) { fontSize = c->fontSize; return c->fontPath; }
        return {};
    };
    if (std::string f = fromEntity(e); !f.empty()) return f;
    for (entt::entity c : Hierarchy::children(reg, e))
        if (std::string f = fromEntity(c); !f.empty()) return f;
    for (entt::entity x : reg.view<UILabelComponent>())
        if (std::string f = fromEntity(x); !f.empty()) return f;
    for (entt::entity x : reg.view<UIButtonComponent>())
        if (std::string f = fromEntity(x); !f.empty()) return f;
    return {};
}

void layout(entt::registry& reg, const glm::vec2& rootSize, float scale) {
    State& st = state(reg);
    st.rootSize = rootSize;
    st.scale = scale;
    if (reg.view<UIRectComponent>().empty()) return;
    for (entt::entity root : Hierarchy::roots(reg))
        layoutNode(reg, root, { 0.f, 0.f }, rootSize, true, false, scale, Clip{});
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
        if (r.visibleAt(point)) return *it;   // kaydırma kutusunda kırpılan yer tıklanmaz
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

std::string lineEditDisplay(const UILineEditComponent& le, std::size_t& caretOut) {
    if (!le.secret) {
        caretOut = std::min(le.caret, le.text.size());
        return le.text;
    }
    // Parola: her harf bir • (U+2022, üç bayt).
    std::string shown;
    caretOut = 0;
    for (std::size_t i = 0; i < le.text.size();) {
        if (i < le.caret) caretOut += 3;
        Utf8::next(le.text, i);
        shown += "\xE2\x80\xA2";
    }
    return shown;
}

bool isEditingText(const entt::registry& reg) {
    const State* st = tryState(reg);
    return st && st->editing != entt::null && reg.valid(st->editing);
}

void setLineEditText(entt::registry& reg, entt::entity e, const std::string& text) {
    if (auto* le = reg.try_get<UILineEditComponent>(e)) {
        le->text = text;
        le->caret = text.size();
        le->scrollX = 0.f;
    }
}

void stopEditing(entt::registry& reg) {
    State& st = state(reg);
    if (st.editing != entt::null && reg.valid(st.editing))
        if (auto* le = reg.try_get<UILineEditComponent>(st.editing)) le->editing = false;
    if (st.editing != entt::null) {
        Input::setKeyboardCaptured(false);
        Input::setTextInput(false);
    }
    st.editing = entt::null;
}

// ══════════════════════════════════════════════════════════════════════════════
//  Etkileşim
// ══════════════════════════════════════════════════════════════════════════════
void update(Scene& scene) {
    entt::registry& reg = scene.getRegistry();
    if (reg.view<UIRectComponent>().empty()) {
        if (isEditingText(reg) || (tryState(reg) && tryState(reg)->editing != entt::null)) stopEditing(reg);
        return;
    }
    State& st = state(reg);

    // Geçen karenin tek karelik bayrakları.
    reg.view<UIButtonComponent>().each([](UIButtonComponent& b) { b.justPressed = false; });
    reg.view<UISliderComponent>().each([](UISliderComponent& s) { s.justChanged = false; });
    reg.view<UICheckBoxComponent>().each([](UICheckBoxComponent& c) { c.justToggled = false; });
    reg.view<UILineEditComponent>().each([](UILineEditComponent& le) { le.justChanged = le.justSubmitted = false; });
    reg.view<UIDropdownComponent>().each([](UIDropdownComponent& d) { d.justChanged = false; });
    reg.view<UITabsComponent>().each([](UITabsComponent& t) { t.justChanged = false; });
    // Yazılan kutu silindi, gizlendi ya da kapatıldıysa klavye oyuna döner.
    if (st.editing != entt::null) {
        const auto* le = reg.valid(st.editing) ? reg.try_get<UILineEditComponent>(st.editing) : nullptr;
        const auto* er = reg.valid(st.editing) ? rectOf(reg, st.editing) : nullptr;
        if (!le || !er || !er->shown || le->disabled || !le->editing) stopEditing(reg);
    }
    if (st.rootSize.x <= 0.f || st.rootSize.y <= 0.f) return;   // henüz çizilmedi

    std::vector<UIButtonPressed> pressedEvents;
    std::vector<UIValueChanged>  valueEvents;
    std::vector<UIToggled>       toggleEvents;
    std::vector<UITextChanged>   textEvents;
    std::vector<UITextSubmitted> submitEvents;
    std::vector<UIItemSelected>  itemEvents;
    std::vector<UITabChanged>    tabEvents;
    auto closeDropdown = [&] {
        if (st.openDropdown != entt::null && reg.valid(st.openDropdown))
            if (auto* d = reg.try_get<UIDropdownComponent>(st.openDropdown)) d->open = false;
        st.openDropdown = entt::null;
    };
    auto selectItem = [&](entt::entity e, int index) {
        auto* d = reg.try_get<UIDropdownComponent>(e);
        if (!d) return;
        const std::vector<std::string> items = d->itemList();
        if (index < 0 || index >= static_cast<int>(items.size()) || index == d->selected) return;
        d->selected = index;
        d->justChanged = true;
        itemEvents.push_back({ e, index, items[static_cast<std::size_t>(index)] });
    };
    auto switchTab = [&](entt::entity e, int index) {
        auto* t = reg.try_get<UITabsComponent>(e);
        if (!t || index < 0 || index >= static_cast<int>(t->titles.size()) || index == t->current) return;
        t->current = index;
        t->justChanged = true;
        tabEvents.push_back({ e, index });
    };
    // Açık liste kaybolduysa (gizlendi, silindi, kapatıldı) durum temizlenir.
    if (st.openDropdown != entt::null) {
        const auto* d = reg.valid(st.openDropdown) ? reg.try_get<UIDropdownComponent>(st.openDropdown) : nullptr;
        const auto* dr = reg.valid(st.openDropdown) ? rectOf(reg, st.openDropdown) : nullptr;
        if (!d || !dr || !dr->shown || d->disabled || !d->open) closeDropdown();
    }
    auto beginEditing = [&](entt::entity e) {
        auto* le = reg.try_get<UILineEditComponent>(e);
        if (!le || le->disabled) return;
        if (st.editing != e) stopEditing(reg);
        st.editing = e;
        st.focused = e;
        le->editing = true;
        le->caret = std::min(le->caret, le->text.size());
        le->blinkStart = nowSeconds();
        Input::setKeyboardCaptured(true);
    };

    auto shownRect = [&](entt::entity e) -> const UIRectComponent* {
        if (!reg.valid(e)) return nullptr;
        const auto* r = rectOf(reg, e);
        return r && r->shown ? r : nullptr;
    };
    auto activate = [&](entt::entity e) {
        if (auto* d = reg.try_get<UIDropdownComponent>(e); d && !d->disabled) {
            if (d->open) {
                closeDropdown();
            } else {
                closeDropdown();
                d->open = true;
                d->highlighted = d->selected;
                st.openDropdown = e;
            }
            return;
        }
        if (auto* le = reg.try_get<UILineEditComponent>(e); le && !le->disabled) {
            le->caret = le->text.size();
            beginEditing(e);
            return;
        }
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
    const bool mouseMoved = mouseN != st.lastMouse;
    if (mouseMoved && st.lastMouse.x >= 0.f) st.keyboardFocus = false;
    st.lastMouse = mouseN;

    const bool down = Input::isMouseButtonPressed(SDL_BUTTON_LEFT);
    const bool held = Input::isMouseButtonHeld(SDL_BUTTON_LEFT);
    const bool up = Input::isMouseButtonReleased(SDL_BUTTON_LEFT);

    // ── Açık açılır liste: her şeyin üstünde, tıklamayı o alır ──────────
    bool dropdownTook = false;
    if (st.openDropdown != entt::null) {
        auto& d = reg.get<UIDropdownComponent>(st.openDropdown);
        glm::vec2 lmn, lmx;
        float rowH = 0.f;
        dropdownList(reg.get<UIRectComponent>(st.openDropdown), d, st.rootSize, lmn, lmx, rowH);
        const bool inList = inView && pointer.x >= lmn.x && pointer.x <= lmx.x && pointer.y >= lmn.y && pointer.y <= lmx.y;
        if (inList) {
            // Vurgu yalnız fare oynayınca (ya da tıklayınca) fareye geçer: duran fare
            // klavyeyle seçilen satırı ezmesin.
            const int row = static_cast<int>((lmx.y - 4.f - pointer.y) / rowH);
            if ((mouseMoved || down) && row >= 0 && row < static_cast<int>(d.itemList().size())) d.highlighted = row;
            hoveredControl = st.openDropdown;
            st.pointerOver = true;
        }
        if (down) {   // listeden seçer ya da (kutu dahil) her yere tıklamak kapatır
            dropdownTook = true;
            if (inList) selectItem(st.openDropdown, d.highlighted);
            closeDropdown();
        }
    }
    st.hovered = hoveredControl;

    // ── Kaydırma kutuları: tekerlek ve çubuk ────────────────────────────
    bool barTaken = false;   // basış bir kaydırma çubuğuna geldi: altındaki kontrol basılmaz
    {
        // Farenin altındaki en içteki kaydırma kutusu (fare kırpılan yerde değilse).
        entt::entity scrollUnder = entt::null;
        for (entt::entity e = top; e != entt::null; e = Hierarchy::parent(reg, e))
            if (const auto* r = rectOf(reg, e); r && reg.all_of<UIScrollComponent>(e) && r->visibleAt(pointer)) {
                scrollUnder = e;
                break;
            }
        const float wheel = Input::getMouseScrollY();
        if (scrollUnder != entt::null && wheel != 0.f) {
            auto& sc = reg.get<UIScrollComponent>(scrollUnder);
            const bool sideways = !sc.vertical || Input::isKeyHeld(SDLK_LSHIFT) || Input::isKeyHeld(SDLK_RSHIFT);
            const int axis = sideways ? 0 : 1;
            // Tekerlek yukarı (pozitif): içerik aşağı iner (dikey) / sola gider (yatay).
            sc.scroll[axis] = std::clamp(sc.scroll[axis] - wheel * sc.wheelStep, 0.f, sc.maxScroll()[axis]);
        }
        if (down && scrollUnder != entt::null) {
            auto& sc = reg.get<UIScrollComponent>(scrollUnder);
            const auto& r = reg.get<UIRectComponent>(scrollUnder);
            for (int axis = 0; axis < 2 && !barTaken; ++axis) {
                glm::vec2 tmn, tmx, hmn, hmx;
                if (!scrollBar(r, sc, axis, tmn, tmx, hmn, hmx)) continue;
                const glm::vec2 pad{ 3.f, 3.f };   // ince çubuğu tutmak kolay olsun
                if (pointer.x < tmn.x - pad.x || pointer.x > tmx.x + pad.x ||
                    pointer.y < tmn.y - pad.y || pointer.y > tmx.y + pad.y) continue;
                barTaken = true;
                if (pointer[axis] >= hmn[axis] && pointer[axis] <= hmx[axis]) {
                    sc.dragAxis = axis;
                    sc.dragGrab = pointer[axis] - (axis == 1 ? hmx.y : hmn.x);
                    st.scrollDrag = scrollUnder;
                } else {   // yolun boşuna: bir sayfa
                    const float dir = axis == 1 ? (pointer.y > hmx.y ? -1.f : 1.f) : (pointer.x < hmn.x ? -1.f : 1.f);
                    sc.scroll[axis] = std::clamp(sc.scroll[axis] + dir * sc.viewSize[axis] * 0.9f, 0.f,
                                                 sc.maxScroll()[axis]);
                }
            }
        }
        if (st.scrollDrag != entt::null && reg.valid(st.scrollDrag) && held) {
            auto& sc = reg.get<UIScrollComponent>(st.scrollDrag);
            const auto& r = reg.get<UIRectComponent>(st.scrollDrag);
            glm::vec2 tmn, tmx, hmn, hmx;
            const int axis = sc.dragAxis;
            if (axis >= 0 && scrollBar(r, sc, axis, tmn, tmx, hmn, hmx)) {
                const float thumb = hmx[axis] - hmn[axis];
                const float travel = (tmx[axis] - tmn[axis]) - thumb;
                if (travel > 0.f) {
                    const float t = axis == 1 ? (tmx.y - (pointer.y - sc.dragGrab)) / travel
                                              : ((pointer.x - sc.dragGrab) - tmn.x) / travel;
                    sc.scroll[axis] = std::clamp(t, 0.f, 1.f) * sc.maxScroll()[axis];
                }
            }
        }
        if (!held && st.scrollDrag != entt::null) {
            if (reg.valid(st.scrollDrag))
                if (auto* sc = reg.try_get<UIScrollComponent>(st.scrollDrag)) sc->dragAxis = -1;
            st.scrollDrag = entt::null;
        }
        if (st.scrollDrag != entt::null) barTaken = true;
    }

    // ── İpucu: aynı nesnenin üstünde bir süre bekleyince ────────────────
    {
        entt::entity tipTarget = entt::null;
        for (entt::entity e = top; e != entt::null; e = Hierarchy::parent(reg, e))
            if (const auto* r = rectOf(reg, e); r && !r->tooltip.empty()) { tipTarget = e; break; }
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if (tipTarget != st.tipFor) {
            st.tipFor = tipTarget;
            st.tipSince = now;
            st.tipVisible = false;
        }
        if (down || held) st.tipSince = now;   // basarken ipucu çıkmaz
        if (st.tipFor != entt::null && !st.tipVisible && now - st.tipSince >= kTooltipDelay) {
            st.tipVisible = true;
            st.tipAt = pointer;
        }
        if (down) st.tipVisible = false;
    }

    if (down && st.editing != entt::null && hoveredControl != st.editing) stopEditing(reg);
    if (down && !barTaken && hoveredControl != entt::null && reg.all_of<UILineEditComponent>(hoveredControl)) {
        auto& le = reg.get<UILineEditComponent>(hoveredControl);
        UILineEditComponent look;
        const UILineEditComponent& themedLe = UIThemes::themed(reg, hoveredControl, le, look);
        if (Font* font = fontFor(themedLe.fontPath, themedLe.fontSize, st.scale))
            le.caret = caretFromPoint(*font, le, reg.get<UIRectComponent>(hoveredControl), st.scale, pointer.x);
        beginEditing(hoveredControl);
    }
    // Sekme çubuğu: basınca sekme değişir.
    if (down && !barTaken && !dropdownTook && hoveredControl != entt::null)
        if (const auto* tabs = reg.try_get<UITabsComponent>(hoveredControl))
            for (std::size_t i = 0; i < tabs->tabRects.size(); ++i) {
                const glm::vec4& t = tabs->tabRects[i];
                if (pointer.x >= t.x && pointer.x <= t.z && pointer.y >= t.y && pointer.y <= t.w)
                    switchTab(hoveredControl, static_cast<int>(i));
            }
    if (down && hoveredControl != entt::null && !barTaken && !dropdownTook) {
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
        // Metin kutusu basınca başlar (imleç tıklanan yerde); bırakınca bir şey olmaz.
        if (st.pressedOn != entt::null && reg.valid(st.pressedOn) && st.pressedOn == hoveredControl &&
            !reg.any_of<UISliderComponent, UILineEditComponent>(st.pressedOn))
            activate(st.pressedOn);
        reg.view<UISliderComponent>().each([](UISliderComponent& s) { s.dragging = false; });
        st.pressedOn = entt::null;
    }
    if (!held && !up) st.pressedOn = entt::null;

    reg.view<UIButtonComponent>().each([&](entt::entity e, UIButtonComponent& b) {
        b.hovered = e == hoveredControl;
        b.held = b.hovered && held && st.pressedOn == e;
    });

    // ── Ekran düğmeleri (C1.11): "Girdi eylemi" olan düğme fare ya da
    //    herhangi bir parmak üstündeyken eylemi basılı yapar; birden çok
    //    parmak birden çok düğmeye aynı anda basar (yürü + zıpla).
    {
        std::vector<glm::vec2> pointers;
        if (inView && held) pointers.push_back(pointer);
        for (int i = 0; i < Input::touchCount(); ++i)
            if (!Input::touch(i).released) pointers.push_back(Input::getGameTouch(i) * st.rootSize);
        std::vector<std::pair<std::string, float>> actions;
        reg.view<UIButtonComponent, UIRectComponent>().each(
            [&](entt::entity e, UIButtonComponent& b, const UIRectComponent& r) {
                if (b.action.empty()) return;
                bool down = false;
                if (!b.disabled && r.shown && !reg.all_of<DisabledTag>(e))
                    for (const glm::vec2& p : pointers) down = down || r.visibleAt(p);
                if (down) b.held = true;   // basılı görünür
                auto it = std::find_if(actions.begin(), actions.end(),
                                       [&](const auto& a) { return a.first == b.action; });
                if (it == actions.end()) actions.emplace_back(b.action, down ? 1.f : 0.f);
                else if (down) it->second = 1.f;
            });
        for (const std::string& old : st.virtualActions)
            if (std::none_of(actions.begin(), actions.end(), [&](const auto& a) { return a.first == old; }))
                Input::setVirtualAction(old, 0.f);
        st.virtualActions.clear();
        for (const auto& [name, strength] : actions) {
            Input::setVirtualAction(name, strength);
            st.virtualActions.push_back(name);
        }
    }
    reg.view<UISliderComponent>().each([&](entt::entity e, UISliderComponent& s) {
        s.hovered = e == hoveredControl || s.dragging;
    });
    reg.view<UICheckBoxComponent>().each([&](entt::entity e, UICheckBoxComponent& c) {
        c.hovered = e == hoveredControl;
    });
    reg.view<UIDropdownComponent>().each([&](entt::entity e, UIDropdownComponent& d) {
        d.hovered = e == hoveredControl;
    });
    reg.view<UITabsComponent>().each([&](entt::entity e, UITabsComponent& t) {
        t.hoveredTab = -1;
        if (e != hoveredControl) return;
        for (std::size_t i = 0; i < t.tabRects.size(); ++i) {
            const glm::vec4& r = t.tabRects[i];
            if (pointer.x >= r.x && pointer.x <= r.z && pointer.y >= r.y && pointer.y <= r.w) t.hoveredTab = static_cast<int>(i);
        }
    });

    // ── Klavye / gamepad odağı ──────────────────────────────────────────
    if (st.focused != entt::null && (!shownRect(st.focused) || !isInteractive(reg, st.focused)))
        st.focused = entt::null;

    std::vector<entt::entity> order;
    collectDrawOrder(reg, order);
    std::vector<entt::entity> focusable;
    for (entt::entity e : order)
        if (shownRect(e) && isInteractive(reg, e)) focusable.push_back(e);

    // ── Metin kutusuna yazma ────────────────────────────────────────────
    if (st.editing != entt::null && reg.valid(st.editing)) {
        auto& le = reg.get<UILineEditComponent>(st.editing);
        const auto& er = reg.get<UIRectComponent>(st.editing);
        std::string& t = le.text;
        // Script yazı sürerken metni kısaltmış olabilir: imleç metnin içinde kalsın.
        le.caret = std::min(le.caret, t.size());
        bool changed = false;
        const bool command = Input::isKeyHeld(SDLK_LCTRL) || Input::isKeyHeld(SDLK_RCTRL) ||
                             Input::isKeyHeld(SDLK_LGUI) || Input::isKeyHeld(SDLK_RGUI);
        auto insert = [&](std::string piece) {
            // Satır sonu ve denetim karakterleri atılır; harf sınırı aşılmaz.
            piece.erase(std::remove_if(piece.begin(), piece.end(),
                                       [](char c) { return static_cast<unsigned char>(c) < 0x20; }),
                        piece.end());
            if (le.maxLength > 0) {
                const std::size_t room = static_cast<std::size_t>(le.maxLength) -
                                         std::min<std::size_t>(codepointCount(t), static_cast<std::size_t>(le.maxLength));
                std::size_t cut = 0, n = 0;
                while (cut < piece.size() && n < room) { cut = nextBoundary(piece, cut); ++n; }
                piece.resize(cut);
            }
            if (piece.empty()) return;
            t.insert(le.caret, piece);
            le.caret += piece.size();
            changed = true;
        };
        if (!Input::textEntered().empty() && !command) insert(Input::textEntered());
        if (command && Input::isKeyTyped(SDLK_v))
            if (char* clip = SDL_GetClipboardText()) {
                insert(clip);
                SDL_free(clip);
            }
        if (command && Input::isKeyTyped(SDLK_c) && !le.secret) SDL_SetClipboardText(t.c_str());
        if (Input::isKeyTyped(SDLK_BACKSPACE) && le.caret > 0) {
            const std::size_t from = prevBoundary(t, le.caret);
            t.erase(from, le.caret - from);
            le.caret = from;
            changed = true;
        }
        if (Input::isKeyTyped(SDLK_DELETE) && le.caret < t.size()) {
            t.erase(le.caret, nextBoundary(t, le.caret) - le.caret);
            changed = true;
        }
        const std::size_t caretBefore = le.caret;
        if (Input::isKeyTyped(SDLK_LEFT)) le.caret = prevBoundary(t, le.caret);
        if (Input::isKeyTyped(SDLK_RIGHT)) le.caret = nextBoundary(t, le.caret);
        if (Input::isKeyTyped(SDLK_HOME)) le.caret = 0;
        if (Input::isKeyTyped(SDLK_END)) le.caret = t.size();
        if (changed || le.caret != caretBefore) le.blinkStart = nowSeconds();
        if (changed) {
            le.justChanged = true;
            textEvents.push_back({ st.editing, t });
        }
        UILineEditComponent look;
        const UILineEditComponent& themedLe = UIThemes::themed(reg, st.editing, le, look);
        Font* font = fontFor(themedLe.fontPath, themedLe.fontSize, st.scale);
        if (font) keepCaretVisible(*font, le, er, st.scale);
        // IME penceresi imlecin altında açılsın (pencere noktası).
        const glm::vec4 view = Input::getGameViewRect();
        if (font && st.rootSize.x > 0.f && st.rootSize.y > 0.f) {
            const float caretUI = er.rectMin.x + kEditPadding + (caretPixels(*font, le) - le.scrollX) / st.scale;
            const float ux = caretUI / st.rootSize.x, uyTop = er.rectMax.y / st.rootSize.y, uyBottom = er.rectMin.y / st.rootSize.y;
            Input::setTextInput(true, { view.x + ux * view.z, view.y + (1.f - uyTop) * view.w, 2.f,
                                        (uyTop - uyBottom) * view.w });
        }
        // Enter/Esc yazmayı bitirir ve odağı da bırakır: oyunun tuşları (Boşluk ile
        // zıplamak) kutuyu yeniden açmasın.
        if (Input::isKeyTyped(SDLK_RETURN) || Input::isKeyTyped(SDLK_KP_ENTER)) {
            le.justSubmitted = true;
            submitEvents.push_back({ st.editing, t });
            stopEditing(reg);
            st.focused = entt::null;
        } else if (Input::isKeyTyped(SDLK_ESCAPE)) {
            stopEditing(reg);
            st.focused = entt::null;
        }
    }
    const bool editingNow = st.editing != entt::null;

    glm::vec2 dir{ 0.f, 0.f };
    if (Input::action("ui_up").pressed())    dir = { 0.f, 1.f };
    if (Input::action("ui_down").pressed())  dir = { 0.f, -1.f };
    if (Input::action("ui_left").pressed())  dir = { -1.f, 0.f };
    if (Input::action("ui_right").pressed()) dir = { 1.f, 0.f };
    // Yazarken klavye eylemleri zaten susar (Input::setKeyboardCaptured).
    const bool accept = Input::action("ui_accept").pressed() && !editingNow;

    // Odak boşsa "Açılınca odaklan" işaretli ilk görünür kontrol alır.
    if (st.focused == entt::null)
        for (entt::entity e : focusable)
            if (reg.get<UIRectComponent>(e).autoFocus) { st.focused = e; break; }
    // Açık açılır liste klavyeyi alır: yukarı/aşağı gezinir, Enter seçer, Esc kapatır.
    bool listKeys = false;
    if (st.openDropdown != entt::null && reg.valid(st.openDropdown)) {
        listKeys = true;
        auto& d = reg.get<UIDropdownComponent>(st.openDropdown);
        const int count = static_cast<int>(d.itemList().size());
        if (dir.y != 0.f && count > 0) {
            st.keyboardFocus = true;
            d.highlighted = std::clamp((d.highlighted < 0 ? d.selected : d.highlighted) + (dir.y < 0.f ? 1 : -1), 0, count - 1);
        }
        if (accept) {
            selectItem(st.openDropdown, d.highlighted);
            closeDropdown();
        } else if (Input::isKeyPressed(SDLK_ESCAPE)) {
            closeDropdown();
        }
        dir = { 0.f, 0.f };
    }
    // Sekmeler odaktayken sol/sağ sekme değiştirir.
    if (st.focused != entt::null && dir.x != 0.f)
        if (const auto* tabs = reg.try_get<UITabsComponent>(st.focused)) {
            st.keyboardFocus = true;
            switchTab(st.focused, tabs->current + (dir.x > 0.f ? 1 : -1));
            dir = { 0.f, 0.f };
        }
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
        if (st.focused != entt::null) scrollIntoView(reg, st.focused);   // kaydırma kutusunda görünür olsun
    }
    if (accept && !listKeys && st.focused != entt::null) {
        st.keyboardFocus = true;
        activate(st.focused);
    }

    // ── Olaylar (tarama bitti: işleyiciler nesne silebilir, sahne değiştirebilir)
    for (const UITextChanged& ev : textEvents)
        if (reg.valid(ev.control)) scene.events().emit(ev);
    for (const UIItemSelected& ev : itemEvents)
        if (reg.valid(ev.control)) scene.events().emit(ev);
    for (const UITabChanged& ev : tabEvents)
        if (reg.valid(ev.control)) scene.events().emit(ev);
    for (const UITextSubmitted& ev : submitEvents)
        if (reg.valid(ev.control)) scene.events().emit(ev);
    for (const UIButtonPressed& ev : pressedEvents)
        if (reg.valid(ev.button)) scene.events().emit(ev);
    for (const UIValueChanged& ev : valueEvents)
        if (reg.valid(ev.control)) scene.events().emit(ev);
    for (const UIToggled& ev : toggleEvents)
        if (reg.valid(ev.control)) scene.events().emit(ev);
}

}  // namespace UI
