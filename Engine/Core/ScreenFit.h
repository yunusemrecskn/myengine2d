#pragma once
#include <cstdint>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  Ekran ölçekleme (C1.6) — oyunun taban çözünürlüğü pencereye nasıl oturur
//
//  Taban çözünürlük = proje ayarındaki oyun genişliği × yüksekliği (arayüz de
//  ona göre tasarlanır). Kipler (Godot'un stretch mode'u):
//    Kapalı        kamera pencereyi doğrudan izler: pencere büyüyünce daha çok
//                  dünya görünür (bu ayardan önceki davranış).
//    Tuval         dünya ve arayüz pencereye ölçeklenir, çizim pencerenin kendi
//                  çözünürlüğünde yapılır (keskin metin, yumuşak hareket).
//    Görüntü alanı oyun taban çözünürlükte bir ara hedefe çizilir, sonra en
//                  yakın komşu ile büyütülür (pixel-art: pikseller kare kalır).
//  En-boy oranı:
//    Koru     taban oran korunur, artan yer siyah bant olur
//    Genişlet kısa kenar tabana oturur, uzun kenarda dünyanın daha çoğu görünür
//    Ger      pencereye gerilir (oran bozulabilir)
//  Tam sayı ölçek: büyütme yalnız tam katlarla (2×, 3×…); pikseller eşit kalır.
//  Piksele oturtma: kamera konumu piksel ızgarasına yuvarlanır (titreşmez).
// ══════════════════════════════════════════════════════════════════════════════
enum class StretchMode : std::uint8_t { Disabled, Canvas, Viewport };
enum class StretchAspect : std::uint8_t { Keep, Expand, Ignore };

struct ScreenScaling {
    StretchMode   mode = StretchMode::Disabled;
    StretchAspect aspect = StretchAspect::Keep;
    bool          integerScale = false;
    bool          pixelSnap = false;
    int           baseWidth = 1280;
    int           baseHeight = 720;
};

// Bir karedeki yerleşim. Birimler: çıkış hedefinin mantıksal birimi (pencere
// noktası), köken sol üst.
struct ScreenLayout {
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f;   // oyunun çıkıştaki dikdörtgeni
    float viewW = 0.f, viewH = 0.f;             // kameranın 1× yakınlıkta gördüğü dünya boyutu
    int   targetW = 0, targetH = 0;             // ara hedef (piksel); 0 = doğrudan çıkışa
    float pixelUnit = 1.f;                      // bir ekran pikselinin dünya birimi (1× yakınlıkta)
};

namespace ScreenFit {
// outW/outH: çıkışın mantıksal boyutu; pixelRatio: nokta başına piksel (Retina 2).
ScreenLayout fit(const ScreenScaling& scaling, float outW, float outH, float pixelRatio = 1.f);

// project.json / game_boot.json adları: "disabled" | "canvas" | "viewport",
// "keep" | "expand" | "ignore". Tanınmayan ad varsayılandır.
const char* modeKey(StretchMode mode);
const char* aspectKey(StretchAspect aspect);
StretchMode parseMode(const std::string& key);
StretchAspect parseAspect(const std::string& key);
}
