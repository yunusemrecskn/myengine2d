#include "SceneRender/SubViewports.h"
#include "Assets/AssetManager.h"
#include "Renderer/Framebuffer.h"
#include "Renderer/Renderer2D.h"
#include "RHI/GraphicsDevice.h"
#include "Scene/Hierarchy.h"
#include "Scene/Scene.h"
#include <algorithm>

struct SubViewportRuntime {
    Framebuffer target;
    std::string path;   // AssetManager'daki sanal yol

    ~SubViewportRuntime() {
        if (!path.empty()) AssetManager::removeVirtualTexture(path, target.getColorTexture());
    }
};

namespace SubViewports {

namespace {

// Hedef yeniden kuruldu: materyallerin önbelleğindeki eski tanıtıcı bırakılır.
void forgetMaterialTextures(entt::registry& reg, const std::string& path) {
    reg.view<ShaderMaterialComponent>().each([&](ShaderMaterialComponent& m) {
        for (const auto& [name, texture] : m.textures)
            if (texture == path) { m.runtime.ptr.reset(); break; }
    });
}

} // namespace

glm::mat4 viewProjection(entt::registry& reg, entt::entity e) {
    const auto& v = reg.get<SubViewportComponent>(e);
    const float w = static_cast<float>(v.width), h = static_cast<float>(v.height);
    if (!v.camera.empty()) {
        for (const entt::entity c : reg.view<const CameraComponent, const TagComponent, const TransformComponent>()) {
            if (reg.get<TagComponent>(c).name != v.camera) continue;
            const auto& cam = reg.get<CameraComponent>(c);
            TransformComponent eye = reg.get<TransformComponent>(c);
            const Hierarchy::World world = Hierarchy::world(reg, c);
            eye.position = { world.position.x, world.position.y, world.z };
            return cam.getProjection(w, h) * glm::inverse(eye.getMatrix());
        }
    }
    CameraComponent cam;
    cam.zoom = std::max(0.001f, v.zoom);
    TransformComponent eye;
    const Hierarchy::World world = Hierarchy::world(reg, e);
    eye.position = { world.position.x, world.position.y, 0.f };
    return cam.getProjection(w, h) * glm::inverse(eye.getMatrix());
}

bool isDisplayPath(const std::string& path) { return path.rfind(kPrefix, 0) == 0; }

void renderAll(Scene& scene, const SceneRenderer::Options& base) {
    auto& reg = scene.getRegistry();
    if (reg.storage<SubViewportComponent>().empty()) return;
    GraphicsDevice* dev = RHI::device();
    if (!dev) return;
    const RenderTargetHandle previous = dev->currentRenderTarget();
    bool switched = false;

    std::vector<entt::entity> views;
    for (const entt::entity e : reg.view<SubViewportComponent>(entt::exclude<DisabledTag>)) views.push_back(e);
    for (const entt::entity e : views) {
        auto& v = reg.get<SubViewportComponent>(e);
        if (v.update == SubViewportComponent::Update::Disabled) continue;
        v.width = std::clamp(v.width, 1, 4096);
        v.height = std::clamp(v.height, 1, 4096);
        if (!v.runtime.ptr) v.runtime.ptr = std::make_shared<SubViewportRuntime>();
        SubViewportRuntime& rt = *v.runtime.ptr;
        const std::string path = std::string(kPrefix) + (reg.all_of<TagComponent>(e) ? reg.get<TagComponent>(e).name : "");
        bool recreated = false;
        if (!rt.target.isValid() || rt.target.getWidth() != v.width || rt.target.getHeight() != v.height) {
            if (!rt.path.empty()) AssetManager::removeVirtualTexture(rt.path, rt.target.getColorTexture());
            if (rt.target.isValid()) rt.target.resize(v.width, v.height);
            else rt.target.create(v.width, v.height);
            v.rendered = false;
            recreated = true;
        }
        if (!rt.target.isValid()) continue;
        const unsigned int texture = rt.target.getColorTexture();
        if (rt.path != path || recreated) {
            if (!rt.path.empty() && rt.path != path) AssetManager::removeVirtualTexture(rt.path, texture);
            rt.path = path;
            forgetMaterialTextures(reg, path);
        }
        AssetManager::setVirtualTexture(path, texture);   // başka sahnenin aynı adlı görüntüsü yazmış olabilir
        if (v.update == SubViewportComponent::Update::Once && v.rendered) continue;

        const glm::mat4 viewProj = viewProjection(reg, e);
        rt.target.bind();
        switched = true;
        glm::vec4 bg = v.clearColor;
        if (v.background == SubViewportComponent::Background::Scene) bg = scene.settings().environment.background;
        else if (v.background == SubViewportComponent::Background::Transparent) bg = glm::vec4(0.f);
        Renderer2D::clear(bg.r, bg.g, bg.b, bg.a);

        SceneRenderer::Options options;
        options.overrideViewProj = &viewProj;
        options.postProcess = v.postEffects;
        options.drawUI = v.drawUI;
        options.subViewports = false;
        options.applyParallax = base.applyParallax;
        options.shaderTime = base.shaderTime;
        Renderer2D::setFeedbackGuard(texture);
        SceneRenderer::render(scene, v.width, v.height, options);
        Renderer2D::setFeedbackGuard(0);
        v.rendered = true;
    }
    if (switched) dev->bindRenderTarget(previous);
}

void bindDisplays(entt::registry& reg) {
    if (AssetManager::virtualTextureCount() == 0) return;
    reg.view<SpriteComponent>().each([](SpriteComponent& s) {
        if (isDisplayPath(s.texturePath)) s.textureID = AssetManager::loadTexture(s.texturePath);
    });
    reg.view<Polygon2DComponent>().each([](Polygon2DComponent& p) {
        if (isDisplayPath(p.texturePath)) p.textureID = AssetManager::loadTexture(p.texturePath);
    });
    reg.view<UIImageComponent>().each([](UIImageComponent& im) {
        if (isDisplayPath(im.texturePath)) im.textureID = AssetManager::loadTexture(im.texturePath);
    });
}

} // namespace SubViewports
