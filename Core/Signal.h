#pragma once
#include "Core/SafeCall.h"
#include <algorithm>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Signal — Tip güvenli olay yayını (Godot'un "signal"i)
//
//  Bir nesne "bir şey oldu" der, kim dinlediğini bilmez. Oyun kodunu gevşek
//  bağlar: can azaldığında UI, ses ve başarım sistemi birbirinden habersiz
//  tepki verir.
//
//      Signal<int> onHealthChanged;
//      auto c = onHealthChanged.connect([](int hp){ ui.setHealth(hp); });
//      onHealthChanged.emit(75);
//      onHealthChanged.disconnect(c);
//
//  Yayın SIRASINDA bağlantı ekleyip silmek güvenlidir: emit dinleyicilerin
//  kopyası üzerinde çalışır.
// ══════════════════════════════════════════════════════════════════════════════

// Bağlantı tanıtıcısı — 0 geçersizdir.
using SignalConnection = std::uint32_t;

template <typename... Args>
class Signal {
public:
    using Handler = std::function<void(Args...)>;

    SignalConnection connect(Handler handler) {
        if (!handler) return 0;
        const SignalConnection id = ++m_nextId;
        m_slots.push_back({id, std::move(handler)});
        return id;
    }

    // Tek seferlik dinleyici: ilk yayından sonra kendini söker.
    SignalConnection connectOnce(Handler handler) {
        if (!handler) return 0;
        const SignalConnection id = ++m_nextId;
        m_slots.push_back({id, std::move(handler), /*once*/ true});
        return id;
    }

    void disconnect(SignalConnection id) {
        for (Slot& slot : m_slots)
            if (slot.id == id) { slot.alive = false; return; }
    }

    void disconnectAll() { m_slots.clear(); }

    bool   empty() const { return m_slots.empty(); }
    size_t size()  const { return m_slots.size(); }

    void emit(Args... args) const {
        // Dinleyici listesi yayın sırasında değişebilir; kopya üzerinde çalış.
        // Bu yayında daha önce çağrılan bir dinleyici başka birini sökebilir
        // (ör. nesnesini silerek): sökülen artık çağrılmaz.
        const std::vector<Slot> snapshot = m_slots;
        for (const Slot& slot : snapshot) {
            if (!slot.alive || !slot.handler || !connected(slot.id)) continue;
            if (slot.once) const_cast<Signal*>(this)->disconnect(slot.id);
            safeCall("Olay dinleyicisi", slot.handler, args...);
        }
        const_cast<Signal*>(this)->compact();
    }

    bool connected(SignalConnection id) const {
        for (const Slot& slot : m_slots)
            if (slot.id == id) return slot.alive;
        return false;
    }

private:
    struct Slot {
        SignalConnection id = 0;
        Handler handler;
        bool once  = false;
        bool alive = true;
    };

    void compact() {
        m_slots.erase(std::remove_if(m_slots.begin(), m_slots.end(),
                                     [](const Slot& s) { return !s.alive; }),
                      m_slots.end());
    }

    std::vector<Slot> m_slots;
    SignalConnection  m_nextId = 0;
};
