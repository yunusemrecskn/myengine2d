#include "ECS/ScriptRegistry.h"
#include "ECS/ScriptModule.h"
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

    try {
        // onDestroy component'i yeniden bind edebilir veya entity'yi silebilir;
        // bu yüzden callback'ten önce kopyalanan eski deleter kullanılır.
        if (deleter)
            deleter(instance);
        else
            delete instance; // ScriptBase'in destructor'u virtual'dır.
    }
    catch (const std::exception& ex) {
        LOG_ERROR("Script deleter failed (" << scriptName
                  << "): " << ex.what());
    }
    catch (...) {
        LOG_ERROR("Script deleter failed (" << scriptName
                  << "): unknown exception");
    }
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

void ScriptRegistry::unregisterModule(int moduleId) {
    auto& map = factories();
    for (auto it = map.begin(); it != map.end();) {
        if (it->second.module == moduleId) it = map.erase(it);
        else ++it;
    }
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
        ++released;
    }
    return released;
}
