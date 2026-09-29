#pragma once
#include <cstdint>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  Utf8 — metin kod noktalarına ayrıştırma
//
//  Motordaki bütün metinler (sahne dosyaları, editör, script'ler) UTF-8'dir.
//  Çizim ve ölçüm bayt bayt değil kod noktası kod noktası ilerler; aksi halde
//  "ş" gibi iki baytlık harfler iki bozuk karaktere dönüşür.
// ══════════════════════════════════════════════════════════════════════════════
namespace Utf8 {

constexpr uint32_t kReplacement = 0xFFFD;

// text[i]'den bir kod noktası okur ve i'yi sonraki karaktere ilerletir.
// Geçersiz ya da yarım dizide U+FFFD döner ve yalnız bir bayt ilerler; böylece
// bozuk bir bayt sonraki geçerli harfleri yutmaz.
inline uint32_t next(const std::string& text, std::size_t& i) {
    const auto byte = [&](std::size_t k) { return static_cast<unsigned char>(text[k]); };
    const unsigned char lead = byte(i);
    if (lead < 0x80) { ++i; return lead; }

    int extra = 0;
    uint32_t cp = 0, minimum = 0;
    if      ((lead & 0xE0) == 0xC0) { extra = 1; cp = lead & 0x1Fu; minimum = 0x80; }
    else if ((lead & 0xF0) == 0xE0) { extra = 2; cp = lead & 0x0Fu; minimum = 0x800; }
    else if ((lead & 0xF8) == 0xF0) { extra = 3; cp = lead & 0x07u; minimum = 0x10000; }
    else { ++i; return kReplacement; }

    if (i + static_cast<std::size_t>(extra) >= text.size()) {   // yarım kalmış dizi
        ++i;
        return kReplacement;
    }
    for (int k = 1; k <= extra; ++k) {
        const unsigned char cont = byte(i + static_cast<std::size_t>(k));
        if ((cont & 0xC0) != 0x80) { ++i; return kReplacement; }
        cp = (cp << 6) | (cont & 0x3Fu);
    }
    // Aşırı uzun kodlama, vekil çiftler ve Unicode dışı değerler geçersizdir.
    if (cp < minimum || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        ++i;
        return kReplacement;
    }
    i += static_cast<std::size_t>(extra) + 1;
    return cp;
}

} // namespace Utf8
