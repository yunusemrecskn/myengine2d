#pragma once
// ══════════════════════════════════════════════════════════════════════════════
//  TestHarness — testlerin ortak düzeni (C5.3)
//
//  Her test programı aynı sayaçları, aynı CHECK satırını ve aynı sonuç
//  satırını kullanır; bir programı birden çok dosyaya bölmek de böylece
//  mümkün olur (sayaçlar satır içi işlevlerin yerel statiğidir).
//
//    CHECK(koşul, "ne denetlendiği");
//    TestHarness::section("[C3.1] Karo ayarları");
//    return TestHarness::finish("Sahne");
//
//  Çıktı tamponsuzdur: bir test takılır ya da çökerse CI günlüğünde son
//  satır görünür. Çökmede yığın izi yazılır (Platform/CrashHandler).
// ══════════════════════════════════════════════════════════════════════════════
#include "Platform/CrashHandler.h"
#include <cstdio>

namespace TestHarness {

inline int& passes()   { static int n = 0; return n; }
inline int& failures() { static int n = 0; return n; }

inline void check(bool ok, const char* label, int line) {
    if (ok) {
        ++passes();
        std::printf("  [PASS] %s\n", label);
    } else {
        ++failures();
        std::printf("  [FAIL] %s  (satir %d)\n", label, line);
    }
}

inline void section(const char* title) { std::printf("\n%s\n", title); }

// Sonuç satırı ve çıkış kodu (0 = hepsi geçti).
inline int finish(const char* suite) {
    std::printf("\n=== %s: %d PASS / %d FAIL ===\n", suite, passes(), failures());
    return failures() == 0 ? 0 : 1;
}

// Programın başında bir kez: tamponsuz çıktı + çökme raporu (stderr'e yığın izi).
struct Init {
    explicit Init(const char* suite) {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        CrashHandler::install(suite);
        std::printf("=== %s ===\n", suite);
    }
};

} // namespace TestHarness

#define CHECK(cond, label) ::TestHarness::check(static_cast<bool>(cond), (label), __LINE__)
