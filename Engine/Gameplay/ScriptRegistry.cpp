#include "Gameplay/ScriptRegistry.h"
#include "Core/BackgroundTasks.h"
#include "Gameplay/ScriptModule.h"
#include <algorithm>
#include <exception>
#include <utility>

std::unordered_map<std::string, ScriptRegistry::FactoryEntry>&
ScriptRegistry::factories() {
    // Fonksiyon içi static ilk çağrıda kurulur; otomatik kaydolan scriptler
    // main()'den önce çalışsa bile harita hazır olur.
    static std::unordered_map<std::string, FactoryEntry> registry;
    return registry;
}

std::vector<std::string> ScriptRegistry::getNames() {
    std::vector<std::string> out;
    out.reserve(factories().size());
    for (const auto& [name, _] : factories()) out.push_back(name);
    std::sort(out.begin(), out.end());
    return out;
}

void ScriptRegistry::logRegistered() {
    const std::vector<std::string> names = getNames();
    if (names.empty()) {
        // Script host'ta (editör) script'ler proje açılınca modülden gelir.
        if (!ScriptModule::enabled())
            LOG_WARN("Kayıtlı script yok. Scripts/ altına bir .cpp ekleyip "
                     "MYENGINE_REGISTER_SCRIPT(...) yazın.");
        return;
    }
    std::string joined;
    for (const std::string& name : names) {
        if (!joined.empty()) joined += ", ";
        joined += name;
    }
    LOG_INFO("Kayıtlı scriptler (" << names.size() << "): " << joined);
}

// ── Çalışan script koruması ─────────────────────────────────────────────────
namespace {
using ScriptBase = NativeScriptComponent::ScriptBase;
struct Deferred {
    ScriptBase* instance = nullptr;
    ScriptRegistry::ScriptDeleter deleter;
    std::string name;
};
std::vector<ScriptBase*>& runningStack() {
    static std::vector<ScriptBase*> stack;
    return stack;
}
std::vector<Deferred>& deferredDeletes() {
    static std::vector<Deferred> list;
    return list;
}
bool isRunning(const ScriptBase* instance) {
    const auto& stack = runningStack();
    return std::find(stack.begin(), stack.end(), instance) != stack.end();
}
void deleteInstance(ScriptBase* instance, const ScriptRegistry::ScriptDeleter& deleter,
                    const std::string& scriptName) noexcept {
    try {
        if (deleter) deleter(instance);
        else delete instance;   // ScriptBase'in destructor'u virtual'dır.
    }
    catch (const std::exception& ex) {
        LOG_ERROR("Script deleter failed (" << scriptName << "): " << ex.what());
    }
    catch (...) {
        LOG_ERROR("Script deleter failed (" << scriptName << "): unknown exception");
    }
}
} // namespace

ScriptRegistry::RunningScope::RunningScope(NativeScriptComponent::ScriptBase* script) {
    runningStack().push_back(script);
}

ScriptRegistry::RunningScope::~RunningScope() {
    auto& stack = runningStack();
    if (!stack.empty()) stack.pop_back();
    if (stack.empty()) flushDeferred();
}

void ScriptRegistry::flushDeferred() {
    // Silinen script'in yıkıcısı yeni bir silme erteleyebilir: liste boşalana dek.
    for (int guard = 0; guard < 8 && !deferredDeletes().empty(); ++guard) {
        std::vector<Deferred> list;
        list.swap(deferredDeletes());
        for (Deferred& d : list) {
            if (isRunning(d.instance)) { deferredDeletes().push_back(std::move(d)); continue; }
            deleteInstance(d.instance, d.deleter, d.name);
        }
        if (!runningStack().empty()) break;
    }
}

void ScriptRegistry::destroyInstance(NativeScriptComponent& component) noexcept {
    // Önce null'a çekmek onDestroy içinden dolaylı bir remove/destroy gelirse
    // aynı instance'ın ikinci kez sonlandırılmasını engeller.
    const auto deleter = component.destroy;
    const std::string scriptName = component.scriptName;
    auto* instance = std::exchange(component.instance, nullptr);
    if (!instance) return;

    try {
        instance->onDestroy();
    }
    catch (const std::exception& ex) {
        LOG_ERROR("Script onDestroy failed (" << scriptName
                  << "): " << ex.what());
    }
    catch (...) {
        LOG_ERROR("Script onDestroy failed (" << scriptName
                  << "): unknown exception");
    }

    // onDestroy component'i yeniden bind edebilir veya entity'yi silebilir;
    // bu yüzden callback'ten önce kopyalanan eski deleter kullanılır. Örneğin
    // kendi geri çağrısı hâlâ sürüyorsa bellek, geri çağrı bitince bırakılır.
    if (isRunning(instance)) {
        try { deferredDeletes().push_back({ instance, deleter, scriptName }); }
        catch (...) { deleteInstance(instance, deleter, scriptName); }
        return;
    }
    deleteInstance(instance, deleter, scriptName);
}

// ── Script ayarları ──────────────────────────────────────────────────────────
namespace {
std::unordered_map<std::string, std::vector<ScriptProperties::Info>>& describeCache() {
    static std::unordered_map<std::string, std::vector<ScriptProperties::Info>> cache;
    return cache;
}
} // namespace

const std::vector<ScriptProperties::Info>& ScriptRegistry::describe(const std::string& name) {
    static const std::vector<ScriptProperties::Info> empty;
    auto& cache = describeCache();
    if (const auto it = cache.find(name); it != cache.end()) return it->second;
    const auto factory = factories().find(name);
    if (factory == factories().end() || !factory->second.instantiate) return empty;
    std::vector<ScriptProperties::Info> list;
    NativeScriptComponent::ScriptBase* probe = nullptr;
    try {
        // Varsayılanlar için geçici örnek: sahneye bağlanmaz, onCreate çalışmaz.
        probe = factory->second.instantiate();
        if (probe) {
            ScriptProperties p = ScriptProperties::describer(list);
            probe->properties(p);
        }
    }
    catch (const std::exception& ex) {
        LOG_ERROR("Script ayarları okunamadı (" << name << "): " << ex.what());
        list.clear();
    }
    catch (...) {
        list.clear();
    }
    if (probe) deleteInstance(probe, factory->second.destroy, name);
    return cache.emplace(name, std::move(list)).first->second;
}

void ScriptRegistry::applyProperties(NativeScriptComponent& component) {
    if (!component.instance || component.propertyValues.empty()) return;
    auto* instance=component.instance;
    const auto scriptName=component.scriptName;
    const auto values=component.propertyValues;
    try {
        ScriptProperties p = ScriptProperties::applier(values);
        instance->properties(p);
    }
    catch (const std::exception& ex) {
        LOG_ERROR("Script ayarları uygulanamadı (" << scriptName << "): " << ex.what());
    }
    catch (...) {}
}

std::vector<ScriptProperties::Info> ScriptRegistry::readProperties(const NativeScriptComponent& component) {
    std::vector<ScriptProperties::Info> list;
    if (!component.instance) return list;
    try {
        ScriptProperties p = ScriptProperties::reader(list);
        component.instance->properties(p);
    }
    catch (...) {
        list.clear();
    }
    return list;
}

bool ScriptRegistry::bindTo(entt::registry& reg, entt::entity e,
                            const std::string& name) {
    if (!reg.valid(e)) {
        LOG_WARN("Cannot bind script to an invalid entity: " << name);
        return false;
    }

    NativeScriptComponent* component = reg.try_get<NativeScriptComponent>(e);
    if (!component)
        component = &reg.emplace<NativeScriptComponent>(e);

    // Aynı, halen geçerli binding tekrar seçildiyse canlı instance'ı
    // gereksiz yere yeniden yaratma.
    if (component->scriptName == name && component->instantiate
        && component->destroy && has(name)) {
        return true;
    }

    destroyInstance(*component);

    // onDestroy entity'yi veya component'i silebilir. Dönen referansı yeniden
    // kullanmadan önce durumu kontrol edip component'i tekrar edin.
    if (!reg.valid(e)) {
        LOG_WARN("Script onDestroy removed the entity during rebind: " << name);
        return false;
    }
    component = reg.try_get<NativeScriptComponent>(e);
    if (!component)
        component = &reg.emplace<NativeScriptComponent>(e);

    component->instantiate = {};
    component->destroy = {};
    component->scriptName = name;
    component->startFailed = false;
    component->runtimeReady = false;
    component->runtimeEnabled = true;

    // Arama destroyInstance'tan SONRA yapılır: onDestroy içinden yeni bir
    // script kaydedilirse harita rehash olur ve önceden alınmış bir iterator
    // geçersizleşirdi.
    const auto factoryIt = factories().find(name);
    if (factoryIt == factories().end()) {
        LOG_WARN("Script not registered (reference preserved): " << name);
        return false;
    }

    component->instantiate = factoryIt->second.instantiate;
    component->destroy = factoryIt->second.destroy;
    component->startFailed = false;
    return true;
}

// ── Hot reload ───────────────────────────────────────────────────────────────
namespace {
int& moduleSlot() {
    static int current = 0;
    return current;
}
} // namespace

void ScriptRegistry::beginModule(int moduleId) { moduleSlot() = moduleId; }
void ScriptRegistry::endModule() { moduleSlot() = 0; }
int  ScriptRegistry::currentModule() { return moduleSlot(); }

namespace {
std::vector<ScriptRegistry::ModuleUnloadHook>& unloadHooks() {
    static std::vector<ScriptRegistry::ModuleUnloadHook> hooks;
    return hooks;
}
} // namespace

void ScriptRegistry::addModuleUnloadHook(ModuleUnloadHook hook) {
    auto& hooks = unloadHooks();
    if (hook && std::find(hooks.begin(), hooks.end(), hook) == hooks.end()) hooks.push_back(hook);
}

void ScriptRegistry::unregisterModule(int moduleId) {
    // Arka plan işleri (runInBackground) modülün kodunu taşır: kuyruktakiler
    // atılır, çalışanlar beklenir; modül kapandıktan sonra çalışamazlar.
    if (BackgroundTasks::pending() > 0)
        LOG_INFO("Script modülü kapanıyor: " << BackgroundTasks::pending() << " arka plan işi bekleniyor/atılıyor");
    BackgroundTasks::shutdown();
    flushDeferred();
    describeCache().clear();   // ayar listeleri modülün koduyla okundu
    auto& map = factories();
    for (auto it = map.begin(); it != map.end();) {
        if (it->second.module == moduleId) it = map.erase(it);
        else ++it;
    }
    for (ModuleUnloadHook hook : unloadHooks()) hook(moduleId);
}

int ScriptRegistry::releaseBindings(entt::registry& reg) {
    int released = 0;
    // Önce listeyi topla: onDestroy başka bileşenleri değiştirebilir.
    std::vector<entt::entity> entities;
    reg.view<NativeScriptComponent>().each([&](entt::entity e, NativeScriptComponent&) {
        entities.push_back(e);
    });
    for (const entt::entity e : entities) {
        if (!reg.valid(e)) continue;
        auto* ns = reg.try_get<NativeScriptComponent>(e);
        if (!ns) continue;
        destroyInstance(*ns);
        ns = reg.try_get<NativeScriptComponent>(e);   // onDestroy sonrası güncel
        if (!ns) continue;
        ns->instantiate = {};
        ns->destroy = {};
        ns->startFailed = false;   // yeni modül hatayı düzeltmiş olabilir
        ++released;
    }
    flushDeferred();
    return released;
}
