#include "Editor/EntityTemplates.h"
#include "Editor/EditorTheme.h"
#include "Scene/Scene.h"
#include "ECS/Components.h"
#include "Assets/AssetManager.h"
#include "Renderer/Renderer2D.h"
#include <imgui.h>
#include <string>

namespace EntityTemplates {
namespace {

using EditorUI::Icon;

// Metin şablonları için projedeki bir font: kökteki bir font tercih edilir
// (editörün kendi fontları Assets/fonts altındadır). Font yoksa metin, font
// seçilene kadar görünmez.
std::string defaultFontPath() {
    const auto& fonts = EditorUI::ProjectFiles(EditorUI::AssetKind::Font);
    for (const std::string& f : fonts)
        if (f.find('/') == std::string::npos) return f;
    return fonts.empty() ? std::string{} : fonts.front();
}

TextComponent& addText(Entity& e, const std::string& text, float fontSize) {
    auto& t = e.addComponent<TextComponent>();
    t.text = text;
    t.fontPath = defaultFontPath();
    t.fontSize = fontSize;
    t.layer = 6;
    t.centered = true;
    if (!t.fontPath.empty()) t.font = AssetManager::loadFont(t.fontPath, fontSize);
    return t;
}

SpriteComponent& addSprite(Entity& e, glm::vec2 size, glm::vec4 color, int layer = 1) {
    auto& sp = e.addComponent<SpriteComponent>();
    sp.textureID = Renderer2D::getWhiteTextureID();
    sp.size = size;
    sp.color = color;
    sp.layer = layer;
    return sp;
}

void addBody(Entity& e, RigidBodyComponent::BodyType type, glm::vec2 size,
             bool sensor = false, bool fixedRotation = false) {
    auto& rb = e.addComponent<RigidBodyComponent>();
    rb.type = type;
    rb.fixedRotation = fixedRotation;
    auto& bc = e.addComponent<BoxColliderComponent>();
    bc.size = size;
    bc.isSensor = sensor;
}

struct Item { Kind kind; const char* label; Icon icon; const char* tip; };

bool iconItem(const Item& item) {
    const auto& pal = EditorTheme::pal();
    ImGui::PushID(static_cast<int>(item.kind));
    const bool clicked = ImGui::Selectable("##item", false, 0, ImVec2(230.f, 26.f));
    const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float cy = (mn.y + mx.y) * 0.5f;
    EditorUI::DrawIcon(dl, item.icon, ImVec2(mn.x + 12.f, cy), 6.5f,
                       EditorTheme::U32(pal.accent), 1.6f);
    const ImVec2 ts = ImGui::CalcTextSize(item.label);
    dl->AddText(ImVec2(mn.x + 28.f, cy - ts.y * 0.5f), EditorTheme::U32(pal.text), item.label);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", item.tip);
    ImGui::PopID();
    return clicked;
}

} // namespace

entt::entity create(Scene& scene, Kind kind, const glm::vec2& at) {
    auto placed = [&](const char* name) {
        Entity e = scene.createEntity(name);
        e.getComponent<TransformComponent>().position = { at.x, at.y, 0.f };
        return e;
    };
    switch (kind) {
        case Kind::Empty:
            return placed("Yeni Nesne").getHandle();
        case Kind::Sprite: {
            Entity e = placed("Sprite");
            addSprite(e, { 64.f, 64.f }, { 1.f, 1.f, 1.f, 1.f });
            return e.getHandle();
        }
        case Kind::Text: {
            Entity e = placed("Metin");
            addText(e, "Metin", 32.f);
            return e.getHandle();
        }
        case Kind::HudText: {
            // Ekrana sabit: konum, sol üst köşeden piksel cinsinden kaymadır.
            Entity e = scene.createEntity("Ekran Metni");
            e.getComponent<TransformComponent>().position = { 24.f, -24.f, 0.f };
            auto& t = addText(e, "Skor: 0", 28.f);
            t.centered = false;
            t.screenSpace = true;
            t.anchor = { 0.f, 1.f };
            t.layer = 20;
            return e.getHandle();
        }
        case Kind::Camera: {
            Entity e = placed("Kamera");
            e.addComponent<CameraComponent>().primary = (scene.getPrimaryCamera() == entt::null);
            return e.getHandle();
        }
        case Kind::PhysicsBox: {
            Entity e = placed("Fizik Kutusu");
            addSprite(e, { 48.f, 48.f }, { 0.95f, 0.62f, 0.30f, 1.f }, 2);
            addBody(e, RigidBodyComponent::BodyType::Dynamic, { 48.f, 48.f });
            return e.getHandle();
        }
        case Kind::Platform: {
            Entity e = placed("Zemin");
            addSprite(e, { 320.f, 32.f }, { 0.36f, 0.45f, 0.56f, 1.f });
            addBody(e, RigidBodyComponent::BodyType::Static, { 320.f, 32.f });
            return e.getHandle();
        }
        case Kind::Character: {
            // Kodla yürütülen karakter: kapsül + kinematik gövde + Karakter
            // Gövdesi. Script'te setVelocityX(...) ve moveAndSlide(dt).
            Entity e = placed("Karakter");
            addSprite(e, { 32.f, 48.f }, { 0.36f, 0.78f, 0.95f, 1.f }, 3);
            auto& rb = e.addComponent<RigidBodyComponent>();
            rb.type = RigidBodyComponent::BodyType::Kinematic;
            rb.fixedRotation = true;
            auto& c = e.addComponent<CapsuleColliderComponent>();
            c.radius = 15.f;
            c.height = 48.f;
            c.categoryBits = CollisionLayer::Player;
            e.addComponent<CharacterBodyComponent>();
            return e.getHandle();
        }
        case Kind::OneWayPlatform: {
            Entity e = placed("Tek yönlü platform");
            addSprite(e, { 160.f, 16.f }, { 0.55f, 0.48f, 0.36f, 1.f });
            addBody(e, RigidBodyComponent::BodyType::Static, { 160.f, 16.f });
            e.getComponent<BoxColliderComponent>().oneWay = true;
            return e.getHandle();
        }
        case Kind::Trigger: {
            // Görünmez alan: oyuncu girince script'te overlaps(...) ile yakalanır.
            Entity e = placed("Tetik Alanı");
            addBody(e, RigidBodyComponent::BodyType::Static, { 96.f, 96.f }, /*sensor=*/true);
            return e.getHandle();
        }
        case Kind::Particles: {
            Entity e = placed("Parçacık Yayıcı");
            auto& em = e.addComponent<ParticleEmitterComponent>();
            em.emissionRate = 60.f;
            em.lifeMin = 0.5f; em.lifeMax = 1.0f;
            em.velMin = { -30.f,  70.f };
            em.velMax = {  30.f, 160.f };
            em.gravity = 40.f;
            em.sizeStart = 14.f; em.sizeEnd = 0.f;
            em.colorStart = { 1.f, 0.75f, 0.20f, 0.95f };
            em.colorEnd   = { 0.9f, 0.10f, 0.05f, 0.f };
            em.blend = BlendMode::Add;   // ateş üst üste bindikçe parlar
            em.unshaded = true;          // karanlıkta da kendi renginde yanar
            return e.getHandle();
        }
        case Kind::Tilemap: {
            Entity e = placed("Tilemap");
            auto& tm = e.addComponent<TilemapComponent>();
            tm.width = 16; tm.height = 8;
            tm.cellSize = 32.f;
            tm.ensureSize();
            return e.getHandle();
        }
        case Kind::Light: {
            Entity e = placed("Işık");
            auto& l = e.addComponent<Light2DComponent>();
            l.color = { 1.f, 0.86f, 0.62f };   // sıcak lamba
            l.radius = 280.f;
            l.shadows = true;
            return e.getHandle();
        }
        case Kind::Polygon: {
            Entity e = placed("Çokgen");
            e.addComponent<Polygon2DComponent>().color = { 0.35f, 0.75f, 0.55f, 1.f };
            return e.getHandle();
        }
        case Kind::Line: {
            Entity e = placed("Çizgi");
            auto& l = e.addComponent<Line2DComponent>();
            l.width = 10.f;
            l.joint = Line2DComponent::Joint::Round;
            l.beginCap = l.endCap = Line2DComponent::Cap::Round;
            l.color = { 0.95f, 0.75f, 0.3f, 1.f };
            return e.getHandle();
        }
        case Kind::Occluder: {
            Entity e = placed("Işık engelleyici");
            auto& o = e.addComponent<LightOccluder2DComponent>();
            o.points = { { -32.f, -32.f }, { 32.f, -32.f }, { 32.f, 32.f }, { -32.f, 32.f } };
            return e.getHandle();
        }
    }
    return entt::null;
}

bool drawMenu(Kind& chosen) {
    static const Item kBasic[] = {
        { Kind::Empty,   "Boş nesne",    Icon::Box,    "Yalnız konumu olan nesne; bileşenleri sonra eklersin." },
        { Kind::Sprite,  "Sprite",       Icon::Scene,  "Görsel. Inspector'da bir resim seç." },
        { Kind::Polygon, "Çokgen",       Icon::Polygon, "Noktalarla çizilen dolu şekil (arazi, platform)." },
        { Kind::Line,    "Çizgi",        Icon::Line,   "Kalın çizgi: yol, ip, lazer, kenarlık." },
        { Kind::Text,    "Metin",        Icon::Text,   "Sahnede duran yazı." },
        { Kind::HudText, "Ekran metni",  Icon::Text,   "Kamerayla kaymayan arayüz yazısı (skor, can, süre)." },
        { Kind::Camera,  "Kamera",       Icon::Camera, "Oyunun ekranda neyi göstereceğini belirler." },
    };
    static const Item kPhysics[] = {
        { Kind::PhysicsBox, "Fizik kutusu",   Icon::Box,       "Yerçekimiyle düşen, çarpışan kutu." },
        { Kind::Platform,   "Zemin / platform", Icon::Grid,    "Hareket etmeyen, üstünde durulabilen yüzey." },
        { Kind::OneWayPlatform, "Tek yönlü platform", Icon::Line, "Alttan zıplanınca geçilen, üstünde durulan platform." },
        { Kind::Character,  "Karakter",       Icon::Capsule,   "Kodla yürütülen oyuncu/düşman: duvarda durur,\n"
                                                               "yokuş çıkar (script'te moveAndSlide)." },
        { Kind::Trigger,    "Tetik alanı",    Icon::Crosshair, "Görünmez alan: içine girildiğini script yakalar." },
    };
    static const Item kEffects[] = {
        { Kind::Particles, "Parçacık yayıcı", Icon::Spark, "Ateş, duman, kıvılcım gibi efektler." },
        { Kind::Tilemap,   "Tilemap",         Icon::Grid,  "Karolarla boyanan harita (Tile Paleti)." },
    };
    static const Item kLights[] = {
        { Kind::Light,    "Işık",             Icon::Light, "Çevresini aydınlatan, gölge düşüren 2D ışık.\n"
                                                           "Karanlık için Sahne → Görüntü → Ortam ışığı." },
        { Kind::Occluder, "Işık engelleyici", Icon::Box,   "Işığı kesen çokgen (duvar, sütun, kutu)." },
    };
    bool picked = false;
    auto group = [&](const char* title, const Item* items, int count) {
        ImGui::SeparatorText(title);
        for (int i = 0; i < count; ++i)
            if (iconItem(items[i])) { chosen = items[i].kind; picked = true; }
    };
    group("Temel", kBasic, 7);
    group("Fizik", kPhysics, 5);
    group("Efekt ve harita", kEffects, 2);
    group("Işık", kLights, 2);
    return picked;
}

// ── Hazır sahneler ─────────────────────────────────────────────────────────
const SceneInfo& sceneInfo(SceneKind kind) {
    static const SceneInfo kInfos[] = {
        { "Boş sahne",      "Yalnız bir kamera. Her şeyi sen eklersin.",          Icon::Scene },
        { "Platform",       "Yerçekimi, bir zemin ve düşen bir fizik kutusu.",     Icon::Box },
        { "Kuşbakışı",      "Yerçekimi yok; üstten görünen oyunlar için.",         Icon::Crosshair },
        { "Menü ekranı",    "Başlık ve bilgi yazısı; fizik yok.",                  Icon::Text },
    };
    return kInfos[static_cast<int>(kind)];
}

void buildScene(Scene& scene, SceneKind kind) {
    Entity cam = scene.createEntity("Kamera");
    cam.addComponent<CameraComponent>().primary = true;

    switch (kind) {
        case SceneKind::Empty:
        case SceneKind::COUNT:
            break;
        case SceneKind::Platformer: {
            scene.settings().gravity = { 0.f, -800.f };
            Entity ground = scene.createEntity("Zemin");
            ground.getComponent<TransformComponent>().position = { 0.f, -220.f, 0.f };
            addSprite(ground, { 960.f, 40.f }, { 0.36f, 0.45f, 0.56f, 1.f });
            addBody(ground, RigidBodyComponent::BodyType::Static, { 960.f, 40.f });
            create(scene, Kind::PhysicsBox, { 0.f, 40.f });
            break;
        }
        case SceneKind::TopDown: {
            scene.settings().gravity = { 0.f, 0.f };
            Entity player = scene.createEntity("Oyuncu");
            addSprite(player, { 48.f, 48.f }, { 0.35f, 0.75f, 1.f, 1.f }, 2);
            addBody(player, RigidBodyComponent::BodyType::Dynamic, { 48.f, 48.f },
                    /*sensor=*/false, /*fixedRotation=*/true);
            break;
        }
        case SceneKind::Menu: {
            scene.settings().gravity = { 0.f, 0.f };
            Entity title = scene.createEntity("Başlık");
            title.getComponent<TransformComponent>().position = { 0.f, 80.f, 0.f };
            addText(title, "Oyunun Adı", 64.f).layer = 10;
            Entity hint = scene.createEntity("Bilgi");
            hint.getComponent<TransformComponent>().position = { 0.f, -40.f, 0.f };
            addText(hint, "Başlamak için Enter", 28.f).color = { 0.85f, 0.88f, 0.95f, 1.f };
            break;
        }
    }
}

} // namespace EntityTemplates
