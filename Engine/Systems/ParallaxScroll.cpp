#include "Systems/ParallaxScroll.h"
#include "Scene/Scene.h"
#include <cmath>

void ParallaxScroll::update(Scene& scene, float dt) {
    scene.getRegistry().view<ParallaxComponent>().each([dt](ParallaxComponent& p) {
        if (p.autoScroll == glm::vec2(0.f)) return;
        p.autoOffset += p.autoScroll * dt;
        for (int axis = 0; axis < 2; ++axis)
            if (p.repeatSize[axis] > 0.f)
                p.autoOffset[axis] = std::fmod(p.autoOffset[axis], p.repeatSize[axis]);
    });
}
