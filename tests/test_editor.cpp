// Editör araçları testleri (C5.3: sahne testlerinden ayrıldı). Pencere ve
// ImGui açmadan editörün saf parçalarını dener: seçim, pano, arama, varlık
// işlemleri, geçmiş, hizalama, canlı hata ayıklayıcı, kısayollar, çeviri tablosu,
// tema, shader galerisi, sprite dilimleme, yol düzenleme, durum makinesi,
// karo ayarları, güvenilen projeler, eylem kaydı.
#include "Gameplay/ScriptRegistry.h"
#include "TestHarness.h"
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


int main() {
    const TestHarness::Init harness("Editor tools");
    Runtime::useDefaultSystems();   // sahneler uygulamadaki sistem sırasıyla çalışır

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
        CHECK(TextSearch::containsQuery("Işık engelleyici", "isik") &&
              TextSearch::containsQuery("Tek yönlü platform", "YONLU") &&
              TextSearch::containsQuery("Çarpıştırıcı", "carpis") && TextSearch::containsQuery("Düğme", "") &&
              !TextSearch::containsQuery("Kamera", "ışık"),
              "menu search folds case and Turkish letters (isik finds Işık)");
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

    return TestHarness::finish("Editor tools");
}
