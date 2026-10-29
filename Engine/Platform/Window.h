#pragma once
#include <SDL2/SDL.h>
#include <memory>
#include <optional>
#include <string>
#include "Core/Types.h"
#include "RHI/GraphicsDevice.h"

// ─── SDL2 penceresi + seçilen RHI cihazını yöneten sınıf ──────────────────
//
//  Pencere artık OpenGL'e bağlı değildir: hangi backend seçilirse SDL penceresi
//  o bayrakla (SDL_WINDOW_OPENGL / _METAL / _VULKAN) oluşturulur ve ilgili
//  GraphicsDevice kurulur. Cihazın sahibi bu sınıftır.
class Window {
public:
    Window() = default;
    // Süreç başlangıcında çağrılır; ortam değişkenini değiştirmez.
    static bool configureBackendArguments(int argc, char** argv, std::string& error);
    ~Window() { shutdown(); }

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    // backend boş bırakılırsa platform varsayılanı kullanılır. İstenen backend
    // kurulamaz ve allowFallback açıksa derlemedeki diğer arka uçlar denenir.
    bool init(const std::string& title, int width, int height, bool vsync = true,
              bool fullscreen = false,
              std::optional<RenderBackend> backend = std::nullopt,
              bool allowFallback = true, const RenderDeviceOptions& renderOptions = {});
    void shutdown();

    // Kare başlat — false dönerse bu kare atlanmalı (endFrame çağrılmaz).
    bool beginFrame(bool present = true);
    GraphicsDevice::FrameStatus beginFrameStatus(bool present = true);
    void endFrame();

    void refreshSize();
    // Kullanıcının pencereyi küçültebileceği en küçük boyut (nokta); 0 = sınırsız.
    void setMinimumSize(int width, int height);
    // Pencere (ve macOS'ta Dock) simgesi; rgba üst satır önce, 4 kanal.
    bool setIcon(const unsigned char* rgba, int width, int height);

    GraphicsDevice* getDevice() const { return m_device.get(); }
    RenderBackend   getBackend() const { return m_backend; }
    // İstenen arka uç (açılamayıp başkasına düşüldüyse getBackend'den farklı).
    RenderBackend   requestedBackend() const { return m_requestedBackend; }
    const std::string& backendSource() const { return m_backendSource; }
    const std::string& backendFallbackReason() const { return m_backendFallbackReason; }

    SDL_Window* getSDLWindow() const { return m_window; }
    int  getWidth()  const { return m_width;  }
    int  getHeight() const { return m_height; }
    int  getDrawableWidth()  const { return m_drawableWidth; }
    int  getDrawableHeight() const { return m_drawableHeight; }
    float getPixelRatio() const {
        return m_width > 0 ? static_cast<float>(m_drawableWidth) /
                                 static_cast<float>(m_width) : 1.f;
    }
    bool isMinimized() const;
    bool hasInputFocus() const;   // klavye odağı bu pencerede mi
    bool isOpen()    const { return m_open;   }
    void close()           { m_open = false;  }

private:
    RenderDeviceOptions m_renderOptions;
    bool createWindowAndDevice(const std::string& title, int width, int height,
                               bool vsync, bool fullscreen, RenderBackend backend);

    SDL_Window*                     m_window = nullptr;
    std::unique_ptr<GraphicsDevice> m_device;
    RenderBackend                   m_backend = RenderBackend::OpenGL;
    RenderBackend                   m_requestedBackend = RenderBackend::OpenGL;
    int  m_width  = 0;
    int  m_height = 0;
    int  m_drawableWidth  = 0;
    int  m_drawableHeight = 0;
    bool m_open   = false;
    std::string m_backendSource, m_backendFallbackReason;
};
