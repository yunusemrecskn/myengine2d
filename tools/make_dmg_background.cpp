// macOS kurulum görüntüsünün (.dmg) pencere arka planı: başlık, sürükleme oku
// ve kısa yönerge. Simgeleri Finder bu resmin üstüne yerleştirir; konumlar
// tools/dmg_settings.py ile aynıdır (uygulama 160,205 · Uygulamalar 480,205,
// pencere 640×420 nokta).
//
// Renk orta tonludur: Finder simge etiketlerini açık görünümde siyah, koyu
// görünümde beyaz yazar; ikisi de bu zeminde okunur.
//
//   clang++ -std=c++17 -O2 -I. -IThirdParty tools/make_dmg_background.cpp -o /tmp/make_dmg_bg
//   /tmp/make_dmg_bg Assets/fonts/Inter.ttf arka.png 2 4.0.0 [--gatekeeper]
//     (ölçek 1 = 640×420, 2 = Retina 1280×840; --gatekeeper: imzasız sürümde
//      ilk açılış yönergesi)
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb/stb_truetype.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr float kWidth = 640.f, kHeight = 420.f;
constexpr float kIconY = 205.f, kAppX = 160.f, kAppsX = 480.f;

struct Color { float r, g, b; };

Color rgb(int r, int g, int b) { return { r / 255.f, g / 255.f, b / 255.f }; }

Color mix(Color a, Color b, float t) {
    return { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };
}

struct Canvas {
    int w, h;
    std::vector<Color> px;
    Canvas(int width, int height) : w(width), h(height), px(static_cast<size_t>(width) * height) {}
    void blend(int x, int y, Color c, float a) {
        if (x < 0 || y < 0 || x >= w || y >= h || a <= 0.f) return;
        Color& d = px[static_cast<size_t>(y) * w + x];
        d = mix(d, c, std::min(a, 1.f));
    }
};

std::vector<unsigned> decodeUtf8(const std::string& s) {
    std::vector<unsigned> out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        unsigned cp = c;
        int extra = 0;
        if (c >= 0xF0) { cp = c & 0x07; extra = 3; }
        else if (c >= 0xE0) { cp = c & 0x0F; extra = 2; }
        else if (c >= 0xC0) { cp = c & 0x1F; extra = 1; }
        ++i;
        for (int k = 0; k < extra && i < s.size(); ++k, ++i)
            cp = (cp << 6) | (static_cast<unsigned char>(s[i]) & 0x3F);
        out.push_back(cp);
    }
    return out;
}

struct Font {
    stbtt_fontinfo info{};
    std::vector<unsigned char> data;
    bool load(const char* path) {
        FILE* f = std::fopen(path, "rb");
        if (!f) return false;
        std::fseek(f, 0, SEEK_END);
        data.resize(static_cast<size_t>(std::ftell(f)));
        std::fseek(f, 0, SEEK_SET);
        const bool ok = std::fread(data.data(), 1, data.size(), f) == data.size();
        std::fclose(f);
        return ok && stbtt_InitFont(&info, data.data(), stbtt_GetFontOffsetForIndex(data.data(), 0));
    }

    float width(const std::string& text, float sizePx) const {
        const float scale = stbtt_ScaleForPixelHeight(&info, sizePx);
        const std::vector<unsigned> cps = decodeUtf8(text);
        float x = 0.f;
        for (size_t i = 0; i < cps.size(); ++i) {
            int adv = 0, lsb = 0;
            stbtt_GetCodepointHMetrics(&info, static_cast<int>(cps[i]), &adv, &lsb);
            x += adv * scale;
            if (i + 1 < cps.size())
                x += scale * stbtt_GetCodepointKernAdvance(&info, static_cast<int>(cps[i]),
                                                           static_cast<int>(cps[i + 1]));
        }
        return x;
    }

    // Yazıyı (x, taban çizgisi) noktasından başlayarak, alt piksel konumlu çizer.
    void draw(Canvas& cv, const std::string& text, float x, float baseline, float sizePx,
              Color color, float alpha) const {
        const float scale = stbtt_ScaleForPixelHeight(&info, sizePx);
        const std::vector<unsigned> cps = decodeUtf8(text);
        for (size_t i = 0; i < cps.size(); ++i) {
            const int cp = static_cast<int>(cps[i]);
            const float fx = x - std::floor(x);
            int x0, y0, x1, y1;
            stbtt_GetCodepointBitmapBoxSubpixel(&info, cp, scale, scale, fx, 0.f, &x0, &y0, &x1, &y1);
            const int gw = x1 - x0, gh = y1 - y0;
            if (gw > 0 && gh > 0) {
                std::vector<unsigned char> bmp(static_cast<size_t>(gw) * gh);
                stbtt_MakeCodepointBitmapSubpixel(&info, bmp.data(), gw, gh, gw, scale, scale,
                                                  fx, 0.f, cp);
                const int ox = static_cast<int>(std::floor(x)) + x0;
                const int oy = static_cast<int>(std::lround(baseline)) + y0;
                for (int gy = 0; gy < gh; ++gy)
                    for (int gx = 0; gx < gw; ++gx)
                        cv.blend(ox + gx, oy + gy, color,
                                 alpha * bmp[static_cast<size_t>(gy) * gw + gx] / 255.f);
            }
            int adv = 0, lsb = 0;
            stbtt_GetCodepointHMetrics(&info, cp, &adv, &lsb);
            x += adv * scale;
            if (i + 1 < cps.size())
                x += scale * stbtt_GetCodepointKernAdvance(&info, cp, static_cast<int>(cps[i + 1]));
        }
    }

    void drawCentered(Canvas& cv, const std::string& text, float cx, float baseline, float sizePx,
                      Color color, float alpha) const {
        draw(cv, text, cx - width(text, sizePx) * 0.5f, baseline, sizePx, color, alpha);
    }
};

float segmentDistance(float px, float py, float ax, float ay, float bx, float by) {
    const float vx = bx - ax, vy = by - ay;
    const float t = std::clamp(((px - ax) * vx + (py - ay) * vy) / (vx * vx + vy * vy), 0.f, 1.f);
    return std::hypot(px - (ax + vx * t), py - (ay + vy * t));
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 5) {
        std::fprintf(stderr, "kullanım: %s <font.ttf> <çıktı.png> <ölçek> <sürüm> [--gatekeeper]\n", argv[0]);
        return 2;
    }
    Font font;
    if (!font.load(argv[1])) { std::fprintf(stderr, "font açılamadı: %s\n", argv[1]); return 1; }
    const float s = static_cast<float>(std::atof(argv[3]));
    const std::string version = argv[4];
    const bool gatekeeper = argc > 5 && std::strcmp(argv[5], "--gatekeeper") == 0;

    Canvas cv(static_cast<int>(kWidth * s), static_cast<int>(kHeight * s));
    const Color top = rgb(92, 138, 144), bottom = rgb(68, 108, 116);
    const Color white = rgb(255, 255, 255);

    // Zemin: dikey degrade, üst ortada hafif aydınlık.
    for (int y = 0; y < cv.h; ++y) {
        for (int x = 0; x < cv.w; ++x) {
            const float u = (x + 0.5f) / s, v = (y + 0.5f) / s;
            Color c = mix(top, bottom, v / kHeight);
            const float glow = std::exp(-((u - kWidth * 0.5f) * (u - kWidth * 0.5f) / (2.f * 220.f * 220.f) +
                                          (v - 40.f) * (v - 40.f) / (2.f * 120.f * 120.f)));
            c = mix(c, white, 0.10f * glow);
            cv.px[static_cast<size_t>(y) * cv.w + x] = c;
        }
    }

    // Sürükleme oku: uygulama simgesinden Uygulamalar'a (4×4 örnekli kenar yumuşatma).
    const float ax = kAppX + 78.f, bx = kAppsX - 82.f, ay = kIconY;
    const float headLen = 18.f, headHalf = 13.f, thick = 3.2f;
    const int SS = 4;
    for (int y = static_cast<int>((ay - 30.f) * s); y < static_cast<int>((ay + 30.f) * s); ++y) {
        for (int x = static_cast<int>((ax - 10.f) * s); x < static_cast<int>((bx + 10.f) * s); ++x) {
            int hits = 0;
            for (int sy = 0; sy < SS; ++sy) {
                for (int sx = 0; sx < SS; ++sx) {
                    const float u = (x + (sx + 0.5f) / SS) / s, v = (y + (sy + 0.5f) / SS) / s;
                    bool in = segmentDistance(u, v, ax, ay, bx - headLen + 2.f, ay) < thick;
                    // Ok başı: üçgen (uç bx'te).
                    const float t = (bx - u) / headLen;
                    if (t >= 0.f && t <= 1.f && std::fabs(v - ay) <= headHalf * t) in = true;
                    hits += in ? 1 : 0;
                }
            }
            cv.blend(x, y, white, 0.85f * hits / float(SS * SS));
        }
    }

    font.drawCentered(cv, "MyEngine 2D", kWidth * 0.5f * s, 64.f * s, 34.f * s, white, 1.f);
    font.drawCentered(cv, "Sürüm " + version, kWidth * 0.5f * s, 88.f * s, 14.f * s, white, 0.75f);
    font.drawCentered(cv, "Kurmak için MyEngine'i Uygulamalar klasörüne sürükleyin",
                      kWidth * 0.5f * s, 122.f * s, 15.5f * s, white, 0.95f);
    if (gatekeeper) {
        font.drawCentered(cv, "İlk açılışta macOS uyarırsa: Sistem Ayarları › Gizlilik ve Güvenlik › Yine de Aç",
                          kWidth * 0.5f * s, 372.f * s, 12.f * s, white, 0.9f);
        font.drawCentered(cv, "Projeleriniz Belgeler › MyEngine Projeleri klasöründedir; güncelleme onlara dokunmaz.",
                          kWidth * 0.5f * s, 392.f * s, 12.f * s, white, 0.75f);
    } else {
        font.drawCentered(cv, "Projeleriniz Belgeler › MyEngine Projeleri klasöründedir; güncelleme onlara dokunmaz.",
                          kWidth * 0.5f * s, 384.f * s, 12.f * s, white, 0.8f);
    }

    std::vector<unsigned char> out(static_cast<size_t>(cv.w) * cv.h * 3);
    for (size_t i = 0; i < cv.px.size(); ++i) {
        out[i * 3 + 0] = static_cast<unsigned char>(std::lround(std::clamp(cv.px[i].r, 0.f, 1.f) * 255.f));
        out[i * 3 + 1] = static_cast<unsigned char>(std::lround(std::clamp(cv.px[i].g, 0.f, 1.f) * 255.f));
        out[i * 3 + 2] = static_cast<unsigned char>(std::lround(std::clamp(cv.px[i].b, 0.f, 1.f) * 255.f));
    }
    if (!stbi_write_png(argv[2], cv.w, cv.h, 3, out.data(), cv.w * 3)) {
        std::fprintf(stderr, "yazılamadı: %s\n", argv[2]);
        return 1;
    }
    return 0;
}
