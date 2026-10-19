#include "Renderer/Font.h"
#include "Core/VirtualFS.h"
#include "Renderer/Renderer2D.h"
#include "RHI/GraphicsDevice.h"
#include "Core/Utf8.h"
#include <algorithm>
#include <cstring>
#include <unordered_set>
#include <mutex>
#include <fstream>
#include <vector>

// stb_truetype — tek header, tek TU'da STB_TRUETYPE_IMPLEMENTATION tanımla
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb/stb_truetype.h"

struct Font::StbFont {
    std::vector<unsigned char> data;   // stbtt_fontinfo bu belleğe işaret eder
    stbtt_fontinfo info{};
};

// Mesafe alanı atlası: taban boyuttaki glyph'ler (piksel konumu ve kayması).
// Sonradan istenen harfler raf paketleyicinin kaldığı yerden eklenir (add).
struct Font::SdfAtlas {
    struct Glyph { int x = 0, y = 0, w = 0, h = 0; float xoff = 0.f, yoff = 0.f; };
    int width = 0, height = 0;
    std::vector<unsigned char> pixels;   // tek kanal (ekleme için saklanır)
    unsigned int texture = 0;
    int textureW = 0, textureH = 0;      // GPU'daki dokunun boyutu
    std::unordered_map<uint32_t, Glyph> glyphs;
    std::unordered_set<uint32_t> missing;   // fontta olmayan harfler (yeniden aranmaz)
    int colX = 1, penX = 1, penY = 1, rowH = 0;   // raf paketleyicinin imleci
    unsigned version = 0;                // boyut değişince artar (UV'ler yeniden hesaplanır)
    bool dirty = false;                  // CPU pikselleri GPU'dakinden yeni
    bool warnedFull = false;
    ~SdfAtlas() {
        if (texture) Renderer2D::destroyTexture(texture);
    }
    bool add(const stbtt_fontinfo& info, uint32_t cp);
    bool grow();
    void upload();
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

constexpr float kSdfBase = 40.f;                  // atlas glyph yüksekliği (piksel)
constexpr int   kSdfPad = 5;                      // kenar dışında kalan uzaklık payı
constexpr unsigned char kSdfOnEdge = 128;         // kenar = 0.5
constexpr float kSdfDistScale = 127.f / kSdfPad;  // piksel başına uzaklık adımı

} // namespace

Font::Font() = default;

Font::~Font() {
    if (m_atlasTexture) {
        Renderer2D::destroyTexture(m_atlasTexture);
        m_atlasTexture = 0;
    }
}

// Dosyanın mesafe alanı atlası: önbellekte varsa paylaşılır, yoksa kurulur.
std::shared_ptr<Font::SdfAtlas> Font::sharedAtlas(const std::string& path, const StbFont& stb,
                                                  const std::vector<int>& codepoints) {
    static std::mutex mutex;
    static std::unordered_map<std::string, std::weak_ptr<SdfAtlas>> cache;
    std::lock_guard<std::mutex> lock(mutex);
    if (auto existing = cache[path].lock()) return existing;

    struct Item { int cp; unsigned char* bitmap; int w, h, xoff, yoff; };
    const float scale = stbtt_ScaleForPixelHeight(&stb.info, kSdfBase);
    std::vector<Item> items;
    items.reserve(codepoints.size());
    for (int cp : codepoints) {
        Item it{ cp, nullptr, 0, 0, 0, 0 };
        it.bitmap = stbtt_GetCodepointSDF(&stb.info, scale, cp, kSdfPad, kSdfOnEdge, kSdfDistScale,
                                          &it.w, &it.h, &it.xoff, &it.yoff);
        items.push_back(it);
    }
    // Raf paketleme: yüksekten kısaya, satır satır (1 piksel boşlukla).
    std::vector<size_t> order(items.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return items[a].h > items[b].h; });
    auto atlas = std::make_shared<SdfAtlas>();
    std::vector<std::pair<int, int>> pos(items.size());
    for (int width = 512; width <= 4096; width *= 2) {
        int x = 1, y = 1, rowH = 0;
        for (size_t i : order) {
            if (!items[i].bitmap) continue;
            if (x + items[i].w + 1 > width) { x = 1; y += rowH + 1; rowH = 0; }
            pos[i] = { x, y };
            x += items[i].w + 1;
            rowH = std::max(rowH, items[i].h);
        }
        const int used = y + rowH + 1;
        if (used <= width) {   // kareye yakın atlas
            atlas->width = width;
            atlas->height = 64;
            while (atlas->height < used) atlas->height *= 2;
            // Sonradan eklenecek harfler için: yeni bir raftan başlanır.
            atlas->penX = 1;
            atlas->penY = y + rowH + 1;
            atlas->rowH = 0;
            break;
        }
    }
    if (atlas->width == 0) {
        for (Item& it : items) stbtt_FreeSDF(it.bitmap, nullptr);
        LOG_ERROR("Font atlası 4096 pikseli aştı: " << path);
        return nullptr;
    }
    atlas->pixels.assign(static_cast<size_t>(atlas->width) * atlas->height, 0);
    for (size_t i = 0; i < items.size(); ++i) {
        const Item& it = items[i];
        SdfAtlas::Glyph g;
        if (it.bitmap) {
            g = { pos[i].first, pos[i].second, it.w, it.h,
                  static_cast<float>(it.xoff), static_cast<float>(it.yoff) };
            for (int row = 0; row < it.h; ++row)
                std::memcpy(&atlas->pixels[static_cast<size_t>(g.y + row) * atlas->width + g.x],
                            it.bitmap + static_cast<size_t>(row) * it.w, static_cast<size_t>(it.w));
            stbtt_FreeSDF(it.bitmap, nullptr);
        }
        atlas->glyphs[static_cast<uint32_t>(it.cp)] = g;
    }
    cache[path] = atlas;
    return atlas;
}

// Atlası büyütür: önce yükseklik (satırlar alta eklenir, mevcut pikseller
// yerinde kalır), en çok 4096'ya; sonra genişlik (yeni sütun sağdan başlar).
bool Font::SdfAtlas::grow() {
    if (height < 4096) {
        height *= 2;
        pixels.resize(static_cast<size_t>(width) * height, 0);
    } else if (width < 4096) {
        const int oldWidth = width;
        width *= 2;
        std::vector<unsigned char> wider(static_cast<size_t>(width) * height, 0);
        for (int row = 0; row < height; ++row)
            std::memcpy(&wider[static_cast<size_t>(row) * width], &pixels[static_cast<size_t>(row) * oldWidth],
                        static_cast<size_t>(oldWidth));
        pixels.swap(wider);
        colX = oldWidth + 1;
        penX = colX;
        penY = 1;
        rowH = 0;
    } else {
        return false;
    }
    ++version;
    return true;
}

bool Font::SdfAtlas::add(const stbtt_fontinfo& info, uint32_t cp) {
    if (glyphs.count(cp)) return true;
    if (missing.count(cp) || pixels.empty()) return false;
    if (stbtt_FindGlyphIndex(&info, static_cast<int>(cp)) == 0) {
        missing.insert(cp);
        return false;
    }
    const float scale = stbtt_ScaleForPixelHeight(&info, kSdfBase);
    int w = 0, h = 0, xoff = 0, yoff = 0;
    unsigned char* bitmap = stbtt_GetCodepointSDF(&info, scale, static_cast<int>(cp), kSdfPad, kSdfOnEdge,
                                                  kSdfDistScale, &w, &h, &xoff, &yoff);
    Glyph g;
    if (bitmap) {
        if (penX + w + 1 > width) { penX = colX; penY += rowH + 1; rowH = 0; }
        while (penY + h + 1 > height) {
            if (!grow()) {
                stbtt_FreeSDF(bitmap, nullptr);
                if (!warnedFull) LOG_WARN("Font atlası doldu (4096×4096); yeni harfler '?' çizilir.");
                warnedFull = true;
                missing.insert(cp);
                return false;
            }
            if (penX + w + 1 > width) { penX = colX; penY += rowH + 1; rowH = 0; }
        }
        g = { penX, penY, w, h, static_cast<float>(xoff), static_cast<float>(yoff) };
        for (int row = 0; row < h; ++row)
            std::memcpy(&pixels[static_cast<size_t>(g.y + row) * width + g.x],
                        bitmap + static_cast<size_t>(row) * w, static_cast<size_t>(w));
        stbtt_FreeSDF(bitmap, nullptr);
        penX += w + 1;
        rowH = std::max(rowH, h);
        dirty = true;
    }
    glyphs[cp] = g;   // şekilsiz harf (boşluk türleri) yalnız ölçü taşır
    return true;
}

// Değişen atlası GPU'ya yükler. Boyut değiştiyse doku aynı tanıtıcıyla
// yeniden kurulur; önce bekleyen çizimler eski UV'lerle gönderilir.
void Font::SdfAtlas::upload() {
    if (!dirty && textureW == width && textureH == height) return;
    GraphicsDevice* dev = RHI::device();
    if (!texture || !dev) return;
    const std::size_t count = pixels.size();
    std::vector<unsigned char> rgba(count * 4);
    for (std::size_t i = 0; i < count; ++i) {
        rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 255;
        rgba[i * 4 + 3] = pixels[i];
    }
    if (textureW != width || textureH != height) {
        Renderer2D::flush();
        TextureDesc desc;
        desc.pixels = rgba.data();
        desc.width = width;
        desc.height = height;
        desc.filter = TextureFilter::Linear;
        desc.generateMipmaps = false;
        desc.debugName = "font-atlas";
        if (!dev->replaceTexture(texture, desc)) return;
        textureW = width;
        textureH = height;
    } else {
        dev->updateTexture(texture, rgba.data());
    }
    dirty = false;
}

bool Font::buildFromFile(const std::string& path, float pixelHeight) {
    std::string bytes;
    if (!VirtualFS::readFile(path, bytes)) {
        LOG_ERROR("Font file not found: " << path);
        return false;
    }
    auto stb = std::make_unique<StbFont>();
    stb->data.assign(bytes.begin(), bytes.end());
    if (stb->data.empty()) {
        LOG_ERROR("Failed to read font file: " << path);
        return false;
    }
    const int offset = stbtt_GetFontOffsetForIndex(stb->data.data(), 0);
    if (offset < 0 || !stbtt_InitFont(&stb->info, stb->data.data(), offset)) {
        LOG_ERROR("Not a valid TrueType/OpenType font: " << path);
        return false;
    }

    // Yalnız fontta gerçekten bulunan harfler atlasa girer.
    std::vector<int> codepoints;
    for (int cp : wantedCodepoints())
        if (cp == '?' || stbtt_FindGlyphIndex(&stb->info, cp) != 0) codepoints.push_back(cp);

    m_sdf = sharedAtlas(path, *stb, codepoints);
    if (!m_sdf) return false;
    m_atlasSize = std::max(m_sdf->width, m_sdf->height);

    int ascent = 0, descent = 0, lineGap = 0;
    stbtt_GetFontVMetrics(&stb->info, &ascent, &descent, &lineGap);
    m_scale = stbtt_ScaleForPixelHeight(&stb->info, pixelHeight);
    m_pixelHeight = pixelHeight;
    m_atlasVersion = m_sdf->version;
    m_ascent = ascent * m_scale;
    m_lineHeight = (ascent - descent + lineGap) * m_scale;

    // Glyph ölçüleri taban boyuttan istenen puntoya ölçeklenir (mesafe payı dahil).
    m_glyphs.clear();
    m_kernCache.clear();
    const float k = pixelHeight / kSdfBase;
    const float invW = 1.f / static_cast<float>(m_sdf->width);
    const float invH = 1.f / static_cast<float>(m_sdf->height);
    for (const auto& [cpKey, a] : m_sdf->glyphs) {   // aynı dosyanın başka puntosunun eklediği harfler dahil
        const int cp = static_cast<int>(cpKey);
        GlyphInfo g;
        g.uv0 = { a.x * invW, a.y * invH };
        g.uv1 = { (a.x + a.w) * invW, (a.y + a.h) * invH };
        g.size = { a.w * k, a.h * k };
        g.offset = { a.xoff * k, a.yoff * k };
        int advance = 0, bearing = 0;
        stbtt_GetCodepointHMetrics(&stb->info, cp, &advance, &bearing);
        g.advance = advance * m_scale;
        m_glyphs[static_cast<uint32_t>(cp)] = g;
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
    if (m_sdf->texture == 0) {
        // RGBA: renk beyaz, alfa = kenara uzaklık (0.5 = kenar). Mipmap yok;
        // büyütmede de küçültmede de doğrusal örnekleme (SDF bunu ister).
        const std::size_t count = m_sdf->pixels.size();
        std::vector<unsigned char> rgba(count * 4);
        for (std::size_t i = 0; i < count; ++i) {
            rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 255;
            rgba[i * 4 + 3] = m_sdf->pixels[i];
        }
        m_sdf->texture = Renderer2D::createTexture(rgba.data(), m_sdf->width, m_sdf->height, 4,
                                                   TextureFilter::Linear);
        if (!m_sdf->texture) {
            LOG_ERROR("Font atlası GPU'ya yüklenemedi: " << path);
            return false;
        }
        m_sdf->textureW = m_sdf->width;
        m_sdf->textureH = m_sdf->height;
        m_sdf->dirty = false;   // CPU pikselleri sonradan eklenecek harfler için saklanır
        LOG_INFO("Font loaded: " << path << " (SDF, " << m_glyphs.size() << " glyph, atlas "
                 << m_sdf->width << "x" << m_sdf->height << ")");
    }
    return true;
}

unsigned int Font::getAtlasTexture() const {
    if (!m_sdf) return m_atlasTexture;
    m_sdf->upload();
    return m_sdf->texture;
}

void Font::refreshUvs() const {
    if (!m_sdf) return;
    const float invW = 1.f / static_cast<float>(m_sdf->width);
    const float invH = 1.f / static_cast<float>(m_sdf->height);
    for (auto& [cp, g] : m_glyphs) {
        const auto it = m_sdf->glyphs.find(cp);
        if (it == m_sdf->glyphs.end()) continue;
        const SdfAtlas::Glyph& a = it->second;
        g.uv0 = { a.x * invW, a.y * invH };
        g.uv1 = { (a.x + a.w) * invW, (a.y + a.h) * invH };
    }
    m_atlasSize = std::max(m_sdf->width, m_sdf->height);
    m_atlasVersion = m_sdf->version;
}

const GlyphInfo* Font::addGlyph(uint32_t codepoint) const {
    if (!m_sdf || !m_stb || !m_sdf->add(m_stb->info, codepoint)) return nullptr;
    const SdfAtlas::Glyph& a = m_sdf->glyphs[codepoint];
    const float k = m_pixelHeight / kSdfBase;
    GlyphInfo g;
    g.size = { a.w * k, a.h * k };
    g.offset = { a.xoff * k, a.yoff * k };
    int advance = 0, bearing = 0;
    stbtt_GetCodepointHMetrics(&m_stb->info, static_cast<int>(codepoint), &advance, &bearing);
    g.advance = advance * m_scale;
    GlyphInfo& stored = m_glyphs[codepoint] = g;
    if (codepoint < 128) m_ascii[codepoint] = &stored;
    refreshUvs();   // yeni harfin UV'si (atlas büyüdüyse hepsi)
    return &stored;
}

const GlyphInfo* Font::getGlyph(uint32_t codepoint) const {
    if (m_sdf && m_sdf->version != m_atlasVersion) refreshUvs();
    if (codepoint < 128) {
        if (const GlyphInfo* g = m_ascii[codepoint]) return g;
    } else if (const auto it = m_glyphs.find(codepoint); it != m_glyphs.end()) {
        return &it->second;
    }
    if (const GlyphInfo* added = addGlyph(codepoint)) return added;
    return m_fallback;
}

void Font::prepare(const std::string& text) const {
    if (!m_sdf) return;
    for (std::size_t i = 0; i < text.size();) {
        const uint32_t cp = Utf8::next(text, i);
        if (cp >= 128 || !m_ascii[cp]) getGlyph(cp);
    }
    m_sdf->upload();
}

bool Font::hasGlyph(uint32_t codepoint) const {
    if (m_glyphs.count(codepoint)) return true;
    return m_stb && stbtt_FindGlyphIndex(&m_stb->info, static_cast<int>(codepoint)) != 0;
}

namespace {

// GPOS çift ayarı (PairPos) okuyucusu. stb_truetype yalnız düz tür-2 kayıtları
// ve yalnız XAdvance içeren değer biçimini okur; değişken fontlar (Inter)
// kerning'i Extension (tür 9) kayıtlarına ve XAdvance + aygıt tablosu biçimine
// (0x44) koyar. Burada her ikisi de okunur. Bir lookup'ta ilk eşleşen alt tablo
// geçerlidir; lookup'ların katkısı toplanır (OpenType'ın sırayla uygulaması gibi).
int popcount16(stbtt_uint16 v) {
    int n = 0;
    for (; v; v &= static_cast<stbtt_uint16>(v - 1)) ++n;
    return n;
}

// Alt tablodaki ayar: bulunduysa true (değer 0 olabilir), advance'a yazar.
bool pairAdjustment(stbtt_uint8* table, int glyph1, int glyph2, int& advance) {
    const stbtt_uint16 format = ttUSHORT(table);
    const stbtt_int32 coverage = stbtt__GetCoverageIndex(table + ttUSHORT(table + 2), glyph1);
    if (coverage < 0) return false;
    const stbtt_uint16 vf1 = ttUSHORT(table + 4), vf2 = ttUSHORT(table + 6);
    if (!(vf1 & 0x0004)) return false;                         // XAdvance yok
    const int size1 = popcount16(vf1) * 2, size2 = popcount16(vf2) * 2;
    const int xAdvance = popcount16(static_cast<stbtt_uint16>(vf1 & 0x0003)) * 2;
    if (format == 1) {
        if (coverage >= ttUSHORT(table + 8)) return false;
        stbtt_uint8* set = table + ttUSHORT(table + 10 + 2 * coverage);
        const int count = ttUSHORT(set), record = 2 + size1 + size2;
        int lo = 0, hi = count - 1;
        while (lo <= hi) {
            const int mid = (lo + hi) / 2;
            stbtt_uint8* pair = set + 2 + record * mid;
            const int second = ttUSHORT(pair);
            if (glyph2 < second) hi = mid - 1;
            else if (glyph2 > second) lo = mid + 1;
            else { advance = ttSHORT(pair + 2 + xAdvance); return true; }
        }
        return false;
    }
    if (format == 2) {
        const int c1 = stbtt__GetGlyphClass(table + ttUSHORT(table + 8), glyph1);
        const int c2 = stbtt__GetGlyphClass(table + ttUSHORT(table + 10), glyph2);
        const int class1Count = ttUSHORT(table + 12), class2Count = ttUSHORT(table + 14);
        if (c1 < 0 || c2 < 0 || c1 >= class1Count || c2 >= class2Count) return false;
        stbtt_uint8* rec = table + 16 + (c1 * class2Count + c2) * (size1 + size2);
        advance = ttSHORT(rec + xAdvance);
        return true;
    }
    return false;
}

int gposKerning(const stbtt_fontinfo& info, int glyph1, int glyph2) {
    if (!info.gpos || glyph1 <= 0 || glyph2 <= 0) return 0;
    stbtt_uint8* gpos = info.data + info.gpos;
    if (ttUSHORT(gpos) != 1) return 0;
    stbtt_uint8* list = gpos + ttUSHORT(gpos + 8);
    const int lookups = ttUSHORT(list);
    int total = 0;
    for (int i = 0; i < lookups; ++i) {
        stbtt_uint8* lookup = list + ttUSHORT(list + 2 + 2 * i);
        const stbtt_uint16 type = ttUSHORT(lookup);
        if (type != 2 && type != 9) continue;
        const int subtables = ttUSHORT(lookup + 4);
        for (int s = 0; s < subtables; ++s) {
            stbtt_uint8* table = lookup + ttUSHORT(lookup + 6 + 2 * s);
            if (type == 9) {                                    // Extension → gerçek tablo
                if (ttUSHORT(table + 2) != 2) break;
                table += ttULONG(table + 4);
            }
            int advance = 0;
            if (pairAdjustment(table, glyph1, glyph2, advance)) { total += advance; break; }
        }
    }
    return total;
}

} // namespace

float Font::kerning(uint32_t left, uint32_t right) const {
    if (!m_stb || left == 0) return 0.f;
    const uint64_t key = (static_cast<uint64_t>(left) << 32) | right;
    const auto it = m_kernCache.find(key);
    if (it != m_kernCache.end()) return it->second;
    const int g1 = stbtt_FindGlyphIndex(&m_stb->info, static_cast<int>(left));
    const int g2 = stbtt_FindGlyphIndex(&m_stb->info, static_cast<int>(right));
    // Önce GPOS (uzantılı ve değişken font kayıtları dahil); sonuç yoksa eski
    // 'kern' tablosu.
    int advance = gposKerning(m_stb->info, g1, g2);
    if (advance == 0 && m_stb->info.kern) advance = stbtt__GetGlyphKernInfoAdvance(&m_stb->info, g1, g2);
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
