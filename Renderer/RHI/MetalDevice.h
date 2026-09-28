#pragma once
#include "Renderer/RHI/GraphicsDevice.h"
#include <memory>

// ══════════════════════════════════════════════════════════════════════════════
//  MetalDevice — Apple Metal backend'i (macOS)
//
//  Gerçeklemesi Objective-C++ olduğu için (MetalDevice.mm) sınıf tanımı bu
//  başlıkta görünmez; yalnız fabrika fonksiyonu dışa verilir. Böylece motorun
//  geri kalanı Objective-C tiplerinden tamamen habersiz kalır.
// ══════════════════════════════════════════════════════════════════════════════
std::unique_ptr<GraphicsDevice> createMetalDevice();
