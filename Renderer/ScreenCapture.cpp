#include "Renderer/ScreenCapture.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include "Core/Log.h"

// stb_image_write ucuncu parti tek-basliktir; kendi uyarilarini motor
// derlemesine tasimasin (sprintf, eksik alan baslatici ...).
#if defined(__clang__) || defined(__GNUC__)
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#  pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"
#if defined(__clang__) || defined(__GNUC__)
#  pragma GCC diagnostic pop
#endif

#include <cstring>

namespace {
std::string g_pendingPath;
bool        g_requested = false;
}  // namespace

namespace ScreenCapture {

void requestScreenshot(const std::string& path) {
    GraphicsDevice* dev = RHI::device();
    if (!dev) return;
    g_pendingPath = path;
    g_requested = true;
    dev->requestBackbufferCapture();
}

bool hasPending() { return g_requested; }

bool processPending() {
    if (!g_requested) return false;
    GraphicsDevice* dev = RHI::device();
    if (!dev) { g_requested = false; return false; }

    std::vector<unsigned char> pixels;
    int w = 0, h = 0;
    if (!dev->fetchCapture(pixels, w, h)) {
        // Yakalama henüz hazır değil (kare atlanmış olabilir) — beklemeye devam.
        return false;
    }
    g_requested = false;
    const bool ok = writePNG(g_pendingPath, pixels, w, h);
    if (ok) LOG_INFO("Ekran görüntüsü kaydedildi: " << g_pendingPath
                     << " (" << w << "x" << h << ")");
    else    LOG_ERROR("Ekran görüntüsü yazılamadı: " << g_pendingPath);
    return ok;
}

bool saveRenderTarget(RenderTargetHandle target, const std::string& path) {
    GraphicsDevice* dev = RHI::device();
    if (!dev) return false;
    std::vector<unsigned char> pixels;
    int w = 0, h = 0;
    if (!dev->readRenderTarget(target, pixels, w, h)) return false;
    return writePNG(path, pixels, w, h);
}

bool writePNG(const std::string& path, const std::vector<unsigned char>& rgba,
              int width, int height) {
    if (width <= 0 || height <= 0) return false;
    const size_t rowBytes = static_cast<size_t>(width) * 4;
    if (rgba.size() < rowBytes * static_cast<size_t>(height)) return false;

    // RHI satır 0'ı ALT satır olarak verir; PNG üstten alta yazılır.
    std::vector<unsigned char> flipped(rowBytes * static_cast<size_t>(height));
    for (int y = 0; y < height; ++y)
        std::memcpy(&flipped[static_cast<size_t>(y) * rowBytes],
                    &rgba[static_cast<size_t>(height - 1 - y) * rowBytes], rowBytes);

    return stbi_write_png(path.c_str(), width, height, 4, flipped.data(),
                          static_cast<int>(rowBytes)) != 0;
}

}  // namespace ScreenCapture
