#pragma once
#include "Core/SafeCall.h"
#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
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
//  Yayın SIRASINDA bağlantı ekleyip silmek güvenlidir: silinen işaretlenir ve
//  yayın bitince ayıklanır, eklenen bir sonraki yayında çağrılır.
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
        m_slots.push_back({id, std::make_shared<Handler>(std::move(handler))});
        return id;
    }

    // Tek seferlik dinleyici: ilk yayından sonra kendini söker.
    SignalConnection connectOnce(Handler handler) {
        if (!handler) return 0;
        const SignalConnection id = ++m_nextId;
        m_slots.push_back({id, std::make_shared<Handler>(std::move(handler)), /*once*/ true});
        return id;
    }

    void disconnect(SignalConnection id) {
        for (Slot& slot : m_slots)
            if (slot.id == id) { slot.alive = false; break; }
        if (m_emitDepth == 0) compact();
    }

    void disconnectAll() {
        if (m_emitDepth > 0) {
            for (Slot& slot : m_slots) slot.alive = false;
            return;
        }
        m_slots.clear();
    }

    bool   empty() const { return size() == 0; }
    size_t size()  const {
        return static_cast<size_t>(std::count_if(m_slots.begin(), m_slots.end(),
            [](const Slot& slot) { return slot.alive; }));
    }

    void emit(Args... args) const {
        // Liste kopyalanmaz: yayın sırasında silinen dinleyici yalnız
        // işaretlenir (yayın bitince ayıklanır), eklenen dinleyici bu yayında
        // çağrılmaz. Bu yayında daha önce çağrılan bir dinleyici başka birini
        // sökebilir (ör. nesnesini silerek): sökülen artık çağrılmaz.
        auto* self = const_cast<Signal*>(this);
        ++self->m_emitDepth;
        const size_t count = m_slots.size();
        for (size_t i = 0; i < count && i < m_slots.size(); ++i) {
            Slot& slot = self->m_slots[i];
            if (!slot.alive || !slot.handler) continue;
            if (slot.once) slot.alive = false;
            // Vektör büyüse de çağrılan işlev yaşamaya devam eder.
            const std::shared_ptr<Handler> handler = slot.handler;
            safeCall("Olay dinleyicisi", *handler, args...);
        }
        if (--self->m_emitDepth == 0) self->compact();
    }

    bool connected(SignalConnection id) const {
        for (const Slot& slot : m_slots)
            if (slot.id == id) return slot.alive;
        return false;
    }

private:
    struct Slot {
        SignalConnection id = 0;
        std::shared_ptr<Handler> handler;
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
    int               m_emitDepth = 0;
};
