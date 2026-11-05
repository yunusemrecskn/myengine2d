#pragma once
#include "Scene/Components/CoreComponents.h"
#include "Scene/Components/RenderComponents.h"
#include <cstdint>
#include <utility>
#include <vector>

enum class RenderUpdateMode : std::uint8_t { Compatibility, Tracked };
enum class RenderDirty : std::uint8_t { None=0, Transform=1, Appearance=2, Order=4, All=7 };
constexpr RenderDirty operator|(RenderDirty a,RenderDirty b) {
    return static_cast<RenderDirty>(static_cast<unsigned>(a)|static_cast<unsigned>(b));
}
// Runtime only: absent by default, never serialized. Tracked mode is an
// explicit promise to notify raw writes; compatibility always polls values.
struct RenderTrackingState {
    RenderUpdateMode mode=RenderUpdateMode::Compatibility;
    RenderDirty dirty=RenderDirty::All;
    bool warned=false;
    bool queued=false;
};
struct RenderChangeJournal {
    std::vector<entt::entity> pending;
    std::uint64_t policyRevision=0;
    // Independent subscribers must not compete for the legacy consumed queue.
    entt::sigh<void(entt::entity,RenderDirty)> changed;
};
namespace RenderChanges {
RenderChangeJournal& journal(entt::registry& registry);
void mark(entt::registry& registry,entt::entity entity,RenderDirty flags=RenderDirty::All);
// Owner thread, after worker writes have joined. Publishes the same per-entity
// events as mark(), but resolves the registry context and storage only once.
void markRange(entt::registry& registry,const entt::entity* entities,std::size_t count,RenderDirty flags=RenderDirty::All);
bool setMode(entt::registry& registry,entt::entity entity,RenderUpdateMode mode);
// Engine systems call this after merging their worker results on the main
// thread. Only entities with the specified mutating component are touched.
template<class Component> void markMatching(entt::registry& registry,RenderDirty flags) {
    if(registry.storage<RenderTrackingState>().empty()) return;
    auto& events=journal(registry);
    auto view=registry.view<RenderTrackingState,Component>();
    events.pending.reserve(events.pending.size()+view.size_hint());
    view.each([&](entt::entity entity,RenderTrackingState& state,Component&) {
        if(state.mode==RenderUpdateMode::Tracked) {
            state.dirty=state.dirty|flags;
            if(!state.queued) {events.pending.push_back(entity);state.queued=true;}
        }
        events.changed.publish(entity,flags);
    });
}
template<class T> class Edit {
public:
    Edit(entt::registry& registry,entt::entity entity,RenderDirty flags)
        :m_registry(&registry),m_entity(entity),m_value(registry.valid(entity)?registry.try_get<T>(entity):nullptr),m_flags(flags) {}
    Edit(const Edit&)=delete;
    Edit& operator=(const Edit&)=delete;
    Edit(Edit&& other) noexcept:m_registry(other.m_registry),m_entity(other.m_entity),m_value(other.m_value),m_flags(other.m_flags) {other.m_registry=nullptr;}
    ~Edit() {if(m_registry && m_value) mark(*m_registry,m_entity,m_flags);}
    explicit operator bool() const {return m_value!=nullptr;}
    T* operator->() const {return m_value;}
    T& operator*() const {return *m_value;}
private:
    entt::registry* m_registry;
    entt::entity m_entity;
    T* m_value;
    RenderDirty m_flags;
};
}
