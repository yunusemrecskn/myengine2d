#include "Systems/Persist.h"
#include "Scene/GameData.h"
#include "Scene/Hierarchy.h"
#include "Scene/Reflection/ComponentRegistry.h"
#include "Scene/Reflection/JsonFields.h"
#include "Scene/Scene.h"
#include "Scene/SceneService.h"
#include "Scene/ScriptProperties.h"
#include "Core/Log.h"
#include "nlohmann/json.hpp"
#include <algorithm>
#include <sstream>
#include <vector>

namespace Persist {

namespace {

using json = nlohmann::json;

std::vector<std::string> componentKeys(const std::string& list) {
    std::vector<std::string> out;
    std::stringstream in(list);
    std::string key;
    while (std::getline(in, key, ',')) {
        key.erase(std::remove_if(key.begin(), key.end(), [](unsigned char c) { return std::isspace(c); }), key.end());
        if (!key.empty()) out.push_back(key);
    }
    return out;
}

// Çalışan script'in o anki ayar değerleri kayda girsin (yazılan, editördeki değil).
void syncLiveScriptValues(entt::registry& reg, entt::entity e) {
    auto* ns = reg.try_get<NativeScriptComponent>(e);
    if (!ns || !ns->instance) return;
    std::vector<ScriptProperties::Info> live;
    ScriptProperties reader = ScriptProperties::reader(live);
    ns->instance->properties(reader);
    for (const ScriptProperties::Info& info : live) ns->propertyValues[info.name] = info.value;
}

// Kayıttaki script ayarları: bileşen değiştirilmez (çalışan örnek korunur),
// değerler saklanır ve örnek varsa ona da yazılır.
void applyScriptValues(entt::registry& reg, entt::entity e, const json& script) {
    auto* ns = reg.try_get<NativeScriptComponent>(e);
    const auto props = script.find("properties");
    if (!ns || props == script.end() || !props->is_object()) return;
    ScriptValueMap values;
    for (const auto& [name, value] : props->items()) {
        ScriptValue v;
        if (value.is_boolean()) {
            v.kind = ScriptValue::Kind::Bool;
            v.number.x = value.get<bool>() ? 1.f : 0.f;
        } else if (value.is_number()) {
            v.kind = ScriptValue::Kind::Number;
            v.number.x = value.get<float>();
        } else if (value.is_string()) {
            v.kind = ScriptValue::Kind::String;
            v.text = value.get<std::string>();
        } else if (value.is_array() && (value.size() == 2 || value.size() == 4)) {
            v.kind = value.size() == 2 ? ScriptValue::Kind::Vec2 : ScriptValue::Kind::Vec4;
            for (std::size_t i = 0; i < value.size(); ++i)
                if (value[i].is_number()) v.number[static_cast<int>(i)] = value[i].get<float>();
        } else {
            continue;
        }
        values[name] = v;
        ns->propertyValues[name] = v;
    }
    if (ns->instance) {
        ScriptProperties applier = ScriptProperties::applier(values);
        ns->instance->properties(applier);
    }
}

void writeState(Scene& scene, entt::entity e) {
    auto& reg = scene.getRegistry();
    const auto& p = reg.get<PersistComponent>(e);
    json state = json::object();
    if (p.transform && reg.all_of<TransformComponent>(e)) {
        const auto& t = reg.get<TransformComponent>(e);
        state["Transform"] = { { "position", { t.position.x, t.position.y, t.position.z } },
                               { "rotation", { t.rotation.x, t.rotation.y, t.rotation.z } },
                               { "scale", { t.scale.x, t.scale.y, t.scale.z } } };
    }
    for (const std::string& key : componentKeys(p.components)) {
        if (key == "Script") syncLiveScriptValues(reg, e);
        const ComponentInfo* info = ComponentRegistry::find(key);
        if (!info) continue;
        if (info->write) info->write(reg, e, state);   // özel kanca (sahne dosyasıyla aynı biçim)
        else if (info->find) SceneJson::writeFields(*info, reg, e, state);
    }
    GameData::setString(keyOf(scene, entityId(reg, e)), state.dump());
}

glm::vec3 vec3(const json& j, const glm::vec3& fallback) {
    if (!j.is_array() || j.size() < 3) return fallback;
    glm::vec3 v = fallback;
    for (int i = 0; i < 3; ++i)
        if (j[static_cast<std::size_t>(i)].is_number()) v[i] = j[static_cast<std::size_t>(i)].get<float>();
    return v;
}

// Sahnenin servisi: oyunda yok edilen kalıcı nesneyi kaydeder, sahne
// kapanırken (kayıt defterinden önce) kalanları yazar.
class PersistService final : public SceneService {
public:
    explicit PersistService(Scene& scene) : m_scene(scene), m_generation(GameData::generation()) {
        live().push_back(this);
    }
    ~PersistService() override {
        live().erase(std::remove(live().begin(), live().end(), this), live().end());
    }
    // Script'ler kapanmadan: çalışan script'lerin değerleri de yazılır.
    void onSceneClosing() override { capture(); }
    void onEntityDestroying(entt::entity e) override {
        auto& reg = m_scene.getRegistry();
        const auto* p = reg.try_get<PersistComponent>(e);
        if (!p || !p->applied || !current()) return;
        if (p->removal) GameData::setString(keyOf(m_scene, entityId(reg, e)), R"({"removed":true})");
        else writeState(m_scene, e);
    }
    // Uygulanmış nesnelerin durumunu yazar (depo o günden beri değişmediyse).
    void capture() {
        if (!current()) return;
        auto& reg = m_scene.getRegistry();
        for (const entt::entity e : reg.view<PersistComponent>())
            if (reg.get<PersistComponent>(e).applied) writeState(m_scene, e);
    }
    void restart() { m_generation = GameData::generation(); }
    bool current() const { return m_generation == GameData::generation(); }
    static std::vector<PersistService*>& live() {
        static std::vector<PersistService*> services;
        return services;
    }
private:
    Scene& m_scene;
    std::uint64_t m_generation;
};

} // namespace

std::string entityId(const entt::registry& reg, entt::entity e) {
    if (const auto* p = reg.try_get<PersistComponent>(e); p && !p->id.empty()) return p->id;
    std::string path;
    for (entt::entity n = e; n != entt::null && reg.valid(n); n = Hierarchy::parent(reg, n)) {
        const auto* tag = reg.try_get<TagComponent>(n);
        const std::string name = tag ? tag->name : "?";
        path = path.empty() ? name : name + "/" + path;
    }
    return path;
}

std::string keyOf(const Scene& scene, const std::string& id) {
    return std::string(kKeyPrefix) + scene.getName() + "/" + id;
}

void captureAll() {
    for (PersistService* service : PersistService::live()) service->capture();
}

void update(Scene& scene, float) {
    auto& reg = scene.getRegistry();
    if (reg.storage<PersistComponent>().empty()) return;
    auto* service = scene.findService<PersistService>();
    if (!service) {
        service = &scene.setService(std::make_unique<PersistService>(scene));
        GameData::addBeforeSave(&captureAll);
    } else if (!service->current()) {
        // Depo baştan değişti (yükleme/yeni oyun): sahnedekiler yeni depoya göre.
        service->restart();
    }
    std::vector<entt::entity> pending;
    for (const entt::entity e : reg.view<PersistComponent>())
        if (!reg.get<PersistComponent>(e).applied) pending.push_back(e);
    for (const entt::entity e : pending) {
        if (!reg.valid(e)) continue;   // ata yok edildi
        const std::string text = GameData::getString(keyOf(scene, entityId(reg, e)));
        if (text.empty()) {
            reg.get<PersistComponent>(e).applied = true;
            continue;
        }
        json state;
        try {
            state = json::parse(text);
        } catch (...) {
            LOG_WARN("Kalıcı nesnenin kaydı bozuk: " << entityId(reg, e));
            reg.get<PersistComponent>(e).applied = true;
            continue;
        }
        if (state.value("removed", false)) {
            reg.get<PersistComponent>(e).applied = false;   // silinirken yeniden yazılmasın
            scene.destroyEntity(Entity(e, &scene));
            continue;
        }
        if (const auto t = state.find("Transform"); t != state.end() && t->is_object()) {
            auto& tc = reg.get<TransformComponent>(e);
            tc.position = vec3(t->value("position", json()), tc.position);
            tc.rotation = vec3(t->value("rotation", json()), tc.rotation);
            tc.scale = vec3(t->value("scale", json()), tc.scale);
        }
        Entity entity(e, &scene);
        for (const std::string& key : componentKeys(reg.get<PersistComponent>(e).components)) {
            if (key == "Script") {
                if (const auto s = state.find("Script"); s != state.end() && s->is_object()) applyScriptValues(reg, e, *s);
                continue;
            }
            const ComponentInfo* info = ComponentRegistry::find(key);
            if (!info || !state.contains(key)) continue;
            try {
                if (info->read) info->read(scene, entity, state);
                else if (info->emplace) SceneJson::readFields(*info, scene, entity, state);
            } catch (const std::exception& ex) {
                LOG_WARN("Kalıcı nesnenin " << key << " kaydı okunamadı (" << entityId(reg, e) << "): " << ex.what());
            }
        }
        if (reg.valid(e) && reg.all_of<PersistComponent>(e)) reg.get<PersistComponent>(e).applied = true;
    }
}

} // namespace Persist
