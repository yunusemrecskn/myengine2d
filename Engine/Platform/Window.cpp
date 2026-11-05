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

std::string s_commandLineBackend;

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

bool Window::configureBackendArguments(int argc, char** argv, std::string& error) {
    s_commandLineBackend.clear();
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--rhi") {
            if (++i >= argc) { error = "--rhi için backend gerekli"; return false; }
            s_commandLineBackend = argv[i];
        } else if (arg.rfind("--rhi=", 0) == 0) {
            s_commandLineBackend = arg.substr(6);
            if (s_commandLineBackend.empty()) { error = "--rhi için backend gerekli"; return false; }
        }
    }
    error = RHI::selectBackend({}, {}, s_commandLineBackend).error;
    return error.empty();
}

bool Window::init(const std::string& title, int width, int height, bool vsync,
                  bool fullscreen, std::optional<RenderBackend> backend,
                  bool allowFallback, const RenderDeviceOptions& renderOptions) {
    shutdown();
    m_renderOptions = renderOptions;
    m_width  = width;
    m_height = height;

    const char* environment = std::getenv("MYENGINE_RHI");
    const auto selection = RHI::selectBackend(backend ? RHI::backendKey(*backend) : "auto",
                                              environment ? environment : "", s_commandLineBackend);
    m_backendSource = selection.source;
    m_backendFallbackReason.clear();
    if (!selection.error.empty()) { LOG_ERROR(selection.error); shutdown(); return false; }
    const RenderBackend requested = selection.backend;
    m_requestedBackend = requested;
    if (!allowFallback && !RHI::isBackendAvailable(requested)) {
        m_backendFallbackReason = std::string(RHI::backendName(requested)) + " bu derlemede yok.";
        LOG_ERROR(m_backendFallbackReason);
        shutdown(); return false;
    }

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

    if (!RHI::isBackendAvailable(requested)) {
        m_backendFallbackReason = std::string(RHI::backendName(requested)) + " bu derlemede yok.";
    } else if (createWindowAndDevice(title, width, height, vsync, fullscreen, requested)) {
        m_open = true;
        return true;
    }
    if (m_backendFallbackReason.empty())
        m_backendFallbackReason = std::string(RHI::backendName(requested)) + " GPU aygıtı başlatılamadı; ayrıntılar günlükte.";
    LOG_WARN(m_backendFallbackReason);

    // İstenen açılamadı (sürücü yok, eski kart): derlemedeki diğerleri
    // tercih sırasıyla denenir; oyun siyah ekranla kapanmaz.
    if (allowFallback) {
        for (RenderBackend other : RHI::availableBackends()) {
            if (other == requested) continue;
            LOG_WARN(RHI::backendName(requested) << " başlatılamadı — "
                     << RHI::backendName(other) << " deneniyor.");
            if (createWindowAndDevice(title, width, height, vsync, fullscreen, other)) {
                m_open = true;
                const std::string message = m_backendFallbackReason + "\nEtkin backend: " + RHI::backendName(other);
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Render backend", message.c_str(), m_window);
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
    if (backend == RenderBackend::Vulkan && !RHI::prepareVulkanLoader()) {
        m_backendFallbackReason = std::string("Vulkan yükleyicisi açılamadı: ") + SDL_GetError();
        return false;
    }

    const Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN |
                         SDL_WINDOW_ALLOW_HIGHDPI |
                         RHI::windowFlagsFor(backend) |
                         (fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0u);

    m_window = SDL_CreateWindow(title.c_str(),
                                SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                width, height, flags);
    if (!m_window) {
        m_backendFallbackReason = SDL_GetError();
        LOG_ERROR("SDL_CreateWindow başarısız (" << RHI::backendName(backend)
                  << "): " << SDL_GetError());
        return false;
    }

    m_device = RHI::createDevice(backend);
    if (m_device && !m_device->configure(m_renderOptions)) {
        LOG_ERROR("Invalid render device options");
        m_device.reset();
    }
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
    RHI::releaseVulkanLoader();
    if (SDL_WasInit(0) != 0) SDL_Quit();
    m_width = m_height = m_drawableWidth = m_drawableHeight = 0;
}

bool Window::beginFrame(bool present) {
    return beginFrameStatus(present) == GraphicsDevice::FrameStatus::Ready;
}

GraphicsDevice::FrameStatus Window::beginFrameStatus(bool present) {
    return m_device ? m_device->beginFrameStatus(present) : GraphicsDevice::FrameStatus::DeviceLost;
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
