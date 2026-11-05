#include "Editor/ImGuiBackend/ImGuiBackend.h"
#include "Platform/Window.h"
#include "Renderer/Renderer2D.h"
#include "RHI/GraphicsDevice.h"
#include <imgui.h>
#include <backends/imgui_impl_sdl2.h>
#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <vector>

void imguiFontChecks(Window& window) {
    ImGui::CreateContext();
    bool ready = false;
    auto& device = *window.getDevice();
    const auto cleanup = [&] {
        if (device.isFrameActive()) window.endFrame();
        device.waitIdle();
        if (ready) ImGuiBackend::shutdown();
        ImGui::DestroyContext();
    };
    try {
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr; io.LogFilename = nullptr;
        ready = ImGuiBackend::init(device);
        if (!ready) throw std::runtime_error("ImGui font regression backend init failed");
        io.Fonts->AddFontDefault();
        for (int frame = 0; frame < 3; ++frame) {
            ImGuiBackend::newFrame();
            ImGui_ImplSDL2_NewFrame();
            ImGui::NewFrame();
            ImGui::GetBackgroundDrawList()->AddText(ImVec2(8, 8), IM_COL32_WHITE,
                frame ? "Dynamic font atlas: 0123456789 QA" : "First frame font atlas");
            ImGui::Render();
            device.requestBackbufferCapture();
            if (!window.beginFrame()) throw std::runtime_error("ImGui font frame unavailable");
            device.bindRenderTarget(0);
            device.clear(0, 0, 0, 1);
            ImGuiBackend::render(ImGui::GetDrawData());
            window.endFrame();
            std::vector<unsigned char> pixels;
            int width = 0, height = 0;
            if (!device.fetchCapture(pixels, width, height)) throw std::runtime_error("ImGui font capture failed");
            unsigned visible = 0;
            for (std::size_t i = 0; i + 3 < pixels.size(); i += 4)
                if (pixels[i] > 20 || pixels[i + 1] > 20 || pixels[i + 2] > 20) ++visible;
            if (visible < 20) throw std::runtime_error("ImGui dynamic font atlas did not render text");
        }
        cleanup();
    } catch (...) { cleanup(); throw; }
    std::puts("PASS ImGui dynamic font atlas first frame / glyph updates / actual text pixels");
}
