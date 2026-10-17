#pragma once
#include <cstdint>

class GraphicsDevice;
struct ImDrawData;

// Metal arka ucu (Objective-C++: ImGuiBackendMetal.mm). ImGuiBackend.cpp çağırır.
namespace ImGuiBackendMetal {
bool init(GraphicsDevice& device);
void shutdown();
void newFrame();
void render(GraphicsDevice& device, ImDrawData* drawData);
} // namespace ImGuiBackendMetal
