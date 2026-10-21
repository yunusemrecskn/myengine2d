#include "Platform/Window.h"
#include "Core/Localization.h"
#include <algorithm>
#include "Core/Log.h"
#include <SDL2/SDL_metal.h>
#include <SDL2/SDL_vulkan.h>
#include <cstdlib>
#if defined(__APPLE__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wnullability-extension"
#include <CoreFoundation/CFNumber.h>
#include <CoreFoundation/CFPreferences.h>
#pragma clang diagnostic pop
#endif

namespace {

#if defined(__APPLE__)
// macOS pencere geri yüklemesi kapatılır. AppKit açılışta önceki oturumun
// pencerelerini geri yüklemeye çalışır ve uygulama bir kez "beklenmedik
// şekilde kapandı" sayılınca her açılışta "Yeniden Aç / Yeniden Açma" diye
// sorar. SDL aynı ayarı ancak açılış bittikten sonra kaydediyor; karar
// NSApp'in açılışında verildiği için ayar SDL_Init'ten ÖNCE yazılır.
void disableWindowRestoration() {
    CFPreferencesSetAppValue(CFSTR("ApplePersistenceIgnoreState"), kCFBooleanTrue,
                             kCFPreferencesCurrentApplication);
}
#endif

// Ortam değişkeni / komut satırı ile backend zorlama:
//     MYENGINE_RHI=vulkan ./MyEngine
std::optional<RenderBackend> backendFromEnvironment() {
    const char* raw = std::getenv("MYENGINE_RHI");
    if (!raw || !*raw) return std::nullopt;
    RenderBackend parsed{};
    if (RHI::parseBackend(raw, parsed)) return parsed;
    LOG_WARN("MYENGINE_RHI değeri tanınmadı: '" << raw
             << "' (opengl | metal | vulkan)");
    return std::nullopt;
}

// OpenGL bağlam nitelikleri SDL_CreateWindow'dan ÖNCE ayarlanmalıdır.
void configureOpenGLAttributes() {
    // macOS'un son yerel OpenGL profili 4.1 Core'dur; diğer platformlarda
    // yaygın 3.3 tabanını koruyoruz. Shader'lar GLSL 330 olduğu için ikisinde
    // de aynı renderer kodu çalışır.
#if defined(__APPLE__)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
#endif
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
}

}  // namespace

bool Window::init(const std::string& title, int width, int height, bool vsync,
                  bool fullscreen, std::optional<RenderBackend> backend,
                  bool allowFallback) {
    shutdown();
    m_width  = width;
    m_height = height;

#if defined(__APPLE__)
    disableWindowRestoration();
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
        LOG_ERROR("SDL_Init başarısız: " << SDL_GetError());
        return false;
    }
    // Sistem dili ("auto" çeviri dili için): Core SDL bilmez, buradan verilir.
    if (SDL_Locale* locales = SDL_GetPreferredLocales()) {
        std::string code;
        if (locales[0].language) {
            code = locales[0].language;
            if (locales[0].country) code += std::string("_") + locales[0].country;
        }
        SDL_free(locales);
        Localization::setSystemLanguage(code);
    }

    // Öncelik: ortam değişkeni > çağıranın isteği > platform varsayılanı.
    RenderBackend requested = backendFromEnvironment()
                                  .value_or(backend.value_or(RHI::defaultBackend()));
    if (!RHI::isBackendAvailable(requested)) {
        LOG_WARN(RHI::backendName(requested)
                 << " bu derlemede yok; varsayılan backend kullanılacak.");
        requested = RHI::defaultBackend();
    }

    m_requestedBackend = requested;
    if (createWindowAndDevice(title, width, height, vsync, fullscreen, requested)) {
        m_open = true;
        return true;
    }

    // İstenen açılamadı (sürücü yok, eski kart): derlemedeki diğerleri
    // tercih sırasıyla denenir; oyun siyah ekranla kapanmaz.
    if (allowFallback) {
        for (RenderBackend other : RHI::availableBackends()) {
            if (other == requested) continue;
            LOG_WARN(RHI::backendName(requested) << " başlatılamadı — "
                     << RHI::backendName(other) << " deneniyor.");
            if (createWindowAndDevice(title, width, height, vsync, fullscreen, other)) {
                m_open = true;
                return true;
            }
        }
    }

    LOG_ERROR("Hiçbir render backend'i başlatılamadı.");
    shutdown();
    return false;
}

bool Window::createWindowAndDevice(const std::string& title, int width, int height,
                                   bool vsync, bool fullscreen,
                                   RenderBackend backend) {
    // Önceki denemeden kalan pencere/cihaz varsa temizle.
    m_device.reset();
    if (m_window) { SDL_DestroyWindow(m_window); m_window = nullptr; }

    if (backend == RenderBackend::OpenGL) configureOpenGLAttributes();

    const Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN |
                         SDL_WINDOW_ALLOW_HIGHDPI |
                         RHI::windowFlagsFor(backend) |
                         (fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0u);

    m_window = SDL_CreateWindow(title.c_str(),
                                SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                width, height, flags);
    if (!m_window) {
        LOG_ERROR("SDL_CreateWindow başarısız (" << RHI::backendName(backend)
                  << "): " << SDL_GetError());
        return false;
    }

    m_device = RHI::createDevice(backend);
    if (!m_device || !m_device->init(m_window, vsync)) {
        m_device.reset();
        SDL_DestroyWindow(m_window);
        m_window = nullptr;
        return false;
    }

    m_backend = backend;
    RHI::setDevice(m_device.get());
    refreshSize();

    LOG_INFO("Pencere açıldı: " << m_width << "x" << m_height
             << " (drawable " << m_drawableWidth << "x" << m_drawableHeight
             << ") — " << RHI::backendName(backend));
    LOG_INFO("GPU: " << m_device->deviceName());
    return true;
}

void Window::shutdown() {
    m_open = false;
    if (m_device) {
        m_device->shutdown();
        m_device.reset();
    }
    RHI::setDevice(nullptr);
    if (m_window) { SDL_DestroyWindow(m_window); m_window = nullptr; }
    if (SDL_WasInit(0) != 0) SDL_Quit();
    m_width = m_height = m_drawableWidth = m_drawableHeight = 0;
}

bool Window::beginFrame() {
    return m_device ? m_device->beginFrame() : false;
}

void Window::endFrame() {
    if (m_device) m_device->endFrame();
}

void Window::setMinimumSize(int width, int height) {
    if (m_window) SDL_SetWindowMinimumSize(m_window, std::max(width, 1), std::max(height, 1));
}

bool Window::setIcon(const unsigned char* rgba, int width, int height) {
    if (!m_window || !rgba || width <= 0 || height <= 0) return false;
    SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormatFrom(const_cast<unsigned char*>(rgba), width, height,
                                                              32, width * 4, SDL_PIXELFORMAT_RGBA32);
    if (!surface) return false;
    SDL_SetWindowIcon(m_window, surface);   // SDL kopyalar
    SDL_FreeSurface(surface);
    return true;
}

void Window::refreshSize() {
    if (!m_window) return;
    const int prevDrawableW = m_drawableWidth;
    const int prevDrawableH = m_drawableHeight;

    SDL_GetWindowSize(m_window, &m_width, &m_height);

    // Retina/HiDPI'da pencere koordinatları ile piksel boyutu farklıdır ve
    // drawable sorgusu backend'e özeldir.
    switch (m_backend) {
    case RenderBackend::OpenGL:
        SDL_GL_GetDrawableSize(m_window, &m_drawableWidth, &m_drawableHeight);
        break;
    case RenderBackend::Metal:
        SDL_Metal_GetDrawableSize(m_window, &m_drawableWidth, &m_drawableHeight);
        break;
    case RenderBackend::Vulkan:
        SDL_Vulkan_GetDrawableSize(m_window, &m_drawableWidth, &m_drawableHeight);
        break;
    }
    if (m_drawableWidth  <= 0) m_drawableWidth  = m_width;
    if (m_drawableHeight <= 0) m_drawableHeight = m_height;

    if (m_device &&
        (m_drawableWidth != prevDrawableW || m_drawableHeight != prevDrawableH))
        m_device->onResize(m_drawableWidth, m_drawableHeight);
}

bool Window::isMinimized() const {
    return m_window && (SDL_GetWindowFlags(m_window) & SDL_WINDOW_MINIMIZED) != 0;
}

bool Window::hasInputFocus() const {
    return m_window && (SDL_GetWindowFlags(m_window) & SDL_WINDOW_INPUT_FOCUS) != 0;
}
