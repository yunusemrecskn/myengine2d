#include "Gameplay/ScriptRegistry.h"
#include "Runtime/DefaultSystems.h"
#include "Scene/Scene.h"
#include "Scene/SceneSerializer.h"
#include "Runtime/SceneManager.h"
#include "Runtime/RuntimeScene.h"
#include "Scene/GameData.h"
#include "Scene/ProjectSettings.h"
#include "Editor/Panels/AssetPanel.h"
#include "Editor/Content/AssetTypes.h"
#include "Editor/Tools/CodeCompletion.h"
#include "Editor/App/EditorHistory.h"
#include "Editor/App/EditorActions.h"
#include "Scene/Autotile.h"
#include "Editor/Viewport/Picking.h"
#include "Editor/App/Selection.h"
#include "Editor/Tools/TextSearch.h"
#include "Editor/Tools/AssetRefactor.h"
#include "Editor/Viewport/Snapping.h"
#include "Editor/Play/DebugClient.h"
#include "Editor/Content/ShaderGallery.h"
#include "Renderer/ShaderCompiler.h"
#include "Editor/Panels/ThemeEditorPanel.h"
#include "Editor/UI/EditorTheme.h"
#include "Runtime/DebugServer.h"
#include "Runtime/GameSession.h"
#include "Core/Localization.h"
#include "Editor/Content/EntityTemplates.h"
#include "Editor/Panels/ProjectManager.h"
#include "Editor/Project/ProjectTrust.h"
#include "Editor/Content/SpriteSheet.h"
#include "Editor/Tools/UpdateChecker.h"
#include "Audio/AudioEngine.h"
#include "Systems/AudioSources.h"
#include "Core/FileUtil.h"
#include "Platform/InputMap.h"
#include "Platform/PlatformPaths.h"
#include "Core/Random.h"
#include "Core/VirtualFS.h"
#include "Physics/PhysicsQuery.h"
#include "Physics/PhysicsWorld.h"
#include "RHI/RHITypes.h"
#include "Scene/Hierarchy.h"
#include "Scene/PathMath.h"
#include "Systems/Persist.h"
#include "Systems/AnimationTree.h"
#include "Scene/Settings.h"
#include "Scene/PlayerInput.h"
#include "Assets/AssetMeta.h"
#include "Assets/AssetManager.h"
#include "Scene/GameData.h"
#include "Core/FileUtil.h"
#include "SceneRender/TilemapRenderer.h"
#include "SceneRender/Parallax.h"
#include "nlohmann/json.hpp"
#include "Scene/Components/Components.h"
#include "Gameplay/Script.h"
#include "Core/Signal.h"
#include "Systems/ParticleSystem.h"
#include "Systems/UISystem.h"
#include "Systems/UITheme.h"
#include "Systems/Navigation.h"
#include "Renderer/Lighting2D.h"
#include "Core/ScreenFit.h"

#include <chrono>
#include <thread>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {

int passes = 0;
int failures = 0;

#define CHECK(condition, label) do {                                      \
    if (condition) {                                                      \
        ++passes; std::printf("  [PASS] %s\n", label);                   \
    } else {                                                             \
        ++failures; std::printf("  [FAIL] %s (line %d)\n", label, __LINE__); \
    }                                                                    \
} while (false)

// ── C1.1: etkin / görünür / işleme modu ────────────────────────────────
struct CountingScript final : Script {
    int updates = 0, enables = 0, disables = 0;
    void onUpdate(float) override { ++updates; }
    void onEnable() override { ++enables; }
    void onDisable() override { ++disables; }
};

// ── C1.2: yaşam döngüsü kancaları ──────────────────────────────────────
std::vector<std::string> g_lifecycle;
struct LifecycleScript final : Script {
    std::string tag;
    float pushX = 0.f;
    void onCreate() override { g_lifecycle.push_back(tag + ".create"); }
    void onReady() override { g_lifecycle.push_back(tag + ".ready"); }
    void onUpdate(float) override { g_lifecycle.push_back(tag + ".update"); }
    void onLateUpdate(float) override { g_lifecycle.push_back(tag + ".late"); }
    void onFixedUpdate(float) override {
        g_lifecycle.push_back(tag + ".fixed");
        if (pushX != 0.f) applyForce({ pushX, 0.f });
    }
};

// ── C0-4: başka nesnenin script'i ───────────────────────────────────────
struct DoorScript final : Script {
    bool created = false;
    int opened = 0;
    void onCreate() override { created = true; }
    void open() { ++opened; }
};
struct PlateScript final : Script {
    bool doorWasReady = false, wrongTypeIsNull = false, missingIsNull = false;
    void onCreate() override {
        if (auto* door = scriptOf<DoorScript>("Kapi")) {
            doorWasReady = door->created;   // henüz başlamamıştı: burada başlatıldı
            door->open();
        }
        wrongTypeIsNull = scriptOf<PlateScript>("Kapi") == nullptr;
        missingIsNull = scriptOf<DoorScript>("Yok") == nullptr && scriptOf<DoorScript>(Entity{}) == nullptr;
    }
};

// ── A2: script yaşam döngüsü ve olaylar ─────────────────────────────────
int g_triggerHits = 0;
struct TriggerWatcher final : Script {
    void onCreate() override { onCollision([](Entity) { ++g_triggerHits; }); }
};
int g_bulletHits = 0;
struct BulletWatcher final : Script {
    void onCreate() override { onCollision([](Entity) { ++g_bulletHits; }); }
};
int g_throwCreates = 0;
struct ThrowingScript final : Script {
    void onCreate() override {
        ++g_throwCreates;
        throw std::runtime_error("bozuk script");
    }
};
glm::vec2 g_lastWords{ -1.f, -1.f };
struct LastWords final : Script {
    void onDestroy() override {
        // onDestroy'da nesnenin bileşenleri hâlâ yerinde olmalı.
        g_lastWords = has<TransformComponent>() ? position() : glm::vec2{ -2.f, -2.f };
    }
};
struct ReloadOnDestroy final : Script {
    void onDestroy() override {
        reloadScene(0.f);
        reloadScene(0.4f);
        pushScene("yok.json");
    }
};

struct LifecycleA final : NativeScriptComponent::ScriptBase {
    static int creates;
    static int updates;
    static int destroys;
    static int destructors;
    void onCreate() override { ++creates; }
    void onUpdate(float) override { ++updates; }
    void onDestroy() override { ++destroys; }
    ~LifecycleA() override { ++destructors; }
};
int LifecycleA::creates = 0;
int LifecycleA::updates = 0;
int LifecycleA::destroys = 0;
int LifecycleA::destructors = 0;

struct LifecycleB final : NativeScriptComponent::ScriptBase {
    static int creates;
    static int destroys;
    static int destructors;
    void onCreate() override { ++creates; }
    void onDestroy() override { ++destroys; }
    ~LifecycleB() override { ++destructors; }
};
int LifecycleB::creates = 0;
int LifecycleB::destroys = 0;
int LifecycleB::destructors = 0;

struct LateScript final : NativeScriptComponent::ScriptBase {
    static int creates;
    void onCreate() override { ++creates; }
};
int LateScript::creates = 0;

// Hot reload testi: "modülden" kaydolan script.
struct ModScript final : NativeScriptComponent::ScriptBase {
    static int destroyed;
    ~ModScript() override { ++destroyed; }
};
int ModScript::destroyed = 0;

// onDestroy'da sahne değiştirmek isteyen script (SceneManager kuyruğu).
struct SceneSwitchOnDestroy final : NativeScriptComponent::ScriptBase {
    void onDestroy() override { SceneManager::loadScene("tarama_olmayan_sahne.json"); }
};

std::size_t entityCount(Scene& scene) {
    return scene.getRegistry().storage<entt::entity>().free_list();
}

} // namespace

int main() {
    Runtime::useDefaultSystems();   // sahneler uygulamadaki sistem sırasıyla çalışır
    // Tamponsuz çıktı: bir test takılırsa CI günlüğünde son satır görünsün.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::puts("=== Scene correctness tests ===");
    ScriptRegistry::registerScript<LifecycleA>("CorrectnessLifecycleA");
    ScriptRegistry::registerScript<LifecycleB>("CorrectnessLifecycleB");

    std::puts("\n[1] NativeScript lifecycle");
    {
        Scene scene("Lifecycle");
        Entity entity = scene.createEntity("Scripted");
        CHECK(ScriptRegistry::bindTo(scene.getRegistry(), entity.getHandle(),
                                     "CorrectnessLifecycleA"),
              "registered script binds");
        scene.onUpdate(1.f / 60.f);
        CHECK(LifecycleA::creates == 1 && LifecycleA::updates == 1,
              "onCreate runs once before update");

        CHECK(ScriptRegistry::bindTo(scene.getRegistry(), entity.getHandle(),
                                     "CorrectnessLifecycleB"),
              "rebind succeeds");
        CHECK(LifecycleA::destroys == 1 && LifecycleA::destructors == 1,
              "rebind destroys previous instance exactly once");
        scene.onUpdate(1.f / 60.f);
        CHECK(LifecycleB::creates == 1, "replacement instance is created");

        scene.getRegistry().remove<NativeScriptComponent>(entity.getHandle());
        CHECK(LifecycleB::destroys == 1 && LifecycleB::destructors == 1,
              "direct component removal performs lifecycle cleanup");

        Entity second = scene.createEntity("DestroyedEntity");
        ScriptRegistry::bindTo(scene.getRegistry(), second.getHandle(),
                               "CorrectnessLifecycleA");
        scene.onUpdate(1.f / 60.f);
        scene.destroyEntity(second);
        CHECK(LifecycleA::destroys == 2 && LifecycleA::destructors == 2,
              "entity destruction performs lifecycle cleanup");

        Entity third = scene.createEntity("SceneOwned");
        ScriptRegistry::bindTo(scene.getRegistry(), third.getHandle(),
                               "CorrectnessLifecycleA");
        scene.onUpdate(1.f / 60.f);
    }
    CHECK(LifecycleA::destroys == 3 && LifecycleA::destructors == 3,
          "scene destruction performs lifecycle cleanup once");

    std::puts("\n[2] Missing scripts survive round-trip and resolve late");
    {
        const std::string input = R"({
          "name":"MissingScript",
          "entities":[{"Tag":{"name":"Actor"},
                       "Script":{"name":"CorrectnessLateScript"}}]
        })";
        Scene scene("Before");
        CHECK(SceneSerializer::deserializeFromString(scene, input),
              "unknown script scene loads");
        const auto actor = scene.findByTag("Actor");
        auto& script = scene.getRegistry().get<NativeScriptComponent>(actor);
        CHECK(script.scriptName == "CorrectnessLateScript" && !script.instantiate,
              "unknown script name is retained without a factory");

        std::string saved;
        CHECK(SceneSerializer::serializeToString(scene, saved)
              && saved.find("CorrectnessLateScript") != std::string::npos,
              "unknown script name survives save");

        ScriptRegistry::registerScript<LateScript>("CorrectnessLateScript");
        scene.onUpdate(1.f / 60.f);
        CHECK(script.instance != nullptr && LateScript::creates == 1,
              "late registration resolves and creates the pending script");
    }

    std::puts("\n[3] AudioSource and particle options round-trip");
    {
        Scene source("Components");
        Entity entity = source.createEntity("FX");
        auto& audio = entity.addComponent<AudioSourceComponent>();
        audio.filePath = "audio/test.wav";
        audio.volume = 0.35f;
        audio.loop = true;
        audio.playOnStart = true;
        auto& emitter = entity.addComponent<ParticleEmitterComponent>();
        emitter.autoDestroy = true;
        emitter.preview = false;

        std::string snapshot;
        Scene restored("Restored");
        CHECK(SceneSerializer::serializeToString(source, snapshot)
              && SceneSerializer::deserializeFromString(restored, snapshot),
              "component snapshot round-trip succeeds");
        const auto restoredEntity = restored.findByTag("FX");
        const auto& restoredAudio = restored.getRegistry()
            .get<AudioSourceComponent>(restoredEntity);
        const auto& restoredEmitter = restored.getRegistry()
            .get<ParticleEmitterComponent>(restoredEntity);
        CHECK(restoredAudio.filePath == "audio/test.wav"
              && std::fabs(restoredAudio.volume - 0.35f) < 0.0001f
              && restoredAudio.loop && restoredAudio.playOnStart,
              "AudioSource serialized fields are restored");
        CHECK(restoredEmitter.autoDestroy && !restoredEmitter.preview,
              "ParticleEmitter autoDestroy is restored");
    }

    std::puts("\n[4] Invalid JSON is transactional");
    {
        Scene scene("OriginalName");
        scene.createEntity("Existing");
        const auto countBefore = entityCount(scene);
        const std::string malformed = R"({
          "name":"MustNotCommit",
          "entities":[
            {"Tag":{"name":"WouldHaveBeenAdded"}},
            {"Tag":{"name":"Bad"},
             "Transform":{"position":[1,2],"rotation":[0,0,0],"scale":[1,1,1]}}
          ]
        })";
        CHECK(!SceneSerializer::deserializeFromString(scene, malformed),
              "wrong vector length is rejected");
        CHECK(entityCount(scene) == countBefore
              && scene.findByTag("WouldHaveBeenAdded") == entt::null,
              "failed load adds no entities");
        CHECK(scene.getName() == "OriginalName", "failed load preserves scene name");

        CHECK(!SceneSerializer::deserializeFromString(
                  scene, R"({"entities":[{"Sprite":{"flipX":"yes"}}]})"),
              "wrong scalar type is rejected");
        CHECK(entityCount(scene) == countBefore,
              "type error leaves the live scene untouched");
    }

    std::puts("\n[5] Atomic scene save");
    {
        namespace fs = std::filesystem;
        const fs::path path = fs::temp_directory_path()
                            / "myengine_scene_correctness.json";
        Scene scene("Atomic");
        scene.createEntity("Saved");
        CHECK(SceneSerializer::serialize(scene, path.string()),
              "scene saves through temporary file");
        std::string contents;
        {   // Windows açık dosyanın silinmesine izin vermez: önce kapat.
            std::ifstream file(path);
            contents.assign(std::istreambuf_iterator<char>(file),
                            std::istreambuf_iterator<char>());
        }
        CHECK(contents.find("\"Saved\"") != std::string::npos,
              "atomic save produced the destination file");
        std::error_code removeEc;
        fs::remove(path, removeEc);
    }

    std::puts("\n[6] Scene settings and screen-space text");
    {
        Scene scene("Settings");
        scene.settings().gravity = { 12.f, -345.f };
        scene.settings().music = "theme.wav";
        scene.settings().musicVolume = 0.25f;
        Entity hud = scene.createEntity("Hud");
        auto& text = hud.addComponent<TextComponent>();
        text.text = "Score";
        text.screenSpace = true;
        text.anchor = { 1.f, 1.f };

        std::string json;
        CHECK(SceneSerializer::serializeToString(scene, json), "scene with settings serializes");
        Scene restored("Restored");
        CHECK(SceneSerializer::deserializeFromString(restored, json), "scene with settings loads");
        CHECK(restored.settings() == scene.settings(), "gravity, music and volume round-trip");
        const entt::entity e = restored.findByTag("Hud");
        const auto* t = e != entt::null ? restored.getRegistry().try_get<TextComponent>(e) : nullptr;
        CHECK(t && t->screenSpace && t->anchor == glm::vec2(1.f, 1.f),
              "screen-space text and anchor round-trip");

        Scene legacy("Legacy");
        CHECK(SceneSerializer::deserializeFromString(legacy, R"({"name":"Old","entities":[]})") &&
              legacy.settings() == SceneSettings{},
              "scene file without settings uses defaults");
        Scene broken("Broken");
        CHECK(!SceneSerializer::deserializeFromString(
                  broken, R"({"entities":[],"settings":{"gravity":"down"}})"),
              "malformed settings are rejected");
    }

    std::puts("\n[7] GameData");
    {
        GameData::clear();
        CHECK(GameData::getInt("coins", 7) == 7, "missing key returns fallback");
        GameData::setInt("coins", 2);
        CHECK(GameData::addInt("coins", 3) == 5 && GameData::getInt("coins") == 5,
              "addInt accumulates and returns the new value");
        GameData::setBool("won", true);
        GameData::setString("level", "castle");
        CHECK(GameData::getBool("won") && GameData::getString("level") == "castle",
              "bool and string values persist");
        CHECK(GameData::getString("coins", "x") == "x", "type mismatch returns fallback");
        GameData::clear();
        CHECK(!GameData::has("won"), "clear empties the store");
    }

    std::puts("\n[8] File-based scene transitions");
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "myengine_scene_transitions";
        fs::remove_all(dir);
        fs::create_directories(dir);
        auto makeScene = [&](const char* name) {
            Scene scene(name);
            scene.createEntity(name);
            SceneSerializer::serialize(scene, (dir / (std::string(name) + ".json")).string());
            return (dir / (std::string(name) + ".json")).string();
        };
        const std::string first = makeScene("first");
        const std::string second = makeScene("second");
        auto currentName = [] {
            Scene* s = SceneManager::getCurrent();
            return s ? s->getName() : std::string("<none>");
        };

        SceneManager::clear();
        SceneManager::processPending();
        SceneManager::loadScene(first);
        SceneManager::processPending();
        CHECK(currentName() == "first", "loadScene opens the scene file");
        CHECK(SceneManager::currentScenePath() == first, "current scene path is tracked");
        CHECK(SceneManager::getCurrent() && SceneManager::getCurrent()->hasPhysics(),
              "runtime scene starts with physics");

        SceneManager::pushSceneFile(second);
        SceneManager::processPending();
        CHECK(SceneManager::getStackSize() == 2 && currentName() == "second",
              "pushSceneFile opens a scene on top");
        SceneManager::pop();
        SceneManager::processPending();
        CHECK(SceneManager::getStackSize() == 1 && currentName() == "first",
              "pop returns to the scene below");

        SceneManager::loadScene((dir / "missing.json").string());
        SceneManager::processPending();
        CHECK(currentName() == "first", "a missing scene file keeps the current scene");

        SceneManager::loadScene(second, 0.2f);
        SceneManager::update(0.05f);
        SceneManager::processPending();
        const float midFade = SceneManager::transitionAlpha();
        CHECK(midFade > 0.f && midFade < 1.f && currentName() == "first",
              "fade darkens the screen before switching");
        SceneManager::update(0.06f);
        SceneManager::processPending();
        CHECK(currentName() == "second" && SceneManager::transitionAlpha() > 0.99f,
              "scene switches while the screen is fully dark");
        SceneManager::update(0.2f);
        CHECK(!SceneManager::isTransitioning() && SceneManager::transitionAlpha() == 0.f,
              "fade-in finishes");

        SceneManager::loadScene(first, 0.2f);
        SceneManager::update(0.05f);
        SceneManager::clear();
        SceneManager::processPending();
        SceneManager::update(0.3f);
        SceneManager::processPending();
        CHECK(SceneManager::getStackSize() == 0 && !SceneManager::isTransitioning(),
              "clear cancels a running transition");

        SceneManager::loadScene(first);
        SceneManager::processPending();
        SceneManager::getCurrent()->createEntity("Extra");
        SceneManager::reloadScene();
        SceneManager::processPending();
        CHECK(entityCount(*SceneManager::getCurrent()) == 1,
              "reloadScene restores the scene from its file");

        SceneManager::clear();
        SceneManager::processPending();
        fs::remove_all(dir);
    }

    std::puts("\n[9] Project settings");
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "myengine_project_settings";
        fs::remove_all(dir);
        fs::create_directories(dir / "levels");
        auto writeFile = [&](const fs::path& rel, const char* text) {
            std::ofstream(dir / rel) << text;
        };
        writeFile("b.json", R"({"entities":[]})");
        writeFile("levels/a.json", R"({"name":"a","entities":[]})");
        writeFile("hero.prefab.json", R"({"entities":[]})");
        writeFile("config.json", R"({"volume":1})");
        writeFile("broken.json", "{ not json");

        const std::string root = dir.string();
        CHECK(ProjectSettings::startScene(root).empty(), "no project.json means no start scene");
        const auto scenes = ProjectSettings::findSceneFiles(root);
        CHECK(scenes.size() == 2 && scenes[0] == "b.json" && scenes[1] == "levels/a.json",
              "scene discovery skips prefabs, non-scenes and broken files");
        CHECK(ProjectSettings::resolveStartScene(root) == "b.json",
              "without a start scene the first scene is used");
        CHECK(ProjectSettings::setStartScene((dir / "levels" / "a.json").string(), root) &&
              ProjectSettings::startScene(root) == "levels/a.json",
              "start scene is stored relative to the project");
        CHECK(ProjectSettings::resolveStartScene(root) == "levels/a.json",
              "configured start scene wins");
        CHECK(ProjectSettings::findSceneFiles(root).size() == 2,
              "project.json itself is not listed as a scene");
        fs::remove_all(dir);
    }

    std::puts("\n[10] Scene and object templates");
    {
        namespace fs = std::filesystem;
        using EntityTemplates::SceneKind;
        const fs::path dir = fs::temp_directory_path() / "myengine_scene_templates";
        fs::remove_all(dir);
        fs::create_directories(dir);
        bool allHaveCamera = true, allRoundTrip = true;
        for (int k = 0; k < static_cast<int>(SceneKind::COUNT); ++k) {
            Scene built("Template");
            EntityTemplates::buildScene(built, static_cast<SceneKind>(k));
            const std::string file = (dir / ("t" + std::to_string(k) + ".json")).string();
            Scene loaded("Loaded");
            const bool ok = SceneSerializer::serialize(built, file) &&
                            SceneSerializer::deserialize(loaded, file);
            allRoundTrip &= ok &&
                loaded.getRegistry().view<TagComponent>().size() ==
                built.getRegistry().view<TagComponent>().size();
            allHaveCamera &= ok && loaded.getPrimaryCamera() != entt::null;
        }
        CHECK(allRoundTrip, "every scene template saves and loads with the same entities");
        CHECK(allHaveCamera, "every scene template has a primary camera");

        Scene platformer("Platformer");
        EntityTemplates::buildScene(platformer, SceneKind::Platformer);
        CHECK(platformer.settings().gravity.y < 0.f, "platformer template has downward gravity");
        Scene topDown("TopDown");
        EntityTemplates::buildScene(topDown, SceneKind::TopDown);
        CHECK(topDown.settings().gravity.x == 0.f && topDown.settings().gravity.y == 0.f,
              "top-down template has no gravity");

        Scene objects("Objects");
        const entt::entity box = EntityTemplates::create(
            objects, EntityTemplates::Kind::PhysicsBox, { 32.f, -16.f });
        const auto& reg = objects.getRegistry();
        CHECK((reg.valid(box) && reg.all_of<SpriteComponent, RigidBodyComponent,
                                            BoxColliderComponent>(box)),
              "physics box template has sprite, body and collider");
        CHECK(reg.get<TransformComponent>(box).position.x == 32.f &&
              reg.get<TransformComponent>(box).position.y == -16.f,
              "object template is placed at the requested point");
        const entt::entity trigger = EntityTemplates::create(
            objects, EntityTemplates::Kind::Trigger, { 0.f, 0.f });
        CHECK(reg.get<BoxColliderComponent>(trigger).isSensor &&
              !reg.all_of<SpriteComponent>(trigger),
              "trigger template is an invisible sensor");
        const entt::entity cam = EntityTemplates::create(
            objects, EntityTemplates::Kind::Camera, { 0.f, 0.f });
        const entt::entity cam2 = EntityTemplates::create(
            objects, EntityTemplates::Kind::Camera, { 0.f, 0.f });
        CHECK(reg.get<CameraComponent>(cam).primary && !reg.get<CameraComponent>(cam2).primary,
              "only the first camera template becomes primary");
        fs::remove_all(dir);
    }

    std::puts("\n[11] Scene tree (parent/child transforms)");
    {
        auto near = [](glm::vec2 a, glm::vec2 b) { return glm::length(a - b) < 1e-3f; };
        Scene scene("Tree");
        auto& reg = scene.getRegistry();
        Entity player = scene.createEntity("Player");
        player.getComponent<TransformComponent>().position = { 100.f, 50.f, 0.f };
        Entity gun = scene.createChild(player.getHandle(), "Gun");
        gun.getComponent<TransformComponent>().position = { 20.f, 0.f, 0.f };

        CHECK(near(Hierarchy::world(reg, gun.getHandle()).position, { 120.f, 50.f }),
              "child world position = parent + local");
        auto& pt = player.getComponent<TransformComponent>();
        pt.rotation.z = 90.f;
        pt.scale = { 2.f, 2.f, 1.f };
        CHECK(near(Hierarchy::world(reg, gun.getHandle()).position, { 100.f, 90.f }),
              "parent rotation and scale move the child");
        CHECK(std::abs(Hierarchy::world(reg, gun.getHandle()).rotationDegrees() - 90.f) < 1e-3f,
              "child inherits parent rotation");

        // Ebeveyn değişince dünyada yerinde kalır (editörde sürükle-bırak).
        Entity box = scene.createEntity("Box");
        box.getComponent<TransformComponent>().position = { -30.f, 10.f, 0.f };
        const glm::vec2 before = Hierarchy::world(reg, box.getHandle()).position;
        CHECK(Hierarchy::setParent(reg, box.getHandle(), gun.getHandle()),
              "reparent succeeds");
        CHECK(near(Hierarchy::world(reg, box.getHandle()).position, before),
              "reparent keeps the world position");
        CHECK(!Hierarchy::setParent(reg, player.getHandle(), box.getHandle()),
              "parenting to own descendant is rejected");
        CHECK(!Hierarchy::setParent(reg, player.getHandle(), player.getHandle()),
              "parenting to self is rejected");

        Hierarchy::setWorldPosition(reg, box.getHandle(), { 7.f, 8.f });
        CHECK(near(Hierarchy::world(reg, box.getHandle()).position, { 7.f, 8.f }),
              "setWorldPosition converts to local");

        // Kaydet → yükle: iç içe, sıra ve yerel dönüşüm korunur, bayt-kararlı.
        Entity second = scene.createChild(player.getHandle(), "Shield");
        std::string first, again;
        CHECK(SceneSerializer::serializeToString(scene, first), "tree serializes");
        Scene loaded("Loaded");
        CHECK(SceneSerializer::deserializeFromString(loaded, first), "tree deserializes");
        CHECK(SceneSerializer::serializeToString(loaded, again) && again == first,
              "tree round-trip is byte-stable");
        auto& lreg = loaded.getRegistry();
        const entt::entity lp = loaded.findByTag("Player");
        const auto& kids = Hierarchy::children(lreg, lp);
        CHECK(kids.size() == 2 && lreg.get<TagComponent>(kids[0]).name == "Gun" &&
              lreg.get<TagComponent>(kids[1]).name == "Shield",
              "children keep their order");
        CHECK(near(Hierarchy::world(lreg, loaded.findByTag("Box")).position, { 7.f, 8.f }),
              "grandchild world position survives save/load");
        CHECK(Hierarchy::roots(lreg).size() == 1, "only the root is top-level after load");

        // Çoğaltma alt ağacı kopyalar ve kardeş olarak yerleşir.
        const entt::entity gunCopy = SceneSerializer::duplicateEntity(scene, gun.getHandle());
        CHECK(gunCopy != entt::null && Hierarchy::parent(reg, gunCopy) == player.getHandle() &&
              Hierarchy::children(reg, gunCopy).size() == 1,
              "duplicate copies the subtree next to the source");
        CHECK(Hierarchy::children(reg, player.getHandle())[1] == gunCopy,
              "duplicate is placed right after the source");

        // Silme alt ağacı götürür; registry.destroy sarkık bağ bırakmaz.
        const auto count = entityCount(scene);
        scene.destroyEntity(gun);
        CHECK(entityCount(scene) == count - 2 && !reg.valid(box.getHandle()),
              "destroying a parent destroys its subtree");
        const auto& remaining = Hierarchy::children(reg, player.getHandle());
        CHECK(std::find(remaining.begin(), remaining.end(), gun.getHandle()) == remaining.end(),
              "destroyed child leaves the parent's list");
        const entt::entity orphan = Hierarchy::children(reg, gunCopy).at(0);
        reg.destroy(gunCopy);
        CHECK(reg.valid(orphan) && !Hierarchy::hasParent(reg, orphan),
              "raw registry destroy orphans children instead of dangling");
    }

    std::puts("\n[12] Prefab instances (nested scenes)");
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "myengine_prefabs";
        fs::remove_all(dir);
        fs::create_directories(dir);
        const std::string enemyPath = (dir / "enemy.prefab.json").string();

        // Bir dalı prefab olarak kaydet: nesne o prefab'ın örneğine döner.
        Scene level("Level");
        auto& reg = level.getRegistry();
        Entity enemy = level.createEntity("Enemy");
        enemy.getComponent<TransformComponent>().position = { 300.f, 40.f, 0.f };
        Entity gun = level.createChild(enemy.getHandle(), "Gun");
        gun.addComponent<SpriteComponent>().color = { 1.f, 0.f, 0.f, 1.f };
        CHECK(SceneSerializer::saveEntityAsPrefab(level, enemy.getHandle(), enemyPath),
              "branch saves as prefab");
        CHECK(reg.all_of<PrefabInstanceComponent>(enemy.getHandle()) &&
              reg.all_of<PrefabPartComponent>(gun.getHandle()),
              "saved branch becomes an instance of the prefab");

        // Sahneye yalnız referans + örneğe eklenen çocuk yazılır.
        Entity hat = level.createChild(enemy.getHandle(), "Hat");   // örneğe sonradan eklendi
        std::string text;
        SceneSerializer::serializeToString(level, text);
        CHECK(text.find("\"Prefab\"") != std::string::npos && text.find("\"Gun\"") == std::string::npos &&
              text.find("\"Hat\"") != std::string::npos,
              "scene stores the reference and only instance-added children");

        // Prefab değişince örnek de değişir.
        {
            Scene edit("Edit");
            CHECK(SceneSerializer::deserialize(edit, enemyPath), "prefab opens like a scene");
            Entity g = Entity{ edit.findByTag("Gun"), &edit };
            g.getComponent<SpriteComponent>().color = { 0.f, 1.f, 0.f, 1.f };
            edit.createChild(g.getHandle(), "Scope");
            CHECK(SceneSerializer::serialize(edit, enemyPath), "edited prefab saves");
        }
        Scene reloaded("Reloaded");
        CHECK(SceneSerializer::deserializeFromString(reloaded, text), "scene with instance loads");
        auto& rreg = reloaded.getRegistry();
        const entt::entity rEnemy = reloaded.findByTag("Enemy");
        const entt::entity rGun = reloaded.findByTag("Gun");
        CHECK(rGun != entt::null && rreg.get<SpriteComponent>(rGun).color.y == 1.f &&
              reloaded.findByTag("Scope") != entt::null,
              "instance picks up changes made to the prefab");
        CHECK(std::abs(rreg.get<TransformComponent>(rEnemy).position.x - 300.f) < 1e-3f,
              "instance keeps its own placement");
        const entt::entity rHat = reloaded.findByTag("Hat");
        CHECK(rHat != entt::null && Hierarchy::parent(rreg, rHat) == rEnemy &&
              !rreg.all_of<PrefabPartComponent>(rHat),
              "instance-added child survives and is not a prefab part");
        CHECK(SceneSerializer::outermostInstance(rreg, reloaded.findByTag("Scope")) == rEnemy,
              "a part resolves to its instance root");

        // Bağlı örnek kurma ve kayıp kaynak.
        const entt::entity second = SceneSerializer::instantiatePrefab(reloaded, enemyPath);
        CHECK(second != entt::null && rreg.all_of<PrefabInstanceComponent>(second) &&
              Hierarchy::children(rreg, second).size() == 1,
              "instantiatePrefab creates a linked instance");
        CHECK(SceneSerializer::instantiatePrefab(reloaded, (dir / "yok.prefab.json").string()) == entt::null,
              "instantiating a missing prefab fails cleanly");
        Scene broken("Broken");
        const std::string missingRef =
            R"({"entities":[{"Tag":{"name":"Ghost"},"Prefab":{"source":"yok/boyle.prefab.json"}}]})";
        std::string brokenOut;
        CHECK(SceneSerializer::deserializeFromString(broken, missingRef) &&
              SceneSerializer::serializeToString(broken, brokenOut) &&
              brokenOut.find("yok/boyle.prefab.json") != std::string::npos,
              "missing source keeps a placeholder and its reference");

        // Kendini içeren prefab sonsuz döngüye girmez.
        // generic_string: JSON'a yazılan Windows yolunda ters bölü kaçış ister.
        const std::string selfPath = (dir / "self.prefab.json").generic_string();
        std::ofstream(selfPath) << R"({"entities":[{"Tag":{"name":"Self"},"Children":[)"
                                << R"({"Tag":{"name":"Again"},"Prefab":{"source":")" << selfPath
                                << R"("}}]}]})";
        Scene cyc("Cycle");
        CHECK(SceneSerializer::instantiatePrefab(cyc, selfPath) != entt::null,
              "self-referencing prefab stops at the cycle");

        // Bağlantıyı koparma: alt ağaç sahneye yazılır; iç içe örnek örnek kalır.
        const std::string squadPath = (dir / "squad.prefab.json").string();
        {
            Scene squadScene("Squad");
            Entity squad = squadScene.createEntity("Squad");
            const entt::entity inner = SceneSerializer::instantiatePrefab(squadScene, enemyPath);
            Hierarchy::setParent(squadScene.getRegistry(), inner, squad.getHandle(), false);
            CHECK(SceneSerializer::saveEntityAsPrefab(squadScene, squad.getHandle(), squadPath),
                  "prefab containing another prefab saves");
        }
        Scene host("Host");
        const entt::entity squadInst = SceneSerializer::instantiatePrefab(host, squadPath);
        CHECK(squadInst != entt::null && host.findByTag("Gun") != entt::null,
              "nested prefab instantiates recursively");
        CHECK(SceneSerializer::unpackPrefab(host, squadInst), "unpack succeeds");
        std::string hostText;
        SceneSerializer::serializeToString(host, hostText);
        CHECK(hostText.find("\"Squad\"") != std::string::npos &&
              hostText.find("enemy.prefab.json") != std::string::npos &&
              hostText.find("\"Gun\"") == std::string::npos,
              "after unpack the inner instance is still a reference");
        fs::remove_all(dir);
        (void)hat;
    }

    std::puts("\n[13] Script hot reload bookkeeping");
    {
        ScriptRegistry::beginModule(77);
        ScriptRegistry::registerScript<ModScript>("HotModScript", false);
        ScriptRegistry::endModule();
        CHECK(ScriptRegistry::has("HotModScript") && ScriptRegistry::currentModule() == 0,
              "module registration is tagged and closed");

        Scene scene("HotReload");
        auto& reg = scene.getRegistry();
        Entity e = scene.createEntity("Scripted");
        ScriptRegistry::bindTo(reg, e.getHandle(), "HotModScript");
        scene.onUpdate(1.f / 60.f);
        CHECK(reg.get<NativeScriptComponent>(e.getHandle()).instance != nullptr,
              "module script instantiates");

        const int released = ScriptRegistry::releaseBindings(reg);
        const auto& ns = reg.get<NativeScriptComponent>(e.getHandle());
        CHECK(released == 1 && ns.instance == nullptr && !ns.instantiate && !ns.destroy &&
              ns.scriptName == "HotModScript" && ModScript::destroyed == 1,
              "release destroys instances and drops factories but keeps the name");

        ScriptRegistry::unregisterModule(77);
        CHECK(!ScriptRegistry::has("HotModScript") && ScriptRegistry::has("CorrectnessLifecycleA"),
              "unregistering a module keeps static registrations");

        // Yeni modül aynı adı kaydedince sahne script'i kendiliğinden bağlar.
        ScriptRegistry::beginModule(78);
        ScriptRegistry::registerScript<ModScript>("HotModScript", false);
        ScriptRegistry::endModule();
        scene.onUpdate(1.f / 60.f);
        CHECK(reg.get<NativeScriptComponent>(e.getHandle()).instance != nullptr,
              "scene rebinds the script by name after reload");
        ScriptRegistry::releaseBindings(reg);
        ScriptRegistry::unregisterModule(78);
    }

    std::puts("\n[14] Projects (templates, versions, migration, recent list)");
    {
        namespace fs = std::filesystem;
        CHECK(ProjectSettings::slug("Uzay Macerası") == "uzay-macerasi" &&
              ProjectSettings::slug("  Çılgın Şövalye!! 2 ") == "cilgin-sovalye-2" &&
              ProjectSettings::slug("İĞÜ") == "igu" && ProjectSettings::slug("") == "oyun",
              "slug transliterates Turkish letters and collapses separators");
        CHECK(ProjectSettings::compareVersions("3.13.0", "3.14.0") < 0 &&
              ProjectSettings::compareVersions("3.14", "3.14.0") == 0 &&
              ProjectSettings::compareVersions("10.0", "9.9.9") > 0 &&
              ProjectSettings::compareVersions("3.14.1-beta", "3.14.0") > 0,
              "versions compare numerically");
        CHECK(!ProjectTemplates::validateName("").empty() &&
              !ProjectTemplates::validateName("a/b").empty() &&
              !ProjectTemplates::validateName(".gizli").empty() &&
              ProjectTemplates::validateName("Uzay Macerası").empty(),
              "project names are validated");

        const fs::path templatesDir = fs::path(MYENGINE_TEST_SOURCE_DIR) / "templates";
        const auto templates = ProjectTemplates::list(templatesDir);
        CHECK(templates.size() >= 2 && templates[0].id == "sonfener" &&
              !templates[0].name.empty() && !templates[0].description.empty(),
              "templates are listed in order with names");

        const fs::path dir = fs::temp_directory_path() / "myengine_projects_test";
        fs::remove_all(dir);
        fs::path root;
        std::string error;
        const bool created = !templates.empty() &&
            ProjectTemplates::create(templates[0], dir, "Uzay Macerası", root, error);
        ProjectInfo info;
        const bool loaded = created && ProjectSettings::load(root.string(), info);
        CHECK(created && loaded && info.name == "Uzay Macerası" &&
              info.formatVersion == ProjectSettings::kFormatVersion &&
              info.engineVersion == ProjectSettings::engineVersion() &&
              info.game.bundleId == "com.myengine.uzay-macerasi" &&
              info.game.title == "Uzay Macerası" && info.startScene == "Menu.json",
              "new project from template gets its own identity and keeps the start scene");
        CHECK(created && fs::exists(root / "Scripts" / "PlayerScript.cpp") &&
              fs::exists(root / "Menu.json") && !fs::exists(root / "template.json"),
              "template content is copied without the template descriptor");
        fs::path again;
        CHECK(!ProjectTemplates::create(templates[0], dir, "Uzay Macerası", again, error) &&
              !error.empty(), "creating into a non-empty folder is refused");

        // Sürümsüz eski proje: yedeklenir, taşınır, bilinmeyen alan korunur.
        const fs::path legacy = dir / "eski";
        fs::create_directories(legacy);
        std::ofstream(legacy / "project.json") << R"({"startScene":"a.json","ozel":5})";
        std::string message;
        const auto first = ProjectSettings::prepareForOpen(legacy.string(), message);
        ProjectInfo migrated;
        ProjectSettings::load(legacy.string(), migrated);
        std::string text;
        FileUtil::readFile(legacy / "project.json", text);
        bool backedUp = false;
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(legacy / ".myengine" / "yedek", ec))
            backedUp |= e.path().filename().string().rfind("project-v0-", 0) == 0;
        CHECK(first == ProjectSettings::OpenResult::Upgraded && backedUp &&
              migrated.formatVersion == ProjectSettings::kFormatVersion &&
              migrated.name == "eski" && migrated.startScene == "a.json" &&
              text.find("\"ozel\"") != std::string::npos,
              "legacy project is backed up and migrated, unknown keys survive");
        CHECK(ProjectSettings::prepareForOpen(legacy.string(), message) ==
              ProjectSettings::OpenResult::Ok, "migrated project opens without changes");

        const fs::path newer = dir / "yeni";
        fs::create_directories(newer);
        const std::string newerText = R"({"formatVersion":99,"engineVersion":"9.0.0"})";
        std::ofstream(newer / "project.json") << newerText;
        std::string after;
        const auto res = ProjectSettings::prepareForOpen(newer.string(), message);
        FileUtil::readFile(newer / "project.json", after);
        CHECK(res == ProjectSettings::OpenResult::NewerFormat && after == newerText &&
              message.find("9.0.0") != std::string::npos,
              "project from a newer engine is reported and left untouched");

        const fs::path broken = dir / "bozuk";
        fs::create_directories(broken);
        std::ofstream(broken / "project.json") << "{ bozuk";
        CHECK(ProjectSettings::prepareForOpen(broken.string(), message) ==
                  ProjectSettings::OpenResult::Invalid &&
              ProjectSettings::prepareForOpen((dir / "yok").string(), message) ==
                  ProjectSettings::OpenResult::Invalid,
              "broken or missing project.json is invalid");

        RecentProjects recent;
        recent.setFile(dir / "recent.json");
        recent.touch("/a", "A");
        recent.touch("/b", "B");
        recent.touch("/a", "A2");
        recent.remove("/b");
        for (int i = 0; i < 30; ++i) recent.touch("/p" + std::to_string(i), "P");
        recent.touch("/a", "A3");
        RecentProjects reloaded;
        reloaded.setFile(dir / "recent.json");
        reloaded.load();
        CHECK(reloaded.items().size() == RecentProjects::kMax &&
              reloaded.items().front().path == "/a" && reloaded.items().front().name == "A3" &&
              reloaded.items().front().lastOpened > 0,
              "recent projects are most-recent-first, capped and persisted");
        fs::remove_all(dir);

        std::string latest, page, notes;
        CHECK(UpdateChecker::parse(R"({"tag_name":"v99.1.0","html_url":"https://x/r","body":"Yenilikler"})",
                                   "3.14.0", latest, page, notes) &&
              latest == "99.1.0" && page == "https://x/r" && notes == "Yenilikler",
              "update: newer release is reported with its page");
        CHECK(!UpdateChecker::parse(R"({"tag_name":"v3.14.0"})", "3.14.0", latest, page, notes) &&
              !UpdateChecker::parse(R"({"tag_name":"3.2.0"})", "3.14.0", latest, page, notes) &&
              !UpdateChecker::parse(R"({"tag_name":"v99.0","draft":true})", "3.14.0", latest, page, notes) &&
              !UpdateChecker::parse("<html>404</html>", "3.14.0", latest, page, notes),
              "update: same/older, draft and non-JSON responses are ignored");
    }

    std::puts("\n[Tarama] Unique sibling names");
    {
        Scene scene("Names");
        auto& reg = scene.getRegistry();
        Entity a = scene.createEntity("Coin");
        Entity b = scene.createEntity("Coin");
        Entity c = scene.createEntity("Coin 2");
        CHECK(Hierarchy::hasDuplicateName(reg, a.getHandle()) && !Hierarchy::hasDuplicateName(reg, c.getHandle()),
              "duplicate sibling names are detected");
        CHECK(Hierarchy::uniqueName(reg, entt::null, "Coin") == "Coin 3" &&
              Hierarchy::uniqueName(reg, entt::null, "Coin 2") == "Coin 3" &&
              Hierarchy::uniqueName(reg, entt::null, "Kutu") == "Kutu",
              "unique name skips used numbers");
        CHECK(Hierarchy::makeAllNamesUnique(reg) == 1 &&
              reg.get<TagComponent>(a.getHandle()).name == "Coin" &&
              reg.get<TagComponent>(b.getHandle()).name == "Coin 3",
              "renumbering keeps the first name");
        Entity enemy1 = scene.createEntity("Enemy");
        Entity enemy2 = scene.createEntity("Enemy 2");
        Entity gun1 = scene.createChild(enemy1.getHandle(), "Silah");
        Entity gun2 = scene.createChild(enemy2.getHandle(), "Silah");
        CHECK(!Hierarchy::hasDuplicateName(reg, gun1.getHandle()) &&
              Hierarchy::uniqueName(reg, enemy2.getHandle(), "Silah") == "Silah 2" &&
              reg.get<TagComponent>(gun2.getHandle()).name == "Silah",
              "children of different parents may share names");
    }

    std::puts("\n[Tarama] Project settings: renderer, collision layer names");
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "myengine_settings_test";
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
        {
            std::ofstream(dir / "project.json") << R"({"name":"T","custom":{"keep":1}})";
        }
        ProjectInfo info;
        ProjectSettings::load(dir.string(), info);
        CHECK(info.layers.scriptUnits == "meters", "projects without the setting keep meter velocities");
        CHECK(info.game.renderer == "auto" && info.layers.displayName(1) == "Oyuncu" &&
              info.layers.displayName(9) == "Katman 10", "defaults: auto renderer, named first layers");
        info.game.renderer = "opengl";
        info.layers.names[9] = "Su";
        CHECK(ProjectSettings::save(dir.string(), info), "settings are saved");
        ProjectInfo again;
        ProjectSettings::load(dir.string(), again);
        std::ifstream raw(dir / "project.json");
        const std::string text((std::istreambuf_iterator<char>(raw)), std::istreambuf_iterator<char>());
        CHECK(again.game.renderer == "opengl" && again.layers.names[9] == "Su" &&
              text.find("\"keep\"") != std::string::npos,
              "renderer and layer names round-trip; unknown fields kept");
        fs::remove_all(dir, ec);

        const auto backends = RHI::availableBackends();
        bool allKnown = !backends.empty() && backends.front() == RHI::defaultBackend();
        for (RenderBackend b : backends) {
            RenderBackend parsed{};
            allKnown &= RHI::isBackendAvailable(b) && RHI::parseBackend(RHI::backendKey(b), parsed) &&
                        parsed == b && *RHI::backendDescription(b) != '\0';
        }
        CHECK(allKnown, "available backends: default first, keys parse back, described");
    }

    std::puts("\n[Tarama 3] Robustness: corrupt files, throwing callbacks, re-entrancy");
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path dir = fs::temp_directory_path() / "myengine_tarama3";
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);

        // Bozuk paket: dizin konumu ve girdi sayısı taşar → reddedilir, çökmez.
        const fs::path pak = dir / "game.pak";
        std::string error;
        CHECK(PakWriter::write(pak, { { "a.txt", {}, "merhaba" } }, error), "pack is written");
        std::string bytes;
        FileUtil::readFile(pak, bytes);
        std::string hugeIndex = bytes;
        for (int i = 0; i < 8; ++i) hugeIndex[hugeIndex.size() - 16 + i] = static_cast<char>(0xFF);
        FileUtil::writeFileAtomically(dir / "bad1.pak", hugeIndex);
        CHECK(!VirtualFS::mount(dir / "bad1.pak", error), "pack with overflowing index offset is rejected");
        std::string hugeCount = bytes;
        const std::size_t indexAt = bytes.size() - 16 - (4 + 2 + 5 + 16);
        for (int i = 0; i < 4; ++i) hugeCount[indexAt + i] = static_cast<char>(0xFF);
        FileUtil::writeFileAtomically(dir / "bad2.pak", hugeCount);
        CHECK(!VirtualFS::mount(dir / "bad2.pak", error), "pack with absurd entry count is rejected");
        CHECK(VirtualFS::mount(pak, error) && VirtualFS::inPack("a.txt"), "valid pack still mounts");
        VirtualFS::unmount();

        // input.json: yanlış türler çökertmez; bozuk dosya mevcut haritayı silmez.
        InputMap::clearAll();
        InputMap::setupDefaults();
        FileUtil::writeFileAtomically(dir / "broken.json", "{ \"actions\": ");
        CHECK(!InputMap::load((dir / "broken.json").u8string()) && InputMap::hasAction("move_left"),
              "unparsable input map keeps the current bindings");
        FileUtil::writeFileAtomically(dir / "types.json",
            R"({"actions":{"zipla":[{"type":5,"code":"x"},{"type":"axis","code":1,"deadZone":"?"}]}})");
        bool threw = false;
        try { InputMap::load((dir / "types.json").u8string()); } catch (...) { threw = true; }
        CHECK(!threw && InputMap::hasAction("zipla"), "wrongly typed bindings load without throwing");
        InputMap::clearAll();
        InputMap::setupDefaults();

        // Geri çağrıdaki istisna oyunu kapatmaz; sonraki zamanlayıcılar çalışır.
        {
            Scene scene("Throwing");
            int after = 0;
            scene.after(0.01f, [] { throw std::runtime_error("script hatası"); });
            scene.after(0.01f, [&] { ++after; });
            scene.tween(scene.createEntity("T").getHandle())
                .onComplete([] { throw std::out_of_range("vector::at"); })
                .moveBy({ 1.f, 0.f }, 0.01f);
            threw = false;
            try { scene.onUpdate(0.05f); } catch (...) { threw = true; }
            CHECK(!threw && after == 1, "throwing timer/tween callbacks are contained");
            const TimerHandle later = scene.after(1.f, [] {});
            CHECK(scene.timers().isActive(later), "timers keep working after a throwing callback");

            // onComplete içinde bütün tween'leri silmek döngüyü taşırmaz.
            Entity a = scene.createEntity("A");
            Entity b = scene.createEntity("B");
            scene.tween(a.getHandle()).onComplete([&] { scene.tweens().clear(); }).moveBy({ 1.f, 0.f }, 0.01f);
            scene.tween(b.getHandle()).moveBy({ 1.f, 0.f }, 1.f);
            scene.onUpdate(0.05f);
            CHECK(scene.tweens().activeCount() == 0, "clearing tweens from onComplete is safe");
        }

        // Çok yüksek fps animasyonu kilitlemez; kare sayısı sayfayı aşamaz.
        {
            Scene scene("Anim");
            Entity e = scene.createEntity("Anim");
            e.addComponent<SpriteComponent>();
            auto& anim = e.addComponent<SpriteAnimationComponent>();
            anim.columns = 2; anim.rows = 2; anim.frameCount = 9; anim.fps = 1e30f;
            anim.loop = true; anim.playing = true;
            scene.onUpdate(0.05f);
            CHECK(anim.currentFrame >= 0 && anim.currentFrame < 4, "huge fps stays inside the sheet");
            anim.loop = false; anim.fps = 10.f; anim.currentFrame = 0; anim.timer = 0.f;
            scene.onUpdate(0.25f);   // 2.5 kare: 2. karede, oynuyor
            CHECK(anim.currentFrame == 2 && anim.playing, "non-looping animation advances by elapsed frames");
            scene.onUpdate(0.2f);    // son kare süresini doldurdu
            CHECK(anim.currentFrame == 3 && !anim.playing, "non-looping animation stops on the last frame");
        }

        // Kapanan sahnenin onDestroy'u sahne değiştirirse kuyruk bozulmaz.
        {
            ScriptRegistry::registerScript<SceneSwitchOnDestroy>("TaramaSceneSwitch");
            auto scene = std::make_shared<Scene>("Switch");
            Entity e = scene->createEntity("S");
            ScriptRegistry::bindTo(scene->getRegistry(), e.getHandle(), "TaramaSceneSwitch");
            scene->onUpdate(1.f / 60.f);
            SceneManager::pushScene(scene);
            SceneManager::processPending();
            scene.reset();
            SceneManager::clear();
            SceneManager::processPending();   // onDestroy → loadScene (sonraki kare)
            SceneManager::processPending();   // olmayan dosya: yığın boş kalır
            CHECK(SceneManager::getStackSize() == 0, "scene switch requested from onDestroy is deferred safely");
        }

        // Geçersiz UTF-8 metin kaydı bozmaz.
        GameData::setSaveDirectory(dir / "saves");
        GameData::clear();
        GameData::setString("ad", std::string("Ece\xff\xfe"));
        CHECK(GameData::save("utf8"), "save with invalid UTF-8 text succeeds");
        GameData::clear();

        // NaN/sonsuz değerli nesne sahneyi okunmaz yapmaz; eski null kayıtlar açılır.
        {
            Scene scene("NaN");
            Entity e = scene.createEntity("Bozuk");
            e.getComponent<TransformComponent>().scale.x = std::nanf("");
            e.getComponent<TransformComponent>().position.y = INFINITY;
            std::string text;
            CHECK(SceneSerializer::serializeToString(scene, text) &&
                  text.find("null") == std::string::npos, "non-finite numbers are not written as null");
            Scene again("NaN2");
            CHECK(SceneSerializer::deserializeFromString(again, text), "scene with former NaN values reopens");
            const std::string legacy = R"({"entities":[{"Tag":{"name":"Eski"},
                "Transform":{"position":[1,null,0],"rotation":[0,0,0],"scale":[null,2,1]},
                "Camera":{"zoom":null}}]})";
            Scene old("Legacy");
            CHECK(SceneSerializer::deserializeFromString(old, legacy), "legacy null numbers fall back to defaults");
            const auto ent = old.findByTag("Eski");
            const auto& t = old.getRegistry().get<TransformComponent>(ent);
            CHECK(t.position.x == 1.f && t.position.y == 0.f && t.scale.x == 1.f && t.scale.y == 2.f &&
                  old.getRegistry().get<CameraComponent>(ent).zoom == 1.f,
                  "null components take the field's default");
        }

        // Aralık dışı değerler sahneyi reddettirmez, düzeltilir.
        {
            const std::string input = R"({"entities":[
                {"Tag":{"name":"Anim"},"Sprite":{},"SpriteAnimation":{"frameCount":4,"currentFrame":9,"columns":0,"rows":2}},
                {"Tag":{"name":"Harita"},"Tilemap":{"width":3,"height":2,"tiles":[1,2,3,4]}},
                {"Tag":{"name":"Duman"},"ParticleEmitter":{"maxParticles":-5,"lifeMin":2,"lifeMax":1}}]})";
            Scene scene("Ranges");
            CHECK(SceneSerializer::deserializeFromString(scene, input), "out-of-range fields do not reject the scene");
            auto& reg = scene.getRegistry();
            const auto& anim = reg.get<SpriteAnimationComponent>(scene.findByTag("Anim"));
            const auto& map = reg.get<TilemapComponent>(scene.findByTag("Harita"));
            const auto& smoke = reg.get<ParticleEmitterComponent>(scene.findByTag("Duman"));
            CHECK(anim.currentFrame == 3 && anim.columns == 1, "sprite animation fields are clamped");
            CHECK(map.tiles.size() == 6 && map.tiles[3] == 4 && map.tiles[5] == 0, "short tile array is padded");
            CHECK(smoke.maxParticles == 0 && smoke.lifeMax >= smoke.lifeMin, "particle ranges are repaired");
        }

        // Derin iç içe "Children" yığını taşırmaz, reddedilir.
        {
            std::string deep = R"({"entities":[)";
            for (int i = 0; i < 400; ++i) deep += R"({"Tag":{"name":"n"},"Children":[)";
            deep += "{}";
            for (int i = 0; i < 400; ++i) deep += "]}";
            deep += "]}";
            Scene scene("Deep");
            CHECK(!SceneSerializer::deserializeFromString(scene, deep), "absurdly deep hierarchy is rejected");
        }

        // Kamera sınırları: görünen alan seviyenin dışına taşmaz.
        {
            CameraComponent cam;
            cam.useLimits = true;
            cam.limits = { 0.f, 0.f, 2000.f, 600.f };
            const glm::vec2 left = cam.clampToLimits({ -500.f, 300.f }, 800.f, 600.f);
            const glm::vec2 right = cam.clampToLimits({ 5000.f, 300.f }, 800.f, 600.f);
            CHECK(left.x == 400.f && right.x == 1600.f, "view edges stop at the level bounds");
            CHECK(left.y == 300.f, "level shorter than the view is centered");
            cam.zoom = 2.f;
            CHECK(cam.clampToLimits({ -500.f, 0.f }, 800.f, 600.f).x == 200.f, "zoom shrinks the visible half-size");
            cam.zoom = 0.f;
            const glm::mat4 proj = cam.getProjection(800.f, 600.f);
            CHECK(std::isfinite(proj[0][0]), "zero zoom does not produce a broken projection");
        }

        // Fizik: ölçekli nesnede zemin yoklaması; kaldırılan gövde/şekil dünyada kalmaz.
        {
            Scene scene("Physics");
            Entity ground = scene.createEntity("Zemin");
            ground.getComponent<TransformComponent>().position = { 0.f, -20.f, 0.f };
            ground.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
            ground.addComponent<BoxColliderComponent>().size = { 600.f, 40.f };
            Entity big = scene.createEntity("Dev");
            auto& bt = big.getComponent<TransformComponent>();
            bt.position = { 0.f, 32.f, 0.f };   // 32×32 kutu, 2 kat: yarı boy 32
            bt.scale = { 2.f, 2.f, 1.f };
            big.addComponent<RigidBodyComponent>().fixedRotation = true;
            big.addComponent<BoxColliderComponent>().size = { 32.f, 32.f };
            Entity wall = scene.createEntity("Duvar");
            wall.getComponent<TransformComponent>().position = { 200.f, 100.f, 0.f };
            wall.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
            wall.addComponent<BoxColliderComponent>().size = { 40.f, 40.f };
            scene.enablePhysics({ 0.f, -600.f });
            CHECK(Physics::isOnFloor(scene, big.getHandle()), "scaled body standing on the ground is on floor");

            auto hitsWall = [&] {
                const Physics::RayHit hit = Physics::raycast(scene, { 100.f, 100.f }, { 300.f, 100.f });
                return hit.hit && hit.entity == wall.getHandle();
            };
            CHECK(hitsWall(), "wall blocks the ray");
            wall.removeComponent<BoxColliderComponent>();
            CHECK(!hitsWall(), "removed collider no longer collides");
            wall.addComponent<BoxColliderComponent>().size = { 40.f, 40.f };
            scene.getPhysicsWorld()->createPendingBodies();
            CHECK(hitsWall(), "re-added collider collides again");
            wall.removeComponent<RigidBodyComponent>();
            CHECK(!hitsWall(), "removed rigid body leaves no ghost body");
        }

        // Ses: OGG çözülür (cihaz gerekmez); Ses Kaynağı oyunda çalar.
        {
            const std::string ogg = std::string(MYENGINE_TEST_SOURCE_DIR) + "/tests/data/tone.ogg";
            const float seconds = AudioEngine::duration(ogg);
            CHECK(seconds > 0.25f && seconds < 0.35f, "OGG Vorbis decodes (duration ~0.3 s)");
            CHECK(AudioEngine::duration(ogg + ".yok") < 0.f, "missing audio file reports -1");
            if (AudioEngine::init()) {
                Scene scene("Audio");
                Entity e = scene.createEntity("Hoparlor");
                auto& src = e.addComponent<AudioSourceComponent>();
                src.filePath = ogg;
                src.loop = true;
                src.playOnStart = true;
                scene.onUpdate(1.f / 60.f);
                CHECK(AudioSource::isPlaying(src), "AudioSource with playOnStart plays when the scene runs");
                AudioSource::stop(src);
                CHECK(!AudioSource::isPlaying(src), "AudioSource stops");
                AudioEngine::playSound(ogg, 0.4f);
                CHECK(AudioEngine::activeOneShots() == 1, "one-shot with volume is tracked");
                AudioSource::play(src);
                scene.destroyEntity(e);   // nesneyle birlikte ses de gider
                AudioEngine::shutdown();
                CHECK(true, "audio shutdown with live one-shot is clean");
            } else {
                std::puts("  [SKIP] no audio device: playback checks skipped");
            }
        }

        // Proje paneli: dışarıdan bırakılan dosya açık klasöre kopyalanır.
        {
            const fs::path project = dir / "proje";
            fs::create_directories(project, ec);
            FileUtil::writeFileAtomically(dir / "disari.png", "png");
            AssetPanel panel;
            panel.setRoot(project.string());
            const std::string imported = panel.importExternalFile(dir / "disari.png");
            CHECK(!imported.empty() && fs::is_regular_file(project / "disari.png"),
                  "file dropped from outside is copied into the project");
            CHECK(panel.importExternalFile(dir / "proje").empty(), "dropped folders are refused");
            CHECK(AssetTypes::isGameAsset(".tga") && AssetTypes::isImage(".tga") &&
                  AssetTypes::isGameAsset(".flac") && AssetTypes::isText(".csv"),
                  "one extension list: images/audio the editor accepts are exported");
        }

        // Kod tamamlama: öneriler motorun başlıklarından.
        {
            using namespace CodeCompletion;
            Providers providers;
            providers.actions = [] { return std::vector<std::string>{ "jump", "move_left" }; };
            setProviders(providers);
            auto labels = [](const std::vector<Item>& items) {
                std::string all;
                for (const Item& i : items) all += i.label + ",";
                return all;
            };
            std::vector<Item> items;
            size_t start = 0;
            std::string code = "struct A : Script {\n  void onUpdate(float dt) override {\n    setVel";
            CHECK(scriptMemberCount() > 60, "Script API is read from Gameplay/Script.h");
            CHECK(suggest(code, code.size(), false, start, items) &&
                  labels(items).find("setVelocityX,") != std::string::npos &&
                  start == code.size() - 6, "member prefix suggests Script methods");
            const auto vx = std::find_if(items.begin(), items.end(), [](const Item& i) { return i.label == "setVelocityX"; });
            CHECK(vx != items.end() && vx->insert == "setVelocityX()" && vx->cursorBack == 1 &&
                  vx->detail.find("float x") != std::string::npos, "function inserts parens, cursor inside, signature shown");
            code = "GameData::ge";
            CHECK(suggest(code, code.size(), false, start, items) && labels(items).find("getInt,") != std::string::npos &&
                  labels(items).find("setInt,") == std::string::npos, "Class:: scope lists its statics");
            code = "x.ease(Tween::Ease::Out";
            CHECK(suggest(code, code.size(), false, start, items) && labels(items).find("OutBack,") != std::string::npos,
                  "enum values after Tween::Ease::");
            code = "if (action(\"ju";
            CHECK(suggest(code, code.size(), false, start, items) && items.size() == 1 &&
                  items[0].insert == "jump" && start == code.size() - 2, "action(\"…\") suggests input actions");
            code = "transform().pos";
            CHECK(suggest(code, code.size(), false, start, items) && labels(items).find("position,") != std::string::npos,
                  "component fields after transform().");
            // Bileşenler alan başlıklarına bölündü (B5b): her başlık taranır.
            code = "get<Light2DComponent>().ene";
            CHECK(suggest(code, code.size(), false, start, items) && labels(items).find("energy,") != std::string::npos,
                  "component fields come from every Scene/Components header");
            code = "CollisionLayer::Pl";
            CHECK(suggest(code, code.size(), false, start, items) && labels(items).find("Player,") != std::string::npos,
                  "collision layer values are read from PhysicsComponents.h");
            code = "// setVel";
            CHECK(!suggest(code, code.size(), true, start, items), "no suggestions inside comments");
            code = "a";
            CHECK(!suggest(code, 1, false, start, items) && suggest(code, 1, true, start, items),
                  "single letter opens only on explicit request");
            setProviders({});
        }

        // Oyunun başlığı klasör adı olur: geçersiz karakterler temizlenir
        // (Windows'ta .../MyEngine/<ad>/Cache, diğerlerinde .../<ad>).
        const fs::path cache = PlatformPaths::cacheDirectory("Tarama:Test/1?");
        fs::path appDir;
        for (fs::path p = cache; p.has_filename() && p != p.parent_path(); p = p.parent_path())
            if (p.filename() == "Tarama_Test_1_") { appDir = p; break; }
        CHECK(!appDir.empty(), "game title is sanitized for folders");
        if (!appDir.empty()) fs::remove_all(appDir, ec);
        fs::remove_all(dir, ec);
    }

    std::printf("\n[A2] Script yasam dongusu ve olaylar\n");
    {
        namespace fs = std::filesystem;
        ScriptRegistry::registerScript<TriggerWatcher>("A2TriggerWatcher");
        ScriptRegistry::registerScript<BulletWatcher>("A2BulletWatcher");
        ScriptRegistry::registerScript<ThrowingScript>("A2Throwing");
        ScriptRegistry::registerScript<ReloadOnDestroy>("A2ReloadOnDestroy");
        ScriptRegistry::registerScript<LastWords>("A2LastWords");
        auto box = [](Scene& s, const char* name, glm::vec2 at, RigidBodyComponent::BodyType type,
                      bool sensor) {
            Entity e = s.createEntity(name);
            e.getComponent<TransformComponent>().position = { at.x, at.y, 0.f };
            auto& rb = e.addComponent<RigidBodyComponent>();
            rb.type = type;
            rb.gravityScale = 0.f;
            auto& col = e.addComponent<BoxColliderComponent>();
            col.size = { 32.f, 32.f };
            col.isSensor = sensor;
            return e;
        };

        {   // Başlangıçta tetik alanının içinde duran oyuncu ilk karede temas alır.
            Scene scene("Tetik");
            box(scene, "Alan", { 0.f, 0.f }, RigidBodyComponent::BodyType::Static, true);
            Entity player = box(scene, "Oyuncu", { 4.f, 0.f }, RigidBodyComponent::BodyType::Dynamic, false);
            ScriptRegistry::bindTo(scene.getRegistry(), player.getHandle(), "A2TriggerWatcher");
            scene.enablePhysics({ 0.f, 0.f });
            g_triggerHits = 0;
            scene.onUpdate(1.f / 60.f);
            CHECK(g_triggerHits >= 1, "onCollision sees contacts present on the first frame");
        }
        {   // Temas halinde spawn edilen mermi kendi onCollision'ını alır.
            const fs::path dir = fs::temp_directory_path() / "myengine_a2_spawn";
            fs::remove_all(dir);
            fs::create_directories(dir);
            const std::string bulletPath = (dir / "mermi.prefab.json").string();
            {
                Scene proto("Proto");
                Entity b = box(proto, "Mermi", { 0.f, 0.f }, RigidBodyComponent::BodyType::Dynamic, false);
                ScriptRegistry::bindTo(proto.getRegistry(), b.getHandle(), "A2BulletWatcher");
                SceneSerializer::saveEntityAsPrefab(proto, b.getHandle(), bulletPath);
            }
            Scene scene("Spawn");
            box(scene, "Dusman", { 0.f, 0.f }, RigidBodyComponent::BodyType::Static, false);
            Entity gun = scene.createEntity("Silah");
            scene.enablePhysics({ 0.f, 0.f });
            scene.onUpdate(1.f / 60.f);
            struct Probe : Script {} probe;
            probe.scene = &scene;
            probe.registry = &scene.getRegistry();
            probe.entity = gun.getHandle();
            g_bulletHits = 0;
            Entity bullet = probe.spawn(bulletPath, { 8.f, 0.f });
            const auto* ns = bullet ? scene.getRegistry().try_get<NativeScriptComponent>(bullet.getHandle()) : nullptr;
            CHECK(ns && ns->instance, "spawn starts the new object's script immediately");
            scene.onUpdate(1.f / 60.f);
            CHECK(g_bulletHits >= 1, "a bullet spawned touching an enemy gets its own onCollision");
            fs::remove_all(dir);
        }
        {   // A9.6: kinematik ↔ kinematik. Katı temas Box2D'de üretilmez; tetik (sensör) üretilir.
            auto hitsFor = [&](bool sensor, RigidBodyComponent::BodyType otherType) {
                Scene scene("Kinematik");
                box(scene, "Dusman", { 0.f, 0.f }, otherType, sensor);
                Entity player = box(scene, "Oyuncu", { 4.f, 0.f }, RigidBodyComponent::BodyType::Kinematic, false);
                ScriptRegistry::bindTo(scene.getRegistry(), player.getHandle(), "A2TriggerWatcher");
                scene.enablePhysics({ 0.f, 0.f });
                g_triggerHits = 0;
                for (int i = 0; i < 3; ++i) scene.onUpdate(1.f / 60.f);
                return g_triggerHits;
            };
            const int solid = hitsFor(false, RigidBodyComponent::BodyType::Kinematic);
            const int sensorKin = hitsFor(true, RigidBodyComponent::BodyType::Kinematic);
            const int sensorStatic = hitsFor(true, RigidBodyComponent::BodyType::Static);
            std::printf("    kinematik temas: kati=%d, kinematik tetik=%d, statik tetik=%d\n",
                        solid, sensorKin, sensorStatic);
            CHECK(solid == 0, "two kinematic solids produce no contact (Box2D rule, documented)");
            CHECK(sensorKin >= 1 && sensorStatic >= 1, "a kinematic body entering a trigger gets onCollision");
        }
        {   // onCreate'i istisna atan script her kare yeniden kurulmaz.
            Scene scene("Bozuk");
            Entity e = scene.createEntity("Bozuk");
            ScriptRegistry::bindTo(scene.getRegistry(), e.getHandle(), "A2Throwing");
            g_throwCreates = 0;
            for (int i = 0; i < 5; ++i) scene.onUpdate(1.f / 60.f);
            CHECK(g_throwCreates == 1, "a script whose onCreate throws is not re-created every frame");
            ScriptRegistry::bindTo(scene.getRegistry(), e.getHandle(), "A2BulletWatcher");
            scene.onUpdate(1.f / 60.f);
            const auto& ns = scene.getRegistry().get<NativeScriptComponent>(e.getHandle());
            CHECK(ns.instance && !ns.startFailed, "binding another script clears the failure");
        }
        {   // every() kare başına bir kez değil, aralığı kadar çalışır.
            Scene scene("Zaman");
            int ticks = 0;
            scene.every(0.01f, [&] { ++ticks; });
            for (int i = 0; i < 30; ++i) scene.onUpdate(1.f / 30.f);
            CHECK(ticks >= 98 && ticks <= 101, "every(0.01) fires about 100 times per second at 30 FPS");
        }
        {   // Nesne başına çarpışma dağıtımı: yalnız o nesnenin dinleyicileri;
            // dağıtım sırasında sökülen dinleyici çağrılmaz.
            Scene scene("Dagitim");
            Entity a = box(scene, "A", { 0.f, 0.f }, RigidBodyComponent::BodyType::Dynamic, false);
            Entity b = box(scene, "B", { 10.f, 0.f }, RigidBodyComponent::BodyType::Dynamic, false);
            Entity c = box(scene, "C", { 500.f, 0.f }, RigidBodyComponent::BodyType::Dynamic, false);
            int aHits = 0, removedHits = 0, bHits = 0, cHits = 0;
            entt::entity bSaw = entt::null;
            std::uint64_t second = 0;
            scene.listenCollisions(a.getHandle(), true, [&](entt::entity) {
                ++aHits;
                scene.unlistenCollisions(second);
            });
            second = scene.listenCollisions(a.getHandle(), true, [&](entt::entity) { ++removedHits; });
            scene.listenCollisions(b.getHandle(), true, [&](entt::entity other) { ++bHits; bSaw = other; });
            scene.listenCollisions(c.getHandle(), true, [&](entt::entity) { ++cHits; });
            scene.enablePhysics({ 0.f, 0.f });
            scene.onUpdate(1.f / 60.f);
            CHECK(aHits == 1 && bHits == 1 && bSaw == a.getHandle() && cHits == 0,
                  "collisions reach only the touching objects' listeners");
            CHECK(removedHits == 0, "a listener removed during dispatch is not called");
        }
        {   // Signal: yayında sökülen çağrılmaz, eklenen sonraki yayında çağrılır.
            Signal<int> signal;
            int first = 0, removed = 0, added = 0;
            SignalConnection victim = 0;
            signal.connect([&](int) {
                ++first;
                signal.disconnect(victim);
                if (first == 1) signal.connect([&](int) { ++added; });
            });
            victim = signal.connect([&](int) { ++removed; });
            signal.emit(1);
            CHECK(first == 1 && removed == 0 && added == 0,
                  "signal: removed during emit is skipped, added waits for the next emit");
            signal.emit(2);
            CHECK(first == 2 && added == 1 && signal.size() == 2, "signal: added listener runs on the next emit");
        }
        {   // Durdur: kapanan sahnenin onDestroy'u yeni sahne açamaz.
            const fs::path dir = fs::temp_directory_path() / "myengine_a2_teardown";
            fs::remove_all(dir);
            fs::create_directories(dir);
            const std::string path = (dir / "level.json").string();
            {
                Scene level("level");
                Entity e = level.createEntity("Yonetici");
                ScriptRegistry::bindTo(level.getRegistry(), e.getHandle(), "A2ReloadOnDestroy");
                SceneSerializer::serialize(level, path);
            }
            SceneManager::clear();
            SceneManager::processPending();
            SceneManager::loadScene(path);
            SceneManager::processPending();
            if (Scene* current = SceneManager::getCurrent()) current->onUpdate(1.f / 60.f);
            SceneManager::clear();
            SceneManager::processPending();
            SceneManager::update(1.f);
            SceneManager::processPending();
            SceneManager::processPending();
            CHECK(SceneManager::getStackSize() == 0 && !SceneManager::isTransitioning(),
                  "after Stop, a closing scene's onDestroy cannot open a scene");
            fs::remove_all(dir);
        }
        {   // Yayması kapalı bekleyen autoDestroy yayıcısı silinmez; yayıp sönünce silinir.
            Scene scene("Efekt");
            Entity fx = scene.createEntity("Patlama");
            auto& em = fx.addComponent<ParticleEmitterComponent>();
            em.emitting = false;
            em.autoDestroy = true;
            em.lifeMin = em.lifeMax = 0.1f;
            scene.onUpdate(1.f / 60.f);
            CHECK(scene.getRegistry().valid(fx.getHandle()), "a waiting autoDestroy emitter is kept");
            fx.getComponent<ParticleEmitterComponent>().emitting = true;
            scene.onUpdate(0.1f);
            fx.getComponent<ParticleEmitterComponent>().emitting = false;
            for (int i = 0; i < 20; ++i) scene.onUpdate(1.f / 60.f);
            CHECK(!scene.getRegistry().valid(fx.getHandle()), "a burst autoDestroy emitter is collected");
        }
        {   // Script'in onDestroy'u nesnenin bileşenleri yerindeyken çalışır.
            Scene scene("Veda");
            Entity e = scene.createEntity("Kasa");
            e.getComponent<TransformComponent>().position = { 42.f, 7.f, 0.f };
            ScriptRegistry::bindTo(scene.getRegistry(), e.getHandle(), "A2LastWords");
            scene.onUpdate(1.f / 60.f);
            g_lastWords = { -1.f, -1.f };
            scene.queueDestroy(e.getHandle());
            scene.onUpdate(1.f / 60.f);
            CHECK(g_lastWords == glm::vec2(42.f, 7.f), "onDestroy still sees the object's components");
        }
        {   // Ebeveyni ham registry.destroy ile silinen çocuk dünyada yerinde kalır.
            Scene scene("Agac");
            Entity parent = scene.createEntity("Ebeveyn");
            parent.getComponent<TransformComponent>().position = { 100.f, 0.f, 0.f };
            parent.getComponent<TransformComponent>().rotation.z = 90.f;
            Entity child = scene.createChild(parent.getHandle(), "Cocuk");
            child.getComponent<TransformComponent>().position = { 10.f, 0.f, 0.f };
            scene.getRegistry().destroy(parent.getHandle());
            const auto& t = child.getComponent<TransformComponent>();
            CHECK(std::abs(t.position.x - 100.f) < 0.01f && std::abs(t.position.y - 10.f) < 0.01f &&
                  std::abs(t.rotation.z - 90.f) < 0.01f,
                  "an orphaned child keeps its world pose");
        }
    }

    std::printf("\n[A3] Oynat oturumu yalitimi\n");
    {
        {   // InputMap anlık görüntüsü eylemleri, sırasını ve bağlamaları geri koyar.
            InputMap::clearAll();
            InputMap::bindKey("zipla", SDLK_SPACE);
            InputMap::bindKey("ates", SDLK_f);
            const InputMap::Snapshot snap = InputMap::snapshot();
            InputMap::clearAction("zipla");
            InputMap::bindKey("zipla", SDLK_w);
            InputMap::eraseAction("ates");
            InputMap::bindKey("yeni", SDLK_n);
            InputMap::restore(snap);
            const auto* jump = InputMap::bindingsOf("zipla");
            CHECK(InputMap::actionNames() == std::vector<std::string>({ "zipla", "ates" }) &&
                  jump && jump->size() == 1 && (*jump)[0].code == SDLK_SPACE &&
                  !InputMap::hasAction("yeni"),
                  "InputMap snapshot restores actions, order and bindings");
        }
        {   // Oyunun Oynat'ta yaptığı bağlama değişikliği Durdur'da geri alınır.
            InputMap::clearAll();
            InputMap::bindKey("zipla", SDLK_SPACE);
            {
                GameSession session;
                InputMap::clearAll();
                InputMap::bindKey("zipla", SDLK_x);
            }
            const auto* jump = InputMap::bindingsOf("zipla");
            CHECK(jump && jump->size() == 1 && (*jump)[0].code == SDLK_SPACE,
                  "input bindings changed during Play are restored on Stop");
            InputMap::clearAll();
            InputMap::setupDefaults();
        }
        {   // Oyunun koyduğu sabit tohum Durdur'dan sonra editöre ve sonraki Oynat'a taşınmaz.
            auto draw = [] {
                std::vector<int> values;
                for (int i = 0; i < 8; ++i) values.push_back(Random::range(0, 1 << 30));
                return values;
            };
            Random::seed(1234);
            const std::vector<int> seeded = draw();
            { GameSession session; Random::seed(1234); }
            CHECK(draw() != seeded, "a fixed seed set during Play does not leak past Stop");
            Random::seed(1234);
            { GameSession session; CHECK(draw() != seeded, "every Play starts with a fresh seed"); }
        }
        {   // B9b: oyunun GameData değerleri ve kayıt klasörü oturumla biter.
            GameData::clear();
            GameData::setInt("editorDegeri", 1);
            const auto oldDir = GameData::saveDirectory();
            {
                GameSession::Options options;
                options.saveDirectory = "/tmp/myengine-oturum-kayit";
                GameSession session;
                CHECK(!GameData::has("editorDegeri"), "a game session starts with empty GameData");
                {
                    GameSession inner(options);
                    CHECK(GameData::saveDirectory() == options.saveDirectory,
                          "a game session sets its save directory");
                    GameData::setInt("oyunDegeri", 5);
                }
                CHECK(!GameData::has("oyunDegeri") && GameData::saveDirectory() == oldDir,
                      "ending a session restores the previous values and save directory");
            }
            CHECK(GameData::getInt("editorDegeri") == 1 && !GameData::has("oyunDegeri"),
                  "GameData set during Play does not leak past Stop");
            GameData::clear();
        }
        {   // B9b: oyunun seçtiği dil Durdur'da geri döner.
            Localization::setLanguage("tr");
            {
                GameSession session;
                CHECK(Localization::language() == "tr", "a game session starts with the current language");
                Localization::setLanguage("en");
            }
            CHECK(Localization::language() == "tr", "a language chosen during Play is restored on Stop");
            Localization::setLanguage("auto");
        }
        {   // B9b: oturumun sahneleri Durdur'da hemen kapanır; script onDestroy'unun
            // geçiş isteği editöre sızmaz, önceki yığın geri gelir.
            auto editorScene = std::make_shared<Scene>("EditorYigini");
            SceneManager::pushScene(editorScene);
            SceneManager::processPending();
            std::weak_ptr<Scene> gameScene;
            {
                GameSession session;
                CHECK(SceneManager::getStackSize() == 0, "a game session starts with an empty scene stack");
                auto scene = std::make_shared<Scene>("OyunSahnesi");
                gameScene = scene;
                SceneManager::pushScene(std::move(scene));
                SceneManager::processPending();
                SceneManager::loadScene("olmayan.json");   // bekleyen geçiş: uygulanmamalı
            }
            CHECK(gameScene.expired(), "ending a session destroys its scenes immediately");
            SceneManager::processPending();
            CHECK(SceneManager::getStackSize() == 1 && SceneManager::getCurrent() == editorScene.get(),
                  "ending a session restores the previous scene stack without its pending loads");
            SceneManager::clear();
            SceneManager::processPending();
        }
        {   // Hot reload modülünün sahne fabrikaları modül kapanırken silinir.
            ScriptRegistry::beginModule(777);
            SceneManager::registerScene("A3ModulSahnesi", [] { return std::make_shared<Scene>("M"); });
            ScriptRegistry::endModule();
            SceneManager::registerScene("A3StatikSahne", [] { return std::make_shared<Scene>("S"); });
            CHECK(SceneManager::hasScene("A3ModulSahnesi") && SceneManager::hasScene("A3StatikSahne"),
                  "scene factories register");
            ScriptRegistry::unregisterModule(777);
            CHECK(!SceneManager::hasScene("A3ModulSahnesi") && SceneManager::hasScene("A3StatikSahne"),
                  "unloading a module drops only its scene factories");
        }
        {   // Üstüne sahne itilen sahne örtülür, üstteki kalkınca açılır.
            auto below = std::make_shared<Scene>("Alt");
            SceneManager::pushScene(below);
            SceneManager::processPending();
            SceneManager::pushScene(std::make_shared<Scene>("Ust"));
            SceneManager::processPending();
            CHECK(below->isCovered(), "a scene under a pushed scene is covered");
            SceneManager::pop();
            SceneManager::processPending();
            CHECK(!below->isCovered(), "popping the top scene uncovers the one below");
            SceneManager::clear();
            SceneManager::processPending();
        }
        const std::string ogg = std::string(MYENGINE_TEST_SOURCE_DIR) + "/tests/data/tone.ogg";
        if (AudioEngine::init()) {
            Scene scene("Ses");
            Entity e = scene.createEntity("Hoparlor");
            auto& src = e.addComponent<AudioSourceComponent>();
            src.filePath = ogg;
            src.loop = true;
            Entity quiet = scene.createEntity("Sessiz");
            auto& silent = quiet.addComponent<AudioSourceComponent>();
            silent.filePath = ogg;
            AudioSource::play(src);
            AudioSource::play(silent);
            AudioSource::stop(silent);

            AudioEngine::playSound(ogg);
            CHECK(AudioEngine::activeOneShots() == 1, "a full-volume one-shot is tracked too");

            scene.setCovered(true);
            CHECK(AudioSource::isPaused(src) && !AudioSource::isPlaying(src),
                  "covering a scene pauses its playing sources");
            scene.setCovered(false);
            CHECK(AudioSource::isPlaying(src) && !AudioSource::isPaused(src) &&
                  !AudioSource::isPlaying(silent),
                  "uncovering resumes only the sources it paused");

            AudioEngine::setPaused(true);
            CHECK(AudioEngine::isPaused() && AudioEngine::activeOneShots() == 1 &&
                  AudioSource::isPlaying(src),
                  "pausing freezes sounds without dropping them");
            AudioEngine::setPaused(false);
            CHECK(!AudioEngine::isPaused() && AudioSource::isPlaying(src), "resuming continues sounds");

            AudioEngine::setMasterVolume(0.8f);
            {
                GameSession session;
                AudioEngine::setMasterVolume(0.1f);
                AudioEngine::playSound(ogg, 0.5f);
                session.setPaused(true);
            }
            CHECK(AudioEngine::activeOneShots() == 0 && !AudioSource::isPlaying(src) &&
                  !AudioEngine::isPaused() && std::abs(AudioEngine::getMasterVolume() - 0.8f) < 1e-3f,
                  "Stop silences every sound, unpauses and restores the master volume");
            AudioEngine::setMasterVolume(1.f);
            scene.destroyEntity(e);
            scene.destroyEntity(quiet);
            AudioEngine::shutdown();
        } else {
            std::puts("  [SKIP] no audio device: A3 audio checks skipped");
        }
    }

    std::printf("\n[A5] Serializer, prefab, hiyerarsi\n");
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "myengine_a5";
        fs::remove_all(dir);
        fs::create_directories(dir);
        const std::string orcPath = (dir / "orc.prefab.json").string();
        {
            Scene src("Kaynak");
            Entity orc = src.createEntity("Ork");
            src.addToGroup(orc.getHandle(), "enemy");
            SceneSerializer::saveEntityAsPrefab(src, orc.getHandle(), orcPath);
        }
        {   // Prefab örneğinin bütün grupları silinince bu kayda geçer.
            Scene level("Seviye");
            const entt::entity orc = SceneSerializer::instantiatePrefab(level, orcPath);
            CHECK(orc != entt::null && level.isInGroup(orc, "enemy"), "instance inherits the prefab's groups");
            level.removeFromGroup(orc, "enemy");
            std::string text;
            SceneSerializer::serializeToString(level, text);
            Scene reloaded("Yeniden");
            SceneSerializer::deserializeFromString(reloaded, text);
            const entt::entity again = reloaded.findByTag("Ork");
            CHECK(again != entt::null && !reloaded.isInGroup(again, "enemy"),
                  "clearing every group of an instance survives a save");
        }
        {   // Bozuk prefab sahneye yarım nesne bırakmaz (yalnız kendi eklediği geri alınır).
            const std::string brokenPath = (dir / "broken.prefab.json").string();
            std::ofstream(brokenPath) << R"({"entities":[{"Tag":{"name":"A"},"Children":[{"Tag":{"name":"B"},"Sprite":{"size":"x"}}]}]})";
            Scene level("Bozuk");
            level.createEntity("Var");
            const auto count = level.getRegistry().storage<entt::entity>().size();
            CHECK(SceneSerializer::instantiatePrefab(level, brokenPath) == entt::null &&
                  level.findByTag("A") == entt::null && level.findByTag("Var") != entt::null &&
                  level.getRegistry().view<TagComponent>().size() == 1 &&
                  level.getRegistry().storage<entt::entity>().size() >= count,
                  "a broken prefab rolls back only what it created");
        }
        {   // 10 bin nesneli sahnede spawn sahne boyutundan bağımsız.
            Scene big("Buyuk");
            for (int i = 0; i < 10000; ++i) big.createEntity("Dolgu");
            const auto t0 = std::chrono::steady_clock::now();
            int spawned = 0;
            for (int i = 0; i < 100; ++i)
                spawned += SceneSerializer::instantiatePrefab(big, orcPath, false) != entt::null;
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            std::printf("  spawn: %.3f ms / spawn (10k entity scene)\n", ms / 100.0);
            CHECK(spawned == 100 && ms / 100.0 < 1.0, "spawn in a 10k-entity scene stays under 1 ms");
        }
        {   // Sıfır ölçekli ebeveyn çocuğu bozmaz.
            Scene scene("SifirOlcek");
            auto& reg = scene.getRegistry();
            Entity parent = scene.createEntity("Ebeveyn");
            parent.getComponent<TransformComponent>().scale = { 0.f, 0.f, 1.f };
            Entity child = scene.createEntity("Cocuk");
            child.getComponent<TransformComponent>().position = { 10.f, 5.f, 0.f };
            Hierarchy::setParent(reg, child.getHandle(), parent.getHandle(), /*keepWorld=*/true);
            const auto& t = child.getComponent<TransformComponent>();
            CHECK(t.scale.x == 1.f && t.scale.y == 1.f && t.position.x == 10.f,
                  "moving under a zero-scale parent keeps the child's local transform");
            Hierarchy::setWorldPosition(reg, child.getHandle(), { 300.f, 300.f });
            CHECK(t.position.x == 10.f && t.position.y == 5.f,
                  "world moves under a zero-scale parent keep the local position");
        }
        fs::remove_all(dir);
    }

    std::printf("\n[C0-1] Autotile\n");
    {
        TilemapComponent map;
        map.width = 5;
        map.height = 5;
        map.ensureSize();
        Autotile::Terrain stone = Autotile::sidesSequential("Taş", 1);   // maske m → gid m+1
        stone.outsideIsTerrain = false;
        Autotile::paintRect(map, 1, 1, 3, 3, stone);
        CHECK(map.at(2, 2) == 16 && map.at(1, 1) == 7 && map.at(2, 1) == 15 && map.at(0, 0) == 0,
              "a painted block picks inner (15), corner (E|S) and edge (E|S|W) tiles");
        Autotile::erase(map, 2, 2, stone);
        CHECK(map.at(2, 2) == 0 && map.at(2, 1) == 11 && map.at(1, 2) == 6,
              "erasing a cell re-picks its neighbours (top edge loses south)");
        Autotile::paint(map, 2, 2, stone);
        CHECK(map.at(2, 1) == 15 && map.at(2, 2) == 16, "painting it back restores the block");

        stone.tiles[15] = { 16, 30, 31 };   // dolu karonun çeşitleri
        Autotile::refresh(map, stone);
        const int variant = map.at(2, 2);
        Autotile::refresh(map, stone);
        CHECK((variant == 16 || variant == 30 || variant == 31) && map.at(2, 2) == variant,
              "variants are chosen from the cell position and stay stable");

        CHECK(Autotile::masks(Autotile::Mode::Blob).size() == 47 &&
              Autotile::masks(Autotile::Mode::Sides).size() == 16, "47 blob masks, 16 side masks");
        Autotile::Terrain blob;
        blob.mode = Autotile::Mode::Blob;
        blob.outsideIsTerrain = false;
        blob.tiles[255] = { 50 };
        blob.tiles[1 | 4 | 16 | 64] = { 51 };   // dört kenar, köşesiz
        TilemapComponent plus;
        plus.width = plus.height = 3;
        plus.ensureSize();
        Autotile::paint(plus, 1, 1, blob);
        Autotile::paint(plus, 1, 0, blob);
        Autotile::paint(plus, 0, 1, blob);
        Autotile::paint(plus, 2, 1, blob);
        Autotile::paint(plus, 1, 2, blob);
        CHECK(Autotile::maskAt(plus, 1, 1, blob) == (1 | 4 | 16 | 64) && plus.at(1, 1) == 51,
              "blob: corners count only with both sides; a plus shape has no corners");
        CHECK(blob.tileFor(1 | 2 | 4 | 16 | 64, 0, 0) == 51,
              "blob: a missing corner variant falls back to its side-only tile");

        // Araç bölgeleri: çizgi, dolgu ve hücre listesiyle terrain boyama.
        const std::vector<Autotile::Cell> line = Autotile::lineCells(0, 0, 4, 2);
        CHECK(line.size() == 5 && line.front().col == 0 && line.back().col == 4 && line.back().row == 2,
              "a line covers both ends with one cell per column");
        CHECK(Autotile::lineCells(3, 1, 3, 1).size() == 1, "a zero-length line is a single cell");
        TilemapComponent room;
        room.width = 6;
        room.height = 4;
        room.ensureSize();
        for (int r = 0; r < 4; ++r) room.set(3, r, 99);   // ortada duvar (terrain dışı): iki oda
        CHECK(Autotile::floodRegion(room, 0, 0).size() == 12 && Autotile::floodRegion(room, 3, 2).size() == 4 &&
              Autotile::floodRegion(room, 9, 9).empty(),
              "flood fill stays inside a region of the same tile");
        Autotile::paintCells(room, Autotile::floodRegion(room, 0, 0), stone);
        CHECK(room.at(0, 0) != 0 && room.at(2, 3) != 0 && room.at(4, 0) == 0 && room.at(3, 0) == 99,
              "filling with a terrain paints only the reached cells");
        CHECK(Autotile::floodRegion(room, 1, 1, &stone).size() == 12,
              "with a terrain, all of its edge tiles are one region");
        Autotile::eraseCells(room, Autotile::floodRegion(room, 1, 1, &stone), stone);
        CHECK(Autotile::floodRegion(room, 0, 0).size() == 12 && room.at(0, 0) == 0,
              "erasing the region empties it again");

        // Oyun sırasında kazılan harita: hücre bulma ve collider'ların yeniden üretimi.
        {
            Scene scene("Kazi");
            Entity mapEntity = scene.createEntity("Zemin");
            mapEntity.getComponent<TransformComponent>().position = { 0.f, 64.f, 0.f };
            auto& ground = mapEntity.addComponent<TilemapComponent>();
            ground.width = 4;
            ground.height = 2;
            ground.cellSize = 32.f;
            ground.tiles = { 0, 0, 0, 0, 1, 1, 1, 1 };
            CHECK(ground.cellAt({ 0.f, 64.f }, { 40.f, 10.f }) == glm::ivec2(1, 1) &&
                  ground.cellAt({ 0.f, 64.f }, { -1.f, 70.f }) == glm::ivec2(-1, -1),
                  "world points map to cells (row 0 at the top, outside is negative)");
            auto colliders = [&] {
                int n = 0;
                for (const entt::entity c : Hierarchy::children(scene.getRegistry(), mapEntity.getHandle()))
                    if (!scene.isQueuedForDestroy(c)) ++n;
                return n;
            };
            CHECK(TilemapRenderer::generateColliders(scene) == 1 && colliders() == 1,
                  "a full row becomes one collider");
            ground.set(1, 1, 0);   // ortadan bir hücre kazıldı
            CHECK(TilemapRenderer::rebuildColliders(scene, mapEntity.getHandle()) == 2 && colliders() == 2,
                  "rebuilding after digging splits the row and drops the old collider");
            scene.flushDestroyQueue();
            CHECK(Hierarchy::children(scene.getRegistry(), mapEntity.getHandle()).size() == 2,
                  "old colliders are gone after the frame");
        }

        // Elle konan dolu karo (derin dolgu): komşuda terrain sayılır, dolu kaldıkça korunur.
        Autotile::Terrain deep = stone;
        deep.extraFull = { 40 };
        TilemapComponent rock;
        rock.width = rock.height = 3;
        rock.tiles = { 16, 16, 16, 16, 40, 16, 16, 16, 16 };
        Autotile::refresh(rock, deep);
        CHECK(rock.at(1, 1) == 40 && Autotile::maskAt(rock, 1, 1, deep) == 15 && rock.at(1, 0) == 15,
              "extra full tiles count as terrain and stay while full");
        Autotile::erase(rock, 1, 2, deep);
        CHECK(rock.at(1, 1) == 12, "an extra full tile is re-picked once a neighbour is gone (E|W|N)");

        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "myengine_autotile_test";
        fs::create_directories(dir);
        const std::string image = (dir / "karolar.png").string();
        Autotile::Tileset set;
        set.terrains.push_back(stone);
        set.terrains.push_back(blob);
        Autotile::Tileset back;
        CHECK(Autotile::save(image, set) && Autotile::load(image, back) &&
              back.terrains.size() == 2 && back.find("Taş") && back.find("Taş")->tiles.at(15).size() == 3 &&
              back.terrains[1].mode == Autotile::Mode::Blob && !back.terrains[1].outsideIsTerrain &&
              Autotile::sidecarPath(image).find("karolar.tileset.json") != std::string::npos,
              "terrains round-trip through the tileset sidecar file");
        fs::remove_all(dir);
    }

    std::printf("\n[C0-2] Named sprite frames\n");
    {
        Scene scene("Kareler");
        Entity e = scene.createEntity("Bekci");
        auto& sprite = e.addComponent<SpriteComponent>();
        auto& anim = e.addComponent<SpriteAnimationComponent>();
        anim.columns = 4; anim.rows = 2;   // 8 kare: üst satır 0-3, alt satır 4-7
        anim.clips = { { "bekle", { 0, 1 }, 2.f, true },
                       { "kos", { 4, 5, 6, 7 }, 10.f, true },
                       { "vurus", { 2, 3 }, 10.f, false } };
        anim.clip = "bekle";
        scene.onUpdate(0.f);
        CHECK(anim.currentFrame == 0 && sprite.uvOffset.y == 0.5f, "the start clip shows its first frame (top row)");
        CHECK(anim.play("kos") && anim.currentFrame == 4, "playFrames switches to the clip's first frame");
        scene.onUpdate(0.25f);   // 10 kare/sn: 2,5 kare
        CHECK(anim.currentFrame == 6 && sprite.uvOffset.y == 0.f, "a clip runs at its own speed (bottom row)");
        CHECK(anim.play("kos") && anim.currentFrame == 6, "playing the same clip again does not restart it");
        CHECK(!anim.play("yok") && anim.clip == "kos", "an unknown clip is refused and nothing changes");
        anim.play("vurus");
        scene.onUpdate(0.5f);
        CHECK(anim.currentFrame == 3 && anim.finished() && !anim.playing,
              "a non-looping clip stops on its last frame and reports finished");
        CHECK(anim.play("vurus") && anim.currentFrame == 2 && anim.playing, "a finished clip restarts when played");

        std::string text;
        SceneSerializer::serializeToString(scene, text);
        Scene back("Geri");
        CHECK(SceneSerializer::deserializeFromString(back, text), "a scene with clips reloads");
        const SpriteAnimationComponent* loaded = nullptr;
        back.getRegistry().view<SpriteAnimationComponent>().each(
            [&](const SpriteAnimationComponent& a) { loaded = &a; });
        CHECK(loaded && loaded->clips.size() == 3 && loaded->clip == "vurus" && loaded->clips[1].frames.size() == 4 &&
              loaded->clips[1].fps == 10.f && !loaded->clips[2].loop,
              "clips and the start clip round-trip through the scene file");
        CHECK(text.find("\"clips\"") != std::string::npos, "clips are written");
        Scene plain("Klipsiz");
        Entity p = plain.createEntity("Duz");
        p.addComponent<SpriteAnimationComponent>();
        std::string plainText;
        SceneSerializer::serializeToString(plain, plainText);
        CHECK(plainText.find("clip") == std::string::npos, "a clip-less animation writes no clip keys");
        const std::string bad = R"({"entities":[{"Tag":{"name":"x"},"SpriteAnimation":{"clips":[{"name":"a","frames":"1"}]}}]})";
        Scene broken("Bozuk");
        CHECK(!SceneSerializer::deserializeFromString(broken, bad), "malformed clip frames are rejected");
    }

    std::printf("\n[C0-3] Prefab instance overrides\n");
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path startDir = fs::current_path();
        const fs::path dir = fs::temp_directory_path() / "myengine_prefab_overrides";
        fs::remove_all(dir, ec);
        fs::create_directories(dir);
        fs::current_path(dir, ec);   // kaynak yolları proje köküne göre

        // Prefab: kapıya bağlanan plaka (script ayarı) + renkli sprite.
        Scene author("Yazar");
        Entity plate = author.createEntity("Plaka");
        auto& sprite = plate.addComponent<SpriteComponent>();
        sprite.color = { 1.f, 0.f, 0.f, 1.f };
        auto& ns = plate.addComponent<NativeScriptComponent>();
        ns.scriptName = "PlakaScript";
        ScriptValue door;
        door.kind = ScriptValue::Kind::String;
        door.text = "Kapi1";
        ns.propertyValues["kapi"] = door;
        CHECK(SceneSerializer::saveEntityAsPrefab(author, plate.getHandle(), "plaka.prefab.json"), "prefab is saved");

        Scene scene("Bolum");
        const entt::entity a = SceneSerializer::instantiatePrefab(scene, "plaka.prefab.json", false);
        const entt::entity b = SceneSerializer::instantiatePrefab(scene, "plaka.prefab.json", false);
        auto& reg = scene.getRegistry();
        CHECK(SceneSerializer::prefabOverrides(scene, a).empty(), "a fresh instance overrides nothing");
        reg.get<NativeScriptComponent>(b).propertyValues["kapi"].text = "Kapi2";
        reg.emplace<Light2DComponent>(b);
        CHECK(SceneSerializer::prefabOverrides(scene, b) == std::vector<std::string>({ "Light2D", "Script" }),
              "changed script settings and added components are overrides");

        std::string text;
        SceneSerializer::serializeToString(scene, text);
        const auto doc = nlohmann::json::parse(text);
        const auto& prefabA = doc["entities"][0]["Prefab"];
        const auto& prefabB = doc["entities"][1]["Prefab"];
        CHECK(!prefabA.contains("overrides") && prefabB["overrides"]["Script"].dump() ==
              R"({"properties":{"kapi":"Kapi2"}})" && prefabB["overrides"].contains("Light2D") &&
              !prefabB["overrides"].contains("Sprite"),
              "only the difference is written (the changed property, the added component)");

        // Prefab değişince değiştirilmemiş alanlar örneklere gelir, geçersiz kılma kalır.
        author.getRegistry().get<SpriteComponent>(plate.getHandle()).color = { 0.f, 0.f, 1.f, 1.f };
        author.getRegistry().remove<PrefabInstanceComponent>(plate.getHandle());
        fs::last_write_time("plaka.prefab.json", fs::file_time_type::clock::now() - std::chrono::hours(1), ec);
        CHECK(SceneSerializer::saveEntityAsPrefab(author, plate.getHandle(), "plaka.prefab.json"), "prefab is edited");
        Scene reloaded("Yeniden");
        CHECK(SceneSerializer::deserializeFromString(reloaded, text), "the scene with overrides reloads");
        std::vector<entt::entity> roots;
        reloaded.getRegistry().view<PrefabInstanceComponent>().each([&](entt::entity e, auto&) { roots.push_back(e); });
        std::sort(roots.begin(), roots.end());
        auto& rr = reloaded.getRegistry();
        const bool ok = roots.size() == 2;
        CHECK(ok && rr.get<NativeScriptComponent>(roots[1]).propertyValues["kapi"].text == "Kapi2" &&
              rr.get<NativeScriptComponent>(roots[0]).propertyValues["kapi"].text == "Kapi1" &&
              rr.all_of<Light2DComponent>(roots[1]) && !rr.all_of<Light2DComponent>(roots[0]),
              "overrides come back on reload, per instance");
        CHECK(ok && rr.get<SpriteComponent>(roots[1]).color == glm::vec4(0.f, 0.f, 1.f, 1.f),
              "unchanged fields follow the edited prefab");

        // Bileşen kaldırma ve prefab'a döndürme.
        if (ok) {
            rr.remove<SpriteComponent>(roots[0]);
            CHECK(SceneSerializer::prefabOverrides(reloaded, roots[0]) == std::vector<std::string>({ "Sprite" }),
                  "a removed component is an override");
            std::string removedText;
            SceneSerializer::serializeToString(reloaded, removedText);
            CHECK(removedText.find(R"("removed":["Sprite"])") != std::string::npos, "removed components are listed");
            CHECK(SceneSerializer::revertPrefabOverride(reloaded, roots[0], "Sprite") && rr.all_of<SpriteComponent>(roots[0]) &&
                  SceneSerializer::prefabOverrides(reloaded, roots[0]).empty(),
                  "reverting brings the prefab's component back");
            CHECK(SceneSerializer::revertPrefabOverride(reloaded, roots[1]) &&
                  rr.get<NativeScriptComponent>(roots[1]).propertyValues["kapi"].text == "Kapi1" &&
                  !rr.all_of<Light2DComponent>(roots[1]),
                  "reverting everything restores the prefab's settings and drops added components");
        }

        // Prefab'dan bileşen silinmişse eksik kalan fark sahneyi açılmaz yapmaz.
        {
            Scene source("Kaynak");
            Entity bare = source.createEntity("Plaka");
            bare.addComponent<SpriteComponent>();
            fs::last_write_time("plaka.prefab.json", fs::file_time_type::clock::now() - std::chrono::hours(2), ec);
            SceneSerializer::saveEntityAsPrefab(source, bare.getHandle(), "plaka.prefab.json");
            Scene partial("Eksik");
            CHECK(SceneSerializer::deserializeFromString(partial, text), "a partial override of a removed component is skipped");
        }

        // Kaynağı olmayan örnek geçersiz kılmalarını kaybetmez.
        fs::remove("plaka.prefab.json", ec);
        Scene orphan("Yetim");
        CHECK(SceneSerializer::deserializeFromString(orphan, text), "a scene whose prefab is gone still loads");
        std::string orphanText;
        SceneSerializer::serializeToString(orphan, orphanText);
        CHECK(orphanText.find("Kapi2") != std::string::npos, "overrides of a missing prefab are kept on save");

        fs::current_path(startDir, ec);
        fs::remove_all(dir, ec);
    }

    std::printf("\n[C0-4] Cross-script access\n");
    {
        ScriptRegistry::registerScript<DoorScript>("CorrectnessDoor");
        ScriptRegistry::registerScript<PlateScript>("CorrectnessPlate");
        Scene scene("Bulmaca");
        Entity plate = scene.createEntity("Plaka");   // önce plaka: kapı ondan sonra başlar
        Entity door = scene.createEntity("Kapi");
        ScriptRegistry::bindTo(scene.getRegistry(), plate.getHandle(), "CorrectnessPlate");
        ScriptRegistry::bindTo(scene.getRegistry(), door.getHandle(), "CorrectnessDoor");
        scene.onUpdate(1.f / 60.f);
        auto* p = dynamic_cast<PlateScript*>(plate.getComponent<NativeScriptComponent>().instance);
        auto* d = dynamic_cast<DoorScript*>(door.getComponent<NativeScriptComponent>().instance);
        CHECK(p && d && p->doorWasReady && d->opened == 1,
              "a script reaches another object's script, starting it first if needed");
        CHECK(p && p->wrongTypeIsNull && p->missingIsNull, "wrong type or missing object gives nullptr");
        CHECK(d && d->opened == 1, "the started script is not created twice");
    }

    std::printf("\n[C0-5] Tween any property\n");
    {
        Scene scene("Tween");
        Entity lamp = scene.createEntity("Fener");
        auto& light = lamp.addComponent<Light2DComponent>();
        light.energy = 2.f;
        light.color = { 1.f, 1.f, 1.f };
        Entity cam = scene.createEntity("Kamera");
        auto& camera = cam.addComponent<CameraComponent>();
        Entity label = scene.createEntity("Yazi");
        label.addComponent<UIRectComponent>();
        auto& text = label.addComponent<UILabelComponent>();
        text.color = { 1.f, 1.f, 1.f, 1.f };
        auto lin = [&](Entity e) { return scene.tween(e.getHandle()).ease(Tween::Ease::Linear); };
        lin(lamp).propertyTo("light.energy", 0.f, 1.f);
        lin(lamp).propertyTo("light.color", glm::vec3(1.f, 0.f, 0.f), 1.f);
        lin(cam).propertyTo("camera.zoom", 3.f, 1.f);
        lin(cam).propertyTo("camera.followOffset", glm::vec2(100.f, 0.f), 1.f);
        lin(label).propertyTo("ui.color", glm::vec4(1.f, 1.f, 1.f, 0.f), 1.f);
        scene.onUpdate(0.5f);
        CHECK(std::abs(light.energy - 1.f) < 1e-4f && std::abs(light.color.g - 0.5f) < 1e-4f,
              "light energy and colour tween");
        CHECK(std::abs(camera.zoom - 2.f) < 1e-4f && std::abs(camera.followOffset.x - 50.f) < 1e-3f,
              "camera zoom and offset tween");
        CHECK(std::abs(text.color.a - 0.5f) < 1e-4f, "ui colour tweens (fade a label)");
        scene.onUpdate(0.6f);
        CHECK(light.energy == 0.f && camera.zoom == 3.f && text.color.a == 0.f && scene.tweens().activeCount() == 0,
              "property tweens land exactly on the target");
        const TweenHandle bad = scene.tween(lamp.getHandle()).propertyTo("yok.alan", 1.f, 1.f);
        scene.onUpdate(0.1f);
        CHECK(!scene.tweens().isActive(bad), "an unknown property ends the tween instead of hanging");
    }

    std::printf("\n[C0-6] Overlay scenes\n");
    {
        SceneManager::clear();
        SceneManager::processPending();
        auto level = std::make_shared<Scene>("Bolum");
        auto pause = std::make_shared<Scene>("Duraklat");
        auto inventory = std::make_shared<Scene>("Envanter");
        SceneManager::pushScene(level);
        SceneManager::pushScene(pause);
        SceneManager::processPending();
        CHECK(SceneManager::visibleScenes() == std::vector<Scene*>({ pause.get() }),
              "a normal pushed scene hides the one below");
        pause->settings().overlay = true;
        CHECK(SceneManager::visibleScenes() == std::vector<Scene*>({ level.get(), pause.get() }),
              "an overlay scene shows the scene below, bottom first");
        inventory->settings().overlay = true;
        SceneManager::pushScene(inventory);
        SceneManager::processPending();
        CHECK(SceneManager::visibleScenes().size() == 3, "overlays stack down to the first opaque scene");
        std::string text;
        SceneSerializer::serializeToString(*pause, text);
        Scene back("Geri");
        CHECK(SceneSerializer::deserializeFromString(back, text) && back.settings().overlay,
              "the overlay setting round-trips");
        SceneSerializer::serializeToString(*level, text);
        CHECK(text.find("overlay") == std::string::npos, "a normal scene writes no overlay key");
        SceneManager::clear();
        SceneManager::processPending();
    }

    std::printf("\n[C0-7] Joint chain\n");
    {
        Scene scene("Kopru");
        auto& reg = scene.getRegistry();
        Entity bridge = scene.createEntity("Kopru");
        auto& chain = bridge.addComponent<JointChainComponent>();
        chain.end = { 320.f, 0.f };
        chain.links = 10;
        chain.slack = 0.1f;
        Entity rope = scene.createEntity("Ip");
        rope.getComponent<TransformComponent>().position = { 800.f, 0.f, 0.f };
        auto& hanging = rope.addComponent<JointChainComponent>();
        hanging.end = { 200.f, 0.f };
        hanging.links = 8;
        hanging.endFree = true;
        Entity box = scene.createEntity("Kutu");
        box.getComponent<TransformComponent>().position = { 160.f, 120.f, 0.f };
        box.addComponent<RigidBodyComponent>();
        box.addComponent<BoxColliderComponent>().size = { 24.f, 24.f };
        scene.enablePhysics({ 0.f, -800.f });
        scene.onUpdate(1.f / 60.f);
        const auto* line = reg.try_get<Line2DComponent>(bridge.getHandle());
        CHECK(chain.runtimeLinks.size() == 10 && Hierarchy::children(reg, bridge.getHandle()).size() == 12 &&
              line && line->points.size() == 11,
              "a chain builds its links, two end anchors and a line");
        for (int i = 0; i < 180; ++i) scene.onUpdate(1.f / 60.f);
        auto jointPoint = [&](const JointChainComponent& c, std::size_t link, float side) {
            return Hierarchy::world(reg, c.runtimeLinks[link]).apply({ side * c.runtimeHalfLengths[link], 0.f });
        };
        const glm::vec2 first = jointPoint(chain, 0, -1.f), last = jointPoint(chain, 9, 1.f);
        const glm::vec2 middle = jointPoint(chain, 5, -1.f);
        CHECK(glm::length(first) < 3.f && glm::distance(last, glm::vec2(320.f, 0.f)) < 3.f,
              "both ends stay pinned");
        CHECK(middle.y < -20.f, "the middle sags");
        const glm::vec2 boxAt = Hierarchy::world(reg, box.getHandle()).position;
        CHECK(boxAt.y > -120.f && boxAt.x > 60.f && boxAt.x < 260.f, "a box dropped on the bridge rests on it");
        bool linked = true;
        for (std::size_t i = 1; i < chain.runtimeLinks.size(); ++i)
            linked = linked && glm::distance(jointPoint(chain, i, -1.f), jointPoint(chain, i - 1, 1.f)) < 3.f;
        CHECK(linked, "neighbouring links stay joined");
        // Serbest uç sarkaç gibi salınır: düşmüş, boyu korunmuş, başlangıcı yerinde.
        const glm::vec2 tip = jointPoint(hanging, 7, 1.f);
        const glm::vec2 top = jointPoint(hanging, 0, -1.f);
        CHECK(glm::distance(top, glm::vec2(800.f, 0.f)) < 3.f && tip.y < -40.f &&
              glm::distance(tip, top) < 200.f * 1.1f + 3.f,
              "a free-ended chain falls and swings from its fixed start");
        CHECK(line->points.size() == 11 && glm::distance(line->points[5], middle - glm::vec2(0.f)) < 3.f,
              "the line follows the links");
    }

    std::printf("\n[C0-8] Camera look-ahead and dead zone\n");
    {
        Scene scene("Kamera");
        Entity target = scene.createEntity("Hedef");
        Entity camEntity = scene.createEntity("Kamera");
        auto& cam = camEntity.addComponent<CameraComponent>();
        cam.followTag = "Hedef";
        cam.followSmoothing = 0.f;
        cam.lookAhead = { 100.f, 0.f };
        cam.lookAheadSpeed = 200.f;
        cam.lookAheadSmoothing = 0.f;
        auto& tp = target.getComponent<TransformComponent>().position;
        for (int i = 0; i < 10; ++i) {   // 200 px/sn sağa
            tp.x += 200.f / 60.f;
            scene.onUpdate(1.f / 60.f);
        }
        const float camX = camEntity.getComponent<TransformComponent>().position.x;
        CHECK(std::abs(camX - (tp.x + 100.f)) < 0.5f, "at full speed the camera looks ahead by the set amount");
        for (int i = 0; i < 3; ++i) scene.onUpdate(1.f / 60.f);   // durdu
        CHECK(std::abs(camEntity.getComponent<TransformComponent>().position.x - tp.x) < 0.5f,
              "the look-ahead goes away when the target stops");

        cam.lookAhead = { 0.f, 0.f };
        cam.deadZone = { 50.f, 0.f };
        const float start = camEntity.getComponent<TransformComponent>().position.x;
        tp.x += 30.f;
        scene.onUpdate(1.f / 60.f);
        CHECK(camEntity.getComponent<TransformComponent>().position.x == start, "moving inside the dead zone keeps the camera still");
        tp.x += 50.f;   // merkezden 80 px: bölgenin 30 px dışında
        scene.onUpdate(1.f / 60.f);
        CHECK(std::abs(camEntity.getComponent<TransformComponent>().position.x - (start + 30.f)) < 0.01f,
              "leaving the dead zone drags the camera by the overshoot");
    }

    std::printf("\n[C0-9] Settings store\n");
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path dir = fs::temp_directory_path() / "myengine_settings_test";
        const fs::path other = fs::temp_directory_path() / "myengine_settings_other";
        fs::remove_all(dir, ec);
        fs::remove_all(other, ec);
        const fs::path previous = GameData::saveDirectory();
        GameData::setSaveDirectory(dir);
        Settings::setFloat("muzik", 0.25f);
        Settings::setBool("tamEkran", true);
        Settings::flush();
        CHECK(fs::exists(Settings::file()) && Settings::file().parent_path() == dir,
              "settings are written to their own file in the save folder");

        GameData::setInt("can", 3);
        GameData::save("yuva");
        Settings::setFloat("muzik", 0.75f);
        GameData::load("yuva");
        CHECK(Settings::getFloat("muzik") == 0.75f, "loading a save does not touch the settings");
        Settings::flush();
        CHECK(GameData::saveSlots() == std::vector<std::string>({ "yuva" }), "the settings file is not a save slot");

        GameData::setSaveDirectory(other);   // başka klasör: o klasörün ayarları (boş)
        CHECK(!Settings::has("muzik"), "another save folder has its own settings");
        GameData::setSaveDirectory(dir);     // geri: değişiklik yazılmıştı, dosyadan okunur
        CHECK(Settings::getFloat("muzik") == 0.75f && Settings::getBool("tamEkran"),
              "settings come back from disk (as on the next launch)");

        FileUtil::writeFileAtomically(other / "player.settings.json", "{bozuk");
        GameData::setSaveDirectory(other);
        CHECK(Settings::getInt("x", 7) == 7, "a corrupt settings file starts from defaults");

        GameData::setSaveDirectory(previous);
        fs::remove_all(dir, ec);
        fs::remove_all(other, ec);
    }

    std::printf("\n[C0-10] Burst style\n");
    {
        Scene scene("Patlama");
        BurstStyle style;
        style.blend = BlendMode::Add;
        style.unshaded = true;
        style.gravity = 0.f;
        style.layer = 12;
        style.radial = true;
        const entt::entity fx = ParticleSystem::spawnBurst(scene, { 10.f, 20.f }, 30, glm::vec4(1.f), glm::vec4(0.f), style);
        const auto* em = scene.getRegistry().try_get<ParticleEmitterComponent>(fx);
        CHECK(em && em->blend == BlendMode::Add && em->unshaded && em->gravity == 0.f && em->layer == 12 &&
              em->velMin.y < 0.f && em->pool.size() == 30 && em->autoDestroy,
              "a styled burst uses the given blend, lighting, gravity, layer and spread");
        const entt::entity plain = ParticleSystem::spawnBurst(scene, { 0.f, 0.f }, 5, glm::vec4(1.f), glm::vec4(0.f));
        const auto* pe = scene.getRegistry().try_get<ParticleEmitterComponent>(plain);
        CHECK(pe && pe->blend == BlendMode::Mix && pe->gravity == -520.f && pe->layer == 9 && pe->velMin.y > 0.f,
              "the old spawnBurst looks the same as before");

        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path startDir = fs::current_path();
        const fs::path dir = fs::temp_directory_path() / "myengine_burst_prefab";
        fs::create_directories(dir);
        fs::current_path(dir, ec);
        Scene author("Yazar");
        Entity sparks = author.createEntity("Kivilcim");
        auto& design = sparks.addComponent<ParticleEmitterComponent>();
        design.blend = BlendMode::Add;
        design.maxParticles = 40;
        design.colorStart = { 1.f, 0.5f, 0.2f, 1.f };
        SceneSerializer::saveEntityAsPrefab(author, sparks.getHandle(), "kivilcim.prefab.json");
        const entt::entity burst = ParticleSystem::spawnBurstPrefab(scene, "kivilcim.prefab.json", { 50.f, 60.f });
        const auto* be = burst == entt::null ? nullptr : scene.getRegistry().try_get<ParticleEmitterComponent>(burst);
        CHECK(be && be->blend == BlendMode::Add && be->pool.size() == 40 && !be->emitting && be->autoDestroy &&
              Hierarchy::world(scene.getRegistry(), burst).position == glm::vec2(50.f, 60.f),
              "a burst from an emitter prefab fires once at the given place");
        for (int i = 0; i < 120; ++i) scene.onUpdate(1.f / 30.f);
        CHECK(!scene.getRegistry().valid(burst) && !scene.getRegistry().valid(fx), "bursts remove themselves when done");
        fs::current_path(startDir, ec);
        fs::remove_all(dir, ec);
    }

    std::printf("\n[C0-14] Parallax origin\n");
    {
        ParallaxComponent world;
        world.scrollScale = { 0.5f, 1.f };
        ParallaxComponent own = world;
        own.relative = true;
        const glm::vec2 base{ 600.f, 0.f };
        const glm::vec4 view{ -1e9f, -1e9f, 1e9f, 1e9f };
        std::vector<glm::vec2> out;
        Parallax::offsets(own, base, base, view, { 10.f, 10.f }, out);
        CHECK(out.size() == 1 && out[0] == glm::vec2(0.f), "relative: with the camera over the layer it sits where it was placed");
        Parallax::offsets(own, base, base + glm::vec2(100.f, 0.f), view, { 10.f, 10.f }, out);
        CHECK(out[0] == glm::vec2(50.f, 0.f), "relative: half-speed layer moves half of the camera's travel from it");
        Parallax::offsets(world, base, base, view, { 10.f, 10.f }, out);
        CHECK(out[0] == glm::vec2(300.f, 0.f), "world origin keeps the old formula");

        Scene scene("Parallax");
        Entity bg = scene.createEntity("Arka");
        bg.addComponent<ParallaxComponent>().relative = true;
        Entity old = scene.createEntity("Eski");
        old.addComponent<ParallaxComponent>();
        std::string text;
        SceneSerializer::serializeToString(scene, text);
        Scene back("Geri");
        SceneSerializer::deserializeFromString(back, text);
        int relatives = 0, total = 0;
        back.getRegistry().view<ParallaxComponent>().each([&](const ParallaxComponent& p) { ++total; relatives += p.relative; });
        CHECK(total == 2 && relatives == 1 && text.find("\"relative\":true") != std::string::npos &&
              text.find("\"relative\":false") == std::string::npos,
              "the origin round-trips and the old default is not written");
    }

    std::printf("\n[C1.1] Enabled, visible, process mode\n");
    {
        ScriptRegistry::registerScript<CountingScript>("CorrectnessCounting");
        Scene scene("Durum");
        auto& reg = scene.getRegistry();
        Entity parent = scene.createEntity("Ebeveyn");
        Entity child = scene.createChild(parent.getHandle(), "Cocuk");
        ScriptRegistry::bindTo(reg, child.getHandle(), "CorrectnessCounting");
        Entity menu = scene.createEntity("Menu");
        ScriptRegistry::bindTo(reg, menu.getHandle(), "CorrectnessCounting");
        Entity box = scene.createEntity("Kutu");
        box.getComponent<TransformComponent>().position = { 0.f, 100.f, 0.f };
        box.addComponent<RigidBodyComponent>();
        box.addComponent<BoxColliderComponent>().size = { 20.f, 20.f };
        scene.enablePhysics({ 0.f, -800.f });
        scene.onUpdate(1.f / 60.f);
        auto counter = [&](Entity e) {
            return dynamic_cast<CountingScript*>(e.getComponent<NativeScriptComponent>().instance);
        };
        CHECK(counter(child) && counter(child)->updates == 1 && !(reg.any_of<DisabledTag, HiddenTag>(child.getHandle())),
              "by default everything runs and is visible");

        scene.setEnabled(parent.getHandle(), false);
        CHECK((reg.all_of<DisabledTag, HiddenTag>(child.getHandle())) && !scene.isEnabledInTree(child.getHandle()),
              "disabling a parent disables (and hides) its children");
        scene.onUpdate(1.f / 60.f);
        CHECK(counter(child)->updates == 1 && counter(child)->disables == 1, "a disabled script gets onDisable and no updates");
        scene.setEnabled(parent.getHandle(), true);
        scene.onUpdate(1.f / 60.f);
        CHECK(counter(child)->updates == 2 && counter(child)->enables == 1 && !reg.all_of<EntityStateComponent>(parent.getHandle()),
              "re-enabling resumes with onEnable; back to defaults removes the state component");

        scene.setVisible(child.getHandle(), false);
        scene.onUpdate(1.f / 60.f);
        CHECK(reg.all_of<HiddenTag>(child.getHandle()) && !reg.all_of<DisabledTag>(child.getHandle()) &&
              counter(child)->updates == 3, "a hidden object keeps running, it is only not drawn");
        scene.setVisible(child.getHandle(), true);

        const float y0 = box.getComponent<TransformComponent>().position.y;
        scene.setEnabled(box.getHandle(), false);
        for (int i = 0; i < 20; ++i) scene.onUpdate(1.f / 60.f);
        CHECK(box.getComponent<TransformComponent>().position.y == y0, "a disabled body does not fall");
        scene.setEnabled(box.getHandle(), true);
        for (int i = 0; i < 20; ++i) scene.onUpdate(1.f / 60.f);
        CHECK(box.getComponent<TransformComponent>().position.y < y0, "re-enabled, it falls again");

        scene.setProcessMode(menu.getHandle(), ProcessMode::WhenPaused);
        const int menuBefore = counter(menu)->updates, childBefore = counter(child)->updates;
        scene.onUpdate(1.f / 60.f);
        CHECK(counter(menu)->updates == menuBefore && counter(child)->updates == childBefore + 1,
              "a 'when paused' object waits while the game runs");
        scene.setPaused(true);
        const float yPaused = box.getComponent<TransformComponent>().position.y;
        scene.onUpdate(1.f / 60.f);
        CHECK(counter(menu)->updates == menuBefore + 1 && counter(child)->updates == childBefore + 1 &&
              box.getComponent<TransformComponent>().position.y == yPaused,
              "paused: the pause menu runs, pausable objects and physics wait");
        scene.setProcessMode(child.getHandle(), ProcessMode::Always);
        scene.onUpdate(1.f / 60.f);
        CHECK(counter(child)->updates == childBefore + 2, "'always' runs during the pause");
        scene.setPaused(false);

        std::string text;
        scene.setEnabled(parent.getHandle(), false);
        SceneSerializer::serializeToString(scene, text);
        Scene back("Geri");
        SceneSerializer::deserializeFromString(back, text);
        int disabledCount = 0, modes = 0;
        back.getRegistry().view<EntityStateComponent>().each([&](const EntityStateComponent& st) {
            disabledCount += !st.enabled;
            modes += st.processMode != ProcessMode::Inherit;
        });
        CHECK(disabledCount == 1 && modes == 2 && text.find("\"whenPaused\"") != std::string::npos,
              "states round-trip through the scene file");
    }

    std::printf("\n[C1.2] Fixed update, interpolation, ready/late\n");
    {
        ScriptRegistry::registerScript<LifecycleScript>("CorrectnessLifecycleHooks");
        Scene scene("Dongu");
        auto& reg = scene.getRegistry();
        auto make = [&](const char* name) {
            Entity e = scene.createEntity(name);
            ScriptRegistry::bindTo(reg, e.getHandle(), "CorrectnessLifecycleHooks");
            return e;
        };
        Entity a = make("A");
        Entity b = make("B");
        a.addComponent<RigidBodyComponent>().gravityScale = 0.f;
        a.addComponent<BoxColliderComponent>().size = { 10.f, 10.f };
        scene.enablePhysics({ 0.f, -800.f });
        g_lifecycle.clear();
        scene.onUpdate(1.f / 60.f);   // ilk kare: başlatma (bir sabit adım)
        auto index = [&](const std::string& what) {
            const auto it = std::find(g_lifecycle.begin(), g_lifecycle.end(), what);
            return it == g_lifecycle.end() ? -1 : static_cast<int>(it - g_lifecycle.begin());
        };
        // Script'lerin tag alanı boş (Inspector ayarı yok): çağrılar "." önekiyle sayılır.
        const auto count = [&](const std::string& what) {
            return static_cast<int>(std::count(g_lifecycle.begin(), g_lifecycle.end(), what));
        };
        CHECK(count(".create") == 2 && count(".ready") == 2 && index(".ready") > static_cast<int>(
                  std::find(g_lifecycle.rbegin(), g_lifecycle.rend(), ".create").base() - g_lifecycle.begin()) - 1,
              "onReady runs once, after every script that started this frame was created");
        CHECK(index(".late") > index(".update"), "onLateUpdate runs after onUpdate");
        g_lifecycle.clear();
        scene.onUpdate(1.f / 30.f);   // iki sabit adım
        CHECK(count(".fixed") == 4 && count(".update") == 2 && count(".ready") == 0,
              "onFixedUpdate runs once per fixed physics step (twice at 30 FPS)");

        // onFixedUpdate'te uygulanan kuvvet o adımda etki eder (bir kare gecikmez).
        auto* sa = dynamic_cast<LifecycleScript*>(a.getComponent<NativeScriptComponent>().instance);
        sa->pushX = 50.f;
        scene.onUpdate(1.f / 60.f);
        sa->pushX = 0.f;
        CHECK(Physics::getLinearVelocity(a.getComponent<RigidBodyComponent>()).x > 0.f,
              "a force applied in onFixedUpdate acts in that step");

        // İnterpolasyon: düşen gövde, kare yarım adım artanla biter.
        Scene fall("Dusme");
        Entity ball = fall.createEntity("Top");
        ball.getComponent<TransformComponent>().position = { 0.f, 500.f, 0.f };
        ball.addComponent<RigidBodyComponent>();
        ball.addComponent<CircleColliderComponent>().radius = 8.f;
        fall.enablePhysics({ 0.f, -800.f });
        for (int i = 0; i < 10; ++i) fall.onUpdate(1.f / 60.f);
        fall.onUpdate(1.5f / 60.f);   // bir adım + yarım adım artar
        PhysicsWorld* world = fall.getPhysicsWorld();
        auto& bt = ball.getComponent<TransformComponent>();
        const auto& brb = ball.getComponent<RigidBodyComponent>();
        glm::vec3 drawn;
        const float actualY = bt.position.y;
        CHECK(world->renderPose(ball.getHandle(), drawn) && std::abs(world->interpolationAlpha() - 0.5f) < 0.05f &&
              drawn.y > actualY && drawn.y < brb.runtimePrevPose.y,
              "the drawn pose lies between the last two physics poses");
        world->beginRenderInterpolation();
        const bool moved = bt.position.y == drawn.y;
        world->endRenderInterpolation();
        CHECK(moved && bt.position.y == actualY, "rendering uses the drawn pose, game code keeps the real one");
        bt.position.y += 100.f;   // ışınlama: oyun kodu konumu değiştirdi
        CHECK(!world->renderPose(ball.getHandle(), drawn), "a teleported body is not interpolated");
        bt.position.y -= 100.f;
        PhysicsWorld::setInterpolationEnabled(false);
        CHECK(!world->renderPose(ball.getHandle(), drawn), "the project setting turns interpolation off");
        PhysicsWorld::setInterpolationEnabled(true);
    }

    std::printf("\n[C1.3] Asset meta and import settings\n");
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path dir = fs::temp_directory_path() / "myengine_asset_meta";
        fs::create_directories(dir);
        const std::string image = (dir / "oyuncu.png").generic_string();
        AssetMeta::Meta meta;
        CHECK(!AssetMeta::load(image, meta) && meta.isDefault() && meta.uuid.empty(),
              "without a side file everything is default");
        meta.texture = AssetMeta::TextureImport::Pixel;
        CHECK(AssetMeta::save(image, meta) && fs::exists(AssetMeta::metaPath(image)), "a non-default setting writes image.png.meta");
        AssetMeta::Meta back;
        CHECK(AssetMeta::load(image, back) && back.texture == AssetMeta::TextureImport::Pixel && back.uuid.size() == 36 &&
              back.uuid[14] == '4', "the setting and a v4 UUID come back");
        const std::string uuid = back.uuid;
        back.texture = AssetMeta::TextureImport::Default;
        AssetMeta::save(image, back);
        AssetMeta::Meta again;
        CHECK(AssetMeta::load(image, again) && again.uuid == uuid && again.isDefault(),
              "the UUID stays when the setting goes back to default");
        TextureFilter filter;
        bool mipmaps = true;
        AssetMeta::textureSettings(AssetMeta::TextureImport::Pixel, filter, mipmaps);
        CHECK(filter == TextureFilter::Nearest && !mipmaps, "pixel art: nearest filtering, no mipmaps");
        CHECK(AssetMeta::newUuid() != AssetMeta::newUuid(), "UUIDs are unique");
        FileUtil::writeFileAtomically(fs::u8path(AssetMeta::metaPath(image)), "{bozuk");
        CHECK(!AssetMeta::load(image, again) && again.isDefault(), "a corrupt side file falls back to defaults");
        fs::remove_all(dir, ec);
    }

    std::printf("\n[C1.3] Async loading and texture release\n");
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path startDir = fs::current_path();
        const fs::path dir = fs::temp_directory_path() / "myengine_async_load";
        fs::remove_all(dir, ec);
        fs::create_directories(dir / "art");
        fs::current_path(dir, ec);
        // 1×1 PNG (gerçek bir dosya: arka planda çözülür).
        static const unsigned char kPng[] = {
            0x89,0x50,0x4E,0x47,0x0D,0x0A,0x1A,0x0A,0x00,0x00,0x00,0x0D,0x49,0x48,0x44,0x52,0x00,0x00,0x00,0x01,
            0x00,0x00,0x00,0x01,0x08,0x06,0x00,0x00,0x00,0x1F,0x15,0xC4,0x89,0x00,0x00,0x00,0x0D,0x49,0x44,0x41,
            0x54,0x78,0x9C,0x63,0xF8,0xCF,0xC0,0xF0,0x1F,0x00,0x05,0x00,0x01,0xFF,0x89,0x99,0x3D,0x1D,0x00,0x00,
            0x00,0x00,0x49,0x45,0x4E,0x44,0xAE,0x42,0x60,0x82 };
        FileUtil::writeFileAtomically(dir / "art" / "a.png", std::string(reinterpret_cast<const char*>(kPng), sizeof(kPng)));
        FileUtil::writeFileAtomically(dir / "art" / "b.png", std::string(reinterpret_cast<const char*>(kPng), sizeof(kPng)));
        FileUtil::writeFileAtomically(dir / "kutu.prefab.json",
            R"({"entities":[{"Tag":{"name":"Kutu"},"Sprite":{"texturePath":"art/b.png"}}]})");
        FileUtil::writeFileAtomically(dir / "Bolum.json",
            R"({"name":"Bolum","entities":[{"Tag":{"name":"A"},"Sprite":{"texturePath":"art/a.png"}},)"
            R"({"Tag":{"name":"K"},"Prefab":{"source":"kutu.prefab.json"}},{"Tag":{"name":"Not"},"Text":{"text":"resim.png değil"}}]})");
        std::vector<std::string> images = SceneSerializer::referencedImages("Bolum.json");
        std::sort(images.begin(), images.end());
        CHECK(images == std::vector<std::string>({ "art/a.png", "art/b.png" }),
              "a scene's images include those inside its prefabs");

        AssetPrefetch missing({ "yok/olmayan.png" });
        for (int i = 0; i < 200 && !missing.done(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        CHECK(missing.done() && missing.progress() == 1.f, "a missing image does not hang the prefetch");

        SceneManager::clear();
        SceneManager::processPending();
        CHECK(SceneManager::loadingProgress() == -1.f, "no load: progress is -1");
        SceneManager::loadSceneAsync("Bolum.json", 0.f);
        CHECK(SceneManager::isLoading() && SceneManager::loadingProgress() >= 0.f, "async load starts and reports progress");
        bool opened = false;
        for (int i = 0; i < 400 && !opened; ++i) {
            SceneManager::update(1.f / 60.f);
            SceneManager::processPending();
            opened = SceneManager::currentScenePath() == "Bolum.json";
            if (!opened) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        CHECK(opened && !SceneManager::isLoading() && SceneManager::loadingProgress() == -1.f,
              "the scene opens once its images are ready");
        SceneManager::clear();
        SceneManager::processPending();
        fs::current_path(startDir, ec);
        fs::remove_all(dir, ec);
    }

    std::printf("\n[C1.4] Audio buses and 2D positional audio\n");
    {
        // Saf hesaplar: uzaklık zayıflaması ve kaydırma.
        CHECK(Audio2D::attenuation(50.f, 100.f, 1000.f) == 1.f &&
              std::abs(Audio2D::attenuation(550.f, 100.f, 1000.f) - 0.5f) < 1e-4f &&
              Audio2D::attenuation(1000.f, 100.f, 1000.f) == 0.f &&
              Audio2D::attenuation(5000.f, 100.f, 1000.f) == 0.f,
              "attenuation: full inside min, linear to silent at max");
        CHECK(std::abs(Audio2D::pan(320.f, 640.f) - 0.5f) < 1e-4f && Audio2D::pan(-2000.f, 640.f) == -1.f &&
              Audio2D::pan(10.f, 0.f) == 0.f,
              "pan follows the horizontal offset over half the view width");

        // Sessiz / solo: solo yalnız alt yollar arasında, Ana yol etkilenmez.
        AudioMix mix{};
        mix[size_t(AudioBus::Music)].solo = true;
        mix[size_t(AudioBus::Music)].volume = 0.6f;
        CHECK(AudioBuses::effectiveVolume(mix, AudioBus::SFX) == 0.f &&
              std::abs(AudioBuses::effectiveVolume(mix, AudioBus::Music) - 0.6f) < 1e-4f &&
              AudioBuses::effectiveVolume(mix, AudioBus::Master) == 1.f,
              "a solo bus silences the other buses but not Master");
        mix[size_t(AudioBus::Music)].muted = true;
        CHECK(AudioBuses::effectiveVolume(mix, AudioBus::Music) == 0.f, "mute wins over solo");
        AudioBusSettings wild;
        wild.volume = std::nanf("");
        wild.echoAmount = 5.f;
        wild.lowPassHz = 3.f;
        const AudioBusSettings clean = AudioBuses::sanitized(wild);
        CHECK(clean.volume == 1.f && clean.echoAmount == 0.9f && clean.lowPassHz == 20.f,
              "bus settings are sanitized (NaN, runaway feedback, tiny cutoff)");

        // project.json: yalnız varsayılandan farklılar yazılır, geri okunur.
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "myengine_c14_audio";
        fs::remove_all(dir);
        fs::create_directories(dir);
        ProjectInfo info;
        info.name = "Ses";
        ProjectSettings::save(dir.string(), info);
        std::string text;
        FileUtil::readFile(dir / "project.json", text);
        CHECK(text.find("\"audio\"") == std::string::npos, "default mix writes no audio section");
        info.audio[size_t(AudioBus::Music)].volume = 0.5f;
        info.audio[size_t(AudioBus::Ambient)].lowPassHz = 900.f;
        info.audio[size_t(AudioBus::Ambient)].echoAmount = 0.3f;
        info.audio[size_t(AudioBus::UI)].muted = true;
        ProjectSettings::save(dir.string(), info);
        ProjectInfo loaded;
        ProjectSettings::load(dir.string(), loaded);
        CHECK(loaded.audio == info.audio, "audio mix round-trips through project.json");
        AudioMix fromBoot;
        CHECK(ProjectSettings::parseAudioMix(ProjectSettings::audioMixJson(info.audio), fromBoot) &&
              fromBoot == info.audio && ProjectSettings::audioMixJson(AudioMix{}) == "{}",
              "boot-file audio JSON round-trips");
        fs::remove_all(dir);

        // Bileşen alanları sahne dosyasına girer (varsayılanlar yazılmaz).
        Scene source("Ses");
        Entity speaker = source.createEntity("Selale");
        auto& a = speaker.addComponent<AudioSourceComponent>();
        a.filePath = "su.ogg";
        std::string plain;
        SceneSerializer::serializeToString(source, plain);
        CHECK(plain.find("\"bus\"") == std::string::npos && plain.find("positional") == std::string::npos,
              "default bus and non-positional source write no extra keys");
        a.bus = AudioBus::Ambient;
        a.positional = true;
        a.minDistance = 40.f;
        a.maxDistance = 600.f;
        std::string saved;
        Scene restored("Geri");
        SceneSerializer::serializeToString(source, saved);
        SceneSerializer::deserializeFromString(restored, saved);
        const auto& b = restored.getRegistry().get<AudioSourceComponent>(restored.findByTag("Selale"));
        CHECK(b.bus == AudioBus::Ambient && b.positional && b.minDistance == 40.f && b.maxDistance == 600.f &&
              saved.find("\"ambient\"") != std::string::npos,
              "AudioSource bus and positional range round-trip");

        // Oturum bitince yolların ayarları ve dinleyici geri gelir (aygıt gerekmez).
        AudioEngine::setBusVolume(AudioBus::Music, 0.7f);
        AudioEngine::clearListener();   // önceki sahnelerin kamerası dinleyiciyi kurmuş olabilir
        {
            GameSession session;
            AudioEngine::setBusVolume(AudioBus::Music, 0.1f);
            AudioEngine::setBusEcho(AudioBus::SFX, 0.3f, 0.5f);
            AudioEngine::setListener({ 10.f, 0.f }, 640.f);
        }
        CHECK(std::abs(AudioEngine::busVolume(AudioBus::Music) - 0.7f) < 1e-4f &&
              AudioEngine::busSettings(AudioBus::SFX).echoAmount == 0.f && !AudioEngine::hasListener(),
              "ending a play session restores the mix and the listener");
        AudioEngine::applyMix(AudioMix{});

        // Cihaz varsa: kamera dinleyicidir, konumsal kaynak uzaklıkla kısılır;
        // efektler ve yol değişimi çalarken uygulanır.
        const std::string ogg = std::string(MYENGINE_TEST_SOURCE_DIR) + "/tests/data/tone.ogg";
        if (AudioEngine::init()) {
            Scene scene("Konumsal");
            Entity cam = scene.createEntity("Kamera");
            cam.addComponent<CameraComponent>();
            Entity e = scene.createEntity("Hoparlor");
            e.getComponent<TransformComponent>().position = { 550.f, 0.f, 0.f };
            auto& src = e.addComponent<AudioSourceComponent>();
            src.filePath = ogg;
            src.loop = true;
            src.playOnStart = true;
            src.positional = true;
            src.minDistance = 100.f;
            src.maxDistance = 1000.f;
            src.bus = AudioBus::Ambient;
            scene.onUpdate(1.f / 60.f);
            CHECK(AudioEngine::hasListener() && AudioSource::isPlaying(src) && src.runtime.ptr &&
                  std::abs(AudioVoice::spatialGain(*src.runtime.ptr) - 0.5f) < 1e-3f,
                  "positional source halves at mid range from the camera listener");
            e.getComponent<TransformComponent>().position = { 5000.f, 0.f, 0.f };
            scene.onUpdate(1.f / 60.f);
            CHECK(AudioVoice::spatialGain(*src.runtime.ptr) == 0.f, "beyond max distance the source is silent");
            src.positional = false;
            scene.onUpdate(1.f / 60.f);
            CHECK(AudioVoice::spatialGain(*src.runtime.ptr) == 1.f, "turning positional off restores full volume");
            AudioEngine::setBusLowPass(AudioBus::Ambient, 800.f);
            AudioEngine::setBusEcho(AudioBus::Ambient, 0.2f, 0.4f);
            AudioEngine::setBusEcho(AudioBus::Ambient, 0.35f, 0.4f);   // gecikme değişince yeniden kurulur
            src.bus = AudioBus::SFX;
            scene.onUpdate(1.f / 60.f);
            AudioEngine::setBusLowPass(AudioBus::Ambient, 0.f);
            AudioEngine::setBusEcho(AudioBus::Ambient, 0.35f, 0.f);
            CHECK(AudioSource::isPlaying(src), "effects and bus moves apply while playing");
            AudioEngine::playSoundAt(ogg, { 99999.f, 0.f });
            CHECK(AudioEngine::activeOneShots() == 0, "a one-shot out of hearing range never starts");
            AudioEngine::playSoundAt(ogg, { 0.f, 0.f }, 0.5f);
            CHECK(AudioEngine::activeOneShots() == 1, "a one-shot in range plays");
            scene.destroyEntity(e);
            AudioEngine::clearListener();
            AudioEngine::shutdown();
        } else {
            std::puts("  [SKIP] no audio device: positional playback checks skipped");
        }
    }

    std::printf("\n[C1.6] Screen scaling\n");
    {
        auto near = [](float a, float b) { return std::abs(a - b) < 0.01f; };
        ScreenScaling sc;
        sc.baseWidth = 1280;
        sc.baseHeight = 720;
        ScreenLayout L = ScreenFit::fit(sc, 1600.f, 900.f);
        CHECK(near(L.viewW, 1600.f) && near(L.viewH, 900.f) && L.targetW == 0 && near(L.w, 1600.f),
              "disabled: the camera sees the whole window (old behaviour)");
        sc.mode = StretchMode::Canvas;
        L = ScreenFit::fit(sc, 1440.f, 900.f);
        CHECK(near(L.viewW, 1280.f) && near(L.viewH, 720.f) && near(L.w, 1440.f) && near(L.h, 810.f) &&
              near(L.y, 45.f) && L.targetW == 1440 && L.targetH == 810,
              "canvas keep: base view, letterbox bars, target at output resolution");
        L = ScreenFit::fit(sc, 1920.f, 1080.f);
        CHECK(L.targetW == 0 && near(L.viewW, 1280.f) && near(L.pixelUnit, 1280.f / 1920.f),
              "canvas keep with the base aspect draws directly");
        sc.aspect = StretchAspect::Expand;
        L = ScreenFit::fit(sc, 1440.f, 900.f);
        CHECK(near(L.viewW, 1280.f) && near(L.viewH, 800.f) && L.targetW == 0,
              "canvas expand: the long side shows more world");
        sc.aspect = StretchAspect::Ignore;
        L = ScreenFit::fit(sc, 1440.f, 900.f);
        CHECK(near(L.viewW, 1280.f) && near(L.viewH, 720.f) && L.targetW == 0 && near(L.h, 900.f),
              "canvas ignore: stretched to the window");
        sc.mode = StretchMode::Viewport;
        sc.aspect = StretchAspect::Keep;
        sc.baseWidth = 320;
        sc.baseHeight = 180;
        sc.integerScale = true;
        L = ScreenFit::fit(sc, 1440.f, 900.f);
        CHECK(L.targetW == 320 && L.targetH == 180 && near(L.w, 1280.f) && near(L.h, 720.f) &&
              near(L.x, 80.f) && near(L.y, 90.f) && near(L.pixelUnit, 1.f),
              "viewport keep + integer: 4x, centered, base-size target");
        sc.integerScale = false;
        sc.aspect = StretchAspect::Expand;
        L = ScreenFit::fit(sc, 1440.f, 900.f);
        CHECK(L.targetW == 320 && L.targetH == 200 && near(L.viewH, 200.f) && near(L.w, 1440.f) && near(L.h, 900.f),
              "viewport expand: the target grows along the long side");
        sc.mode = StretchMode::Canvas;
        sc.aspect = StretchAspect::Keep;
        sc.baseWidth = 1280;
        sc.baseHeight = 720;
        L = ScreenFit::fit(sc, 720.f, 450.f, 2.f);
        CHECK(near(L.w, 720.f) && near(L.h, 405.f) && L.targetW == 1440 && L.targetH == 810,
              "Retina: layout in points, target in pixels");

        // project.json: varsayılanlar yazılmaz; ayarlar geri okunur.
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "myengine_c16_screen";
        fs::remove_all(dir);
        fs::create_directories(dir);
        ProjectInfo info;
        info.name = "Ekran";
        ProjectSettings::save(dir.string(), info);
        std::string text;
        FileUtil::readFile(dir / "project.json", text);
        CHECK(text.find("stretch") == std::string::npos && text.find("windowWidth") == std::string::npos,
              "default scaling writes no extra keys");
        info.game.width = 320;
        info.game.height = 180;
        info.game.stretch = StretchMode::Viewport;
        info.game.aspect = StretchAspect::Expand;
        info.game.integerScale = true;
        info.game.pixelSnap = true;
        info.game.windowWidth = 1280;
        info.game.windowHeight = 720;
        ProjectSettings::save(dir.string(), info);
        ProjectInfo loaded;
        ProjectSettings::load(dir.string(), loaded);
        CHECK(loaded.game.width == 320 && loaded.game.height == 180 && loaded.game.stretch == StretchMode::Viewport &&
              loaded.game.aspect == StretchAspect::Expand && loaded.game.integerScale && loaded.game.pixelSnap &&
              loaded.game.openWidth() == 1280 && loaded.game.screenScaling().baseHeight == 180,
              "scaling settings and a small pixel-art base round-trip");
        fs::remove_all(dir);

        // Fare dikdörtgene göre, kamera mantıksal boyuta göre.
        Input::setGameView({ 100.f, 50.f }, { 400.f, 200.f }, { 320.f, 180.f });
        const glm::vec2 view = Input::getGameViewSize();
        CHECK(near(view.x, 320.f) && near(view.y, 180.f), "the camera sees the logical resolution");
        Input::clearGameView();
        Input::setWindowGameView({ 80.f, 90.f }, { 1280.f, 720.f }, { 320.f, 180.f });
        CHECK(near(Input::getGameViewSize().x, 320.f), "a scaled standalone window reports its logical size");
        Input::setWindowGameView({}, {}, {});
    }

    std::printf("\n[C1.8a] UI scroll container and tooltip\n");
    {
        Scene scene("Kaydirma");
        auto& reg = scene.getRegistry();
        auto ui = [&](const char* name, entt::entity parent) {
            Entity e = scene.createEntity(name);
            e.addComponent<UIRectComponent>();
            if (parent != entt::null) Hierarchy::setParent(reg, e.getHandle(), parent);
            return e;
        };
        Entity box = ui("Kutu", entt::null);
        box.getComponent<UIRectComponent>().setAnchored({ 0.5f, 0.5f }, { 200.f, 100.f });
        auto& sc = box.addComponent<UIScrollComponent>();
        sc.barWidth = 6.f;
        Entity list = ui("Liste", box.getHandle());
        list.getComponent<UIRectComponent>().setFullRect();
        list.getComponent<UIRectComponent>().mouseFilter = UIMouseFilter::Ignore;
        auto& vbox = list.addComponent<UIContainerComponent>();
        vbox.type = UIContainerComponent::Type::VBox;
        vbox.spacing = 10.f;
        std::vector<entt::entity> rows;
        for (int i = 0; i < 10; ++i) {
            Entity row = ui(("Satir" + std::to_string(i)).c_str(), list.getHandle());
            row.getComponent<UIRectComponent>().minSize = { 0.f, 30.f };
            rows.push_back(row.getHandle());
        }
        UI::layout(reg, { 800.f, 600.f }, 1.f);
        const auto& boxRect = reg.get<UIRectComponent>(box.getHandle());
        const auto& first = reg.get<UIRectComponent>(rows[0]);
        CHECK(std::abs(sc.contentSize.y - (10.f * 30.f + 9.f * 10.f)) < 0.01f && std::abs(sc.maxScroll().y - 290.f) < 0.01f &&
              std::abs(sc.viewSize.x - (200.f - 10.f)) < 0.01f && std::abs(first.rectMax.y - boxRect.rectMax.y) < 0.01f,
              "content grows past the box; the bar takes its width; the first row starts at the top");
        CHECK(UI::minimumSize(reg, box.getHandle(), 1.f).y < 1.f, "a scroll box does not grow to its content");
        const glm::vec2 hidden = reg.get<UIRectComponent>(rows[6]).center();
        CHECK(reg.get<UIRectComponent>(rows[6]).clipped && UI::pick(reg, hidden) != rows[6],
              "rows outside the view are clipped and cannot be clicked");
        sc.scroll.y = 120.f;
        UI::layout(reg, { 800.f, 600.f }, 1.f);
        CHECK(std::abs(first.rectMax.y - (boxRect.rectMax.y + 120.f)) < 0.01f &&
              UI::pick(reg, reg.get<UIRectComponent>(rows[4]).center()) == rows[4],
              "scrolling moves the content up and reveals lower rows");
        sc.scroll.y = 5000.f;
        UI::layout(reg, { 800.f, 600.f }, 1.f);
        CHECK(std::abs(sc.scroll.y - 290.f) < 0.01f, "scroll is clamped to the content");
        sc.scroll.y = 0.f;
        UI::layout(reg, { 800.f, 600.f }, 1.f);
        UI::scrollIntoView(reg, rows[9]);
        CHECK(std::abs(sc.scroll.y - 290.f) < 0.5f, "focus follow scrolls the last row into view");
        glm::vec2 tmn, tmx, hmn, hmx;
        CHECK(UI::scrollBar(boxRect, sc, 1, tmn, tmx, hmn, hmx) && !UI::scrollBar(boxRect, sc, 0, tmn, tmx, hmn, hmx) &&
              std::abs(hmn.y - tmn.y) < 0.5f, "vertical bar only; at the end the thumb sits at the bottom");
        box.getComponent<UIRectComponent>().tooltip = "Liste";
        float size = 0.f;
        CHECK(UI::tooltipFont(reg, box.getHandle(), size).empty(), "no font anywhere: no tooltip font");
        std::string saved;
        SceneSerializer::serializeToString(scene, saved);
        const auto doc = nlohmann::json::parse(saved);
        bool tipSaved = false;
        for (const auto& ent : doc["entities"])
            if (ent.contains("UIRect") && ent["UIRect"].value("tooltip", std::string()) == "Liste") tipSaved = true;
        CHECK(saved.find("\"UIScroll\"") != std::string::npos && tipSaved,
              "scroll box and tooltip are saved");
    }

    std::printf("\n[C1.8b] UI line edit and keyboard capture\n");
    {
        InputMap::clearAll();
        InputMap::setupDefaults();
        Scene scene("Yazi");
        auto& reg = scene.getRegistry();
        Entity box = scene.createEntity("Isim");
        box.addComponent<UIRectComponent>().setAnchored({ 0.5f, 0.5f }, { 300.f, 44.f });
        auto& le = box.addComponent<UILineEditComponent>();
        le.maxLength = 7;
        std::string submitted;
        int changes = 0;
        scene.events().on<UITextSubmitted>([&](const UITextSubmitted& ev) { submitted = ev.text; });
        scene.events().on<UITextChanged>([&](const UITextChanged&) { ++changes; });
        UI::layout(reg, { 800.f, 600.f }, 1.f);
        auto frame = [&](std::initializer_list<SDL_Event> events) {
            Input::beginFrame();
            for (const SDL_Event& ev : events) Input::processEvent(ev);
            UI::update(scene);
        };
        auto key = [](SDL_Keycode k, bool down = true) {
            SDL_Event ev{};
            ev.type = down ? SDL_KEYDOWN : SDL_KEYUP;
            ev.key.keysym.sym = k;
            return ev;
        };
        auto text = [](const char* t) {
            SDL_Event ev{};
            ev.type = SDL_TEXTINPUT;
            std::snprintf(ev.text.text, sizeof(ev.text.text), "%s", t);
            return ev;
        };
        UI::focus(reg, box.getHandle());
        frame({ key(SDLK_RETURN) });
        frame({ key(SDLK_RETURN, false) });
        CHECK(le.editing && UI::isEditingText(reg) && Input::isKeyboardCaptured(),
              "Enter on a focused line edit starts typing and captures the keyboard");
        frame({ text("Merhaba"), key(SDLK_SPACE) });
        CHECK(le.text == "Merhaba" && le.caret == 7 && changes == 1 && !Input::action("jump").pressed(),
              "typed text is inserted; game actions stay silent while typing");
        frame({ key(SDLK_SPACE, false), key(SDLK_BACKSPACE) });
        frame({ key(SDLK_BACKSPACE, false), key(SDLK_LEFT) });
        frame({ key(SDLK_LEFT, false), key(SDLK_LEFT) });
        frame({ key(SDLK_LEFT, false), text("\xC5\x9F") });   // ş
        CHECK(le.text == "Merh\xC5\x9F" "ab" && le.caret == 6, "backspace, arrows and multi-byte letters edit at the caret");
        frame({ text("xyz") });
        CHECK(le.text == "Merh\xC5\x9F" "ab", "max length counts letters, not bytes");
        frame({ key(SDLK_HOME) });
        frame({ key(SDLK_HOME, false), key(SDLK_DELETE) });
        CHECK(le.text == "erh\xC5\x9F" "ab" && le.caret == 0, "home and delete");
        frame({ key(SDLK_DELETE, false), key(SDLK_RETURN) });
        CHECK(submitted == "erh\xC5\x9F" "ab" && !le.editing && !Input::isKeyboardCaptured() &&
              !Input::action("ui_accept").held(),
              "Enter submits and stops typing; the held Enter does not leak into game actions");
        frame({ key(SDLK_RETURN, false) });
        frame({ key(SDLK_SPACE) });
        CHECK(Input::action("jump").pressed() && !UI::isEditingText(reg),
              "after Enter the box lets go of focus: Space jumps instead of reopening it");
        frame({ key(SDLK_SPACE, false) });
        le.secret = true;
        std::size_t caret = 0;
        le.caret = 2;
        const std::string dots = UI::lineEditDisplay(le, caret);
        CHECK(dots.size() == 6 * 3 && caret == 6, "a password shows one dot per letter");
        UI::setLineEditText(reg, box.getHandle(), "yeni");
        CHECK(le.text == "yeni" && le.caret == 4, "setLineEditText moves the caret to the end");
        UI::focus(reg, box.getHandle());
        frame({ key(SDLK_RETURN) });
        frame({ key(SDLK_RETURN, false) });
        scene.destroyEntity(box);
        frame({});
        CHECK(!UI::isEditingText(reg) && !Input::isKeyboardCaptured(), "deleting the box gives the keyboard back");
    }

    std::printf("\n[C1.8c] UI dropdown and tabs\n");
    {
        InputMap::clearAll();
        InputMap::setupDefaults();
        Scene scene("Liste");
        auto& reg = scene.getRegistry();
        auto ui = [&](const char* name, entt::entity parent, glm::vec2 anchor, glm::vec2 size) {
            Entity e = scene.createEntity(name);
            e.addComponent<UIRectComponent>().setAnchored(anchor, size);
            if (parent != entt::null) Hierarchy::setParent(reg, e.getHandle(), parent);
            return e;
        };
        Entity tabs = ui("Sekmeler", entt::null, { 0.3f, 0.5f }, { 300.f, 200.f });
        auto& tc = tabs.addComponent<UITabsComponent>();
        std::vector<entt::entity> pages;
        for (const char* name : { "Ses", "Goruntu", "Kontroller" }) {
            Entity page = ui(name, tabs.getHandle(), { 0.5f, 0.5f }, { 0.f, 0.f });
            page.getComponent<UIRectComponent>().setFullRect();
            pages.push_back(page.getHandle());
        }
        Entity drop = ui("Zorluk", entt::null, { 0.75f, 0.7f }, { 200.f, 40.f });
        auto& dd = drop.addComponent<UIDropdownComponent>();
        dd.items = "Kolay\nOrta\nZor";
        Entity under = ui("Alttaki", entt::null, { 0.75f, 0.5f }, { 200.f, 120.f });
        under.addComponent<UIButtonComponent>();
        int tabEvent = -1, itemEvent = -1, presses = 0;
        std::string itemText;
        scene.events().on<UITabChanged>([&](const UITabChanged& ev) { tabEvent = ev.index; });
        scene.events().on<UIItemSelected>([&](const UIItemSelected& ev) { itemEvent = ev.index; itemText = ev.text; });
        scene.events().on<UIButtonPressed>([&](const UIButtonPressed&) { ++presses; });
        Input::setGameView({ 0.f, 0.f }, { 800.f, 600.f });
        auto frame = [&](std::initializer_list<SDL_Event> events) {
            UI::layout(reg, { 800.f, 600.f }, 1.f);
            Input::beginFrame();
            for (const SDL_Event& ev : events) Input::processEvent(ev);
            UI::update(scene);
        };
        auto at = [](glm::vec2 ui) {   // UI noktası → pencere noktası (sol üst köken)
            SDL_Event ev{};
            ev.type = SDL_MOUSEMOTION;
            ev.motion.x = static_cast<int>(ui.x);
            ev.motion.y = static_cast<int>(600.f - ui.y);
            return ev;
        };
        auto mouse = [](bool down) {
            SDL_Event ev{};
            ev.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
            ev.button.button = SDL_BUTTON_LEFT;
            return ev;
        };
        auto key = [](SDL_Keycode k, bool down = true) {
            SDL_Event ev{};
            ev.type = down ? SDL_KEYDOWN : SDL_KEYUP;
            ev.key.keysym.sym = k;
            return ev;
        };
        UI::layout(reg, { 800.f, 600.f }, 1.f);
        UI::layout(reg, { 800.f, 600.f }, 1.f);   // sekme ölçüleri ilk yerleşimden
        CHECK(tc.titles.size() == 3 && tc.titles[1] == "Goruntu" && reg.get<UIRectComponent>(pages[0]).shown &&
              !reg.get<UIRectComponent>(pages[1]).shown,
              "tabs take their titles from the pages; only the current page is shown");
        const glm::vec4 t2 = tc.tabRects[2];
        frame({ at({ (t2.x + t2.z) * 0.5f, (t2.y + t2.w) * 0.5f }), mouse(true) });
        frame({ mouse(false) });
        CHECK(tc.current == 2 && tabEvent == 2 && reg.get<UIRectComponent>(pages[2]).shown &&
              !reg.get<UIRectComponent>(pages[0]).shown && reg.get<UIRectComponent>(pages[2]).rectMax.y <= t2.y + 0.01f,
              "clicking a tab switches the page; pages sit below the tab bar");
        UI::focus(reg, tabs.getHandle());
        frame({ key(SDLK_LEFT) });
        frame({ key(SDLK_LEFT, false) });
        CHECK(tc.current == 1, "arrow keys switch tabs when the tab bar has focus");

        const glm::vec2 dropCenter = reg.get<UIRectComponent>(drop.getHandle()).center();
        frame({ at(dropCenter), mouse(true) });
        frame({ mouse(false) });
        CHECK(dd.open && UI::state(reg).openDropdown == drop.getHandle(), "clicking the dropdown opens its list");
        glm::vec2 lmn, lmx;
        float rowH = 0.f;
        UI::dropdownList(reg.get<UIRectComponent>(drop.getHandle()), dd, { 800.f, 600.f }, lmn, lmx, rowH);
        const glm::vec2 row2{ (lmn.x + lmx.x) * 0.5f, lmx.y - 4.f - rowH * 2.5f };
        frame({ at(row2), mouse(true) });
        frame({ mouse(false) });
        CHECK(dd.selected == 2 && itemEvent == 2 && itemText == "Zor" && !dd.open && presses == 0,
              "a row is picked with the mouse; the button under the list is not pressed");
        UI::focus(reg, drop.getHandle());
        frame({ key(SDLK_RETURN) });
        frame({ key(SDLK_RETURN, false), key(SDLK_UP) });
        frame({ key(SDLK_UP, false), key(SDLK_RETURN) });

        frame({ key(SDLK_RETURN, false) });
        CHECK(dd.selected == 1 && !dd.open, "keyboard: Enter opens, arrows move, Enter picks");
        frame({ key(SDLK_RETURN) });
        frame({ key(SDLK_RETURN, false), key(SDLK_ESCAPE) });
        frame({ key(SDLK_ESCAPE, false), at({ 5.f, 5.f }), mouse(true) });
        frame({ mouse(false) });
        CHECK(!dd.open && dd.selected == 1, "Esc closes without picking");
        Input::clearGameView();
        std::string saved;
        SceneSerializer::serializeToString(scene, saved);
        CHECK(saved.find("\"UIDropdown\"") != std::string::npos && saved.find("\"UITabs\"") != std::string::npos,
              "dropdown and tabs are saved");
    }

    std::printf("\n[C1.8d] UI theme\n");
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "myengine_c18d_theme";
        fs::remove_all(dir);
        fs::create_directories(dir);
        const std::string path = (dir / "oyun.theme.json").string();
        UITheme t;
        t.font = "fonts/Tema.ttf";
        t.fontSize = 40.f;
        t.textColor = { 1.f, 0.9f, 0.6f, 1.f };
        t.hasTextColor = true;
        t.accent = { 1.f, 0.5f, 0.f, 1.f };
        t.hasAccent = true;
        t.hasButton = true;
        t.buttonNormal = UIStyle::flat({ 0.5f, 0.1f, 0.1f, 1.f }, 4.f);
        t.buttonHover = UIStyle::flat({ 0.6f, 0.2f, 0.2f, 1.f }, 4.f);
        t.buttonPressed = UIStyle::flat({ 0.3f, 0.0f, 0.0f, 1.f }, 4.f);
        FileUtil::writeFileAtomically(path, UIThemes::toJson(t));
        const UITheme* loaded = UIThemes::load(path);
        CHECK(loaded && loaded->font == t.font && loaded->fontSize == 40.f && loaded->hasAccent && !loaded->hasPanel &&
              loaded->buttonNormal == t.buttonNormal,
              "a theme file round-trips (missing sections stay unset)");

        Scene scene("Tema");
        auto& reg = scene.getRegistry();
        Entity root = scene.createEntity("Kok");
        root.addComponent<UIRectComponent>().setFullRect();
        root.addComponent<UIThemeComponent>().themePath = path;
        Entity label = scene.createEntity("Etiket");
        label.addComponent<UIRectComponent>();
        auto& lc = label.addComponent<UILabelComponent>();
        Hierarchy::setParent(reg, label.getHandle(), root.getHandle());
        Entity button = scene.createEntity("Dugme");
        button.addComponent<UIRectComponent>();
        auto& bc = button.addComponent<UIButtonComponent>();
        bc.textColor = { 0.f, 1.f, 0.f, 1.f };   // kontrolde değiştirilmiş: tema ezmez
        Hierarchy::setParent(reg, button.getHandle(), root.getHandle());
        Entity outside = scene.createEntity("Disarida");
        outside.addComponent<UIRectComponent>();
        outside.addComponent<UILabelComponent>();

        UILabelComponent lt;
        const UILabelComponent& themedLabel = UIThemes::themed(reg, label.getHandle(), lc, lt);
        CHECK(themedLabel.fontPath == "fonts/Tema.ttf" && themedLabel.fontSize == 40.f && themedLabel.color == t.textColor,
              "a child label in its default state takes the theme's font, size and color");
        UIButtonComponent bt;
        const UIButtonComponent& themedButton = UIThemes::themed(reg, button.getHandle(), bc, bt);
        CHECK(themedButton.normal == t.buttonNormal && themedButton.textColor == glm::vec4(0.f, 1.f, 0.f, 1.f) &&
              themedButton.focusColor == t.accent,
              "untouched button styles come from the theme; a changed text color is kept");
        CHECK(!UIThemes::forEntity(reg, outside.getHandle()) && lc.fontPath.empty(),
              "outside the themed branch nothing changes; the component itself is not modified");
        CHECK(std::abs(UI::minimumSize(reg, label.getHandle(), 1.f).y - 40.f) < 0.01f,
              "layout measures with the theme's font size");
        std::string saved;
        SceneSerializer::serializeToString(scene, saved);
        CHECK(saved.find("\"UITheme\"") != std::string::npos && saved.find("oyun.theme.json") != std::string::npos,
              "the theme reference is saved");
        fs::remove_all(dir);
    }

    std::printf("\n[C1.9] Navigation obstacles and local avoidance\n");
    {
        Scene scene("Engel");
        auto& reg = scene.getRegistry();
        for (const glm::vec2 p : { glm::vec2(0.f), glm::vec2(200.f, 0.f), glm::vec2(100.f, 300.f), glm::vec2(100.f, -300.f) }) {
            Entity marker = scene.createEntity("Sinir");
            marker.getComponent<TransformComponent>().position = { p.x, p.y, 0.f };
        }
        Entity wall = scene.createEntity("Duvar");
        wall.getComponent<TransformComponent>().position = { 100.f, 0.f, 0.f };
        auto& ob = wall.addComponent<NavigationObstacleComponent>();
        ob.size = { 20.f, 200.f };
        auto maxAbsY = [](const std::vector<glm::vec2>& path) {
            float m = 0.f;
            for (const glm::vec2& p : path) m = std::max(m, std::abs(p.y));
            return m;
        };
        const std::vector<glm::vec2> around = scene.navigation().findPath({ 0.f, 0.f }, { 200.f, 0.f });
        CHECK(!around.empty() && maxAbsY(around) > 100.f, "a movable obstacle blocks the grid and the path goes around it");
        wall.getComponent<TransformComponent>().position = { 100.f, 1000.f, 0.f };
        CHECK(Navigation::updateObstacles(scene) && !Navigation::updateObstacles(scene),
              "moving the obstacle updates only its cells (nothing to do the second time)");
        const std::vector<glm::vec2> straight = scene.navigation().findPath({ 0.f, 0.f }, { 200.f, 0.f });
        CHECK(straight.size() == 2 && maxAbsY(straight) < 1.f, "after it moves away the path is straight again");

        Entity walker = scene.createEntity("Yuruyen");
        auto& agent = walker.addComponent<NavigationAgentComponent>();
        agent.speed = 60.f;
        agent.navigateTo({ 200.f, 0.f });
        Navigation::updateAgents(scene, 1.f / 60.f);
        CHECK(agent.path.size() == 2, "the agent starts on the straight path");
        wall.getComponent<TransformComponent>().position = { 100.f, 0.f, 0.f };
        Navigation::updateAgents(scene, 1.f / 60.f);
        CHECK(agent.path.size() > 2 && maxAbsY(agent.path) > 100.f, "an obstacle moved onto its path makes the agent re-path");

        // Saf kaçınma: tam karşıdan gelen komşu → sağdan geçer (+x için sağ = -y).
        const glm::vec2 v = Navigation::avoidVelocity({ 0.f, 0.f }, { 100.f, 0.f }, { 100.f, 0.f }, 12.f, 100.f,
                                                      { { { 60.f, 0.f }, { -100.f, 0.f }, 12.f } });
        CHECK(v.y < -1.f && glm::length(v) > 10.f, "head-on: the chosen velocity steers to the right");
        CHECK(Navigation::avoidVelocity({ 0.f, 0.f }, {}, { 50.f, 0.f }, 12.f, 100.f, {}) == glm::vec2(50.f, 0.f),
              "with no neighbours the preferred velocity is kept");
    }
    {
        // İki ajan karşılıklı yürür: kaçınma açıkken iç içe geçmezler ve ikisi de varır.
        auto run = [](bool avoidance) {
            Scene scene("Kacinma");
            auto& reg = scene.getRegistry();
            Entity a = scene.createEntity("A"), b = scene.createEntity("B");
            a.getComponent<TransformComponent>().position = { -200.f, 0.f, 0.f };
            b.getComponent<TransformComponent>().position = { 200.f, 0.f, 0.f };
            for (Entity e : { a, b }) {
                auto& ag = e.addComponent<NavigationAgentComponent>();
                ag.speed = 100.f;
                ag.avoidance = avoidance;
                ag.radius = 12.f;
            }
            a.getComponent<NavigationAgentComponent>().navigateTo({ 200.f, 0.f });
            b.getComponent<NavigationAgentComponent>().navigateTo({ -200.f, 0.f });
            float closest = 1e9f;
            for (int i = 0; i < 600; ++i) {
                Navigation::updateAgents(scene, 1.f / 60.f);
                closest = std::min(closest, glm::distance(Hierarchy::world(reg, a.getHandle()).position,
                                                          Hierarchy::world(reg, b.getHandle()).position));
            }
            const bool arrived = a.getComponent<NavigationAgentComponent>().finished &&
                                 b.getComponent<NavigationAgentComponent>().finished;
            return std::make_pair(closest, arrived);
        };
        const auto off = run(false), on = run(true);
        CHECK(off.first < 5.f, "without avoidance two head-on agents walk through each other");
        CHECK(on.first > 24.f * 0.85f && on.second, "with avoidance they keep apart and both arrive");
        std::printf("    (en yakın: kaçınmasız %.1f px, kaçınmalı %.1f px)\n", off.first, on.first);
    }

    std::printf("\n[C1.10a] Y-sort, light layer masks, 32 lights\n");
    {
        std::vector<Lighting2D::Light> lights(2);
        lights[0].radius = lights[1].radius = 100.f;
        lights[0].position = { 0.f, 0.f };
        lights[1].position = { 50.f, 0.f };
        lights[0].layerMask = 0x0001;   // yalnız katman 0
        lights[0].color = { 1.f, 0.f, 0.f };
        Lighting2D::Frame frame;
        CHECK(Lighting2D::build(lights, {}, glm::vec3(0.2f), frame), "two lights build a frame");
        const LightingUniforms& l0 = Lighting2D::uniformsForLayer(frame, 0);
        const LightingUniforms& l1 = Lighting2D::uniformsForLayer(frame, 1);
        CHECK(&l0 == &frame.uniforms && l0.info.x == 2.f, "a layer every light reaches uses the frame's own uniforms");
        CHECK(&l1 != &frame.uniforms && l1.info.x == 1.f && l1.lights[0].posRadius.x == 50.f,
              "a masked-out light is dropped for that layer (the other keeps its shadow row)");

        std::vector<Lighting2D::Light> many(40);
        for (std::size_t i = 0; i < many.size(); ++i) {
            many[i].radius = 50.f;
            many[i].position = { static_cast<float>(i) * 10.f, 0.f };
        }
        Lighting2D::selectLights(many, { -1000.f, -1000.f, 1000.f, 1000.f });
        CHECK(many.size() == 32 && RHI::kMaxLights == 32, "up to 32 lights reach the shader (was 16)");

        Scene scene("YSort");
        scene.settings().ySortLayers = 0x0004;
        Entity tree = scene.createEntity("Agac");
        auto& sp = tree.addComponent<SpriteComponent>();
        sp.sortOffset = -32.f;
        auto& light = tree.addComponent<Light2DComponent>();
        light.layerMask = 0x00F0;
        std::string saved;
        SceneSerializer::serializeToString(scene, saved);
        Scene back("Geri");
        SceneSerializer::deserializeFromString(back, saved);
        const entt::entity t2 = back.findByTag("Agac");
        CHECK(back.settings().ySortLayers == 0x0004 && back.getRegistry().get<SpriteComponent>(t2).sortOffset == -32.f &&
              back.getRegistry().get<Light2DComponent>(t2).layerMask == 0x00F0,
              "y-sorted layers, sprite sort offset and light layer mask round-trip");
    }

    std::printf("\n[C1.10b] Canvas layer\n");
    {
        Scene scene("Tuval");
        Entity hud = scene.createEntity("HUD");
        auto& c = hud.addComponent<CanvasLayerComponent>();
        c.layer = 3;
        c.followCamera = true;
        Entity icon = scene.createEntity("Ikon");
        icon.addComponent<SpriteComponent>();
        Hierarchy::setParent(scene.getRegistry(), icon.getHandle(), hud.getHandle());
        std::string saved;
        SceneSerializer::serializeToString(scene, saved);
        Scene back("Geri");
        SceneSerializer::deserializeFromString(back, saved);
        const auto* bc = back.getRegistry().try_get<CanvasLayerComponent>(back.findByTag("HUD"));
        CHECK(bc && bc->layer == 3 && bc->followCamera && Hierarchy::children(back.getRegistry(), back.findByTag("HUD")).size() == 1,
              "a canvas layer and its children round-trip");
    }

    std::printf("\n[C1.10c] Path2D\n");
    {
        Path2DComponent path;
        path.points = { { 0.f, 0.f }, { 100.f, 0.f }, { 100.f, 50.f } };
        glm::vec2 p, t;
        const float len = PathMath::bake(path);
        PathMath::sample(path, 125.f, p, t);
        CHECK(std::abs(len - 150.f) < 1e-3f && glm::distance(p, glm::vec2(100.f, 25.f)) < 1e-3f &&
              glm::distance(t, glm::vec2(0.f, 1.f)) < 1e-3f, "a straight path has the right length, point and tangent");
        path.closed = true;
        const float closedLen = PathMath::bake(path);
        path.smooth = true;
        PathMath::bake(path);
        bool through = path.baked.size() == 3 * 16 + 1;
        for (std::size_t i = 0; i < path.points.size() && through; ++i)
            through = glm::distance(path.baked[i * 16], path.points[i]) < 1e-3f;
        CHECK(std::abs(closedLen - (150.f + std::sqrt(100.f * 100.f + 50.f * 50.f))) < 1e-2f && through,
              "a closed path adds the closing segment; a smooth one passes through every point");
    }
    {
        Scene scene("Yol");
        auto& reg = scene.getRegistry();
        Entity rail = scene.createEntity("Ray");
        rail.getComponent<TransformComponent>().position = { 500.f, 0.f, 0.f };
        rail.addComponent<Path2DComponent>().points = { { 0.f, 0.f }, { 100.f, 0.f } };
        auto follower = [&](const char* name, float speed, PathFollow2DComponent::EndMode mode) {
            Entity e = scene.createChild(rail.getHandle(), name);
            auto& f = e.addComponent<PathFollow2DComponent>();
            f.speed = speed;
            f.endMode = mode;
            return e;
        };
        using EndMode = PathFollow2DComponent::EndMode;
        Entity loop = follower("Tur", 60.f, EndMode::Loop);
        Entity bounce = follower("Gidip", 100.f, EndMode::PingPong);
        Entity stop = follower("Dur", 80.f, EndMode::Stop);
        for (int i = 0; i < 90; ++i) scene.onUpdate(1.f / 60.f);   // 1.5 sn
        const auto& lf = loop.getComponent<PathFollow2DComponent>();
        const auto& bf = bounce.getComponent<PathFollow2DComponent>();
        const auto& sf = stop.getComponent<PathFollow2DComponent>();
        CHECK(std::abs(lf.progress - 90.f) < 0.1f && std::abs(loop.getComponent<TransformComponent>().position.x - 90.f) < 0.1f,
              "a follower walks along its parent's path in local space");
        CHECK(std::abs(bf.progress - 50.f) < 0.1f && bf.direction < 0.f, "ping-pong turns back at the end");
        CHECK(sf.finished && sf.progress == 100.f && std::abs(Hierarchy::world(reg, stop.getHandle()).position.x - 600.f) < 0.1f,
              "stop mode halts at the end and reports finished");
        for (int i = 0; i < 60; ++i) scene.onUpdate(1.f / 60.f);
        CHECK(std::abs(lf.progress - 50.f) < 0.1f, "loop mode wraps past the end");

        // Adla seçilen yol: dünya uzayı; dik kayma ve yöne dönme.
        Entity tower = scene.createEntity("Kule");
        tower.getComponent<TransformComponent>().position = { 0.f, 300.f, 0.f };
        tower.addComponent<Path2DComponent>().points = { { 0.f, 0.f }, { 0.f, 100.f } };
        Entity lift = scene.createEntity("Asansor");
        auto& f = lift.addComponent<PathFollow2DComponent>();
        f.path = "Kule";
        f.progress = 40.f;
        f.offset = { 0.f, 10.f };
        f.rotate = true;
        scene.onUpdate(1.f / 60.f);
        const auto w = Hierarchy::world(reg, lift.getHandle());
        CHECK(glm::distance(w.position, glm::vec2(-10.f, 340.f)) < 1e-3f && std::abs(w.rotationDegrees() - 90.f) < 1e-3f,
              "a follower can use a path by name (world space), with side offset and rotation");
        f.progress = 1000.f;
        f.endMode = EndMode::Stop;
        scene.onUpdate(1.f / 60.f);
        CHECK(f.progress == 100.f && !f.finished, "a script-driven follower is clamped to the path");

        std::string saved;
        SceneSerializer::serializeToString(scene, saved);
        Scene back("Geri");
        SceneSerializer::deserializeFromString(back, saved);
        const auto* bp = back.getRegistry().try_get<Path2DComponent>(back.findByTag("Kule"));
        const auto* bl = back.getRegistry().try_get<PathFollow2DComponent>(back.findByTag("Asansor"));
        CHECK(bp && bp->points.size() == 2 && bp->points[1].y == 100.f && bl && bl->path == "Kule" && bl->rotate &&
              bl->offset.y == 10.f && bl->endMode == EndMode::Stop && bl->progress == 100.f,
              "a path and its follower round-trip");
    }
    {   // Yolu izleyen kinematik platform üstündeki kutuyu taşır.
        Scene scene("Platform");
        Entity rail = scene.createEntity("Ray");
        rail.addComponent<Path2DComponent>().points = { { 0.f, 0.f }, { 400.f, 0.f } };
        Entity platform = scene.createChild(rail.getHandle(), "Platform");
        platform.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Kinematic;
        platform.addComponent<BoxColliderComponent>().size = { 200.f, 20.f };
        auto& pf = platform.addComponent<PathFollow2DComponent>();
        pf.endMode = PathFollow2DComponent::EndMode::Stop;
        Entity box = scene.createEntity("Kutu");
        box.getComponent<TransformComponent>().position = { 0.f, 21.f, 0.f };
        box.addComponent<RigidBodyComponent>();
        box.addComponent<BoxColliderComponent>().size = { 20.f, 20.f };
        scene.enablePhysics({ 0.f, -800.f });
        for (int i = 0; i < 30; ++i) scene.onUpdate(1.f / 60.f);   // oturur
        const float startX = box.getComponent<TransformComponent>().position.x;
        pf.speed = 60.f;
        for (int i = 0; i < 120; ++i) scene.onUpdate(1.f / 60.f);
        const float moved = box.getComponent<TransformComponent>().position.x - startX;
        CHECK(moved > 100.f && moved < 130.f, "a kinematic platform following a path carries what stands on it");
    }

    std::printf("\n[C1.10d] SubViewport\n");
    {
        CHECK(AssetManager::isVirtualPath("viewport:Mini Harita") && !AssetManager::isVirtualPath("C:/oyun/a.png") &&
              !AssetManager::isVirtualPath("art/a.png") && !AssetManager::isVirtualPath("art/x:y.png"),
              "virtual texture paths are told apart from files (Windows drives too)");
        CHECK(AssetManager::loadTexture("viewport:Yok") == 0 && !AssetManager::hasTexture("viewport:Yok"),
              "an unregistered virtual texture resolves to 0 without loading a file");
        AssetManager::setVirtualTexture("viewport:Test", 77);
        const bool found = AssetManager::loadTexture("viewport:Test") == 77 && AssetManager::virtualTextureCount() == 1;
        AssetManager::removeVirtualTexture("viewport:Test", 78);   // başka sahibin kaydı: dokunulmaz
        const bool kept = AssetManager::getTexture("viewport:Test") == 77;
        AssetManager::removeVirtualTexture("viewport:Test", 77);
        CHECK(found && kept && AssetManager::virtualTextureCount() == 0,
              "a virtual texture is registered and removed only by its owner");

        Scene scene("Alt");
        Entity view = scene.createEntity("Mini");
        auto& v = view.addComponent<SubViewportComponent>();
        v.width = 200;
        v.height = 100;
        v.camera = "Kamera 2";
        v.update = SubViewportComponent::Update::Once;
        v.background = SubViewportComponent::Background::Transparent;
        v.drawUI = true;
        Entity copy = scene.createEntity("Kopya");
        copy.addComponent<SubViewportComponent>() = v;
        std::string saved;
        SceneSerializer::serializeToString(scene, saved);
        Scene back("Geri");
        SceneSerializer::deserializeFromString(back, saved);
        const auto* bv = back.getRegistry().try_get<SubViewportComponent>(back.findByTag("Mini"));
        CHECK(bv && bv->width == 200 && bv->height == 100 && bv->camera == "Kamera 2" &&
              bv->update == SubViewportComponent::Update::Once &&
              bv->background == SubViewportComponent::Background::Transparent && bv->drawUI && !bv->postEffects,
              "a sub-viewport round-trips");
        CHECK(!copy.getComponent<SubViewportComponent>().runtime.ptr, "a copied sub-viewport does not share the target");
        scene.onUpdate(1.f / 60.f);   // cihaz yok: çizim atlanır, çökme olmaz
    }

    std::printf("\n[C1.11] Input\n");
    {
        using InputMap::Binding;
        auto keyBinding = [](SDL_Keycode k) { Binding b; b.kind = Binding::Kind::Key; b.code = static_cast<int>(k); return b; };
        const InputMap::Snapshot before = InputMap::snapshot();
        InputMap::clearAll();
        InputMap::bindKey("jump", SDLK_SPACE);
        InputMap::bindPadButton("jump", SDL_CONTROLLER_BUTTON_A);
        InputMap::bindKey("fire", SDLK_x);
        InputMap::setDefaults();
        const auto removed = InputMap::rebind("jump", keyBinding(SDLK_x));
        const auto jumpKeys = InputMap::bindingsFor("jump", InputMap::Device::KeyboardMouse);
        CHECK(jumpKeys.size() == 1 && jumpKeys[0].code == SDLK_x &&
              InputMap::bindingsFor("jump", InputMap::Device::Gamepad).size() == 1 &&
              removed.size() == 1 && removed[0] == "fire" && InputMap::bindingsOf("fire")->empty(),
              "rebind replaces the keyboard binding, keeps the pad one and frees the key elsewhere");
        const std::string overrides = InputMap::overridesToJson();
        CHECK(!InputMap::isDefault("jump") && overrides.find("\"jump\"") != std::string::npos &&
              overrides.find("\"fire\"") != std::string::npos, "only changed actions are written as overrides");
        InputMap::resetToDefaults();
        const bool reset = InputMap::isDefault("jump") && InputMap::isDefault("fire") && InputMap::overridesToJson().empty();
        CHECK(reset && InputMap::applyOverrides(overrides) &&
              InputMap::bindingsFor("jump", InputMap::Device::KeyboardMouse)[0].code == SDLK_x,
              "reset returns to the defaults; overrides apply back");

        // Kalıcılık: kayıt klasöründe player.input.json, sonraki açılışta uygulanır.
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "myengine_player_input";
        fs::remove_all(dir);
        const fs::path oldSaveDir = GameData::saveDirectory();
        GameData::setSaveDirectory(dir);
        auto projectBindings = [] {
            InputMap::clearAll();
            InputMap::bindKey("jump", SDLK_SPACE);
            InputMap::bindKey("fire", SDLK_x);
        };
        projectBindings();
        PlayerInput::begin();
        InputMap::rebind("jump", keyBinding(SDLK_k));
        PlayerInput::flush();
        const bool written = fs::exists(dir / "player.input.json");
        projectBindings();   // oyun yeniden açıldı
        PlayerInput::begin();
        const bool restored = InputMap::bindingsOf("jump")->front().code == SDLK_k &&
                              InputMap::bindingsOf("fire")->front().code == SDLK_x;
        InputMap::resetToDefaults();
        PlayerInput::flush();
        CHECK(written && restored && !fs::exists(dir / "player.input.json"),
              "the player's bindings persist in the save folder; back to defaults removes the file");
        GameData::setSaveDirectory(oldSaveDir);
        PlayerInput::begin();   // kayıt klasörü yok: etkisiz
        fs::remove_all(dir);

        // Tuş yakalama ve ekran düğmesi (sanal eylem).
        Input::beginFrame();
        SDL_Event kev{};
        kev.type = SDL_KEYDOWN;
        kev.key.keysym.sym = SDLK_k;
        Input::processEvent(kev);
        Binding caught;
        const bool gotKey = Input::pressedBinding(caught) && caught.kind == Binding::Kind::Key && caught.code == SDLK_k;
        kev.type = SDL_KEYUP;
        Input::processEvent(kev);
        Input::beginFrame();
        CHECK(gotKey && !Input::pressedBinding(caught), "pressedBinding reports the key pressed this frame only");
        Input::setVirtualAction("fire", 1.f);
        const bool vPressed = Input::isActionHeld("fire") && Input::isActionPressed("fire");
        Input::beginFrame();
        const bool vHeld = Input::isActionHeld("fire") && !Input::isActionPressed("fire");
        Input::setVirtualAction("fire", 0.f);
        CHECK(vPressed && vHeld && Input::isActionReleased("fire"), "a virtual action has pressed/held/released edges");
        Input::beginFrame();

        // Dokunma: pencere noktası ve oyun görünümü koordinatı.
        Input::setWindowSize({ 800.f, 600.f });
        Input::setGameView({ 0.f, 0.f }, { 800.f, 600.f });
        SDL_Event fev{};
        fev.type = SDL_FINGERDOWN;
        fev.tfinger.fingerId = 7;
        fev.tfinger.x = 0.25f;
        fev.tfinger.y = 0.5f;
        Input::processEvent(fev);
        const Input::Touch t0 = Input::touch(0);
        const glm::vec2 g0 = Input::getGameTouch(0);
        CHECK(Input::touchCount() == 1 && t0.pressed && t0.id == 7 && glm::distance(t0.position, glm::vec2(200.f, 300.f)) < 1e-3f &&
              glm::distance(g0, glm::vec2(0.25f, 0.5f)) < 1e-3f, "a finger is reported in window and game coordinates");

        // Ekran düğmesi: parmak üstündeyken eylem basılı (fare değil).
        Scene scene("Dokunmatik");
        auto& reg = scene.getRegistry();
        Entity pad = scene.createEntity("Ates");
        pad.addComponent<UIRectComponent>().setAnchored({ 0.25f, 0.5f }, { 100.f, 100.f });
        pad.addComponent<UIButtonComponent>().action = "fire";
        UI::layout(reg, { 800.f, 600.f }, 1.f);
        UI::update(scene);
        const bool touchHeld = Input::isActionHeld("fire") && pad.getComponent<UIButtonComponent>().held;
        Input::beginFrame();
        fev.type = SDL_FINGERUP;
        Input::processEvent(fev);
        UI::layout(reg, { 800.f, 600.f }, 1.f);
        UI::update(scene);
        CHECK(touchHeld && !Input::isActionHeld("fire") && Input::isActionReleased("fire"),
              "a button with an input action holds it while a finger is on it");
        Input::beginFrame();
        CHECK(Input::touchCount() == 0, "a lifted finger leaves the list after one frame");
        InputMap::restore(before);
        Input::clearGameView();
    }

    std::printf("\n[C1.12] Save v2\n");
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "myengine_save_v2";
        fs::remove_all(dir);
        auto session = GameData::beginSession(dir);
        GameData::setVersion(2);
        GameData::setInt("can", 5);
        const std::uint64_t g0 = GameData::generation();
        CHECK(GameData::save("v") && GameData::saveVersion("v") == 2 && GameData::load("v") &&
              GameData::loadedVersion() == 2 && GameData::generation() > g0,
              "a save carries the game's save version; loading bumps the store generation");
        std::ofstream(dir / "eski.json") << R"({"format":1,"values":{"hp":{"i":3}}})";
        CHECK(GameData::saveVersion("eski") == 0 && GameData::load("eski") && GameData::loadedVersion() == 0 &&
              GameData::getInt("hp") == 3, "an old save without a version loads as version 0");
        GameData::clear();

        // Kalıcı nesneler: sahne kapanınca durumları yazılır, yeniden açılınca konur.
        struct Fake : NativeScriptComponent::ScriptBase {
            int hp = 3;
            void properties(ScriptProperties& p) override { p.add("hp", hp); }
        };
        Fake fake;
        auto build = [](Scene& scene) {
            auto persist = [&](const char* name) {
                Entity e = scene.createEntity(name);
                e.addComponent<PersistComponent>();
                return e;
            };
            persist("Sandik");
            persist("Altin");
            Entity door = persist("Kapi");
            door.addComponent<SpriteComponent>();
            auto& dp = door.getComponent<PersistComponent>();
            dp.transform = false;
            dp.components = "Sprite, Script";
            door.addComponent<NativeScriptComponent>().scriptName = "Kapi";
            Entity group = scene.createEntity("Grup");
            Entity inner = scene.createChild(group.getHandle(), "Ic");
            inner.addComponent<PersistComponent>();
        };
        auto pos = [](Scene& scene, const char* name) {
            const entt::entity e = scene.findByTag(name);
            return e == entt::null ? glm::vec3(-1.f) : scene.getRegistry().get<TransformComponent>(e).position;
        };
        {
            Scene scene("Bolum");
            build(scene);
            scene.onUpdate(1.f / 60.f);
            auto& reg = scene.getRegistry();
            reg.get<TransformComponent>(scene.findByTag("Sandik")).position = { 50.f, 0.f, 0.f };
            reg.get<TransformComponent>(scene.findByTag("Ic")).position = { 7.f, 0.f, 0.f };
            reg.get<SpriteComponent>(scene.findByTag("Kapi")).color = { 1.f, 0.f, 0.f, 1.f };
            reg.get<NativeScriptComponent>(scene.findByTag("Kapi")).instance = &fake;
            fake.hp = 9;   // oyunda değişen script değeri
            scene.destroyEntity(Entity(scene.findByTag("Altin"), &scene));
            scene.onUpdate(1.f / 60.f);
            Persist::captureAll();   // GameData::save'in yaptığı: çalışan script'in değeri okunur
            reg.get<NativeScriptComponent>(scene.findByTag("Kapi")).instance = nullptr;   // sahne silmesin
            fake.hp = 0;
        }
        CHECK(GameData::getString("persist:Bolum/Altin").find("removed") != std::string::npos &&
              !GameData::getString("persist:Bolum/Grup/Ic").empty(),
              "closing the scene writes persistent objects (ids are tree paths); a destroyed one is marked removed");
        {
            Scene scene("Bolum");
            build(scene);
            auto& reg = scene.getRegistry();
            reg.get<NativeScriptComponent>(scene.findByTag("Kapi")).instance = &fake;
            scene.onUpdate(1.f / 60.f);
            CHECK(pos(scene, "Sandik").x == 50.f && pos(scene, "Ic").x == 7.f && scene.findByTag("Altin") == entt::null &&
                  reg.get<SpriteComponent>(scene.findByTag("Kapi")).color.g == 0.f && fake.hp == 9,
                  "reopening the scene restores moved objects, chosen components and script values; removed ones stay gone");
            reg.get<NativeScriptComponent>(scene.findByTag("Kapi")).instance = nullptr;
            GameData::save("p");
            reg.get<TransformComponent>(scene.findByTag("Sandik")).position = { 99.f, 0.f, 0.f };
            GameData::load("p");   // açık sahne kapanırken yüklenen kaydın üstüne yazmamalı
        }
        {
            Scene scene("Bolum");
            build(scene);
            scene.onUpdate(1.f / 60.f);
            CHECK(pos(scene, "Sandik").x == 50.f, "after loading, the closing scene does not overwrite the loaded state");
        }
        GameData::clear();
        {
            Scene scene("Bolum");
            build(scene);
            scene.onUpdate(1.f / 60.f);
            CHECK(pos(scene, "Sandik").x == 0.f && scene.findByTag("Altin") != entt::null,
                  "a new game (GameData::clear) starts persistent objects fresh");
        }
        session.end();
        fs::remove_all(dir);
    }

    std::printf("\n[A7] Editor\n");
    {   // B10c: sahne görünümünde seçim (saf işlev).
        Scene scene("Secim");
        auto& reg = scene.getRegistry();
        auto sprite = [&](const char* name, glm::vec2 at, glm::vec2 size, int layer, float angle = 0.f) {
            Entity e = scene.createEntity(name);
            auto& t = e.getComponent<TransformComponent>();
            t.position = { at.x, at.y, 0.f };
            t.rotation.z = angle;
            auto& sp = e.addComponent<SpriteComponent>();
            sp.size = size;
            sp.layer = layer;
            return e.getHandle();
        };
        const entt::entity ground = sprite("Zemin", { 0.f, 0.f }, { 1000.f, 100.f }, 0);
        const entt::entity coin = sprite("Altin", { 0.f, 0.f }, { 20.f, 20.f }, 0);
        const entt::entity sign = sprite("Tabela", { 200.f, 0.f }, { 200.f, 40.f }, 5);
        const entt::entity beam = sprite("Kiris", { -300.f, 0.f }, { 100.f, 10.f }, 1, 90.f);
        Entity cam = scene.createEntity("Kamera");
        cam.getComponent<TransformComponent>().position = { 0.f, 400.f, 0.f };
        cam.addComponent<CameraComponent>();
        const glm::vec2 view{ 800.f, 600.f };
        auto at = [&](glm::vec2 p) { return Picking::pick(reg, p, { -1.f, -1.f }, view, 12.f); };
        CHECK(at({ 0.f, 0.f }) == coin, "on equal layers the smaller object wins (coin over ground)");
        CHECK(at({ 150.f, 0.f }) == sign, "a higher draw layer wins over a lower one");
        CHECK(at({ 400.f, 0.f }) == ground, "the ground is picked where nothing covers it");
        CHECK(at({ -300.f, 40.f }) == beam && at({ -260.f, 20.f }) == ground,
              "a rotated sprite is hit inside its rotated box only");
        CHECK(at({ 5.f, 405.f }) == cam.getHandle() && at({ 30.f, 430.f }) == entt::null,
              "an invisible object is picked by its marker radius");
    }
    {   // C2.1: çoklu seçim modeli ve kutu seçimi.
        Scene scene("Coklu");
        auto& reg = scene.getRegistry();
        auto box = [&](const char* name, glm::vec2 at, entt::entity parent = entt::null) {
            Entity e = parent == entt::null ? scene.createEntity(name) : scene.createChild(parent, name);
            e.getComponent<TransformComponent>().position = { at.x, at.y, 0.f };
            e.addComponent<SpriteComponent>().size = { 20.f, 20.f };
            return e.getHandle();
        };
        const entt::entity a = box("A", { 0.f, 0.f }), b = box("B", { 100.f, 0.f }), c = box("C", { 300.f, 0.f });
        const entt::entity child = box("Cocuk", { 10.f, 0.f }, a);
        Selection sel;
        entt::entity primary = a;
        sel.sync(primary, reg);
        sel.add(primary, b);
        sel.add(primary, child);
        CHECK(sel.size() == 3 && primary == child && sel.contains(a) && sel.roots(reg).size() == 2,
              "selection adds with the last as primary; roots skip children of selected parents");
        primary = c;   // başka kod birincili değiştirdi
        sel.sync(primary, reg);
        CHECK(sel.size() == 1 && sel.contains(c), "setting an unselected primary makes the selection single");
        sel.set(primary, { a, b });
        sel.toggle(primary, b);
        CHECK(sel.size() == 1 && primary == a, "toggling the primary off moves primary to the remaining one");
        sel.set(primary, { a, b });
        scene.destroyEntity(Entity(a, &scene));   // birincil silindi
        sel.sync(primary, reg);
        const bool kept = primary == b && sel.size() == 1;
        primary = entt::null;   // elle boşaltıldı
        sel.sync(primary, reg);
        CHECK(kept && sel.size() == 0, "a destroyed primary falls back to the rest; clearing it clears the selection");
        const auto inside = Picking::pickBox(reg, { 80.f, -50.f }, { 320.f, 50.f });
        CHECK(inside.size() == 2 && std::find(inside.begin(), inside.end(), b) != inside.end() &&
              std::find(inside.begin(), inside.end(), c) != inside.end(),
              "box selection takes the objects it touches");
    }
    {   // C2.2: pano — dünya konumuyla kopyala, başka sahneye yapıştır.
        Scene from("Kaynak");
        auto& reg = from.getRegistry();
        Entity parent = from.createEntity("Ebeveyn");
        parent.getComponent<TransformComponent>().position = { 100.f, 50.f, 0.f };
        Entity item = from.createChild(parent.getHandle(), "Kutu");
        item.getComponent<TransformComponent>().position = { 10.f, 0.f, 0.f };
        from.createChild(item.getHandle(), "Ic");
        Entity cam = from.createEntity("Kamera");
        cam.addComponent<CameraComponent>().primary = true;
        const std::string text = SceneSerializer::copyEntities(from, { item.getHandle(), cam.getHandle() });
        CHECK(SceneSerializer::isClipboardText(text) && !SceneSerializer::isClipboardText("{\"entities\":[]}") &&
              !SceneSerializer::isClipboardText("merhaba"), "clipboard text is recognised by its marker");
        Scene to("Hedef");
        Entity other = to.createEntity("Kamera");
        other.addComponent<CameraComponent>().primary = true;
        to.createEntity("Kutu");
        const auto pasted = SceneSerializer::pasteEntities(to, text);
        auto& treg = to.getRegistry();
        const entt::entity box = pasted.empty() ? entt::null : pasted[0];
        CHECK(pasted.size() == 2 && treg.valid(box) && treg.get<TagComponent>(box).name == "Kutu 2" &&
              glm::distance(Hierarchy::world(treg, box).position, glm::vec2(110.f, 50.f)) < 1e-3f &&
              Hierarchy::children(treg, box).size() == 1 && !treg.get<CameraComponent>(pasted[1]).primary,
              "pasting keeps world position and children, makes names unique and avoids a second primary camera");
        (void)reg;
    }
    {   // C2.4: arama çekirdeği — bul/değiştir, bulanık eşleşme, dosyalarda ara.
        const std::string text = "int hiz = 3;\nfloat Hiz2 = hiz * 2;\n// hizli\n";
        const auto all = TextSearch::findAll(text, "hiz", false);
        const auto exact = TextSearch::findAll(text, "hiz", true, /*wholeWord=*/true);
        CHECK(all.size() == 4 && all[1].line == 2 && all[1].column == 7 && exact.size() == 2 &&
              exact[1].line == 2 && exact[1].column == 14, "find reports line/column; case and whole-word filters work");
        CHECK(TextSearch::nearest(all, 13, true) == 1 && TextSearch::nearest(all, 0, false) == 3,
              "find next/previous wraps around");
        int replaced = 0;
        const std::string out = TextSearch::replaceAll(text, "hiz", "speed", true, true, &replaced);
        CHECK(replaced == 2 && out.find("int speed = 3;") == 0 && out.find("Hiz2 = speed * 2") != std::string::npos &&
              out.find("hizli") != std::string::npos, "replace all honours whole words");
        const int good = TextSearch::fuzzyScore("plyr", "Scripts/Player.cpp");
        const int weaker = TextSearch::fuzzyScore("plyr", "art/palyaco_yaratik.png");
        CHECK(good > weaker && weaker >= 0 && TextSearch::fuzzyScore("xyz", "Player.cpp") < 0 &&
              TextSearch::fuzzyScore("lev", "Level1.json") > TextSearch::fuzzyScore("lev", "art/yellow.png"),
              "fuzzy score prefers file-name and word-start matches");
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "myengine_textsearch";
        fs::remove_all(dir);
        fs::create_directories(dir / "Scripts");
        fs::create_directories(dir / ".myengine");
        std::ofstream(dir / "Scripts" / "Oyuncu.cpp", std::ios::binary) << "void f() {\r\n    zipla();\r\n}\r\n";
        std::ofstream(dir / ".myengine" / "gizli.cpp") << "zipla();\n";
        std::ofstream(dir / "resim.png") << "zipla";
        const auto files = TextSearch::listProjectFiles(dir);
        const auto hits = TextSearch::searchFiles(dir, "zipla", true);
        CHECK(files.size() == 2 && hits.size() == 1 && hits[0].path == "Scripts/Oyuncu.cpp" && hits[0].line == 2 &&
              hits[0].snippet == "zipla();", "find in files skips hidden folders and non-text files");
        fs::remove_all(dir);
    }
    {   // C2.5: varlık yeniden adlandırma / taşıma — yan dosyalar ve başvurular.
        namespace fs = std::filesystem;
        using AssetRefactor::Move;
        std::string text = R"({"texture": "art/a.png", "name": "art", "other": "art/a.png.bak", "tex2": "art/b.png"})";
        CHECK(AssetRefactor::rewrite(text, Move{ "art/a.png", "gorsel/a.png", false }) == 1 &&
              text.find("\"gorsel/a.png\"") != std::string::npos && text.find("art/a.png.bak") != std::string::npos,
              "a file move rewrites only the exact quoted path");
        CHECK(AssetRefactor::rewrite(text, Move{ "art", "resim", true }) == 2 &&
              text.find("\"name\": \"art\"") != std::string::npos && text.find("\"resim/b.png\"") != std::string::npos,
              "a folder move rewrites path prefixes but not a bare name");
        CHECK(AssetRefactor::remap("art/x/y.png", Move{ "art", "resim", true }) == "resim/x/y.png" &&
              AssetRefactor::remap("artist.png", Move{ "art", "resim", true }).empty() &&
              AssetRefactor::remap("a.png", Move{ "a.png", "b.png", false }) == "b.png",
              "remap follows moved files and folder contents only");

        const fs::path dir = fs::temp_directory_path() / "myengine_asset_refactor";
        fs::remove_all(dir);
        fs::create_directories(dir / "art");
        fs::create_directories(dir / "prefabs");
        fs::create_directories(dir / "Scripts");
        std::ofstream(dir / "art" / "tiles.png") << "png";
        std::ofstream(dir / "art" / "tiles.png.meta") << R"({"format": 1, "uuid": "abc"})";
        std::ofstream(dir / "art" / "tiles.tileset.json") << R"({"terrains": []})";
        std::ofstream(dir / "Level.json") << R"({"entities": [{"Sprite": {"texture": "art/tiles.png"}}, {"Prefab": "prefabs/p.prefab.json"}]})";
        std::ofstream(dir / "prefabs" / "p.prefab.json") << R"({"entities": [{"Sprite": {"texture": "art/tiles.png"}}]})";
        std::ofstream(dir / "Scripts" / "S.cpp") << "spawn(\"prefabs/p.prefab.json\"); load(\"art/tiles.png\");\n";
        std::ofstream(dir / "project.json") << R"({"startScene": "Level.json"})";
        const auto read = [&](const fs::path& p) { std::string t; FileUtil::readFile(p, t); return t; };

        const auto refs = AssetRefactor::findReferences(dir, "art/tiles.png", false);
        CHECK(refs.size() == 3 && AssetRefactor::totalReferences(refs) == 3, "references are counted across scenes, prefabs and scripts");
        CHECK(AssetRefactor::sidecars(dir, "art/tiles.png").size() == 2, "the meta and tileset sidecars are found");
        auto r = AssetRefactor::move(dir, Move{ "art/tiles.png", "art/cave.png", false }, true);
        CHECK(r.ok && r.references == 3 && r.rewritten.size() == 3 && r.moved.size() == 3 &&
              fs::exists(dir / "art" / "cave.png") && fs::exists(dir / "art" / "cave.png.meta") &&
              fs::exists(dir / "art" / "cave.tileset.json") && !fs::exists(dir / "art" / "tiles.png.meta") &&
              read(dir / "Level.json").find("art/cave.png") != std::string::npos &&
              read(dir / "Scripts" / "S.cpp").find("load(\"art/cave.png\")") != std::string::npos,
              "renaming moves the sidecars and rewrites every reference");
        std::ofstream(dir / "art" / "other.png") << "png";
        CHECK(!AssetRefactor::move(dir, Move{ "art/other.png", "art/cave.png", false }, true).ok &&
              !AssetRefactor::move(dir, Move{ "art", "art/inner", true }, true).ok &&
              !AssetRefactor::move(dir, Move{ "art/other.png", "../disari.png", false }, true).ok &&
              fs::exists(dir / "art" / "other.png"),
              "an existing target, a folder into itself or a path outside the project is refused untouched");
        r = AssetRefactor::move(dir, Move{ "prefabs", "objects/prefabs", true }, true);
        CHECK(!r.ok, "a move into a missing folder is refused");
        fs::create_directories(dir / "objects");
        r = AssetRefactor::move(dir, Move{ "prefabs", "objects/prefabs", true }, true);
        CHECK(r.ok && r.references == 2 && fs::exists(dir / "objects" / "prefabs" / "p.prefab.json") &&
              read(dir / "Level.json").find("\"objects/prefabs/p.prefab.json\"") != std::string::npos &&
              read(dir / "Scripts" / "S.cpp").find("spawn(\"objects/prefabs/p.prefab.json\")") != std::string::npos,
              "moving a folder rewrites references to everything inside it");
        r = AssetRefactor::move(dir, Move{ "Level.json", "Bolum.json", false }, false);
        CHECK(r.ok && r.references == 0 && read(dir / "project.json").find("Level.json") != std::string::npos,
              "references stay untouched when updating them is turned off");
        r = AssetRefactor::move(dir, Move{ "Bolum.json", "bolum.json", false }, true);
        CHECK(r.ok && read(dir / "project.json").find("Level.json") != std::string::npos,
              "a case-only rename is allowed");

        auto scene = std::make_shared<Scene>("Gecmis");
        scene->createEntity("Kutu").addComponent<SpriteComponent>().texturePath = "art/tiles.png";
        EditorHistory history;
        history.reset(*scene);
        history.rewriteAll([](std::string& snap) { AssetRefactor::rewrite(snap, Move{ "art/tiles.png", "art/cave.png", false }); });
        scene->getRegistry().view<SpriteComponent>().each([](SpriteComponent& sprite) { sprite.texturePath = "art/cave.png"; });
        CHECK(!history.push(*scene) && history.atSaved(),
              "rewritten history matches the patched scene, so it stays clean");
        fs::remove_all(dir);
    }
    {   // C2.6: geçmiş etiketleri ve adıma atlama.
        auto scene = std::make_shared<Scene>("Gecmis");
        auto& reg = scene->getRegistry();
        Entity box = scene->createEntity("Kutu");
        Entity lamp = scene->createEntity("Lamba");
        EditorHistory history;
        history.reset(*scene);
        const auto last = [&] { return history.step(history.currentStep()).label; };
        CHECK(history.stepCount() == 1 && history.step(0).label == "Açılış", "the base step is labelled");
        box.getComponent<TransformComponent>().position.x = 40.f;
        history.push(*scene);
        CHECK(last() == "Kutu · Dönüşüm", "a single edit names the object and the component");
        Entity coin = scene->createEntity("Coin");
        Entity glow = scene->createEntity("Parlama");
        Hierarchy::setParent(reg, glow.getHandle(), coin.getHandle());
        history.push(*scene);
        CHECK(last() == "Eklendi: Coin", "a new subtree counts as one object");
        scene->destroyEntity(coin);
        history.push(*scene);
        CHECK(last() == "Silindi: Coin", "a removed subtree counts as one object");
        box.getComponent<TagComponent>().name = "Sandık";
        history.push(*scene);
        CHECK(last() == "Yeniden adlandırıldı: Kutu → Sandık", "a rename is recognised");
        box.getComponent<TransformComponent>().scale.x = 2.f;
        lamp.getComponent<TransformComponent>().scale.x = 2.f;
        history.push(*scene);
        CHECK(last() == "2 nesne · Dönüşüm", "a group edit names the shared component");
        const std::size_t top = history.currentStep();
        CHECK(history.jump(scene, 1) && history.currentStep() == 1 && history.stepCount() == top + 1 &&
              scene->getRegistry().view<TagComponent>().size() == 2,
              "jumping back restores that step and keeps later steps for redo");
        CHECK(history.jump(scene, top) && history.currentStep() == top && history.step(top).label == "2 nesne · Dönüşüm",
              "jumping forward redoes every step in between");
        history.jump(scene, 2);
        Entity extra = scene->createEntity("Yeni");
        (void)extra;
        history.push(*scene);
        CHECK(history.stepCount() == 4 && last() == "Eklendi: Yeni", "a new edit after jumping back drops the redo steps");
    }
    {   // C2.7: hizalama ve cetvel adımı.
        using Snapping::Box;
        const Box moving{ { 0.f, 0.f }, { 10.f, 10.f } };
        const std::vector<Box> targets = { Box{ { 13.f, 50.f }, { 30.f, 60.f } } };
        auto r = Snapping::align(moving, targets, {}, 4.f);
        CHECK(r.lines.size() == 1 && r.lines[0].vertical && r.lines[0].at == 13.f && r.offset.x == 3.f && r.offset.y == 0.f,
              "a nearby edge pulls the moving box onto it");
        r = Snapping::align(moving, targets, {}, 2.f);
        CHECK(r.lines.empty() && r.offset == glm::vec2(0.f), "targets beyond the threshold are ignored");
        r = Snapping::align(moving, { Box{ { 40.f, -2.f }, { 60.f, 12.f } } }, { { true, 4.f } }, 2.f);
        CHECK(r.lines.size() == 2 && r.offset.x == -1.f && r.offset.y == 0.f,
              "centres line up and guides attract on their own axis");
        const Box rotated = Snapping::bounds({ 0.f, 0.f }, { 10.f, 2.f }, 90.f);
        CHECK(std::abs(rotated.max.x - 1.f) < 1e-4f && std::abs(rotated.max.y - 5.f) < 1e-4f,
              "a rotated rectangle's axis-aligned bounds swap its sides");
        CHECK(Snapping::rulerStep(1.f, 70.f) == 100.f && Snapping::rulerStep(4.f, 70.f) == 20.f &&
              Snapping::rulerStep(0.1f, 70.f) == 1000.f && Snapping::rulerLabel(-128.f, 100.f) == "-128" &&
              Snapping::rulerLabel(12000.f, 1000.f) == "12k" && Snapping::rulerLabel(2.5f, 0.5f) == "2.5",
              "ruler steps are 1-2-5 multiples and labels stay short");
    }
    {   // C2.8: canlı hata ayıklayıcı — yerel kanal, ağaç, izleme, yazma, duraklatma, günlük.
        DebugClient client;
        std::vector<std::string> received;
        client.onLog = [&](int, const std::string& text) { received.push_back(text); };
        CHECK(client.listen() && client.port() > 0, "the editor listens on a free local port");
        auto scene = std::make_shared<Scene>("Uzak");
        auto& reg = scene->getRegistry();
        Entity hero = scene->createEntity("Oyuncu");
        Entity gun = scene->createEntity("Silah");
        Hierarchy::setParent(reg, gun.getHandle(), hero.getHandle());
        DebugServer server;
        CHECK(server.connect(client.port(), "Deneme"), "the game connects to the editor's port");
        bool paused = false;
        const DebugServer::Stats stats{ 60.f, 16.5f, 3, 2 };
        // Yerel soket bile veriyi aynı anda teslim etmeyebilir: koşul gerçekleşene
        // kadar (en çok ~0,5 sn) iki uç sırayla çalıştırılır.
        const auto pump = [&](const std::function<bool()>& done) {
            for (int i = 0; i < 500 && !done(); ++i) {
                server.update(scene.get(), stats, 0.25f, paused);
                client.update();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        };
        pump([&] { return client.items.size() == 2 && client.perf.fps > 0.f; });
        CHECK(client.connected() && client.title == "Deneme" && client.pid > 0 && client.sceneName == "Uzak" &&
              client.items.size() == 2 && client.items[0].name == "Oyuncu" && client.items[1].name == "Silah" &&
              client.items[1].depth == 1, "the scene tree arrives in hierarchy order");
        CHECK(client.perf.fps == 60.f && client.perf.draws == 3 && !client.perf.systems.empty() == !scene->systems().empty(),
              "performance numbers arrive");
        const long long heroId = static_cast<long long>(entt::to_integral(hero.getHandle()));
        client.watch(heroId);
        pump([&] { return client.watchedJson.contains("Transform"); });
        CHECK(client.watchedJson.contains("Transform") && client.watchedJson.contains("Tag"),
              "the watched object's components arrive");
        client.set(heroId, "Transform", { { "position", { 5.0, 6.0, 0.0 } } });
        client.set(heroId, "Tilemap", nlohmann::json::object());
        pump([&] { return client.watchedJson["Transform"]["position"][0] == 5.0 && !client.lastSetError.empty(); });
        const glm::vec3 position = hero.getComponent<TransformComponent>().position;
        CHECK(position.x == 5.f && position.y == 6.f && client.watchedJson["Transform"]["position"][0] == 5.0,
              "a field written from the editor lands in the game and echoes back");
        CHECK(!client.lastSetError.empty(), "writing a component the object lacks is refused with a reason");
        client.pause(true);
        pump([&] { return paused; });
        CHECK(paused, "pause from the editor stops the game's scene");
        LOG_INFO("uzak-gunluk-satiri");
        const auto logged = [&] { return std::find(received.begin(), received.end(), "uzak-gunluk-satiri") != received.end(); };
        pump(logged);
        CHECK(logged(), "game log lines are forwarded to the editor");
        scene->destroyEntity(hero);
        pump([&] { return client.watchedGone && client.items.empty(); });
        CHECK(client.watchedGone && client.items.empty(), "a destroyed object is reported gone");
        server.shutdown();
        pump([&] { return !client.connected(); });
        CHECK(!client.connected(), "closing the game ends the session");
    }
    {   // C2.10: kısayol düzenleyici — değiştir, çakışanı al, oyun tuşu sabit, dosyaya yaz/oku.
        const auto make = [](EditorActions& actions) {
            actions.add({ "scene.save", "Sahneyi kaydet" }).keys({ ImGuiKey_S, true, false, true }).does([] {});
            actions.add({ "edit.duplicate", "Çoğalt" }).keys({ ImGuiKey_D, true }).does([] {});
            actions.add({ "play.toggle", "Oynat" }).keys({ ImGuiKey_F5, false, false, false, true }).does([] {});
            actions.captureDefaults();
        };
        EditorActions actions;
        make(actions);
        const std::string taken = actions.setShortcut("scene.save", Shortcut(ImGuiKey_D, true));
        CHECK(taken == "edit.duplicate" && actions.find("edit.duplicate")->shortcuts.empty() &&
              actions.shortcutText("scene.save") == "Ctrl/⌘+D" && actions.find("scene.save")->shortcuts[0].whileTyping,
              "a new shortcut takes the keys from the action that had them and keeps its own behaviour");
        CHECK(actions.setShortcut("play.toggle", Shortcut(ImGuiKey_F6)).empty() && actions.shortcutText("play.toggle") == "F5",
              "keys read from game input stay fixed");
        EditorActions fresh;
        make(fresh);
        CHECK(fresh.applyOverrides(actions.overridesToJson()) == 2 && fresh.shortcutText("scene.save") == "Ctrl/⌘+D" &&
              fresh.find("edit.duplicate")->shortcuts.empty(), "changed shortcuts round-trip through the file");
        fresh.resetShortcuts("scene.save");
        CHECK(fresh.shortcutText("scene.save") == "Ctrl/⌘+S" && fresh.isDefault(*fresh.find("scene.save")) &&
              fresh.applyOverrides("bozuk") == 0, "reset restores the default; a broken file changes nothing");
    }
    {   // C2.10b: çeviri tablosu — CSV yazıcısı ayrıştırıcıyla birebir gidiş-dönüş.
        const std::vector<std::vector<std::string>> rows = {
            { "anahtar", "tr", "en" },
            { "menu.basla", "Başla", "Start" },
            { "ipucu", "Virgül, \"tırnak\"", "line\nbreak" },
            { "bos", "", "" },
        };
        const std::string text = Localization::writeCsv(rows);
        CHECK(Localization::parseCsv(text) == rows && text.find("\"Virgül, \"\"tırnak\"\"\"") != std::string::npos,
              "the CSV writer quotes only what needs it and round-trips through the parser");
    }
    {   // C2.10c: özel tema renkleri dosyaya yazılır ve geri okunur.
        using EditorTheme::Id;
        EditorTheme::g_customBase = EditorTheme::basePalette(Id::Ocean);
        EditorTheme::g_customBase.accent = ImVec4(1.f, 0.f, 0.5f, 1.f);
        EditorTheme::g_customBaseSet = true;
        const std::string text = ThemeEditorPanel::toJson();
        EditorTheme::g_customBaseSet = false;
        const bool fallsBack = EditorTheme::palette(Id::Custom).accent.x == EditorTheme::palette(Id::Grafit).accent.x;
        const bool loaded = ThemeEditorPanel::fromJson(text);
        const EditorTheme::Palette custom = EditorTheme::basePalette(Id::Custom);
        CHECK(fallsBack && loaded && custom.accent.x == 1.f && custom.accent.z == 0.5f &&
              custom.bg0.x == EditorTheme::basePalette(Id::Ocean).bg0.x && !ThemeEditorPanel::fromJson("bozuk"),
              "custom theme colours round-trip through their file; an unedited custom theme starts as Grafit");
        EditorTheme::g_customBaseSet = false;
    }
    {   // C2.11: hazır shader efektleri — derlenir, projeye yazılır, düzenleneni ezmez.
        namespace fs = std::filesystem;
        std::string firstError;
        int compiled = 0;
        for (const ShaderGallery::Effect& e : ShaderGallery::effects()) {
            CompiledShader out;
            std::string error;
#if defined(__APPLE__)
            constexpr RenderBackend kNative = RenderBackend::Metal;
#else
            constexpr RenderBackend kNative = RenderBackend::OpenGL;   // SPIR-V + GLSL çevirisi
#endif
            if (ShaderCompiler::available() ? ShaderCompiler::compile(e.source, kNative, out, error)
                                            : ShaderCompiler::parse(e.source, out.info, error))
                ++compiled;
            else if (firstError.empty())
                firstError = std::string(e.id) + ": " + error;
        }
        const std::string compileMessage =
            "every gallery effect compiles" + (firstError.empty() ? std::string() : " (" + firstError + ")");
        CHECK(compiled == static_cast<int>(ShaderGallery::effects().size()) && compiled >= 12, compileMessage.c_str());
        const fs::path dir = fs::temp_directory_path() / "myengine_shader_gallery";
        fs::remove_all(dir);
        fs::create_directories(dir);
        ShaderGallery::Installed a, b, c;
        const ShaderGallery::Effect* dissolve = ShaderGallery::find("cozulme");
        const bool first = dissolve && ShaderGallery::install(dir, *dissolve, a);
        const bool again = dissolve && ShaderGallery::install(dir, *dissolve, b);
        std::ofstream(dir / "shaders" / "cozulme.shader") << "// kullanıcı değiştirdi\n";
        const bool edited = dissolve && ShaderGallery::install(dir, *dissolve, c);
        CHECK(first && again && edited && a.shaderPath == "shaders/cozulme.shader" && b.shaderPath == a.shaderPath &&
              c.shaderPath == "shaders/cozulme_2.shader" && a.noisePath == "shaders/gurultu.png" &&
              fs::exists(dir / "shaders" / "gurultu.png"),
              "installing reuses an identical file, never overwrites an edited one and writes the noise texture");
        const std::vector<unsigned char> noise = ShaderGallery::noiseTexture(64);
        const auto at = [&](int x, int y) { return static_cast<int>(noise[(static_cast<std::size_t>(y) * 64 + x) * 4]); };
        int seam = 0, inner = 0;
        for (int y = 0; y < 64; ++y) {
            seam = std::max(seam, std::abs(at(63, y) - at(0, y)));
            inner = std::max(inner, std::abs(at(31, y) - at(32, y)));
        }
        CHECK(seam <= inner + 8 && noise.size() == 64u * 64u * 4u, "the noise texture tiles without a visible seam");
        fs::remove_all(dir);
    }
    {   // C3.4: sprite sayfası dilimleme — kenar boşluğu ve aralık, otomatik ızgara, satır klipleri.
        SpriteSheet::Image sheet;
        sheet.width = 2 * 1 + 3 * 16 + 2 * 2;    // 54: boşluk 1, 3 kare × 16, aralık 2
        sheet.height = 2 * 1 + 2 * 16 + 1 * 2;   // 36
        sheet.rgba.assign(static_cast<size_t>(sheet.width) * sheet.height * 4, 0);
        SpriteSheet::Grid truth;
        truth.columns = 3;
        truth.rows = 2;
        truth.margin = { 1.f, 1.f };
        truth.spacing = { 2.f, 2.f };
        for (int f = 0; f < 6; ++f) {
            if (f == 4) continue;   // boş kare
            const glm::vec4 r = SpriteSheet::cellRect(truth, { 54.f, 36.f }, f);
            for (int y = static_cast<int>(r.y); y < static_cast<int>(r.y + r.w); ++y)
                for (int x = static_cast<int>(r.x); x < static_cast<int>(r.x + r.z); ++x)
                    sheet.rgba[(static_cast<size_t>(y) * sheet.width + x) * 4 + 3] = 255;
        }
        SpriteSheet::Grid found;
        const bool detected = SpriteSheet::detect(sheet, found);
        CHECK(detected && found.columns == 3 && found.rows == 2 && found.margin == glm::vec2(1.f) &&
              found.spacing == glm::vec2(2.f), "the grid, margin and spacing are found from transparent gaps");
        const auto rows = SpriteSheet::rowClips(sheet, found);
        CHECK(SpriteSheet::cellEmpty(sheet, found, 4) && !SpriteSheet::cellEmpty(sheet, found, 3) && rows.size() == 2 &&
              rows[0].second == std::vector<int>({ 0, 1, 2 }) && rows[1].second == std::vector<int>({ 3, 5 }) &&
              rows[1].first == "satir2", "row clips take each row's non-empty cells");
        const SpriteSheet::Grid byCell = SpriteSheet::fromCellSize({ 54.f, 36.f }, { 16.f, 16.f }, { 1.f, 1.f }, { 2.f, 2.f });
        CHECK(byCell.columns == 3 && byCell.rows == 2, "a cell size gives as many cells as fit");

        SpriteAnimationComponent anim;
        anim.columns = 3;
        anim.rows = 2;
        anim.margin = { 1.f, 1.f };
        anim.spacing = { 2.f, 2.f };
        anim.sheetSize = { 54.f, 36.f };
        glm::vec2 offset, size;
        anim.frameUV(4, offset, size);
        CHECK(std::fabs(offset.x - 19.f / 54.f) < 1e-5f && std::fabs(offset.y - 1.f / 36.f) < 1e-5f &&
              std::fabs(size.x - 16.f / 54.f) < 1e-5f && std::fabs(size.y - 16.f / 36.f) < 1e-5f,
              "a spaced sheet maps frames to their pixel cells (rows counted from the top)");
        SpriteAnimationComponent plain;
        plain.columns = 4;
        plain.rows = 2;
        plain.frameUV(5, offset, size);
        CHECK(offset == glm::vec2(0.25f, 0.f) && size == glm::vec2(0.25f, 0.5f), "a sheet without gaps divides evenly as before");
    }
    {   // C3.3: yol eğri düzenleme — segment, ekleme, Bezier tutamaçları, dosya.
        Path2DComponent line;
        line.points = { { 0.f, 0.f }, { 100.f, 0.f }, { 100.f, 100.f } };
        CHECK(PathMath::segmentCount(line) == 2 && PathMath::segmentPoint(line, 1, 0.5f) == glm::vec2(100.f, 50.f),
              "a straight path has one segment per point pair and samples linearly");
        int segment = -1;
        float t = 0.f;
        const float near = PathMath::nearestOnPath(line, { 40.f, 3.f }, segment, t);
        const int added = PathMath::insertPoint(line, segment, t);
        CHECK(near < 3.01f && segment == 0 && std::fabs(t - 0.4f) < 0.02f && added == 1 && line.points.size() == 4 &&
              glm::distance(line.points[1], glm::vec2(40.f, 0.f)) < 1.f && line.handles.empty(),
              "the nearest segment is found and a point is inserted on it");

        Path2DComponent curve;
        curve.points = { { 0.f, 0.f }, { 100.f, 80.f }, { 200.f, 0.f }, { 300.f, 60.f } };
        curve.smooth = true;
        PathMath::bake(curve);
        const std::vector<glm::vec2> smooth = curve.baked;
        PathMath::ensureHandles(curve);
        PathMath::bake(curve);
        float drift = 0.f;
        for (size_t i = 0; i < smooth.size() && i < curve.baked.size(); ++i)
            drift = std::max(drift, glm::distance(smooth[i], curve.baked[i]));
        CHECK(curve.hasHandles() && smooth.size() == curve.baked.size() && drift < 0.01f,
              "turning a smooth path into Bezier handles keeps its exact shape");
        const glm::vec2 before = PathMath::segmentPoint(curve, 1, 0.3f);
        const int split = PathMath::insertPoint(curve, 1, 0.5f);
        const glm::vec2 after = PathMath::segmentPoint(curve, 1, 0.6f);
        CHECK(split == 2 && curve.handles.size() == curve.points.size() && glm::distance(before, after) < 0.01f,
              "inserting into a Bezier segment splits it without changing the curve");
        PathMath::removePoint(curve, 2);
        PathMath::cornerPoint(curve, 1);
        CHECK(curve.points.size() == 4 && curve.handles.size() == 4 && curve.handles[1] == glm::vec4(0.f),
              "removing a point keeps the handles in step; a corner point has no handles");

        Scene scene("Yol");
        Entity rail = scene.createEntity("Ray");
        rail.addComponent<Path2DComponent>() = curve;
        std::string text;
        Scene loaded("Yuklenen");
        const bool saved = SceneSerializer::serializeToString(scene, text) && SceneSerializer::deserializeFromString(loaded, text);
        const Path2DComponent* back = nullptr;
        loaded.getRegistry().view<Path2DComponent>().each([&](const Path2DComponent& p) { back = &p; });
        CHECK(saved && back && back->hasHandles() && back->handles[2] == curve.handles[2] &&
              text.find("\"handles\"") != std::string::npos,
              "Bezier handles round-trip through the scene file");
        rail.getComponent<Path2DComponent>().handles.clear();
        std::string plain;
        SceneSerializer::serializeToString(scene, plain);
        CHECK(plain.find("\"handles\"") == std::string::npos, "a path without handles writes no handles key");
    }
    {   // C3.2: animasyon durum makinesi — geçiş, tetik, bitince, çapraz geçiş, 1D karışım, dosya.
        Scene scene("Agac");
        Entity hero = scene.createEntity("Kahraman");
        hero.addComponent<SpriteComponent>();
        auto& sheet = hero.addComponent<SpriteAnimationComponent>();
        sheet.columns = 8;
        sheet.rows = 1;
        sheet.clips = { { "bekle", { 0, 1 }, 10.f, true }, { "kos", { 2, 3 }, 10.f, true },
                        { "zipla", { 4, 5, 6 }, 10.f, false }, { "vur", { 7 }, 10.f, false } };
        auto& tree = hero.addComponent<AnimationTreeComponent>();
        tree.params = { { "hiz", AnimParamType::Float, 0.f }, { "yerde", AnimParamType::Bool, 1.f },
                        { "saldir", AnimParamType::Trigger, 0.f } };
        AnimState s;
        s.name = "Bekle"; s.animation = "bekle"; tree.states.push_back(s);
        s.name = "Kos";   s.animation = "kos";   tree.states.push_back(s);
        s.name = "Zipla"; s.animation = "zipla"; tree.states.push_back(s);
        s.name = "Vur";   s.animation = "vur";   tree.states.push_back(s);
        tree.start = "Bekle";
        auto cond = [](const char* param, AnimCompare op, float value = 0.f) { return AnimCondition{ param, op, value }; };
        tree.transitions = {
            { 0, 1, { cond("hiz", AnimCompare::Greater, 10.f) }, false, 0.f },
            { 1, 0, { cond("hiz", AnimCompare::Less, 10.f) }, false, 0.f },
            { -1, 2, { cond("yerde", AnimCompare::IsFalse) }, false, 0.f },
            { 2, 0, { cond("yerde", AnimCompare::IsTrue) }, true, 0.f },
            { 0, 3, { cond("saldir", AnimCompare::IsTrue) }, false, 0.f },
            { 3, 0, {}, true, 0.f },
        };
        std::vector<std::string> changes;
        scene.events().on<AnimationStateChanged>([&](const AnimationStateChanged& ev) { changes.push_back(ev.from + ">" + ev.to); });
        const float dt = 1.f / 60.f;
        auto step = [&](int frames) { for (int i = 0; i < frames; ++i) scene.onUpdate(dt); };
        auto& treeRef = hero.getComponent<AnimationTreeComponent>();
        auto& sheetRef = hero.getComponent<SpriteAnimationComponent>();
        step(1);
        CHECK(AnimationTree::currentState(treeRef) == "Bekle" && sheetRef.clip == "bekle", "the tree starts in its start state and plays its clip");
        AnimationTree::setParam(treeRef, "hiz", 50.f);
        step(1);
        CHECK(AnimationTree::currentState(treeRef) == "Kos" && sheetRef.clip == "kos", "a satisfied condition switches state the same frame");
        AnimationTree::setParam(treeRef, "yerde", 0.f);
        step(1);
        AnimationTree::setParam(treeRef, "yerde", 1.f);
        AnimationTree::setParam(treeRef, "hiz", 0.f);
        step(5);
        const bool waited = AnimationTree::currentState(treeRef) == "Zipla";
        step(20);
        CHECK(waited && AnimationTree::currentState(treeRef) == "Bekle",
              "an any-state transition fires and an at-end transition waits for the clip to finish");
        AnimationTree::setParam(treeRef, "hiz", 0.f);
        AnimationTree::setParam(treeRef, "yerde", 0.f);
        step(1);   // Zipla
        AnimationTree::setParam(treeRef, "saldir", 1.f);   // Zipla'dan kullanılmaz
        step(1);
        AnimationTree::setParam(treeRef, "yerde", 1.f);
        step(30);
        const bool unusedTriggerDropped = AnimationTree::currentState(treeRef) == "Bekle";
        AnimationTree::setParam(treeRef, "saldir", 1.f);
        step(1);
        CHECK(unusedTriggerDropped && AnimationTree::currentState(treeRef) == "Vur" && AnimationTree::param(treeRef, "saldir") == 0.f,
              "a trigger fires one transition and is consumed; an unused trigger does not linger");
        CHECK(changes.size() >= 5 && changes[0] == ">Bekle" && changes[1] == "Bekle>Kos",
              "state changes are announced with the previous and new state");

        // Çapraz geçiş ve 1D karışım (AnimationPlayer).
        auto constant = [](const char* name, float x) {
            AnimationClip clip;
            clip.name = name;
            clip.loop = AnimLoop::Loop;
            AnimTrack track;
            track.property = "position";
            track.keys = { AnimKey{ 0.f, glm::vec4(x, 0.f, 0.f, 0.f) } };
            clip.tracks.push_back(track);
            return clip;
        };
        Entity box = scene.createEntity("Kutu");
        hero = Entity{};
        auto& player = box.addComponent<AnimationPlayerComponent>();
        player.animations = { constant("sol", 0.f), constant("sag", 100.f) };
        auto& fader = box.addComponent<AnimationTreeComponent>();
        fader.params = { { "git", AnimParamType::Bool, 0.f }, { "hiz", AnimParamType::Float, 0.f } };
        s = AnimState{}; s.name = "Sol"; s.animation = "sol"; fader.states.push_back(s);
        s = AnimState{}; s.name = "Sag"; s.animation = "sag"; fader.states.push_back(s);
        s = AnimState{}; s.name = "Karisim"; s.blendParam = "hiz";
        s.points = { { 0.f, "sol" }, { 10.f, "sag" } };
        fader.states.push_back(s);
        fader.transitions = { { 0, 1, { cond("git", AnimCompare::IsTrue) }, false, 0.5f } };
        auto x = [&] { return box.getComponent<TransformComponent>().position.x; };
        step(2);
        AnimationTree::setParam(box.getComponent<AnimationTreeComponent>(), "git", 1.f);
        step(15);   // 0.25 sn
        const float mid = x();
        step(30);
        CHECK(mid > 30.f && mid < 70.f && std::fabs(x() - 100.f) < 0.01f,
              "a crossfade blends the two animations over its fade time, then the new one rules");
        auto& faderRef = box.getComponent<AnimationTreeComponent>();
        AnimationTree::travel(faderRef, "Karisim");
        AnimationTree::setParam(faderRef, "hiz", 2.5f);
        step(2);
        const float quarter = x();
        AnimationTree::setParam(faderRef, "hiz", 20.f);
        step(1);
        CHECK(std::fabs(quarter - 25.f) < 0.5f && std::fabs(x() - 100.f) < 0.01f && AnimationTree::currentState(faderRef) == "Karisim",
              "a 1D blend mixes the neighbouring points by the parameter and clamps past the ends");

        // Dosya: geçişler adlarla, "*" herhangi bir durum.
        std::string text;
        Scene loaded("Yuklenen");
        const bool roundTrip = SceneSerializer::serializeToString(scene, text) &&
                               SceneSerializer::deserializeFromString(loaded, text);
        const AnimationTreeComponent* back = nullptr;
        loaded.getRegistry().view<AnimationTreeComponent, SpriteAnimationComponent>().each(
            [&](const AnimationTreeComponent& t, const SpriteAnimationComponent&) { back = &t; });
        CHECK(roundTrip && back && back->states.size() == 4 && back->transitions.size() == 6 &&
              back->transitions[2].from == -1 && back->transitions[2].to == 2 && back->transitions[3].atEnd &&
              back->transitions[0].conditions[0].op == AnimCompare::Greater && back->transitions[0].conditions[0].value == 10.f &&
              back->params[2].type == AnimParamType::Trigger && back->start == "Bekle" &&
              text.find("\"from\":\"*\"") != std::string::npos,
              "the tree round-trips with transitions written by state name");
    }
    {   // C3.1: karo ayarları — dosya, animasyon karesi, script özellikleri, çarpışma şekilleri.
        namespace fs = std::filesystem;
        using Autotile::TileShape;
        const fs::path dir = fs::temp_directory_path() / "myengine_tile_settings";
        fs::remove_all(dir);
        fs::create_directories(dir);
        const std::string image = (dir / "karolar.png").generic_u8string();
        Autotile::Tileset set;
        set.terrains.push_back(Autotile::sidesSequential("Taş", 1));
        set.tiles[2].shape = TileShape::OneWay;
        set.tiles[3].shape = TileShape::SlopeRight;
        set.tiles[4].shape = TileShape::None;
        set.tiles[4].shadow = false;
        set.tiles[5].frames = { 5, 6, 7 };
        set.tiles[5].fps = 2.f;
        set.tiles[6].props["hasar"] = "2.5";
        set.tiles[6].props["tur"] = "lav";
        set.tiles[9];   // varsayılan: yazılmaz
        std::string error;
        Autotile::Tileset back;
        const bool saved = Autotile::save(image, set, &error);
        CHECK(saved && Autotile::load(image, back, &error) && back.tiles.size() == 5 && back.terrains.size() == 1 &&
              back.info(2).shape == TileShape::OneWay && back.info(3).shape == TileShape::SlopeRight &&
              !back.info(4).shadow && !back.info(4).blocks() && back.info(5).frames.size() == 3 &&
              back.info(6).props.at("tur") == "lav" && back.info(9).isDefault() && back.info(1).blocks(),
              "tile settings round-trip next to terrains; default tiles are not written");
        CHECK(back.frameAt(5, 0.0) == 5 && back.frameAt(5, 0.6) == 6 && back.frameAt(5, 1.2) == 7 &&
              back.frameAt(5, 1.6) == 5 && back.frameAt(6, 3.0) == 6 && back.anyAnimated() && back.anyShadowless(),
              "animated tiles advance with their fps and loop; static tiles stay");

        TilemapComponent probe;
        probe.tilesetPath = image;
        probe.width = 2;
        probe.height = 1;
        probe.tiles = { 6, 0 };
        CHECK(Autotile::tileProperty(probe, 0, 0, "tur") == "lav" && Autotile::tileNumber(probe, 0, 0, "hasar") == 2.5f &&
              Autotile::tileNumber(probe, 1, 0, "hasar", -1.f) == -1.f &&
              Autotile::tileProperty(probe, 5, 5, "tur", "yok") == "yok",
              "scripts read tile properties by cell, with fallbacks for empty cells");

        Scene scene("Karolar");
        Entity mapEntity = scene.createEntity("Harita");
        mapEntity.getComponent<TransformComponent>().position = { 0.f, 32.f, 0.f };
        auto& tm = mapEntity.addComponent<TilemapComponent>();
        tm.tilesetPath = image;
        tm.width = 6;
        tm.height = 1;
        tm.cellSize = 32.f;
        tm.tiles = { 1, 1, 2, 2, 3, 4 };
        const int made = TilemapRenderer::generateColliders(scene);
        int boxes = 0, oneWay = 0, slopes = 0;
        float platformTop = 0.f, platformWidth = 0.f;
        auto& reg = scene.getRegistry();
        for (const entt::entity c : Hierarchy::children(reg, mapEntity.getHandle())) {
            if (const auto* box = reg.try_get<BoxColliderComponent>(c)) {
                ++boxes;
                if (box->oneWay) {
                    ++oneWay;
                    platformTop = reg.get<TransformComponent>(c).position.y + box->size.y * 0.5f;
                    platformWidth = box->size.x;
                }
            }
            if (reg.all_of<PolygonColliderComponent>(c)) ++slopes;
        }
        CHECK(made == 3 && boxes == 2 && oneWay == 1 && slopes == 1 && platformTop == 0.f && platformWidth == 64.f,
              "full tiles merge, a one-way run is one thin box at the top, a slope is a triangle, none is skipped");
        fs::remove_all(dir);
    }
    {   // C2.12: güvenilen projeler — ilk açılışta taşıma, kalıcılık, kodlu proje algısı.
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "myengine_project_trust";
        fs::remove_all(dir);
        fs::create_directories(dir / "a" / "Scripts");
        fs::create_directories(dir / "b" / ".myengine" / "build" / "debug");
        fs::create_directories(dir / "c" / "Scripts");
        std::ofstream(dir / "a" / "Scripts" / "Oyuncu.cpp") << "// script\n";
        std::ofstream(dir / "b" / ".myengine" / "build" / "debug" / "module.dylib") << "x";
        std::ofstream(dir / "c" / "Scripts" / "notlar.txt") << "kod değil\n";
        const std::string a = (dir / "a").u8string(), b = (dir / "b").u8string(), c = (dir / "c").u8string();
        CHECK(ProjectTrust::hasCode(dir / "a") && ProjectTrust::hasCode(dir / "b") && !ProjectTrust::hasCode(dir / "c"),
              "script sources or a prebuilt module count as project code; other files do not");
        CHECK(ProjectTrust::key(a + "/") == ProjectTrust::key(a) &&
              ProjectTrust::key((dir / "c" / ".." / "a").u8string()) == ProjectTrust::key(a),
              "trust keys ignore trailing slashes and dot segments");

        const fs::path file = dir / "prefs" / "trusted_projects.json";
        ProjectTrust first;
        first.init(file, { a });
        CHECK(fs::exists(file) && first.trusted(a) && !first.trusted(b), "the first run trusts previously opened projects only");
        first.trust(b);
        ProjectTrust second;
        second.init(file, { c });   // dosya var: taşıma yeniden yapılmaz
        CHECK(second.trusted(a) && second.trusted(b) && !second.trusted(c), "trust persists and migration runs once");
        second.revoke(a);
        ProjectTrust third;
        third.init(file);
        CHECK(!third.trusted(a) && third.trusted(b), "revoking trust persists");
        std::ofstream(file) << "{ bozuk";
        ProjectTrust broken;
        broken.init(file, { a, b });
        CHECK(!broken.trusted(a) && !broken.trusted(b), "a corrupt list trusts nothing (asks again)");
        ProjectTrust memory;
        memory.init({}, { a });
        memory.trust(c);
        CHECK(!memory.trusted(a) && memory.trusted(c), "without a file the list lives in memory and migrates nothing");
        fs::remove_all(dir);
    }
    {   // B10: editör eylem kaydı — tek tanım, koşul, kısayol yazısı.
        EditorActions actions;
        int saved = 0;
        bool canSave = false;
        actions.add({ "scene.save", "Sahneyi kaydet" }).menu("Kaydet")
            .keys({ ImGuiKey_S, true }).when([&] { return canSave; }).does([&] { ++saved; });
        actions.add({ "edit.redo", "Yinele" }).keys({ ImGuiKey_Y, true }).keys({ ImGuiKey_Z, true, true })
            .does([] {});
        CHECK(!actions.run("scene.save") && saved == 0, "a disabled action does not run");
        canSave = true;
        CHECK(actions.run("scene.save") && saved == 1, "an enabled action runs by id");
        CHECK(!actions.run("olmayan.eylem"), "an unknown action id does nothing");
        actions.add({ "scene.save", "Sahneyi kaydet" }).does([&] { saved += 10; });
        CHECK(actions.all().size() == 2 && actions.run("scene.save") && saved == 11,
              "adding an existing id replaces the action");
        CHECK(actions.find("edit.redo")->label() == "Yinele", "the menu label falls back to the title");
        CHECK(EditorActions::formatShortcut({ ImGuiKey_Z, true, true }) == "Ctrl/⌘+Shift+Z" &&
              EditorActions::formatShortcut({ ImGuiKey_Delete }) == "Del" &&
              actions.shortcutText("edit.redo") == "Ctrl/⌘+Y",
              "shortcut text is generated from the key and modifiers");
    }
    {
        // Geri al/yinele kaydedilmiş hale dönünce sahne kirli sayılmaz.
        auto scene = std::make_shared<Scene>("Gecmis");
        Entity box = scene->createEntity("Kutu");
        EditorHistory history;
        history.reset(*scene);
        CHECK(history.atSaved(), "a freshly loaded scene is at its saved state");
        box.getComponent<TransformComponent>().position.x = 50.f;
        history.push(*scene);
        CHECK(!history.atSaved(), "an edit leaves the saved state");
        history.undo(scene);
        CHECK(history.atSaved(), "undoing back to the saved state is clean again");
        history.redo(scene);
        history.markSaved(*scene);
        history.undo(scene);
        CHECK(!history.atSaved(), "after saving, undo moves away from the saved state");
        history.reset(*scene, /*saved=*/false);
        CHECK(!history.atSaved(), "a recovered (unsaved) scene is not at a saved state");

        // Görüntüye bırakılan .json: yalnız sahne dosyası sahne olarak açılır.
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "myengine_a7";
        fs::create_directories(dir);
        std::ofstream(dir / "veri.json") << R"({"skor": 3})";
        std::ofstream(dir / "bolum.json") << R"({"entities": []})";
        CHECK(!AssetPanel::isSceneFile((dir / "veri.json").string()) &&
              AssetPanel::isSceneFile((dir / "bolum.json").string()),
              "only JSON with an entities array counts as a scene");
        fs::remove_all(dir);
    }

    std::puts("\n[B6] SystemPipeline");
    {
        Scene scene("Boru");
        CHECK(scene.systems().stages().size() == 22 && scene.systems().contains("scripts.update"),
              "a new scene gets the default systems");
        std::vector<std::string> trace;
        int custom = 0;
        CHECK(scene.systems().insertAfter("physics", "oyun.ruzgar", [&](Scene&, float) { ++custom; }) &&
              !scene.systems().insertBefore("yok", "x", nullptr),
              "systems can be inserted next to a named system");
        // Kendini silen sistem: kalanlar sürer, yineleyici bozulmaz.
        scene.systems().add("tek_seferlik", [](Scene& s, float) { s.systems().remove("tek_seferlik"); });
        scene.setSystemTrace(&trace);
        scene.onUpdate(1.f / 60.f);
        scene.onUpdate(1.f / 60.f);
        scene.setSystemTrace(nullptr);
        const auto at = std::find(trace.begin(), trace.end(), "oyun.ruzgar");
        CHECK(custom == 2 && at != trace.end() && at != trace.begin() && *(at - 1) == "physics",
              "an inserted system runs at its place every frame");
        CHECK(std::count(trace.begin(), trace.end(), "tek_seferlik") == 1 &&
              !scene.systems().contains("tek_seferlik") && trace.back() == "destroy_queue",
              "a system removing itself during the run is safe");
        bool timed = true;
        for (const auto& stage : scene.systems().stages()) timed = timed && stage.lastMs >= 0.f;
        CHECK(timed, "every system records its last duration for the profiler");
    }

    std::puts("\n[A9] Son Fener'den çıkan hatalar");
    {
        // A9.1: çok satırlı sayfada kare 0 görselin sol üstü (doku dikey çevrik yüklenir).
        Scene scene("Sayfa");
        Entity e = scene.createEntity("Kahraman");
        auto& sprite = e.addComponent<SpriteComponent>();
        auto& anim = e.addComponent<SpriteAnimationComponent>();
        anim.columns = 2; anim.rows = 2; anim.frameCount = 4; anim.playing = false;
        anim.currentFrame = 1;
        scene.onUpdate(1.f / 60.f);
        CHECK(std::abs(sprite.uvOffset.x - 0.5f) < 1e-5f && std::abs(sprite.uvOffset.y - 0.5f) < 1e-5f &&
              std::abs(sprite.uvSize.y - 0.5f) < 1e-5f,
              "sprite sheet frame 1 is the top-right cell");
        glm::vec2 off, size;
        anim.frameUV(2, off, size);
        CHECK(std::abs(off.x) < 1e-5f && std::abs(off.y) < 1e-5f, "frame 2 is the bottom-left cell");
    }
    {
        // A9.2: dosyadaki adlar harf duyarsız; bilinmeyen ad hâlâ hata ve nedeni okunabilir.
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "myengine_a9";
        fs::create_directories(dir);
        std::ofstream(dir / "harfler.json") << R"({"entities":[{"Tag":{"name":"A"},
            "RigidBody":{"type":"kinematic"},"Sprite":{"blend":"ADD"},
            "AnimationPlayer":{"animations":[{"name":"x","length":1.0,"loop":"PingPong",
              "tracks":[{"target":"A","property":"sprite.color",
                         "keys":[{"t":0.0,"v":[1,1,1,1],"ease":"In"},{"t":1.0,"v":[1,1,1,0]}]}]}]}}]})";
        std::ofstream(dir / "bilinmeyen.json") << R"({"entities":[{"Tag":{"name":"A"},
            "Sprite":{"blend":"parlak"}}]})";
        Scene mixed("Harfler");
        const bool okMixed = SceneSerializer::deserialize(mixed, (dir / "harfler.json").string());
        bool kinematic = false, add = false;
        mixed.getRegistry().view<RigidBodyComponent, SpriteComponent>().each(
            [&](auto& rb, auto& sp) {
                kinematic = rb.type == RigidBodyComponent::BodyType::Kinematic;
                add = sp.blend == BlendMode::Add;
            });
        CHECK(okMixed && kinematic && add && SceneSerializer::lastError().empty(),
              "enum names in scene files are case-insensitive");
        Scene bad("Bilinmeyen");
        CHECK(!SceneSerializer::deserialize(bad, (dir / "bilinmeyen.json").string()) &&
              SceneSerializer::lastError().find("blend") != std::string::npos,
              "an unknown name still fails and the reason is kept for the editor");
        fs::remove_all(dir);
    }

    std::printf("\nResult: %d passed, %d failed\n", passes, failures);
    return failures == 0 ? 0 : 1;
}
