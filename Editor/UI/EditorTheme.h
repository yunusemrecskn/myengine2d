#pragma once
#include <imgui.h>

// ══════════════════════════════════════════════════════════════════════════════
//  EditorTheme — Canlı, birbirinden ayırt edilebilen temalar
//
//  Her tema KENDİ renk ailesindedir: yalnız vurgu rengi değil, zemin tonları da
//  temanın rengine çalar (Okyanus mavi-yeşil, Orman yeşil, Gün Batımı sıcak...).
//  Böylece temalar tek bakışta birbirinden ayrılır.
//
//  Katmanlar (koyudan açığa):
//    canvas — uygulamanın zemini: menü, durum ve etkinlik çubukları, paneller
//             arasındaki boşluklar
//    bg0    — panel gövdesi ("kart")
//    bg1    — kabartılmış yüzey: giriş alanları, başlıklar, seçili sekme
//    bg2    — üzerine gelinen yüzey
//    bg3    — basılı / aktif yüzey
//  accent  — temanın imza rengi (seçim, aktif araç, odak)
//  accent2 — ikinci canlı renk (Oynat, uyarı rozetleri, grafikler)
// ══════════════════════════════════════════════════════════════════════════════
namespace EditorTheme {

// Sıra kayıtlı tercihlerle uyum için korunur (indeks dosyaya yazılır).
enum class Id { Grafit, Midnight, Ocean, Forest, Plum, Light, Sunset, Custom, COUNT };

inline const char* name(Id t) {
    switch (t) {
        case Id::Grafit:   return "Grafit";
        case Id::Midnight: return "Gece Yarısı";
        case Id::Ocean:    return "Okyanus";
        case Id::Forest:   return "Orman";
        case Id::Plum:     return "Neon";
        case Id::Light:    return "Aydınlık";
        case Id::Sunset:   return "Gün Batımı";
        case Id::Custom:   return "Özel";
        default:           return "?";
    }
}

inline ImVec4 rgba(int r, int g, int b, int a = 255) {
    return ImVec4(r / 255.f, g / 255.f, b / 255.f, a / 255.f);
}

struct Palette {
    ImVec4 canvas;
    ImVec4 bg0, bg1, bg2, bg3, border;
    // Türetilenler (palette() hesaplar; temalar elle vermez):
    ImVec4 well;   // metin/sayı alanlarının içe gömük zemini (panelden koyu)
    ImVec4 edge;   // kontrollerin ve panellerin görünür kenarı
    ImVec4 text, textDim;
    ImVec4 accent, accentHi, accentLo;
    ImVec4 accent2;
    bool   light = false;
    float  gradTop[3];     // sahne görünümü degrade üst renk
    float  gradBot[3];     // sahne görünümü degrade alt renk
};

// Özel temanın elle seçilen renkleri (C2.10c; Tema Renkleri penceresi düzenler,
// editör ayar klasöründeki custom_theme.json'da durur). Türetilen alanlar boş.
inline Palette g_customBase{};
inline bool    g_customBaseSet = false;   // false: özel tema henüz düzenlenmedi (Grafit'ten başlar)

// Temanın elle verilen renkleri (türetme kurallarından önce).
inline Palette basePalette(Id t) {
    if (t == Id::Custom) return g_customBaseSet ? g_customBase : basePalette(Id::Grafit);
    Palette p{};
    auto grad = [&p](float r0, float g0, float b0, float r1, float g1, float b1) {
        p.gradTop[0] = r0; p.gradTop[1] = g0; p.gradTop[2] = b0;
        p.gradBot[0] = r1; p.gradBot[1] = g1; p.gradBot[2] = b1;
    };
    switch (t) {
        case Id::Grafit:     // nötr grafit + turkuaz, sıcak sarı ikinci renk
            p.canvas = rgba(14, 15, 18);
            p.bg0 = rgba(24, 25, 30); p.bg1 = rgba(34, 36, 43); p.bg2 = rgba(44, 47, 56);
            p.bg3 = rgba(56, 60, 71); p.border = rgba(40, 43, 51);
            p.text = rgba(230, 233, 239); p.textDim = rgba(140, 147, 160);
            p.accent = rgba(45, 212, 191); p.accentHi = rgba(110, 231, 214); p.accentLo = rgba(20, 150, 136);
            p.accent2 = rgba(251, 191, 36);
            grad(0.13f, 0.14f, 0.16f, 0.05f, 0.055f, 0.065f); break;
        case Id::Midnight:   // derin lacivert + çivit, pembe ikinci renk
            p.canvas = rgba(9, 11, 26);
            p.bg0 = rgba(17, 21, 44); p.bg1 = rgba(27, 33, 66); p.bg2 = rgba(37, 45, 88);
            p.bg3 = rgba(49, 59, 112); p.border = rgba(35, 42, 80);
            p.text = rgba(229, 233, 255); p.textDim = rgba(140, 149, 200);
            p.accent = rgba(129, 140, 248); p.accentHi = rgba(165, 180, 252); p.accentLo = rgba(99, 102, 241);
            p.accent2 = rgba(244, 114, 182);
            grad(0.12f, 0.14f, 0.30f, 0.04f, 0.05f, 0.12f); break;
        case Id::Ocean:      // koyu deniz mavisi + camgöbeği, yeşil ikinci renk
            p.canvas = rgba(4, 18, 26);
            p.bg0 = rgba(8, 30, 42); p.bg1 = rgba(13, 45, 61); p.bg2 = rgba(18, 61, 80);
            p.bg3 = rgba(25, 80, 103); p.border = rgba(17, 55, 72);
            p.text = rgba(224, 246, 252); p.textDim = rgba(122, 170, 186);
            p.accent = rgba(34, 211, 238); p.accentHi = rgba(103, 232, 249); p.accentLo = rgba(8, 145, 178);
            p.accent2 = rgba(52, 211, 153);
            grad(0.06f, 0.24f, 0.33f, 0.02f, 0.08f, 0.12f); break;
        case Id::Forest:     // koyu çam yeşili + canlı yeşil, sarı ikinci renk
            p.canvas = rgba(8, 18, 12);
            p.bg0 = rgba(13, 29, 20); p.bg1 = rgba(20, 44, 30); p.bg2 = rgba(28, 60, 41);
            p.bg3 = rgba(37, 78, 53); p.border = rgba(24, 52, 35);
            p.text = rgba(226, 247, 233); p.textDim = rgba(128, 170, 142);
            p.accent = rgba(74, 222, 128); p.accentHi = rgba(134, 239, 172); p.accentLo = rgba(22, 163, 74);
            p.accent2 = rgba(250, 204, 21);
            grad(0.08f, 0.22f, 0.13f, 0.03f, 0.08f, 0.05f); break;
        case Id::Plum:       // mor-siyah + neon eflatun, camgöbeği ikinci renk
            p.canvas = rgba(11, 7, 18);
            p.bg0 = rgba(20, 13, 32); p.bg1 = rgba(32, 21, 51); p.bg2 = rgba(45, 30, 71);
            p.bg3 = rgba(60, 40, 94); p.border = rgba(42, 28, 64);
            p.text = rgba(247, 232, 255); p.textDim = rgba(170, 142, 196);
            p.accent = rgba(232, 121, 249); p.accentHi = rgba(240, 171, 252); p.accentLo = rgba(192, 38, 211);
            p.accent2 = rgba(34, 228, 255);
            grad(0.20f, 0.10f, 0.30f, 0.07f, 0.04f, 0.12f); break;
        case Id::Light:      // açık gri-beyaz + canlı mavi, pembe ikinci renk
            p.light = true;
            p.canvas = rgba(226, 230, 238);
            p.bg0 = rgba(247, 248, 251); p.bg1 = rgba(255, 255, 255); p.bg2 = rgba(236, 239, 245);
            p.bg3 = rgba(220, 226, 238); p.border = rgba(208, 214, 225);
            p.text = rgba(28, 33, 45); p.textDim = rgba(104, 113, 132);
            p.accent = rgba(59, 108, 255); p.accentHi = rgba(99, 140, 255); p.accentLo = rgba(37, 84, 220);
            p.accent2 = rgba(219, 39, 119);
            grad(0.86f, 0.89f, 0.95f, 0.72f, 0.78f, 0.88f); break;
        case Id::Sunset:     // sıcak kahve-bordo + turuncu, altın ikinci renk
            p.canvas = rgba(20, 11, 10);
            p.bg0 = rgba(33, 19, 17); p.bg1 = rgba(50, 29, 25); p.bg2 = rgba(67, 39, 33);
            p.bg3 = rgba(88, 50, 42); p.border = rgba(58, 34, 29);
            p.text = rgba(255, 238, 230); p.textDim = rgba(196, 150, 136);
            p.accent = rgba(255, 122, 69); p.accentHi = rgba(255, 160, 122); p.accentLo = rgba(234, 88, 12);
            p.accent2 = rgba(255, 200, 87);
            grad(0.30f, 0.15f, 0.12f, 0.10f, 0.05f, 0.05f); break;
        default: break;
    }
    return p;
}

// Elle verilen renklerden türetilenleri hesaplar (bütün temalarda aynı kural).
inline Palette derive(Palette p) {
    // ── Derinlik kuralı (bütün temalarda aynı) ──────────────────────────
    //  tuval < metin alanı (gömük) < panel < düğme/başlık (kabarık) < açılır
    //  pencere. Kenar (edge) panelden belirgin açıktır: alanlar, düğmeler ve
    //  paneller zeminden ayrılır; soluk yazı da okunur kalır.
    auto blend = [](const ImVec4& a, const ImVec4& b, float t) {
        return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
    };
    p.well = p.light ? rgba(255, 255, 255) : blend(p.canvas, p.bg0, 0.30f);
    p.edge = blend(p.bg0, p.text, p.light ? 0.24f : 0.17f);
    p.textDim = blend(p.textDim, p.text, 0.14f);
    if (!p.light) {   // kabarık yüzeyler panelden bir kat daha ayrışsın
        p.bg1 = blend(p.bg1, p.text, 0.035f);
        p.bg2 = blend(p.bg2, p.text, 0.05f);
    }
    return p;
}

inline Palette palette(Id t) { return derive(basePalette(t)); }

inline Id      g_currentId = Id::Grafit;
inline Palette g_current   = palette(Id::Grafit);
inline const Palette& pal()     { return g_current; }
inline Id             current() { return g_currentId; }
// ImGui'nin genel saydamlığı (BeginDisabled içinde DisabledAlpha) uygulanır:
// elle çizilen bileşenler de devre dışıyken soluklaşır.
inline ImU32 U32(const ImVec4& v) { return ImGui::GetColorU32(v); }
inline ImVec4 mix(const ImVec4& a, const ImVec4& b, float t) {
    return ImVec4(a.x+(b.x-a.x)*t, a.y+(b.y-a.y)*t, a.z+(b.z-a.z)*t, a.w+(b.w-a.w)*t);
}
inline ImVec4 alpha(ImVec4 c, float a) { c.w = a; return c; }
// Aksan dolgulu bir yüzeyin üstündeki metin/ikon rengi: parlak aksanda koyu,
// koyu aksanda beyaz.
inline ImVec4 onAccent(const ImVec4& accent) {
    const float lum = 0.299f * accent.x + 0.587f * accent.y + 0.114f * accent.z;
    return lum > 0.6f ? ImVec4(0.08f, 0.09f, 0.10f, 1.f) : ImVec4(1.f, 1.f, 1.f, 1.f);
}
inline ImVec4 onAccent() { return onAccent(g_current.accent); }

inline void Apply(Id t) {
    Palette p = palette(t);
    g_currentId = t; g_current = p;
    ImGuiStyle& s = ImGui::GetStyle();
    ImVec4* c = s.Colors;

    c[ImGuiCol_Text]         = p.text;
    c[ImGuiCol_TextDisabled] = p.textDim;
    // Panel gövdeleri "kart" rengindedir; uygulama zemini (canvas) kartların
    // arasındaki boşluklardan görünür.
    c[ImGuiCol_WindowBg]     = p.bg0;
    c[ImGuiCol_ChildBg]      = alpha(p.bg0, 0.f);
    // Listeler ve pencereler: koyu temalarda kart rengi (alanlar bg1 ile
    // üstünde seçilir), açık temada beyaz.
    // Açılır pencereler panelin bir kat üstündedir (kabarık zemin + kenar).
    c[ImGuiCol_PopupBg]      = p.light ? rgba(255, 255, 255) : mix(p.bg0, p.bg1, 0.55f);
    c[ImGuiCol_Border]       = p.edge;
    c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);

    // Metin ve sayı alanları İÇE GÖMÜK: panelden koyu zemin + görünür kenar
    // (yazılacak bir yer olduğu ilk bakışta anlaşılır). Odakta aksana çalar.
    c[ImGuiCol_FrameBg]        = p.well;
    c[ImGuiCol_FrameBgHovered] = mix(p.well, p.bg1, 0.45f);
    c[ImGuiCol_FrameBgActive]  = mix(p.well, p.accent, p.light ? 0.06f : 0.10f);

    // Sekme şeridi panelden bir ton koyu; seçili sekme panelin rengindedir
    // (sekme panelin başlığı gibi okunur, paneller birbirinden ayrılır).
    c[ImGuiCol_TitleBg]          = mix(p.bg0, p.canvas, 0.45f);
    c[ImGuiCol_TitleBgActive]    = mix(p.bg0, p.canvas, 0.45f);
    c[ImGuiCol_TitleBgCollapsed] = p.canvas;
    c[ImGuiCol_MenuBarBg]        = p.canvas;

    c[ImGuiCol_ScrollbarBg]          = alpha(p.bg0, 0.f);
    c[ImGuiCol_ScrollbarGrab]        = p.bg2;
    c[ImGuiCol_ScrollbarGrabHovered] = p.bg3;
    c[ImGuiCol_ScrollbarGrabActive]  = p.accent;

    c[ImGuiCol_CheckMark]        = p.accent;
    c[ImGuiCol_SliderGrab]       = p.accent;
    c[ImGuiCol_SliderGrabActive] = p.accentHi;

    // Düğmeler KABARIK: panelden açık + kenar; üstüne gelince aydınlanır,
    // basınca içe çöker (gömük alan rengine yaklaşır).
    // Açık temada alanlar beyazdır: düğmeler hafif gri, kabarık durur.
    c[ImGuiCol_Button]        = p.light ? mix(p.bg1, p.bg3, 0.45f) : p.bg1;
    c[ImGuiCol_ButtonHovered] = p.light ? mix(p.bg1, p.bg3, 0.75f) : p.bg2;
    c[ImGuiCol_ButtonActive]  = mix(p.bg1, p.well, 0.6f);

    // Seçim: temanın vurgusu, metni okunur bırakacak yumuşaklıkta.
    c[ImGuiCol_Header]        = alpha(p.accent, p.light ? 0.18f : 0.24f);
    c[ImGuiCol_HeaderHovered] = alpha(p.accent, p.light ? 0.12f : 0.16f);
    c[ImGuiCol_HeaderActive]  = alpha(p.accent, p.light ? 0.26f : 0.34f);

    c[ImGuiCol_Separator]        = p.border;
    c[ImGuiCol_SeparatorHovered] = p.accent;
    c[ImGuiCol_SeparatorActive]  = p.accentHi;
    c[ImGuiCol_ResizeGrip]        = alpha(p.accent, 0.f);
    c[ImGuiCol_ResizeGripHovered] = alpha(p.accent, 0.6f);
    c[ImGuiCol_ResizeGripActive]  = p.accent;

    c[ImGuiCol_Tab]          = alpha(p.bg0, 0.f);
    c[ImGuiCol_TabHovered]   = p.bg1;
#ifdef ImGuiCol_TabSelected
    c[ImGuiCol_TabSelected]         = p.bg0;
    c[ImGuiCol_TabDimmed]           = alpha(p.bg0, 0.f);
    c[ImGuiCol_TabDimmedSelected]   = p.bg0;
#else
    c[ImGuiCol_TabActive]           = p.bg0;
    c[ImGuiCol_TabUnfocused]        = alpha(p.bg0, 0.f);
    c[ImGuiCol_TabUnfocusedActive]  = p.bg0;
#endif
#if IMGUI_VERSION_NUM >= 19100
    c[ImGuiCol_TabSelectedOverline]       = p.accent;
    c[ImGuiCol_TabDimmedSelectedOverline] = alpha(p.accent, 0.35f);
#endif
    c[ImGuiCol_DockingPreview] = alpha(p.accent, 0.45f);
    c[ImGuiCol_DockingEmptyBg] = p.canvas;

    c[ImGuiCol_PlotLines]        = p.accent;
    c[ImGuiCol_PlotLinesHovered] = p.accent2;
    c[ImGuiCol_PlotHistogram]    = p.accent;
    c[ImGuiCol_TableHeaderBg]     = p.bg1;
    c[ImGuiCol_TableBorderStrong] = p.border;
    c[ImGuiCol_TableBorderLight]  = alpha(p.border, 0.6f);
    c[ImGuiCol_TableRowBg]        = alpha(p.bg0, 0.f);
    c[ImGuiCol_TableRowBgAlt]     = alpha(p.bg1, 0.35f);
    c[ImGuiCol_TextSelectedBg] = alpha(p.accent, 0.35f);
    c[ImGuiCol_NavHighlight]   = p.accent;
    c[ImGuiCol_ModalWindowDimBg] = p.light ? rgba(30, 36, 50, 90) : rgba(0, 0, 0, 150);

    // ── Geometri ve boşluk ───────────────────────────────────────────────
    //  Kart düzeni: paneller arasında zeminin göründüğü geniş ayraçlar,
    //  kenarlıksız düz alanlar, yumuşak köşeler, nefes alan iç boşluklar.
    s.WindowPadding     = ImVec2(12, 10);
    s.FramePadding      = ImVec2(9, 6);
    s.CellPadding       = ImVec2(8, 4);
    s.ItemSpacing       = ImVec2(8, 7);
    s.ItemInnerSpacing  = ImVec2(6, 5);
    s.TouchExtraPadding = ImVec2(0, 0);
    s.IndentSpacing     = 18.f;
    s.ScrollbarSize     = 9.f;
    s.GrabMinSize       = 10.f;

    s.WindowRounding    = 10.f;
    s.ChildRounding     = 8.f;
    s.FrameRounding     = 7.f;
    s.PopupRounding     = 10.f;
    s.ScrollbarRounding = 8.f;
    s.GrabRounding      = 6.f;
    s.TabRounding       = 7.f;

    s.WindowBorderSize  = 1.f;   // paneller kenarlarıyla ayrılır
    s.ChildBorderSize   = 0.f;
    s.PopupBorderSize   = 1.f;
    s.FrameBorderSize   = 1.f;   // alanlar ve düğmeler birer kontrol olarak görünür
    s.TabBorderSize     = 0.f;
    s.TabBarBorderSize  = 0.f;
    s.SeparatorTextBorderSize = 1.f;
    s.DockingSeparatorSize    = 6.f;   // kartlar arası boşluk

    s.WindowTitleAlign    = ImVec2(0.f, 0.5f);
    s.ButtonTextAlign     = ImVec2(0.5f, 0.5f);
    s.SelectableTextAlign = ImVec2(0.f, 0.5f);
    s.SeparatorTextAlign  = ImVec2(0.f, 0.5f);
    s.SeparatorTextPadding = ImVec2(12, 6);
    s.DisabledAlpha     = 0.42f;

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    s.HoverStationaryDelay = 0.30f;
    s.HoverDelayShort      = 0.15f;
    s.HoverDelayNormal     = 0.40f;
#if IMGUI_VERSION_NUM >= 19100
    s.TabBarOverlineSize = 2.f;
    // Kapatma çarpısı aktif sekmede görünür, diğerlerinde yalnız fare
    // üzerindeyken. Ana paneller zaten kapatılamaz.
    s.TabCloseButtonMinWidthSelected   = -1.f;
    s.TabCloseButtonMinWidthUnselected = 0.f;
#endif

    s.AntiAliasedLines       = true;
    s.AntiAliasedLinesUseTex = true;
    s.AntiAliasedFill        = true;
    s.CircleTessellationMaxError = 0.20f;
}

} // namespace EditorTheme
