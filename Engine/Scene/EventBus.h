#pragma once
#include "Core/Signal.h"
#include <memory>
#include <typeindex>
#include <unordered_map>

// ══════════════════════════════════════════════════════════════════════════════
//  EventBus — Sahne genelinde tip-anahtarlı olay yayını
//
//  Signal tek bir olay içindir; EventBus bir sahnedeki BÜTÜN olayları tek
//  yerde toplar. Olay türünü kendin tanımlarsın — string yerine tip kullanmak
//  yazım hatalarını derleme zamanında yakalar ve veri taşımayı serbest bırakır:
//
//      struct CoinCollected { entt::entity who; int total; };
//
//      scene.events().on<CoinCollected>([](const CoinCollected& e) {
//          AudioEngine::playSound("coin.wav");
//      });
//
//      scene.events().emit(CoinCollected{ player, 7 });
//
//  Dinleyiciler sahneyle birlikte ölür; sahne değişince temizlik gerekmez.
// ══════════════════════════════════════════════════════════════════════════════
class EventBus {
public:
    template <typename Event>
    SignalConnection on(std::function<void(const Event&)> handler) {
        return channel<Event>().connect(std::move(handler));
    }

    template <typename Event>
    SignalConnection once(std::function<void(const Event&)> handler) {
        return channel<Event>().connectOnce(std::move(handler));
    }

    template <typename Event>
    void off(SignalConnection connection) {
        channel<Event>().disconnect(connection);
    }

    template <typename Event>
    void emit(const Event& event) {
        auto it = m_channels.find(std::type_index(typeid(Event)));
        if (it == m_channels.end()) return;   // dinleyici yoksa iş yok
        // A listener may clear the bus (or destroy its owner). Keep this
        // channel alive until its in-flight broadcast has returned.
        const auto active = it->second;
        static_cast<Channel<Event>*>(active.get())->signal.emit(event);
    }

    template <typename Event>
    size_t listenerCount() const {
        auto it = m_channels.find(std::type_index(typeid(Event)));
        if (it == m_channels.end()) return 0;
        return static_cast<const Channel<Event>*>(it->second.get())->signal.size();
    }

    void clear() {
        for (auto& entry : m_channels) entry.second->disconnectAll();
        m_channels.clear();
    }

private:
    struct ChannelBase {
        virtual ~ChannelBase() = default;
        virtual void disconnectAll() = 0;
    };

    template <typename Event>
    struct Channel : ChannelBase {
        Signal<const Event&> signal;
        void disconnectAll() override { signal.disconnectAll(); }
    };

    template <typename Event>
    Signal<const Event&>& channel() {
        const std::type_index key(typeid(Event));
        auto it = m_channels.find(key);
        if (it == m_channels.end())
            it = m_channels.emplace(key, std::make_shared<Channel<Event>>()).first;
        return static_cast<Channel<Event>*>(it->second.get())->signal;
    }

    std::unordered_map<std::type_index, std::shared_ptr<ChannelBase>> m_channels;
};
