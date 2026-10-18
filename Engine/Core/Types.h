#pragma once
#include <cstdint>

// ══════════════════════════════════════════════════════════════════════════════
//  Types — Temel tip aliasları
//
//  Bu dosya artık YALNIZCA tip tanımlarının "sahibi"dir.
//   • Loglama makroları → Core/Log.h
//   • Pencere/uygulama konfigürasyonu → Platform/AppConfig.h (artık runtime, hardcoded değil)
//
//  GERİYE-DÖNÜK UYUMLULUK KÖPRÜSÜ:
//  Motorun pek çok dosyası LOG_* makrolarını eskiden Types.h üzerinden alıyordu.
//  Hepsini tek tek düzenlemek yerine, Log.h'ı buradan include ediyoruz; böylece
//  mevcut dosyalar değişmeden derlenir. (İleride istenirse her dosyaya doğrudan
//  #include "Core/Log.h" eklenip bu satır kaldırılabilir — düşük öncelikli temizlik.)
// ══════════════════════════════════════════════════════════════════════════════

using u8  = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using i32 = int32_t;
using f32 = float;
using f64 = double;

#include "Core/Log.h"   // geriye-dönük uyumluluk (LOG_INFO/WARN/ERROR)
