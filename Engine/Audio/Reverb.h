#pragma once
#include <atomic>
#include <cstdint>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Reverb — oda yankısı (Freeverb / Schroeder–Moorer), aygıtsız DSP
//
//  Gerçek bir odada ses duvarlardan sayısız kez yansır; yansımalar sıklaşıp
//  sönerek bir "kuyruk" oluşturur. Freeverb bunu kanal başına 8 paralel
//  geri beslemeli tarak süzgeci (her biri kendi gecikmesiyle bir yansıma
//  ailesi; geri besleme yolunda alçak geçiren "sönüm" ile tizler duvarlarda
//  yutulur) ve ardından 4 seri tüm geçiren süzgeçle (yansımaları dağıtıp
//  yoğunlaştırır) kurar. Sağ kanalın gecikmeleri biraz uzun tutulur: stereo
//  genişlik. Gecikmeler 44.1 kHz için verilmiştir, örnekleme hızına ölçeklenir.
//  (Algoritma: Jezar at Dreampoint, 2000, kamu malı.)
//
//  Parametreler ses iş parçacığı çalışırken ana iş parçacığından değişebilir
//  (atomik). process() ses iş parçacığında çağrılır; bellek ayırmaz.
// ══════════════════════════════════════════════════════════════════════════════
class Reverb {
public:
    Reverb(std::uint32_t sampleRate, std::uint32_t channels);

    // room: 0 (küçük oda, kısa kuyruk) … 1 (salon/mağara, uzun kuyruk)
    // damping: 0 (parlak, taş) … 1 (boğuk, perde/halı)
    // wet: yankının düzeyi (0 = kapalı, 1 = tam); kuru ses her zaman geçer.
    void setParams(float room, float damping, float wet);

    // frames × channels karışık (interleaved) örnek; in == out olabilir.
    void process(const float* in, float* out, std::uint32_t frames);
    // Kuyruğu siler (yeniden açılınca eski yankı duyulmasın).
    void clear();

    std::uint32_t channels() const { return m_channels; }

private:
    struct Comb {
        std::vector<float> buf;
        std::uint32_t pos = 0;
        float store = 0.f;
        float tick(float x, float feedback, float damp1, float damp2) {
            const float y = buf[pos];
            store = y * damp2 + store * damp1;
            buf[pos] = x + store * feedback;
            if (++pos >= buf.size()) pos = 0;
            return y;
        }
    };
    struct Allpass {
        std::vector<float> buf;
        std::uint32_t pos = 0;
        float tick(float x) {
            const float b = buf[pos];
            const float y = b - x;
            buf[pos] = x + b * 0.5f;
            if (++pos >= buf.size()) pos = 0;
            return y;
        }
    };
    static constexpr int kCombs = 8;
    static constexpr int kAllpasses = 4;
    struct Channel {
        Comb    combs[kCombs];
        Allpass allpasses[kAllpasses];
    };

    std::uint32_t        m_channels;
    std::vector<Channel> m_ch;             // en çok 2 yankı kanalı (fazlası ilk ikisini kullanır)
    std::atomic<float>   m_room{ 0.6f };
    std::atomic<float>   m_damping{ 0.5f };
    std::atomic<float>   m_wet{ 0.f };
};
