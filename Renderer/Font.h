#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include <glm/glm.hpp>
#include "Core/Types.h"

// ══════════════════════════════════════════════════════════════════════════════
//  Font — stb_truetype ile TTF dosyasından mesafe alanlı (SDF) atlas üretir
//
//  Atlas her font dosyası için bir kez, 40 piksellik taban boyutta kurulur ve
//  bütün puntolar onu paylaşır. Her piksel harfin kenarına uzaklığı tutar;
//  parça shader'ı kenarı ekrandaki piksel genişliğinde yumuşatır (doku kodu
//  biti 1024, RHITypes.h). Yazı büyütülse, döndürülse ya da kamera yaklaşsa da
//  keskin kalır; puntolar arasında atlas yeniden üretilmez.
//
//  Atlasa ASCII'nin yanında Latin-1 ve Latin Genişletilmiş-A (Türkçe ş ğ ı İ,
//  Almanca ä ö ü ß, Fransızca é è ç ...) ile yaygın noktalama (– — “ ” … €)
//  konur. Fontta olmayan bir harf "?" ile çizilir. Metinler UTF-8'dir; harf
//  çiftleri arasındaki aralık fontun kerning tablosundan gelir.
//
//  Kullanım:
//    Font font;
//    font.loadFromFile("fonts/Inter.ttf", 32.0f);
//    Renderer2D::drawText(font, "Merhaba dünya", {100, 100}, {1,1,1,1});
// ══════════════════════════════════════════════════════════════════════════════

struct GlyphInfo {
    glm::vec2 uv0;        // Atlas'ta sol-üst UV
    glm::vec2 uv1;        // Sağ-alt UV
    glm::vec2 size;       // Piksel boyutu
    glm::vec2 offset;     // Baseline'dan offset
    float     advance;    // Bir sonraki karaktere ilerleme
};

class Font {
public:
    Font();
    ~Font();
    Font(const Font&) = delete;
    Font& operator=(const Font&) = delete;

    // TTF dosyasını yükler, atlası üretir ve GPU'ya yükler.
    bool loadFromFile(const std::string& path, float pixelHeight = 32.f);

    // Yalnız CPU tarafı: glyph ölçüleri ve atlas pikselleri. GPU gerektirmez
    // (başlıksız testler ve ölçüm için). loadFromFile bunu çağırır.
    bool buildFromFile(const std::string& path, float pixelHeight = 32.f);

    // Kod noktasının glyph'i; fontta yoksa "?" glyph'i, o da yoksa nullptr.
    const GlyphInfo* getGlyph(uint32_t codepoint) const;
    // İki harf arasındaki ek aralık (piksel, çoğunlukla negatif).
    float kerning(uint32_t left, uint32_t right) const;
    // Fontta bu harf gerçekten var mı ("?" yedeğine düşmeden)?
    bool hasGlyph(uint32_t codepoint) const;

    unsigned int getAtlasTexture() const;
    bool         isSdf() const { return m_sdf != nullptr; }
    float        getLineHeight()   const { return m_lineHeight; }
    float        getAscent()       const { return m_ascent; }
    int          getAtlasSize()    const { return m_atlasSize; }
    std::size_t  glyphCount()      const { return m_glyphs.size(); }

    // En geniş satırın genişliği (çok satırlı metin '\n' ile ayrılır).
    float measureWidth(const std::string& text) const;

private:
    unsigned int m_atlasTexture = 0;
    int          m_atlasSize    = 0;
    float        m_lineHeight   = 0.f;
    float        m_ascent       = 0.f;
    float        m_scale        = 0.f;   // font birimi → piksel

    std::unordered_map<uint32_t, GlyphInfo> m_glyphs;
    const GlyphInfo* m_fallback = nullptr;
    const GlyphInfo* m_ascii[128] = {};  // sık yol: doğrudan erişim

    // Kerning için font verisi yükten sonra da tutulur (stb_truetype türleri
    // başlığa sızmasın diye Font.cpp'de tanımlı); sonuçlar önbellekte.
    struct StbFont;
    std::unique_ptr<StbFont> m_stb;
    struct SdfAtlas;                        // dosya başına paylaşılan atlas (Font.cpp)
    std::shared_ptr<SdfAtlas> m_sdf;
    static std::shared_ptr<SdfAtlas> sharedAtlas(const std::string& path, const StbFont& stb,
                                                 const std::vector<int>& codepoints);
    mutable std::unordered_map<uint64_t, float> m_kernCache;
};
