#include "Systems/SubViewports.h"
#include "ECS/Components.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Renderer/Framebuffer.h"
#include "Renderer/Renderer2D.h"
#include "Renderer/SceneRenderer.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>

struct SubViewportRuntime {
    Framebuffer target;
};

namespace SubViewports {
namespace {

bool g_rendering = false;
unsigned int g_excluded = 0;

const std::string& tagOf(const entt::registry& reg, entt::entity e) {
    static const std::string empty;
    const auto* t = reg.try_get<TagComponent>(e);
    return t ? t->name : empty;
}

}  // namespace

bool isViewportPath(const std::string& path) {
    return path.size() > 9 && path.compare(0, 9, kPrefix) == 0;
}

bool rendering() { return g_rendering; }
unsigned int excludedTexture() { return g_excluded; }

unsigned int texture(const entt::registry& reg, const std::string& name) {
    unsigned int found = 0;
    reg.view<SubViewportComponent>().each([&](entt::entity e, const SubViewportComponent& v) {
        if (!found && v.runtime && v.runtime->target.isValid() && tagOf(reg, e) == name)
            found = v.runtime->target.getColorTexture();
    });
    return found;
}

void bindDisplays(entt::registry& reg) {
    if (reg.view<SubViewportComponent>().empty()) return;
    reg.view<SpriteComponent>().each([&](SpriteComponent& s) {
        if (isViewportPath(s.texturePath)) s.textureID = texture(reg, s.texturePath.substr(9));
    });
    reg.view<UIImageComponent>().each([&](UIImageComponent& im) {
        if (isViewportPath(im.texturePath)) im.textureID = texture(reg, im.texturePath.substr(9));
    });
}

void renderAll(Scene& scene) {
    if (g_rendering) return;   // görüntünün içinde görüntü çizilmez
    auto& reg = scene.getRegistry();
    auto view = reg.view<SubViewportComponent>();
    if (view.empty()) return;
    GraphicsDevice* dev = RHI::device();
    if (!dev) return;
    const RenderTargetHandle previous = dev->currentRenderTarget();
    bool switched = false;

    for (entt::entity e : view) {
        auto& v = view.get<SubViewportComponent>(e);
        if (v.update == SubViewportComponent::Update::Disabled) continue;
        const glm::ivec2 size = glm::clamp(v.size, glm::ivec2(1), glm::ivec2(4096));
        if (!v.runtime) v.runtime = std::make_shared<SubViewportRuntime>();
        Framebuffer& target = v.runtime->target;
        if (!target.isValid() || target.getWidth() != size.x || target.getHeight() != size.y) {
            if (target.isValid()) target.resize(size.x, size.y);
            else target.create(size.x, size.y);
            v.rendered = false;
        }
        if (!target.isValid()) continue;
        if (v.update == SubViewportComponent::Update::Once && v.rendered) continue;

        // Bakış: seçilen kamera (konumu, açısı, yakınlığı) ya da bu nesne.
        const entt::entity camEntity = v.camera.empty() ? entt::null : scene.findByTag(v.camera);
        CameraComponent cam;
        TransformComponent eye;
        if (camEntity != entt::null && reg.all_of<CameraComponent, TransformComponent>(camEntity)) {
            cam = reg.get<CameraComponent>(camEntity);
            eye = reg.get<TransformComponent>(camEntity);
            if (Hierarchy::hasParent(reg, camEntity)) {
                const Hierarchy::World w = Hierarchy::world(reg, camEntity);
                eye.position = { w.position.x, w.position.y, w.z };
            }
        } else {
            cam.zoom = std::max(0.001f, v.zoom);
            const Hierarchy::World w = Hierarchy::world(reg, e);
            eye.position = { w.position.x, w.position.y, 0.f };
        }
        const glm::mat4 viewProj = cam.getProjection(static_cast<float>(size.x), static_cast<float>(size.y)) *
                                   glm::inverse(eye.getMatrix());

        target.bind();
        switched = true;
        glm::vec4 bg = v.clearColor;
        if (v.background == SubViewportComponent::Background::Scene)
            bg = scene.settings().environment.background;
        else if (v.background == SubViewportComponent::Background::Transparent)
            bg = glm::vec4(0.f);
        Renderer2D::clear(bg.r, bg.g, bg.b, bg.a);

        SceneRenderer::Options options;
        options.overrideViewProj = &viewProj;
        options.postProcess = v.postEffects;
        options.drawUI = v.drawUI;
        g_rendering = true;
        g_excluded = target.getColorTexture();
        SceneRenderer::render(scene, size.x, size.y, options);
        g_rendering = false;
        g_excluded = 0;
        v.rendered = true;
    }
    if (switched) dev->bindRenderTarget(previous);
}

}  // namespace SubViewports
