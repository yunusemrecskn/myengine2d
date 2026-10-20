#pragma once
// ══════════════════════════════════════════════════════════════════════════════
//  Fuzz hedefleri (C5.2) — güvenilmeyen içerik okuyucuları
//
//  Her hedef libFuzzer'ın standart giriş noktasını tanımlar; böylece aynı dosya
//  clang -fsanitize=fuzzer ile (MYENGINE_LIBFUZZER=ON) ya da her derleyicide
//  çalışan tests/fuzz/FuzzDriver.cpp mutasyon sürücüsüyle derlenir.
//  Hedef çökmemeli, takılmamalı, istisna sızdırmamalı; bozuk girdiyi reddetmeli.
// ══════════════════════════════════════════════════════════════════════════════
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

// Sürücünün dosyalara ek çekirdek girdileri (libFuzzer kullanmaz; boş olabilir).
void fuzzSeeds(std::vector<std::string>& out);

// Hedefin kendi denetimi bozulunca: nedeni yazar ve çöker (sürücü/libFuzzer raporlar).
[[noreturn]] void fuzzFail(const char* what);
