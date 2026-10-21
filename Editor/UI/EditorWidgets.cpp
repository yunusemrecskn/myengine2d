#include "Editor/ImGuiBackend/ImGuiBackend.h"
#include "Editor/UI/EditorWidgets.h"
#include "Editor/UI/EditorAnim.h"
#include "Editor/UI/EditorTheme.h"
#include "Assets/AssetManager.h"
#include "Audio/AudioEngine.h"
#include "Systems/AudioSources.h"
#include "Platform/PlatformPaths.h"
#include "Platform/Process.h"
#include "Scene/Components/Components.h"
#include "Editor/Content/AssetTypes.h"
#include "Editor/Tools/TextSearch.h"
#include "RHI/GraphicsDevice.h"
#include <imgui_internal.h>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <vector>
#include <cstdio>
#include <initializer_list>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <system_error>

namespace EditorUI {

// ════════════════════════════════════════════════════════════════════════════
//  İKON ÇİZİM SİSTEMİ
//
//  İkonlar eskiden her biri kendi ölçü ve kalınlığıyla çizildiği için yan yana
//  dizildiklerinde eğri büğrü duruyordu. Artık hepsi aynı kurallara uyar:
//
//   • Ortak ızgara: koordinatlar ±10 birimlik kutuda verilir (24×24 tasarım
//     ızgarasının içerik alanı). Böylece her ikon aynı optik boyuttadır —
//     biri 0.62s, öbürü 1.05s taşarak çizilmez.
//   • Tek kalınlık: hepsi `th`. Eskiden th*0.8 ile th*2.6 arasında değişiyor,
//     araç çubuğunda ağırlıklar tutmuyordu.
//   • Yuvarlak uç ve köşe: her düğüm noktasına th/2 yarıçaplı dolu daire
//     konur. ImDrawList'in gönye birleşimi keskin açılarda sivri çıkıntı
//     yapar, düz uçlar da köşelerde boşluk bırakırdı.
//   • Daireler otomatik segment sayısıyla çizilir; elle verilen 14/16/20
//     köşeli daireler yakından çokgen gibi görünüyordu.
// ════════════════════════════════════════════════════════════════════════════
namespace {

struct IconPen {
    ImDrawList* dl;
    ImVec2      c;
    float       u;      // bir ızgara biriminin piksel karşılığı
    ImU32       col;
    float       th;

    ImVec2 at(float x, float y) const { return ImVec2(c.x + x * u, c.y + y * u); }
    float  len(float v)          const { return v * u; }

    // Yuvarlak uç/köşe. Yarıçap th/2 olduğu için çizginin kendi genişliğiyle
    // tam örtüşür; ek kalınlık getirmez.
    void joint(const ImVec2& v) const { dl->AddCircleFilled(v, th * 0.5f, col, 0); }

    void path(std::initializer_list<float> xy, bool closed = false) const {
        ImVec2 pts[16];
        const int count = static_cast<int>(xy.size()) / 2;
        const float* v = xy.begin();
        for (int i = 0; i < count && i < 16; ++i) pts[i] = at(v[i * 2], v[i * 2 + 1]);
        dl->AddPolyline(pts, count, col, closed ? ImDrawFlags_Closed : 0, th);
        for (int i = 0; i < count; ++i) joint(pts[i]);
    }
    // Çok noktalı (16'dan fazla) yollar: eğriler, kapsül.
    void path(const std::vector<float>& xy, bool closed = false) const {
        std::vector<ImVec2> pts;
        for (size_t i = 0; i + 1 < xy.size(); i += 2) pts.push_back(at(xy[i], xy[i + 1]));
        dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), col,
                        closed ? ImDrawFlags_Closed : 0, th);
    }
    void line(float x0, float y0, float x1, float y1) const {
        path({ x0, y0, x1, y1 });
    }
    void rect(float x0, float y0, float x1, float y1, float r = 2.f) const {
        dl->AddRect(at(x0, y0), at(x1, y1), col, len(r), 0, th);
    }
    void fillRect(float x0, float y0, float x1, float y1, float r = 1.f) const {
        dl->AddRectFilled(at(x0, y0), at(x1, y1), col, len(r));
    }
    void circle(float x, float y, float r) const {
        dl->AddCircle(at(x, y), len(r), col, 0, th);
    }
    void dot(float x, float y, float r) const {
        dl->AddCircleFilled(at(x, y), len(r), col, 0);
    }
    void tri(float x0, float y0, float x1, float y1, float x2, float y2) const {
        dl->AddTriangleFilled(at(x0, y0), at(x1, y1), at(x2, y2), col);
    }
    // capStart/capEnd: yay ucuna ok geliyorsa oraya yuvarlak kapak KONMAZ;
    // kapak ok ucunun altında kalıp şekli tanınmaz bir kütleye çeviriyordu.
    void arc(float x, float y, float r, float a0, float a1,
             bool capStart = true, bool capEnd = true) const {
        dl->PathArcTo(at(x, y), len(r), a0, a1, 0);
        dl->PathStroke(col, 0, th);
        if (capStart) joint(at(x + std::cos(a0) * r, y + std::sin(a0) * r));
        if (capEnd)   joint(at(x + std::cos(a1) * r, y + std::sin(a1) * r));
    }
    // Yay ucuna teğet ok. Uç, yayın bittiği noktadan teğet yönünde biraz
    // İLERİYE konur: tam ucun üstüne konunca kolların yarısı yayın altında
    // kalıyor ve ok, tanınmayan bir çıkıntıya dönüşüyordu.
    void arcArrow(float cx, float cy, float r, float a, float size) const {
        const float dir = a + 1.5708f;
        arrow(cx + std::cos(a) * r + std::cos(dir) * size * 0.5f,
              cy + std::sin(a) * r + std::sin(dir) * size * 0.5f,
              dir, size);
    }

    // Ok ucu: gövdeyle AYNI kalınlıkta iki çizgi.
    //
    // Kol uzunluğu kritiktir. Çizgi kalınlığı bu ızgarada ~2.2 birime denk
    // gelir; kollar 4-5 birim olunca ok ucu tıknaz bir kütleye dönüşüyor,
    // yön okunmuyordu. 6.5-8 birim aralığı çizgiyle 3:1 orana denk gelir ve
    // ok ucu gerçekten ok gibi görünür.
    void arrow(float x, float y, float ang,
               float size = 6.6f, float spread = 0.72f) const {
        const float back = ang + 3.14159f;
        const ImVec2 tip = at(x, y);
        const float l = len(size);
        const ImVec2 a(tip.x + std::cos(back - spread) * l, tip.y + std::sin(back - spread) * l);
        const ImVec2 b(tip.x + std::cos(back + spread) * l, tip.y + std::sin(back + spread) * l);
        const ImVec2 pts[3] = { a, tip, b };
        dl->AddPolyline(pts, 3, col, 0, th);
        joint(a); joint(tip); joint(b);
    }
};

} // namespace

// Özel çizilen alanların kenarı: ImGui'nin FrameBorderSize'ı InvisibleButton
// ile çizilen bileşenlere uygulanmaz. Üzerindeyken açılır, odakta aksandır.
void FrameEdge(ImDrawList* dl, ImVec2 mn, ImVec2 mx, bool hovered, bool active) {
    const auto& pal = EditorTheme::pal();
    const ImVec4 col = active ? pal.accent : hovered ? EditorTheme::mix(pal.edge, pal.text, 0.22f) : pal.edge;
    dl->AddRect(mn, mx, EditorTheme::U32(col), ImGui::GetStyle().FrameRounding, 0, 1.f);
}

namespace {
ImFont* g_iconFont = nullptr;

// Simgenin Lucide'deki kod noktası (lucide-static 1.48.0, font/info.json).
unsigned iconCodepoint(Icon icon) {
    switch (icon) {
    case Icon::Cursor:     return 0xe1c3;   // mouse-pointer-2
    case Icon::Move:       return 0xe121;   // move
    case Icon::Rotate:     return 0xe149;   // rotate-cw
    case Icon::Scale:      return 0xe2ec;   // scaling
    case Icon::Magnet:     return 0xe2b5;   // magnet
    case Icon::Grid:       return 0xe0e9;   // grid-3x3
    case Icon::Box:        return 0xe061;   // box
    case Icon::Camera:     return 0xe1a5;   // video
    case Icon::Monitor:    return 0xe11d;   // monitor
    case Icon::Crosshair:  return 0xe0ac;   // crosshair
    case Icon::Folder:     return 0xe0d7;   // folder
    case Icon::Play:       return 0xe13c;   // play
    case Icon::Pause:      return 0xe12e;   // pause
    case Icon::Stop:       return 0xe167;   // square
    case Icon::Step:       return 0xe3ea;   // step-forward
    case Icon::Undo:       return 0xe2a1;   // undo-2
    case Icon::Redo:       return 0xe2a0;   // redo-2
    case Icon::Save:       return 0xe14d;   // save
    case Icon::Export:     return 0xe19e;   // upload
    case Icon::Copy:       return 0xe09e;   // copy
    case Icon::Trash:      return 0xe18e;   // trash-2
    case Icon::Back:       return 0xe048;   // arrow-left
    case Icon::Home:       return 0xe0f5;   // house
    case Icon::Refresh:    return 0xe145;   // refresh-cw
    case Icon::Plus:       return 0xe13d;   // plus
    case Icon::Import:     return 0xe0b2;   // download
    case Icon::File:       return 0xe0c0;   // file
    case Icon::Code:       return 0xe206;   // code-xml
    case Icon::Scene:      return 0xe0f6;   // image
    case Icon::Terminal:   return 0xe20a;   // square-terminal
    case Icon::Chart:      return 0xe2a3;   // chart-column
    case Icon::Gear:       return 0xe154;   // settings
    case Icon::Text:       return 0xe198;   // type
    case Icon::Sound:      return 0xe1ab;   // volume-2
    case Icon::Spark:      return 0xe412;   // sparkles
    case Icon::Light:      return 0xe1c2;   // lightbulb
    case Icon::Polygon:    return 0xe52b;   // pentagon
    case Icon::Line:       return 0xe38b;   // spline
    case Icon::Shader:     return 0xe357;   // wand-sparkles
    case Icon::Capsule:    return 0xe3bd;   // pill
    case Icon::Joint:      return 0xe102;   // link
    case Icon::UIButton:   return 0xe376;   // rectangle-horizontal
    case Icon::UIPanel:    return 0xe426;   // app-window
    case Icon::UISlider:   return 0xe29a;   // sliders-horizontal
    case Icon::UICheck:    return 0xe559;   // square-check
    case Icon::UILayout:   return 0xe0ff;   // layout-grid
    case Icon::UIImage:    return 0xe0f6;   // image
    case Icon::UIProgress: return 0xe10a;   // loader-circle
    case Icon::Keyboard:   return 0xe284;   // keyboard
    case Icon::Layers:     return 0xe529;   // layers
    case Icon::Info:       return 0xe0f9;   // info
    case Icon::Chip:       return 0xe0a9;   // cpu
    case Icon::Eye:        return 0xe0ba;   // eye
    case Icon::EyeOff:     return 0xe0bb;   // eye-off
    }
    return 0;
}

// Font simgesi: merkezlenmiş tek glif. Yoksa false (çizgi simgesine düşülür).
bool drawFontIcon(ImDrawList* dl, Icon icon, ImVec2 c, float half, ImU32 col) {
    const unsigned cp = iconCodepoint(icon);
    if (!g_iconFont || !cp) return false;
    char utf8[4] = { static_cast<char>(0xE0 | (cp >> 12)), static_cast<char>(0x80 | ((cp >> 6) & 0x3F)),
                     static_cast<char>(0x80 | (cp & 0x3F)), 0 };
    // Lucide 24 birimlik kutuda ~20 birim çizer: half (çizgi simgesinin yarı
    // boyu) ile aynı görünen boyut.
    const float size = half * 2.35f;
    const ImVec2 ts = g_iconFont->CalcTextSizeA(size, FLT_MAX, 0.f, utf8);
    dl->AddText(g_iconFont, size, ImVec2(IM_ROUND(c.x - ts.x * 0.5f), IM_ROUND(c.y - ts.y * 0.5f)), col, utf8);
    return true;
}
} // namespace

void SetIconFont(ImFont* font) { g_iconFont = font; }

void DrawIcon(ImDrawList* dl, Icon icon, ImVec2 c, float s, ImU32 col, float th) {
    if (drawFontIcon(dl, icon, c, s, col)) return;
    // Merkezi tam piksele oturtmak kenarların yarım piksele yayılıp soluk
    // görünmesini engeller.
    const IconPen p{ dl, ImVec2(IM_TRUNC(c.x) + 0.5f, IM_TRUNC(c.y) + 0.5f),
                     s / 10.f, col, th };

    switch (icon) {

    // ── Oynatma (dolu: aktarma kontrolleri geleneği) ────────────────────
    case Icon::Play:
        p.tri(-5.5f, -8.f, -5.5f, 8.f, 8.f, 0.f);
        break;
    case Icon::Pause:
        p.fillRect(-6.f, -8.f, -2.2f, 8.f, 1.2f);
        p.fillRect( 2.2f, -8.f,  6.f, 8.f, 1.2f);
        break;
    case Icon::Stop:
        p.fillRect(-7.f, -7.f, 7.f, 7.f, 2.5f);
        break;
    case Icon::Step:
        p.fillRect(-8.f, -8.f, -5.2f, 8.f, 1.2f);
        p.tri(-2.5f, -8.f, -2.5f, 8.f, 8.f, 0.f);
        break;

    // ── Gizmo / seçim ───────────────────────────────────────────────────
    case Icon::Cursor:
        // Kapalı kontur: içbükey dolgu şekli bozuyordu, çizgi konturu hem
        // doğru hem de setin geri kalanıyla aynı dilde.
        p.path({ -6.f, -9.f,  -6.f, 6.4f,  -2.2f, 3.f,  0.6f, 9.2f,
                  3.4f, 7.9f,  0.8f, 2.f,   5.6f, 2.f }, true);
        break;
    case Icon::Move:
        // Gövdeler uçlara KADAR gider, ok uçları gövdenin üstüne oturur.
        // Kısa gövde + büyük uç denemesi dört oku birbirine değdirip baklava
        // gibi kapalı bir şekle dönüştürüyordu.
        p.line(-8.6f, 0.f, 8.6f, 0.f);
        p.line(0.f, -8.6f, 0.f, 8.6f);
        p.arrow( 8.6f, 0.f, 0.f,       4.2f, 0.78f);
        p.arrow(-8.6f, 0.f, 3.14159f,  4.2f, 0.78f);
        p.arrow(0.f,  8.6f, 1.5708f,   4.2f, 0.78f);
        p.arrow(0.f, -8.6f, -1.5708f,  4.2f, 0.78f);
        break;
    case Icon::Rotate:
        p.arc(0.f, 0.f, 6.8f, 1.1f, 5.05f, true, false);
        p.arcArrow(0.f, 0.f, 6.8f, 5.05f, 5.6f);
        break;
    case Icon::Scale:
        p.line(-5.f, 5.f, 5.f, -5.f);
        p.arrow( 8.5f, -8.5f, -0.7854f);
        p.arrow(-8.5f,  8.5f,  2.3562f);
        break;
    case Icon::Crosshair:
        p.circle(0.f, 0.f, 5.5f);
        p.line(7.f, 0.f, 9.5f, 0.f);
        p.line(-7.f, 0.f, -9.5f, 0.f);
        p.line(0.f, 7.f, 0.f, 9.5f);
        p.line(0.f, -7.f, 0.f, -9.5f);
        p.dot(0.f, 0.f, 1.2f);
        break;

    // ── Görünüm yardımcıları ────────────────────────────────────────────
    case Icon::Magnet:
        p.arc(0.f, -1.f, 6.5f, 3.14159f, 6.28318f);
        p.line(-6.5f, -1.f, -6.5f, 6.5f);
        p.line( 6.5f, -1.f,  6.5f, 6.5f);
        p.line(-9.2f, 6.5f, -3.8f, 6.5f);   // kutup uçları
        p.line( 3.8f, 6.5f,  9.2f, 6.5f);
        break;
    case Icon::Grid:
        p.rect(-9.f, -9.f, 9.f, 9.f, 2.f);
        p.line(-3.f, -9.f, -3.f, 9.f);
        p.line( 3.f, -9.f,  3.f, 9.f);
        p.line(-9.f, -3.f, 9.f, -3.f);
        p.line(-9.f,  3.f, 9.f,  3.f);
        break;
    case Icon::Box:
        p.rect(-8.f, -8.f, 8.f, 8.f, 2.5f);
        p.dot(0.f, 0.f, 1.3f);
        break;
    case Icon::Camera:
        p.rect(-9.f, -5.5f, 3.5f, 5.5f, 2.5f);
        p.path({ 9.f, -5.5f, 4.2f, -2.f, 4.2f, 2.f, 9.f, 5.5f }, true);
        break;
    case Icon::Monitor:
        p.rect(-9.f, -8.f, 9.f, 3.f, 2.f);
        p.line(0.f, 3.f, 0.f, 6.5f);
        p.line(-4.5f, 6.5f, 4.5f, 6.5f);
        p.tri(-2.2f, -5.f, -2.2f, -0.2f, 2.4f, -2.6f);
        break;

    // ── Düzen / dosya ───────────────────────────────────────────────────
    case Icon::Folder:
        p.path({ -9.f, 6.5f, -9.f, -5.f, -3.5f, -5.f, -1.5f, -2.f,
                  9.f, -2.f, 9.f, 6.5f }, true);
        break;
    case Icon::Back:
        p.line(-8.5f, 0.f, 8.5f, 0.f);
        p.arrow(-8.5f, 0.f, 3.14159f, 8.4f, 0.785f);
        break;
    case Icon::Home:
        p.path({ -9.f, -0.5f, 0.f, -8.5f, 9.f, -0.5f });
        p.path({ -7.f, -1.8f, -7.f, 8.5f, 7.f, 8.5f, 7.f, -1.8f });
        p.path({ -2.4f, 8.5f, -2.4f, 3.2f, 2.4f, 3.2f, 2.4f, 8.5f });
        break;
    case Icon::Refresh:
        // İki yarım yay + iki ok ucu: klasik "yenile" jesti.
        // Ok uçları yayların SONUNDA ve gidiş yönünde durur. Başta ve geri
        // yönde çizilince uçlar yayın üstüne biniyor, iki kopuk çengel gibi
        // görünüyordu.
        p.arc(0.f, 0.f, 6.8f, 0.55f, 2.6f, true, false);
        p.arcArrow(0.f, 0.f, 6.8f, 2.6f, 5.2f);
        p.arc(0.f, 0.f, 6.8f, 3.69f, 5.74f, true, false);
        p.arcArrow(0.f, 0.f, 6.8f, 5.74f, 5.2f);
        break;
    case Icon::Plus:
        p.line(-8.f, 0.f, 8.f, 0.f);
        p.line(0.f, -8.f, 0.f, 8.f);
        break;
    // İçe/dışa aktar birbirinin dikey aynasıdır. Gövde tepsinin AĞZINDA
    // biter; eskiden dışa aktarmada tepsinin içine sarkıyordu.
    case Icon::Import:
        p.line(0.f, -7.5f, 0.f, 2.4f);
        p.arrow(0.f, 2.4f, 1.5708f, 5.4f);
        p.path({ -8.5f, 3.6f, -8.5f, 9.f, 8.5f, 9.f, 8.5f, 3.6f });
        break;
    case Icon::File:
        p.path({ -6.5f, -9.f, 1.5f, -9.f, 6.5f, -4.f, 6.5f, 9.f, -6.5f, 9.f }, true);
        p.path({ 1.5f, -9.f, 1.5f, -4.f, 6.5f, -4.f });
        break;
    case Icon::Code:
        p.path({ -2.f, -6.5f, -8.f, 0.f, -2.f, 6.5f });
        p.path({  2.f, -6.5f,  8.f, 0.f,  2.f, 6.5f });
        break;
    // Geri al / yinele: düz gövde + yarım tur dönüş. Eskiden ikisi de yalnız
    // bir yaydı ve birbirinden ayırt edilemiyordu.
    case Icon::Undo:
        p.line(-7.f, -3.f, 3.f, -3.f);
        p.arc(3.f, 1.f, 4.f, -1.5708f, 1.5708f);
        p.line(3.f, 5.f, -0.5f, 5.f);
        p.arrow(-7.f, -3.f, 3.14159f);
        break;
    case Icon::Redo:
        p.line(7.f, -3.f, -3.f, -3.f);
        p.arc(-3.f, 1.f, 4.f, 1.5708f, 4.71239f);
        p.line(-3.f, 5.f, 0.5f, 5.f);
        p.arrow(7.f, -3.f, 0.f);
        break;
    case Icon::Save:
        p.path({ -8.5f, -8.5f, 4.5f, -8.5f, 8.5f, -4.5f, 8.5f, 8.5f, -8.5f, 8.5f }, true);
        p.fillRect(-4.f, -8.5f, 3.6f, -3.f, 0.6f);
        p.rect(-5.f, 1.8f, 5.f, 8.5f, 1.f);
        break;
    case Icon::Export:
        p.path({ -8.5f, 3.6f, -8.5f, 9.f, 8.5f, 9.f, 8.5f, 3.6f });
        p.line(0.f, 2.4f, 0.f, -7.5f);
        p.arrow(0.f, -7.5f, -1.5708f, 5.4f);
        break;
    case Icon::Copy:
        p.rect(-9.f, -9.f, 3.f, 3.f, 2.f);
        p.rect(-3.f, -3.f, 9.f, 9.f, 2.f);
        break;
    case Icon::Trash:
        p.line(-9.f, -5.f, 9.f, -5.f);
        p.path({ -3.5f, -5.f, -3.5f, -8.5f, 3.5f, -8.5f, 3.5f, -5.f });
        p.path({ -7.f, -5.f, -6.f, 8.5f, 6.f, 8.5f, 7.f, -5.f });
        p.line(-2.2f, -1.5f, -2.2f, 5.f);
        p.line( 2.2f, -1.5f,  2.2f, 5.f);
        break;

    // ── Etkinlik çubuğu ─────────────────────────────────────────────────
    case Icon::Scene:
        // Çerçeve içinde dağ + güneş: "sahne / manzara"
        p.rect(-9.f, -7.5f, 9.f, 7.5f, 2.f);
        p.path({ -6.5f, 5.f, -2.f, -0.5f, 1.2f, 3.f, 3.8f, 0.5f, 6.8f, 5.f });
        p.dot(4.f, -3.2f, 1.6f);
        break;
    case Icon::Terminal:
        p.rect(-9.f, -8.f, 9.f, 8.f, 2.5f);
        p.path({ -5.f, -3.2f, -1.6f, 0.f, -5.f, 3.2f });
        p.line(0.8f, 3.6f, 5.f, 3.6f);
        break;
    case Icon::Chart:
        p.line(-9.f, 8.5f, 9.f, 8.5f);
        p.line(-5.5f, 8.5f, -5.5f, 1.5f);
        p.line( 0.f,  8.5f,  0.f, -7.f);
        p.line( 5.5f, 8.5f,  5.5f, -2.5f);
        break;
    case Icon::Gear:
        p.circle(0.f, 0.f, 6.f);
        p.circle(0.f, 0.f, 2.4f);
        for (int i = 0; i < 8; ++i) {
            const float a = 0.785398f * static_cast<float>(i);
            p.line(std::cos(a) * 6.f, std::sin(a) * 6.f,
                   std::cos(a) * 9.f, std::sin(a) * 9.f);
        }
        break;

    // ── Ayarlar ─────────────────────────────────────────────────────────
    case Icon::Keyboard:
        p.rect(-9.5f, -6.5f, 9.5f, 6.5f, 2.f);
        p.dot(-5.5f, -2.5f, 1.1f); p.dot(-1.8f, -2.5f, 1.1f);
        p.dot(1.8f, -2.5f, 1.1f);  p.dot(5.5f, -2.5f, 1.1f);
        p.line(-4.5f, 2.6f, 4.5f, 2.6f);
        break;
    case Icon::Layers:
        p.path({ 0.f, -8.5f, 9.f, -4.f, 0.f, 0.5f, -9.f, -4.f }, true);
        p.path({ -9.f, 0.f, 0.f, 4.5f, 9.f, 0.f }, false);
        p.path({ -9.f, 4.f, 0.f, 8.5f, 9.f, 4.f }, false);
        break;
    case Icon::Chip:          // ekran kartı / işlemci
        p.rect(-6.f, -6.f, 6.f, 6.f, 1.8f);
        p.rect(-2.5f, -2.5f, 2.5f, 2.5f, 0.8f);
        for (int i = -1; i <= 1; ++i) {
            const float k = 3.5f * static_cast<float>(i);
            p.line(k, -6.f, k, -9.f);  p.line(k, 6.f, k, 9.f);
            p.line(-6.f, k, -9.f, k);  p.line(6.f, k, 9.f, k);
        }
        break;
    case Icon::Eye:
    case Icon::EyeOff:   // yazı tipi yoksa: badem göz + bebek (+ çapraz çizgi)
        p.path({ -9.f, 0.f, -4.5f, -5.f, 0.f, -6.f, 4.5f, -5.f, 9.f, 0.f, 4.5f, 5.f, 0.f, 6.f, -4.5f, 5.f }, true);
        p.circle(0.f, 0.f, 2.5f);
        if (icon == Icon::EyeOff) p.line(-8.f, -8.f, 8.f, 8.f);
        break;
    case Icon::Info:
        p.circle(0.f, 0.f, 8.5f);
        p.line(0.f, -0.5f, 0.f, 4.5f);
        p.dot(0.f, -4.f, 1.2f);
        break;

    // ── Bileşen türleri ─────────────────────────────────────────────────
    case Icon::Text:          // büyük "T"
        p.line(-7.f, -7.5f, 7.f, -7.5f);
        p.line(0.f, -7.5f, 0.f, 8.f);
        break;
    case Icon::Sound:         // hoparlör + iki dalga
        p.path({ -8.5f, -3.f, -4.5f, -3.f, 0.5f, -7.5f, 0.5f, 7.5f, -4.5f, 3.f, -8.5f, 3.f }, true);
        p.arc(1.f, 0.f, 4.5f, -0.9f, 0.9f);
        p.arc(1.f, 0.f, 8.f, -0.9f, 0.9f);
        break;
    case Icon::Spark:         // dört köşeli parıltı + küçük nokta
        p.path({ -2.f, -8.5f, 0.f, -2.f, 2.f, -8.5f });
        p.line(0.f, -8.5f, 0.f, 8.5f);
        p.line(-8.5f, 0.f, 8.5f, 0.f);
        p.dot(6.f, -6.f, 1.4f);
        p.dot(-6.f, 6.f, 1.1f);
        break;
    case Icon::Polygon:       // beşgen
        p.path({ 0.f, -8.f, 7.6f, -2.5f, 4.7f, 6.5f, -4.7f, 6.5f, -7.6f, -2.5f }, true);
        break;
    case Icon::Line:          // kalın zikzak çizgi
        p.path({ -8.5f, 5.5f, -3.f, -4.5f, 2.5f, 3.5f, 8.5f, -5.5f });
        break;
    case Icon::Capsule: {     // dikey kapsül: iki yarım daire + yan kenarlar
        std::vector<float> pts;
        for (int end = 0; end < 2; ++end) {
            const float dir = end == 0 ? -1.f : 1.f;
            for (int i = 0; i <= 8; ++i) {
                const float a = 3.14159f * static_cast<float>(i) / 8.f;
                pts.push_back(-std::cos(a) * 4.8f * dir);
                pts.push_back(dir * 3.6f + std::sin(a) * 4.8f * dir);
            }
        }
        p.path(pts, true);
        break;
    }
    case Icon::UIButton:      // yuvarlak köşeli düğme ve yazısı
        p.rect(-9.f, -5.5f, 9.f, 5.5f, 3.f);
        p.line(-4.f, 0.f, 4.f, 0.f);
        break;
    case Icon::UIPanel:       // başlık çubuklu pencere
        p.rect(-9.f, -8.f, 9.f, 8.f, 2.5f);
        p.line(-9.f, -3.f, 9.f, -3.f);
        break;
    case Icon::UISlider:      // ray ve tutamak
        p.line(-9.f, 0.f, 9.f, 0.f);
        p.circle(2.f, 0.f, 3.2f);
        break;
    case Icon::UICheck:       // kutu ve onay işareti
        p.rect(-8.f, -8.f, 8.f, 8.f, 2.5f);
        p.path({ -4.5f, 0.5f, -1.2f, 3.8f, 4.8f, -3.6f });
        break;
    case Icon::UILayout:      // alt alta dizilmiş üç satır
        p.rect(-8.5f, -8.5f, 8.5f, 8.5f, 2.f);
        p.line(-5.f, -4.f, 5.f, -4.f);
        p.line(-5.f, 0.f, 5.f, 0.f);
        p.line(-5.f, 4.f, 5.f, 4.f);
        break;
    case Icon::UIImage:       // çerçeve, dağ ve güneş
        p.rect(-9.f, -7.f, 9.f, 7.f, 2.f);
        p.path({ -9.f, 5.f, -3.f, -1.f, 1.f, 3.f, 4.f, 0.5f, 9.f, 5.f });
        p.dot(4.f, -3.5f, 1.4f);
        break;
    case Icon::UIProgress:    // dolmakta olan çubuk
        p.rect(-9.f, -4.f, 9.f, 4.f, 2.f);
        p.line(-6.f, 0.f, 2.f, 0.f);
        break;
    case Icon::Joint:         // menteşe: iki halka ve aralarında çubuk
        p.circle(-4.6f, 4.6f, 2.8f);
        p.circle(4.6f, -4.6f, 2.8f);
        p.line(-2.6f, 2.6f, 2.6f, -2.6f);
        break;
    case Icon::Shader:        // damla (renk / boya): kullanıcı shader'ı
        p.path({ 0.f, -8.5f, 0.2f, -7.7f, 1.5f, -5.3f, 4.f, -1.9f, 6.3f, 1.9f, 6.7f, 5.3f,
                 4.3f, 7.7f, 0.f, 8.5f, -4.3f, 7.7f, -6.7f, 5.3f, -6.3f, 1.9f, -4.f, -1.9f,
                 -1.5f, -5.3f, -0.2f, -7.7f }, true);
        p.dot(-2.4f, 3.2f, 1.2f);
        break;
    case Icon::Light:         // güneş: daire + sekiz ışın
        p.circle(0.f, 0.f, 3.6f);
        for (int i = 0; i < 8; ++i) {
            const float a = static_cast<float>(i) * 0.785398f;
            const float ca = std::cos(a), sa = std::sin(a);
            p.line(ca * 6.f, sa * 6.f, ca * 8.8f, sa * 8.8f);
        }
        break;
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  ToolButton — durum renkli, tooltip'li, yuvarlatılmış ikon düğmesi
// ════════════════════════════════════════════════════════════════════════════
bool ToolButton(const char* id, Icon icon, bool active, bool enabled,
                const char* tooltip, ImVec2 size, ImU32 activeColOverride,
                const char* visibleLabel) {
    const auto& pal = EditorTheme::pal();

    if (!enabled) ImGui::BeginDisabled();
    ImGui::InvisibleButton(id, size);
    bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
    // Devre dışı Pause/Step gibi kontroller de neden kapalı olduklarını
    // tooltip ile anlatabilsin.
    bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    bool held    = ImGui::IsItemActive();
    if (!enabled) ImGui::EndDisabled();

    // ── Animasyon durumları ──────────────────────────────────────────────
    //  Hepsi 0→1 arası YUMUŞAK geçer; ImGui'nin ani durum sıçramaları yerine
    //  düğme üzerine gelince/basınca hareket "akar".
    const ImGuiID itemId = ImGui::GetItemID();
    const float hoverT  = EditorAnim::approach(itemId, (hovered && enabled) ? 1.f : 0.f, 16.f);
    const float pressT  = EditorAnim::approach(itemId ^ 0x1u, (held && enabled) ? 1.f : 0.f, 30.f);
    const float activeT = EditorAnim::toggle(itemId, active, 15.f);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    const bool labeled = visibleLabel && visibleLabel[0];

    // Basılıyken düğme 1 px içeri çöker — dokunsal geri bildirim.
    const float sink = pressT * 1.f;
    mn.y += sink; mx.y += sink;

    ImVec2 c(labeled ? mn.x + size.y * 0.52f : (mn.x + mx.x) * 0.5f,
             (mn.y + mx.y) * 0.5f);

    // ── zemin ───────────────────────────────────────────────────────────
    ImU32 accent = activeColOverride ? activeColOverride
                                     : EditorTheme::U32(pal.accent);
    const float rounding = 7.f;

    if (enabled) {
        // Hover ve basılı zemin sırayla harmanlanır; aktif (toggle) durum
        // aksan dolgusuyla üstüne biner.
        const ImU32 restBg  = IM_COL32(0, 0, 0, 0);
        const ImU32 hoverBg = EditorTheme::U32(pal.bg2);
        const ImU32 pressBg = EditorTheme::U32(pal.bg3);

        ImU32 bg = EditorAnim::mixU32(restBg, hoverBg, hoverT);
        bg = EditorAnim::mixU32(bg, pressBg, pressT);
        bg = EditorAnim::mixU32(bg, accent, activeT);
        if (((bg >> IM_COL32_A_SHIFT) & 0xFF) > 0)
            dl->AddRectFilled(mn, mx, bg, rounding);

        // İnce kenarlık yalnız hover'da ve yumuşakça belirir.
        if (hoverT > 0.01f && activeT < 0.99f) {
            ImVec4 bc = pal.border;
            bc.w *= hoverT * (1.f - activeT);
            dl->AddRect(mn, mx, EditorTheme::U32(bc), rounding, 0, 1.f);
        }

        // Aktif (seçili) düğmenin ALTINDA büyüyen aksan çizgisi — hangi
        // aracın seçili olduğu bir bakışta okunur.
        if (activeT > 0.01f) {
            const float w = (mx.x - mn.x) * 0.55f * EditorAnim::smoothstep(activeT);
            const float cx = (mn.x + mx.x) * 0.5f;
            ImVec4 lc = ImGui::ColorConvertU32ToFloat4(accent);
            lc.w *= activeT;
            dl->AddLine(ImVec2(cx - w * 0.5f, mx.y + 1.f),
                        ImVec2(cx + w * 0.5f, mx.y + 1.f),
                        EditorTheme::U32(lc), 2.f);
        }
    }

    // ── ikon rengi: aktif zeminde kontrast, pasifte metin tonu ──────────
    ImVec4 icv;
    if (!enabled) {
        // Devre dışı ikon SOLUK ama TAM OPAK çizilir. İkonlar yuvarlak uç ve
        // köşe için çizgi + düğüm dairelerinin üst üste binmesiyle oluşur;
        // yarı saydam bir renkte her örtüşme iki kez harmanlanıp koyu leke
        // bırakıyor, ikon lekeli/bozuk görünüyordu. Soluk görünümü alfayla
        // değil, rengi panel zeminine doğru harmanlayarak elde ediyoruz.
        icv = EditorTheme::mix(pal.bg1, pal.textDim, 0.45f);
        icv.w = 1.f;
    } else {
        // Pasif → hover renk geçişi de animasyonlu.
        const ImVec4 rest    = EditorTheme::mix(pal.text, pal.textDim, 0.25f);
        const ImVec4 hovered4 = pal.text;
        ImVec4 a = activeColOverride
                 ? ImGui::ColorConvertU32ToFloat4(activeColOverride) : pal.accent;
        const float lum = 0.299f * a.x + 0.587f * a.y + 0.114f * a.z;
        const ImVec4 onAccent = lum > 0.6f ? ImVec4(0.08f, 0.09f, 0.10f, 1.f)
                                           : ImVec4(1.f, 1.f, 1.f, 1.f);
        icv = EditorAnim::mix(rest, hovered4, hoverT);
        icv = EditorAnim::mix(icv, onAccent, activeT);
    }

    // İkon hover'da %6 büyür, basılıyken hafif küçülür — canlı ama abartısız.
    const float scale = 1.f + hoverT * 0.06f - pressT * 0.05f;
    const float half = std::min(size.x, size.y) * 0.30f * scale;
    DrawIcon(dl, icon, c, half, EditorTheme::U32(icv), 1.7f);
    if (labeled) {
        ImVec2 ts = ImGui::CalcTextSize(visibleLabel);
        dl->AddText(ImVec2(mn.x + size.y, mn.y + (size.y - ts.y) * 0.5f),
                    EditorTheme::U32(icv), visibleLabel);
    }

    if (tooltip && tooltip[0] &&
        ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled |
                             ImGuiHoveredFlags_DelayNormal)) {
        ImGui::BeginTooltip();
        ImGui::TextUnformatted(tooltip);
        ImGui::EndTooltip();
    }
    return clicked && enabled;
}

// ════════════════════════════════════════════════════════════════════════════
//  FilledButton — dolgulu eylem düğmesi (Oynat, Kaydet, Oluştur)
// ════════════════════════════════════════════════════════════════════════════
bool FilledButton(const char* id, Icon icon, const char* label, ImU32 fill,
                  ImVec2 size, const char* tooltip, bool enabled) {
    if (!enabled) ImGui::BeginDisabled();
    ImGui::InvisibleButton(id, size);
    const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    const bool held    = ImGui::IsItemActive();
    if (!enabled) ImGui::EndDisabled();

    const ImGuiID itemId = ImGui::GetItemID();
    const float hoverT = EditorAnim::approach(itemId, (hovered && enabled) ? 1.f : 0.f, 16.f);
    const float pressT = EditorAnim::approach(itemId ^ 0x1u, (held && enabled) ? 1.f : 0.f, 30.f);

    const ImVec4 base = ImGui::ColorConvertU32ToFloat4(fill);
    const ImVec4 fg = EditorTheme::onAccent(base);
    // Üzerine gelince zemin yazı rengine doğru hafifçe açılır/koyulaşır.
    ImVec4 bg = EditorTheme::mix(base, fg, 0.12f * hoverT + 0.08f * pressT);
    ImVec4 ink = fg;
    if (!enabled) {
        bg = EditorTheme::mix(EditorTheme::pal().bg1, base, 0.35f);
        ink = EditorTheme::mix(bg, fg, 0.45f);
        ink.w = 1.f;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    mn.y += pressT; mx.y += pressT;
    dl->AddRectFilled(mn, mx, EditorTheme::U32(bg), 8.f);

    const float cy = (mn.y + mx.y) * 0.5f;
    const bool labeled = label && label[0];
    const ImVec2 ts = labeled ? ImGui::CalcTextSize(label) : ImVec2(0.f, 0.f);
    const float iconW = 14.f, gap = labeled ? 7.f : 0.f;
    const float x0 = mn.x + (size.x - (iconW + gap + ts.x)) * 0.5f;
    DrawIcon(dl, icon, ImVec2(x0 + iconW * 0.5f, cy), 6.f, EditorTheme::U32(ink), 1.8f);
    if (labeled)
        dl->AddText(ImVec2(x0 + iconW + gap, cy - ts.y * 0.5f), EditorTheme::U32(ink), label);

    if (tooltip && tooltip[0] &&
        ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("%s", tooltip);
    return clicked && enabled;
}

// ════════════════════════════════════════════════════════════════════════════
//  ActivityButton — sol dikey gezinme çubuğunun düğmesi
// ════════════════════════════════════════════════════════════════════════════
bool ActivityButton(const char* id, Icon icon, bool active, const char* tooltip,
                    float size) {
    const auto& pal = EditorTheme::pal();
    ImGui::InvisibleButton(id, ImVec2(size, size));
    const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
    const bool hovered = ImGui::IsItemHovered();

    const ImGuiID itemId = ImGui::GetItemID();
    const float hoverT  = EditorAnim::approach(itemId, hovered ? 1.f : 0.f, 16.f);
    const float activeT = EditorAnim::toggle(itemId, active, 15.f);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    const ImVec2 inset(5.f, 3.f);

    // Zemin: hover'da ve aktifken yumuşak kabartma.
    const float bgT = std::max(hoverT * 0.7f, activeT);
    if (bgT > 0.01f) {
        ImVec4 bg = pal.bg2;
        bg.w *= bgT;
        dl->AddRectFilled(ImVec2(mn.x + inset.x, mn.y + inset.y),
                          ImVec2(mx.x - inset.x, mx.y - inset.y),
                          EditorTheme::U32(bg), 8.f);
    }
    // Aktif öğe: sol kenarda aksan şeridi (VS Code etkinlik çubuğu dili).
    if (activeT > 0.01f) {
        const float h = (mx.y - mn.y - 16.f) * EditorAnim::smoothstep(activeT);
        const float cy = (mn.y + mx.y) * 0.5f;
        ImVec4 ac = pal.accent;
        ac.w *= activeT;
        dl->AddRectFilled(ImVec2(mn.x, cy - h * 0.5f), ImVec2(mn.x + 3.f, cy + h * 0.5f),
                          EditorTheme::U32(ac), 1.5f);
    }

    ImVec4 icv = EditorAnim::mix(EditorTheme::mix(pal.text, pal.textDim, 0.45f),
                                 pal.text, std::max(hoverT, activeT));
    if (activeT > 0.01f) icv = EditorAnim::mix(icv, pal.accentHi, activeT * 0.35f);
    DrawIcon(dl, icon, ImVec2((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f),
             size * 0.24f, EditorTheme::U32(icv), 1.7f);

    if (tooltip && tooltip[0] && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        // İpucu imlecin değil düğmenin SAĞINDA açılır: çubuğun üstünü örtmez.
        ImGui::SetNextWindowPos(ImVec2(mx.x + 6.f, (mn.y + mx.y) * 0.5f),
                                ImGuiCond_Always, ImVec2(0.f, 0.5f));
        ImGui::BeginTooltip();
        ImGui::TextUnformatted(tooltip);
        ImGui::EndTooltip();
    }
    return clicked;
}

// ════════════════════════════════════════════════════════════════════════════
//  DropdownArrow — düğmeye yapışık "▾" seçenek listesi açıcı
// ════════════════════════════════════════════════════════════════════════════
void DrawChevron(ImDrawList* dl, ImVec2 c, float half, ImU32 col) {
    const ImVec2 pts[3] = { ImVec2(c.x - half, c.y - half * 0.5f),
                            ImVec2(c.x,        c.y + half * 0.5f),
                            ImVec2(c.x + half, c.y - half * 0.5f) };
    dl->AddPolyline(pts, 3, col, 0, 1.6f);
}

bool DropdownArrow(const char* id, const char* popupId, float anchorLeftX,
                   ImVec2 size, bool enabled, const char* tooltip) {
    const auto& pal = EditorTheme::pal();
    if (!enabled) ImGui::BeginDisabled();
    ImGui::InvisibleButton(id, size);
    const bool clicked = enabled && ImGui::IsItemClicked(ImGuiMouseButton_Left);
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    if (!enabled) ImGui::EndDisabled();

    const bool open = ImGui::IsPopupOpen(popupId);
    const ImGuiID itemId = ImGui::GetItemID();
    const float hoverT = EditorAnim::approach(itemId, (hovered && enabled) || open ? 1.f : 0.f, 16.f);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    if (hoverT > 0.01f) {
        ImVec4 bg = pal.bg2;
        bg.w *= hoverT;
        dl->AddRectFilled(mn, mx, EditorTheme::U32(bg), 6.f);
    }
    ImVec4 col = enabled ? EditorAnim::mix(pal.textDim, pal.text, hoverT)
                         : EditorTheme::mix(pal.bg1, pal.textDim, 0.45f);
    col.w = 1.f;
    DrawChevron(dl, ImVec2((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f + 0.5f),
                3.6f, EditorTheme::U32(col));

    if (tooltip && tooltip[0] && hovered && !open &&
        ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled |
                             ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("%s", tooltip);

    if (clicked) {
        ImGui::SetNextWindowPos(ImVec2(anchorLeftX, mx.y + 4.f));
        ImGui::OpenPopup(popupId);
    }
    return clicked;
}

// ════════════════════════════════════════════════════════════════════════════
// ── Kod fontları ────────────────────────────────────────────────────────────
namespace {
    ImFont* g_codeFont = nullptr;
    ImFont* g_codeFontBold = nullptr;
    float   g_codeFontSize = 0.f;
}

void SetCodeFonts(ImFont* regular, ImFont* bold, float size) {
    g_codeFont = regular;
    g_codeFontBold = bold;
    g_codeFontSize = size;
}

ImFont* CodeFont()     { return g_codeFont; }
ImFont* CodeFontBold() { return g_codeFontBold; }
float   CodeFontSize() { return g_codeFontSize; }

namespace { ImFont* g_consoleFont = nullptr; }
void    SetConsoleFont(ImFont* font) { g_consoleFont = font; }
ImFont* ConsoleFont() { return g_consoleFont; }

// ── Kod fontu kataloğu ──────────────────────────────────────────────────────
namespace {

std::vector<CodeFontEntry> g_codeFontCatalog;

bool fileExists(const std::string& path) {
    if (path.empty()) return false;
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec);
}

// Fontların aranacağı klasörler. Proje klasörü bilerek EN BAŞTA: kullanıcı
// kendi fontunu koyduysa sistem fontlarının önüne geçsin.
std::vector<std::string> fontSearchDirectories() {
    // Önce projenin fontları, sonra motorla gelen fontlar, sonra sistem.
    std::vector<std::string> dirs = { "Assets/fonts", "assets/fonts" };
    if (const std::filesystem::path engine = PlatformPaths::engineDataDirectory(); !engine.empty())
        dirs.push_back((engine / "Assets" / "fonts").string());
#if defined(__APPLE__)
    dirs.insert(dirs.end(), {
        "/System/Library/Fonts", "/System/Library/Fonts/Supplemental",
        "/Library/Fonts",
    });
    if (const char* home = std::getenv("HOME"))
        dirs.push_back(std::string(home) + "/Library/Fonts");
#elif defined(_WIN32)
    dirs.push_back("C:/Windows/Fonts");
    if (const char* localAppData = std::getenv("LOCALAPPDATA"))
        dirs.push_back(std::string(localAppData) + "/Microsoft/Windows/Fonts");
#else
    dirs.insert(dirs.end(), {
        "/usr/share/fonts/truetype", "/usr/share/fonts/opentype",
        "/usr/local/share/fonts",
    });
    if (const char* home = std::getenv("HOME")) {
        dirs.push_back(std::string(home) + "/.fonts");
        dirs.push_back(std::string(home) + "/.local/share/fonts");
    }
#endif
    return dirs;
}

// Bir dosya adını klasörlerde (Linux'ta alt klasörler dahil) arar.
std::string findFontFile(const std::vector<std::string>& dirs,
                         const std::string& fileName) {
    std::error_code ec;
    for (const std::string& dir : dirs) {
        const std::string direct = dir + "/" + fileName;
        if (fileExists(direct)) return direct;
#if !defined(__APPLE__) && !defined(_WIN32)
        // Linux dağıtımları fontları üretici alt klasörlerine dağıtır.
        if (!std::filesystem::is_directory(dir, ec)) { ec.clear(); continue; }
        for (std::filesystem::recursive_directory_iterator
                 it(dir, std::filesystem::directory_options::skip_permission_denied, ec), end;
             it != end && !ec; it.increment(ec)) {
            if (it->is_regular_file(ec) && it->path().filename() == fileName)
                return it->path().string();
        }
        ec.clear();
#endif
    }
    return {};
}

struct KnownFont {
    const char* name;
    const char* regular;
    unsigned    regularFace;
    const char* bold;        // nullptr → kalın yüz yok
    unsigned    boldFace;
};

} // namespace

void BuildCodeFontCatalog() {
    g_codeFontCatalog.clear();
    const std::vector<std::string> dirs = fontSearchDirectories();

    // Yaygın kodlama fontları. Kurulu olmayanlar listeye hiç girmez, bu yüzden
    // kullanıcı yalnız gerçekten kullanabileceği fontları görür.
    static const KnownFont known[] = {
        { "JetBrains Mono",   "JetBrainsMono-Regular.ttf", 0, "JetBrainsMono-Bold.ttf",   0 },
        { "Fira Code",        "FiraCode-Regular.ttf",      0, "FiraCode-Bold.ttf",        0 },
        { "Cascadia Code",    "CascadiaCode-Regular.ttf",  0, "CascadiaCode-Bold.ttf",    0 },
        // Windows'ta kurulu olan değişken (variable) sürüm: tek dosyada tüm
        // ağırlıklar, ayrı bir kalın yüz dosyası yoktur.
        { "Cascadia Code",    "CascadiaCode.ttf",          0, nullptr,                    0 },
        { "Cascadia Mono",    "CascadiaMono.ttf",          0, nullptr,                    0 },
        { "Source Code Pro",  "SourceCodePro-Regular.ttf", 0, "SourceCodePro-Bold.ttf",   0 },
        { "IBM Plex Mono",    "IBMPlexMono-Regular.ttf",   0, "IBMPlexMono-Bold.ttf",     0 },
        // ── Retro / piksel fontlar ──────────────────────────────────────
        // Kalın yüzleri yoktur: dönemin metin modlarında da yoktu. Piksel
        // ızgarasına oturdukları için tam sayı puntolarda en iyi görünürler
        // (VGA 8×16 için 16, 32; VT323 için 16, 24).
        { "VT323 (DEC terminal)",   "VT323-Regular.ttf",             0, nullptr, 0 },
        { "PxPlus IBM VGA (DOS)",   "PxPlusIBMVGA8-Regular.ttf",     0, nullptr, 0 },
        { "Fixedsys Excelsior",     "FixedsysExcelsior-Regular.ttf", 0, nullptr, 0 },
        { "Hack",             "Hack-Regular.ttf",          0, "Hack-Bold.ttf",            0 },
        { "Inconsolata",      "Inconsolata-Regular.ttf",   0, "Inconsolata-Bold.ttf",     0 },
        { "Roboto Mono",      "RobotoMono-Regular.ttf",    0, "RobotoMono-Bold.ttf",      0 },
        { "Ubuntu Mono",      "UbuntuMono-R.ttf",          0, "UbuntuMono-B.ttf",         0 },
#if defined(__APPLE__)
        { "Menlo",            "Menlo.ttc",                 0, "Menlo.ttc",                1 },
        { "SF Mono",          "SFNSMono.ttf",              0, nullptr,                    0 },
        { "Monaco",           "Monaco.ttf",                0, nullptr,                    0 },
        { "Courier",          "Courier.ttc",               0, "Courier.ttc",              1 },
#elif defined(_WIN32)
        { "Consolas",         "consola.ttf",               0, "consolab.ttf",             0 },
        { "Courier New",      "cour.ttf",                  0, "courbd.ttf",               0 },
        { "Lucida Console",   "lucon.ttf",                 0, nullptr,                    0 },
#else
        { "DejaVu Sans Mono", "DejaVuSansMono.ttf",        0, "DejaVuSansMono-Bold.ttf",  0 },
        { "Liberation Mono",  "LiberationMono-Regular.ttf",0, "LiberationMono-Bold.ttf",  0 },
        { "Noto Sans Mono",   "NotoSansMono-Regular.ttf",  0, "NotoSansMono-Bold.ttf",    0 },
#endif
    };

    for (const KnownFont& candidate : known) {
        const std::string regular = findFontFile(dirs, candidate.regular);
        if (regular.empty()) continue;
        CodeFontEntry entry;
        entry.name = candidate.name;
        entry.regularPath = regular;
        entry.regularFace = candidate.regularFace;
        if (candidate.bold) {
            entry.boldPath = (std::string(candidate.bold) == candidate.regular)
                                 ? regular : findFontFile(dirs, candidate.bold);
            entry.boldFace = candidate.boldFace;
        }
        g_codeFontCatalog.push_back(std::move(entry));
    }

    // Assets/fonts/ altındaki HER font: kullanıcı yeni bir font istiyorsa
    // dosyayı buraya atması yeter. "X-Regular.ttf" ile "X-Bold.ttf" eşlenir.
    std::error_code ec;
    std::vector<std::string> fontDirs = { "Assets/fonts", "assets/fonts" };
    if (const std::filesystem::path engine = PlatformPaths::engineDataDirectory(); !engine.empty())
        fontDirs.push_back((engine / "Assets" / "fonts").string());
    for (const std::string& projectDir : fontDirs) {
        if (!std::filesystem::is_directory(projectDir, ec)) { ec.clear(); continue; }
        std::vector<std::filesystem::path> files;
        for (const std::filesystem::directory_entry& item :
             std::filesystem::directory_iterator(projectDir, ec)) {
            if (!item.is_regular_file(ec)) continue;
            std::string extension = item.path().extension().string();
            std::transform(extension.begin(), extension.end(), extension.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (extension == ".ttf" || extension == ".otf" || extension == ".ttc")
                files.push_back(item.path());
        }
        ec.clear();
        std::sort(files.begin(), files.end());
        for (const std::filesystem::path& file : files) {
            const std::string stem = file.stem().string();
            // Kalın yüzler ayrı girdi olarak listelenmez; eşleri olarak bulunur.
            if (stem.size() > 5 &&
                stem.compare(stem.size() - 5, 5, "-Bold") == 0) continue;
            CodeFontEntry entry;
            entry.regularPath = file.string();
            std::string base = stem;
            if (base.size() > 8 && base.compare(base.size() - 8, 8, "-Regular") == 0)
                base = base.substr(0, base.size() - 8);
            entry.name = base + " (proje)";
            const std::filesystem::path bold =
                file.parent_path() / (base + "-Bold" + file.extension().string());
            if (fileExists(bold.string())) entry.boldPath = bold.string();
            // Aynı dosya sistem listesinden zaten geldiyse tekrar ekleme.
            const bool duplicate = std::any_of(
                g_codeFontCatalog.begin(), g_codeFontCatalog.end(),
                [&](const CodeFontEntry& e) { return e.regularPath == entry.regularPath; });
            if (!duplicate) g_codeFontCatalog.push_back(std::move(entry));
        }
    }
}

const std::vector<CodeFontEntry>& CodeFontCatalog() { return g_codeFontCatalog; }

// ════════════════════════════════════════════════════════════════════════════
void VSep(float height) {
    ImGui::SameLine(0.f, 8.f);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float y0 = p.y + (ImGui::GetFrameHeight() - height) * 0.5f;
    ImGui::GetWindowDrawList()->AddLine(
        ImVec2(p.x, y0), ImVec2(p.x, y0 + height),
        EditorTheme::U32(EditorTheme::pal().border), 1.f);
    ImGui::Dummy(ImVec2(1.f, height));
    ImGui::SameLine(0.f, 8.f);
}

void Badge(const char* text, ImU32 bg, ImU32 fg, bool pulsing) {
    ImVec2 ts = ImGui::CalcTextSize(text);
    ImVec2 pad(8.f, 3.f);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 mx(p.x + ts.x + pad.x * 2.f, p.y + ts.y + pad.y * 2.f);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // PLAY gibi "canlı" durumlarda rozet yumuşakça nefes alır: kullanıcı
    // simülasyonun çalıştığını göz ucuyla bile fark eder.
    if (pulsing) {
        const float t = EditorAnim::pulse(1.6f);
        ImVec4 glow = ImGui::ColorConvertU32ToFloat4(bg);
        glow.w *= 0.25f + 0.35f * t;
        const float grow = 2.f + 2.f * t;
        dl->AddRectFilled(ImVec2(p.x - grow, p.y - grow),
                          ImVec2(mx.x + grow, mx.y + grow),
                          EditorTheme::U32(glow), (mx.y - p.y) * 0.5f + grow);
    }

    dl->AddRectFilled(p, mx, bg, (mx.y - p.y) * 0.5f);
    dl->AddText(ImVec2(p.x + pad.x, p.y + pad.y), fg, text);
    ImGui::Dummy(ImVec2(mx.x - p.x, mx.y - p.y));
}

// ════════════════════════════════════════════════════════════════════════════
//  Animasyonlu liste satırı
// ════════════════════════════════════════════════════════════════════════════
bool RowSelectable(const char* id, const char* label, bool selected,
                   const Icon* icon, ImU32 iconColor, float indent) {
    const auto& pal = EditorTheme::pal();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Liste satırları form alanlarından DAHA KOMPAKT olmalı: FramePadding
    // girdi kutuları için ferah seçildi, ama uzun listelerde aynı yükseklik
    // ekrana sığan öğe sayısını yarıya düşürürdü.
    const float height = ImGui::GetTextLineHeight() + 9.f;
    const float width  = ImGui::GetContentRegionAvail().x;

    ImGui::InvisibleButton(id, ImVec2(width > 0.f ? width : 1.f, height));
    const bool clicked  = ImGui::IsItemClicked(ImGuiMouseButton_Left);
    const bool hovered  = ImGui::IsItemHovered();
    const bool held     = ImGui::IsItemActive();

    const ImGuiID itemId = ImGui::GetItemID();
    const float hoverT = EditorAnim::approach(itemId, hovered ? 1.f : 0.f, 18.f);
    const float selT   = EditorAnim::toggle(itemId, selected, 16.f);
    const float pressT = EditorAnim::approach(itemId ^ 0x2u, held ? 1.f : 0.f, 30.f);

    const ImVec2 mn = ImGui::GetItemRectMin();
    const ImVec2 mx = ImGui::GetItemRectMax();
    const float rounding = 6.f;

    // Zemin: seçiliyken aksanın soluk hâli, hover'da nötr kabartma.
    ImVec4 selBg = pal.accent; selBg.w = 0.22f + 0.10f * pressT;
    ImVec4 hovBg = pal.bg2;    hovBg.w = 0.85f;
    ImU32 bg = EditorAnim::mixU32(IM_COL32(0, 0, 0, 0),
                                  EditorTheme::U32(hovBg), hoverT * (1.f - selT));
    bg = EditorAnim::mixU32(bg, EditorTheme::U32(selBg), selT);
    if (((bg >> IM_COL32_A_SHIFT) & 0xFF) > 0)
        dl->AddRectFilled(mn, mx, bg, rounding);

    // Seçili satırın solunda yukarıdan aşağı büyüyen aksan çubuğu.
    if (selT > 0.01f) {
        const float grow = EditorAnim::smoothstep(selT);
        const float cy = (mn.y + mx.y) * 0.5f;
        const float halfH = (mx.y - mn.y) * 0.5f * grow;
        ImVec4 barColor = pal.accent; barColor.w = selT;
        dl->AddRectFilled(ImVec2(mn.x, cy - halfH),
                          ImVec2(mn.x + 3.f, cy + halfH),
                          EditorTheme::U32(barColor), 2.f);
    }

    // İçerik: hover'da 2 px sağa kayar — dokunsal, dikkat dağıtmayan hareket.
    float x = mn.x + 8.f + indent + hoverT * 2.f;
    const float cy = (mn.y + mx.y) * 0.5f;

    if (icon) {
        const ImU32 col = iconColor ? iconColor : EditorTheme::U32(pal.textDim);
        DrawIcon(dl, *icon, ImVec2(x + 7.f, cy), 6.5f, col, 1.6f);
        x += 20.f;
    }

    ImVec4 textColor = EditorAnim::mix(EditorTheme::mix(pal.text, pal.textDim, 0.15f),
                                       pal.text, std::max(hoverT, selT));
    const ImVec2 ts = ImGui::CalcTextSize(label);
    dl->AddText(ImVec2(x, cy - ts.y * 0.5f), EditorTheme::U32(textColor), label);

    return clicked;
}

void RowTrailingText(const char* text, float minX) {
    if (!text || !text[0]) return;
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const ImVec2 mn = ImGui::GetItemRectMin();
    const ImVec2 mx = ImGui::GetItemRectMax();
    const float x = mx.x - ts.x - 8.f;
    if (minX >= 0.f && x < minX) return;
    ImVec4 col = EditorTheme::pal().textDim; col.w = 0.75f;
    ImGui::GetWindowDrawList()->AddText(
        ImVec2(x, (mn.y + mx.y) * 0.5f - ts.y * 0.5f),
        EditorTheme::U32(col), text);
}

// ════════════════════════════════════════════════════════════════════════════
//  Animasyonlu bölüm başlığı
// ════════════════════════════════════════════════════════════════════════════
bool SectionHeader(const char* id, const char* label, bool* open) {
    const auto& pal = EditorTheme::pal();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float height = ImGui::GetTextLineHeight() + 12.f;
    const float width  = ImGui::GetContentRegionAvail().x;

    ImGui::InvisibleButton(id, ImVec2(width > 0.f ? width : 1.f, height));
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && open) *open = !*open;

    const ImGuiID itemId = ImGui::GetItemID();
    const float hoverT = EditorAnim::approach(itemId, ImGui::IsItemHovered() ? 1.f : 0.f, 18.f);
    const float openT  = EditorAnim::toggle(itemId, open && *open, 18.f);

    const ImVec2 mn = ImGui::GetItemRectMin();
    const ImVec2 mx = ImGui::GetItemRectMax();

    ImVec4 bg = pal.bg1; bg.w = 0.55f + 0.45f * hoverT;
    dl->AddRectFilled(mn, mx, EditorTheme::U32(bg), 6.f);
    if (openT > 0.01f) {
        ImVec4 accent = pal.accent; accent.w = 0.85f * openT;
        dl->AddRectFilled(ImVec2(mn.x, mn.y), ImVec2(mn.x + 3.f, mx.y),
                          EditorTheme::U32(accent), 2.f);
    }

    // Chevron: kapalıyken sağa, açıkken aşağı bakar; ARADA döner.
    const float cy = (mn.y + mx.y) * 0.5f;
    const float cx = mn.x + 14.f;
    const float angle = openT * 1.5707963f;      // 0° → 90°
    const float r = 4.2f;
    auto rot = [&](float dx, float dy) {
        const float ca = std::cos(angle), sa = std::sin(angle);
        return ImVec2(cx + dx * ca - dy * sa, cy + dx * sa + dy * ca);
    };
    ImVec4 chev = EditorAnim::mix(pal.textDim, pal.text, hoverT);
    dl->AddLine(rot(-r * 0.4f, -r), rot(r * 0.6f, 0.f), EditorTheme::U32(chev), 1.8f);
    dl->AddLine(rot(r * 0.6f, 0.f), rot(-r * 0.4f, r), EditorTheme::U32(chev), 1.8f);

    const ImVec2 ts = ImGui::CalcTextSize(label);
    ImVec4 textColor = EditorAnim::mix(pal.text, pal.text, hoverT);
    dl->AddText(ImVec2(mn.x + 28.f, cy - ts.y * 0.5f),
                EditorTheme::U32(textColor), label);

    return open && *open;
}

void SmoothBar(const char* id, float fraction, ImVec2 size, ImU32 color) {
    const auto& pal = EditorTheme::pal();
    fraction = fraction < 0.f ? 0.f : (fraction > 1.f ? 1.f : fraction);

    const ImGuiID key = ImGui::GetID(id);
    const float shown = EditorAnim::approach(key, fraction, 10.f);

    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 mx(p.x + size.x, p.y + size.y);
    const float r = size.y * 0.5f;

    dl->AddRectFilled(p, mx, EditorTheme::U32(pal.bg1), r);
    if (shown > 0.001f)
        dl->AddRectFilled(p, ImVec2(p.x + size.x * shown, mx.y),
                          color ? color : EditorTheme::U32(pal.accent), r);
    ImGui::Dummy(size);
}

} // namespace EditorUI

namespace EditorUI {

// ════════════════════════════════════════════════════════════════════════════
//  Özellik ızgarası — etiket solda, alan sağda
// ════════════════════════════════════════════════════════════════════════════
bool ColorField(const char* id, float* col, float width) {
    const auto& pal = EditorTheme::pal();
    ImGui::PushID(id);
    const float w = std::max(width > 0.f ? width : ImGui::GetContentRegionAvail().x, 40.f);
    const float h = ImGui::GetFrameHeight();
    if (ImGui::InvisibleButton("##swatch", ImVec2(w, h))) ImGui::OpenPopup("##picker");
    const bool hovered = ImGui::IsItemHovered();
    const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float rounding = ImGui::GetStyle().FrameRounding;
    dl->AddRectFilled(mn, mx, ImGui::GetColorU32(hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg),
                      rounding);
    const ImVec2 in0(mn.x + 3.f, mn.y + 3.f), in1(mx.x - 3.f, mx.y - 3.f);
    const ImVec4 c(col[0], col[1], col[2], col[3]);
    ImGui::RenderColorRectWithAlphaCheckerboard(dl, in0, in1, ImGui::GetColorU32(c),
                                                6.f, ImVec2(0.f, 0.f), rounding - 2.f);
    FrameEdge(dl, mn, mx, hovered, ImGui::IsPopupOpen("##picker"));

    // Değer: renk opaksa renge göre koyu/beyaz, saydamsa tema metni.
    char text[32];
    const int r = static_cast<int>(std::lround(std::clamp(col[0], 0.f, 1.f) * 255.f));
    const int g = static_cast<int>(std::lround(std::clamp(col[1], 0.f, 1.f) * 255.f));
    const int b = static_cast<int>(std::lround(std::clamp(col[2], 0.f, 1.f) * 255.f));
    if (col[3] < 0.995f)
        std::snprintf(text, sizeof(text), "#%02X%02X%02X  %%%d", r, g, b,
                      static_cast<int>(std::lround(col[3] * 100.f)));
    else
        std::snprintf(text, sizeof(text), "#%02X%02X%02X", r, g, b);
    const ImVec4 ink = col[3] > 0.5f ? EditorTheme::onAccent(c) : pal.text;
    const ImVec2 ts = ImGui::CalcTextSize(text);
    dl->AddText(ImVec2(in0.x + 8.f, (mn.y + mx.y - ts.y) * 0.5f), EditorTheme::U32(ink), text);
    if (hovered && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("Rengi değiştirmek için tıkla");

    bool changed = false;
    if (ImGui::BeginPopup("##picker")) {
        ImGui::SetNextItemWidth(220.f);
        changed = ImGui::ColorPicker4("##pick", col,
                                      ImGuiColorEditFlags_AlphaBar |
                                      ImGuiColorEditFlags_AlphaPreviewHalf |
                                      ImGuiColorEditFlags_DisplayRGB |
                                      ImGuiColorEditFlags_DisplayHex);
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return changed;
}

bool BeginCombo(const char* id, const char* preview) {
    const auto& pal = EditorTheme::pal();
    // Çerçeve, ImGui'nin gizli etiketli combo'suyla aynı yere düşer. Açıkken
    // BeginCombo liste penceresine geçtiği için çizim listesi ÖNCEDEN alınır.
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 mn = ImGui::GetCursorScreenPos();
    const ImVec2 mx(mn.x + ImGui::CalcItemWidth(), mn.y + ImGui::GetFrameHeight());
    const bool hovered = ImGui::IsMouseHoveringRect(mn, mx) && ImGui::IsWindowHovered();

    const bool open = ImGui::BeginCombo(id, "", ImGuiComboFlags_NoArrowButton);

    const float arrowW = 26.f;
    const float padX = ImGui::GetStyle().FramePadding.x;
    const float cy = (mn.y + mx.y) * 0.5f;
    if (preview && preview[0]) {
        // Sığmayan seçim "…" ile kısalır; tam adı ipucunda.
        const ImVec2 ts = ImGui::CalcTextSize(preview);
        const float left = mn.x + padX, right = mx.x - arrowW;
        ImGui::PushStyleColor(ImGuiCol_Text, pal.text);
        ImGui::RenderTextEllipsis(dl, ImVec2(left, cy - ts.y * 0.5f), ImVec2(right, cy + ts.y * 0.5f), right,
                                  preview, nullptr, &ts);
        ImGui::PopStyleColor();
        if (hovered && !open && ts.x > right - left) ImGui::SetTooltip("%s", preview);
    }
    DrawChevron(dl, ImVec2(mx.x - arrowW * 0.5f - 2.f, cy + 0.5f), 3.6f,
                EditorTheme::U32(hovered || open ? pal.text : pal.textDim));
    return open;
}

bool BeginIconMenu(const char* label, Icon icon, bool enabled) {
    const auto& pal = EditorTheme::pal();
    // Simge satırın soluna, menü öğesi çizildikten sonra (vurgunun üstünde)
    // ana pencerenin listesine konur; yazı simgeye yer bırakan boşlukla başlar.
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float lineH = ImGui::GetTextLineHeight();
    char padded[128];
    std::snprintf(padded, sizeof(padded), "      %s", label);
    // Alt pencere, menünün açıldığı panelin iç boşluğunu (sahnede sıfır) almasın.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.f, 8.f));
    const bool open = ImGui::BeginMenu(padded, enabled);
    ImGui::PopStyleVar();
    DrawIcon(dl, icon, ImVec2(pos.x + 9.f, pos.y + lineH * 0.5f), 6.5f,
             EditorTheme::U32(enabled ? pal.accent : pal.textDim), 1.6f);
    return open;
}

bool MenuSearchBox(const char* id, char* buffer, std::size_t size, const char* hint, float width) {
    if (ImGui::IsWindowAppearing()) {
        buffer[0] = '\0';
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(width);
    ImGui::InputTextWithHint(id, hint, buffer, size);
    ImGui::Spacing();
    return buffer[0] != '\0';
}

int Segmented(const char* id, const char* const* labels, int count, int selected) {
    if (count <= 0) return -1;
    const auto& pal = EditorTheme::pal();
    const float gap = 4.f;
    const float avail = ImGui::GetContentRegionAvail().x;
    std::vector<float> widths(static_cast<std::size_t>(count));
    float textTotal = 0.f;
    for (int i = 0; i < count; ++i) {
        widths[static_cast<std::size_t>(i)] = ImGui::CalcTextSize(labels[i]).x;
        textTotal += widths[static_cast<std::size_t>(i)];
    }
    // Kalan boşluk parçalara EŞİT dağıtılır: her yazının iki yanında aynı
    // pay kalır. Yer yetmezse eşit genişliğe düşülür.
    const float spare = avail - gap * static_cast<float>(count - 1) - textTotal;
    for (auto& w : widths)
        w = spare > 0.f ? w + spare / static_cast<float>(count)
                        : (avail - gap * static_cast<float>(count - 1)) / static_cast<float>(count);

    int clicked = -1;
    ImGui::PushID(id);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                        ImVec2(4.f, ImGui::GetStyle().FramePadding.y));
    for (int i = 0; i < count; ++i) {
        if (i) ImGui::SameLine(0.f, gap);
        const bool on = i == selected;
        if (on) {
            ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::alpha(pal.accent, 0.22f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::alpha(pal.accent, 0.30f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorTheme::alpha(pal.accent, 0.38f));
            ImGui::PushStyleColor(ImGuiCol_Text, pal.light ? pal.accentLo : pal.accentHi);
        }
        ImGui::PushID(i);
        if (ImGui::Button(labels[i], ImVec2(widths[static_cast<std::size_t>(i)], 0.f)))
            clicked = i;
        ImGui::PopID();
        if (on) ImGui::PopStyleColor(4);
    }
    ImGui::PopStyleVar();
    ImGui::PopID();
    return clicked;
}

namespace {
// Dolan kaydırıcının ortak kısmı: zemin ve dolgu ImGui'nin kaydırıcısından
// ÖNCE çizilir; onun çerçevesi ve tutamacı saydamdır, değer yazısı üstte kalır.
template <typename Slide>
bool fillSlider(float fraction, Slide&& slide) {
    const auto& pal = EditorTheme::pal();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 mn = ImGui::GetCursorScreenPos();
    const ImVec2 mx(mn.x + ImGui::CalcItemWidth(), mn.y + ImGui::GetFrameHeight());
    const float rounding = ImGui::GetStyle().FrameRounding;
    const bool hovered = ImGui::IsMouseHoveringRect(mn, mx) && ImGui::IsWindowHovered();
    dl->AddRectFilled(mn, mx, ImGui::GetColorU32(hovered ? ImGuiCol_FrameBgHovered
                                                         : ImGuiCol_FrameBg), rounding);
    const float f = std::clamp(fraction, 0.f, 1.f);
    if (f > 0.f) {
        dl->AddRectFilled(mn, ImVec2(mn.x + (mx.x - mn.x) * f, mx.y),
                          EditorTheme::U32(EditorTheme::alpha(pal.accent, pal.light ? 0.28f : 0.34f)),
                          rounding, f >= 1.f ? ImDrawFlags_RoundCornersAll
                                             : ImDrawFlags_RoundCornersLeft);
    }
    const ImVec4 clear(0.f, 0.f, 0.f, 0.f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, clear);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, clear);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, clear);
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, clear);
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, clear);
    const bool changed = slide();
    ImGui::PopStyleColor(5);
    return changed;
}
} // namespace

bool SliderFloat(const char* id, float* v, float vMin, float vMax, const char* fmt, int flags) {
    const float range = vMax - vMin;
    float fill = range != 0.f ? (*v - vMin) / range : 0.f;
    if ((flags & ImGuiSliderFlags_Logarithmic) && vMin > 0.f && vMax > vMin)
        fill = std::log(std::max(*v, vMin) / vMin) / std::log(vMax / vMin);
    return fillSlider(fill, [&] { return ImGui::SliderFloat(id, v, vMin, vMax, fmt, flags); });
}

bool SliderInt(const char* id, int* v, int vMin, int vMax, const char* fmt) {
    const int range = vMax - vMin;
    return fillSlider(range != 0 ? static_cast<float>(*v - vMin) / static_cast<float>(range) : 0.f,
                      [&] { return ImGui::SliderInt(id, v, vMin, vMax, fmt); });
}

bool BeginPanel(const char* name, bool* open, ImGuiWindowFlags flags) {
    const bool visible = ImGui::Begin(name, nullptr, flags);
    // Begin'den sonra "son öğe" pencerenin sekmesi/başlığıdır.
    if (open && ImGui::BeginPopupContextItem("##panel_tab_menu")) {
        if (ImGui::MenuItem("Paneli kapat")) *open = false;
        ImGui::EndPopup();
    }
    return visible;
}

bool ToggleChip(const char* label, bool* value, float width) {
    const auto& pal = EditorTheme::pal();
    const bool on = *value;
    if (on) {
        ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::alpha(pal.accent, 0.22f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::alpha(pal.accent, 0.30f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorTheme::alpha(pal.accent, 0.38f));
        ImGui::PushStyleColor(ImGuiCol_Text, pal.light ? pal.accentLo : pal.accentHi);
    }
    const bool clicked = ImGui::Button(label, ImVec2(width > 0.f ? width : -FLT_MIN, 0.f));
    if (on) ImGui::PopStyleColor(4);
    if (clicked) *value = !*value;
    return clicked;
}

bool BeginProperties(const char* id) {
    const float avail = ImGui::GetContentRegionAvail().x;
    const float labelW = std::clamp(avail * 0.36f, 78.f, 150.f);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(4.f, 3.f));
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_NoSavedSettings |
                                  ImGuiTableFlags_SizingFixedFit)) {
        ImGui::PopStyleVar();
        return false;
    }
    ImGui::TableSetupColumn("##label", ImGuiTableColumnFlags_WidthFixed, labelW);
    ImGui::TableSetupColumn("##value", ImGuiTableColumnFlags_WidthStretch);
    return true;
}

void Property(const char* label, const char* tooltip) {
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::pal().textDim);
    // Sütuna sığmayan uzun etiket ("Yerçekimi çarpanı") "…" ile kısalır;
    // tam adı ipucunun başında.
    const float avail = ImGui::GetContentRegionAvail().x;
    const ImVec2 size = ImGui::CalcTextSize(label);
    const bool clipped = size.x > avail && avail > 0.f;
    if (!clipped) {
        ImGui::TextUnformatted(label);
    } else {
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const float y = pos.y + ImGui::GetStyle().FramePadding.y;
        ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), ImVec2(pos.x, y), ImVec2(pos.x + avail, y + size.y),
                                  pos.x + avail, label, nullptr, &size);
        ImGui::Dummy(ImVec2(avail, ImGui::GetFrameHeight()));
    }
    ImGui::PopStyleColor();
    const bool hasTip = tooltip && tooltip[0];
    if ((hasTip || clipped) && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        if (clipped && hasTip) ImGui::SetTooltip("%s\n\n%s", label, tooltip);
        else ImGui::SetTooltip("%s", hasTip ? tooltip : label);
    }
    ImGui::TableSetColumnIndex(1);
    ImGui::SetNextItemWidth(-FLT_MIN);
}

void EndProperties() {
    ImGui::EndTable();
    ImGui::PopStyleVar();
}

bool DragVec2(const char* id, float* v, float speed, float vMin, float vMax, const char* fmt) {
    const float spacing = 4.f;
    const float total = ImGui::CalcItemWidth();
    const float each = std::max(20.f, (total - spacing) * 0.5f);
    char fx[32], fy[32];
    std::snprintf(fx, sizeof(fx), "X  %s", fmt);
    std::snprintf(fy, sizeof(fy), "Y  %s", fmt);
    const ImU32 axisCol[2] = { IM_COL32(238, 92, 104, 255), IM_COL32(104, 204, 118, 255) };

    bool changed = false;
    ImGui::PushID(id);
    for (int i = 0; i < 2; ++i) {
        if (i == 1) ImGui::SameLine(0.f, spacing);
        ImGui::SetNextItemWidth(each);
        ImGui::PushID(i);
        changed |= ImGui::DragFloat("##axis", &v[i], speed, vMin, vMax, i == 0 ? fx : fy);
        ImGui::PopID();
        // Eksen rengi: alanın solunda ince şerit (X kırmızı, Y yeşil).
        const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(mn.x + 2.f, mn.y + 5.f),
                                                  ImVec2(mn.x + 4.f, mx.y - 5.f),
                                                  axisCol[i], 1.f);
    }
    ImGui::PopID();
    return changed;
}

// ════════════════════════════════════════════════════════════════════════════
//  Bileşen kartı başlığı
// ════════════════════════════════════════════════════════════════════════════
bool ComponentHeader(const char* id, Icon icon, const char* title, bool* removeRequested) {
    const auto& pal = EditorTheme::pal();
    ImGui::PushID(id);
    bool* open = ImGui::GetStateStorage()->GetBoolRef(ImGui::GetID("##open"), true);

    const float height = ImGui::GetTextLineHeight() + 14.f;
    const float width = std::max(1.f, ImGui::GetContentRegionAvail().x);
    const float trashW = removeRequested ? height : 0.f;
    const ImVec2 start = ImGui::GetCursorScreenPos();

    ImGui::InvisibleButton("##hdr", ImVec2(std::max(1.f, width - trashW), height));
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) *open = !*open;
    const bool hovered = ImGui::IsItemHovered();
    const ImGuiID itemId = ImGui::GetItemID();
    const float hoverT = EditorAnim::approach(itemId, hovered ? 1.f : 0.f, 18.f);
    const float openT = EditorAnim::toggle(itemId, *open, 18.f);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 mn = start, mx(start.x + width, start.y + height);
    dl->AddRectFilled(mn, mx, EditorTheme::U32(EditorAnim::mix(pal.bg1, pal.bg2, hoverT)), 8.f);
    dl->AddRect(mn, mx, EditorTheme::U32(EditorTheme::alpha(pal.edge, 0.75f)), 8.f);

    // Chevron: kapalıyken sağa, açıkken aşağı bakar.
    const float cy = (mn.y + mx.y) * 0.5f;
    const float cx = mn.x + 13.f;
    const float angle = openT * 1.5707963f;
    auto rot = [&](float dx, float dy) {
        const float ca = std::cos(angle), sa = std::sin(angle);
        return ImVec2(cx + dx * ca - dy * sa, cy + dx * sa + dy * ca);
    };
    const ImU32 chev = EditorTheme::U32(pal.textDim);
    dl->AddLine(rot(-1.6f, -4.f), rot(2.4f, 0.f), chev, 1.6f);
    dl->AddLine(rot(2.4f, 0.f), rot(-1.6f, 4.f), chev, 1.6f);

    DrawIcon(dl, icon, ImVec2(mn.x + 34.f, cy), 6.5f, EditorTheme::U32(pal.accent), 1.6f);
    const ImVec2 ts = ImGui::CalcTextSize(title);
    dl->AddText(ImVec2(mn.x + 50.f, cy - ts.y * 0.5f), EditorTheme::U32(pal.text), title);

    if (removeRequested) {
        ImGui::SameLine(0.f, 0.f);
        ImGui::InvisibleButton("##remove", ImVec2(trashW, height));
        const bool trashHover = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) *removeRequested = true;
        if (trashHover) ImGui::SetTooltip("%s bileşenini kaldır", title);
        const ImVec2 tmn = ImGui::GetItemRectMin(), tmx = ImGui::GetItemRectMax();
        const ImU32 tc = trashHover ? IM_COL32(240, 96, 96, 255)
                                    : EditorTheme::U32(EditorTheme::mix(pal.bg1, pal.textDim, 0.7f));
        DrawIcon(dl, Icon::Trash, ImVec2((tmn.x + tmx.x) * 0.5f, (tmn.y + tmx.y) * 0.5f),
                 6.f, tc, 1.5f);
    }
    ImGui::PopID();
    if (*open) ImGui::Dummy(ImVec2(0.f, 2.f));
    return *open;
}

// ════════════════════════════════════════════════════════════════════════════
//  Proje dosyası seçici
// ════════════════════════════════════════════════════════════════════════════
namespace {

bool kindMatches(AssetKind kind, std::string ext) {
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    switch (kind) {
        case AssetKind::Image:  return AssetTypes::isImage(ext);
        case AssetKind::Audio:  return AssetTypes::isAudio(ext);
        case AssetKind::Font:   return AssetTypes::isFont(ext);
        case AssetKind::Shader: return ext == ".shader";
        case AssetKind::Theme:  return false;   // adın sonuna bakılır (ProjectFiles)
    }
    return false;
}

bool fileMatches(AssetKind kind, const std::filesystem::path& file) {
    if (kind == AssetKind::Theme) {
        const std::string name = file.filename().string();
        const std::string suffix = ".theme.json";
        return name.size() > suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
    }
    return kindMatches(kind, file.extension().string());
}

// Mutlak ya da göreli bir yolu proje köküne (çalışma dizini) göreli yazar.
std::string toProjectRelative(const std::string& path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root = fs::current_path(ec);
    fs::path p(path);
    if (p.is_absolute()) {
        const fs::path rel = fs::weakly_canonical(p, ec).lexically_relative(
            fs::weakly_canonical(root, ec));
        if (!rel.empty() && *rel.begin() != "..") return rel.generic_string();
    }
    return p.generic_string();
}

unsigned long long thumbnailFor(const std::string& path) {
    if (path.empty()) return 0;
    unsigned int tex = AssetManager::hasTexture(path) ? AssetManager::getTexture(path)
                                                      : AssetManager::loadTexture(path);
    return tex ? ImGuiBackend::textureId(tex) : 0;
}

Icon kindIcon(AssetKind kind) {
    switch (kind) {
        case AssetKind::Audio: return Icon::Sound;
        case AssetKind::Font:  return Icon::Text;
        case AssetKind::Shader: return Icon::Shader;
        case AssetKind::Theme: return Icon::UIPanel;
        default:               return Icon::Scene;
    }
}

// Dosya önizlemesi: görselse küçük resim, değilse tür ikonu.
void drawPreview(ImDrawList* dl, AssetKind kind, const std::string& path,
                 ImVec2 mn, ImVec2 mx, ImU32 iconCol) {
    if (kind == AssetKind::Font && !path.empty()) {
        if (ImFont* font = PreviewFont(path)) {
            const float size = (mx.y - mn.y) * 0.62f;
            const ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.f, "Aa");
            dl->AddText(font, size, ImVec2((mn.x + mx.x - ts.x) * 0.5f, (mn.y + mx.y - ts.y) * 0.5f),
                        EditorTheme::U32(EditorTheme::pal().text), "Aa");
            return;
        }
    }
    if (kind == AssetKind::Image) {
        if (const unsigned long long tid = thumbnailFor(path)) {
            dl->AddImageRounded((ImTextureID)tid, mn, mx, ImVec2(0, 1), ImVec2(1, 0),
                                IM_COL32_WHITE, 4.f);
            return;
        }
    }
    DrawIcon(dl, kindIcon(kind), ImVec2((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f),
             (mx.y - mn.y) * 0.34f, iconCol, 1.5f);
}

} // namespace

const std::vector<std::string>& ProjectFiles(AssetKind kind) {
    // Önbellek birkaç saniye ve proje kökü başınadır. Saat ImGui'den değil
    // std::chrono'dan okunur: şablonlar (EntityTemplates) arayüzsüz de çalışır.
    namespace fs = std::filesystem;
    struct Cache { std::vector<std::string> files; double stamp = -100.0; fs::path root; };
    static Cache caches[5];
    Cache& cache = caches[static_cast<int>(kind)];
    const double now = std::chrono::duration<double>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    std::error_code ec;
    const fs::path root = fs::current_path(ec);
    if (now - cache.stamp < 3.0 && root == cache.root) return cache.files;
    cache.stamp = now;
    cache.root = root;
    cache.files.clear();

    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator end;
    for (; !ec && it != end && cache.files.size() < 4000; it.increment(ec)) {
        std::error_code typeEc;
        const std::string name = it->path().filename().string();
        if (it->is_directory(typeEc)) {
            if (name.empty() || name[0] == '.' || name.rfind("build", 0) == 0 ||
                name == "vendor" || name == "export" || name == "x64" ||
                name == "CMakeFiles" || name == "node_modules" || it.depth() >= 6)
                it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(typeEc) || name.empty() || name[0] == '.') continue;
        if (fileMatches(kind, it->path()))
            cache.files.push_back(it->path().lexically_relative(root).generic_string());
    }
    std::sort(cache.files.begin(), cache.files.end());
    return cache.files;
}

bool AssetField(const char* id, std::string& path, AssetKind kind, const char* emptyLabel) {
    const auto& pal = EditorTheme::pal();
    const ImGuiStyle& style = ImGui::GetStyle();
    bool changed = false;
    ImGui::PushID(id);

    const float w = std::max(60.f, ImGui::CalcItemWidth());
    const float h = std::max(ImGui::GetFrameHeight(), 30.f);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##field", ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered();
    const bool open = ImGui::IsPopupOpen("##asset_list");
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) ImGui::OpenPopup("##asset_list");

    // Proje panelinden sürükle-bırak
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("ASSET_PATH")) {
            const std::string dropped(static_cast<const char*>(pl->Data));
            if (fileMatches(kind, std::filesystem::path(dropped))) {
                path = toProjectRelative(dropped);
                changed = true;
            }
        }
        ImGui::EndDragDropTarget();
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 mx(pos.x + w, pos.y + h);
    // Seçici bir alan gibi görünür (gömük zemin + kenar), açıkken aksan kenar.
    dl->AddRectFilled(pos, mx, ImGui::GetColorU32((hovered || open) ? ImGuiCol_FrameBgHovered
                                                                     : ImGuiCol_FrameBg),
                      style.FrameRounding);
    FrameEdge(dl, pos, mx, hovered, open);
    const float thumb = h - 8.f;
    const ImVec2 tmn(pos.x + 4.f, pos.y + 4.f), tmx(tmn.x + thumb, tmn.y + thumb);
    dl->AddRectFilled(tmn, tmx, EditorTheme::U32(pal.bg0), 4.f);
    drawPreview(dl, kind, path, tmn, tmx, EditorTheme::U32(pal.textDim));

    const std::string shown = path.empty() ? std::string(emptyLabel)
                                           : std::filesystem::path(path).filename().string();
    const ImVec2 ts = ImGui::CalcTextSize(shown.c_str());
    dl->PushClipRect(ImVec2(tmx.x + 6.f, pos.y), ImVec2(mx.x - 22.f, mx.y), true);
    dl->AddText(ImVec2(tmx.x + 8.f, pos.y + (h - ts.y) * 0.5f),
                EditorTheme::U32(path.empty() ? pal.textDim : pal.text), shown.c_str());
    dl->PopClipRect();
    DrawChevron(dl, ImVec2(mx.x - 12.f, pos.y + h * 0.5f + 0.5f), 3.6f,
                EditorTheme::U32(pal.textDim));
    if (hovered && !path.empty() && !open)
        ImGui::SetTooltip("%s\nTıkla: değiştir · Proje'den sürükleyip bırakabilirsin", path.c_str());

    // Boyut sınırı HER karede: satırlar genişliksiz (yazı çizim listesiyle) olduğu için
    // yalnız açılışta verilen sınır sonraki karelerde kaybolup liste ince bir şeride daralıyordu.
    // Altta liste kadar yer yoksa alanın üstünde açılır (alanı örtmez).
    constexpr float kListMaxH = 380.f;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float below = vp->WorkPos.y + vp->WorkSize.y - (pos.y + h + 3.f);
    const bool upward = below < kListMaxH && pos.y - vp->WorkPos.y > below;
    const float listMinW = std::max(w, 240.f);
    const float listX = std::max(vp->WorkPos.x, std::min(pos.x, vp->WorkPos.x + vp->WorkSize.x - listMinW - 4.f));
    ImGui::SetNextWindowPos(upward ? ImVec2(listX, pos.y - 3.f) : ImVec2(listX, pos.y + h + 3.f), ImGuiCond_Appearing,
                            upward ? ImVec2(0.f, 1.f) : ImVec2(0.f, 0.f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(listMinW, 0.f), ImVec2(std::max(w, 360.f), kListMaxH));
    if (ImGui::BeginPopup("##asset_list")) {
        static char filter[96] = "";
        if (ImGui::IsWindowAppearing()) { filter[0] = '\0'; ImGui::SetKeyboardFocusHere(); }
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##filter", "Ara...", filter, sizeof(filter));
        const bool searching = filter[0] != '\0';

        if (ImGui::Selectable("##none", path.empty(), 0, ImVec2(0.f, 26.f))) {
            if (!path.empty()) { path.clear(); changed = true; }
            ImGui::CloseCurrentPopup();
        }
        {
            const ImVec2 rmn = ImGui::GetItemRectMin();
            ImGui::GetWindowDrawList()->AddText(ImVec2(rmn.x + 32.f, rmn.y + 5.f),
                                                EditorTheme::U32(pal.textDim), "Yok (kaldır)");
        }
        ImGui::Separator();

        // Satırlar: dosyalar klasörlerine göre başlık altında (yol sırası klasörleri
        // bir arada tutar). Aramada düz liste, klasör dosya adının yanında.
        struct Row { const std::string* file; std::string folder; };   // file == nullptr → başlık
        const std::vector<std::string>& files = ProjectFiles(kind);
        std::vector<Row> rows;
        std::size_t matched = 0;
        bool manyFolders = false;
        {
            std::string firstDir;
            bool first = true;
            for (const std::string& f : files) {
                const std::string dir = std::filesystem::path(f).parent_path().generic_string();
                if (first) { firstDir = dir; first = false; }
                else if (dir != firstDir) { manyFolders = true; break; }
            }
        }
        const bool grouped = !searching && manyFolders;
        std::string lastDir = "\x01";
        for (const std::string& f : files) {
            if (searching && !TextSearch::containsQuery(f, filter)) continue;
            ++matched;
            if (grouped) {
                const std::string dir = std::filesystem::path(f).parent_path().generic_string();
                if (dir != lastDir) {
                    rows.push_back({ nullptr, dir.empty() ? "Proje kökü" : dir + "/" });
                    lastDir = dir;
                }
            }
            rows.push_back({ &f, {} });
        }
        if (matched == 0)
            ImGui::TextDisabled(files.empty() ? "Projede bu türden dosya yok."
                                              : "Eşleşen dosya yok.");

        // Dosyalar kendi kaydırma alanında: arama kutusu ve "Yok" üstte sabit kalır.
        const float listH = std::min(static_cast<float>(rows.size()) * 30.f, 300.f);
        if (!rows.empty()) ImGui::BeginChild("##asset_files", ImVec2(0.f, listH));
        // Açılışta seçili dosya görünür olsun (uzun listede aşağıda kalıyordu). İlk
        // karelerde pencerenin içerik yüksekliği henüz yok: kaydırma birkaç kare yinelenir.
        static int s_revealFrames = 0;
        if (ImGui::IsWindowAppearing()) s_revealFrames = 3;
        if (s_revealFrames > 0 && --s_revealFrames >= 0 && !path.empty() && !searching)
            for (std::size_t i = 0; i < rows.size(); ++i)
                if (rows[i].file && *rows[i].file == path) {
                    ImGui::SetScrollY(ImGui::GetCursorPosY() + static_cast<float>(i) * 30.f - 90.f);
                    break;
                }
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(rows.size()), 30.f);
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const Row& row = rows[static_cast<size_t>(i)];
                if (!row.file) {   // klasör başlığı (satır yüksekliği dosyalarla aynı)
                    ImGui::Dummy(ImVec2(1.f, 26.f));
                    const ImVec2 rmn = ImGui::GetItemRectMin();
                    ImDrawList* pdl = ImGui::GetWindowDrawList();
                    DrawIcon(pdl, Icon::Folder, ImVec2(rmn.x + 12.f, rmn.y + 15.f), 6.f,
                             EditorTheme::U32(pal.textDim), 1.5f);
                    pdl->AddText(ImVec2(rmn.x + 28.f, rmn.y + 7.f), EditorTheme::U32(pal.textDim),
                                 row.folder.c_str());
                    continue;
                }
                const std::string& f = *row.file;
                ImGui::PushID(f.c_str());
                if (ImGui::Selectable("##file", f == path, 0, ImVec2(0.f, 26.f))) {
                    if (f != path) { path = f; changed = true; }
                    ImGui::CloseCurrentPopup();
                }
                const ImVec2 rmn = ImGui::GetItemRectMin();
                ImDrawList* pdl = ImGui::GetWindowDrawList();
                // Gruplu listede dosyalar başlığının altında içeriden başlar.
                const float indent = grouped ? 14.f : 0.f;
                drawPreview(pdl, kind, f, ImVec2(rmn.x + indent + 2.f, rmn.y + 2.f),
                            ImVec2(rmn.x + indent + 24.f, rmn.y + 24.f), EditorTheme::U32(pal.textDim));
                const std::filesystem::path fp(f);
                const std::string name = fp.filename().string();
                // Yazı tipi kendi biçimiyle (yüklendiyse): görerek seçilir.
                ImFont* face = kind == AssetKind::Font ? PreviewFont(f) : nullptr;
                if (face) pdl->AddText(face, 18.f, ImVec2(rmn.x + indent + 32.f, rmn.y + 3.f), EditorTheme::U32(pal.text),
                                       name.c_str());
                else pdl->AddText(ImVec2(rmn.x + indent + 32.f, rmn.y + 5.f), EditorTheme::U32(pal.text),
                                  name.c_str());
                const std::string dir = fp.parent_path().generic_string();
                if (!grouped && !dir.empty()) {
                    const float nameW = face ? face->CalcTextSizeA(18.f, FLT_MAX, 0.f, name.c_str()).x
                                             : ImGui::CalcTextSize(name.c_str()).x;
                    const float nx = rmn.x + 40.f + nameW;
                    pdl->AddText(ImVec2(nx, rmn.y + 5.f), EditorTheme::U32(pal.textDim),
                                 dir.c_str());
                }
                ImGui::PopID();
            }
        }
        if (!rows.empty()) ImGui::EndChild();
        ImGui::EndPopup();
    }

    ImGui::PopID();
    return changed;
}

// ── Yazı tipi önizlemesi ─────────────────────────────────────────────────────
namespace {
std::unordered_map<std::string, ImFont*>& previewFonts() {
    static std::unordered_map<std::string, ImFont*> fonts;   // nullptr: yüklenemedi
    return fonts;
}
std::vector<std::string>& pendingPreviewFonts() {
    static std::vector<std::string> pending;
    return pending;
}
} // namespace

ImFont* PreviewFont(const std::string& path) {
    const auto it = previewFonts().find(path);
    if (it != previewFonts().end()) return it->second;
    auto& pending = pendingPreviewFonts();
    if (std::find(pending.begin(), pending.end(), path) == pending.end()) pending.push_back(path);
    return nullptr;
}

std::vector<std::string> TakePendingPreviewFonts() { return std::exchange(pendingPreviewFonts(), {}); }

void SetPreviewFont(const std::string& path, ImFont* font) { previewFonts()[path] = font; }

// ── Ses önizlemesi ───────────────────────────────────────────────────────────
namespace {
AudioSourceComponent& previewSource() {
    static AudioSourceComponent source;
    return source;
}
} // namespace

void PlayAudioPreview(const std::string& path, float volume) {
    AudioSourceComponent& src = previewSource();
    if (src.filePath != path) AudioSource::stop(src);
    src.filePath = path;
    src.volume = volume;
    src.loop = false;
    AudioSource::play(src);
}

void StopAudioPreview() { AudioSource::stop(previewSource()); }

bool IsAudioPreviewPlaying(const std::string& path) {
    const AudioSourceComponent& src = previewSource();
    return (path.empty() || src.filePath == path) && AudioSource::isPlaying(src);
}

// ── Dosya yöneticisinde göster ───────────────────────────────────────────────
bool RevealInFileManager(const std::string& path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path target = fs::absolute(fs::u8path(path), ec);
#if defined(__APPLE__)
    return Process::launchDetached({ "/usr/bin/open", "-R", target.u8string() });
#elif defined(_WIN32)
    // "/select," ve yol ayrı argümanlar: boşluklu yol tırnaklanır, explorer
    // "/select, \"C:\\...\"" biçimini kabul eder.
    return Process::launchDetached({ "explorer.exe", "/select,", target.u8string() });
#else
    return Process::launchDetached({ "xdg-open", target.parent_path().u8string() });
#endif
}

const char* RevealLabel() {
#if defined(__APPLE__)
    return "Finder'da göster";
#elif defined(_WIN32)
    return "Gezgin'de göster";
#else
    return "Klasörde göster";
#endif
}

} // namespace EditorUI
