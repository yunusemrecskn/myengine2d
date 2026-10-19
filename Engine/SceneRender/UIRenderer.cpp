#include "SceneRender/UIRenderer.h"
#include "Scene/Components/Components.h"
#include "Systems/UISystem.h"
#include "Systems/UITheme.h"
#include "Assets/AssetManager.h"
#include "Core/Localization.h"
#include "Renderer/Font.h"
#include "Renderer/Renderer2D.h"
#include "Renderer/RichText.h"
#include "Platform/Input.h"
#include <chrono>
#include "RHI/GraphicsDevice.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace {

// Kutu çizimi için yeniden kullanılan tamponlar (tek iş parçacığı: çizim).
std::vector<MeshVertex>    g_vertices;
std::vector<std::uint32_t> g_indices;
std::vector<glm::vec2>     g_inner, g_outer;

constexpr float kFeather = 1.f;   // kenar yumuşatma (piksel)

// Yuvarlak köşeli dikdörtgenin çevresi, saat yönünün tersine (sol alttan).
// Köşe başına aynı sayıda nokta: iki çevre arasına halka örülebilsin.
void perimeter(std::vector<glm::vec2>& out, glm::vec2 mn, glm::vec2 mx, float r, int seg) {
    out.clear();
    const glm::vec2 size = glm::max(mx - mn, glm::vec2(0.f));
    r = std::clamp(r, 0.f, std::min(size.x, size.y) * 0.5f);
    const glm::vec2 centers[4] = { { mn.x + r, mn.y + r }, { mx.x - r, mn.y + r },
                                   { mx.x - r, mx.y - r }, { mn.x + r, mx.y - r } };
    constexpr float kHalfPi = 1.57079632679f;
    for (int c = 0; c < 4; ++c) {
        const float start = kHalfPi * static_cast<float>(c + 2);   // 180°, 270°, 360°, 450°
        for (int i = 0; i <= seg; ++i) {
            const float a = start + kHalfPi * static_cast<float>(i) / static_cast<float>(seg);
            out.push_back(centers[c] + glm::vec2(std::cos(a), std::sin(a)) * r);
        }
    }
}

int segmentsFor(float radius) {
    return std::clamp(static_cast<int>(std::round(radius * 0.4f)), 2, 14);
}

MeshVertex vertex(const glm::vec2& p, std::uint32_t color) {
    MeshVertex v{};
    v.position = { p.x, p.y, 0.f };
    v.uv = { 0.5f, 0.5f };
    v.color = color;
    return v;
}

// İki eş çevre arasına halka (iç rengi → dış rengi).
void ring(const std::vector<glm::vec2>& inner, const std::vector<glm::vec2>& outer,
          std::uint32_t innerColor, std::uint32_t outerColor) {
    const std::uint32_t base = static_cast<std::uint32_t>(g_vertices.size());
    const std::uint32_t n = static_cast<std::uint32_t>(inner.size());
    for (std::uint32_t i = 0; i < n; ++i) {
        g_vertices.push_back(vertex(inner[i], innerColor));
        g_vertices.push_back(vertex(outer[i], outerColor));
    }
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::uint32_t j = (i + 1) % n;
        const std::uint32_t a = base + i * 2, b = a + 1, c = base + j * 2 + 1, d = base + j * 2;
        g_indices.insert(g_indices.end(), { a, b, c, a, c, d });
    }
}

void flush() {
    if (g_indices.empty()) return;
    Renderer2D::drawMesh(g_vertices.data(), g_vertices.size(), g_indices.data(), g_indices.size(),
                         Renderer2D::getWhiteTextureID());
    g_vertices.clear();
    g_indices.clear();
}

// Dolu, yuvarlak köşeli kutu + kenar yumuşatma; isteğe bağlı çerçeve.
void roundedBox(glm::vec2 mn, glm::vec2 mx, float radius, const glm::vec4& fill,
                float border = 0.f, const glm::vec4& borderColor = glm::vec4(0.f)) {
    if (mx.x - mn.x <= 0.f || mx.y - mn.y <= 0.f) return;
    const int seg = segmentsFor(radius + kFeather);
    const bool hasFill = fill.a > 0.f;
    const bool hasBorder = border > 0.f && borderColor.a > 0.f;
    if (!hasFill && !hasBorder) return;
    // Dolgu: merkezden yelpaze.
    perimeter(g_outer, mn, mx, radius, seg);
    if (hasFill) {
        const std::uint32_t c = packRGBA8(fill);
        const std::uint32_t base = static_cast<std::uint32_t>(g_vertices.size());
        g_vertices.push_back(vertex((mn + mx) * 0.5f, c));
        const std::uint32_t n = static_cast<std::uint32_t>(g_outer.size());
        for (const glm::vec2& p : g_outer) g_vertices.push_back(vertex(p, c));
        for (std::uint32_t i = 0; i < n; ++i)
            g_indices.insert(g_indices.end(), { base, base + 1 + i, base + 1 + (i + 1) % n });
    }
    if (hasBorder) {
        perimeter(g_inner, mn + border, mx - border, std::max(0.f, radius - border), seg);
        const std::uint32_t c = packRGBA8(borderColor);
        ring(g_inner, g_outer, c, c);
    }
    // Dış kenar: son rengin saydama geçişi (çentiksiz kenar).
    const glm::vec4 edge = hasBorder ? borderColor : fill;
    perimeter(g_inner, mn - kFeather, mx + kFeather, radius + kFeather, seg);
    ring(g_outer, g_inner, packRGBA8(edge), packRGBA8({ edge.r, edge.g, edge.b, 0.f }));
}

// Kutunun dışında halka (odak çerçevesi).
void outline(glm::vec2 mn, glm::vec2 mx, float radius, float gap, float width, const glm::vec4& color) {
    const int seg = segmentsFor(radius + gap + width);
    perimeter(g_inner, mn - gap, mx + gap, radius + gap, seg);
    perimeter(g_outer, mn - gap - width, mx + gap + width, radius + gap + width, seg);
    const std::uint32_t c = packRGBA8(color);
    ring(g_inner, g_outer, c, c);
    std::vector<glm::vec2> feather;
    perimeter(feather, mn - gap - width - kFeather, mx + gap + width + kFeather,
              radius + gap + width + kFeather, seg);
    ring(g_outer, feather, c, packRGBA8({ color.r, color.g, color.b, 0.f }));
}

glm::vec2 textureSize(unsigned texture) {
    int w = 1, h = 1;
    if (texture != 0)
        if (GraphicsDevice* dev = RHI::device()) dev->getTextureSize(texture, w, h);
    return { static_cast<float>(std::max(w, 1)), static_cast<float>(std::max(h, 1)) };
}

// Resimli zemin: 9 dilim (paylar resim pikseli, ölçekle büyür) ya da gerilmiş.
void texturedBox(unsigned texture, glm::vec2 mn, glm::vec2 mx, const glm::vec4& slice,
                 float scale, const glm::vec4& color) {
    flush();   // çizim sırası: önceki kutular resmin altında kalsın
    const glm::vec2 size = mx - mn;
    if (size.x <= 0.f || size.y <= 0.f) return;
    if (slice == glm::vec4(0.f)) {
        Renderer2D::drawSpriteFast({ (mn + mx) * 0.5f, 0.f }, size, texture, color);
        return;
    }
    const glm::vec2 tex = textureSize(texture);
    float L = slice.x * scale, B = slice.y * scale, R = slice.z * scale, T = slice.w * scale;
    if (L + R > size.x) { const float k = size.x / (L + R); L *= k; R *= k; }
    if (B + T > size.y) { const float k = size.y / (B + T); B *= k; T *= k; }
    const float xs[4] = { mn.x, mn.x + L, mx.x - R, mx.x };
    const float ys[4] = { mn.y, mn.y + B, mx.y - T, mx.y };
    // Doku y'si aşağı: alt pay doku satırlarının sonundadır.
    const float us[4] = { 0.f, slice.x / tex.x, 1.f - slice.z / tex.x, 1.f };
    const float vs[4] = { 1.f, 1.f - slice.y / tex.y, slice.w / tex.y, 0.f };
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i) {
            const float w = xs[i + 1] - xs[i], h = ys[j + 1] - ys[j];
            if (w <= 0.f || h <= 0.f) continue;
            Renderer2D::drawSpriteFast({ (xs[i] + xs[i + 1]) * 0.5f, (ys[j] + ys[j + 1]) * 0.5f, 0.f },
                                       { w, h }, texture, color, { us[i], vs[j] },
                                       { us[i + 1] - us[i], vs[j + 1] - vs[j] });
        }
}

void styledBox(UIStyle& style, glm::vec2 mn, glm::vec2 mx, float scale, float alpha = 1.f) {
    if (!style.texturePath.empty() && style.textureID == 0)
        style.textureID = AssetManager::loadTexture(style.texturePath);
    glm::vec4 color = style.color;
    color.a *= alpha;
    if (style.textureID != 0) {
        texturedBox(style.textureID, mn, mx, style.slice, scale, color);
        return;
    }
    glm::vec4 border = style.borderColor;
    border.a *= alpha;
    roundedBox(mn, mx, style.cornerRadius * scale, color, style.borderWidth * scale, border);
}

// Yazı kutuya hizalı (piksel uzayı). wrap: kutu genişliğinde satırlara bölünür;
// rich: zengin metin etiketleri; fit: kutuya sığmayan yazı küçültülür (C1.7).
void alignedText(const std::string& path, float fontSize, float scale, const std::string& rawText,
                 glm::vec2 mn, glm::vec2 mx, UIAlign h, UIAlign v, const glm::vec4& color,
                 bool wrap = false, bool rich = false, bool fit = false) {
    if (rawText.empty() || color.a <= 0.f) return;
    Font* font = UI::fontFor(path, fontSize, scale);
    if (!font) return;
    const std::string& text = Localization::translate(rawText);
    const std::vector<RichText::Span> spans = RichText::parse(text, color, rich);
    const float boxW = std::max(1.f, mx.x - mn.x), boxH = std::max(1.f, mx.y - mn.y);
    float k = 1.f;   // yazının ölçeği (SDF: küçültmede de keskin)
    RichText::Block block = RichText::layout(*font, spans, k, wrap ? boxW : 0.f, &UI::richImageAspect);
    for (int i = 0; fit && i < 16 && (block.width > boxW + 0.5f || block.height > boxH + 0.5f); ++i) {
        // Tek satırda oran doğrudan bulunur; kaydırılan yazıda satır sayısı değiştiği için adım adım.
        const float need = std::min(boxW / std::max(block.width, 1.f), boxH / std::max(block.height, 1.f));
        k *= wrap ? std::min(0.92f, std::max(need, 0.5f)) : std::min(need, 0.98f);
        block = RichText::layout(*font, spans, k, wrap ? boxW : 0.f, &UI::richImageAspect);
    }
    flush();
    const float total = block.height;
    const float top = v == UIAlign::End ? mx.y : (v == UIAlign::Center ? (mn.y + mx.y + total) * 0.5f
                                                                       : mn.y + total);
    const float align = h == UIAlign::Begin ? 0.f : (h == UIAlign::Center ? 0.5f : 1.f);
    // Piksele oturtulur: küçük yazı bulanıklaşmasın.
    RichText::draw(*font, block, { mn.x + (boxW - block.width) * align, top }, k, align,
                   &UI::richImageTexture, 1.f, /*pixelSnap=*/true);
}

// Kalın çizgi (onay işareti).
void thickLine(glm::vec2 a, glm::vec2 b, float width, const glm::vec4& color) {
    const glm::vec2 d = b - a;
    const float len = glm::length(d);
    if (len <= 0.f) return;
    Renderer2D::drawSpriteRotated({ (a + b) * 0.5f, 0.f }, { len + width * 0.5f, width },
                                  std::atan2(d.y, d.x), Renderer2D::getWhiteTextureID(), color);
}

}  // namespace

bool UIRenderer::render(entt::registry& reg, int width, int height) {
    if (reg.view<UIRectComponent>().empty() || width <= 0 || height <= 0) return false;
    const glm::vec2 target{ static_cast<float>(width), static_cast<float>(height) };
    const float scale = UI::scaleFor(target);
    UI::layout(reg, target / scale, scale);
    std::vector<entt::entity> order;
    UI::collectDrawOrder(reg, order);
    if (order.empty()) return false;
    const UI::State& st = UI::state(reg);

    Renderer2D::beginScene(glm::ortho(0.f, target.x, 0.f, target.y, -1.f, 1.f));
    Renderer2D::setUnshaded(true);
    g_vertices.clear();
    g_indices.clear();
    const glm::vec4 kFocusDefault{ 0.40f, 0.80f, 0.98f, 1.f };

    // Kaydırma kutusunun içi makasla kırpılır (hedef pikseli, sol alt köken).
    GraphicsDevice* dev = RHI::device();
    int pxW = width, pxH = height;
    if (dev) dev->targetSize(dev->currentRenderTarget(), pxW, pxH);
    const float ratio = static_cast<float>(pxW) / static_cast<float>(width);
    bool scissorOn = false;
    glm::vec2 scissorMin{ 0.f }, scissorMax{ 0.f };
    auto applyClip = [&](const UIRectComponent& rc) {
        if (!dev) return;
        if (!rc.clipped) {
            if (!scissorOn) return;
            flush();
            Renderer2D::flush();
            dev->clearScissor();
            scissorOn = false;
            return;
        }
        if (scissorOn && rc.clipMin == scissorMin && rc.clipMax == scissorMax) return;
        flush();
        Renderer2D::flush();
        const glm::vec2 a = glm::floor(rc.clipMin * scale * ratio), b = glm::ceil(rc.clipMax * scale * ratio);
        dev->setScissor(static_cast<int>(a.x), static_cast<int>(a.y), static_cast<int>(std::max(0.f, b.x - a.x)),
                        static_cast<int>(std::max(0.f, b.y - a.y)));
        scissorOn = true;
        scissorMin = rc.clipMin;
        scissorMax = rc.clipMax;
    };

    for (entt::entity e : order) {
        auto& r = reg.get<UIRectComponent>(e);
        if (!r.shown) continue;
        // Kaydırma kutusunun tamamen dışında kalan nesne hiç çizilmez.
        if (r.clipped && (r.rectMax.x < r.clipMin.x || r.rectMin.x > r.clipMax.x ||
                          r.rectMax.y < r.clipMin.y || r.rectMin.y > r.clipMax.y))
            continue;
        applyClip(r);
        const glm::vec2 mn = r.rectMin * scale, mx = r.rectMax * scale;
        const bool focused = st.keyboardFocus && st.focused == e;
        // Tema (C1.8d): kontrolün varsayılanda kalan alanları temadan gelen bir kopyada.
        const UITheme* theme = UIThemes::forEntity(reg, e);
        const glm::vec4 accent = theme && theme->hasAccent ? theme->accent : kFocusDefault;
        auto themed = [&](auto* component, auto& storage) -> decltype(component) {
            if (!component || !theme) return component;
            storage = *component;
            UIThemes::apply(storage, *theme);
            return &storage;
        };
        UIPanelComponent panelT;
        UIProgressBarComponent progressT;
        UISliderComponent sliderT;
        UICheckBoxComponent checkT;
        UIButtonComponent buttonT;
        UILabelComponent labelT;
        UIDropdownComponent dropT;
        UITabsComponent tabsT;
        UILineEditComponent editT;

        if (auto* p = themed(reg.try_get<UIPanelComponent>(e), panelT)) styledBox(p->style, mn, mx, scale);

        if (auto* img = reg.try_get<UIImageComponent>(e)) {
            if (!img->texturePath.empty() && img->textureID == 0)
                img->textureID = AssetManager::loadTexture(img->texturePath);
            if (img->textureID != 0) {
                glm::vec2 size = mx - mn;
                if (img->keepAspect) {
                    const glm::vec2 tex = textureSize(img->textureID);
                    const float k = std::min(size.x / tex.x, size.y / tex.y);
                    size = tex * k;
                }
                flush();
                Renderer2D::drawSpriteFast({ (mn + mx) * 0.5f, 0.f }, size, img->textureID, img->color);
            }
        }

        if (auto* pb = themed(reg.try_get<UIProgressBarComponent>(e), progressT)) {
            styledBox(pb->background, mn, mx, scale);
            const float inset = std::max(2.f * scale, pb->background.borderWidth * scale);
            const glm::vec2 imn = mn + inset, imx = mx - inset;
            const float t = pb->ratio();
            if (t > 0.f && imx.x > imn.x && imx.y > imn.y) {
                glm::vec2 fmx = imx;
                if (pb->vertical) fmx.y = imn.y + (imx.y - imn.y) * t;
                else fmx.x = imn.x + (imx.x - imn.x) * t;
                roundedBox(imn, fmx, std::max(0.f, pb->background.cornerRadius * scale - inset),
                           pb->fillColor);
            }
            if (pb->showPercent) {
                const int pct = static_cast<int>(std::round(t * 100.f));
                alignedText(pb->fontPath, pb->fontSize, scale, "%" + std::to_string(pct), mn, mx,
                            UIAlign::Center, UIAlign::Center, pb->textColor);
            }
        }

        if (auto* s = themed(reg.try_get<UISliderComponent>(e), sliderT)) {
            const float alpha = s->disabled ? 0.45f : 1.f;
            const float h = mx.y - mn.y;
            const float knobR = std::min(h * 0.5f, 11.f * scale);
            const float trackH = std::max(4.f, 6.f * scale);
            const float cy = (mn.y + mx.y) * 0.5f;
            const float left = mn.x + knobR, right = mx.x - knobR;
            const float kx = left + (right - left) * s->ratio();
            auto withAlpha = [alpha](glm::vec4 c) { c.a *= alpha; return c; };
            roundedBox({ left, cy - trackH * 0.5f }, { right, cy + trackH * 0.5f }, trackH * 0.5f,
                       withAlpha(s->trackColor));
            if (kx > left)
                roundedBox({ left, cy - trackH * 0.5f }, { kx, cy + trackH * 0.5f }, trackH * 0.5f,
                           withAlpha(s->fillColor));
            const float kr = knobR * (s->hovered && !s->disabled ? 1.12f : 1.f);
            if (focused) outline({ kx - kr, cy - kr }, { kx + kr, cy + kr }, kr, 2.f * scale,
                                 2.f * scale, accent);
            roundedBox({ kx - kr, cy - kr }, { kx + kr, cy + kr }, kr, withAlpha(s->knobColor),
                       1.f * scale, withAlpha({ 0.f, 0.f, 0.f, 0.25f }));
        }

        if (auto* c = themed(reg.try_get<UICheckBoxComponent>(e), checkT)) {
            const float alpha = c->disabled ? 0.45f : 1.f;
            const float box = std::min(c->fontSize * scale, mx.y - mn.y);
            const float cy = (mn.y + mx.y) * 0.5f;
            const glm::vec2 bmn{ mn.x, cy - box * 0.5f }, bmx{ mn.x + box, cy + box * 0.5f };
            const float radius = box * 0.22f;
            glm::vec4 frame{ 1.f, 1.f, 1.f, c->hovered && !c->disabled ? 0.55f : 0.28f };
            frame.a *= alpha;
            glm::vec4 fill = c->checked ? c->checkColor : c->boxColor;
            fill.a *= alpha;
            if (focused) outline(bmn, bmx, radius, 2.f * scale, 2.f * scale, accent);
            roundedBox(bmn, bmx, radius, fill, c->checked ? 0.f : 1.5f * scale, frame);
            if (c->checked) {
                flush();
                const float w = std::max(2.f, box * 0.13f);
                const glm::vec4 mark{ 0.06f, 0.08f, 0.11f, alpha };
                const glm::vec2 a = bmn + glm::vec2(0.24f, 0.52f) * box;
                const glm::vec2 m = bmn + glm::vec2(0.42f, 0.32f) * box;
                const glm::vec2 b = bmn + glm::vec2(0.77f, 0.70f) * box;
                thickLine(a, m, w, mark);
                thickLine(m, b, w, mark);
            }
            glm::vec4 tc = c->textColor;
            tc.a *= alpha;
            alignedText(c->fontPath, c->fontSize, scale, c->text,
                        { bmx.x + 10.f * scale, mn.y }, mx, UIAlign::Begin, UIAlign::Center, tc);
        }

        if (auto* b = themed(reg.try_get<UIButtonComponent>(e), buttonT)) {
            UIStyle* style = &b->normal;
            if (b->disabled) style = &b->disabledStyle;
            else if (b->held || (b->toggleMode && b->toggled)) style = &b->pressed;
            else if (b->hovered) style = &b->hover;
            if (focused) outline(mn, mx, style->cornerRadius * scale, 2.f * scale, 2.f * scale,
                                 b->focusColor);
            styledBox(*style, mn, mx, scale);
            glm::vec4 tc = b->textColor;
            if (b->disabled) tc.a *= 0.45f;
            // Basılıyken yazı bir piksel iner (dokunsal his).
            const glm::vec2 press{ 0.f, b->held ? -1.f * scale : 0.f };
            alignedText(b->fontPath, b->fontSize, scale, b->text, mn + press, mx + press,
                        UIAlign::Center, UIAlign::Center, tc);
        }

        if (auto* l = themed(reg.try_get<UILabelComponent>(e), labelT))
            alignedText(l->fontPath, l->fontSize, scale, l->text, mn, mx, l->hAlign, l->vAlign,
                        l->color, l->wrap, l->rich, l->fit);

        if (auto* d = themed(reg.try_get<UIDropdownComponent>(e), dropT)) {
            const float alpha = d->disabled ? 0.45f : 1.f;
            glm::vec4 box = (d->hovered || d->open) && !d->disabled ? d->hoverColor : d->boxColor;
            box.a *= alpha;
            const float radius = d->cornerRadius * scale;
            if (focused) outline(mn, mx, radius, 2.f * scale, 2.f * scale, accent);
            roundedBox(mn, mx, radius, box, 1.f * scale, { 1.f, 1.f, 1.f, 0.12f * alpha });
            const std::vector<std::string> items = d->itemList();
            glm::vec4 tc = d->textColor;
            tc.a *= alpha;
            const float arrow = d->fontSize * 0.32f * scale;
            const glm::vec2 textMax{ mx.x - arrow * 2.f - 14.f * scale, mx.y };
            if (d->selected >= 0 && d->selected < static_cast<int>(items.size()))
                alignedText(d->fontPath, d->fontSize, scale, items[static_cast<std::size_t>(d->selected)],
                            { mn.x + 14.f * scale, mn.y }, textMax, UIAlign::Begin, UIAlign::Center, tc);
            // Ok: açıkken yukarı bakar.
            flush();
            const glm::vec2 c{ mx.x - 14.f * scale - arrow, (mn.y + mx.y) * 0.5f };
            const float dy = d->open ? -arrow * 0.5f : arrow * 0.5f;
            const float w = std::max(1.5f, 2.f * scale);
            thickLine({ c.x - arrow, c.y + dy }, { c.x, c.y - dy }, w, tc);
            thickLine({ c.x, c.y - dy }, { c.x + arrow, c.y + dy }, w, tc);
        }

        if (auto* tabs = themed(reg.try_get<UITabsComponent>(e), tabsT)) {
            const float radius = 6.f * scale;
            for (std::size_t i = 0; i < tabs->tabRects.size(); ++i) {
                const glm::vec4& t = tabs->tabRects[i];
                const bool active = static_cast<int>(i) == tabs->current;
                const glm::vec4 col = active ? tabs->activeColor
                                             : (static_cast<int>(i) == tabs->hoveredTab ? tabs->hoverColor : tabs->tabColor);
                const glm::vec2 tmn = glm::vec2(t.x, t.y) * scale, tmx = glm::vec2(t.z, t.w) * scale;
                roundedBox(tmn, { tmx.x, tmx.y }, radius, col);
                if (active) roundedBox({ tmn.x + radius, tmn.y }, { tmx.x - radius, tmn.y + std::max(2.f, 2.5f * scale) }, 0.f,
                                       accent);
                if (focused && active) outline(tmn, tmx, radius, 2.f * scale, 2.f * scale, accent);
                glm::vec4 tc = tabs->textColor;
                if (!active) tc.a *= 0.7f;
                alignedText(tabs->fontPath, tabs->fontSize, scale, tabs->titles[i], tmn, tmx, UIAlign::Center,
                            UIAlign::Center, tc);
            }
            // Sekmelerin altında ince ayraç.
            flush();
            const float barBottom = (r.rectMax.y - tabs->tabHeight) * scale;
            roundedBox({ mn.x, barBottom - 1.f * scale }, { mx.x, barBottom }, 0.f, { 1.f, 1.f, 1.f, 0.10f });
        }

        if (auto* le = themed(reg.try_get<UILineEditComponent>(e), editT)) {
            const float alpha = le->disabled ? 0.45f : 1.f;
            const float radius = le->cornerRadius * scale;
            glm::vec4 box = le->boxColor, border = le->editing ? le->focusColor : le->borderColor;
            box.a *= alpha;
            border.a *= alpha;
            if (focused && !le->editing) outline(mn, mx, radius, 2.f * scale, 2.f * scale, le->focusColor);
            roundedBox(mn, mx, radius, box, (le->editing ? 2.f : 1.f) * scale, border);
            Font* font = UI::fontFor(le->fontPath, le->fontSize, scale);
            if (font) {
                // Yazı kutunun içine kırpılır (kaydırma kutusundaysa onunla kesişir).
                const float pad = UI::kLineEditPadding * scale;
                UIRectComponent inner = r;
                const glm::vec2 innerMin{ r.rectMin.x + UI::kLineEditPadding * 0.5f, r.rectMin.y };
                const glm::vec2 innerMax{ r.rectMax.x - UI::kLineEditPadding * 0.5f, r.rectMax.y };
                inner.clipMin = r.clipped ? glm::max(r.clipMin, innerMin) : innerMin;
                inner.clipMax = r.clipped ? glm::min(r.clipMax, innerMax) : innerMax;
                inner.clipped = true;
                applyClip(inner);
                const float lineH = font->getLineHeight();
                const float top = std::round((mn.y + mx.y + lineH) * 0.5f);
                const float x0 = std::round(mn.x + pad - le->scrollX);
                std::size_t caret = 0;
                const std::string shown = UI::lineEditDisplay(*le, caret);
                const std::string& composing = le->editing ? Input::textComposition() : std::string();
                if (shown.empty() && composing.empty()) {
                    glm::vec4 pc = le->placeholderColor;
                    pc.a *= alpha;
                    if (!le->placeholder.empty())
                        Renderer2D::drawText(*font, Localization::translate(le->placeholder), { x0, top }, pc, 1.f);
                } else {
                    glm::vec4 tc = le->textColor;
                    tc.a *= alpha;
                    const std::string before = shown.substr(0, caret), after = shown.substr(caret);
                    float x = x0;
                    Renderer2D::drawText(*font, before, { x, top }, tc, 1.f);
                    x += font->measureWidth(before);
                    if (!composing.empty()) {   // IME: onaylanmamış yazı altı çizili
                        glm::vec4 cc = tc;
                        cc.a *= 0.75f;
                        Renderer2D::drawText(*font, composing, { x, top }, cc, 1.f);
                        const float w = font->measureWidth(composing);
                        flush();
                        roundedBox({ x, top - lineH }, { x + w, top - lineH + std::max(1.f, scale) }, 0.f, cc);
                        x += w;
                    }
                    Renderer2D::drawText(*font, after, { x, top }, tc, 1.f);
                }
                if (le->editing) {   // imleç: yarım saniyede bir yanıp söner
                    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
                    if (std::fmod(now - le->blinkStart, 1.06) < 0.53) {
                        float cx = x0 + font->measureWidth(shown.substr(0, caret));
                        if (!composing.empty()) cx += font->measureWidth(composing);
                        flush();
                        const float h = lineH * 0.9f;
                        const float cy = (mn.y + mx.y) * 0.5f;
                        roundedBox({ std::round(cx), cy - h * 0.5f }, { std::round(cx) + std::max(1.5f, 1.5f * scale), cy + h * 0.5f },
                                   0.f, le->textColor);
                    }
                }
                flush();
                applyClip(r);
            }
        }
    }

    // ── Kaydırma çubukları: içeriğin üstünde (kutunun kendi kırpmasıyla) ──
    for (entt::entity e : order) {
        const auto* sc = reg.try_get<UIScrollComponent>(e);
        const auto& r = reg.get<UIRectComponent>(e);
        if (!sc || !r.shown) continue;
        applyClip(r);
        for (int axis = 0; axis < 2; ++axis) {
            glm::vec2 tmn, tmx, hmn, hmx;
            if (!UI::scrollBar(r, *sc, axis, tmn, tmx, hmn, hmx)) continue;
            const float radius = sc->barWidth * 0.5f * scale;
            glm::vec4 track = sc->barColor;
            track.a *= 0.25f;
            roundedBox(tmn * scale, tmx * scale, radius, track);
            glm::vec4 thumb = sc->barColor;
            if (sc->dragAxis == axis) thumb.a = std::min(1.f, thumb.a * 1.8f);
            roundedBox(hmn * scale, hmx * scale, radius, thumb);
        }
    }
    flush();
    if (scissorOn && dev) {
        Renderer2D::flush();
        dev->clearScissor();
    }

    // ── Açık açılır liste: en üstte, kırpılmadan ─────────────────────────
    if (st.openDropdown != entt::null && reg.valid(st.openDropdown)) {
        UIDropdownComponent dropTheme;
        const auto* d0 = reg.try_get<UIDropdownComponent>(st.openDropdown);
        const auto* d = d0 ? &UIThemes::themed(reg, st.openDropdown, *d0, dropTheme) : nullptr;
        const auto* dr = reg.try_get<UIRectComponent>(st.openDropdown);
        if (d && dr && dr->shown) {
            glm::vec2 lmn, lmx;
            float rowH = 0.f;
            UI::dropdownList(*dr, *d, st.rootSize, lmn, lmx, rowH);
            const float radius = d->cornerRadius * scale;
            roundedBox(lmn * scale, lmx * scale, radius, d->listColor, 1.f * scale, { 1.f, 1.f, 1.f, 0.14f });
            const std::vector<std::string> items = d->itemList();
            for (std::size_t i = 0; i < items.size(); ++i) {
                const float top = lmx.y - 4.f - rowH * static_cast<float>(i);
                const glm::vec2 rmn{ lmn.x + 4.f, top - rowH }, rmx{ lmx.x - 4.f, top };
                if (static_cast<int>(i) == d->highlighted)
                    roundedBox(rmn * scale, rmx * scale, std::max(0.f, radius - 2.f * scale), d->highlightColor);
                glm::vec4 tc = d->textColor;
                if (static_cast<int>(i) == d->selected) tc = glm::mix(tc, glm::vec4(glm::vec3(d->highlightColor), 1.f), 0.5f);
                alignedText(d->fontPath, d->fontSize, scale, items[i], { (rmn.x + 10.f) * scale, rmn.y * scale },
                            rmx * scale, UIAlign::Begin, UIAlign::Center, tc);
            }
            flush();
        }
    }

    // ── İpucu: fareden biraz aşağıda, ekranın içinde ─────────────────────
    if (st.tipVisible && reg.valid(st.tipFor)) {
        const auto* tr = reg.try_get<UIRectComponent>(st.tipFor);
        float fontSize = 20.f;
        const std::string fontPath = tr && tr->shown ? UI::tooltipFont(reg, st.tipFor, fontSize) : std::string();
        Font* font = fontPath.empty() ? nullptr : UI::fontFor(fontPath, std::max(12.f, fontSize * 0.75f), scale);
        if (font) {
            const std::string& text = Localization::translate(tr->tooltip);
            const RichText::Block block = RichText::layout(*font, RichText::parse(text, glm::vec4(1.f), false), 1.f,
                                                           320.f * scale);
            const glm::vec2 pad = glm::vec2(10.f, 6.f) * scale;
            const glm::vec2 size{ block.width + pad.x * 2.f, block.height + pad.y * 2.f };
            glm::vec2 at = st.tipAt * scale + glm::vec2(14.f, -22.f) * scale;   // sol üst köşe
            at.x = std::clamp(at.x, 0.f, std::max(0.f, target.x - size.x));
            at.y = std::clamp(at.y, size.y, target.y);
            roundedBox({ at.x, at.y - size.y }, { at.x + size.x, at.y }, 6.f * scale, { 0.07f, 0.08f, 0.11f, 0.96f },
                       1.f * scale, { 1.f, 1.f, 1.f, 0.14f });
            flush();
            RichText::draw(*font, block, at + glm::vec2(pad.x, -pad.y), 1.f, 0.f, {}, 1.f, /*pixelSnap=*/true);
        }
    }
    flush();
    Renderer2D::endScene();
    return true;
}
