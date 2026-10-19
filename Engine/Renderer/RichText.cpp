#include "Renderer/RichText.h"
#include "Renderer/Font.h"
#include "Renderer/Renderer2D.h"
#include "RHI/GraphicsDevice.h"
#include "Core/Utf8.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace RichText {

namespace {

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (c >= 'a' && c <= 'f') return 10 + c - 'a';
    return -1;
}

bool parseColor(std::string s, glm::vec4& out) {
    s.erase(std::remove_if(s.begin(), s.end(), [](unsigned char c) { return std::isspace(c) || c == '"'; }), s.end());
    if (!s.empty() && s[0] == '#') {
        const std::string h = s.substr(1);
        std::vector<int> d;
        for (char c : h) {
            const int v = hexDigit(c);
            if (v < 0) return false;
            d.push_back(v);
        }
        auto byte = [&](int i) { return static_cast<float>(d[i] * 16 + d[i + 1]) / 255.f; };
        if (d.size() == 3) { out = { d[0] / 15.f, d[1] / 15.f, d[2] / 15.f, 1.f }; return true; }
        if (d.size() == 4) { out = { d[0] / 15.f, d[1] / 15.f, d[2] / 15.f, d[3] / 15.f }; return true; }
        if (d.size() == 6) { out = { byte(0), byte(2), byte(4), 1.f }; return true; }
        if (d.size() == 8) { out = { byte(0), byte(2), byte(4), byte(6) }; return true; }
        return false;
    }
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    struct Named { const char* name; glm::vec4 color; };
    static const Named kNames[] = {
        { "white", { 1.f, 1.f, 1.f, 1.f } },     { "black", { 0.f, 0.f, 0.f, 1.f } },
        { "red", { 0.95f, 0.26f, 0.21f, 1.f } },  { "green", { 0.30f, 0.80f, 0.35f, 1.f } },
        { "blue", { 0.25f, 0.55f, 0.98f, 1.f } }, { "yellow", { 1.f, 0.86f, 0.25f, 1.f } },
        { "orange", { 1.f, 0.60f, 0.15f, 1.f } }, { "gray", { 0.6f, 0.6f, 0.62f, 1.f } },
        { "grey", { 0.6f, 0.6f, 0.62f, 1.f } },   { "cyan", { 0.30f, 0.90f, 0.95f, 1.f } },
        { "purple", { 0.70f, 0.45f, 0.95f, 1.f } }, { "pink", { 1.f, 0.55f, 0.75f, 1.f } },
        { "gold", { 1.f, 0.80f, 0.30f, 1.f } },
    };
    for (const Named& n : kNames)
        if (s == n.name) { out = n.color; return true; }
    return false;
}

std::string trimmed(const std::string& s) {
    const auto b = s.find_first_not_of(" \t");
    if (b == std::string::npos) return {};
    const auto e = s.find_last_not_of(" \t");
    return s.substr(b, e - b + 1);
}

bool sameStyle(const Span& a, const Span& b) {
    return a.image.empty() && b.image.empty() && a.bold == b.bold && a.color == b.color;
}

// Kalın yazının ikinci çiziminin kayması (satır yüksekliğine oranla).
float boldOffset(const Font& font, float scale) { return std::max(0.5f, font.getLineHeight() * scale * 0.035f); }

float spanWidth(const Font& font, const Span& s, float scale, float lineH, const ImageAspect& aspect) {
    if (!s.image.empty()) {
        const float a = aspect ? aspect(s.image) : 1.f;
        return lineH * 0.86f * (a > 0.f ? a : 1.f) + lineH * 0.08f;
    }
    if (s.text.empty()) return 0.f;
    return font.measureWidth(s.text) * scale + (s.bold ? boldOffset(font, scale) : 0.f);
}

} // namespace

std::vector<Span> parse(const std::string& text, const glm::vec4& baseColor, bool rich) {
    std::vector<Span> out;
    if (!rich) {
        if (!text.empty()) out.push_back({ text, {}, baseColor, false });
        return out;
    }
    std::vector<glm::vec4> colors{ baseColor };
    int bold = 0;
    std::string current;
    auto flush = [&] {
        if (current.empty()) return;
        out.push_back({ current, {}, colors.back(), bold > 0 });
        current.clear();
    };
    std::size_t i = 0;
    while (i < text.size()) {
        if (text[i] != '[') { current += text[i++]; continue; }
        if (i + 1 < text.size() && text[i + 1] == '[') { current += '['; i += 2; continue; }
        const std::size_t close = text.find(']', i);
        if (close == std::string::npos) { current += text.substr(i); break; }
        const std::string tag = text.substr(i + 1, close - i - 1);
        bool handled = true;
        if (tag == "b") { flush(); ++bold; }
        else if (tag == "/b") { flush(); bold = std::max(0, bold - 1); }
        else if (tag == "/color") { flush(); if (colors.size() > 1) colors.pop_back(); }
        else if (tag.rfind("color=", 0) == 0) {
            glm::vec4 c;
            if (parseColor(tag.substr(6), c)) {
                flush();
                c.a *= baseColor.a;   // solan yazıda etiketli renk de solar
                colors.push_back(c);
            } else {
                handled = false;
            }
        } else if (tag == "img") {
            const std::size_t end = text.find("[/img]", close);
            if (end != std::string::npos) {
                flush();
                Span icon;
                icon.image = trimmed(text.substr(close + 1, end - close - 1));
                icon.color = { 1.f, 1.f, 1.f, baseColor.a };
                if (!icon.image.empty()) out.push_back(icon);
                i = end + 6;
                continue;
            }
            handled = false;
        } else {
            handled = false;
        }
        if (handled) { i = close + 1; continue; }
        current += text[i++];   // tanınmayan etiket olduğu gibi
    }
    flush();
    return out;
}

std::string plain(const std::vector<Span>& spans) {
    std::string s;
    for (const Span& span : spans) s += span.text;
    return s;
}

Block layout(const Font& font, const std::vector<Span>& spans, float scale, float maxWidth,
             const ImageAspect& aspect) {
    Block block;
    block.lineHeight = font.getLineHeight() * scale;
    if (spans.empty()) return block;
    const bool wrap = maxWidth > 0.f;
    const float lineH = block.lineHeight;

    Line line;
    float lineW = 0.f;
    bool paragraphStart = true;          // satır başındaki boşluklar (girinti) korunur
    std::vector<Span> pendingSpaces;     // kelimeler arası boşluk: sonraki kelime sığarsa eklenir
    float pendingW = 0.f;

    auto append = [&](const Span& s, float w) {
        if (!line.spans.empty() && sameStyle(line.spans.back(), s)) line.spans.back().text += s.text;
        else line.spans.push_back(s);
        lineW += w;
    };
    auto endLine = [&] {
        block.lines.push_back(std::move(line));
        line = Line{};
        lineW = 0.f;
        pendingSpaces.clear();
        pendingW = 0.f;
    };
    auto addWord = [&](const Span& word) {
        const float w = spanWidth(font, word, scale, lineH, aspect);
        const bool empty = line.spans.empty();
        if (!wrap || empty || lineW + pendingW + w <= maxWidth) {
            for (const Span& sp : pendingSpaces) append(sp, spanWidth(font, sp, scale, lineH, aspect));
            pendingSpaces.clear();
            pendingW = 0.f;
            if (wrap && w > maxWidth && word.image.empty() && lineW <= 0.f) {
                // Tek başına sığmayan kelime: harf harf bölünür.
                Span piece = word;
                piece.text.clear();
                for (std::size_t k = 0; k < word.text.size();) {
                    const std::size_t before = k;
                    Utf8::next(word.text, k);
                    Span next = piece;
                    next.text += word.text.substr(before, k - before);
                    if (!piece.text.empty() && spanWidth(font, next, scale, lineH, aspect) > maxWidth) {
                        append(piece, spanWidth(font, piece, scale, lineH, aspect));
                        endLine();
                        piece.text = word.text.substr(before, k - before);
                    } else {
                        piece = next;
                    }
                }
                append(piece, spanWidth(font, piece, scale, lineH, aspect));
            } else {
                append(word, w);
            }
        } else {
            endLine();
            append(word, w);
        }
        paragraphStart = false;
    };

    for (const Span& span : spans) {
        if (!span.image.empty()) { addWord(span); continue; }
        std::size_t i = 0;
        while (i < span.text.size()) {
            const char c = span.text[i];
            if (c == '\n') {
                endLine();
                paragraphStart = true;
                ++i;
                continue;
            }
            if (c == ' ' || c == '\t') {
                Span sp = span;
                sp.text = std::string(1, c);
                if (!wrap || paragraphStart) append(sp, spanWidth(font, sp, scale, lineH, aspect));
                else {
                    pendingSpaces.push_back(sp);
                    pendingW += spanWidth(font, sp, scale, lineH, aspect);
                }
                ++i;
                continue;
            }
            std::size_t end = span.text.find_first_of(" \t\n", i);
            if (end == std::string::npos) end = span.text.size();
            Span word = span;
            word.text = span.text.substr(i, end - i);
            addWord(word);
            i = end;
        }
    }
    endLine();

    // Satır genişlikleri birleşmiş parçalarla yeniden ölçülür (kerning dahil).
    for (Line& l : block.lines) {
        l.width = 0.f;
        for (const Span& s : l.spans) l.width += spanWidth(font, s, scale, lineH, aspect);
        block.width = std::max(block.width, l.width);
    }
    block.height = lineH * static_cast<float>(block.lines.size());
    return block;
}

void draw(const Font& font, const Block& block, glm::vec2 topLeft, float scale, float align,
          const ImageTexture& texture, float alpha, bool pixelSnap) {
    const float lineH = block.lineHeight;
    const float bold = boldOffset(font, scale);
    const ImageAspect noAspect;
    for (std::size_t i = 0; i < block.lines.size(); ++i) {
        const Line& line = block.lines[i];
        float x = topLeft.x + (block.width - line.width) * align;
        float y = topLeft.y - lineH * static_cast<float>(i);
        if (pixelSnap) {
            x = std::round(x);
            y = std::round(y);
        }
        for (const Span& s : line.spans) {
            if (!s.image.empty()) {
                const unsigned tex = texture ? texture(s.image) : 0u;
                float aspect = 1.f;
                int tw = 0, th = 0;
                if (tex && RHI::device() && RHI::device()->getTextureSize(tex, tw, th) && th > 0)
                    aspect = static_cast<float>(tw) / static_cast<float>(th);
                const float h = lineH * 0.86f, w = h * aspect;
                if (tex)
                    Renderer2D::drawSpriteFast({ x + lineH * 0.04f + w * 0.5f, y - lineH * 0.5f, 0.f }, { w, h },
                                               tex, { 1.f, 1.f, 1.f, s.color.a * alpha });
                x += w + lineH * 0.08f;
                continue;
            }
            glm::vec4 color = s.color;
            color.a *= alpha;
            Renderer2D::drawText(font, s.text, { x, y }, color, scale);
            if (s.bold) Renderer2D::drawText(font, s.text, { x + bold, y }, color, scale);
            x += spanWidth(font, s, scale, lineH, noAspect);
        }
    }
}

} // namespace RichText
