#pragma once
#include <imgui.h>

// ══════════════════════════════════════════════════════════════════════════════
//  CodeTheme — Kod editörü renk şemaları
//
//  Editörün genel arayüz teması (EditorTheme) ile KARIŞTIRILMAMALIDIR: burada
//  yalnız kodun kendi renkleri vardır — anahtar sözcük, dize, yorum, satır
//  numarası oluğu ve metin alanının zemini. Böylece kullanıcı arayüzü koyu
//  tutup kodu açık temada okuyabilir (ya da tersi).
//
//  Şemalar yaygın editörlerdeki adlarıyla verilmiştir; renkler o şemaların
//  yayımlanmış değerleridir.
// ══════════════════════════════════════════════════════════════════════════════
namespace CodeTheme {

enum class Id {
    OneDark, Dracula, Monokai, SolarizedDark, Nord, GruvboxDark,
    GitHubLight, SolarizedLight,
    // Retro monokrom terminaller: tek renk, yalnız parlaklık kademeleriyle
    // ayrım. Dönemin CRT monitörlerinde renk YOKTU; sözdizimi ayrımı
    // parlaklık ve (bizde) kalın yüzle yapılır.
    PhosphorGreen, PhosphorAmber, Monochrome,
    COUNT
};

inline const char* name(Id t) {
    switch (t) {
        case Id::OneDark:        return "One Dark";
        case Id::Dracula:        return "Dracula";
        case Id::Monokai:        return "Monokai";
        case Id::SolarizedDark:  return "Solarized Dark";
        case Id::Nord:           return "Nord";
        case Id::GruvboxDark:    return "Gruvbox Dark";
        case Id::GitHubLight:    return "GitHub Light";
        case Id::SolarizedLight: return "Solarized Light";
        case Id::PhosphorGreen:  return "CRT Yeşil Fosfor";
        case Id::PhosphorAmber:  return "CRT Kehribar";
        case Id::Monochrome:     return "Monokrom";
        default:                 return "?";
    }
}

struct Palette {
    // Sözdizimi
    ImU32 text, keyword, type, string, number, comment, preprocessor, property;
    // Yüzeyler
    ImU32 background;      // metin alanının zemini
    ImU32 currentLine;     // imlecin bulunduğu satırın vurgusu
    ImU32 currentLineBar;  // o satırın solundaki ince aksan çubuğu
    ImU32 gutter;          // satır numarası oluğunun zemini
    ImU32 gutterText;      // satır numarası
    ImU32 gutterActive;    // aktif satırın numarası
    ImU32 cursor;
    ImU32 selection;
    bool  light;           // açık zeminli şema mı
};

namespace detail {
constexpr ImU32 rgb(unsigned int hex, unsigned int a = 255) {
    return IM_COL32((hex >> 16) & 0xFF, (hex >> 8) & 0xFF, hex & 0xFF, a);
}
}

inline Palette palette(Id t) {
    using detail::rgb;
    Palette p{};
    p.light = false;

    switch (t) {
    case Id::Dracula:
        p.background=rgb(0x282A36); p.text=rgb(0xF8F8F2);
        p.keyword=rgb(0xFF79C6); p.type=rgb(0x8BE9FD); p.string=rgb(0xF1FA8C);
        p.number=rgb(0xBD93F9); p.comment=rgb(0x6272A4);
        p.preprocessor=rgb(0xFF79C6); p.property=rgb(0x50FA7B);
        p.selection=rgb(0x44475A, 160); break;
    case Id::Monokai:
        p.background=rgb(0x272822); p.text=rgb(0xF8F8F2);
        p.keyword=rgb(0xF92672); p.type=rgb(0x66D9EF); p.string=rgb(0xE6DB74);
        p.number=rgb(0xAE81FF); p.comment=rgb(0x75715E);
        p.preprocessor=rgb(0xA6E22E); p.property=rgb(0xA6E22E);
        p.selection=rgb(0x49483E, 170); break;
    case Id::SolarizedDark:
        p.background=rgb(0x002B36); p.text=rgb(0x93A1A1);
        p.keyword=rgb(0x859900); p.type=rgb(0xB58900); p.string=rgb(0x2AA198);
        p.number=rgb(0xD33682); p.comment=rgb(0x586E75);
        p.preprocessor=rgb(0xCB4B16); p.property=rgb(0x268BD2);
        p.selection=rgb(0x073642, 190); break;
    case Id::Nord:
        p.background=rgb(0x2E3440); p.text=rgb(0xD8DEE9);
        p.keyword=rgb(0x81A1C1); p.type=rgb(0x8FBCBB); p.string=rgb(0xA3BE8C);
        p.number=rgb(0xB48EAD); p.comment=rgb(0x616E88);
        p.preprocessor=rgb(0x5E81AC); p.property=rgb(0x88C0D0);
        p.selection=rgb(0x434C5E, 170); break;
    case Id::GruvboxDark:
        p.background=rgb(0x282828); p.text=rgb(0xEBDBB2);
        p.keyword=rgb(0xFB4934); p.type=rgb(0xFABD2F); p.string=rgb(0xB8BB26);
        p.number=rgb(0xD3869B); p.comment=rgb(0x928374);
        p.preprocessor=rgb(0x8EC07C); p.property=rgb(0x83A598);
        p.selection=rgb(0x504945, 170); break;
    case Id::GitHubLight:
        p.light=true;
        p.background=rgb(0xFFFFFF); p.text=rgb(0x24292F);
        p.keyword=rgb(0xCF222E); p.type=rgb(0x953800); p.string=rgb(0x0A3069);
        p.number=rgb(0x0550AE); p.comment=rgb(0x6E7781);
        p.preprocessor=rgb(0xCF222E); p.property=rgb(0x8250DF);
        p.selection=rgb(0xADD6FF, 150); break;
    case Id::SolarizedLight:
        p.light=true;
        p.background=rgb(0xFDF6E3); p.text=rgb(0x657B83);
        p.keyword=rgb(0x859900); p.type=rgb(0xB58900); p.string=rgb(0x2AA198);
        p.number=rgb(0xD33682); p.comment=rgb(0x93A1A1);
        p.preprocessor=rgb(0xCB4B16); p.property=rgb(0x268BD2);
        p.selection=rgb(0xEEE8D5, 200); break;
    // ── Retro monokrom ──────────────────────────────────────────────────
    //  Tek hüzme rengi, üç parlaklık kademesi: parlak (anahtar sözcük),
    //  normal (metin/dize), sönük (yorum). Erken dönem monitörlerin
    //  yapabildiği tek ayrım buydu.
    case Id::PhosphorGreen:
        p.background=rgb(0x020602); p.text=rgb(0x33FF33);
        p.keyword=rgb(0xAAFFAA); p.type=rgb(0x66FF66); p.string=rgb(0x33FF33);
        p.number=rgb(0x66FF66); p.comment=rgb(0x1E7A1E);
        p.preprocessor=rgb(0xAAFFAA); p.property=rgb(0x66FF66);
        p.selection=rgb(0x1E7A1E, 150); break;
    case Id::PhosphorAmber:
        p.background=rgb(0x0A0500); p.text=rgb(0xFFB000);
        p.keyword=rgb(0xFFD98A); p.type=rgb(0xFFC64A); p.string=rgb(0xFFB000);
        p.number=rgb(0xFFC64A); p.comment=rgb(0x8A5E00);
        p.preprocessor=rgb(0xFFD98A); p.property=rgb(0xFFC64A);
        p.selection=rgb(0x8A5E00, 150); break;
    case Id::Monochrome:
        p.background=rgb(0x0C0C0C); p.text=rgb(0xC8C8C8);
        p.keyword=rgb(0xFFFFFF); p.type=rgb(0xE0E0E0); p.string=rgb(0xC8C8C8);
        p.number=rgb(0xE0E0E0); p.comment=rgb(0x6E6E6E);
        p.preprocessor=rgb(0xFFFFFF); p.property=rgb(0xE0E0E0);
        p.selection=rgb(0x3A3A3A, 200); break;

    case Id::OneDark:
    default:
        p.background=rgb(0x282C34); p.text=rgb(0xABB2BF);
        p.keyword=rgb(0xC678DD); p.type=rgb(0x56B6C2); p.string=rgb(0x98C379);
        p.number=rgb(0xD19A66); p.comment=rgb(0x5C6370);
        p.preprocessor=rgb(0x61AFEF); p.property=rgb(0xE06C75);
        p.selection=rgb(0x3E4451, 190); break;
    }

    // Yüzey tonları şemanın zemininden türetilir: her şema için elle renk
    // yazmak yerine açık/koyu olmasına göre zemini bir tık iterek tutarlı bir
    // sonuç elde ediyoruz.
    const int lift = p.light ? -18 : 16;   // açık şemada koyulaştır, koyuda aç
    auto shift = [](ImU32 color, int delta, unsigned int alpha) {
        auto ch = [&](int s) {
            const int v = static_cast<int>((color >> s) & 0xFF) + delta;
            return static_cast<unsigned int>(v < 0 ? 0 : (v > 255 ? 255 : v));
        };
        return IM_COL32(ch(IM_COL32_R_SHIFT), ch(IM_COL32_G_SHIFT),
                        ch(IM_COL32_B_SHIFT), alpha);
    };
    p.currentLine    = shift(p.background, lift, 255);
    p.currentLineBar = p.keyword;
    p.gutter         = shift(p.background, lift / 2, 255);
    p.gutterText     = p.comment;
    p.gutterActive   = p.text;
    // İmleç, şemanın kendi hüzme rengini alır: monokrom fosfor şemalarında
    // beyaz bir imleç tek renkli görüntüyü bozardı.
    p.cursor = p.light ? IM_COL32(0, 0, 0, 235)
                       : ((p.text & ~IM_COL32_A_MASK) | (235u << IM_COL32_A_SHIFT));
    return p;
}

} // namespace CodeTheme
