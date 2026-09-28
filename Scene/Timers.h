#pragma once
#include <entt/entt.hpp>
#include <cstdint>
#include <functional>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  TimerManager — Gecikmeli ve tekrarlayan işler (Godot'un Timer düğümü)
//
//  Oyun kodunda sürekli lazım olur: yeniden doğma gecikmesi, saldırı bekleme
//  süresi, dalga dalga düşman gönderme, "3 saniye sonra kapıyı aç"...
//  Elle `float m_timer` tutup her onUpdate'te azaltmak yerine:
//
//      scene.after(1.5f, [&] { kapiyiAc(); });          // bir kez
//      auto h = scene.every(0.8f, [&] { dusmanUret(); });// tekrarlayan
//      scene.cancelTimer(h);
//
//  ÖNEMLİ İKİ DAVRANIŞ:
//   • Zamanlayıcılar sahneyle birlikte ilerler — oyun duraklatılınca (editör
//     Pause, menü) otomatik olarak DONAR. Gerçek zamanla değil OYUN zamanıyla.
//   • Bir entity'ye bağlanabilir; o entity yok edilirse zamanlayıcı da iptal
//     olur. Ölü nesnenin geri çağrısı asla çalışmaz.
// ══════════════════════════════════════════════════════════════════════════════

using TimerHandle = std::uint32_t;
inline constexpr TimerHandle kInvalidTimer = 0;

class TimerManager {
public:
    // `seconds` sonra bir kez çalıştırır.
    TimerHandle after(float seconds, std::function<void()> callback,
                      entt::entity owner = entt::null);

    // Her `seconds` saniyede bir çalıştırır (ilk tetikleme de `seconds` sonra).
    TimerHandle every(float seconds, std::function<void()> callback,
                      entt::entity owner = entt::null);

    // Sayacı iptal eder. Zaten bitmiş/geçersiz handle güvenle yok sayılır.
    void cancel(TimerHandle handle);
    void cancelAllOwnedBy(entt::entity owner);
    void clear();

    bool  isActive(TimerHandle handle) const;
    // Kalan süre (saniye); handle geçersizse 0.
    float timeLeft(TimerHandle handle) const;
    size_t activeCount() const;

    // Scene::onUpdate her karede çağırır. `registry` verilirse sahibi yok
    // edilmiş zamanlayıcılar sessizce iptal edilir.
    void update(float dt, const entt::registry* registry = nullptr);

private:
    struct Timer {
        TimerHandle handle = kInvalidTimer;
        float remaining = 0.f;
        float interval  = 0.f;    // > 0 ise tekrarlayan
        std::function<void()> callback;
        entt::entity owner = entt::null;
        bool alive = true;
    };

    TimerHandle add(float seconds, std::function<void()> callback,
                    entt::entity owner, bool repeating);

    std::vector<Timer> m_timers;
    TimerHandle m_nextHandle = kInvalidTimer;
    bool m_updating = false;              // update sırasında ekleme güvenliği
    std::vector<Timer> m_pending;
};
