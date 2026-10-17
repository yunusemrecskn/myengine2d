#pragma once
#include "Renderer/RHI/RHITypes.h"
#include <cstdint>

class GraphicsDevice;
struct ImDrawData;

// ══════════════════════════════════════════════════════════════════════════════
//  ImGuiBackend — editör arayüzünün çizim ve platform arka uçları
//
//  RHI arayüz kütüphanesi bilmez: ImGui'nin imgui_impl_* arka uçları burada,
//  RHI'nin yerel erişimiyle (GraphicsDevice::nativeInfo / beginNativePass /
//  nativeTexture) kurulur. Oyun (player) bu dosyaları içermez.
//
//  SDL2 platform arka ucunun kurulumu da buradadır; olay işleme ve
//  ImGui_ImplSDL2_NewFrame çağıranın (EditorApp) elindedir.
// ══════════════════════════════════════════════════════════════════════════════
namespace ImGuiBackend {
bool init(GraphicsDevice& device);
void shutdown();
void newFrame();
// Karenin pencere pass'ine çizer (kare dışında bir şey yapmaz).
void render(ImDrawData* drawData);
// ImGui::Image için doku kimliği (GL doku adı / MTLTexture / VkDescriptorSet). Yoksa 0.
std::uint64_t textureId(TextureHandle texture);
} // namespace ImGuiBackend
