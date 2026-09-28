#include "Renderer/Font.h"
#include "Renderer/Renderer2D.h"
#include <fstream>
#include <vector>

// stb_truetype — tek header, tek TU'da STB_TRUETYPE_IMPLEMENTATION tanımla
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

Font::~Font() {
    if (m_atlasTexture) {
        Renderer2D::destroyTexture(m_atlasTexture);
        m_atlasTexture = 0;
    }
}

bool Font::loadFromFile(const std::string& path, float pixelHeight) {
    // TTF dosyasını oku
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        LOG_ERROR("Font file not found: " << path);
        return false;
    }

    std::streamsize size = file.tellg();
    file.seekg(0, std::ios::beg);
    std::vector<unsigned char> fontBuffer(size);
    if (!file.read(reinterpret_cast<char*>(fontBuffer.data()), size)) {
        LOG_ERROR("Failed to read font file: " << path);
        return false;
    }

    // Atlas bitmap (grayscale)
    std::vector<unsigned char> atlasPixels(m_atlasSize * m_atlasSize, 0);

    // stb_truetype ile glyph'leri atlasa bake et
    stbtt_bakedchar bakedChars[NUM_CHARS];
    int result = stbtt_BakeFontBitmap(
        fontBuffer.data(), 0,
        pixelHeight,
        atlasPixels.data(), m_atlasSize, m_atlasSize,
        FIRST_CHAR, NUM_CHARS,
        bakedChars
    );
    if (result <= 0) {
        LOG_WARN("Font atlas may be too small, some glyphs missing");
    }

    // Line metrics
    stbtt_fontinfo info;
    stbtt_InitFont(&info, fontBuffer.data(), 0);
    int ascent, descent, lineGap;
    stbtt_GetFontVMetrics(&info, &ascent, &descent, &lineGap);
    float scale = stbtt_ScaleForPixelHeight(&info, pixelHeight);
    m_ascent = ascent * scale;
    m_lineHeight = (ascent - descent + lineGap) * scale;

    // Glyph bilgilerini bizim struct'a kopyala + UV hesapla
    for (int i = 0; i < NUM_CHARS; i++) {
        const stbtt_bakedchar& bc = bakedChars[i];
        GlyphInfo& g = m_glyphs[i];

        g.uv0 = { bc.x0 / (float)m_atlasSize, bc.y0 / (float)m_atlasSize };
        g.uv1 = { bc.x1 / (float)m_atlasSize, bc.y1 / (float)m_atlasSize };
        g.size = { (float)(bc.x1 - bc.x0), (float)(bc.y1 - bc.y0) };
        g.offset = { bc.xoff, bc.yoff };
        g.advance = bc.xadvance;
    }

    // Atlas'ı RGBA'ya genişlet — her piksel (255, 255, 255, alpha).
    // Swizzle kullanmak yerine bu yaklaşım tüm sürücülerde çalışır.
    std::vector<unsigned char> rgbaPixels(m_atlasSize * m_atlasSize * 4);
    for (int i = 0; i < m_atlasSize * m_atlasSize; i++) {
        rgbaPixels[i * 4 + 0] = 255;
        rgbaPixels[i * 4 + 1] = 255;
        rgbaPixels[i * 4 + 2] = 255;
        rgbaPixels[i * 4 + 3] = atlasPixels[i]; // alpha = stb'nin ürettiği grayscale
    }

    // GPU dokusu — RGBA8. Glyph kenarlarının bulanmaması için mipmap yok,
    // iki yönde de bilinear filtreleme kullanılır.
    m_atlasTexture = Renderer2D::createTexture(rgbaPixels.data(),
                                               m_atlasSize, m_atlasSize, 4,
                                               TextureFilter::Linear);
    if (!m_atlasTexture) {
        LOG_ERROR("Font atlası GPU'ya yüklenemedi: " << path);
        return false;
    }

    LOG_INFO("Font loaded: " << path << " (size " << pixelHeight
        << "px, atlas " << m_atlasSize << "x" << m_atlasSize << ")");
    return true;
}

const GlyphInfo* Font::getGlyph(char c) const {
    int idx = (int)c - FIRST_CHAR;
    if (idx < 0 || idx >= NUM_CHARS) return nullptr;
    return &m_glyphs[idx];
}

float Font::measureWidth(const std::string& text) const {
    float width = 0.f;
    for (char c : text) {
        if (const GlyphInfo* g = getGlyph(c)) {
            width += g->advance;
        }
    }
    return width;
}