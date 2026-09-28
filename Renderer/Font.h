#pragma once
#include <string>
#include <vector>
#include <glm/glm.hpp>
#include "Core/Types.h"

// ══════════════════════════════════════════════════════════════════════════════
//  Font — stb_truetype ile TTF dosyasından bitmap atlas üretir
//
//  Kullanım:
//    Font font;
//    font.loadFromFile("arial.ttf", 32.0f);
//    TextRenderer::drawText(font, "Merhaba", {100, 100}, {1,1,1,1});
// ══════════════════════════════════════════════════════════════════════════════

struct GlyphInfo {
    glm::vec2 uv0;        // Atlas'ta sol-alt UV
    glm::vec2 uv1;        // Sağ-üst UV
    glm::vec2 size;       // Piksel boyutu
    glm::vec2 offset;     // Baseline'dan offset
    float     advance;    // Bir sonraki karaktere ilerleme
};

class Font {
public:
    Font() = default;
    ~Font();

    // TTF dosyasını yükle, verilen piksel yüksekliğinde atlas üret.
    // ASCII 32-126 arası karakterleri hazırlar.
    bool loadFromFile(const std::string& path, float pixelHeight = 32.f);

    const GlyphInfo* getGlyph(char c) const;

    unsigned int getAtlasTexture() const { return m_atlasTexture; }
    float        getLineHeight()   const { return m_lineHeight; }
    float        getAscent()       const { return m_ascent; }
    int          getAtlasSize()    const { return m_atlasSize; }

    // Bir metnin toplam genişliği (layout hesapları için)
    float measureWidth(const std::string& text) const;

private:
    unsigned int m_atlasTexture = 0;
    int          m_atlasSize    = 512;
    float        m_lineHeight   = 0.f;
    float        m_ascent       = 0.f;

    // ASCII 32..126 (95 glyph)
    static constexpr int FIRST_CHAR = 32;
    static constexpr int NUM_CHARS  = 95;
    GlyphInfo m_glyphs[NUM_CHARS];
};
