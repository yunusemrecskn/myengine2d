#pragma once
#include <glm/glm.hpp>

struct EnvironmentSettings;

// ══════════════════════════════════════════════════════════════════════════════
//  PostProcess — ekran efektleri (parlama, renk ayarı, vinyet)
//
//      PostProcess::begin(w, h, arkaPlan);   // sahne HDR ara hedefe çizilecek
//        ... sahne çizimi ...
//      PostProcess::end(ortam);              // efektler + çıkış hedefine birleştirme
//
//  begin, o an bağlı hedefi (pencere ya da editör viewport'u) çıkış olarak
//  hatırlar, RGBA16F bir ara hedefi bağlayıp arka plan rengiyle temizler.
//  end parlama zincirini çalıştırır (eşik → yarım çözünürlükten başlayan
//  dual-Kawase küçültme/büyütme, en çok 6 kademe) ve birleştirme geçişiyle
//  sonucu çıkış hedefine yazar; çıkış hedefi bağlı kalır (HUD üstüne çizilir).
//
//  Hedefler çıkış boyutuna göre havuzda tutulur: editör aynı karede farklı
//  boyutlarda iki viewport çizse de hedefler her kare yeniden kurulmaz.
//  Bütün geçişler GraphicsDevice::drawFullscreen ile — GL, Metal ve Vulkan'da
//  aynı shader (Renderer/RHI/shaders/post.*).
// ══════════════════════════════════════════════════════════════════════════════
class PostProcess {
public:
    // Ara hedef, o an bağlı çıkış hedefinin PİKSEL boyutunda kurulur (Retina'da
    // keskin kalsın). false → efekt uygulanamaz; çağıran normal çizer.
    static bool begin(const glm::vec4& background);
    static void end(const EnvironmentSettings& env);

    // begin/end arasında, o ana kadar ara hedefe çizilmiş sahnenin kopyası
    // (kullanıcı shader'larının hint_screen_texture'ı, Godot screen_texture).
    // Karede ilk çağrıda bekleyen batch gönderilir ve kopya alınır; sonraki
    // çağrılar aynı kopyayı döndürür. begin yapılmadıysa 0.
    static unsigned int captureScreen();

    // Bütün ara hedefleri bırakır (Renderer2D::shutdown çağırır).
    static void shutdown();

    // Son end çağrısında kullanılan parlama kademesi sayısı (test/istatistik).
    static int lastGlowLevels();
};
