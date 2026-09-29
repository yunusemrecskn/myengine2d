#include "Renderer/Font.h"
#include "Renderer/Renderer2D.h"
#include "Core/Utf8.h"
#include <algorithm>
#include <fstream>
#include <vector>

// stb_truetype — tek header, tek TU'da STB_TRUETYPE_IMPLEMENTATION tanımla
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

struct Font::StbFont {
    std::vector<unsigned char> data;   // stbtt_fontinfo bu belleğe işaret eder
    stbtt_fontinfo info{};
};

namespace {

// Atlasa konan harfler. Fontta olmayanlar atlanır ("?" ile çizilir).
std::vector<int> wantedCodepoints() {
    std::vector<int> cps;
    auto range = [&](int first, int last) { for (int c = first; c <= last; ++c) cps.push_back(c); };
    range(0x20, 0x7E);      // ASCII
    range(0xA0, 0xFF);      // Latin-1 (é, ü, ß, ©, °, ½ ...)
    range(0x100, 0x17F);    // Latin Genişletilmiş-A (ş, ğ, ı, İ, ł, ő ...)
    range(0x2013, 0x2014);  // – —
    range(0x2018, 0x201E);  // ‘ ’ ‚ “ ” „
    range(0x2020, 0x2022);  // † ‡ •
    cps.push_back(0x2026);  // …
    range(0x2039, 0x203A);  // ‹ ›
    cps.push_back(0x20AC);  // €
    cps.push_back(0x20BA);  // ₺
    cps.push_back(0x2122);  // ™
    range(0x2190, 0x2193);  // ← ↑ → ↓
    return cps;
}

} // namespace

Font::Font() = default;

Font::~Font() {
    if (m_atlasTexture) {
        Renderer2D::destroyTexture(m_atlasTexture);
        m_atlasTexture = 0;
    }
}

bool Font::buildFromFile(const std::string& path, float pixelHeight) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        LOG_ERROR("Font file not found: " << path);
        return false;
    }
    const std::streamsize size = file.tellg();
    file.seekg(0, std::ios::beg);
    auto stb = std::make_unique<StbFont>();
    stb->data.resize(static_cast<std::size_t>(size));
    if (size <= 0 || !file.read(reinterpret_cast<char*>(stb->data.data()), size)) {
        LOG_ERROR("Failed to read font file: " << path);
        return false;
    }
    const int offset = stbtt_GetFontOffsetForIndex(stb->data.data(), 0);
    if (offset < 0 || !stbtt_InitFont(&stb->info, stb->data.data(), offset)) {
        LOG_ERROR("Not a valid TrueType/OpenType font: " << path);
        return false;
    }

    // Yalnız fontta gerçekten bulunan harfler paketlenir.
    std::vector<int> codepoints;
    for (int cp : wantedCodepoints())
        if (cp == '?' || stbtt_FindGlyphIndex(&stb->info, cp) != 0) codepoints.push_back(cp);

    // Atlas, bütün harfler sığana kadar büyür (büyük puntolar daha çok yer ister).
    std::vector<stbtt_packedchar> packed(codepoints.size());
    int atlasSize = 256;
    for (;; atlasSize *= 2) {
        if (atlasSize > 4096) {
            LOG_ERROR("Font atlası 4096 pikseli aştı: " << path << " (" << pixelHeight << "px)");
            return false;
        }
        m_atlasPixels.assign(static_cast<std::size_t>(atlasSize) * atlasSize, 0);
        stbtt_pack_context pc;
        if (!stbtt_PackBegin(&pc, m_atlasPixels.data(), atlasSize, atlasSize, 0, 1, nullptr))
            return false;
        stbtt_pack_range range{};
        range.font_size = pixelHeight;
        range.array_of_unicode_codepoints = codepoints.data();
        range.num_chars = static_cast<int>(codepoints.size());
        range.chardata_for_range = packed.data();
        const int ok = stbtt_PackFontRanges(&pc, stb->data.data(), 0, &range, 1);
        stbtt_PackEnd(&pc);
        if (ok) break;
    }
    m_atlasSize = atlasSize;

    int ascent = 0, descent = 0, lineGap = 0;
    stbtt_GetFontVMetrics(&stb->info, &ascent, &descent, &lineGap);
    m_scale = stbtt_ScaleForPixelHeight(&stb->info, pixelHeight);
    m_ascent = ascent * m_scale;
    m_lineHeight = (ascent - descent + lineGap) * m_scale;

    m_glyphs.clear();
    m_kernCache.clear();
    const float inv = 1.f / static_cast<float>(atlasSize);
    for (std::size_t i = 0; i < codepoints.size(); ++i) {
        const stbtt_packedchar& pc = packed[i];
        GlyphInfo g;
        g.uv0 = { pc.x0 * inv, pc.y0 * inv };
        g.uv1 = { pc.x1 * inv, pc.y1 * inv };
        g.size = { static_cast<float>(pc.x1 - pc.x0), static_cast<float>(pc.y1 - pc.y0) };
        g.offset = { pc.xoff, pc.yoff };
        g.advance = pc.xadvance;
        m_glyphs[static_cast<uint32_t>(codepoints[i])] = g;
    }
    // Map elemanlarının adresleri sabittir (yeniden boyutlanmada da).
    for (auto& ptr : m_ascii) ptr = nullptr;
    for (const auto& [cp, glyph] : m_glyphs)
        if (cp < 128) m_ascii[cp] = &glyph;
    const auto q = m_glyphs.find('?');
    m_fallback = q != m_glyphs.end() ? &q->second : nullptr;

    m_stb = std::move(stb);
    return true;
}

bool Font::loadFromFile(const std::string& path, float pixelHeight) {
    if (!buildFromFile(path, pixelHeight)) return false;

    // Atlas'ı RGBA'ya genişlet — her piksel (255, 255, 255, alpha).
    // Swizzle kullanmak yerine bu yaklaşım tüm sürücülerde çalışır.
    const std::size_t count = static_cast<std::size_t>(m_atlasSize) * m_atlasSize;
    std::vector<unsigned char> rgbaPixels(count * 4);
    for (std::size_t i = 0; i < count; i++) {
        rgbaPixels[i * 4 + 0] = 255;
        rgbaPixels[i * 4 + 1] = 255;
        rgbaPixels[i * 4 + 2] = 255;
        rgbaPixels[i * 4 + 3] = m_atlasPixels[i];   // alpha = stb'nin ürettiği gri ton
    }
    m_atlasPixels.clear();
    m_atlasPixels.shrink_to_fit();

    // GPU dokusu — RGBA8. Glyph kenarlarının bulanmaması için mipmap yok,
    // iki yönde de bilinear filtreleme kullanılır.
    m_atlasTexture = Renderer2D::createTexture(rgbaPixels.data(),
                                               m_atlasSize, m_atlasSize, 4,
                                               TextureFilter::Linear);
    if (!m_atlasTexture) {
        LOG_ERROR("Font atlası GPU'ya yüklenemedi: " << path);
        return false;
    }

    LOG_INFO("Font loaded: " << path << " (size " << pixelHeight << "px, "
             << m_glyphs.size() << " glyph, atlas " << m_atlasSize << "x" << m_atlasSize << ")");
    return true;
}

const GlyphInfo* Font::getGlyph(uint32_t codepoint) const {
    if (codepoint < 128) {
        if (const GlyphInfo* g = m_ascii[codepoint]) return g;
        return m_fallback;
    }
    const auto it = m_glyphs.find(codepoint);
    return it != m_glyphs.end() ? &it->second : m_fallback;
}

bool Font::hasGlyph(uint32_t codepoint) const {
    return m_glyphs.count(codepoint) != 0;
}

float Font::kerning(uint32_t left, uint32_t right) const {
    if (!m_stb || left == 0) return 0.f;
    const uint64_t key = (static_cast<uint64_t>(left) << 32) | right;
    const auto it = m_kernCache.find(key);
    if (it != m_kernCache.end()) return it->second;
    int advance = stbtt_GetCodepointKernAdvance(&m_stb->info, static_cast<int>(left),
                                                static_cast<int>(right));
    // stb_truetype GPOS tablosu varsa eski 'kern' tablosuna bakmaz; ama
    // GPOS'un uzantılı kayıtlarını okuyamaz (Arial gibi). Sonuç çıkmazsa eski
    // tabloya düşülür.
    if (advance == 0 && m_stb->info.kern) {
        advance = stbtt__GetGlyphKernInfoAdvance(
            &m_stb->info, stbtt_FindGlyphIndex(&m_stb->info, static_cast<int>(left)),
            stbtt_FindGlyphIndex(&m_stb->info, static_cast<int>(right)));
    }
    const float k = m_scale * static_cast<float>(advance);
    m_kernCache.emplace(key, k);
    return k;
}

float Font::measureWidth(const std::string& text) const {
    float widest = 0.f, width = 0.f;
    uint32_t prev = 0;
    for (std::size_t i = 0; i < text.size();) {
        const uint32_t cp = Utf8::next(text, i);
        if (cp == '\n') {
            widest = std::max(widest, width);
            width = 0.f;
            prev = 0;
            continue;
        }
        if (cp == '\t') {
            if (const GlyphInfo* space = getGlyph(' ')) width += space->advance * 4.f;
            prev = 0;
            continue;
        }
        if (const GlyphInfo* g = getGlyph(cp)) {
            width += kerning(prev, cp) + g->advance;
            prev = cp;
        }
    }
    return std::max(widest, width);
}
