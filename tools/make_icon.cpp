// MyEngine uygulama ikonu (1024×1024 PNG): editör başlığındaki logonun büyük
// hali — turkuaz yuvarlak kare, koyu elmas, sağ üstte sarı nokta. macOS Big Sur
// ikon ızgarasına göre gövde 824 px, altta yumuşak gölge.
//
//   clang++ -std=c++17 -O2 -I. -IThirdParty tools/make_icon.cpp -o /tmp/make_icon
//   /tmp/make_icon cmake/AppIcon.png
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

struct Color { float r, g, b, a; };

float roundedBox(float px, float py, float cx, float cy, float hw, float hh, float r) {
    const float qx = std::fabs(px - cx) - hw + r;
    const float qy = std::fabs(py - cy) - hh + r;
    const float ox = std::max(qx, 0.f), oy = std::max(qy, 0.f);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.f) - r;
}

float diamond(float px, float py, float cx, float cy, float size, float round) {
    // |x| + |y| ≤ size, köşeleri round kadar yumuşatılmış (L1 mesafe ölçeği).
    const float d = (std::fabs(px - cx) + std::fabs(py - cy) - size) * 0.70710678f;
    return d - round * 0.f;
}

float circle(float px, float py, float cx, float cy, float r) {
    return std::hypot(px - cx, py - cy) - r;
}

Color over(Color dst, Color src) {
    const float a = src.a + dst.a * (1.f - src.a);
    if (a <= 0.f) return { 0, 0, 0, 0 };
    auto mix = [&](float s, float d) { return (s * src.a + d * dst.a * (1.f - src.a)) / a; };
    return { mix(src.r, dst.r), mix(src.g, dst.g), mix(src.b, dst.b), a };
}

Color lerp(Color a, Color b, float t) {
    return { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t,
             a.a + (b.a - a.a) * t };
}

Color rgb(int r, int g, int b) { return { r / 255.f, g / 255.f, b / 255.f, 1.f }; }

} // namespace

int main(int argc, char** argv) {
    const char* out = argc > 1 ? argv[1] : "AppIcon.png";
    const int N = 1024, SS = 4;
    const float cx = 512.f, cy = 500.f, half = 412.f, radius = 186.f;
    std::vector<unsigned char> pixels(static_cast<size_t>(N) * N * 4);
    const Color top = rgb(62, 230, 208), bottom = rgb(16, 160, 145);
    const Color ink = rgb(17, 22, 30), amber = rgb(251, 191, 36);

    for (int y = 0; y < N; ++y) {
        for (int x = 0; x < N; ++x) {
            Color acc{ 0, 0, 0, 0 };
            for (int sy = 0; sy < SS; ++sy) {
                for (int sx = 0; sx < SS; ++sx) {
                    const float px = x + (sx + 0.5f) / SS, py = y + (sy + 0.5f) / SS;
                    Color c{ 0, 0, 0, 0 };
                    // Gölge: gövdenin altında, yumuşak.
                    const float shadow = roundedBox(px, py, cx, cy + 18.f, half, half, radius);
                    const float sa = std::clamp(1.f - (shadow + 4.f) / 34.f, 0.f, 1.f);
                    c = over(c, { 0, 0, 0, 0.28f * sa * sa });
                    // Gövde: dikey degrade.
                    const float body = roundedBox(px, py, cx, cy, half, half, radius);
                    if (body < 0.f) {
                        const float t = std::clamp((py - (cy - half)) / (2.f * half), 0.f, 1.f);
                        Color g = lerp(top, bottom, t);
                        // Üst kenarda ince parlaklık.
                        const float rim = std::clamp(1.f - (-body) / 10.f, 0.f, 1.f) *
                                          std::clamp(1.f - t * 3.f, 0.f, 1.f);
                        g = lerp(g, rgb(255, 255, 255), 0.25f * rim);
                        c = over(c, g);
                    }
                    // Elmas.
                    if (diamond(px, py, cx, cy + 6.f, 250.f, 0.f) < 0.f) c = over(c, ink);
                    // Sarı nokta (gövde rengiyle çevrili).
                    const float dot = circle(px, py, cx + half - 52.f, cy - half + 52.f, 96.f);
                    if (dot < 18.f && dot >= 0.f && body < 0.f) c = over(c, lerp(top, bottom, 0.08f));
                    if (dot < 0.f) c = over(c, amber);
                    acc.r += c.r * c.a; acc.g += c.g * c.a; acc.b += c.b * c.a; acc.a += c.a;
                }
            }
            const float n = static_cast<float>(SS * SS);
            const float a = acc.a / n;
            unsigned char* p = &pixels[(static_cast<size_t>(y) * N + x) * 4];
            const float inv = acc.a > 0.f ? 1.f / acc.a : 0.f;
            p[0] = static_cast<unsigned char>(std::lround(std::clamp(acc.r * inv, 0.f, 1.f) * 255.f));
            p[1] = static_cast<unsigned char>(std::lround(std::clamp(acc.g * inv, 0.f, 1.f) * 255.f));
            p[2] = static_cast<unsigned char>(std::lround(std::clamp(acc.b * inv, 0.f, 1.f) * 255.f));
            p[3] = static_cast<unsigned char>(std::lround(std::clamp(a, 0.f, 1.f) * 255.f));
        }
    }
    if (!stbi_write_png(out, N, N, 4, pixels.data(), N * 4)) {
        std::fprintf(stderr, "yazılamadı: %s\n", out);
        return 1;
    }
    std::printf("%s\n", out);
    return 0;
}
