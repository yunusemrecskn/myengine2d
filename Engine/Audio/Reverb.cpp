#include "Audio/Reverb.h"
#include <algorithm>
#include <cmath>

namespace {
// Freeverb'in 44.1 kHz gecikmeleri (örnek). Asal sayılara yakın, birbirinin
// katı olmayan uzunluklar: yansımalar üst üste binip tını oluşturmasın.
constexpr std::uint32_t kCombTuning[8]   = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
constexpr std::uint32_t kAllpassTuning[4] = { 556, 441, 341, 225 };
constexpr std::uint32_t kStereoSpread = 23;
constexpr float kFixedGain = 0.015f;   // taraklar toplanmadan önce (taşma olmasın)
constexpr float kScaleRoom = 0.28f, kOffsetRoom = 0.7f;
constexpr float kScaleDamp = 0.4f;
constexpr float kScaleWet = 3.f;

float clamp01(float v) { return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 0.f; }
}

Reverb::Reverb(std::uint32_t sampleRate, std::uint32_t channels)
    : m_channels(std::max<std::uint32_t>(1, channels)) {
    const double scale = sampleRate > 0 ? sampleRate / 44100.0 : 1.0;
    const std::uint32_t used = std::min<std::uint32_t>(m_channels, 2);
    m_ch.resize(used);
    for (std::uint32_t c = 0; c < used; ++c) {
        const std::uint32_t spread = c == 0 ? 0 : kStereoSpread;
        for (int i = 0; i < kCombs; ++i)
            m_ch[c].combs[i].buf.assign(std::max<std::size_t>(1, static_cast<std::size_t>((kCombTuning[i] + spread) * scale)), 0.f);
        for (int i = 0; i < kAllpasses; ++i)
            m_ch[c].allpasses[i].buf.assign(std::max<std::size_t>(1, static_cast<std::size_t>((kAllpassTuning[i] + spread) * scale)), 0.f);
    }
}

void Reverb::setParams(float room, float damping, float wet) {
    m_room.store(clamp01(room));
    m_damping.store(clamp01(damping));
    m_wet.store(clamp01(wet));
}

void Reverb::clear() {
    for (Channel& ch : m_ch) {
        for (Comb& c : ch.combs) { std::fill(c.buf.begin(), c.buf.end(), 0.f); c.store = 0.f; }
        for (Allpass& a : ch.allpasses) std::fill(a.buf.begin(), a.buf.end(), 0.f);
    }
}

void Reverb::process(const float* in, float* out, std::uint32_t frames) {
    const float feedback = m_room.load() * kScaleRoom + kOffsetRoom;
    const float damp1 = m_damping.load() * kScaleDamp;
    const float damp2 = 1.f - damp1;
    const float wet = m_wet.load() * kScaleWet;
    const std::uint32_t nc = m_channels;
    const bool stereo = m_ch.size() >= 2;
    for (std::uint32_t f = 0; f < frames; ++f) {
        const float* src = in + static_cast<std::size_t>(f) * nc;
        float* dst = out + static_cast<std::size_t>(f) * nc;
        // Yankıya giden ses: kanalların ortalaması (Freeverb gibi tek girişli).
        float mono = 0.f;
        for (std::uint32_t c = 0; c < nc; ++c) mono += src[c];
        const float input = mono / static_cast<float>(nc) * kFixedGain;
        float tail[2] = { 0.f, 0.f };
        for (std::size_t c = 0; c < m_ch.size(); ++c) {
            Channel& ch = m_ch[c];
            float acc = 0.f;
            for (Comb& comb : ch.combs) acc += comb.tick(input, feedback, damp1, damp2);
            for (Allpass& ap : ch.allpasses) acc = ap.tick(acc);
            tail[c] = acc;
        }
        for (std::uint32_t c = 0; c < nc; ++c) {
            const float t = stereo ? tail[c % 2] : tail[0];
            dst[c] = src[c] + t * wet;
        }
    }
}
