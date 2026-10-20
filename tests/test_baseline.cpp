// ══════════════════════════════════════════════════════════════════════════════
//  Mimari geçişin güvenlik ağı (Faz B0)
//
//  1) Serileştirici altın dosyaları (tests/golden/): sahne biçimi bayt bayt
//     aynı kalmalıdır — editörün geri alması anlık görüntüleri metin olarak
//     karşılaştırır, kullanıcı projeleri de bu dosyalardır. Kapsam:
//       • şablonların bütün sahneleri ve editörün sahne/nesne şablonları,
//       • her bileşenin varsayılan dışı değerli olduğu üretilmiş sahne,
//       • bütünüyle varsayılan değerli sahne,
//       • eski/bozuk biçimli girdiler (tests/golden/legacy/*.in.json) ve
//         yeniden kaydedilince beklenen çıktıları.
//     Her çıktı ayrıca kararlıdır: okunup yeniden yazılınca değişmez.
//  2) Sistem sırası: Scene::onUpdate'in adımları bugünkü sırayla çalışır.
//
//  Biçim BİLEREK değiştiyse: MYENGINE_UPDATE_GOLDEN=1 ile çalıştırıp
//  tests/golden altındaki farkı gözden geçirerek commit'leyin.
// ══════════════════════════════════════════════════════════════════════════════
#include "Scene/Components/Components.h"
#include "Runtime/DefaultSystems.h"
#include "Editor/Content/EntityTemplates.h"
#include "Scene/Scene.h"
#include "Scene/SceneSerializer.h"
#include "Core/FileUtil.h"
#include "nlohmann/json.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

int passes = 0;
int failures = 0;

#define CHECK(condition, label) do {                                      \
    if (condition) { ++passes; std::printf("  [PASS] %s\n", label); }      \
    else { ++failures; std::printf("  [FAIL] %s  (line %d)\n", label, __LINE__); } \
} while (0)

const fs::path kSource = MYENGINE_TEST_SOURCE_DIR;
const fs::path kGolden = kSource / "tests" / "golden";
const bool kUpdate = std::getenv("MYENGINE_UPDATE_GOLDEN") != nullptr;
// Farklı çıktının yazıldığı yer, açılıştaki dizin (derleme klasörü): testler
// şablon klasörüne geçtiğinde oraya yazılıp sonraki koşuda sahne sanılmasın.
const fs::path kActualRoot = fs::current_path() / "golden_actual";
int g_updated = 0;

// Altın dosyayla karşılaştırır (güncelleme kipinde yazar). Dosyalar okunur
// fark için girintili saklanır; karşılaştırma yine serileştiricinin sıkışık
// metniyle bayt bayttır (nlohmann sayı biçimini ve türünü — 3 ile 3.0 —
// okuma/yazmada korur). Fark varsa gerçek çıktı derleme klasörüne yazılır.
bool matchesGolden(const std::string& name, const std::string& actual) {
    const fs::path path = kGolden / name;
    const std::string pretty = json::parse(actual).dump(1) + "\n";
    std::string stored;
    const bool exists = FileUtil::readFile(path, stored);
    std::string expected;
    if (exists) {
        try { expected = json::parse(stored).dump(); } catch (...) { expected.clear(); }
    }
    if (kUpdate) {
        if (!exists || stored != pretty) {
            std::error_code ec;
            fs::create_directories(path.parent_path(), ec);
            FileUtil::writeFileAtomically(path, pretty);
            ++g_updated;
        }
        return true;
    }
    if (exists && expected == actual) return true;
    const fs::path out = kActualRoot / name;
    std::error_code ec;
    fs::create_directories(out.parent_path(), ec);
    FileUtil::writeFileAtomically(out, pretty);
    std::printf("    fark: diff %s \\\n            %s\n", path.string().c_str(), out.string().c_str());
    return false;
}

// Metin okunup yeniden yazılınca aynı kalıyor mu (undo karşılaştırması buna dayanır)?
bool stable(const std::string& text) {
    Scene again("Kararlilik");
    std::string out;
    return SceneSerializer::deserializeFromString(again, text) &&
           SceneSerializer::serializeToString(again, out) && out == text;
}

void checkScene(const std::string& name, Scene& scene) {
    std::string text;
    const bool ok = SceneSerializer::serializeToString(scene, text);
    const std::string label = name + " matches its golden file";
    CHECK(ok && matchesGolden(name, text), label.c_str());
    const std::string stableLabel = name + " is stable on reload";
    CHECK(ok && stable(text), stableLabel.c_str());
}

void checkFile(const std::string& name, const fs::path& input) {
    Scene scene("Altin");
    const bool loaded = SceneSerializer::deserialize(scene, input.string());
    const std::string label = name + " loads";
    CHECK(loaded, label.c_str());
    if (loaded) checkScene(name, scene);
}

// Sayıları ve mantıksal değerleri bileşen başına belirli biçimde değiştirir
// (yazılan her anahtar okunup varsayılan dışı değerle yeniden yazılsın).
void perturb(json& value, int& salt) {
    if (value.is_object()) {
        for (auto it = value.begin(); it != value.end(); ++it) perturb(it.value(), salt);
    } else if (value.is_array()) {
        for (json& item : value) perturb(item, salt);
    } else if (value.is_boolean()) {
        value = !value.get<bool>();
    } else if (value.is_number_integer()) {
        value = value.get<long long>() + 1 + (salt++ % 2);
    } else if (value.is_number_float()) {
        const double v = value.get<double>();
        value = v * 0.5 + 0.25 + 0.125 * (salt++ % 4);
    }
}

// Her bileşen kendi nesnesinde; yalnız "varsayılan değilse yazılan" alanlar
// (o alanlar varsayılanda dosyada hiç görünmez) elle varsayılan dışı yapılır.
void buildAllComponents(Scene& scene) {
    auto& reg = scene.getRegistry();
    int index = 0;
    auto add = [&](const char* name) {
        Entity e = scene.createEntity(name);
        e.getComponent<TransformComponent>().position = { 10.f * ++index, 0.f, 0.f };
        return e.getHandle();
    };
    { auto e = add("Sprite"); auto& s = reg.emplace<SpriteComponent>(e);
      s.blend = BlendMode::Add; s.filter = SamplerFilter::Nearest; s.wrap = TextureWrap::Repeat;
      s.tiling = { 2.f, 3.f }; s.normalMapPath = "normal.png"; s.unshaded = true; s.nineSlice = true; }
    { auto e = add("Kamera"); reg.emplace<CameraComponent>(e); }
    { auto e = add("Govde"); reg.emplace<RigidBodyComponent>(e); reg.emplace<BoxColliderComponent>(e); }
    { auto e = add("Daire"); reg.emplace<RigidBodyComponent>(e); reg.emplace<CircleColliderComponent>(e); }
    { auto e = add("Kapsul"); reg.emplace<RigidBodyComponent>(e); reg.emplace<CapsuleColliderComponent>(e); }
    { auto e = add("Cokgen"); reg.emplace<RigidBodyComponent>(e);
      reg.emplace<PolygonColliderComponent>(e).points = { { 0.f, 0.f }, { 10.f, 0.f }, { 5.f, 8.f } }; }
    { auto e = add("Zincir"); reg.emplace<RigidBodyComponent>(e);
      reg.emplace<ChainColliderComponent>(e).points = { { 0.f, 0.f }, { 10.f, 0.f }, { 20.f, 5.f } }; }
    { auto e = add("Karakter"); reg.emplace<CharacterBodyComponent>(e); }
    { auto e = add("Eklem"); reg.emplace<RigidBodyComponent>(e); reg.emplace<JointComponent>(e).connectedTo = "Govde"; }
    { auto e = add("Isik"); reg.emplace<Light2DComponent>(e); }
    { auto e = add("Engel"); reg.emplace<LightOccluder2DComponent>(e); }
    { auto e = add("Cizgi"); reg.emplace<Line2DComponent>(e).points = { { 0.f, 0.f }, { 30.f, 10.f } }; }
    { auto e = add("Poligon"); reg.emplace<Polygon2DComponent>(e).points = { { 0.f, 0.f }, { 8.f, 0.f }, { 4.f, 6.f } }; }
    { auto e = add("Metin"); auto& t = reg.emplace<TextComponent>(e); t.text = "Merhaba"; t.fontPath = "font.ttf"; }
    { auto e = add("Parallax"); reg.emplace<ParallaxComponent>(e); }
    { auto e = add("Ses"); reg.emplace<AudioSourceComponent>(e).filePath = "ses.wav"; }
    { auto e = add("Animasyon"); reg.emplace<SpriteComponent>(e); reg.emplace<SpriteAnimationComponent>(e); }
    { auto e = add("Parcacik"); reg.emplace<ParticleEmitterComponent>(e); }
    { auto e = add("GPUParcacik"); reg.emplace<GPUParticlesComponent>(e); }
    { auto e = add("Tilemap"); auto& tm = reg.emplace<TilemapComponent>(e);
      tm.width = 3; tm.height = 2; tm.tiles = { 1, 0, 2, 0, 3, 4 };
      tm.filter = SamplerFilter::Nearest; tm.castShadows = true; }
    { auto e = add("Ajan"); reg.emplace<NavigationAgentComponent>(e).followTarget = "Hedef"; }
    { auto e = add("Script"); reg.emplace<NativeScriptComponent>(e).scriptName = "OlmayanScript"; }
    { auto e = add("Malzeme"); reg.emplace<SpriteComponent>(e);
      auto& m = reg.emplace<ShaderMaterialComponent>(e); m.shaderPath = "efekt.shader";
      m.params["guc"] = { 0.5f, 0.f, 0.f, 0.f }; m.textures["maske"] = "maske.png"; }
    { auto e = add("Oynatici"); auto& player = reg.emplace<AnimationPlayerComponent>(e);
      player.animations.emplace_back().name = "yuru"; }
    { auto e = add("Gruplu"); scene.addToGroup(e, "dusman"); }
    { auto e = add("Panel"); reg.emplace<UIRectComponent>(e); reg.emplace<UIPanelComponent>(e); }
    { auto e = add("Etiket"); reg.emplace<UIRectComponent>(e); reg.emplace<UILabelComponent>(e).text = "Etiket"; }
    { auto e = add("Dugme"); auto& r = reg.emplace<UIRectComponent>(e);
      r.minSize = { 40.f, 20.f }; r.expandX = r.expandY = true; r.visible = false;
      r.mouseFilter = UIMouseFilter::Pass; r.autoFocus = true;
      auto& b = reg.emplace<UIButtonComponent>(e); b.text = "Dugme"; b.clickSound = "tik.wav"; }
    { auto e = add("Resim"); reg.emplace<UIRectComponent>(e); reg.emplace<UIImageComponent>(e); }
    { auto e = add("Cubuk"); reg.emplace<UIRectComponent>(e); reg.emplace<UIProgressBarComponent>(e); }
    { auto e = add("Kaydirici"); reg.emplace<UIRectComponent>(e); reg.emplace<UISliderComponent>(e); }
    { auto e = add("Onay"); reg.emplace<UIRectComponent>(e); reg.emplace<UICheckBoxComponent>(e); }
    { auto e = add("Kutu"); reg.emplace<UIRectComponent>(e); reg.emplace<UIContainerComponent>(e); }
    Entity parent = scene.createEntity("Ebeveyn");
    scene.createChild(parent.getHandle(), "Cocuk");
}

} // namespace

int main() {
    Runtime::useDefaultSystems();   // sahneler uygulamadaki sistem sırasıyla çalışır
    std::printf("[B0] Serializer golden files%s\n", kUpdate ? " (UPDATE MODE)" : "");
    const fs::path startDir = fs::current_path();
    {
        // Şablonların sahneleri, proje kökünden açılır (prefab ve doku yolları göreli).
        for (const char* tmpl : { "sonfener", "empty" }) {
            const fs::path root = kSource / "templates" / tmpl;
            std::error_code ec;
            fs::current_path(root, ec);
            for (auto it = fs::recursive_directory_iterator(root, ec);
                 !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                const fs::directory_entry& entry = *it;
                // Gizli klasörler (.myengine: derleme, kayıtlar) şablonun parçası değil.
                if (entry.path().filename().string().rfind('.', 0) == 0) {
                    if (entry.is_directory()) it.disable_recursion_pending();
                    continue;
                }
                if (!entry.is_regular_file() || entry.path().extension() != ".json") continue;
                const std::string file = entry.path().filename().string();
                if (file == "project.json" || file == "template.json" || file == "input.json") continue;
                // Karo görselinin terrain dosyası sahne değildir (Scene/Autotile).
                if (file.size() > 13 && file.compare(file.size() - 13, 13, ".tileset.json") == 0) continue;
                const std::string rel = entry.path().lexically_relative(root).generic_string();
                checkFile(std::string("templates/") + tmpl + "/" + rel, entry.path());
            }
            fs::current_path(startDir, ec);
        }

        // Editörün yeni sahne şablonları ve nesne şablonları. Metin şablonları
        // çalışma klasöründeki fontu yazar: sabit bir proje kökünde kurulur.
        std::error_code cwdEc;
        fs::current_path(kSource / "templates" / "empty", cwdEc);
        const char* sceneNames[] = { "empty", "platformer", "topdown", "menu" };
        for (int k = 0; k < static_cast<int>(EntityTemplates::SceneKind::COUNT); ++k) {
            Scene scene("Sablon");
            EntityTemplates::buildScene(scene, static_cast<EntityTemplates::SceneKind>(k));
            checkScene(std::string("editor/scene_") + sceneNames[k] + ".json", scene);
        }
        {
            Scene scene("Nesneler");
            for (int k = 0; k <= static_cast<int>(EntityTemplates::Kind::UIMenu); ++k)
                EntityTemplates::create(scene, static_cast<EntityTemplates::Kind>(k), { 20.f * k, 0.f });
            checkScene("editor/entity_templates.json", scene);
        }
        fs::current_path(startDir, cwdEc);

        // Bütünüyle varsayılan: her bileşen yalnız kurulduğu haliyle.
        {
            Scene scene("Varsayilan");
            buildAllComponents(scene);
            checkScene("generated/all_defaults.json", scene);

            // Her alan varsayılan dışı: yazılan bütün sayı/mantıksal değerler değiştirilir.
            std::string text;
            SceneSerializer::serializeToString(scene, text);
            json doc = json::parse(text);
            int salt = 0;
            for (json& entity : doc["entities"])
                for (auto it = entity.begin(); it != entity.end(); ++it)
                    if (it.key() != "Tag" && it.key() != "Children") perturb(it.value(), salt);
            Scene changed("Degisik");
            const bool loaded = SceneSerializer::deserializeFromString(changed, doc.dump());
            CHECK(loaded, "perturbed scene loads");
            if (loaded) checkScene("generated/all_fields.json", changed);
        }

        // Eski ve bozuk biçimler: tests/golden/legacy/<ad>.in.json → <ad>.out.json
        std::error_code ec;
        const fs::path legacy = kGolden / "legacy";
        fs::current_path(legacy, ec);
        for (const auto& entry : fs::directory_iterator(legacy, ec)) {
            const std::string file = entry.path().filename().string();
            const std::string suffix = ".in.json";
            if (file.size() <= suffix.size() || file.compare(file.size() - suffix.size(), suffix.size(), suffix) != 0)
                continue;
            const std::string stem = file.substr(0, file.size() - suffix.size());
            checkFile("legacy/" + stem + ".out.json", entry.path());
        }
        fs::current_path(startDir, ec);
    }

    std::printf("\n[B0] System order\n");
    {
        Scene scene("Sira");
        Entity box = scene.createEntity("Kutu");
        box.addComponent<RigidBodyComponent>();
        box.addComponent<BoxColliderComponent>();
        scene.enablePhysics({ 0.f, -10.f });
        std::vector<std::string> trace;
        scene.setSystemTrace(&trace);
        scene.onUpdate(1.f / 60.f);
        scene.setSystemTrace(nullptr);
        const std::vector<std::string> expected = {
            "states", "persist", "ui", "scripts.start", "chains.build", "paths", "physics", "chains.line", "parallax", "scripts.update", "navigation",
            "animation_tree", "sprite_animation", "particles", "audio_sources", "timers", "tweens", "animation",
            "animation_tree.blend",
            "scripts.late", "cameras", "destroy_queue",
        };
        if (trace != expected) {
            std::printf("    gerçek sıra:");
            for (const std::string& s : trace) std::printf(" %s", s.c_str());
            std::printf("\n");
        }
        CHECK(trace == expected, "Scene::onUpdate runs systems in the recorded order");
    }

    if (kUpdate) std::printf("\nUpdated %d golden file(s).\n", g_updated);
    std::printf("\nResult: %d passed, %d failed\n", passes, failures);
    return failures == 0 ? 0 : 1;
}
