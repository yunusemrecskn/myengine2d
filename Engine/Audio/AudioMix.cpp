#include "Audio/AudioMix.h"
#include <algorithm>
#include <cmath>

namespace AudioBuses {

namespace {
constexpr const char* kKeys[kAudioBusCount]   = { "master", "music", "sfx", "ui", "ambient" };
constexpr const char* kLabels[kAudioBusCount] = { "Ana", "Müzik", "Efekt", "Arayüz", "Ortam" };

int index(AudioBus bus) {
    const int i = static_cast<int>(bus);
    return i >= 0 && i < kAudioBusCount ? i : static_cast<int>(AudioBus::SFX);
}

float finiteOr(float value, float fallback) { return std::isfinite(value) ? value : fallback; }
} // namespace

const char* key(AudioBus bus) { return kKeys[index(bus)]; }
const char* label(AudioBus bus) { return kLabels[index(bus)]; }

bool parse(const std::string& text, AudioBus& out) {
    for (int i = 0; i < kAudioBusCount; ++i)
        if (text == kKeys[i]) {
            out = static_cast<AudioBus>(i);
            return true;
        }
    return false;
}

float effectiveVolume(const AudioMix& mix, AudioBus bus) {
    const AudioBusSettings& s = mix[static_cast<std::size_t>(index(bus))];
    if (s.muted) return 0.f;
    if (bus != AudioBus::Master) {
        bool anySolo = false;
        for (int i = 1; i < kAudioBusCount; ++i) anySolo |= mix[static_cast<std::size_t>(i)].solo;
        if (anySolo && !s.solo) return 0.f;
    }
    return std::max(0.f, s.volume);
}

AudioBusSettings sanitized(const AudioBusSettings& in) {
    const AudioBusSettings def;
    AudioBusSettings s = in;
    s.volume     = std::clamp(finiteOr(s.volume, def.volume), 0.f, 2.f);
    s.lowPassHz  = std::clamp(finiteOr(s.lowPassHz, 0.f), 0.f, 20000.f);
    if (s.lowPassHz > 0.f) s.lowPassHz = std::max(s.lowPassHz, 20.f);
    s.echoDelay  = std::clamp(finiteOr(s.echoDelay, def.echoDelay), 0.02f, 2.f);
    s.echoAmount = std::clamp(finiteOr(s.echoAmount, 0.f), 0.f, 0.9f);
    s.reverbRoom   = std::clamp(finiteOr(s.reverbRoom, def.reverbRoom), 0.f, 1.f);
    s.reverbAmount = std::clamp(finiteOr(s.reverbAmount, 0.f), 0.f, 1.f);
    return s;
}

} // namespace AudioBuses

namespace Audio2D {

float attenuation(float distance, float minDistance, float maxDistance) {
    if (!std::isfinite(distance)) return 0.f;
    minDistance = std::max(0.f, minDistance);
    if (distance <= minDistance) return 1.f;
    if (maxDistance <= minDistance || distance >= maxDistance) return 0.f;
    return 1.f - (distance - minDistance) / (maxDistance - minDistance);
}

float pan(float dx, float halfWidth) {
    if (!std::isfinite(dx) || !(halfWidth > 0.f)) return 0.f;
    return std::clamp(dx / halfWidth, -1.f, 1.f);
}

} // namespace Audio2D
