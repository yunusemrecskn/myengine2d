#include "Scene/Timers.h"
#include "Scene/Components/CoreComponents.h"
#include <cmath>
#include "Core/SafeCall.h"
#include <algorithm>

TimerHandle TimerManager::add(float seconds, std::function<void()> callback,
                              entt::entity owner, bool repeating) {
    if (!callback) return kInvalidTimer;
    // Sıfır/negatif süre sonsuz döngü üretir; en küçük bir kare kadar bekle.
    if (seconds <= 0.f) seconds = 1.f / 1000.f;

    Timer t;
    t.handle    = ++m_nextHandle;
    t.remaining = seconds;
    t.interval  = repeating ? seconds : 0.f;
    t.callback  = std::move(callback);
    t.owner     = owner;

    // update() içinden eklenen zamanlayıcı, üzerinde döndüğümüz diziyi
    // yeniden tahsis edip referansları geçersizleştirmemeli.
    if (m_updating) m_pending.push_back(std::move(t));
    else            m_timers.push_back(std::move(t));
    return m_nextHandle;
}

TimerHandle TimerManager::after(float seconds, std::function<void()> callback,
                                entt::entity owner) {
    return add(seconds, std::move(callback), owner, /*repeating*/ false);
}

TimerHandle TimerManager::every(float seconds, std::function<void()> callback,
                                entt::entity owner) {
    return add(seconds, std::move(callback), owner, /*repeating*/ true);
}

void TimerManager::cancel(TimerHandle handle) {
    if (handle == kInvalidTimer) return;
    for (Timer& t : m_timers)  if (t.handle == handle) { t.alive = false; return; }
    for (Timer& t : m_pending) if (t.handle == handle) { t.alive = false; return; }
}

void TimerManager::cancelAllOwnedBy(entt::entity owner) {
    if (owner == entt::null) return;
    for (Timer& t : m_timers)  if (t.owner == owner) t.alive = false;
    for (Timer& t : m_pending) if (t.owner == owner) t.alive = false;
}

void TimerManager::clear() {
    if (m_updating) {
        // update döngüsü sürüyor: vektörü boşaltmak dönülen öğeyi geçersiz
        // kılardı; hepsi ölü işaretlenir, döngü sonunda ayıklanır.
        for (Timer& t : m_timers) t.alive = false;
        m_pending.clear();
        return;
    }
    m_timers.clear();
    m_pending.clear();
}

bool TimerManager::isActive(TimerHandle handle) const {
    if (handle == kInvalidTimer) return false;
    for (const Timer& t : m_timers)  if (t.handle == handle) return t.alive;
    for (const Timer& t : m_pending) if (t.handle == handle) return t.alive;
    return false;
}

float TimerManager::timeLeft(TimerHandle handle) const {
    if (handle == kInvalidTimer) return 0.f;
    for (const Timer& t : m_timers)  if (t.handle == handle && t.alive) return t.remaining;
    for (const Timer& t : m_pending) if (t.handle == handle && t.alive) return t.remaining;
    return 0.f;
}

size_t TimerManager::activeCount() const {
    size_t n = 0;
    for (const Timer& t : m_timers) if (t.alive) ++n;
    for (const Timer& t : m_pending) if (t.alive) ++n;
    return n;
}

void TimerManager::update(float dt, const entt::registry* registry) {
    if (m_timers.empty() && m_pending.empty()) return;

    m_updating = true;
    for (size_t i = 0; i < m_timers.size(); ++i) {
        Timer& t = m_timers[i];
        if (!t.alive) continue;

        // Sahibi yok edilmişse geri çağrı ölü nesneye dokunurdu.
        if (t.owner != entt::null && registry && !registry->valid(t.owner)) {
            t.alive = false;
            continue;
        }
        // Sahibi kapalı ya da donuksa (duraklatma) sayaç bekler (C1.1).
        if (t.owner != entt::null && registry && registry->any_of<DisabledTag, FrozenTag>(t.owner)) continue;

        t.remaining -= dt;
        if (t.remaining > 0.f) continue;

        // Tekrarlayan sayaçta önce yeniden kur, sonra çağır: geri çağrı
        // kendini iptal etmek isterse bu iptal geçerli kalsın.
        std::function<void()> callback = t.callback;
        if (t.interval <= 0.f) {
            t.alive = false;
            if (callback) safeCall("Zamanlayıcı (after/every)", callback);
            continue;
        }
        // Kare uzunsa (ya da aralık kareden kısaysa) birden çok periyot
        // geçmiştir: her biri için çağrılır — every(0.01) 30 ve 144 FPS'te de
        // saniyede 100 kez çalışır. Takılmada sonsuz telafi olmasın diye
        // karede en fazla kMaxCatchUp; fazlası atılır (faz korunur).
        constexpr int kMaxCatchUp = 8;
        int fires = 0;
        while (t.remaining <= 0.f && fires < kMaxCatchUp) {
            t.remaining += t.interval;
            ++fires;
        }
        if (t.remaining <= 0.f)
            t.remaining = t.interval - std::fmod(-t.remaining, t.interval);
        const TimerHandle handle = t.handle;
        for (int k = 0; k < fires; ++k) {
            // Geri çağrı kendini iptal ettiyse kalan telafiler çağrılmaz.
            if (k > 0 && (i >= m_timers.size() || m_timers[i].handle != handle || !m_timers[i].alive))
                break;
            if (callback) safeCall("Zamanlayıcı (after/every)", callback);
        }
    }
    m_updating = false;

    // update sırasında eklenenleri devral.
    if (!m_pending.empty()) {
        m_timers.insert(m_timers.end(),
                        std::make_move_iterator(m_pending.begin()),
                        std::make_move_iterator(m_pending.end()));
        m_pending.clear();
    }

    m_timers.erase(std::remove_if(m_timers.begin(), m_timers.end(),
                                  [](const Timer& t) { return !t.alive; }),
                   m_timers.end());
}
