#include "Core/ScreenFit.h"
#include <algorithm>
#include <cmath>

namespace ScreenFit {

namespace {

// Dikdörtgeni ortalar; kökeni ekran pikseline oturtur (en yakın komşu
// büyütmesi yarım piksele düşüp bulanmasın).
void center(ScreenLayout& L, float outW, float outH, float ratio) {
    L.x = std::round((outW - L.w) * 0.5f * ratio) / ratio;
    L.y = std::round((outH - L.h) * 0.5f * ratio) / ratio;
}

} // namespace

ScreenLayout fit(const ScreenScaling& s, float outW, float outH, float ratio) {
    ScreenLayout L;
    outW = std::max(1.f, outW);
    outH = std::max(1.f, outH);
    ratio = ratio > 0.f && std::isfinite(ratio) ? ratio : 1.f;
    L.w = L.viewW = outW;
    L.h = L.viewH = outH;
    L.pixelUnit = 1.f / ratio;
    if (s.mode == StretchMode::Disabled) return L;

    const float bw = static_cast<float>(std::max(1, s.baseWidth));
    const float bh = static_cast<float>(std::max(1, s.baseHeight));
    const float pxW = outW * ratio, pxH = outH * ratio;
    // Taban biriminin çıkışta kaç piksel olduğu (oran korunurken).
    float scale = std::min(pxW / bw, pxH / bh);
    if (s.integerScale && scale >= 1.f) scale = std::floor(scale);

    if (s.mode == StretchMode::Canvas) {
        switch (s.aspect) {
        case StretchAspect::Ignore:
            L.viewW = bw;
            L.viewH = bh;
            L.pixelUnit = bw / pxW;
            return L;
        case StretchAspect::Expand:
            L.viewW = pxW / scale;
            L.viewH = pxH / scale;
            L.pixelUnit = 1.f / scale;
            if (s.integerScale) {   // tam kat: kenarda bir pikselden az boşluk kalabilir
                L.w = std::floor(pxW / scale) * scale / ratio;
                L.h = std::floor(pxH / scale) * scale / ratio;
                L.viewW = std::floor(pxW / scale);
                L.viewH = std::floor(pxH / scale);
                center(L, outW, outH, ratio);
                if (L.w < outW || L.h < outH) {
                    L.targetW = static_cast<int>(std::lround(L.w * ratio));
                    L.targetH = static_cast<int>(std::lround(L.h * ratio));
                }
            }
            return L;
        case StretchAspect::Keep:
            L.viewW = bw;
            L.viewH = bh;
            L.pixelUnit = 1.f / scale;
            L.w = bw * scale / ratio;
            L.h = bh * scale / ratio;
            center(L, outW, outH, ratio);
            // Pencereyi tam dolduruyorsa ara hedefe gerek yok.
            if (std::abs(L.w - outW) * ratio >= 0.5f || std::abs(L.h - outH) * ratio >= 0.5f) {
                L.targetW = std::max(1, static_cast<int>(std::lround(L.w * ratio)));
                L.targetH = std::max(1, static_cast<int>(std::lround(L.h * ratio)));
            } else {
                L.x = L.y = 0.f;
                L.w = outW;
                L.h = outH;
            }
            return L;
        }
    }

    // Görüntü alanı: ara hedef taban çözünürlükte (Genişlet'te uzun kenar daha geniş).
    L.pixelUnit = 1.f;
    switch (s.aspect) {
    case StretchAspect::Ignore:
        L.targetW = static_cast<int>(bw);
        L.targetH = static_cast<int>(bh);
        break;
    case StretchAspect::Expand:
        L.targetW = std::max(static_cast<int>(bw), static_cast<int>(std::floor(pxW / scale + 1e-3f)));
        L.targetH = std::max(static_cast<int>(bh), static_cast<int>(std::floor(pxH / scale + 1e-3f)));
        break;
    case StretchAspect::Keep:
        L.targetW = static_cast<int>(bw);
        L.targetH = static_cast<int>(bh);
        break;
    }
    L.viewW = static_cast<float>(L.targetW);
    L.viewH = static_cast<float>(L.targetH);
    if (s.aspect != StretchAspect::Ignore) {
        L.w = std::min(outW, static_cast<float>(L.targetW) * scale / ratio);
        L.h = std::min(outH, static_cast<float>(L.targetH) * scale / ratio);
        center(L, outW, outH, ratio);
    }
    return L;
}

const char* modeKey(StretchMode mode) {
    switch (mode) {
    case StretchMode::Canvas:   return "canvas";
    case StretchMode::Viewport: return "viewport";
    default:                    return "disabled";
    }
}

const char* aspectKey(StretchAspect aspect) {
    switch (aspect) {
    case StretchAspect::Expand: return "expand";
    case StretchAspect::Ignore: return "ignore";
    default:                    return "keep";
    }
}

StretchMode parseMode(const std::string& key) {
    if (key == "canvas") return StretchMode::Canvas;
    if (key == "viewport") return StretchMode::Viewport;
    return StretchMode::Disabled;
}

StretchAspect parseAspect(const std::string& key) {
    if (key == "expand") return StretchAspect::Expand;
    if (key == "ignore") return StretchAspect::Ignore;
    return StretchAspect::Keep;
}

} // namespace ScreenFit
