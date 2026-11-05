#include "Scene/RenderChanges.h"

RenderChangeJournal& RenderChanges::journal(entt::registry& registry) {
    if(auto* value=registry.ctx().find<RenderChangeJournal>()) return *value;
    return registry.ctx().emplace<RenderChangeJournal>();
}

void RenderChanges::mark(entt::registry& registry,entt::entity entity,RenderDirty flags) {
    if(auto* events=registry.ctx().find<RenderChangeJournal>()) events->changed.publish(entity,flags);
    auto& states=registry.storage<RenderTrackingState>();
    if(auto* state=states.contains(entity)?&states.get(entity):nullptr)
        if(state->mode==RenderUpdateMode::Tracked) {
            state->dirty=state->dirty|flags;
            if(!state->queued) {
                journal(registry).pending.push_back(entity);
                state->queued=true;
            }
        }
}
void RenderChanges::markRange(entt::registry& registry,const entt::entity* entities,std::size_t count,RenderDirty flags) {
    if(!entities || !count) return;
    auto& events=journal(registry);
    auto& states=registry.storage<RenderTrackingState>();
    events.pending.reserve(events.pending.size()+count);
    for(std::size_t i=0;i<count;++i) {
        const auto entity=entities[i];
        if(!registry.valid(entity)) continue;
        if(auto* state=states.contains(entity)?&states.get(entity):nullptr)
            if(state->mode==RenderUpdateMode::Tracked) {
                state->dirty=state->dirty|flags;
                if(!state->queued) {events.pending.push_back(entity);state->queued=true;}
            }
        events.changed.publish(entity,flags);
    }
}
bool RenderChanges::setMode(entt::registry& registry,entt::entity entity,RenderUpdateMode mode) {
    if(!registry.valid(entity)) return false;
    auto& state=registry.get_or_emplace<RenderTrackingState>(entity);
    state.mode=mode;state.dirty=RenderDirty::All;
    ++journal(registry).policyRevision;
    if(mode==RenderUpdateMode::Tracked) mark(registry,entity);
    return true;
}
