#pragma once
#include "Renderer/RHI/RHITypes.h"
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  ScreenCapture — Kare/hedef yakalayıp PNG olarak yazar
//
//  Üç backend de aynı piksel düzenini (satır 0 = alt satır) döndürdüğü için
//  burada tek bir çevirme yeterlidir. Kullanım:
//
//      ScreenCapture::requestScreenshot("kare.png");   // sonraki karede alınır
//      ScreenCapture::saveRenderTarget(fbo.getHandle(), "viewport.png");
// ══════════════════════════════════════════════════════════════════════════════
namespace ScreenCapture {

// Bir sonraki endFrame'de pencere içeriğini yakala ve verilen yola yaz.
void requestScreenshot(const std::string& path);
// Application::run her karede çağırır; bekleyen istek varsa dosyayı yazar.
// Yazıldıysa true döner.
bool processPending();
bool hasPending();

// Offscreen bir hedefi anında PNG'ye yazar (kare bitmiş olmalıdır).
bool saveRenderTarget(RenderTargetHandle target, const std::string& path);

// Ham RGBA (satır 0 = alt satır) veriyi PNG'ye yazar.
bool writePNG(const std::string& path, const std::vector<unsigned char>& rgba,
              int width, int height);

}  // namespace ScreenCapture
