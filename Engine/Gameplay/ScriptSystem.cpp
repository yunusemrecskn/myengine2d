#include "Gameplay/ScriptSystem.h"
#include "Gameplay/ScriptRegistry.h"
#include "Scene/Scene.h"
#include "Core/Log.h"
#include <exception>

namespace ScriptSystem {

namespace {
// Sahne, script örneğini (bileşen silinirken, nesne yok edilirken) Gameplay'i
// tanımadan bu kanca ile yıkar. Örnek yalnız burada kurulduğu için kanca ilk
// kurulumdan önce takılır.
void installDestroyHook() {
    static const bool installed = [] {
        Scene::setScriptInstanceDestroyer(&ScriptRegistry::destroyInstance);
        return true;
    }();
    (void)installed;
}
}

bool start(Scene& scene, entt::entity entity) {
    entt::registry& reg = scene.getRegistry();
    if (!reg.valid(entity)) return false;
    auto* ns = reg.try_get<NativeScriptComponent>(entity);
    if (!ns) return false;
    if (ns->instance) return true;
    if (ns->startFailed) return false;

    // Sahne yalnız script'in adını yükler; kayıtlıysa burada bağlanır. Yüklenirken
    // henüz kayıtlı olmayan script daha sonra kaydedilmiş de olabilir.
    if (!ns->instantiate && !ns->scriptName.empty() && ScriptRegistry::has(ns->scriptName)) {
        ScriptRegistry::bindTo(reg, entity, ns->scriptName);
        ns = reg.try_get<NativeScriptComponent>(entity);
        if (!ns) return false;
    }
    if (!ns->instantiate) return false;
    installDestroyHook();

    NativeScriptComponent::ScriptBase* created = nullptr;
    const std::string scriptName = ns->scriptName;
    auto fail = [&](const char* what) {
        LOG_ERROR("Script onCreate failed (" << scriptName << "): " << what
                  << " — script bu oyunda yeniden başlatılmayacak");
        if (!reg.valid(entity)) return;
        auto* current = reg.try_get<NativeScriptComponent>(entity);
        if (!current || current->instance!=created || current->scriptName!=scriptName) return;
        ScriptRegistry::destroyInstance(*current);
        current = reg.try_get<NativeScriptComponent>(entity);   // onDestroy sonrası
        if (current && !current->instance && current->scriptName==scriptName) current->startFailed = true;
    };
    try {
        created = ns->instantiate();
        if (!created) {
            LOG_ERROR("Script factory returned null: " << scriptName);
            ns->startFailed = true;
            return false;
        }
        ns->instance = created;
        created->entity = entity;
        created->registry = &reg;
        created->scene = &scene;
        ScriptRegistry::RunningScope running(created);
        ScriptRegistry::applyProperties(*ns);
        const auto* bound=reg.valid(entity)?reg.try_get<NativeScriptComponent>(entity):nullptr;
        if(!bound || bound->instance!=created) return false;
        created->onCreate();
    }
    catch (const std::exception& ex) {
        fail(ex.what());
        return false;
    }
    catch (...) {
        fail("unknown exception");
        return false;
    }
    // onCreate entity'yi silebilir ya da script'i değiştirebilir.
    if (!reg.valid(entity)) return false;
    const auto* current = reg.try_get<NativeScriptComponent>(entity);
    return current && current->instance;
}

void start(Scene& scene, const std::vector<entt::entity>& entities) {
    for (const entt::entity e : entities) start(scene, e);
}

void startPending(Scene& scene) {
    // Liste önce alınır: onCreate yeni script'li nesne üretebilir ya da
    // nesne silebilir (görünüm üzerinde dönerken değiştirmek tanımsız).
    std::vector<entt::entity> pending;
    {
        auto view = scene.getRegistry().view<NativeScriptComponent>();
        for (const entt::entity e : view) {
            const auto& ns = view.get<NativeScriptComponent>(e);
            // Kapalı nesnenin script'i açılınca başlar (Unity SetActive gibi).
            if (!ns.instance && !ns.startFailed && !scene.getRegistry().all_of<DisabledTag>(e))
                pending.push_back(e);
        }
    }
    start(scene, pending);
}

// Script'ler: önce bu karenin listesi alınır. Bir script başka bir nesneyi
// (ya da kendini) silerse, ya da yeni script'li nesne yaratırsa EnTT'nin
// görünümü üzerinde dönerken bu tanımsız davranıştır; listede dönmek güvenli.
// Bu karede yaratılan nesnelerin script'leri bir sonraki karede güncellenir.
void update(Scene& scene, float dt) {
    entt::registry& reg = scene.getRegistry();
    // Önceki karenin belleği kullanılır. Takas: iç içe çağrı (bir script'in
    // başka bir sahneyi güncellemesi) boş listeyle başlar, bu listeyi bozmaz.
    thread_local std::vector<entt::entity> scratch;
    std::vector<entt::entity> order;
    order.swap(scratch);
    {
        auto view = reg.view<NativeScriptComponent>();
        order.assign(view.begin(), view.end());
    }
    for (const entt::entity entity : order) {
        if (!reg.valid(entity)) continue;
        // Kapalı nesnenin başlamamış script'i açılınca başlar (C1.1).
        const bool enabledBeforeStart = !reg.all_of<DisabledTag>(entity);
        const auto* existing = reg.try_get<NativeScriptComponent>(entity);
        if (!existing || (!enabledBeforeStart && !existing->instance)) continue;
        // Fizik adımında (çarpışma geri çağrısında) eklenen script'ler de
        // burada başlar; başlamış olanlar için yalnız bir arama.
        if (!start(scene, entity)) continue;
        auto* current = reg.try_get<NativeScriptComponent>(entity);
        if (!current || !current->instance) continue;
        auto* instance = current->instance;
        const auto boundInstance=[&]() -> NativeScriptComponent* {
            auto* bound=reg.valid(entity)?reg.try_get<NativeScriptComponent>(entity):nullptr;
            return bound && bound->instance==instance?bound:nullptr;
        };
        const bool enabled = !reg.all_of<DisabledTag>(entity);
        // Kopya: onUpdate nesnesini hemen silerse bileşen (ve adı) gider.
        const std::string scriptName = current->scriptName;
        try {
            ScriptRegistry::RunningScope running(instance);
            // Etkinlik değiştiyse önce haber ver; kapalı ya da donuk nesne güncellenmez.
            if (enabled != current->runtimeEnabled) {
                current->runtimeEnabled = enabled;
                if (enabled) instance->onEnable(); else instance->onDisable();
                current=boundInstance();
                if(!current) continue;
            }
            if (!enabled || reg.any_of<DisabledTag,FrozenTag>(entity)) continue;
            if (!current->runtimeReady) {   // bu karede başlayanların hepsi kuruldu
                current->runtimeReady = true;
                instance->onReady();
                current=boundInstance();
                if (!current || reg.any_of<DisabledTag,FrozenTag>(entity)) continue;
            }
            instance->onUpdate(dt);
        }
        catch (const std::exception& ex) {
            LOG_ERROR("Script onUpdate failed (" << scriptName
                      << "): " << ex.what());
        }
        catch (...) {
            LOG_ERROR("Script onUpdate failed (" << scriptName
                      << "): unknown exception");
        }
    }
    order.swap(scratch);
}

namespace {
// Başlamış, etkin, donuk olmayan (ve hazır) script'lere bir kanca çağırır.
template <typename Call>
void forEachRunning(Scene& scene, const char* what, Call&& call) {
    entt::registry& reg = scene.getRegistry();
    std::vector<entt::entity> order;
    {
        auto view = reg.view<NativeScriptComponent>(entt::exclude<DisabledTag, FrozenTag>);
        for (const entt::entity e : view)
            if (const auto& ns = view.get<NativeScriptComponent>(e); ns.instance && ns.runtimeReady) order.push_back(e);
    }
    for (const entt::entity entity : order) {
        auto* current = reg.valid(entity) ? reg.try_get<NativeScriptComponent>(entity) : nullptr;
        if (!current || !current->instance || !current->runtimeReady || reg.any_of<DisabledTag,FrozenTag>(entity)) continue;
        auto* instance = current->instance;
        const std::string scriptName = current->scriptName;
        try {
            ScriptRegistry::RunningScope running(instance);
            call(*instance);
        }
        catch (const std::exception& ex) {
            LOG_ERROR("Script " << what << " failed (" << scriptName << "): " << ex.what());
        }
        catch (...) {
            LOG_ERROR("Script " << what << " failed (" << scriptName << "): unknown exception");
        }
    }
}
} // namespace

void fixedUpdate(Scene& scene, float fixedDt) {
    forEachRunning(scene, "onFixedUpdate", [fixedDt](NativeScriptComponent::ScriptBase& s) { s.onFixedUpdate(fixedDt); });
}

void lateUpdate(Scene& scene, float dt) {
    forEachRunning(scene, "onLateUpdate", [dt](NativeScriptComponent::ScriptBase& s) { s.onLateUpdate(dt); });
}

} // namespace ScriptSystem
