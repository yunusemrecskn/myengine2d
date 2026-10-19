#pragma once
#include <functional>
#include <string>
#include <vector>
#include <glm/glm.hpp>

class Font;

// ══════════════════════════════════════════════════════════════════════════════
//  RichText — zengin metin ve satır düzeni (C1.7)
//
//  Etiketler (Godot BBCode'unun küçük bir alt kümesi):
//    [color=#ffcc00]altın[/color]   [color=red]...[/color]   (#rgb, #rrggbb, #rrggbbaa ya da ad)
//    [b]kalın[/b]                     (SDF kalınlaştırma: harf yanına bir kez daha çizilir)
//    [img]ui/coin.png[/img]           (satır yüksekliğinde simge, en-boy oranı korunur)
//  Etiketler iç içe geçebilir. Tanınmayan etiket olduğu gibi yazılır; köşeli
//  parantezin kendisi için "[[" yazılır.
//
//  layout satırlara böler: '\n' her zaman, maxWidth > 0 ise kelime sınırından
//  (tek başına sığmayan kelime harften bölünür). draw her satırı hizalayıp
//  Renderer2D::drawText ile çizer. Simge dokuları çağıranın verdiği geri
//  çağrıyla çözülür (çizim katmanı varlık yöneticisini bilmez).
// ══════════════════════════════════════════════════════════════════════════════
namespace RichText {

struct Span {
    std::string text;               // yazı (image boşsa)
    std::string image;              // simge yolu ([img]); doluysa text kullanılmaz
    glm::vec4   color{ 1.f, 1.f, 1.f, 1.f };
    bool        bold = false;
};

struct Line {
    std::vector<Span> spans;
    float width = 0.f;
};

struct Block {
    std::vector<Line> lines;
    float width = 0.f;              // en geniş satır
    float height = 0.f;             // satır sayısı × satır yüksekliği
    float lineHeight = 0.f;
};

// Simgenin en-boy oranı (genişlik / yükseklik); bilinmiyorsa 1.
using ImageAspect = std::function<float(const std::string& path)>;
// Simgenin doku tanıtıcısı; 0 = çizilmez.
using ImageTexture = std::function<unsigned(const std::string& path)>;

// Etiketleri ayrıştırır. rich = false ise tek parça düz yazı.
std::vector<Span> parse(const std::string& text, const glm::vec4& baseColor, bool rich = true);
// Etiketsiz yazı (simgeler atlanır).
std::string plain(const std::vector<Span>& spans);

// scale: font puntosunun çarpanı; maxWidth (çizim birimi) > 0 ise satır kaydırma.
Block layout(const Font& font, const std::vector<Span>& spans, float scale, float maxWidth = 0.f,
             const ImageAspect& aspect = {});
// topLeft: bloğun sol üst köşesi (y yukarı). align: satırın blok içindeki yeri
// (0 sol, 0.5 orta, 1 sağ). alpha bütün renklerle çarpılır. pixelSnap: satır
// başları piksele yuvarlanır (arayüzde küçük yazı bulanıklaşmasın).
void draw(const Font& font, const Block& block, glm::vec2 topLeft, float scale, float align = 0.f,
          const ImageTexture& texture = {}, float alpha = 1.f, bool pixelSnap = false);

} // namespace RichText
