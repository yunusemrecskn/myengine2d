#pragma once

// ══════════════════════════════════════════════════════════════════════════════
//  MYENGINE_API — motorun DLL sınırından görünen sınıfları (Windows)
//
//  Windows'ta motor MyEngineCore.dll'dir: editör, oyun çalıştırıcısı ve
//  projelerin script DLL'leri onu kullanır. Fonksiyonlar otomatik dışa açılır
//  (WINDOWS_EXPORT_ALL_SYMBOLS); ama başlıktaki satır içi fonksiyonların
//  okuduğu STATİK VERİ (Renderer2D::s_blend gibi) MSVC'de ancak
//  __declspec(dllimport) ile doğru adreslenir. Statik verisi olan sınıflar bu
//  makroyla işaretlenir. macOS/Linux'ta boştur (semboller zaten paylaşılır).
// ══════════════════════════════════════════════════════════════════════════════
#if defined(_WIN32) && defined(MYENGINE_CORE_DLL)
  #if defined(MYENGINE_BUILDING_CORE)
    #define MYENGINE_API __declspec(dllexport)
  #else
    #define MYENGINE_API __declspec(dllimport)
  #endif
#else
  #define MYENGINE_API
#endif
