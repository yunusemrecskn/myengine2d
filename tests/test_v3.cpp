// ══════════════════════════════════════════════════════════════════════════
//  test_v3.cpp — v3 çekirdek mantık testleri (GL bağlamı GEREKTİRMEZ)
//  Kapsam: serializer round-trip, duplicate, EditorHistory, Tilemap resize,
//  greedy collider meshing, Tiled importer, ParticleSystem yaşam döngüsü.
// ══════════════════════════════════════════════════════════════════════════
#include "Scene/Scene.h"
#include "TestHarness.h"
#include "Runtime/DefaultSystems.h"
#include "Scene/SceneSerializer.h"
#include "Scene/Components/Components.h"
#include "Gameplay/ScriptRegistry.h"
#include "Editor/App/EditorHistory.h"
#include "SceneRender/TilemapRenderer.h"
#include "Renderer/QuadMath.h"
#include "RHI/RHITypes.h"
#include "RHI/SpriteStreams.h"
#include "Scene/Import/TiledImporter.h"
#include "Scene/Autotile.h"
#include "Systems/ParticleSystem.h"
#include "Platform/Input.h"
#include "Physics/PhysicsWorld.h"
#include "Renderer/Font.h"
#include "Renderer/RichText.h"
#include "Systems/UISystem.h"
#include "Scene/Hierarchy.h"
#include "Core/Utf8.h"
#include "Core/JobSystem.h"
#include "Renderer/Lighting2D.h"
#include "SceneRender/LightGather.h"
#include "Renderer/Geometry2D.h"
#include "SceneRender/Parallax.h"
#include "Renderer/ShaderCompiler.h"
#include "Renderer/ShaderLibrary.h"
#include "Core/Localization.h"
#include "Systems/GPUParticles.h"
#include "Core/VirtualFS.h"
#include "Platform/CrashHandler.h"
#include "Platform/PlatformPaths.h"
#include "Platform/Process.h"
#include <stdexcept>
#include <filesystem>
#include <box2d/box2d.h>
#include <SDL2/SDL.h>
#include <atomic>
#include <vector>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <cmath>
#include <cstring>
#include <limits>
#include <glm/gtc/matrix_transform.hpp>


struct DummyScript : NativeScriptComponent::ScriptBase {};

static int countEntities(Scene& s) {
    return (int)s.getRegistry().view<TagComponent>().size();
}

// Çökme işleyicisi testinin alt süreci: rapor dosyasıyla kurar ve bilerek çöker.
static int crashChild(const char* kind, const char* report) {
    CrashHandler::install("CokmeTesti", std::filesystem::u8path(report));
    if (std::strcmp(kind, "abort") == 0) std::abort();
    if (std::strcmp(kind, "throw") == 0) throw std::runtime_error("bilerek atilan istisna");
    volatile int* p = nullptr;
    *p = 42;   // geçersiz bellek erişimi
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 4 && std::strcmp(argv[1], "--crash-child") == 0) return crashChild(argv[2], argv[3]);
    Runtime::useDefaultSystems();   // sahneler uygulamadaki sistem sırasıyla çalışır
    const TestHarness::Init harness("v3 cekirdek");

    // Backend precedence and invalid values must not silently change the selected API.
    {
        auto pick = RHI::selectBackend("opengl", "metal", "vulkan");
        CHECK(pick.backend == RenderBackend::Vulkan && pick.source == "--rhi", "CLI wins over environment and preference");
        pick = RHI::selectBackend("vulkan", "opengl", "");
        CHECK(pick.backend == RenderBackend::OpenGL && pick.source == "MYENGINE_RHI", "environment wins over preference");
        pick = RHI::selectBackend("metal", "", "");
        CHECK(pick.backend == RenderBackend::Metal, "saved manual selection");
        CHECK(RHI::selectBackend("vulkan", "metal", "auto").backend == RHI::defaultBackend(), "explicit auto overrides lower-priority choices");
        CHECK(!RHI::selectBackend("opengl", "", "invalid").error.empty(), "invalid CLI rejected");
        CHECK(!RHI::selectBackend("opengl", "invalid", "").error.empty(), "invalid environment rejected");
        CHECK(RHI::selectBackend("opengl", "invalid", "metal").error.empty(), "overridden environment does not poison CLI");
    }

    // ── C5.5: çökme işleyicisi ──────────────────────────────────────────
    printf("\n[C5.5] Cokme isleyicisi\n");
    if (CrashHandler::installed()) {   // sanitizer'lı derlemede kurulmaz (ASan raporlar)
        const std::string exe = PlatformPaths::executablePath().u8string();
        for (const char* kind : { "segv", "abort", "throw" }) {
            const std::filesystem::path report =
                std::filesystem::temp_directory_path() / (std::string("myengine_crash_") + kind + ".log");
            std::error_code ec;
            std::filesystem::remove(report, ec);
            std::string out;
            const int code = Process::capture({ exe, "--crash-child", kind, report.u8string() }, out);
            std::string text;
            std::ifstream in(report, std::ios::binary);
            text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            in.close();
            int frames = 0;
            for (size_t at = text.find('\n'); at != std::string::npos; at = text.find('\n', at + 1)) ++frames;
            const std::string label = std::string("cokme (") + kind + "): surec hata koduyla kapanir, rapor basligi + yigin izi";
            CHECK(code != 0 && text.find("CokmeTesti") != std::string::npos && frames >= 4, label.c_str());
            if (std::strcmp(kind, "segv") == 0)
                CHECK(text.find("SIGSEGV") != std::string::npos || text.find("ACCESS_VIOLATION") != std::string::npos,
                      "cokme: nedeni (gecersiz bellek erisimi) yazilir");
#if !defined(_WIN32)   // MSVC'de metin CRT'nin terminate yoluna bağlı; rapor yine yazılır
            if (std::strcmp(kind, "throw") == 0)
                CHECK(out.find("bilerek atilan istisna") != std::string::npos,
                      "cokme: yakalanmamis istisnanin metni yazilir");
#endif
            std::filesystem::remove(report, ec);
        }
    }
    ScriptRegistry::registerScript<DummyScript>("Dummy");

    // ── 1) Serializer round-trip ────────────────────────────────────────
    printf("\n[1] Serializer round-trip\n");
    {
        Scene a("T");
        Entity sp = a.createEntity("Kutu");
        sp.getComponent<TransformComponent>().position = { 10, 20, 0 };
        auto& s = sp.addComponent<SpriteComponent>();
        s.size = { 48, 48 }; s.color = { 1, .5f, .25f, 1 }; s.layer = 3;
        auto& rb = sp.addComponent<RigidBodyComponent>();
        rb.type = RigidBodyComponent::BodyType::Kinematic;
        sp.addComponent<BoxColliderComponent>().size = { 48, 48 };
        ScriptRegistry::bindTo(a.getRegistry(), sp.getHandle(), "Dummy");

        Entity cam = a.createEntity("Cam");
        cam.addComponent<CameraComponent>().zoom = 1.5f;

        Entity tmE = a.createEntity("Harita");
        auto& tm = tmE.addComponent<TilemapComponent>();
        tm.width = 6; tm.height = 4; tm.cellSize = 32; tm.ensureSize();
        tm.set(0, 3, 1); tm.set(1, 3, 2); tm.set(5, 0, 7);
        tm.tilesetColumns = 4; tm.tilesetRows = 2;

        Entity pe = a.createEntity("FX");
        auto& em = pe.addComponent<ParticleEmitterComponent>();
        em.emissionRate = 77.f; em.colorStart = { .1f, .2f, .3f, .4f };

        std::string s1, s2;
        CHECK(SceneSerializer::serializeToString(a, s1), "serializeToString");

        Scene b("T2");
        CHECK(SceneSerializer::deserializeFromString(b, s1), "deserializeFromString");
        CHECK(countEntities(b) == 4, "entity sayisi korunur (4)");

        SceneSerializer::serializeToString(b, s2);
        CHECK(s1 == s2, "round-trip bayt-esit (s1 == s2)");

        // içerik doğrulama
        auto h = b.findByTag("Harita");
        CHECK(h != entt::null, "Tilemap entity bulunur");
        auto& tmB = b.getRegistry().get<TilemapComponent>(h);
        CHECK(tmB.at(0, 3) == 1 && tmB.at(1, 3) == 2 && tmB.at(5, 0) == 7,
              "tile verisi korunur");
        auto fx = b.findByTag("FX");
        CHECK(std::fabs(b.getRegistry().get<ParticleEmitterComponent>(fx)
                        .emissionRate - 77.f) < 1e-4, "emitter alanlari korunur");
        auto k = b.findByTag("Kutu");
        CHECK(b.getRegistry().get<NativeScriptComponent>(k).scriptName == "Dummy",
              "script adi korunur");
    }

    // ── 2) duplicateEntity ──────────────────────────────────────────────
    printf("\n[2] duplicateEntity\n");
    {
        Scene a("T");
        Entity e = a.createEntity("Orijinal");
        e.getComponent<TransformComponent>().position = { 100, 100, 0 };
        e.addComponent<SpriteComponent>().layer = 5;
        e.addComponent<CameraComponent>().primary = true;

        entt::entity copy = SceneSerializer::duplicateEntity(a, e.getHandle());
        CHECK(copy != entt::null, "kopya olusur");
        CHECK(countEntities(a) == 2, "entity sayisi 2");
        auto& reg = a.getRegistry();
        CHECK(reg.get<TagComponent>(copy).name == "Orijinal (kopya)", "isim (kopya)");
        CHECK(reg.get<TransformComponent>(copy).position.x == 124.f, "konum kaydirilir");
        CHECK(reg.get<SpriteComponent>(copy).layer == 5, "sprite alanlari kopyalanir");
        CHECK(reg.get<CameraComponent>(copy).primary == false, "kopya primary DEGIL");
    }

    // ── 3) EditorHistory undo/redo ──────────────────────────────────────
    printf("\n[3] EditorHistory\n");
    {
        auto sc = std::make_shared<Scene>("Editor");
        sc->createEntity("A");
        EditorHistory hist;
        hist.reset(*sc);
        CHECK(!hist.canUndo(), "baslangicta undo yok");
        CHECK(!hist.push(*sc), "degisiklik yokken push=false (dedupe)");

        sc->createEntity("B");
        CHECK(hist.push(*sc), "degisiklikte push=true");
        sc->createEntity("C");
        hist.push(*sc);
        CHECK(countEntities(*sc) == 3 && hist.undoDepth() == 2, "2 adim birikti");

        CHECK(hist.undo(sc), "undo calisir");
        CHECK(countEntities(*sc) == 2, "undo: 3 -> 2 entity");
        CHECK(hist.undo(sc) && countEntities(*sc) == 1, "undo: 2 -> 1");
        CHECK(!hist.canUndo(), "taban asilamaz");
        CHECK(hist.redo(sc) && countEntities(*sc) == 2, "redo: 1 -> 2");
        sc->createEntity("D");
        hist.push(*sc);
        CHECK(!hist.canRedo(), "yeni dal redo'yu temizler");
    }

    // ── 4) Tilemap resize ───────────────────────────────────────────────
    printf("\n[4] Tilemap resize\n");
    {
        TilemapComponent tm;
        tm.width = 4; tm.height = 4; tm.ensureSize();
        tm.set(2, 1, 5);
        tm.resize(10, 10);
        CHECK(tm.at(2, 1) == 5, "buyutmede icerik korunur");
        CHECK((int)tm.tiles.size() == 100, "tiles boyutu 100");
        tm.resize(3, 2);
        CHECK(tm.at(2, 1) == 5, "kucultmede kesisim korunur");
        CHECK(tm.at(9, 9) == 0 && (int)tm.tiles.size() == 6, "tasan hucreler atilir");
    }

    // ── 5) Greedy collider meshing ──────────────────────────────────────
    printf("\n[5] Greedy collider uretimi\n");
    {
        Scene a("T");
        Entity mE = a.createEntity("M");
        mE.getComponent<TransformComponent>().position = { 0, 0, 0 };
        auto& tm = mE.addComponent<TilemapComponent>();
        tm.width = 8; tm.height = 3; tm.cellSize = 32; tm.ensureSize();
        // 2x2 blok (satir 0-1, sutun 2-3) + tam dolu alt satir (satir 2)
        tm.set(2, 0, 1); tm.set(3, 0, 1);
        tm.set(2, 1, 1); tm.set(3, 1, 1);
        for (int c = 0; c < 8; c++) tm.set(c, 2, 1);

        int made = TilemapRenderer::generateColliders(a);
        // Beklenen: sutun2-3 tam boy (2x3) + kalan alt satir 2 parca (2x1, 4x1)
        CHECK(made == 3, "12 dolu hucre -> 3 birlesik collider");

        bool foundTall = false;
        a.getRegistry().view<TagComponent, BoxColliderComponent>().each(
            [&](const TagComponent& t, const BoxColliderComponent& bc) {
                if (t.name != "TilemapCollider") return;
                if (std::fabs(bc.size.x - 64.f) < 0.1f &&
                    std::fabs(bc.size.y - 96.f) < 0.1f) foundTall = true;
            });
        CHECK(foundTall, "2x3'luk (64x96 px) birlesik kutu var");

        // Collider'lar haritanın çocuğudur: harita taşınınca onlar da gider.
        mE.getComponent<TransformComponent>().position = { 100.f, 50.f, 0.f };
        bool followsMap = true;
        int children = 0;
        a.getRegistry().view<TagComponent, BoxColliderComponent>().each(
            [&](entt::entity e, const TagComponent& t, const BoxColliderComponent& bc) {
                if (t.name != "TilemapCollider") return;
                ++children;
                const glm::vec2 w = Hierarchy::world(a.getRegistry(), e).position;
                followsMap = followsMap && Hierarchy::parent(a.getRegistry(), e) == mE.getHandle() &&
                             w.x >= 100.f && w.x <= 100.f + 8 * 32.f &&
                             w.y <= 50.f && w.y >= 50.f - 3 * 32.f && bc.size.x > 0.f;
            });
        CHECK(children == 3 && followsMap, "collider'lar haritanin cocugu, onunla tasinir");
    }

    // ── 6) Tiled importer ───────────────────────────────────────────────
    printf("\n[6] TiledImporter (.tmj)\n");
    {
        const char* tmj = R"({
          "width": 4, "height": 3, "tilewidth": 32, "tileheight": 32,
          "tilesets": [{ "firstgid": 1, "columns": 4, "tilecount": 8,
                         "image": "yok_boyle_dosya.png",
                         "imagewidth": 128, "imageheight": 64,
                         "tiles": [
                           { "id": 1, "animation": [ { "tileid": 1, "duration": 200 },
                                                     { "tileid": 2, "duration": 200 } ] },
                           { "id": 3, "properties": [ { "name": "shape", "type": "string", "value": "oneway" },
                                                      { "name": "hasar", "type": "int", "value": 3 } ] } ] }],
          "layers": [
            { "type": "tilelayer", "name": "Zemin", "visible": true,
              "width": 4, "height": 3, "opacity": 0.8,
              "data": [0,0,0,0, 2147483649, 2, 0, 0, 1,1,1,1] },
            { "type": "tilelayer", "name": "Dekor", "visible": true,
              "width": 4, "height": 3, "data": [0,6,0,0, 0,0,0,0, 0,0,0,0],
              "properties": [{ "name": "colliders", "type": "bool", "value": false }] },
            { "type": "tilelayer", "name": "Gizli", "visible": false,
              "width": 4, "height": 3, "data": [1,1,1,1,1,1,1,1,1,1,1,1] },
            { "type": "objectgroup", "name": "Nesneler", "objects": [] }
          ]
        })";
        std::ofstream("test_map.tmj") << tmj;

        Scene a("T");
        std::string err;
        int n = TiledImporter::importTMJ(a, "test_map.tmj", &err);
        CHECK(n == 2, "2 gorunur katman aktarilir (gizli atlanir)");

        auto h = a.findByTag("Zemin");
        CHECK(h != entt::null, "katman adi entity adi olur");
        auto& tm = a.getRegistry().get<TilemapComponent>(h);
        CHECK(tm.width == 4 && tm.height == 3, "harita boyutu 4x3");
        CHECK(tm.at(0, 1) == 1, "flip bayragi (0x80000000) temizlenir -> gid 1");
        CHECK(tm.at(1, 1) == 2 && tm.at(0, 2) == 1, "gid'ler dogru esler");
        CHECK(std::fabs(tm.tint.a - 0.8f) < 1e-4, "opacity -> tint.a");
        CHECK(tm.tilesetColumns == 4 && tm.tilesetRows == 2, "tileset 4x2");
        CHECK(tm.generateColliders == true, "Zemin: collider uretimi varsayilan ACIK");
        auto d = a.findByTag("Dekor");
        CHECK(d != entt::null &&
              a.getRegistry().get<TilemapComponent>(d).generateColliders == false,
              "Dekor: colliders=false ozelligi okunur");
        CHECK(tm.tilesetPath == "yok_boyle_dosya.png", "tileset yolu projeye goreli yazilir");
        {
            Autotile::Tileset settings;
            const bool loaded = Autotile::load("yok_boyle_dosya.png", settings);
            const Autotile::TileInfo& water = settings.info(2);
            const Autotile::TileInfo& ledge = settings.info(4);
            CHECK(loaded && water.frames == std::vector<int>({ 2, 3 }) && std::fabs(water.fps - 5.f) < 1e-3f &&
                  ledge.shape == Autotile::TileShape::OneWay && ledge.props.count("hasar") && ledge.props.at("hasar") == "3",
                  "Tiled karo animasyonu ve ozellikleri karo ayarlarina aktarilir");
        }
        std::remove("yok_boyle_dosya.tileset.json");
        std::remove("test_map.tmj");

        // Bozuk/beklenmedik dosyalar cokertmez, yarim katman birakmaz.
        const char* broken = R"({ "tilesets": [{ "firstgid": "bir" }],
          "layers": [ { "type": "tilelayer", "name": 5, "width": 2, "height": 1, "data": [1,1] } ] })";
        std::ofstream("broken_map.tmj") << broken;
        Scene b("B");
        const size_t before = b.getRegistry().view<TagComponent>().size();
        bool threw = false;
        try { n = TiledImporter::importTMJ(b, "broken_map.tmj", &err); } catch (...) { threw = true; }
        CHECK(!threw && n == 0 && b.getRegistry().view<TagComponent>().size() == before,
              "bozuk Tiled dosyasi reddedilir, sahne degismez");
        std::ofstream("broken_map.tmj") << R"({ "infinite": true, "tilesets": [], "layers": [] })";
        n = TiledImporter::importTMJ(b, "broken_map.tmj", &err);
        CHECK(n == 0 && err.find("Infinite") != std::string::npos, "sonsuz harita anlasilir mesajla reddedilir");
        std::remove("broken_map.tmj");
    }

    // ── 7) ParticleSystem yasam dongusu ─────────────────────────────────
    printf("\n[7] ParticleSystem\n");
    {
        Scene a("T");
        Entity e = a.createEntity("Emitter");
        auto& em = e.addComponent<ParticleEmitterComponent>();
        em.emissionRate = 100.f; em.maxParticles = 50;
        em.lifeMin = em.lifeMax = 0.5f;

        ParticleSystem::update(a, 0.1f);
        int alive = ParticleSystem::aliveCount(a.getRegistry());
        CHECK(alive >= 9 && alive <= 11, "0.1s @ 100/s -> ~10 parcacik");

        for (int i = 0; i < 100; i++) ParticleSystem::update(a, 0.05f);
        CHECK(ParticleSystem::aliveCount(a.getRegistry()) <= 50, "maxParticles asilamaz");

        // preview filtresi
        em.emitting = false;
        for (int i = 0; i < 30; i++) ParticleSystem::update(a, 0.05f);
        CHECK(ParticleSystem::aliveCount(a.getRegistry()) == 0, "yayilim durunca havuz boşalir");

        // burst + autoDestroy
        int before = countEntities(a);
        ParticleSystem::spawnBurst(a, { 0, 0 }, 20, { 1,1,1,1 }, { 1,1,1,0 });
        CHECK(countEntities(a) == before + 1, "burst FX entity'si dogar");
        CHECK(ParticleSystem::aliveCount(a.getRegistry()) == 20, "20 parcacik doldu");
        for (int i = 0; i < 60; i++) ParticleSystem::update(a, 0.05f);
        CHECK(countEntities(a) == before, "havuz bosalinca FX kendini yok eder");

        // Olen parcacik siradakileri karistirmaz (yari saydamda cizim sirasi titremesin).
        Entity o = a.createEntity("Sira");
        auto& order = o.addComponent<ParticleEmitterComponent>();
        order.emitting = false;
        order.gravity = 0.f;
        const float lifes[5] = { 0.05f, 1.f, 0.05f, 1.f, 1.f };
        for (int i = 0; i < 5; ++i) {
            ParticleEmitterComponent::Particle p;
            p.pos = { static_cast<float>(i), 0.f };
            p.vel = { 0.f, 0.f };
            p.life = p.maxLife = lifes[i];
            order.pool.push_back(p);
        }
        ParticleSystem::update(a, 0.1f);
        CHECK(order.pool.size() == 3 && order.pool[0].pos.x == 1.f && order.pool[1].pos.x == 3.f &&
              order.pool[2].pos.x == 4.f, "olen parcaciklar silinince kalanlarin dogum sirasi korunur");
    }

    // ── 8) Input kenar olaylari ─────────────────────────────────────────
    printf("\n[8] Input edge events\n");
    {
        Input::beginFrame();
        SDL_Event down{};
        down.type = SDL_KEYDOWN;
        down.key.keysym.sym = SDLK_a;
        down.key.repeat = 0;
        Input::processEvent(down);
        SDL_Event up{};
        up.type = SDL_KEYUP;
        up.key.keysym.sym = SDLK_a;
        Input::processEvent(up);
        CHECK(Input::isKeyPressed(SDLK_a),
              "ayni karede keydown kaybolmaz");
        CHECK(Input::isKeyReleased(SDLK_a),
              "ayni karede keyup kaybolmaz");
        CHECK(!Input::isKeyHeld(SDLK_a), "keyup sonrasi held=false");

        Input::beginFrame();
        SDL_Event motion{};
        motion.type = SDL_MOUSEMOTION;
        motion.motion.xrel = 3; motion.motion.yrel = -2;
        Input::processEvent(motion);
        motion.motion.xrel = 4; motion.motion.yrel = 5;
        Input::processEvent(motion);
        const glm::vec2 delta = Input::getMouseDelta();
        CHECK(delta.x == 7.f && delta.y == 3.f,
              "mouse delta olaylari frame boyunca birikir");

        Input::beginFrame();
        down.key.keysym.sym = SDLK_d;
        Input::processEvent(down);
        SDL_Event focus{};
        focus.type = SDL_WINDOWEVENT;
        focus.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
        Input::processEvent(focus);
        CHECK(!Input::isKeyHeld(SDLK_d) && Input::isKeyReleased(SDLK_d),
              "odak kaybinda takili tus temizlenir");
    }

    // ── 9) Box2D sensor ve idempotent body ──────────────────────────────
    printf("\n[9] Physics sensor events\n");
    {
        Scene a("PhysicsTest");
        Entity sensor = a.createEntity("Sensor");
        auto& sensorBody = sensor.addComponent<RigidBodyComponent>();
        sensorBody.type = RigidBodyComponent::BodyType::Static;
        auto& sensorShape = sensor.addComponent<BoxColliderComponent>();
        sensorShape.size = {64.f, 64.f};
        sensorShape.isSensor = true;

        Entity visitor = a.createEntity("Visitor");
        auto& visitorBody = visitor.addComponent<RigidBodyComponent>();
        visitorBody.type = RigidBodyComponent::BodyType::Dynamic;
        visitorBody.gravityScale = 0.f;
        visitor.addComponent<BoxColliderComponent>().size = {32.f, 32.f};

        int begins = 0, ends = 0;
        a.setOnCollisionBegin([&](Scene&, const CollisionInfo&) { ++begins; });
        a.setOnCollisionEnd([&](Scene&, const CollisionInfo&) { ++ends; });
        a.enablePhysics({0.f, 0.f});
        PhysicsWorld* physics = a.getPhysicsWorld();
        physics->step(1.f / 60.f);
        CHECK(begins > 0, "sensor overlap begin callback gelir");

        void* originalHandle = visitorBody.runtimeBody;
        physics->createBodyForEntity(visitor.getHandle());
        CHECK(visitorBody.runtimeBody == originalHandle,
              "createBodyForEntity ikinci govde uretmez");

        auto bodyId = *static_cast<b2BodyId*>(visitorBody.runtimeBody);
        b2Body_SetTransform(bodyId, {10.f, 0.f}, b2Rot_identity);
        physics->step(1.f / 60.f);
        CHECK(ends > 0, "sensor overlap end callback gelir");
    }

    // ── 10) QuadMath: 2D afin yol == eski matris yolu ───────────────────
    printf("\n[10] QuadMath kose esitligi\n");
    {
        struct Case { glm::vec2 pos, size, scale; float deg; };
        const Case cases[] = {
            { {   0.f,    0.f }, { 40.f, 40.f }, {  1.f,   1.f },    0.f },
            { { 100.f,  -50.f }, { 64.f, 32.f }, {  1.f,   1.f },   90.f },
            { { 1234.5f, -987.25f }, { 48.f, 20.f }, { 1.3f, 0.7f }, 33.7f },
            { { -310.f,  77.f }, { 40.f, 40.f }, { -1.f,   1.f }, -145.f },
            { {   12.f,  12.f }, { 16.f, 24.f }, {  1.f,  -2.f },  271.f },
            { {  -64.f, 500.f }, { 90.f, 10.f }, { -0.5f, -1.5f },  12.5f },
        };
        const glm::vec4 local[4] = { {0,0,0,1}, {1,0,0,1}, {1,1,0,1}, {0,1,0,1} };
        float worst = 0.f;
        for (const Case& c : cases) {
            // Eski yol: TransformComponent::getMatrix · scale(size) · translate(-0.5)
            glm::mat4 m(1.f);
            m = glm::translate(m, glm::vec3(c.pos, 0.f));
            m = glm::rotate(m, glm::radians(c.deg), glm::vec3(0.f, 0.f, 1.f));
            m = glm::scale(m, glm::vec3(c.scale, 1.f));
            m = glm::scale(m, glm::vec3(c.size, 1.f));
            m = glm::translate(m, glm::vec3(-0.5f, -0.5f, 0.f));

            glm::vec2 got[4];
            quadCorners(c.pos, quadAxes(c.size * c.scale, glm::radians(c.deg)), got);
            for (int i = 0; i < 4; ++i) {
                const glm::vec4 want = m * local[i];
                const float tol = 1e-4f * std::max(1.f, std::fabs(want.x) + std::fabs(want.y));
                const float err = std::max(std::fabs(want.x - got[i].x),
                                           std::fabs(want.y - got[i].y));
                worst = std::max(worst, err / tol);
            }
        }
        CHECK(worst <= 1.f, "koseler (BL,BR,TR,TL) matris yoluyla ayni (aci, olcek, ayna)");

        glm::vec2 id[4];
        quadCorners({ 10.f, 20.f }, quadAxes({ 4.f, 2.f }, 0.f), id);
        CHECK(id[0] == glm::vec2(8.f, 19.f) && id[2] == glm::vec2(12.f, 21.f),
              "donussuz quad tam sayilarda birebir");
    }

    // ── 11) Instance biçimi: RGBA8 paketleme + bellek düzeni ─────────────
    printf("\n[11] QuadInstance / packRGBA8\n");
    {
        CHECK(packRGBA8({ 1.f, 0.f, 0.f, 1.f }) == 0xFF0000FFu, "kirmizi opak = 0xFF0000FF");
        CHECK(packRGBA8({ 0.f, 0.f, 0.f, 0.f }) == 0u, "saydam siyah = 0");
        const float nan = std::numeric_limits<float>::quiet_NaN();
        CHECK(packRGBA8({ 2.f, -1.f, nan, 0.25f }) == (255u | (64u << 24)),
              "kirpma: >1 -> 255, <0 ve NaN -> 0, 0.25 -> 64");
        bool roundTrip = true;
        for (int i = 0; i <= 255; ++i) {
            const float v = static_cast<float>(i) / 255.f;
            roundTrip &= (packRGBA8({ v, v, v, v }) & 0xFFu) == static_cast<unsigned>(i);
        }
        CHECK(roundTrip, "k/255 -> k (256 degerin hepsi en yakina yuvarlanir)");

        // Bellekte bayt sırası R,G,B,A (GL/Vulkan/Metal normalize formatlarıyla aynı)
        const std::uint32_t packed = packRGBA8({ 10.f / 255.f, 20.f / 255.f,
                                                 30.f / 255.f, 40.f / 255.f });
        unsigned char bytes[4];
        std::memcpy(bytes, &packed, 4);
        CHECK(bytes[0] == 10 && bytes[1] == 20 && bytes[2] == 30 && bytes[3] == 40,
              "bayt sirasi R,G,B,A");
        CHECK(sizeof(QuadInstance) == 64 && RHI::kMaxInstanceBytesPerBatch == 640000,
              "instance 64 bayt, batch 640 KB");
    }

    // ── Unicode metin: UTF-8 çözme ve Türkçe glyph'ler ────────────────────
    printf("\n[Unicode] UTF-8 ve font glyph'leri\n");
    {
        auto decode = [](const std::string& text) {
            std::vector<uint32_t> out;
            for (std::size_t i = 0; i < text.size();) out.push_back(Utf8::next(text, i));
            return out;
        };
        const auto tr = decode("a\xC5\x9F\xC4\xB0\xE2\x82\xAC");   // a ş İ €
        CHECK(tr.size() == 4 && tr[0] == 'a' && tr[1] == 0x15F && tr[2] == 0x130 && tr[3] == 0x20AC,
              "UTF-8: 1, 2 ve 3 baytlik harfler cozulur");
        const auto bad = decode("\xC5" "a\xFF\xC0\xAF");   // yarim, gecersiz, asiri uzun
        CHECK(bad.size() == 5 && bad[0] == Utf8::kReplacement && bad[1] == 'a' &&
              bad[2] == Utf8::kReplacement && bad[3] == Utf8::kReplacement,
              "UTF-8: bozuk bayt sonraki harfi yutmaz");

        Font font;
        const std::string path = std::string(MYENGINE_TEST_SOURCE_DIR) + "/Assets/fonts/Inter.ttf";
        CHECK(font.buildFromFile(path, 32.f), "font atlasi GPU'suz kurulur");
        bool turkish = true;
        for (uint32_t cp : { 0x15Fu, 0x15Eu, 0x11Fu, 0x11Eu, 0x131u, 0x130u,
                             0xE7u, 0xC7u, 0xF6u, 0xD6u, 0xFCu, 0xDCu })
            turkish = turkish && font.hasGlyph(cp);
        CHECK(turkish, "Turkce harflerin hepsi atlasta");
        CHECK(font.glyphCount() > 300 && font.getAtlasSize() >= 256, "Latin-1 ve Latin-A atlasta");
        const GlyphInfo* unknown = font.getGlyph(0x4E2D);   // atlasta olmayan harf
        CHECK(unknown != nullptr && unknown == font.getGlyph('?'), "olmayan harf '?' ile cizilir");
        CHECK(font.measureWidth("\xC5\x9F" "e") > font.measureWidth("e"),
              "cok baytli harf genislige bir kez sayilir");
        CHECK(std::fabs(font.measureWidth("abc\nabcdef") - font.measureWidth("abcdef")) < 0.01f,
              "cok satirli metinde en genis satir olculur");
        CHECK(font.kerning('A', 'V') < 0.f, "kerning uygulanir (AV)");

        // C1.7: atlasta olmayan ama fontta bulunan harfler istenince eklenir.
        const std::size_t before = font.glyphCount();
        const GlyphInfo* zhe = font.getGlyph(0x416);   // Ж (Kiril)
        CHECK(zhe && zhe != font.getGlyph('?') && font.glyphCount() == before + 1 && zhe->advance > 0.f,
              "Kiril harf atlasa sonradan eklenir");
        const int sizeBefore = font.getAtlasSize();
        for (uint32_t cp = 0x370; cp <= 0x52F; ++cp) (void)font.getGlyph(cp);   // Yunan + Kiril
        const GlyphInfo* a = font.getGlyph('A');
        const GlyphInfo* last = font.getGlyph(0x44F);   // я
        CHECK(font.getAtlasSize() >= sizeBefore && font.glyphCount() > before + 200 &&
              a->uv1.x <= 1.f && a->uv1.y <= 1.f && last->uv1.y <= 1.f && last->uv0.y >= 0.f &&
              last->uv1.y > last->uv0.y,
              "atlas buyur, eski ve yeni harflerin UV'leri gecerli kalir");
        Font big;
        CHECK(big.buildFromFile(path, 64.f) && big.hasGlyph(0x416) &&
              std::fabs(big.getGlyph(0x416)->size.y - zhe->size.y * 2.f) < 0.5f,
              "ayni dosyanin baska puntosu eklenen harfi paylasir");
        CHECK(font.getGlyph(0x4E2D) == font.getGlyph('?'), "fontta olmayan harf yine '?' (tekrar aranmaz)");

        // C1.7: zengin metin ve satır düzeni
        const glm::vec4 white(1.f);
        const auto colored = RichText::parse("a[color=#ff0000]b[b]c[/b][/color]d", white);
        CHECK(colored.size() == 4 && colored[1].text == "b" && colored[1].color == glm::vec4(1.f, 0.f, 0.f, 1.f) &&
              colored[2].bold && colored[2].color.r == 1.f && colored[2].color.g == 0.f &&
              colored[3].text == "d" && colored[3].color == white && !colored[3].bold,
              "zengin metin: renk ve kalin ic ice, etiket kapaninca eski stil");
        const auto icon = RichText::parse("x[img] ui/coin.png [/img]y", white);
        CHECK(icon.size() == 3 && icon[1].image == "ui/coin.png" && icon[1].text.empty(), "zengin metin: simge");
        CHECK(RichText::plain(RichText::parse("[foo]a[[b] [color=nope]c", white)) == "[foo]a[b] [color=nope]c",
              "taninmayan etiket ve [[ oldugu gibi yazilir");
        CHECK(RichText::parse("[b]x[/b]", white, /*rich=*/false)[0].text == "[b]x[/b]", "zengin metin kapali: duz yazi");
        const auto half = RichText::parse("[color=#fff8]s[/color]", glm::vec4(1.f, 1.f, 1.f, 0.5f));
        CHECK(std::fabs(half[0].color.a - (8.f / 15.f) * 0.5f) < 0.01f, "etiketli renk de yazinin saydamligiyla solar");

        const float twoWords = font.measureWidth("bir iki");
        const RichText::Block wrapped = RichText::layout(font, RichText::parse("bir iki uc dort bes alti", white),
                                                         1.f, twoWords + 2.f);
        bool fits = true;
        for (const auto& l : wrapped.lines) fits = fits && l.width <= twoWords + 2.5f;
        CHECK(wrapped.lines.size() >= 3 && fits && wrapped.lines[0].spans[0].text == "bir iki" &&
              std::fabs(wrapped.height - font.getLineHeight() * static_cast<float>(wrapped.lines.size())) < 0.01f,
              "satir kaydirma kelime sinirindan, satirlar genislige sigar");
        const RichText::Block lines = RichText::layout(font, RichText::parse("kisa\nuzun satir", white), 2.f);
        CHECK(lines.lines.size() == 2 && std::fabs(lines.width - font.measureWidth("uzun satir") * 2.f) < 0.01f,
              "kaydirmasiz: '\\n' satir boler, en genis satir olculur (olcekle)");
        const RichText::Block split = RichText::layout(font, RichText::parse("aaaaaaaaaaaaaaaaaaaa", white), 1.f,
                                                       font.measureWidth("aaaaa") + 0.5f);
        CHECK(split.lines.size() >= 4, "sigmayan uzun kelime harften bolunur");
        const float narrow = font.measureWidth("aaaaa") + 0.5f;
        const RichText::Block late = RichText::layout(font, RichText::parse("ab aaaaaaaaaaaaaaaaaaaa", white), 1.f, narrow);
        bool lateFits = late.lines.size() >= 5;
        for (const auto& l : late.lines) lateFits = lateFits && l.width <= narrow + 0.01f;
        CHECK(lateFits, "ilk kelime olmayan uzun kelime de bolunur (tasmaz)");
        const std::vector<std::string> uiLines = UI::wrapText(font, "ab aaaaaaaaaaaaaaaaaaaa", narrow);
        bool uiFits = uiLines.size() >= 5 && uiLines[0] == "ab";
        for (const std::string& l : uiLines) uiFits = uiFits && font.measureWidth(l) <= narrow + 0.01f;
        CHECK(uiFits, "arayuz yazisi: ilk kelime olmayan uzun kelime de bolunur");
    }

    // ── Malzeme ayarları: örnekleme kodu + serileştirme ────────────────
    printf("\n[Malzeme] karisim / filtre / tekrar\n");
    {
        const SamplerCode code = makeSamplerCode(SamplerFilter::Nearest, TextureWrap::Mirror);
        CHECK(samplerFilterOf(code) == SamplerFilter::Nearest &&
              samplerWrapOf(code) == TextureWrap::Mirror, "ornekleme kodu filtre+kenar tasir");
        CHECK(makeSamplerCode(SamplerFilter::Default, TextureWrap::Clamp) == 0,
              "varsayilan kod 0 (eski davranis)");
        CHECK(resolveSamplerFilter(0, TextureFilter::LinearMipmap) == TextureFilter::LinearMipmap &&
              resolveSamplerFilter(makeSamplerCode(SamplerFilter::Linear, TextureWrap::Clamp),
                                   TextureFilter::Nearest) == TextureFilter::Linear,
              "filtre cozumu: varsayilan dokunun kendisi, digerleri ezer");

        Scene a("M");
        Entity e = a.createEntity("Isik");
        auto& sp = e.addComponent<SpriteComponent>();
        sp.blend = BlendMode::Add;
        sp.filter = SamplerFilter::Nearest;
        sp.wrap = TextureWrap::Repeat;
        sp.tiling = { 4.f, 2.5f };
        auto& pe = e.addComponent<ParticleEmitterComponent>();
        pe.blend = BlendMode::Multiply;
        Entity plain = a.createEntity("Duz");
        plain.addComponent<SpriteComponent>();
        Entity map = a.createEntity("Harita");
        map.addComponent<TilemapComponent>().filter = SamplerFilter::Linear;

        std::string text;
        CHECK(SceneSerializer::serializeToString(a, text), "malzemeli sahne yazilir");
        CHECK(text.find("\"blend\":\"add\"") != std::string::npos &&
              text.find("\"wrap\":\"repeat\"") != std::string::npos,
              "ayarlar okunur adlarla yazilir");
        CHECK(text.find("\"blend\":\"mix\"") == std::string::npos &&
              text.find("\"wrap\":\"clamp\"") == std::string::npos,
              "varsayilan degerler dosyaya yazilmaz");

        Scene b("M2");
        CHECK(SceneSerializer::deserializeFromString(b, text), "malzemeli sahne okunur");
        bool spriteOk = false, particleOk = false, plainOk = false, mapOk = false;
        b.getRegistry().view<TagComponent>().each([&](entt::entity id, TagComponent& tag) {
            auto& reg = b.getRegistry();
            if (tag.name == "Isik") {
                const auto& s2 = reg.get<SpriteComponent>(id);
                spriteOk = s2.blend == BlendMode::Add && s2.filter == SamplerFilter::Nearest &&
                           s2.wrap == TextureWrap::Repeat && s2.tiling == glm::vec2(4.f, 2.5f);
                particleOk = reg.get<ParticleEmitterComponent>(id).blend == BlendMode::Multiply;
            } else if (tag.name == "Duz") {
                const auto& s2 = reg.get<SpriteComponent>(id);
                plainOk = s2.blend == BlendMode::Mix && s2.filter == SamplerFilter::Default &&
                          s2.wrap == TextureWrap::Clamp && s2.tiling == glm::vec2(1.f, 1.f);
            } else if (tag.name == "Harita") {
                mapOk = reg.get<TilemapComponent>(id).filter == SamplerFilter::Linear;
            }
        });
        CHECK(spriteOk, "sprite karisim/filtre/tekrar/doseme geri okunur");
        CHECK(particleOk, "parcacik karisimi geri okunur");
        CHECK(plainOk, "ayarsiz sprite varsayilanlarla okunur");
        CHECK(mapOk, "tilemap filtresi geri okunur");

        std::string bad = text;
        bad.replace(bad.find("\"add\""), 5, "\"neon\"");
        Scene c("M3");
        CHECK(!SceneSerializer::deserializeFromString(c, bad), "bilinmeyen karisim adi reddedilir");
    }

    // ── Görüntü ortamı (arka plan + ekran efektleri) ──────────────────
    printf("\n[Ortam] arka plan ve ekran efektleri\n");
    {
        CHECK(!EnvironmentSettings{}.postEnabled(), "varsayilan ortamda efekt yok");
        Scene plain("Duz");
        std::string plainText;
        SceneSerializer::serializeToString(plain, plainText);
        CHECK(plainText.find("environment") == std::string::npos,
              "varsayilan ortam dosyaya yazilmaz");

        Scene a("Efekt");
        EnvironmentSettings& env = a.settings().environment;
        env.background = { 0.2f, 0.1f, 0.05f, 1.f };
        env.glow = true;
        env.glowIntensity = 2.f;
        env.glowThreshold = 0.4f;
        env.glowSpread = 1.5f;
        env.adjust = true;
        env.saturation = 0.3f;
        env.tint = { 1.f, 0.9f, 0.8f };
        env.vignette = true;
        env.vignetteColor = { 0.1f, 0.f, 0.2f };
        CHECK(env.postEnabled(), "efekt acikken postEnabled");
        std::string text;
        CHECK(SceneSerializer::serializeToString(a, text) &&
              text.find("\"environment\"") != std::string::npos, "ortam yazilir");
        Scene b("Okunan");
        CHECK(SceneSerializer::deserializeFromString(b, text), "ortamli sahne okunur");
        CHECK(b.settings().environment == env, "ortam ayarlari birebir geri okunur");
    }

    // ── 2D aydınlatma: gölge haritası çekirdeği ve kurulum ──────────────
    printf("\n[Isik] golge haritasi, dis hat, kurulum\n");
    {
        using Lighting2D::Segment;
        const int n = RHI::kShadowBins;
        auto binOf = [n](float angle) {   // shader eşlemesi: u = atan/2π + 0.5
            return static_cast<int>((angle / (2.f * 3.14159265f) + 0.5f) * n) % n;
        };
        std::vector<float> bins(static_cast<size_t>(n));
        // Işığın 100 px sağında dikey bir duvar (y -50..50), yarıçap 200.
        std::vector<Segment> wall = { { { 100.f, -50.f }, { 100.f, 50.f }, false } };
        Lighting2D::buildShadowRow({ 0.f, 0.f }, 200.f, wall, bins);
        CHECK(std::fabs(bins[static_cast<size_t>(binOf(0.f))] - 0.5f) < 0.002f,
              "duvara uzaklik dogru (100/200)");
        CHECK(std::fabs(bins[static_cast<size_t>(binOf(0.4f))] - 100.f / std::cos(0.4f) / 200.f) < 0.003f,
              "egik isinda uzaklik dogru");
        CHECK(bins[static_cast<size_t>(binOf(1.0f))] == 1.f &&
              bins[static_cast<size_t>(binOf(3.14159f))] == 1.f,
              "duvarin gormedigi acilar bos (1)");
        std::vector<Segment> far = { { { 300.f, -50.f }, { 300.f, 50.f }, false } };
        Lighting2D::buildShadowRow({ 0.f, 0.f }, 200.f, far, bins);
        CHECK(std::all_of(bins.begin(), bins.end(), [](float v) { return v == 1.f; }),
              "yaricap disindaki duvar golge yapmaz");
        // Sol tarafta, -π/π dikişini kesen duvar.
        std::vector<Segment> seam = { { { -100.f, 40.f }, { -100.f, -40.f }, false } };
        Lighting2D::buildShadowRow({ 0.f, 0.f }, 200.f, seam, bins);
        CHECK(bins.front() < 0.51f && bins.back() < 0.51f, "-pi/pi dikisi iki ucta da kapsanir");

        // frontLit: ışığa bakan kenar atlanır, arka kenar gölge düşürür.
        // Kutu x 100..140, y -20..20; saat yönü tersine (iç bölge solda).
        std::vector<Segment> boxEdges = {
            { { 100.f, -20.f }, { 140.f, -20.f }, true }, { { 140.f, -20.f }, { 140.f, 20.f }, true },
            { { 140.f, 20.f },  { 100.f, 20.f },  true }, { { 100.f, 20.f },  { 100.f, -20.f }, true } };
        Lighting2D::buildShadowRow({ 0.f, 0.f }, 200.f, boxEdges, bins);
        CHECK(std::fabs(bins[static_cast<size_t>(binOf(0.f))] - 0.7f) < 0.002f,
              "onu aydinlik kutuda golge arka yuzden (140) baslar");
        for (Segment& e : boxEdges) e.frontLit = false;
        Lighting2D::buildShadowRow({ 0.f, 0.f }, 200.f, boxEdges, bins);
        CHECK(std::fabs(bins[static_cast<size_t>(binOf(0.f))] - 0.5f) < 0.002f,
              "kapali kutuda golge on yuzden (100) baslar");

        // Tilemap dış hattı: 3×2 dolu blok → 4 birleşik kenar, dolu taraf solda.
        std::vector<int> tiles = { 1, 1, 1,
                                   1, 1, 1 };
        std::vector<Segment> outline;
        Lighting2D::tilemapOutline(tiles, 3, 2, 10.f, outline);
        CHECK(outline.size() == 4, "dolu blok 4 birlesik kenar");
        bool inwardLeft = true;
        for (const Segment& e : outline) {
            const glm::vec2 mid = (e.a + e.b) * 0.5f;
            const glm::vec2 d = glm::normalize(e.b - e.a);
            const glm::vec2 left = mid + glm::vec2(-d.y, d.x) * 1.f;   // 1 px sola
            inwardLeft = inwardLeft && left.x > 0.f && left.x < 30.f && left.y < 0.f && left.y > -20.f;
        }
        CHECK(inwardLeft, "kenarlarda dolu taraf solda (one bakan yuz aydinlik)");
        std::vector<int> holes = { 1, 0, 1 };
        Lighting2D::tilemapOutline(holes, 3, 1, 10.f, outline);
        CHECK(outline.size() == 8, "iki ayri karo 8 kenar (yon farkli kenarlar birlesmez)");

        // Kurulum: ışık yoksa ve ortam beyazsa aydınlatma kapalı.
        Scene sc("Isik");
        Lighting2D::Frame frame;
        const glm::vec4 view{ -500.f, -500.f, 500.f, 500.f };
        CHECK(!LightGather::build(sc.getRegistry(), view, glm::vec3(1.f), frame),
              "isik yok + beyaz ortam = kapali");
        CHECK(LightGather::build(sc.getRegistry(), view, glm::vec3(0.2f), frame) &&
              frame.lightCount == 0 && frame.uniforms.ambient.a == 1.f,
              "karanlik ortam isiksiz da acik");
        for (int i = 0; i < static_cast<int>(RHI::kMaxLights) + 4; ++i) {   // sınırdan fazla
            Entity l = sc.createEntity("L");
            l.getComponent<TransformComponent>().position = { i * 10.f, 0.f, 0.f };
            auto& lc = l.addComponent<Light2DComponent>();
            lc.shadows = (i % 2) == 0;
        }
        Entity hidden = sc.createEntity("Uzak");
        hidden.getComponent<TransformComponent>().position = { 5000.f, 0.f, 0.f };
        hidden.addComponent<Light2DComponent>();
        LightGather::build(sc.getRegistry(), view, glm::vec3(1.f), frame);
        CHECK(frame.lightCount == static_cast<int>(RHI::kMaxLights), "en fazla kMaxLights (32) isik secilir");
        CHECK(frame.uniforms.info.x == static_cast<float>(RHI::kMaxLights), "uniform isik sayisi");
        bool nearest = true;
        for (int i = 0; i < frame.lightCount; ++i)
            nearest = nearest && frame.uniforms.lights[i].posRadius.x < 5000.f;
        CHECK(nearest, "gorus disindaki isik elenir");
        CHECK(frame.shadowRows > 0 && frame.shadowRows <= frame.lightCount, "golge satirlari ayrilir");

        // Serileştirme
        Entity occ = sc.createEntity("Engel");
        auto& oc = occ.addComponent<LightOccluder2DComponent>();
        oc.points = { { 0.f, 0.f }, { 10.f, 0.f }, { 5.f, 8.f } };
        oc.frontLit = false;
        Entity spr = sc.createEntity("Kabartma");
        auto& sp = spr.addComponent<SpriteComponent>();
        sp.normalMapPath = "yok_normal.png";
        sp.unshaded = true;
        sc.settings().environment.ambientLight = { 0.1f, 0.2f, 0.3f };
        std::string text;
        SceneSerializer::serializeToString(sc, text);
        Scene back("Okunan");
        CHECK(SceneSerializer::deserializeFromString(back, text), "isikli sahne okunur");
        int lights = 0; bool occOk = false, sprOk = false;
        back.getRegistry().view<Light2DComponent>().each([&](const Light2DComponent&) { ++lights; });
        back.getRegistry().view<LightOccluder2DComponent>().each([&](const LightOccluder2DComponent& o) {
            occOk = o.points.size() == 3 && o.points[2] == glm::vec2(5.f, 8.f) && !o.frontLit; });
        back.getRegistry().view<SpriteComponent>().each([&](const SpriteComponent& s2) {
            sprOk = sprOk || (s2.normalMapPath == "yok_normal.png" && s2.unshaded); });
        CHECK(lights == static_cast<int>(RHI::kMaxLights) + 5 && occOk && sprOk, "isik, engelleyici ve normal map geri okunur");
        CHECK(back.settings().environment.ambientLight == glm::vec3(0.1f, 0.2f, 0.3f),
              "ortam isigi geri okunur");
    }

    // ── Geometri: çokgen üçgenleme ve kalın çizgi ──────────────────────
    printf("\n[Geometri] cokgen ve cizgi\n");
    {
        auto triArea = [](const std::vector<glm::vec2>& pts, const std::vector<uint32_t>& idx) {
            float a = 0.f;
            for (size_t i = 0; i + 2 < idx.size(); i += 3) {
                const glm::vec2 p = pts[idx[i]], q = pts[idx[i + 1]], r = pts[idx[i + 2]];
                a += std::fabs((q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x)) * 0.5f;
            }
            return a;
        };
        auto meshArea = [](const std::vector<MeshVertex>& v, const std::vector<uint32_t>& idx) {
            float a = 0.f;
            for (size_t i = 0; i + 2 < idx.size(); i += 3) {
                const glm::vec3 p = v[idx[i]].position, q = v[idx[i + 1]].position, r = v[idx[i + 2]].position;
                a += std::fabs((q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x)) * 0.5f;
            }
            return a;
        };
        std::vector<uint32_t> idx;
        const std::vector<glm::vec2> square = { { 0, 0 }, { 10, 0 }, { 10, 10 }, { 0, 10 } };
        CHECK(Geometry2D::triangulate(square, idx) && idx.size() == 6 &&
              std::fabs(triArea(square, idx) - 100.f) < 1e-3f, "kare 2 ucgen, alan 100");
        // İçbükey L (saat yönünde verilmiş): alan 3 birim kare × 100.
        const std::vector<glm::vec2> ell = { { 0, 0 }, { 0, 20 }, { 10, 20 }, { 10, 10 },
                                             { 20, 10 }, { 20, 0 } };
        CHECK(Geometry2D::triangulate(ell, idx) && idx.size() == 12 &&
              std::fabs(triArea(ell, idx) - 300.f) < 1e-3f, "icbukey L (saat yonu) 4 ucgen, alan 300");
        const std::vector<glm::vec2> line3 = { { 0, 0 }, { 5, 0 }, { 10, 0 } };
        CHECK(!Geometry2D::triangulate(line3, idx), "dogrusal noktalar reddedilir");
        const std::vector<glm::vec2> collinearSide = { { 0, 0 }, { 5, 0 }, { 10, 0 }, { 10, 10 }, { 0, 10 } };
        CHECK(Geometry2D::triangulate(collinearSide, idx) &&
              std::fabs(triArea(collinearSide, idx) - 100.f) < 1e-3f, "kenar ortasindaki nokta sorun degil");

        Polygon2DComponent poly;
        poly.points = square;
        poly.textureScale = { 2.f, 2.f };
        std::vector<MeshVertex> verts;
        CHECK(Geometry2D::buildPolygon(poly.points, poly.style(), { 20.f, 20.f }, verts, idx) && verts.size() == 4,
              "cokgen koseleri uretilir");
        CHECK(std::fabs(verts[2].uv.x - 0.25f) < 1e-5f && std::fabs(verts[2].uv.y - 0.25f) < 1e-5f,
              "cokgen UV: nokta / olcek / doku boyutu");

        Line2DComponent line;
        line.points = { { 0, 0 }, { 100, 0 } };
        line.width = 10.f;
        Geometry2D::buildLine(line.points, line.style(), { 1.f, 1.f }, verts, idx);
        CHECK(verts.size() == 4 && idx.size() == 6 && std::fabs(meshArea(verts, idx) - 1000.f) < 1e-2f,
              "duz cizgi: tek dortgen, alan uzunluk x kalinlik");
        line.beginCap = line.endCap = Line2DComponent::Cap::Box;
        Geometry2D::buildLine(line.points, line.style(), { 1.f, 1.f }, verts, idx);
        CHECK(std::fabs(meshArea(verts, idx) - 1100.f) < 1e-2f, "kare uclar yarim kalinlik uzatir");
        line.beginCap = line.endCap = Line2DComponent::Cap::Round;
        Geometry2D::buildLine(line.points, line.style(), { 1.f, 1.f }, verts, idx);
        const float roundArea = 1000.f + 3.14159265f * 25.f;   // iki yarım daire = bir daire
        CHECK(std::fabs(meshArea(verts, idx) - roundArea) < roundArea * 0.02f, "yuvarlak uclar ~daire alani");

        // Dik köşe: sivri birleşimde iki parça tek şerit (paylaşılan köşeler).
        line.beginCap = line.endCap = Line2DComponent::Cap::None;
        line.points = { { 0, 0 }, { 100, 0 }, { 100, 100 } };
        line.joint = Line2DComponent::Joint::Sharp;
        Geometry2D::buildLine(line.points, line.style(), { 1.f, 1.f }, verts, idx);
        CHECK(idx.size() == 12 && std::fabs(meshArea(verts, idx) - 2000.f) < 1.f,
              "sivri dik kose: 2 parca, ust uste binme yok (alan 2000)");
        line.joint = Line2DComponent::Joint::Bevel;
        Geometry2D::buildLine(line.points, line.style(), { 1.f, 1.f }, verts, idx);
        CHECK(idx.size() == 21, "kesik birlesim: dis dolgu + iki ic dolgu ucgeni");
        line.joint = Line2DComponent::Joint::Round;
        Geometry2D::buildLine(line.points, line.style(), { 1.f, 1.f }, verts, idx);
        CHECK(idx.size() > 21, "yuvarlak birlesim yelpaze ekler");
        line.joint = Line2DComponent::Joint::Sharp;
        line.closed = true;
        line.points = square;
        Geometry2D::buildLine(line.points, line.style(), { 1.f, 1.f }, verts, idx);
        CHECK(idx.size() == 24, "kapali kare: 4 parca");
        line.gradient = true;
        line.closed = false;
        line.points = { { 0, 0 }, { 100, 0 } };
        line.color = { 1, 0, 0, 1 };
        line.endColor = { 0, 0, 1, 1 };
        Geometry2D::buildLine(line.points, line.style(), { 1.f, 1.f }, verts, idx);
        CHECK(verts[0].color == packRGBA8({ 1, 0, 0, 1 }) && verts[3].color == packRGBA8({ 0, 0, 1, 1 }),
              "renk gecisi uzunluk boyunca");

        Scene sc("Sekil");
        Entity pe = sc.createEntity("Arazi");
        auto& pc = pe.addComponent<Polygon2DComponent>();
        pc.points = ell;
        pc.wrap = TextureWrap::Mirror;
        Entity le = sc.createEntity("Yol");
        auto& lc = le.addComponent<Line2DComponent>();
        lc.joint = Line2DComponent::Joint::Round;
        lc.endCap = Line2DComponent::Cap::Box;
        lc.textureMode = Line2DComponent::TextureMode::Tile;
        lc.width = 7.f;
        std::string text;
        SceneSerializer::serializeToString(sc, text);
        Scene back("Okunan");
        CHECK(SceneSerializer::deserializeFromString(back, text), "sekilli sahne okunur");
        bool polyOk = false, lineOk = false;
        back.getRegistry().view<Polygon2DComponent>().each([&](const Polygon2DComponent& p) {
            polyOk = p.points == ell && p.wrap == TextureWrap::Mirror; });
        back.getRegistry().view<Line2DComponent>().each([&](const Line2DComponent& l) {
            lineOk = l.joint == Line2DComponent::Joint::Round && l.endCap == Line2DComponent::Cap::Box &&
                     l.textureMode == Line2DComponent::TextureMode::Tile && l.width == 7.f; });
        CHECK(polyOk && lineOk, "cokgen ve cizgi geri okunur");
    }

    // ── Parallax ve 9 dilim ────────────────────────────────────────────
    printf("\n[Parallax] kayma, tekrar, 9 dilim\n");
    {
        std::vector<glm::vec2> offs;
        const glm::vec4 view{ 900.f, -100.f, 1100.f, 100.f };   // merkez (1000, 0)
        ParallaxComponent world;
        world.scrollScale = { 1.f, 1.f };
        Parallax::offsets(world, { 0.f, 0.f }, { 1000.f, 0.f }, view, { 10.f, 10.f }, offs);
        CHECK(offs.size() == 1 && offs[0] == glm::vec2(0.f), "oran 1: dunyayla birlikte (kayma yok)");
        ParallaxComponent sky;
        sky.scrollScale = { 0.f, 0.f };
        Parallax::offsets(sky, { 0.f, 0.f }, { 1000.f, 0.f }, view, { 10.f, 10.f }, offs);
        CHECK(offs.size() == 1 && offs[0] == glm::vec2(1000.f, 0.f), "oran 0: kamerayla birlikte (ekranda sabit)");
        ParallaxComponent hills;
        hills.scrollScale = { 0.5f, 1.f };
        hills.repeatSize = { 100.f, 0.f };
        hills.autoOffset = { 7.f, 0.f };
        Parallax::offsets(hills, { 0.f, 0.f }, { 1000.f, 0.f }, view, { 50.f, 0.f }, offs);
        bool covers = !offs.empty();
        float minX = 1e9f, maxX = -1e9f;
        for (const glm::vec2& o : offs) {
            covers = covers && std::fabs(std::fmod(o.x - 507.f, 100.f)) < 1e-3f;
            minX = std::min(minX, o.x - 50.f);
            maxX = std::max(maxX, o.x + 50.f);
        }
        CHECK(covers && minX <= 900.f && maxX >= 1100.f && offs.size() <= 6,
              "tekrar: kopyalar gorusu kaplar, aralik 100, yari hiz + otomatik kayma");
        ParallaxComponent many;
        many.repeatSize = { 1.f, 1.f };
        Parallax::offsets(many, { 0.f, 0.f }, { 0.f, 0.f }, { -500.f, -500.f, 500.f, 500.f },
                          { 0.f, 0.f }, offs);
        CHECK(static_cast<int>(offs.size()) == Parallax::kMaxCopies, "kopya sayisi sinirlanir");

        Scene sc("Px");
        Entity bg = sc.createEntity("Arka");
        auto& sp = bg.addComponent<SpriteComponent>();
        sp.nineSlice = true;
        sp.sliceMargins = { 4.f, 6.f, 8.f, 10.f };
        auto& px = bg.addComponent<ParallaxComponent>();
        px.scrollScale = { 0.25f, 0.5f };
        px.repeatSize = { 512.f, 0.f };
        px.autoScroll = { -20.f, 0.f };
        sc.onUpdate(1.f);
        CHECK(std::fabs(px.autoOffset.x + 20.f) < 1e-4f, "otomatik kayma zamanla birikir");
        for (int i = 0; i < 100; ++i) sc.onUpdate(1.f);
        CHECK(std::fabs(px.autoOffset.x) < 512.f, "otomatik kayma tekrar araliginda sarilir");
        std::string text;
        SceneSerializer::serializeToString(sc, text);
        Scene back("Okunan");
        CHECK(SceneSerializer::deserializeFromString(back, text), "parallax sahnesi okunur");
        bool ok = false;
        back.getRegistry().view<SpriteComponent, ParallaxComponent>().each(
            [&](const SpriteComponent& s2, const ParallaxComponent& p2) {
                ok = s2.nineSlice && s2.sliceMargins == glm::vec4(4.f, 6.f, 8.f, 10.f) &&
                     p2.scrollScale == glm::vec2(0.25f, 0.5f) && p2.repeatSize.x == 512.f &&
                     p2.autoScroll.x == -20.f && p2.autoOffset == glm::vec2(0.f);
            });
        CHECK(ok, "9 dilim ve parallax geri okunur (calisma zamani kaymasi yazilmaz)");
    }

    // ── JobSystem: paralel-for ─────────────────────────────────────────
    printf("\n[JobSystem] paralel-for\n");
    {
        JobSystem& jobs = JobSystem::get();
        CHECK(jobs.workerCount() >= 1, "en az bir isci");

        struct Ctx {
            std::vector<std::atomic<int>> hits;
            std::atomic<int> badWorker{ 0 };
            std::atomic<int> shortChunk{ 0 };
            int minRange = 1;
            std::uint32_t workers = 1;
            explicit Ctx(int n) : hits(static_cast<size_t>(n)) {}
        };
        auto body = [](int start, int end, std::uint32_t worker, void* p) {
            auto* c = static_cast<Ctx*>(p);
            if (worker >= c->workers) c->badWorker++;
            if (end - start < c->minRange) c->shortChunk++;
            for (int i = start; i < end; ++i) c->hits[static_cast<size_t>(i)]++;
        };

        Ctx ctx(100000);
        ctx.minRange = 64;
        ctx.workers = jobs.workerCount();
        jobs.parallelFor(body, &ctx, 100000, 64);
        bool once = true;
        for (auto& h : ctx.hits) once = once && h.load() == 1;
        CHECK(once, "her oge tam bir kez islenir");
        CHECK(ctx.badWorker == 0, "isci numarasi [0, workerCount) araliginda");
        CHECK(ctx.shortChunk == 0, "parcalar minRange'den kisa degil");

        // Ayni anda birden cok gorev + sirasiz bitirme
        Ctx a2(5000), b2(7000);
        a2.workers = b2.workers = jobs.workerCount();
        JobSystem::Task* ta = jobs.enqueue(body, &a2, 5000, 16);
        JobSystem::Task* tb = jobs.enqueue(body, &b2, 7000, 16);
        jobs.finish(tb);
        jobs.finish(ta);
        bool both = true;
        for (auto& h : a2.hits) both = both && h.load() == 1;
        for (auto& h : b2.hits) both = both && h.load() == 1;
        CHECK(both, "ic ice kuyruga giren iki gorev dogru biter");

        Ctx tiny(3);
        tiny.workers = jobs.workerCount();
        jobs.parallelFor(body, &tiny, 3, 100);   // itemCount < minRange → tek parca
        CHECK(tiny.hits[0] == 1 && tiny.hits[2] == 1, "kucuk is tek parcada calisir");
    }

    // ── Fizik: çok iş parçacıklı adım, hareket olayları, uyku ──────────
    printf("\n[Fizik] paralel adim / hareket olaylari / uyku\n");
    {
        // Ayni yigin seri ve paralel adimlanir; Box2D v3 isci sayisindan
        // bagimsiz deterministiktir → konumlar BIT BIT ayni olmali.
        auto simulate = [](int threshold, bool canSleep, std::vector<glm::vec3>& out) {
            PhysicsWorld::setParallelBodyThreshold(threshold);
            Scene s("Yigin");
            Entity ground = s.createEntity("Zemin");
            ground.getComponent<TransformComponent>().position = { 0.f, -200.f, 0.f };
            ground.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
            ground.addComponent<BoxColliderComponent>().size = { 2000.f, 40.f };
            for (int i = 0; i < 400; ++i) {
                Entity b = s.createEntity("Kutu");
                b.getComponent<TransformComponent>().position = {
                    (i % 40 - 20) * 22.f + ((i / 40) % 2) * 5.f, -170.f + (i / 40) * 22.f, 0.f };
                b.addComponent<RigidBodyComponent>().canSleep = canSleep;
                b.addComponent<BoxColliderComponent>().size = { 18.f, 18.f };
            }
            s.enablePhysics({ 0.f, -980.f });
            for (int f = 0; f < 240; ++f) s.onUpdate(1.f / 60.f);
            out.clear();
            s.getRegistry().view<TagComponent, TransformComponent>().each(
                [&](const TagComponent& tag, const TransformComponent& t) {
                    if (tag.name == "Kutu") out.push_back(t.position + glm::vec3(0, 0, t.rotation.z));
                });
            return s.getPhysicsWorld() ? s.getPhysicsWorld()->lastStepParallel() : false;
        };
        std::vector<glm::vec3> serial, parallel;
        const bool serialFlag = simulate(1 << 30, false, serial);
        const bool parallelFlag = simulate(0, false, parallel);
        CHECK(!serialFlag, "esik ustunde adim seri atilir");
        CHECK(parallelFlag == (JobSystem::get().workerCount() > 1), "esik altinda adim paralel atilir");
        CHECK(serial.size() == 400 && serial == parallel,
              "seri ve paralel adim ayni sonucu verir (deterministik)");
        bool fell = !serial.empty();
        for (const glm::vec3& p : serial) fell = fell && p.y < -170.f + 9 * 22.f + 1.f && p.y > -200.f;
        CHECK(fell, "hareket olaylari donusumleri ECS'e yazar (kutular zemine indi)");

        std::vector<glm::vec3> sleepy;
        simulate(1 << 30, true, sleepy);
        CHECK(sleepy.size() == 400, "uyuyabilen gövdelerle de calisir");
        PhysicsWorld::setParallelBodyThreshold(128);

        Scene a("U");
        Entity body = a.createEntity("Uyumayan");
        body.addComponent<RigidBodyComponent>().canSleep = false;
        std::string text;
        SceneSerializer::serializeToString(a, text);
        Scene b("U2");
        SceneSerializer::deserializeFromString(b, text);
        bool kept = false;
        b.getRegistry().view<RigidBodyComponent>().each(
            [&](const RigidBodyComponent& rb) { kept = !rb.canSleep; });
        CHECK(kept, "canSleep serilestirilir");
    }

    printf("\n[Shader] .shader cozumleme ve derleme\n");
    {
        const std::string src =
            "shader_type canvas_item;\n"
            "render_mode unshaded, blend_add;\n"
            "// yorum: uniform float yok;\n"
            "uniform float hiz : hint_range(0.0, 10.0, 0.5) = 2.0;\n"
            "uniform vec4 renk : source_color = vec4(1.0, 0.5, 0.25, 1.0);\n"
            "uniform vec2 yon = vec2(1.0);\n"
            "uniform int adim = 3;\n"
            "uniform bool acik = true;\n"
            "uniform sampler2D gurultu : filter_nearest, repeat_enable, hint_default_black;\n"
            "/* cok\n satirli */\n"
            "float dalga(float y) { return sin(y * 20.0 + TIME * hiz) * 0.01; }\n"
            "void fragment() {\n"
            "    vec2 uv = UV + vec2(dalga(UV.y), 0.0) * yon;\n"
            "    COLOR = texture(TEXTURE, uv) * renk * texture(gurultu, uv).r;\n"
            "    if (acik) COLOR.rgb *= float(adim) * TEXTURE_PIXEL_SIZE.x;\n"
            "}\n";
        ShaderInfo info;
        std::string err;
        const bool ok = ShaderCompiler::parse(src, info, err);
        CHECK(ok, "gecerli shader cozumlenir");
        CHECK(info.params.size() == 6 && info.textureParamCount == 1, "6 uniform, 1 doku");
        const ShaderParam* hiz = info.find("hiz");
        CHECK(hiz && hiz->type == ShaderParamType::Float && hiz->hint == ShaderParamHint::Range &&
              hiz->rangeMax == 10.f && hiz->rangeStep == 0.5f && hiz->defaultValue.x == 2.f,
              "hint_range ve varsayilan");
        const ShaderParam* renk = info.find("renk");
        CHECK(renk && renk->hint == ShaderParamHint::Color &&
              renk->defaultValue == glm::vec4(1.f, .5f, .25f, 1.f), "source_color + vec4 varsayilan");
        const ShaderParam* yon = info.find("yon");
        CHECK(yon && yon->defaultValue == glm::vec4(1.f, 1.f, 0.f, 0.f), "vec2(1.0) tek degerle doldurulur");
        const ShaderParam* adim = info.find("adim");
        const ShaderParam* acik = info.find("acik");
        CHECK(adim && adim->defaultValue.x == 3.f && acik && acik->defaultValue.x == 1.f,
              "int ve bool varsayilanlari");
        const ShaderParam* gurultu = info.find("gurultu");
        CHECK(gurultu && gurultu->type == ShaderParamType::Sampler && gurultu->slot == 5 &&
              gurultu->defaultTexel == glm::vec4(0.f, 0.f, 0.f, 1.f) &&
              gurultu->sampler == makeSamplerCode(SamplerFilter::Nearest, TextureWrap::Repeat),
              "doku uniform'u: yuva, ornekleme ve varsayilan doku");
        CHECK(info.unshaded && info.hasBlend && info.blend == BlendMode::Add && info.hasFragment,
              "render_mode ve fragment()");
        CHECK(info.glsl.find("#line 1\n") != std::string::npos &&
              info.glsl.find("_me_texture(_me_tex_gurultu,") != std::string::npos &&
              info.glsl.find("_me_texture(_me_slot,") != std::string::npos &&
              info.glsl.find("_me_shadowFactor") == std::string::npos,
              "uretilen GLSL: doku cagrilari yuvaya cevrilir, unshaded isik kodu yok");
        CHECK(ShaderCompiler::packParam(*adim, glm::vec4(2.6f, 9.f, 9.f, 9.f)) == glm::vec4(3.f, 0.f, 0.f, 0.f) &&
              ShaderCompiler::packParam(*acik, glm::vec4(0.2f)) == glm::vec4(0.f) &&
              ShaderCompiler::packParam(*yon, glm::vec4(1.f, 2.f, 3.f, 4.f)) == glm::vec4(1.f, 2.f, 0.f, 0.f),
              "packParam tipe gore paketler");

        // Hatalar: kullanıcının dosyasındaki satır numarasıyla.
        auto failsAt = [](const std::string& source, const char* needle) {
            ShaderInfo i;
            std::string e;
            if (ShaderCompiler::parse(source, i, e)) return std::string("(gecti)");
            return e.find(needle) != std::string::npos ? std::string() : e;
        };
        CHECK(failsAt("uniform mat4 m;", "satır 1: desteklenmeyen uniform tipi").empty(), "desteklenmeyen tip");
        CHECK(failsAt("\n\nuniform float a : hint_foo;", "satır 3: bilinmeyen").empty(), "bilinmeyen ipucu");
        CHECK(failsAt("uniform float a;\nuniform float a;", "satır 2: 'a' iki kez").empty(), "ayni ad iki kez");
        CHECK(failsAt("uniform float UV;", "ayrılmış").empty(), "yerlesik adlar ayrilmis");
        CHECK(failsAt("shader_type spatial;", "canvas_item").empty(), "yalniz canvas_item");
        CHECK(failsAt("void light() { }", "light() desteklenmiyor").empty(), "light() yok");
        CHECK(failsAt("void vertex() { }\nvoid vertex() { }", "satır 2: vertex() iki kez").empty(),
              "vertex() iki kez");
        {
            // vertex(): ayrı köşe aşaması; fragment aşaması onu görmez (ve tersi).
            ShaderInfo vi;
            std::string e;
            const bool okv = ShaderCompiler::parse(
                "uniform float egim = 4.0;\n"
                "float kaydir(float y) { return step(0.0, y) * egim; }\n"
                "void vertex() {\n"
                "    VERTEX.x += kaydir(VERTEX.y) + WORLD_POSITION.x * 0.0;\n"
                "    COLOR.a *= 0.5;\n"
                "}\n"
                "void fragment() { COLOR = texture(TEXTURE, UV) * VERTEX_COLOR; }\n", vi, e);
            CHECK(okv && vi.hasVertex && vi.hasFragment, "vertex() + fragment() cozumlenir");
            CHECK(vi.glsl.find("void vertex()") == std::string::npos &&
                      vi.glsl.find("void fragment()") != std::string::npos &&
                      vi.glslVertex[0].find("void fragment()") == std::string::npos &&
                      vi.glslVertex[0].find("void vertex()") != std::string::npos &&
                      vi.glslVertex[0].find("float kaydir(") != std::string::npos,
                  "her asama yalniz kendi fonksiyonunu, ortak kodu ikisi de gorur");
            CHECK(vi.glslVertex[0].find("gl_VertexIndex") != std::string::npos &&
                      vi.glslVertex[1].find("aPosition") != std::string::npos &&
                      vi.glslVertex[0].find("WORLD_POSITION = iCenter.xy") != std::string::npos,
                  "quad ve mesh kose asamalari, WORLD_POSITION kose aşamasında da dolu");
            ShaderInfo fi;
            CHECK(ShaderCompiler::parse("void fragment() { }", fi, e) && !fi.hasVertex &&
                      fi.glslVertex[0].empty() && fi.glslVertex[1].empty(),
                  "vertex() yoksa motorun hazir kose asamasi");
        }
        CHECK(failsAt("void fragment() { vec4 c = TEXTURE; }", "TEXTURE' yalnız").empty(),
              "TEXTURE yalniz ornekleme fonksiyonlarinda");
        CHECK(failsAt("uniform float x = vec2(1.0);", "varsayılan değer").empty(), "uyumsuz varsayilan");
        {
            ShaderInfo si;
            std::string e;
            const bool ok2 = ShaderCompiler::parse(
                "uniform sampler2D ekran : hint_screen_texture, filter_linear;\n"
                "void fragment() { COLOR = texture(ekran, SCREEN_UV + SCREEN_PIXEL_SIZE); }\n",
                si, e);
            const ShaderParam* scr = si.find("ekran");
            CHECK(ok2 && si.readsScreen && scr && scr->screen &&
                      si.glsl.find("SCREEN_UV = vScreenUV;") != std::string::npos,
                  "hint_screen_texture + SCREEN_UV / SCREEN_PIXEL_SIZE");
        }

        if (ShaderCompiler::available()) {
            for (RenderBackend b : { RenderBackend::OpenGL, RenderBackend::Metal, RenderBackend::Vulkan }) {
#if !defined(__APPLE__)
                if (b == RenderBackend::Metal) continue;
#endif
                CompiledShader cs;
                std::string e;
                const bool compiled = ShaderCompiler::compile(src, b, cs, e);
                const bool output = b == RenderBackend::OpenGL ? cs.glsl330.find("uniform vec4 Lighting[") != std::string::npos
                                  : b == RenderBackend::Metal  ? cs.msl.find(ShaderCompiler::kMslEntry) != std::string::npos
                                                               : cs.spirv.size() > 5 && cs.spirv[0] == 0x07230203u;
                CHECK(compiled && output, (std::string("derlenir: ") + RHI::backendName(b) +
                                           (e.empty() ? "" : " — " + e)).c_str());
            }
            const std::string vsrc =
                "uniform float egim = 4.0;\n"
                "void vertex() {\n"
                "    VERTEX.x += step(0.0, VERTEX.y) * egim + TIME;\n"
                "    UV *= 2.0;\n"
                "}\n";
            for (RenderBackend b : { RenderBackend::OpenGL, RenderBackend::Metal, RenderBackend::Vulkan }) {
#if !defined(__APPLE__)
                if (b == RenderBackend::Metal) continue;
#endif
                CompiledShader cs;
                std::string e;
                const bool compiled = ShaderCompiler::compile(vsrc, b, cs, e);
                bool output = compiled && cs.spirvVertex[0].size() > 5 && cs.spirvVertex[1].size() > 5 &&
                              cs.spirvVertex[0][0] == 0x07230203u;
                if (b == RenderBackend::OpenGL)
                    output = output && cs.glsl330Vertex[0].find("gl_VertexID") != std::string::npos &&
                             cs.glsl330Vertex[0].find("PushConstants pc") != std::string::npos &&
                             cs.glsl330Vertex[1].find("uniform vec4 Lighting[") != std::string::npos;
                if (b == RenderBackend::Metal)
                    output = output && cs.mslVertex[0].find(ShaderCompiler::kMslVertexEntry) != std::string::npos &&
                             cs.mslVertex[0].find("[[buffer(1)]]") != std::string::npos &&
                             cs.mslVertex[0].find("[[buffer(2)]]") != std::string::npos;
                CHECK(output, (std::string("vertex() derlenir: ") + RHI::backendName(b) +
                               (e.empty() ? "" : " — " + e)).c_str());
            }
            // GPU parçacıklarının yerleşik shader'ı (vertex() + uint karışım fonksiyonu)
            for (RenderBackend b : { RenderBackend::OpenGL, RenderBackend::Metal, RenderBackend::Vulkan }) {
#if !defined(__APPLE__)
                if (b == RenderBackend::Metal) continue;
#endif
                CompiledShader ps;
                std::string pe;
                const bool ok = ShaderCompiler::compile(GPUParticles::shaderSource(), b, ps, pe);
                CHECK(ok && ps.info.hasVertex && ps.info.params.size() == 8,
                      (std::string("GPU parcacik shader'i derlenir: ") + RHI::backendName(b) +
                       (pe.empty() ? "" : " — " + pe)).c_str());
            }
            CompiledShader cs;
            std::string e;
            const bool badVertex = ShaderCompiler::compile(
                "void fragment() { }\n\nvoid vertex() {\n    VERTEX = bilinmeyen;\n}\n",
                RenderBackend::Vulkan, cs, e);
            CHECK(!badVertex && e.find("satır 4:") == 0, "kose asamasi hatasi da kullanicinin satiriyla");
            const bool bad = ShaderCompiler::compile(
                "void fragment() {\n    COLOR = vec4(1.0);\n    COLOR.rgb = bilinmeyen;\n}\n",
                RenderBackend::Vulkan, cs, e);
            CHECK(!bad && e.find("satır 3:") == 0 && e.find("bilinmeyen") != std::string::npos,
                  "derleme hatasi kullanicinin satiriyla raporlanir");
            const bool empty = ShaderCompiler::compile("shader_type canvas_item;\n",
                                                       RenderBackend::OpenGL, cs, e);
            CHECK(empty && !cs.info.hasFragment, "fragment()'siz shader varsayilan cizim gibi derlenir");
        } else {
            printf("  [ATLA] derleyici bu derlemede yok\n");
        }

        // Materyal: serileştirme ve kopyalama.
        Scene a("M");
        Entity me = a.createEntity("Materyalli");
        me.addComponent<SpriteComponent>();
        auto& mat = me.addComponent<ShaderMaterialComponent>();
        mat.setShader("shaders/dalga.shader");
        mat.setParam("hiz", 3.5f);
        mat.setParam("renk", glm::vec4(0.25f, 0.5f, 0.75f, 1.f));
        mat.setTexture("gurultu", "noise.png");
        std::string text;
        SceneSerializer::serializeToString(a, text);
        CHECK(text.find("\"hiz\":3.5") != std::string::npos, "x-yalniz parametre tek sayi yazilir");
        Scene b("M2");
        SceneSerializer::deserializeFromString(b, text);
        bool same = false;
        b.getRegistry().view<ShaderMaterialComponent>().each([&](const ShaderMaterialComponent& m) {
            same = m.shaderPath == "shaders/dalga.shader" && m.params.size() == 2 &&
                   m.params.at("hiz") == glm::vec4(3.5f, 0.f, 0.f, 0.f) &&
                   m.params.at("renk") == glm::vec4(0.25f, 0.5f, 0.75f, 1.f) &&
                   m.textures.at("gurultu") == "noise.png";
        });
        CHECK(same, "materyal serilestirme gidis-donus");
        const std::uint64_t rev = mat.revision;
        mat.resetParam("hiz");
        CHECK(mat.revision == rev + 1 && !mat.params.count("hiz"), "resetParam varsayilana dondurur");
        ShaderMaterialComponent copy = mat;
        CHECK(!copy.runtime.ptr, "kopya calisma zamani onbellegini paylasmaz");
        CHECK(ShaderLibrary::resolve(mat) == nullptr, "cihazsiz/dosyasiz materyal varsayilan cizilir");
    }

    printf("\n[Ceviri] CSV tablolari, dil secimi, yedek dil\n");
    {
        namespace fs = std::filesystem;
        Localization::clear();
        Localization::setLanguage("tr");
        CHECK(Localization::translate("MENU_START") == "MENU_START", "tablo yokken anahtar oldugu gibi");
        std::string err;
        const bool ok = Localization::loadCsvText(
            "\xEF\xBB\xBF" "anahtar,tr,en,pt-BR\n"
            "MENU_START,Başla,Start,Começar\n"
            "# yorum satiri,yok,none,\n"
            "GOLD,\"{0} altın, {1} elmas\",\"{0} gold, {1} gems\",\n"
            "QUOTE,\"\"\"Merhaba\"\" dedi\",\"\"\"Hi\"\" he said\",\n"
            "MULTI,\"iki\nsatır\",\"two\r\nlines\",\n"
            "ONLY_EN,,English only,\n", &err);
        CHECK(ok, "CSV yuklenir (BOM, tirnak, yorum)");
        const auto langs = Localization::languages();
        CHECK(langs.size() == 3 && langs[0] == "tr" && langs[2] == "pt_br", "dil kodlari sirali, kucuk harf, '-' -> '_'");
        CHECK(Localization::translate("MENU_START") == "Başla", "Turkce ceviri");
        CHECK(!Localization::has("# yorum satiri"), "yorum satiri atlanir");
        CHECK(Localization::format("GOLD", { "5", "2" }) == "5 altın, 2 elmas", "{0} {1} yer tutuculari");
        CHECK(Localization::translate("QUOTE") == "\"Merhaba\" dedi", "cift tirnak kacisi");
        CHECK(Localization::translate("MULTI") == "iki\nsatır", "alan icinde satir sonu");
        CHECK(Localization::translate("ONLY_EN") == "English only", "bu dilde yoksa ilk bulunan dile duser");
        Localization::setLanguage("EN");
        CHECK(Localization::language() == "en" && Localization::translate("MENU_START") == "Start",
              "setLanguage buyuk/kucuk harf duyarsiz");
        CHECK(Localization::translate("MULTI") == "two\nlines", "hucre icindeki CRLF -> LF");
        Localization::setLanguage("pt");
        CHECK(Localization::translate("MENU_START") == "MENU_START" ||
              Localization::translate("MENU_START") == "Başla", "bilinmeyen dil ilk dile duser");
        Localization::setLanguage("pt_BR");
        CHECK(Localization::translate("MENU_START") == "Começar", "bolgesel dil kodu");
        Localization::setLanguage("en_GB");
        CHECK(Localization::language() == "en" && Localization::translate("MENU_START") == "Start",
              "en_GB yoksa ana dil en");
        const std::uint64_t rev = Localization::revision();
        Localization::setLanguage("tr");
        CHECK(Localization::revision() > rev, "dil degisince revizyon artar");
        Localization::loadCsvText("key,tr\nMENU_START,Oyna\n");
        CHECK(Localization::translate("MENU_START") == "Oyna", "sonraki tablo ayni anahtari ezer");
        CHECK(!Localization::loadCsvText("", &err) && !err.empty(), "bos tablo hata verir");
        Localization::setLanguage("auto");
        CHECK(!Localization::language().empty(), "auto: sistem dili ya da ilk dil");

        // Proje klasöründen yükleme: translations.csv + translations/*.csv
        const fs::path dir = fs::temp_directory_path() / "myengine_l10n_test";
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir / "translations" / "alt");
        { std::ofstream(dir / "translations.csv") << "key,tr,en\nA,a-tr,a-en\n"; }
        { std::ofstream(dir / "translations" / "menu.CSV") << "key,tr,en\nB,b-tr,b-en\n"; }
        { std::ofstream(dir / "translations" / "alt" / "x.csv") << "key,de\nC,c-de\n"; }
        { std::ofstream(dir / "translations" / "notlar.txt") << "csv degil"; }
        const fs::path cwd = fs::current_path();
        fs::current_path(dir);
        Localization::clear();
        const int files = Localization::loadProject();
        const auto listed = VirtualFS::list("translations", ".csv");
        fs::current_path(cwd);
        Localization::setLanguage("en");
        CHECK(files == 3, "translations.csv ve translations/ altindaki .csv'ler (alt klasor dahil)");
        CHECK(Localization::translate("A") == "a-en" && Localization::translate("B") == "b-en" &&
              Localization::translate("C") == "c-de", "proje tablolari birlikte");
        CHECK(listed.size() == 2 && listed[0] == "translations/alt/x.csv" &&
              listed[1] == "translations/menu.CSV", "VirtualFS::list: alt klasorler, uzanti buyuk/kucuk harf");
        fs::remove_all(dir, ec);
        Localization::clear();
        Localization::setLanguage("auto");
    }

    TestHarness::section("Render change journal and version replay");
    {
        Scene scene("render updates");
        auto e=scene.createEntity("tracked");e.addComponent<SpriteComponent>();
        CHECK(scene.getRegistry().storage<RenderTrackingState>().empty(),"render tracking is opt-in");
        scene.setRenderUpdateMode(e.getHandle(),RenderUpdateMode::Tracked);
        auto& journal=RenderChanges::journal(scene.getRegistry());
        {auto edit=scene.editTransform(e.getHandle());edit->position.x=42;}
        {auto edit=scene.editSprite(e.getHandle());edit->color.a=.5f;}
        CHECK(journal.pending.size()==1 && scene.getRegistry().get<RenderTrackingState>(e.getHandle()).dirty==RenderDirty::All,
              "edit guards coalesce all writes into one pending entity");
        CHECK(!scene.setRenderUpdateMode(entt::null,RenderUpdateMode::Tracked),"invalid render entity is rejected");
        scene.setRenderUpdateMode(e.getHandle(),RenderUpdateMode::Compatibility);
        CHECK(e.getComponent<TransformComponent>().position.x==42,"mode changes preserve component data");
    }
    {
        std::vector<SpriteTransform> transforms(128);std::vector<SpriteAppearance> appearances(128);
        SpriteStreamHistory history;
        SpriteStreamUpdate update{transforms.data(),appearances.data(),128};
        CHECK(history.record(update),"initial sprite stream snapshot accepted");
        const InstanceRange position{2,1},color{3,1};
        update.transformRanges=&position;update.transformRangeCount=1;
        CHECK(history.record(update),"partial transform change accepted");
        auto ranges=history.since(1);
        CHECK(ranges.transforms.size()==1 && ranges.transforms[0].first==2 && ranges.appearances.empty(),
              "transform changes do not invalidate appearance");
        update.transformRangeCount=0;update.appearanceRanges=&color;update.appearanceRangeCount=1;history.record(update);
        ranges=history.since(1);
        CHECK(ranges.transforms.size()==1 && ranges.appearances.size()==1 && ranges.appearances[0].first==3,
              "old GPU versions replay changes in both streams");
        for(int i=0;i<40;++i) history.record(update);
        ranges=history.since(1);
        CHECK(ranges.transforms.size()==1 && ranges.transforms[0].count==128 && ranges.appearances[0].count==128,
              "expired history rebases a complete canonical snapshot");
        const auto oldRevision=history.revision();update.count=4;update.appearanceRangeCount=0;history.record(update);
        ranges=history.since(oldRevision-2);
        CHECK(ranges.transforms[0].count==4 && ranges.appearances[0].count==4,"shrinking buffers never replay out-of-bounds old ranges");
        const InstanceRange invalid{3,2};update.transformRanges=&invalid;update.transformRangeCount=1;
        CHECK(!history.record(update),"out-of-bounds sprite updates are rejected");
        std::vector<InstanceRange> fragmented;for(size_t i=0;i<33;++i) fragmented.push_back({i*2,1});
        SpriteStreamHistory::coalesce(fragmented,128);
        CHECK(fragmented.size()==1 && fragmented[0].first==0 && fragmented[0].count==128,"fragmented writes collapse to one full stream");
    }

    return TestHarness::finish("v3 cekirdek");
}
