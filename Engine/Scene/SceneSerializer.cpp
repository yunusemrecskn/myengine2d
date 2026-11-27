#include "Scene/SceneSerializer.h"
#include "Scene/Reflection/ComponentRegistry.h"
#include "Scene/Reflection/JsonFields.h"
#include "Scene/Hierarchy.h"
#include "Scene/Components/Components.h"
#include "Core/VirtualFS.h"
#include "Core/Types.h"
#include "nlohmann/json.hpp"
#include <fstream>
#include <sstream>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>
#include <unordered_map>
#include <stdexcept>
#include <system_error>
#include <unordered_set>

#ifdef _WIN32
#  define NOMINMAX
#  include <Windows.h>
#endif

using json = nlohmann::json;
using namespace SceneJson;   // denetimli okuma ve vektör yardımcıları (Reflection/JsonFields)

namespace {

// Kaydedilecek ağaçtaki NaN/sonsuz sayılar 0 olur. JSON bunları yazamaz
// (null'a dönüşür); bir nesnenin bozuk değeri bütün sahneyi okunmaz yapmasın.
void sanitizeNumbers(json& value) {
    if (value.is_number_float()) {
        if (!std::isfinite(value.get<double>())) value = 0.0;
    } else if (value.is_structured()) {
        for (auto& child : value) sanitizeNumbers(child);
    }
}

// Temp dosya hedefle aynı klasördedir; POSIX rename bu sayede atomiktir.
std::filesystem::path temporaryPathFor(const std::filesystem::path& target) {
    static std::atomic<unsigned long long> counter{0};
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    auto temporary = target;
    temporary += ".tmp." + std::to_string(stamp) + "."
              + std::to_string(counter.fetch_add(1, std::memory_order_relaxed));
    return temporary;
}

bool replaceFile(const std::filesystem::path& temporary,
                 const std::filesystem::path& target,
                 std::error_code& error) {
#ifdef _WIN32
    if (::MoveFileExW(temporary.c_str(), target.c_str(),
                      MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error.clear();
        return true;
    }
    error = std::error_code(static_cast<int>(::GetLastError()),
                            std::system_category());
    return false;
#else
    std::filesystem::rename(temporary, target, error);
    return !error;
#endif
}

bool writeJsonAtomically(const json& value, const std::string& path,
                         const char* description) {
    namespace fs = std::filesystem;
    const fs::path target(path);
    const fs::path temporary = temporaryPathFor(target);

    try {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) {
            LOG_ERROR("Failed to open temporary " << description
                      << " file for writing: " << temporary.string());
            return false;
        }
        file << value.dump(2, ' ', false, json::error_handler_t::replace);
        file.flush();
        if (!file) {
            file.close();
            std::error_code ignored;
            fs::remove(temporary, ignored);
            LOG_ERROR("Failed while writing " << description << ": " << path);
            return false;
        }
        file.close();

        std::error_code error;
        if (!replaceFile(temporary, target, error)) {
            const auto replaceError = error;
            std::error_code ignored;
            fs::remove(temporary, ignored);
            LOG_ERROR("Failed to replace " << description << " file: " << path
                      << " (" << replaceError.message() << ")");
            return false;
        }
        return true;
    }
    catch (const std::exception& ex) {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        LOG_ERROR("Failed to save " << description << ": " << ex.what());
        return false;
    }
}



} // namespace

// ══════════════════════════════════════════════════════════════════════════════
//  ENTITY → JSON  (tek entity'nin tüm component'leri)
//  serialize(), duplicateEntity() ve saveEntityAsPrefab() bu tek fonksiyonu
//  paylaşır. Yeni bileşen: Reflection/BuiltinComponents.cpp'ye bir describe<T> girdisi.
// ══════════════════════════════════════════════════════════════════════════════
static bool prefabRootHasGroups(const std::string& source);
static const json* prefabRootBase(const std::string& source);

// ── Prefab örneği geçersiz kılmaları (C0-3) ──────────────────────────────────
// Nesnenin bileşenleri, dosyadaki anahtarlarıyla (Tag/Transform/Groups hariç).
static json componentsJson(entt::registry& reg, entt::entity e) {
    json out = json::object();
    for (const ComponentInfo& component : ComponentRegistry::all())
        if (component.write) component.write(reg, e, out);
        else if (component.find) writeFields(component, reg, e, out);
    return out;
}

// Sprite sayfası UV'si animasyondan her kare yeniden hesaplanır (editör
// önizlemesi de yazar): animasyonlu nesnede fark sayılmaz.
static void dropDerived(json& components) {
    if (!components.contains("SpriteAnimation")) return;
    if (const auto it = components.find("Sprite"); it != components.end() && it->is_object()) {
        it->erase("uvOffset");
        it->erase("uvSize");
    }
}

// base → current farkı (JSON merge patch, RFC 7396): yalnız değişen anahtarlar,
// iç nesnelerde özyinelemeli; current'ta olmayan anahtar null.
static json makePatch(const json& base, const json& current) {
    if (!base.is_object() || !current.is_object()) return current;
    json patch = json::object();
    for (auto it = current.begin(); it != current.end(); ++it) {
        const auto b = base.find(it.key());
        if (b == base.end()) patch[it.key()] = *it;
        else if (*b != *it) patch[it.key()] = makePatch(*b, *it);
    }
    for (auto it = base.begin(); it != base.end(); ++it)
        if (!current.contains(it.key())) patch[it.key()] = nullptr;
    return patch;
}

static void mergePatch(json& target, const json& patch) {
    if (!patch.is_object()) { target = patch; return; }
    if (!target.is_object()) target = json::object();
    for (auto it = patch.begin(); it != patch.end(); ++it) {
        if (it->is_null()) target.erase(it.key());
        else mergePatch(target[it.key()], *it);
    }
}

// Örneğin "Prefab" nesnesine farkı yazar: değişen ve eklenen bileşenler
// "overrides"ta (bileşen içinde yalnız değişen alanlar), kaldırılanlar "removed"da.
static void writeOverrides(json base, json current, json& prefab) {
    dropDerived(base);
    dropDerived(current);
    json overrides = json::object();
    json removed = json::array();
    for (auto it = current.begin(); it != current.end(); ++it) {
        const auto b = base.find(it.key());
        if (b == base.end()) overrides[it.key()] = *it;
        else if (*b != *it) overrides[it.key()] = makePatch(*b, *it);
    }
    for (auto it = base.begin(); it != base.end(); ++it)
        if (!current.contains(it.key())) removed.push_back(it.key());
    if (!overrides.empty()) prefab["overrides"] = std::move(overrides);
    if (!removed.empty()) prefab["removed"] = std::move(removed);
}

// Bileşeni verilen JSON nesnesinden baştan kurar (varsa önce kaldırılır:
// dosyada olmayan alan varsayılan değerini alsın).
static void rebuildComponent(const ComponentInfo& info, Scene& scene, Entity e, const json& object) {
    if (info.remove) info.remove(scene.getRegistry(), e.getHandle());
    const json holder = { { info.key, object } };
    if (info.read) info.read(scene, e, holder);
    else if (info.emplace) readFields(info, scene, e, holder);
}

// Dosyadaki geçersiz kılmaları kurulmuş örneğin köküne uygular.
static void applyOverrides(Scene& scene, Entity e, const json& prefab) {
    auto& reg = scene.getRegistry();
    if (const auto it = prefab.find("removed"); it != prefab.end()) {
        if (!it->is_array()) schemaError("entity.Prefab.removed", "expected an array of strings");
        for (const json& key : *it) {
            if (!key.is_string()) schemaError("entity.Prefab.removed", "expected an array of strings");
            const ComponentInfo* info = ComponentRegistry::find(key.get<std::string>());
            if (info && info->remove) info->remove(reg, e.getHandle());
        }
    }
    const auto it = prefab.find("overrides");
    if (it == prefab.end()) return;
    if (!it->is_object()) schemaError("entity.Prefab.overrides", "expected an object");
    const json current = componentsJson(reg, e.getHandle());
    // Kayıt sırasıyla: bileşen ekleme sırası normal yüklemeyle aynı kalır.
    for (const ComponentInfo& info : ComponentRegistry::all()) {
        const auto patch = it->find(info.key);
        if (patch == it->end()) continue;
        const bool had = current.contains(info.key);
        json merged = had ? current.at(info.key) : json::object();
        mergePatch(merged, *patch);
        try {
            rebuildComponent(info, scene, e, merged);
        }
        catch (const std::exception& ex) {
            // Prefab örneğin altında değişmiş olabilir (ör. bileşeni silinmiş, fark
            // eksik kalır): sahne yine açılır, bileşen prefab'daki haline döner.
            LOG_WARN("Prefab örneğinin geçersiz kılması uygulanamadı (" << info.key << "): " << ex.what());
            if (had) rebuildComponent(info, scene, e, current.at(info.key));
            else if (info.remove) info.remove(reg, e.getHandle());
        }
    }
}

static json entityToJson(entt::registry& reg, entt::entity e) {
    json ej;
    const auto* instance = reg.try_get<PrefabInstanceComponent>(e);

    // Tag
    if (reg.all_of<TagComponent>(e))
        ej["Tag"] = { {"name", reg.get<TagComponent>(e).name} };

    // Gruplar — boş liste yazmıyoruz ki sahne dosyaları gereksiz şişmesin.
    // Ancak prefab kökünün grupları örnekte silindiyse boş liste yazılır;
    // yoksa yüklemede prefab'ın grupları geri gelirdi.
    if (const auto* gc = reg.try_get<GroupComponent>(e); gc && !gc->groups.empty())
        ej["Groups"] = gc->groups;
    else if (instance && prefabRootHasGroups(instance->source))
        ej["Groups"] = json::array();

    // Transform
    if (reg.all_of<TransformComponent>(e)) {
        auto& t = reg.get<TransformComponent>(e);
        ej["Transform"] = {
            {"position", vec3ToJson(t.position)},
            {"rotation", vec3ToJson(t.rotation)},
            {"scale",    vec3ToJson(t.scale)},
        };
    }

    // Prefab örneği: kaynaktan gelen her şey (bileşenler, alt ağaç) dosyaya
    // YAZILMAZ; yalnız kaynak yolu ve örneğe sonradan eklenen çocuklar.
    if (instance) {
        json prefab = { {"source", instance->source} };
        if (instance->missing) {
            const json kept = json::parse(instance->keptOverrides, nullptr, /*allow_exceptions=*/false);
            if (kept.is_object())
                for (auto it = kept.begin(); it != kept.end(); ++it) prefab[it.key()] = *it;
        } else if (const json* base = prefabRootBase(instance->source)) {
            writeOverrides(*base, componentsJson(reg, e), prefab);
        }
        ej["Prefab"] = std::move(prefab);
        json extra = json::array();
        for (const entt::entity child : Hierarchy::children(reg, e))
            if (reg.valid(child) && !reg.all_of<PrefabPartComponent>(child))
                extra.push_back(entityToJson(reg, child));
        if (!extra.empty()) ej["Children"] = std::move(extra);
        return ej;
    }

    // Bileşenler (ComponentRegistry sırasıyla).
    for (const ComponentInfo& component : ComponentRegistry::all())
        if (component.write) component.write(reg, e, ej);
        else if (component.find) writeFields(component, reg, e, ej);

    // Sahne ağacı: çocuklar ebeveynin içinde, sıralarıyla (dönüşümleri yerel).
    const auto& kids = Hierarchy::children(reg, e);
    if (!kids.empty()) {
        json children = json::array();
        for (const entt::entity child : kids)
            if (reg.valid(child)) children.push_back(entityToJson(reg, child));
        if (!children.empty()) ej["Children"] = std::move(children);
    }

    return ej;
}

// ══════════════════════════════════════════════════════════════════════════════
//  JSON → ENTITY
// ══════════════════════════════════════════════════════════════════════════════
static Entity instantiateSource(Scene& scene, const std::string& source,
                                const std::string& fallbackName);

// İç içe "Children" sınırı. Windows'ta yığın 1 MB'tır ve Debug çerçeveleri
// büyüktür: sınır, yüklemenin özyinelemesi bu yığına rahat sığacak kadardır.
constexpr int kMaxHierarchyDepth = 128;

// Nesnenin "Children" derinliği, özyinelemesiz (sınırı aşınca bırakır).
static int childrenDepth(const json& root) {
    int deepest = 0;
    std::vector<std::pair<const json*, int>> stack{ { &root, 1 } };
    while (!stack.empty() && deepest <= kMaxHierarchyDepth) {
        const auto [node, level] = stack.back();
        stack.pop_back();
        deepest = std::max(deepest, level);
        if (!node->is_object()) continue;
        const auto it = node->find("Children");
        if (it == node->end() || !it->is_array()) continue;
        for (const json& child : *it) stack.push_back({ &child, level + 1 });
    }
    return deepest;
}

static Entity entityFromJson(Scene& scene, const json& ej) {
    requireObject(ej, "entity");
    // İç içe "Children" derinliği sınırlı: bozuk/kötü niyetli bir dosya
    // özyinelemeyle yığını taşırıp editörü kapatmasın. Dosyadaki ağaç inmeden
    // önce ölçülür; prefab içindekiler inerken sayılır.
    static thread_local int depth = 0;
    struct DepthGuard { DepthGuard() { ++depth; } ~DepthGuard() { --depth; } } guard;
    if (depth > kMaxHierarchyDepth || (depth == 1 && childrenDepth(ej) > kMaxHierarchyDepth))
        schemaError("entity.Children", "hierarchy is nested too deeply");

    std::string name = "Entity";
    if (const auto* tag = optionalObject(ej, "Tag", "entity"))
        name = readString(*tag, "name", name, "entity.Tag");

    // ── Prefab örneği: alt ağaç kaynaktan, üstüne kökün ad/dönüşüm/grupları
    //    ve örneğe eklenmiş çocuklar.
    if (const auto* jp = optionalObject(ej, "Prefab", "entity")) {
        const std::string source = readString(*jp, "source", "", "entity.Prefab");
        if (source.empty()) schemaError("entity.Prefab.source", "expected a file path");
        Entity e = instantiateSource(scene, source, name);
        auto& reg = scene.getRegistry();
        if (ej.contains("Tag")) reg.get<TagComponent>(e.getHandle()).name = name;
        if (const auto* jt = optionalObject(ej, "Transform", "entity")) {
            auto& t = e.getComponent<TransformComponent>();
            t.position = readOptionalVector<3>(*jt, "position", t.position, "entity.Transform");
            t.rotation = readOptionalVector<3>(*jt, "rotation", t.rotation, "entity.Transform");
            t.scale = readOptionalVector<3>(*jt, "scale", t.scale, "entity.Transform");
        }
        if (const auto it = ej.find("Groups"); it != ej.end()) {
            if (!it->is_array()) schemaError("entity.Groups", "expected an array of strings");
            auto& gc = reg.get_or_emplace<GroupComponent>(e.getHandle());
            gc.groups.clear();
            for (const json& item : *it) {
                if (!item.is_string()) schemaError("entity.Groups", "expected an array of strings");
                gc.add(item.get<std::string>());
            }
        }
        // Kökteki geçersiz kılmalar; kaynak açılamadıysa olduğu gibi saklanır.
        if (auto* inst = reg.try_get<PrefabInstanceComponent>(e.getHandle()); inst && inst->missing) {
            json kept = json::object();
            for (const char* key : { "overrides", "removed" })
                if (const auto it = jp->find(key); it != jp->end()) kept[key] = *it;
            if (!kept.empty()) inst->keptOverrides = kept.dump();
        } else {
            applyOverrides(scene, e, *jp);
        }
        if (const auto it = ej.find("Children"); it != ej.end()) {
            if (!it->is_array()) schemaError("entity.Children", "expected an array");
            for (const auto& cj : *it) {
                const Entity child = entityFromJson(scene, cj);
                Hierarchy::setParent(reg, child.getHandle(), e.getHandle(), /*keepWorld=*/false);
            }
        }
        return e;
    }

    Entity e = scene.createEntity(name);
    auto& reg = scene.getRegistry();

    // Transform (createEntity default ekler, override et)
    if (const auto* jt = optionalObject(ej, "Transform", "entity")) {
        auto& t = e.getComponent<TransformComponent>();
        t.position = readOptionalVector<3>(*jt, "position", t.position,
                                           "entity.Transform");
        t.rotation = readOptionalVector<3>(*jt, "rotation", t.rotation,
                                           "entity.Transform");
        t.scale = readOptionalVector<3>(*jt, "scale", t.scale,
                                        "entity.Transform");
    }

    // Gruplar
    if (ej.contains("Groups")) {
        const json& jg = ej["Groups"];
        if (!jg.is_array())
            schemaError("entity.Groups", "expected an array of strings");
        auto& gc = e.addComponent<GroupComponent>();
        for (const json& item : jg) {
            if (!item.is_string())
                schemaError("entity.Groups", "expected an array of strings");
            gc.add(item.get<std::string>());
        }
    }

    // Bileşenler (ComponentRegistry sırasıyla).
    for (const ComponentInfo& component : ComponentRegistry::all())
        if (component.read) component.read(scene, e, ej);
        else if (component.emplace) readFields(component, scene, e, ej);

    // Çocuklar (iç içe). Dönüşümleri dosyada zaten yereldir.
    if (const auto it = ej.find("Children"); it != ej.end()) {
        if (!it->is_array()) schemaError("entity.Children", "expected an array");
        for (const auto& cj : *it) {
            const Entity child = entityFromJson(scene, cj);
            Hierarchy::setParent(reg, child.getHandle(), e.getHandle(), /*keepWorld=*/false);
        }
    }

    return e;
}

// ══════════════════════════════════════════════════════════════════════════════
//  SAHNE ↔ JSON (ortak çekirdek)
// ══════════════════════════════════════════════════════════════════════════════
static json environmentToJson(const EnvironmentSettings& e) {
    return {
        {"background", vec4ToJson(e.background)},
        {"ambientLight", vec3ToJson(e.ambientLight)},
        {"glow", {
            {"enabled", e.glow}, {"intensity", e.glowIntensity},
            {"threshold", e.glowThreshold}, {"spread", e.glowSpread},
        }},
        {"adjust", {
            {"enabled", e.adjust}, {"brightness", e.brightness}, {"contrast", e.contrast},
            {"saturation", e.saturation}, {"tint", vec3ToJson(e.tint)},
        }},
        {"vignette", {
            {"enabled", e.vignette}, {"intensity", e.vignetteIntensity},
            {"smoothness", e.vignetteSmoothness}, {"color", vec3ToJson(e.vignetteColor)},
        }},
    };
}

static EnvironmentSettings environmentFromJson(const json& in) {
    const std::string ctx = "scene.settings.environment";
    requireObject(in, ctx);
    EnvironmentSettings e;
    e.background = readOptionalVector<4>(in, "background", e.background, ctx);
    e.ambientLight = readOptionalVector<3>(in, "ambientLight", e.ambientLight, ctx);
    if (const auto* g = optionalObject(in, "glow", ctx)) {
        e.glow          = readBool(*g, "enabled", e.glow, ctx + ".glow");
        e.glowIntensity = std::clamp(readFloat(*g, "intensity", e.glowIntensity, ctx + ".glow"), 0.f, 10.f);
        e.glowThreshold = std::clamp(readFloat(*g, "threshold", e.glowThreshold, ctx + ".glow"), 0.f, 10.f);
        e.glowSpread    = std::clamp(readFloat(*g, "spread", e.glowSpread, ctx + ".glow"), 0.1f, 4.f);
    }
    if (const auto* a = optionalObject(in, "adjust", ctx)) {
        e.adjust     = readBool(*a, "enabled", e.adjust, ctx + ".adjust");
        e.brightness = std::clamp(readFloat(*a, "brightness", e.brightness, ctx + ".adjust"), 0.f, 8.f);
        e.contrast   = std::clamp(readFloat(*a, "contrast", e.contrast, ctx + ".adjust"), 0.f, 8.f);
        e.saturation = std::clamp(readFloat(*a, "saturation", e.saturation, ctx + ".adjust"), 0.f, 8.f);
        e.tint       = readOptionalVector<3>(*a, "tint", e.tint, ctx + ".adjust");
    }
    if (const auto* v = optionalObject(in, "vignette", ctx)) {
        e.vignette           = readBool(*v, "enabled", e.vignette, ctx + ".vignette");
        e.vignetteIntensity  = std::clamp(readFloat(*v, "intensity", e.vignetteIntensity, ctx + ".vignette"), 0.f, 1.f);
        e.vignetteSmoothness = std::clamp(readFloat(*v, "smoothness", e.vignetteSmoothness, ctx + ".vignette"), 0.f, 1.f);
        e.vignetteColor      = readOptionalVector<3>(*v, "color", e.vignetteColor, ctx + ".vignette");
    }
    return e;
}

static json settingsToJson(const SceneSettings& s) {
    json out = {
        {"gravity", {s.gravity.x, s.gravity.y}},
        {"music", s.music},
        {"musicVolume", s.musicVolume},
    };
    // Varsayılan ortam yazılmaz: eski sahne dosyaları kaydedilince değişmez.
    if (s.environment != EnvironmentSettings{})
        out["environment"] = environmentToJson(s.environment);
    if (s.navigation != NavigationSettings{})
        out["navigation"] = { {"cellSize", s.navigation.cellSize},
                              {"agentRadius", s.navigation.agentRadius},
                              {"diagonal", s.navigation.diagonal} };
    if (s.overlay) out["overlay"] = true;
    if (s.ySortLayers) out["ySortLayers"] = s.ySortLayers;
    return out;
}

static SceneSettings settingsFromJson(const json& in) {
    requireObject(in, "scene.settings");
    SceneSettings s;
    s.gravity = readOptionalVector<2>(in, "gravity", s.gravity, "scene.settings");
    s.music = readString(in, "music", s.music, "scene.settings");
    s.musicVolume = std::clamp(readFloat(in, "musicVolume", s.musicVolume,
                                         "scene.settings"), 0.f, 1.f);
    if (in.contains("environment"))
        s.environment = environmentFromJson(in["environment"]);
    if (const auto* jn = optionalObject(in, "navigation", "scene.settings")) {
        const std::string ctx = "scene.settings.navigation";
        s.navigation.cellSize = std::clamp(readFloat(*jn, "cellSize", s.navigation.cellSize, ctx), 2.f, 1024.f);
        s.navigation.agentRadius = std::max(0.f, readFloat(*jn, "agentRadius", s.navigation.agentRadius, ctx));
        s.navigation.diagonal = readBool(*jn, "diagonal", s.navigation.diagonal, ctx);
    }
    s.overlay = readBool(in, "overlay", s.overlay, "scene.settings");
    if (const auto it = in.find("ySortLayers"); it != in.end() && it->is_number_integer())
        s.ySortLayers = static_cast<std::uint16_t>(it->get<int>() & 0xFFFF);
    return s;
}

static json sceneToJson(Scene& scene) {
    auto& reg = scene.getRegistry();
    json out;
    out["name"]     = scene.getName();
    out["settings"] = settingsToJson(scene.settings());
    out["entities"] = json::array();

    // ÖNEMLİ: entt view'ları TERS oluşturma sırasında iterasyon yapar.
    // Doğrudan yazsaydık her kaydet→yükle→kaydet döngüsü entity dizisini
    // ters çevirirdi (dosyada diff gürültüsü + undo sonrası sahte fark).
    // Handle'a göre artan sıralama oluşturma sırasını verir ve çıktıyı
    // BAYT-KARARLI yapar: serialize(deserialize(s)) == s.
    // Yalnız kökler yazılır; çocuklar ebeveynlerinin içinde ("Children").
    for (auto e : Hierarchy::roots(reg))
        out["entities"].push_back(entityToJson(reg, e));
    sanitizeNumbers(out);
    return out;
}

static void populateScene(Scene& scene, const json& in) {
    requireObject(in, "scene");
    const auto entitiesIt = in.find("entities");
    if (entitiesIt == in.end()) schemaError("scene", "missing 'entities' array");
    if (!entitiesIt->is_array()) schemaError("scene.entities", "expected an array");

    // v3: sahne adını da geri yükle — round-trip'in son eksik parçası.
    // (EditorHistory bayt-karşılaştırması için serialize(deserialize(s)) == s
    //  olmalı; ad geri gelmeyince her undo sonrası hayalet fark doğuyordu.)
    if (in.contains("name"))
        scene.setName(readString(in, "name", scene.getName(), "scene"));
    // Ayarsız eski sahne dosyaları varsayılanlarla açılır.
    if (in.contains("settings"))
        scene.settings() = settingsFromJson(in["settings"]);

    for (const auto& ej : *entitiesIt)
        entityFromJson(scene, ej);
}

namespace {
// Bir işlemin sahneye eklediği nesneleri kaydeder; işlem yarıda kalırsa
// yalnız onlar geri alınır. Bütün sahneyi önce/sonra taramak yerine EnTT'nin
// oluşturma sinyalini dinler: büyük sahnede spawn O(sahne) olmaz. İç içe
// kayıtlar (prefab içinde prefab) birbirinden bağımsızdır.
class CreationLog {
public:
    explicit CreationLog(Scene& scene) : m_scene(scene) {
        scene.getRegistry().on_construct<entt::entity>().connect<&CreationLog::add>(*this);
    }
    ~CreationLog() {
        m_scene.getRegistry().on_construct<entt::entity>().disconnect<&CreationLog::add>(*this);
    }
    CreationLog(const CreationLog&) = delete;
    CreationLog& operator=(const CreationLog&) = delete;

    void rollback() {
        auto& reg = m_scene.getRegistry();
        // Ebeveyn silinince çocukları da gider; sonraki kayıtlar geçersizdir.
        for (const entt::entity e : m_created)
            if (reg.valid(e)) m_scene.destroyEntity(Entity{ e, &m_scene });
        m_created.clear();
    }

private:
    void add(entt::registry&, entt::entity e) { m_created.push_back(e); }
    Scene& m_scene;
    std::vector<entt::entity> m_created;
};
} // namespace

// ══════════════════════════════════════════════════════════════════════════════
//  PREFAB ÖRNEKLERİ (iç içe sahneler)
// ══════════════════════════════════════════════════════════════════════════════
namespace {
// Şu an kurulmakta olan kaynaklar: bir prefab kendini (doğrudan ya da dolaylı)
// içerirse sonsuz özyineleme yerine yer tutucu kurulur.
std::vector<std::string>& loadingSources() {
    static thread_local std::vector<std::string> stack;
    return stack;
}
constexpr std::size_t kMaxPrefabDepth = 16;

Entity makePlaceholder(Scene& scene, const std::string& source, const std::string& name) {
    Entity e = scene.createEntity(name);
    auto& inst = e.addComponent<PrefabInstanceComponent>();
    inst.source = source;
    inst.missing = true;
    return e;
}

// Kök örnek olur; altındaki (başka bir örneğe ait olmayan) nesneler parçası.
// İç içe örneğin parçaları kendi köküne bağlı kalır: bağlantı koparılınca
// iç örnek yine örnek olarak kalsın diye.
void markInstance(entt::registry& reg, entt::entity root, const std::string& source) {
    reg.remove<PrefabPartComponent>(root);
    auto& inst = reg.emplace_or_replace<PrefabInstanceComponent>(root);
    inst.source = source;
    inst.missing = false;
    std::vector<entt::entity> subtree;
    Hierarchy::collectSubtree(reg, root, subtree);
    for (std::size_t i = 1; i < subtree.size(); ++i)
        if (!reg.all_of<PrefabPartComponent>(subtree[i]))
            reg.emplace<PrefabPartComponent>(subtree[i]).instanceRoot = root;
}
} // namespace

// Ayrıştırılmış prefab önbellekte: oyunda aynı prefab sık örneklenir
// (mermi, efekt). Paketli oyunda dosya değişmez; editörde checkStamp ise
// dosya yeniden okunur ve içerik (boyut + özet) farklıysa yeniden ayrıştırılır.
// Yalnız değişiklik zamanına bakmak yetmiyordu: Windows'ta aynı saat
// diliminde iki kez yazılan dosyanın damgası değişmeyebiliyor ve eski
// içerik dönüyordu (scene_correctness prefab testi aralıklı FAIL).
// Okunamazsa nullptr. rootBase: örnek farkının tabanı (kökün bileşenleri),
// gerekince kurulur; içerik değişince kaydıyla birlikte düşer.
namespace {
struct CachedSource {
    json doc;
    std::size_t size = 0;
    std::size_t digest = 0;
    std::shared_ptr<const json> rootBase;
};
} // namespace

static CachedSource* prefabEntry(const std::string& source, bool checkStamp) {
    static std::unordered_map<std::string, CachedSource> cache;
    auto cached = cache.find(source);
    const bool packed = VirtualFS::mounted();
    if (cached != cache.end() && (packed || !checkStamp)) return &cached->second;
    std::string text;
    if (!VirtualFS::readFile(source, text)) {
        LOG_WARN("Prefab kaynağı bulunamadı: " << source);
        if (cached != cache.end()) cache.erase(cached);
        return nullptr;
    }
    const std::size_t digest = std::hash<std::string>{}(text);
    if (cached != cache.end() && cached->second.size == text.size() && cached->second.digest == digest)
        return &cached->second;
    CachedSource entry;
    try { entry.doc = json::parse(text); }
    catch (const std::exception& ex) {
        LOG_ERROR("Prefab okunamadı: " << source << " (" << ex.what() << ")");
        if (cached != cache.end()) cache.erase(cached);
        return nullptr;
    }
    entry.size = text.size();
    entry.digest = digest;
    return &cache.insert_or_assign(source, std::move(entry)).first->second;
}

static const json* prefabSource(const std::string& source, bool checkStamp) {
    const CachedSource* entry = prefabEntry(source, checkStamp);
    return entry ? &entry->doc : nullptr;
}

// Prefab'ın taze kurulmuş kökünün bileşenleri (örnek farkının tabanı).
static const json* prefabRootBase(const std::string& source) {
    const CachedSource* entry = prefabEntry(source, /*checkStamp=*/true);
    if (!entry) return nullptr;
    if (entry->rootBase) return entry->rootBase.get();
    json base;
    try {
        Scene staging("Prefab base");
        const Entity root = instantiateSource(staging, source, "Entity");
        const auto* inst = staging.getRegistry().try_get<PrefabInstanceComponent>(root.getHandle());
        if (!inst || inst->missing) return nullptr;
        base = componentsJson(staging.getRegistry(), root.getHandle());
    }
    catch (const std::exception& ex) {
        LOG_ERROR("Prefab tabanı kurulamadı: " << source << " (" << ex.what() << ")");
        return nullptr;
    }
    // Kurulum önbelleğe başka kaynaklar eklemiş olabilir: kayıt yeniden bulunur.
    CachedSource* again = prefabEntry(source, /*checkStamp=*/false);
    if (!again) return nullptr;
    again->rootBase = std::make_shared<const json>(std::move(base));
    return again->rootBase.get();
}

// Prefab kaynağının kökü grup taşıyor mu (örnekte gruplar silindiyse bunu
// dosyaya yazmak için). Birden çok köklü prefab'ın ortak kökü grupsuzdur.
static bool prefabRootHasGroups(const std::string& source) {
    const json* doc = prefabSource(source, /*checkStamp=*/false);
    if (!doc || !doc->is_object()) return false;
    const json* root = doc;
    if (const auto it = doc->find("entity"); it != doc->end()) root = &*it;
    else if (const auto list = doc->find("entities"); list != doc->end()) {
        if (!list->is_array() || list->size() != 1) return false;
        root = &(*list)[0];
    }
    if (!root->is_object()) return false;
    const auto groups = root->find("Groups");
    return groups != root->end() && groups->is_array() && !groups->empty();
}

// Kaynağı okuyup sahnede kurar. Kök PrefabInstance, altındaki her nesne
// PrefabPart alır. Açılamayan kaynak sahneyi bozmaz: referansı koruyan bir
// yer tutucu kurulur (kaydedince kaynak yolu kaybolmaz).
static Entity instantiateSource(Scene& scene, const std::string& source,
                                const std::string& fallbackName) {
    auto& stack = loadingSources();
    if (std::find(stack.begin(), stack.end(), source) != stack.end() ||
        stack.size() >= kMaxPrefabDepth) {
        LOG_ERROR("Prefab kendini içeriyor ya da çok derin: " << source);
        return makePlaceholder(scene, source, fallbackName);
    }

    const json* doc = prefabSource(source, /*checkStamp=*/true);
    if (!doc) return makePlaceholder(scene, source, fallbackName);
    const json& in = *doc;

    auto& reg = scene.getRegistry();
    CreationLog created(scene);
    stack.push_back(source);
    Entity root;
    try {
        const json* rootJson = nullptr;
        const json* entities = nullptr;
        requireObject(in, "prefab");
        if (in.contains("entity")) rootJson = &in.at("entity");       // eski biçim
        else if (in.contains("entities")) {
            if (!in.at("entities").is_array()) schemaError("prefab.entities", "expected an array");
            entities = &in.at("entities");
            if (entities->size() == 1) rootJson = &(*entities)[0];
        } else rootJson = &in;

        if (rootJson) {
            root = entityFromJson(scene, *rootJson);
        } else {
            // Birden çok kök (bütün bir sahne): dosya adında ortak bir kök.
            std::string stem = std::filesystem::path(source).stem().string();
            if (stem.size() > 7 && stem.compare(stem.size() - 7, 7, ".prefab") == 0)
                stem.resize(stem.size() - 7);
            root = scene.createEntity(stem.empty() ? fallbackName : stem);
            for (const auto& ej : *entities) {
                const Entity child = entityFromJson(scene, ej);
                Hierarchy::setParent(reg, child.getHandle(), root.getHandle(), false);
            }
        }
    }
    catch (const std::exception& ex) {
        stack.pop_back();
        created.rollback();
        LOG_ERROR("Prefab kurulamadı: " << source << " (" << ex.what() << ")");
        return makePlaceholder(scene, source, fallbackName);
    }
    stack.pop_back();

    markInstance(reg, root.getHandle(), source);
    return root;
}


// Parse + tüm component inşası önce geçici bir sahnede tamamlanır.
// Böylece bozuk bir entity, canlı sahneye kendinden önceki entity'leri eklemiş
// halde bırakamaz. Başarılı commit sırasında beklenmedik bir exception
// olursa yalnızca bu işlemin eklediği handle'lar geri alınır.
// Son başarısız sahne okumasının nedeni (editör durum çubuğunda gösterir).
static std::string s_lastError;

const std::string& SceneSerializer::lastError() { return s_lastError; }

static bool appendSceneTransactional(Scene& scene, const json& input,
                                     const char* operation) {
    json normalized;
    const bool hasName = input.is_object() && input.contains("name");
    const bool hasSettings = input.is_object() && input.contains("settings");
    std::string stagedName;
    SceneSettings stagedSettings;

    try {
        Scene staging(scene.getName());
        populateScene(staging, input);
        stagedName = staging.getName();
        stagedSettings = staging.settings();
        normalized = sceneToJson(staging);
    }
    catch (const std::exception& ex) {
        LOG_ERROR(operation << ": " << ex.what());
        s_lastError = ex.what();
        return false;
    }
    catch (...) {
        LOG_ERROR(operation << ": unknown scene conversion error");
        s_lastError = "unknown scene conversion error";
        return false;
    }

    CreationLog created(scene);
    try {
        for (const auto& entityJson : normalized["entities"])
            entityFromJson(scene, entityJson);
        if (hasName) scene.setName(stagedName);
        if (hasSettings) scene.settings() = stagedSettings;
        return true;
    }
    catch (const std::exception& ex) {
        created.rollback();
        LOG_ERROR(operation << " commit: " << ex.what());
        return false;
    }
    catch (...) {
        created.rollback();
        LOG_ERROR(operation << " commit: unknown error");
        return false;
    }
}

// ══════════════════════════════════════════════════════════════════════════════
//  DOSYA TABANLI API
// ══════════════════════════════════════════════════════════════════════════════
bool SceneSerializer::serialize(Scene& scene, const std::string& path) {
    json out;
    try {
        out = sceneToJson(scene);
    }
    catch (const std::exception& ex) {
        LOG_ERROR("Scene serialization failed: " << ex.what());
        return false;
    }
    if (!writeJsonAtomically(out, path, "scene")) return false;

    LOG_INFO("Scene serialized: " << path << " (" << out["entities"].size() << " entities)");
    return true;
}

bool SceneSerializer::deserialize(Scene& scene, const std::string& path) {
    s_lastError.clear();
    std::string text;
    if (!VirtualFS::readFile(path, text)) {
        LOG_ERROR("Scene file not found: " << path);
        s_lastError = "file not found";
        return false;
    }
    json in;
    try { in = json::parse(text); }
    catch (const std::exception& ex) {
        LOG_ERROR("JSON parse error: " << ex.what());
        s_lastError = ex.what();
        return false;
    }
    if (!appendSceneTransactional(scene, in, "Scene deserialization failed"))
        return false;
    LOG_INFO("Scene deserialized: " << path << " ("
             << in["entities"].size() << " entities)");
    return true;
}

// ══════════════════════════════════════════════════════════════════════════════
//  BELLEK TABANLI API (undo/redo anlık görüntüleri)
//  dump() indent'siz üretilir — hem hızlı hem karşılaştırması ucuz.
// ══════════════════════════════════════════════════════════════════════════════
bool SceneSerializer::serializeToString(Scene& scene, std::string& out) {
    try { out = sceneToJson(scene).dump(-1, ' ', false, json::error_handler_t::replace); }
    catch (const std::exception& ex) {
        LOG_ERROR("serializeToString: " << ex.what());
        return false;
    }
    return true;
}

bool SceneSerializer::deserializeFromString(Scene& scene, const std::string& jsonText) {
    json in;
    try { in = json::parse(jsonText); }
    catch (const std::exception& ex) {
        LOG_ERROR("deserializeFromString parse: " << ex.what());
        return false;
    }
    return appendSceneTransactional(scene, in,
                                    "deserializeFromString failed");
}

// ══════════════════════════════════════════════════════════════════════════════
//  ENTITY ARAÇLARI — çoğaltma & prefab
// ══════════════════════════════════════════════════════════════════════════════
static entt::entity addEntityTransactional(Scene& scene, const json& input,
                                           const char* operation) {
    json normalized;
    try {
        Scene staging("Entity validation");
        entityFromJson(staging, input);
        normalized = sceneToJson(staging)["entities"].at(0);
    }
    catch (const std::exception& ex) {
        LOG_ERROR(operation << ": " << ex.what());
        return entt::null;
    }

    CreationLog created(scene);
    try {
        return entityFromJson(scene, normalized).getHandle();
    }
    catch (const std::exception& ex) {
        created.rollback();
        LOG_ERROR(operation << " commit: " << ex.what());
        return entt::null;
    }
    catch (...) {
        created.rollback();
        LOG_ERROR(operation << " commit: unknown error");
        return entt::null;
    }
}

entt::entity SceneSerializer::duplicateEntity(Scene& scene, entt::entity src) {
    auto& reg = scene.getRegistry();
    if (!reg.valid(src)) return entt::null;

    json ej;
    try { ej = entityToJson(reg, src); sanitizeNumbers(ej); }
    catch (const std::exception& ex) {
        LOG_ERROR("duplicateEntity: " << ex.what());
        return entt::null;
    }

    const entt::entity h = addEntityTransactional(scene, ej, "duplicateEntity");
    if (h == entt::null) return entt::null;

    // Kopya, kaynağın kardeşi olarak hemen arkasına yerleşir (alt ağacıyla).
    if (const entt::entity parent = Hierarchy::parent(reg, src); parent != entt::null) {
        const auto& siblings = Hierarchy::children(reg, parent);
        const auto at = std::find(siblings.begin(), siblings.end(), src);
        const int index = at == siblings.end() ? -1
                                               : static_cast<int>(at - siblings.begin()) + 1;
        Hierarchy::setParent(reg, h, parent, /*keepWorld=*/false, index);
    }

    // Kopyayı ayırt edilir yap: isim + hafif konum kayması
    if (auto* tag = reg.try_get<TagComponent>(h))
        tag->name += " (kopya)";
    if (auto* t = reg.try_get<TransformComponent>(h)) {
        t->position.x += 24.f;
        t->position.y -= 24.f;
    }
    // İki primary kamera kaosuna izin verme
    if (auto* cam = reg.try_get<CameraComponent>(h))
        cam->primary = false;

    return h;
}

// ════════════════════════════════════════════════════════════════════════════
//  Pano: {"myengine":"clipboard","version":1,"entities":[...]} — her kök
//  dünya dönüşümüyle yazılır (bir ebeveynin çocuğuyken de dünyada aynı yer).
// ════════════════════════════════════════════════════════════════════════════
std::string SceneSerializer::copyEntities(Scene& scene, const std::vector<entt::entity>& roots) {
    auto& reg = scene.getRegistry();
    json list = json::array();
    try {
        for (const entt::entity e : roots) {
            if (!reg.valid(e)) continue;
            json ej = entityToJson(reg, e);
            if (ej.contains("Transform") && Hierarchy::hasParent(reg, e)) {
                const Hierarchy::World w = Hierarchy::world(reg, e);
                const glm::vec2 scale = w.scale();
                auto& t = ej["Transform"];
                const float z = t.contains("position") && t["position"].size() > 2 ? t["position"][2].get<float>() : 0.f;
                t["position"] = { w.position.x, w.position.y, z };
                if (t.contains("rotation") && t["rotation"].size() > 2) t["rotation"][2] = w.rotationDegrees();
                t["scale"] = { scale.x, scale.y, 1.f };
            }
            sanitizeNumbers(ej);
            list.push_back(std::move(ej));
        }
    } catch (const std::exception& ex) {
        LOG_ERROR("copyEntities: " << ex.what());
        return {};
    }
    if (list.empty()) return {};
    return json{ { "myengine", "clipboard" }, { "version", 1 }, { "entities", list } }
        .dump(1, ' ', false, json::error_handler_t::replace);
}

std::string SceneSerializer::entityComponents(Scene& scene, entt::entity e) {
    auto& reg = scene.getRegistry();
    if (!reg.valid(e)) return {};
    try {
        json ej = entityToJson(reg, e);
        ej.erase("Children");
        sanitizeNumbers(ej);
        return ej.dump(-1, ' ', false, json::error_handler_t::replace);
    } catch (const std::exception& ex) {
        LOG_ERROR("entityComponents: " << ex.what());
        return {};
    }
}

bool SceneSerializer::applyComponent(Scene& scene, entt::entity e, const std::string& key,
                                     const std::string& valueJson, std::string* error) {
    auto& reg = scene.getRegistry();
    const auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    if (!reg.valid(e)) return fail("nesne artık yok");
    try {
        const json value = json::parse(valueJson);
        const std::string context = "entity." + key;
        requireObject(value, context);
        if (key == "Tag") {
            auto& tag = reg.get<TagComponent>(e);
            tag.name = readString(value, "name", tag.name, context);
            return true;
        }
        if (key == "Transform") {
            auto* t = reg.try_get<TransformComponent>(e);
            if (!t) return fail("nesnede Transform yok");
            t->position = readOptionalVector<3>(value, "position", t->position, context);
            t->rotation = readOptionalVector<3>(value, "rotation", t->rotation, context);
            t->scale = readOptionalVector<3>(value, "scale", t->scale, context);
            return true;
        }
        const ComponentInfo* info = ComponentRegistry::find(key);
        if (!info || info->fields.empty() || info->read || !info->find)
            return fail(key + " canlı düzenlenemez");
        if (!info->find(reg, e)) return fail("nesnede " + key + " yok");
        readFields(*info, scene, Entity(e, &scene), json{ { key, value } });
        return true;
    } catch (const std::exception& ex) {
        return fail(ex.what());
    }
}

bool SceneSerializer::isClipboardText(const std::string& text) {
    if (text.find("\"clipboard\"") == std::string::npos) return false;   // hızlı ön eleme
    try {
        const json j = json::parse(text);
        return j.is_object() && j.value("myengine", std::string()) == "clipboard" &&
               j.contains("entities") && j["entities"].is_array();
    } catch (...) {
        return false;
    }
}

std::vector<entt::entity> SceneSerializer::pasteEntities(Scene& scene, const std::string& text,
                                                         entt::entity parent) {
    std::vector<entt::entity> out;
    if (!isClipboardText(text)) return out;
    auto& reg = scene.getRegistry();
    const bool hasPrimary = scene.getPrimaryCamera() != entt::null;
    const json doc = json::parse(text);   // döngü geçici nesnenin içini gezmesin
    for (const json& ej : doc["entities"]) {
        if (!ej.is_object()) continue;
        const entt::entity h = addEntityTransactional(scene, ej, "pasteEntities");
        if (h == entt::null) continue;
        if (parent != entt::null && reg.valid(parent)) Hierarchy::setParent(reg, h, parent, /*keepWorld=*/true);
        Hierarchy::makeNameUnique(reg, h);
        if (auto* cam = reg.try_get<CameraComponent>(h); cam && hasPrimary) cam->primary = false;
        out.push_back(h);
    }
    return out;
}

namespace {
// Kaynak yolları proje köküne (çalışma dizinine) göreli saklanır: proje
// başka bir makineye taşınınca da çözülür.
std::string projectRelative(const std::string& path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const std::string cwd = fs::current_path(ec).generic_string();
    // spawn aynı yolu sık çevirir; weakly_canonical her seferinde diske sorar.
    static std::unordered_map<std::string, std::string> cache;
    static std::string cacheCwd;
    if (cwd != cacheCwd) { cache.clear(); cacheCwd = cwd; }
    if (const auto it = cache.find(path); it != cache.end()) return it->second;

    std::string result = path;
    const fs::path absolute = fs::weakly_canonical(path, ec);
    const fs::path root = fs::weakly_canonical(fs::path(cwd), ec);
    if (!ec && !absolute.empty() && !root.empty()) {
        const fs::path rel = absolute.lexically_relative(root);
        if (!rel.empty() && !rel.is_absolute() && *rel.begin() != "..") result = rel.generic_string();
    }
    if (cache.size() > 1024) cache.clear();
    cache.emplace(path, result);
    return result;
}

} // namespace

bool SceneSerializer::saveEntityAsPrefab(Scene& scene, entt::entity e,
                                         const std::string& path) {
    auto& reg = scene.getRegistry();
    if (!reg.valid(e)) return false;
    if (reg.all_of<PrefabPartComponent>(e)) {
        LOG_ERROR("Bir prefab örneğinin parçası ayrıca prefab yapılamaz; önce bağlantıyı koparın.");
        return false;
    }

    json root;
    try { root = entityToJson(reg, e); sanitizeNumbers(root); }
    catch (const std::exception& ex) {
        LOG_ERROR("saveEntityAsPrefab: " << ex.what());
        return false;
    }
    // Kök prefab'ın orijininde durur; örnekler kendi konumlarına yerleşir.
    if (root.contains("Transform")) root["Transform"]["position"] = json::array({ 0.f, 0.f, 0.f });

    std::string name = std::filesystem::path(path).stem().string();
    if (name.size() > 7 && name.compare(name.size() - 7, 7, ".prefab") == 0) name.resize(name.size() - 7);
    json out;
    out["name"] = name;
    out["prefab"] = true;
    out["entities"] = json::array({ root });
    if (!writeJsonAtomically(out, path, "prefab")) return false;

    // Nesne artık bu prefab'ın örneği: alt ağacı dosyadan gelir.
    markInstance(reg, e, projectRelative(path));
    LOG_INFO("Prefab kaydedildi: " << path);
    return true;
}

entt::entity SceneSerializer::instantiatePrefab(Scene& scene, const std::string& path, bool announce) {
    // Geçici sahnede doğrulama yapılmaz: instantiateSource hatada kendi
    // eklediklerini geri alır ve yer tutucu kurar. Prefab bir kez kurulur.
    entt::entity entity = entt::null;
    try {
        entity = instantiateSource(scene, projectRelative(path), "Entity").getHandle();
    }
    catch (const std::exception& ex) {
        LOG_ERROR("Prefab: " << ex.what());
        return entt::null;
    }
    auto& reg = scene.getRegistry();
    if (const auto* inst = reg.try_get<PrefabInstanceComponent>(entity); inst && inst->missing) {
        scene.destroyEntity(Entity{ entity, &scene });
        LOG_ERROR("Prefab açılamadı: " << path);
        return entt::null;
    }
    if (announce) LOG_INFO("Prefab örneği oluşturuldu: " << path);
    return entity;
}

bool SceneSerializer::unpackPrefab(Scene& scene, entt::entity instanceRoot) {
    auto& reg = scene.getRegistry();
    if (!reg.valid(instanceRoot) || !reg.all_of<PrefabInstanceComponent>(instanceRoot))
        return false;
    std::vector<entt::entity> subtree;
    Hierarchy::collectSubtree(reg, instanceRoot, subtree);
    for (std::size_t i = 1; i < subtree.size(); ++i) {
        const auto* part = reg.try_get<PrefabPartComponent>(subtree[i]);
        if (part && part->instanceRoot == instanceRoot) reg.remove<PrefabPartComponent>(subtree[i]);
    }
    reg.remove<PrefabInstanceComponent>(instanceRoot);
    return true;
}

entt::entity SceneSerializer::outermostInstance(const entt::registry& reg, entt::entity e) {
    for (int guard = 0; guard < 64 && reg.valid(e); ++guard) {
        const auto* part = reg.try_get<PrefabPartComponent>(e);
        if (!part || !reg.valid(part->instanceRoot)) return e;
        e = part->instanceRoot;
    }
    return e;
}

namespace {
bool isImagePath(const std::string& s) {
    const auto dot = s.find_last_of('.');
    if (dot == std::string::npos || s.size() - dot > 5) return false;
    std::string ext = s.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".tga" || ext == ".gif";
}

// JSON'daki görsel yolları; "Prefab": {"source": ...} kaynakları da okunup taranır.
void scanImages(const json& root, std::unordered_set<std::string>& out, std::unordered_set<std::string>& prefabs) {
    std::vector<const json*> stack{ &root };
    while (!stack.empty()) {
        const json* node = stack.back();
        stack.pop_back();
        if (node->is_string()) {
            const std::string& s = node->get_ref<const std::string&>();
            if (isImagePath(s)) out.insert(s);
        } else if (node->is_object()) {
            if (const auto p = node->find("Prefab"); p != node->end() && p->is_object()) {
                const std::string source = p->value("source", std::string());
                if (!source.empty() && prefabs.insert(source).second)
                    if (const json* doc = prefabSource(source, /*checkStamp=*/false)) stack.push_back(doc);
            }
            for (auto it = node->begin(); it != node->end(); ++it) stack.push_back(&*it);
        } else if (node->is_array()) {
            for (const json& v : *node) stack.push_back(&v);
        }
    }
}
} // namespace

std::vector<std::string> SceneSerializer::referencedImages(const std::string& scenePath) {
    std::string text;
    if (!VirtualFS::readFile(scenePath, text)) return {};
    std::unordered_set<std::string> images, prefabs;
    try { scanImages(json::parse(text), images, prefabs); }
    catch (const std::exception&) { return {}; }   // bozuk sahne: yükleme normal yoldan hata verir
    return { images.begin(), images.end() };
}

void SceneSerializer::collectImages(Scene& scene, std::unordered_set<std::string>& out) {
    std::unordered_set<std::string> prefabs;
    try { scanImages(sceneToJson(scene), out, prefabs); }
    catch (const std::exception& ex) { LOG_WARN("Sahnenin görselleri toplanamadı: " << ex.what()); }
}

std::vector<std::string> SceneSerializer::prefabOverrides(Scene& scene, entt::entity instanceRoot) {
    auto& reg = scene.getRegistry();
    const auto* inst = reg.valid(instanceRoot) ? reg.try_get<PrefabInstanceComponent>(instanceRoot) : nullptr;
    if (!inst || inst->missing) return {};
    const json* base = prefabRootBase(inst->source);
    if (!base) return {};
    json prefab = json::object();
    writeOverrides(*base, componentsJson(reg, instanceRoot), prefab);
    std::vector<std::string> keys;
    for (const char* group : { "overrides", "removed" }) {
        const auto it = prefab.find(group);
        if (it == prefab.end()) continue;
        if (it->is_object())
            for (auto k = it->begin(); k != it->end(); ++k) keys.push_back(k.key());
        else
            for (const json& k : *it) keys.push_back(k.get<std::string>());
    }
    std::sort(keys.begin(), keys.end());
    return keys;
}

bool SceneSerializer::revertPrefabOverride(Scene& scene, entt::entity instanceRoot,
                                           const std::string& componentKey) {
    auto& reg = scene.getRegistry();
    const auto* inst = reg.valid(instanceRoot) ? reg.try_get<PrefabInstanceComponent>(instanceRoot) : nullptr;
    if (!inst || inst->missing) return false;
    const json* base = prefabRootBase(inst->source);
    if (!base) return false;
    const json current = componentsJson(reg, instanceRoot);
    const Entity e{ instanceRoot, &scene };
    try {
        for (const ComponentInfo& info : ComponentRegistry::all()) {
            if (!componentKey.empty() && info.key != componentKey) continue;
            const auto b = base->find(info.key);
            if (b == base->end()) {
                if (current.contains(info.key) && info.remove) info.remove(reg, instanceRoot);
            } else if (!current.contains(info.key) || current.at(info.key) != *b) {
                rebuildComponent(info, scene, e, *b);
            }
        }
    }
    catch (const std::exception& ex) {
        LOG_ERROR("Prefab'a döndürülemedi: " << ex.what());
        return false;
    }
    return true;
}
