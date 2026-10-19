#pragma once
#include <glm/glm.hpp>
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Arayüz (UI) — menüler, HUD, ayar ekranları (Godot Control karşılığı)
//
//  Her arayüz nesnesinde bir UIRect vardır: ebeveyninin dikdörtgenine (en
//  üstte ekrana) çapa + kayma ile tutunan bir dikdörtgen. Çapa (0,0) sol ALT,
//  (1,1) sağ üst köşedir; kaymalar UI birimidir ve Y yukarı bakar (motorun
//  geri kalanı gibi). UI birimi oyunun referans çözünürlüğüdür (project.json
//  → game.width × game.height): pencere büyüyünce arayüz en-boy oranını
//  koruyarak ölçeklenir, artan kenar köke eklenir.
//
//  Kapsayıcı (UIContainer) çocuklarını kendisi dizer: dikey/yatay kutu, ızgara,
//  ortala, kenar boşluğu. Kapsayıcının içindeki çocuğun çapaları yok sayılır;
//  boyutu en küçük boyutundan (yazı, minSize) gelir, expand ile artan yeri paylaşır.
//
//  Çizim sırası sahne ağacı sırasıdır (sonraki üstte). Arayüz dünyanın ve
//  ekran efektlerinin üstünde, ışıktan etkilenmeden çizilir. Etkileşim (fare,
//  klavye/gamepad odağı) Systems/UISystem'dedir; olaylar sahnenin EventBus'ına
//  UIButtonPressed / UIValueChanged / UIToggled olarak yayılır.
// ══════════════════════════════════════════════════════════════════════════════

enum class UIMouseFilter : std::uint8_t {
    Stop,     // fareyi yakalar: alttaki arayüz ve oyun almaz
    Pass,     // üstündeyken alttakiler de alır
    Ignore,   // yok sayar (etiket, kapsayıcı)
};

// Yatayda sol / orta / sağ, dikeyde alt / orta / üst.
enum class UIAlign : std::uint8_t { Begin, Center, End };

struct UIRectComponent {
    glm::vec2 anchorMin{ 0.5f, 0.5f };
    glm::vec2 anchorMax{ 0.5f, 0.5f };
    glm::vec2 offsetMin{ -100.f, -25.f };   // sol alt köşenin çapa noktasından kayması
    glm::vec2 offsetMax{ 100.f, 25.f };     // sağ üst köşenin kayması
    glm::vec2 minSize{ 0.f, 0.f };          // en küçük boyut (kapsayıcıda ve büyütmede)
    bool      expandX = false;              // kapsayıcıda artan genişliği paylaşır
    bool      expandY = false;
    bool      visible = true;               // gizliyse kendisi ve çocukları çizilmez
    UIMouseFilter mouseFilter = UIMouseFilter::Stop;
    // Görünür olunca (odak boştaysa) klavye/gamepad odağını alır: menünün ilk
    // düğmesi. Odak yalnız böyle ya da Script::focusUI ile verilir; oyun
    // tuşları (ok, boşluk) HUD düğmelerine kendiliğinden geçmez.
    bool      autoFocus = false;
    // Fare üstünde bekleyince çıkan ipucu (boşsa yok). Çeviri anahtarı da olabilir.
    std::string tooltip;

    // Çalışma zamanı: UI::layout yazar (UI birimi; kökün sol altı 0,0).
    glm::vec2 rectMin{ 0.f, 0.f };
    glm::vec2 rectMax{ 0.f, 0.f };
    bool      shown = false;                // kendisi ve bütün ebeveynleri görünür
    // Kaydırma kutusunun içindeyse görünen alan (dışı kırpılır ve tıklanmaz).
    bool      clipped = false;
    glm::vec2 clipMin{ 0.f, 0.f };
    glm::vec2 clipMax{ 0.f, 0.f };
    bool visibleAt(const glm::vec2& p) const {
        return contains(p) && (!clipped || (p.x >= clipMin.x && p.y >= clipMin.y && p.x <= clipMax.x && p.y <= clipMax.y));
    }

    glm::vec2 size() const { return rectMax - rectMin; }
    glm::vec2 center() const { return (rectMin + rectMax) * 0.5f; }
    bool contains(const glm::vec2& p) const {
        return p.x >= rectMin.x && p.y >= rectMin.y && p.x <= rectMax.x && p.y <= rectMax.y;
    }

    // Hazır yerleşimler (Godot "Layout" menüsü).
    void setFullRect(float margin = 0.f) {
        anchorMin = { 0.f, 0.f };
        anchorMax = { 1.f, 1.f };
        offsetMin = { margin, margin };
        offsetMax = { -margin, -margin };
    }
    // Çapa noktası (0..1) ve boyut: kutu o noktada ortalanır.
    void setAnchored(const glm::vec2& anchor, const glm::vec2& size,
                     const glm::vec2& offset = { 0.f, 0.f }) {
        anchorMin = anchorMax = anchor;
        offsetMin = offset - size * 0.5f;
        offsetMax = offset + size * 0.5f;
    }
};

// Kutu görünümü: panel zemini ve düğmenin durumları.
struct UIStyle {
    glm::vec4   color{ 0.11f, 0.13f, 0.18f, 0.94f };
    glm::vec4   borderColor{ 1.f, 1.f, 1.f, 0.10f };
    float       borderWidth = 1.f;
    float       cornerRadius = 10.f;
    // Resim seçilirse zemin odur (renkle çarpılır) ve 9 dilimle gerilir.
    std::string texturePath;
    glm::vec4   slice{ 0.f };       // 9 dilim payları (resim pikseli): sol, alt, sağ, üst
    unsigned    textureID = 0;      // çalışma zamanı

    bool operator==(const UIStyle& o) const {
        return color == o.color && borderColor == o.borderColor && borderWidth == o.borderWidth &&
               cornerRadius == o.cornerRadius && texturePath == o.texturePath && slice == o.slice;
    }
    bool operator!=(const UIStyle& o) const { return !(*this == o); }

    static UIStyle flat(const glm::vec4& color, float radius = 10.f) {
        UIStyle s;
        s.color = color;
        s.cornerRadius = radius;
        s.borderWidth = 0.f;
        return s;
    }
};

struct UIPanelComponent {
    UIStyle style;
};

struct UILabelComponent {
    std::string text = "Yazı";      // çeviri anahtarı da olabilir (translations.csv)
    std::string fontPath;
    float       fontSize = 26.f;    // UI birimi
    glm::vec4   color{ 1.f, 1.f, 1.f, 1.f };
    UIAlign     hAlign = UIAlign::Begin;
    UIAlign     vAlign = UIAlign::Center;
    bool        wrap = false;       // sığmayan satır kelime sınırından bölünür
    bool        rich = false;       // zengin metin: [color=…], [b], [img] (Renderer/RichText.h)
    bool        fit = false;        // kutuya sığmayan yazı küçültülür (kutuyu büyütmez)
};

struct UIImageComponent {
    std::string texturePath;
    unsigned    textureID = 0;      // çalışma zamanı
    glm::vec4   color{ 1.f, 1.f, 1.f, 1.f };
    bool        keepAspect = true;  // en-boy oranı korunur, kutuda ortalanır
};

struct UIButtonComponent {
    std::string text = "Düğme";
    std::string fontPath;
    float       fontSize = 26.f;
    glm::vec4   textColor{ 1.f, 1.f, 1.f, 1.f };
    UIStyle     normal  = withBorder(UIStyle::flat({ 0.20f, 0.25f, 0.34f, 1.f }));
    UIStyle     hover   = withBorder(UIStyle::flat({ 0.26f, 0.32f, 0.44f, 1.f }));
    UIStyle     pressed = withBorder(UIStyle::flat({ 0.14f, 0.18f, 0.25f, 1.f }));
    UIStyle     disabledStyle = UIStyle::flat({ 0.17f, 0.18f, 0.21f, 0.75f });
    glm::vec4   focusColor{ 0.40f, 0.80f, 0.98f, 1.f };   // klavye/gamepad odağı
    bool        disabled = false;
    bool        toggleMode = false;   // basınca açık/kapalı kalır (toggled)
    bool        toggled = false;
    std::string clickSound;           // basınca çalınan ses (boşsa sessiz)
    // Ekran düğmesi (C1.11): fare ya da herhangi bir parmak üstündeyken bu
    // girdi eylemi basılı sayılır (dokunmatik kontroller; birden çok parmak).
    std::string action;

    // Çalışma zamanı (UI::update)
    bool hovered = false;
    bool held = false;          // fare basılı ve üstünde
    bool justPressed = false;   // bu karede basıldı (tıklandı ya da odakla onaylandı)

    static UIStyle withBorder(UIStyle s) {
        s.borderWidth = 1.f;
        s.borderColor = { 1.f, 1.f, 1.f, 0.12f };
        return s;
    }
};

struct UIProgressBarComponent {
    float       value = 50.f;
    float       minValue = 0.f;
    float       maxValue = 100.f;
    UIStyle     background = UIStyle::flat({ 0.08f, 0.09f, 0.12f, 0.92f }, 6.f);
    glm::vec4   fillColor{ 0.32f, 0.78f, 0.46f, 1.f };
    bool        vertical = false;    // aşağıdan yukarı dolar
    bool        showPercent = false; // ortada "%NN" yazar (font gerekir)
    std::string fontPath;
    float       fontSize = 20.f;
    glm::vec4   textColor{ 1.f, 1.f, 1.f, 1.f };

    float ratio() const {
        const float span = maxValue - minValue;
        if (span <= 0.f) return 0.f;
        const float r = (value - minValue) / span;
        return r < 0.f ? 0.f : (r > 1.f ? 1.f : r);
    }
};

struct UISliderComponent {
    float     value = 50.f;
    float     minValue = 0.f;
    float     maxValue = 100.f;
    float     step = 1.f;            // 0 = sürekli
    glm::vec4 trackColor{ 0.08f, 0.09f, 0.12f, 0.95f };
    glm::vec4 fillColor{ 0.40f, 0.80f, 0.98f, 1.f };
    glm::vec4 knobColor{ 0.96f, 0.97f, 0.99f, 1.f };
    bool      disabled = false;

    // Çalışma zamanı
    bool hovered = false;
    bool dragging = false;
    bool justChanged = false;   // bu karede değer değişti

    float ratio() const {
        const float span = maxValue - minValue;
        if (span <= 0.f) return 0.f;
        const float r = (value - minValue) / span;
        return r < 0.f ? 0.f : (r > 1.f ? 1.f : r);
    }
};

struct UICheckBoxComponent {
    std::string text = "Seçenek";
    std::string fontPath;
    float       fontSize = 24.f;
    glm::vec4   textColor{ 1.f, 1.f, 1.f, 1.f };
    glm::vec4   boxColor{ 0.08f, 0.09f, 0.12f, 0.95f };
    glm::vec4   checkColor{ 0.40f, 0.80f, 0.98f, 1.f };
    bool        checked = false;
    bool        disabled = false;

    // Çalışma zamanı
    bool hovered = false;
    bool justToggled = false;
};

// ─── Tema (Godot Theme) ────────────────────────────────────────────────────
//  Bu nesneye ve bütün alt arayüz nesnelerine bir tema dosyası (.theme.json)
//  uygular: yazı tipi, punto, yazı rengi, vurgu rengi, panel ve düğme
//  görünümü, kutu renkleri. Kontrolün kendisinde değiştirilmiş (varsayılandan
//  farklı) alanlar temayı ezer; değiştirilmemiş alanlar temadan gelir. Alt
//  nesnede başka bir tema varsa o dalda o geçerlidir.
struct UIThemeComponent {
    std::string themePath;
};

// ─── Metin kutusu (Godot LineEdit) ─────────────────────────────────────────
//  Tıklayınca (ya da klavye odağındayken Enter ile) yazılır; Enter gönderir,
//  Esc bırakır. Yazarken klavye oyun eylemlerine gitmez. IME (Çince, Japonca,
//  Korece giriş pencereleri) desteklenir. Seçim (shift+ok) yoktur.
struct UILineEditComponent {
    std::string text;
    std::string placeholder = "Yazın...";   // boşken soluk görünen yazı (çeviri anahtarı olabilir)
    std::string fontPath;
    float       fontSize = 24.f;
    glm::vec4   textColor{ 1.f, 1.f, 1.f, 1.f };
    glm::vec4   placeholderColor{ 1.f, 1.f, 1.f, 0.4f };
    glm::vec4   boxColor{ 0.06f, 0.07f, 0.10f, 0.95f };
    glm::vec4   borderColor{ 1.f, 1.f, 1.f, 0.16f };
    glm::vec4   focusColor{ 0.40f, 0.80f, 0.98f, 1.f };
    float       cornerRadius = 8.f;
    int         maxLength = 0;              // harf sayısı; 0 = sınırsız
    bool        secret = false;             // parola: harfler • görünür
    bool        disabled = false;

    // Çalışma zamanı
    bool        editing = false;
    std::size_t caret = 0;                  // bayt konumu (UTF-8 harf sınırında)
    float       scrollX = 0.f;              // uzun yazıda imleç görünsün diye kayma (piksel)
    double      blinkStart = 0.0;           // imlecin yanıp sönmesi (saniye)
    bool        justChanged = false;        // bu karede yazı değişti
    bool        justSubmitted = false;      // bu karede Enter'a basıldı
};

// ─── Açılır liste (Godot OptionButton) ─────────────────────────────────────
//  Tıklayınca (ya da odaktayken Enter ile) seçenekler kutunun altında açılır
//  (sığmazsa üstünde); fare ya da ok tuşları + Enter seçer, Esc ya da dışarı
//  tıklamak kapatır. Seçenekler satır başına bir tane (çeviri anahtarı olabilir).
struct UIDropdownComponent {
    std::string items = "Kolay\nOrta\nZor";
    int         selected = 0;
    std::string fontPath;
    float       fontSize = 24.f;
    glm::vec4   textColor{ 1.f, 1.f, 1.f, 1.f };
    glm::vec4   boxColor{ 0.20f, 0.25f, 0.34f, 1.f };
    glm::vec4   hoverColor{ 0.26f, 0.32f, 0.44f, 1.f };
    glm::vec4   listColor{ 0.09f, 0.10f, 0.14f, 0.98f };
    glm::vec4   highlightColor{ 0.40f, 0.80f, 0.98f, 0.30f };
    float       cornerRadius = 8.f;
    bool        disabled = false;

    // Çalışma zamanı
    bool open = false;
    int  highlighted = -1;      // açıkken farenin/okların üstündeki seçenek
    bool hovered = false;
    bool justChanged = false;   // bu karede seçim değişti

    std::vector<std::string> itemList() const {
        std::vector<std::string> out;
        std::size_t start = 0;
        while (start <= items.size()) {
            std::size_t end = items.find('\n', start);
            if (end == std::string::npos) end = items.size();
            std::string item = items.substr(start, end - start);
            if (!item.empty() && item.back() == '\r') item.pop_back();
            if (!item.empty()) out.push_back(item);
            start = end + 1;
        }
        return out;
    }
};

// ─── Sekmeler (Godot TabContainer) ─────────────────────────────────────────
//  Arayüz çocuklarının her biri bir sayfadır, sekme başlığı çocuğun adıdır.
//  Yalnız seçili sayfa görünür; sayfalar sekme çubuğunun altındaki alana
//  tutunur. Sekmeye tıklamak ya da odaktayken sol/sağ değiştirir.
struct UITabsComponent {
    int         current = 0;
    std::string fontPath;
    float       fontSize = 22.f;
    glm::vec4   textColor{ 1.f, 1.f, 1.f, 1.f };
    glm::vec4   tabColor{ 0.13f, 0.15f, 0.20f, 1.f };
    glm::vec4   activeColor{ 0.22f, 0.27f, 0.37f, 1.f };
    glm::vec4   hoverColor{ 0.17f, 0.20f, 0.27f, 1.f };
    float       tabHeight = 40.f;

    // Çalışma zamanı: UI::layout yazar (UI birimi)
    std::vector<glm::vec4>   tabRects;      // minX, minY, maxX, maxY
    std::vector<std::string> titles;
    int  hoveredTab = -1;
    bool justChanged = false;
};

// ─── Kaydırma kutusu (Godot ScrollContainer) ───────────────────────────────
//  Çocukları kutudan büyük olabilen bir içerik alanına tutunur (çoğunlukla
//  tam kaplayan tek bir dikey kutu); kutunun dışında kalan kırpılır. Fare
//  tekerleği (Shift ile yatay), kaydırma çubuğunu sürükleme ve klavye odağı
//  kaydırır. Kutunun en küçük boyutu içeriğinden gelmez (kaydırmanın amacı).
struct UIScrollComponent {
    bool      vertical = true;
    bool      horizontal = false;
    float     wheelStep = 60.f;            // tekerleğin bir çentiği (UI birimi)
    float     barWidth = 6.f;
    glm::vec4 barColor{ 1.f, 1.f, 1.f, 0.35f };
    bool      followFocus = true;          // klavye odağı görünmeyen kontrole geçince kaydırır

    // Çalışma zamanı (script Script::scrollUI ile de yazar)
    glm::vec2 scroll{ 0.f, 0.f };          // içeriğin kayması: x sağa, y aşağı (UI birimi)
    glm::vec2 contentSize{ 0.f, 0.f };     // UI::layout yazar
    glm::vec2 viewSize{ 0.f, 0.f };        // görünen alan (çubuk payı düşülmüş)
    int       dragAxis = -1;               // sürüklenen çubuk (0 yatay, 1 dikey)
    float     dragGrab = 0.f;              // tutamacın tutulduğu yer (oran)
    glm::vec2 maxScroll() const {
        return { horizontal ? std::max(0.f, contentSize.x - viewSize.x) : 0.f,
                 vertical ? std::max(0.f, contentSize.y - viewSize.y) : 0.f };
    }
};

struct UIContainerComponent {
    enum class Type : std::uint8_t {
        VBox,     // alt alta (ilk çocuk en üstte)
        HBox,     // yan yana (ilk çocuk solda)
        Grid,     // satır satır, columns sütun
        Center,   // çocuklar ortada, en küçük boyutlarında
        Margin,   // çocuklar iç kutuyu doldurur (padding kadar boşlukla)
    };
    Type      type = Type::VBox;
    float     spacing = 10.f;
    glm::vec4 padding{ 0.f };        // sol, üst, sağ, alt
    int       columns = 2;
    UIAlign   align = UIAlign::Begin;   // ana eksende: kutularda baştan / ortadan / sondan
};
