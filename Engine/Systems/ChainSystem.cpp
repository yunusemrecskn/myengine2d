#include "Systems/ChainSystem.h"
#include "Assets/AssetManager.h"
#include "Core/Log.h"
#include "Scene/Hierarchy.h"
#include "Scene/Scene.h"
#include "Scene/SceneSerializer.h"
#include <cmath>
#include <string>
#include <vector>

namespace {

// Uç tutturucu: görünmez statik gövde. Bağlı nesnenin çocuğu olur (statik
// gövde ebeveyniyle taşınır: hareketli platformdaki ip onunla gider).
entt::entity makeAnchor(Scene& scene, entt::entity chain, const std::string& name,
                        const std::string& attach, const glm::vec2& world) {
    auto& reg = scene.getRegistry();
    entt::entity parent = chain;
    if (!attach.empty()) {
        const entt::entity found = scene.findByTagOrGroup(attach);
        if (found == entt::null) LOG_WARN("Zincir: bağlanacak nesne yok: " << attach << " (dünyaya sabitlendi)");
        else parent = found;
    }
    Entity anchor = scene.createChild(parent, name);
    // Yerel konum: ebeveynin dünya dönüşümünün tersiyle.
    const glm::vec2 local = Hierarchy::world(reg, parent).toLocal(world);
    auto& t = anchor.getComponent<TransformComponent>();
    t.position = { local.x, local.y, 0.f };
    anchor.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
    return anchor.getHandle();
}

void connect(entt::registry& reg, entt::entity self, glm::vec2 anchor, entt::entity other,
             const std::string& otherName, glm::vec2 otherAnchor) {
    auto& j = reg.emplace_or_replace<JointComponent>(self);
    j.type = JointComponent::Type::Pin;
    j.connectedTo = otherName;
    j.anchor = anchor;
    j.connectedAnchor = otherAnchor;
    j.collideConnected = false;
    // Ad benzersiz olsa da bağ önceden verilir: aynı adlı başka nesneye gitmesin.
    j.runtimeConnected = other;
    j.runtimeConnectedResolved = true;
}

} // namespace

void ChainSystem::build(Scene& scene) {
    auto& reg = scene.getRegistry();
    std::vector<entt::entity> pending;
    reg.view<JointChainComponent>().each([&](entt::entity e, const JointChainComponent& c) {
        if (!c.runtimeBuilt) pending.push_back(e);
    });
    for (const entt::entity e : pending) {
        if (!reg.valid(e)) continue;
        JointChainComponent chain = reg.get<JointChainComponent>(e);   // kopya: kurulum havuzları büyütür
        const std::vector<glm::vec2> points = chain.plannedPoints();
        const std::string base = reg.all_of<TagComponent>(e) ? reg.get<TagComponent>(e).name : "Zincir";
        std::vector<entt::entity> links;
        std::vector<float> halves;
        if (points.size() >= 2) {
            const Hierarchy::World world = Hierarchy::world(reg, e);
            const float thickness = std::max(1.f, chain.thickness);
            const unsigned int texture = chain.linkTexture.empty() ? 0u : AssetManager::loadTexture(chain.linkTexture);
            for (std::size_t i = 0; i + 1 < points.size(); ++i) {
                const glm::vec2 a = points[i], b = points[i + 1];
                const float len = std::max(1.f, glm::distance(a, b));
                const glm::vec2 mid = (a + b) * 0.5f;
                const std::string name = base + "." + std::to_string(i + 1);
                entt::entity link = entt::null;
                if (!chain.linkPrefab.empty()) {
                    link = SceneSerializer::instantiatePrefab(scene, chain.linkPrefab, /*announce=*/false);
                    if (link != entt::null) {
                        reg.get<TagComponent>(link).name = name;
                        Hierarchy::setParent(reg, link, e, /*keepWorld=*/false);
                    }
                }
                if (link == entt::null) link = scene.createChild(e, name).getHandle();
                auto& t = reg.get<TransformComponent>(link);
                t.position = { mid.x, mid.y, 0.f };
                t.rotation.z = glm::degrees(std::atan2(b.y - a.y, b.x - a.x));
                auto& rb = reg.get_or_emplace<RigidBodyComponent>(link);
                rb.type = RigidBodyComponent::BodyType::Dynamic;
                rb.angularDamping = std::max(rb.angularDamping, 0.2f);
                const bool hasShape = reg.any_of<BoxColliderComponent, CircleColliderComponent,
                                                 CapsuleColliderComponent, PolygonColliderComponent>(link);
                if (!hasShape) {
                    auto& box = reg.emplace<BoxColliderComponent>(link);
                    box.size = { len, thickness };
                    box.density = chain.density;
                }
                if (texture && !reg.all_of<SpriteComponent>(link)) {
                    auto& s = reg.emplace<SpriteComponent>(link);
                    s.texturePath = chain.linkTexture;
                    s.textureID = texture;
                    s.size = { len, thickness };
                    s.layer = chain.layer;
                }
                // Önceki halkaya (ilk halka başlangıç tutturucusuna) eklem.
                if (links.empty()) {
                    const entt::entity start = makeAnchor(scene, e, base + ".A", chain.startAttach, world.apply(a));
                    connect(reg, link, { -len * 0.5f, 0.f }, start, base + ".A", { 0.f, 0.f });
                } else {
                    const std::string prevName = base + "." + std::to_string(i);
                    connect(reg, link, { -len * 0.5f, 0.f }, links.back(), prevName, { halves.back(), 0.f });
                }
                links.push_back(link);
                halves.push_back(len * 0.5f);
            }
            // Bitiş: tutturucunun eklemi son halkaya bağlanır (bir nesnede tek eklem).
            if (!chain.endFree) {
                const entt::entity finish = makeAnchor(scene, e, base + ".B", chain.endAttach, world.apply(points.back()));
                connect(reg, finish, { 0.f, 0.f }, links.back(), base + "." + std::to_string(links.size()),
                        { halves.back(), 0.f });
            }
            if (chain.line) {
                auto& line = reg.emplace_or_replace<Line2DComponent>(e);
                line.points = points;
                line.width = chain.lineWidth;
                line.color = chain.lineColor;
                line.joint = Line2DComponent::Joint::Round;
                line.layer = chain.layer;
            }
        }
        auto& stored = reg.get<JointChainComponent>(e);
        stored.runtimeBuilt = true;
        stored.runtimeLinks = std::move(links);
        stored.runtimeHalfLengths = std::move(halves);
    }
}

void ChainSystem::updateLines(Scene& scene) {
    auto& reg = scene.getRegistry();
    reg.view<JointChainComponent, Line2DComponent>().each([&](const JointChainComponent& c, Line2DComponent& line) {
        if (!c.runtimeBuilt || !c.line || c.runtimeLinks.empty()) return;
        // Halkalar zincirin çocuğudur: yerel dönüşümlerinden eklem noktaları.
        line.points.clear();
        for (std::size_t i = 0; i < c.runtimeLinks.size(); ++i) {
            const auto* t = reg.try_get<TransformComponent>(c.runtimeLinks[i]);
            if (!t) return;
            const float r = glm::radians(t->rotation.z);
            const glm::vec2 axis = glm::vec2(std::cos(r), std::sin(r)) * c.runtimeHalfLengths[i];
            const glm::vec2 center{ t->position.x, t->position.y };
            line.points.push_back(center - axis);
            if (i + 1 == c.runtimeLinks.size()) line.points.push_back(center + axis);
        }
    });
}
