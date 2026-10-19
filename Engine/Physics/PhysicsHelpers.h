#pragma once
#include <glm/glm.hpp>
#include <box2d/box2d.h>
#include "Scene/Components/Components.h"
#include "Physics/PhysicsWorld.h"

// ══════════════════════════════════════════════════════════════════════════════
//  Physics Helpers
//  Script'lerde RigidBody ile etkileşim için temiz, tür-güvenli fonksiyonlar.
//
//  Örnek:
//  Bu katman Box2D'nin birimiyle (metre/sn) çalışır; oyun kodu için Script
//  API'si (setVelocity, velocity, applyImpulse) projenin birimine çevirir.
//
//    auto vel = Physics::getLinearVelocity(rb);
//    Physics::setLinearVelocity(rb, {5.f, 0.f});
//    Physics::applyImpulse(rb, {0.f, 10.f});
// ══════════════════════════════════════════════════════════════════════════════
namespace Physics {

    inline b2BodyId getBodyId(const RigidBodyComponent& rb) {
        return rb.runtimeBody ? *static_cast<b2BodyId*>(rb.runtimeBody) : b2_nullBodyId;
    }

    inline bool isValid(const RigidBodyComponent& rb) {
        if (!rb.runtimeBody) return false;
        return b2Body_IsValid(getBodyId(rb));
    }

    // ── Velocity (m/s — metre/saniye) ─────────────────────────────────────
    inline glm::vec2 getLinearVelocity(const RigidBodyComponent& rb) {
        if (!isValid(rb)) return {0.f, 0.f};
        b2Vec2 v = b2Body_GetLinearVelocity(getBodyId(rb));
        return { v.x, v.y };
    }

    inline void setLinearVelocity(RigidBodyComponent& rb, const glm::vec2& v) {
        if (!isValid(rb)) return;
        b2Body_SetLinearVelocity(getBodyId(rb), { v.x, v.y });
    }

    inline float getAngularVelocity(const RigidBodyComponent& rb) {
        if (!isValid(rb)) return 0.f;
        return b2Body_GetAngularVelocity(getBodyId(rb));
    }

    inline void setAngularVelocity(RigidBodyComponent& rb, float rad_per_sec) {
        if (!isValid(rb)) return;
        b2Body_SetAngularVelocity(getBodyId(rb), rad_per_sec);
    }

    // ── Force & Impulse ───────────────────────────────────────────────────
    // Sürekli kuvvet: N (Newton). Her karede (onUpdate) çağrılır; bir karede
    // verilen kuvvetler toplanır ve sonraki karenin HER sabit fizik adımında
    // uygulanır. Böylece etkisi kare hızından bağımsızdır (30 ya da 144 FPS
    // aynı itişi verir). Çağırmayı bırakınca kuvvet de kalkar.
    inline void beginForceWrite(RigidBodyComponent& rb) {
        // Önceki karenin kuvveti fizik adımı atılmadığı için beklediyse bu
        // karenin kuvvetiyle değiştirilir (üst üste binip ikiye katlanmaz).
        if (rb.forceStale) {
            rb.pendingForce = { 0.f, 0.f };
            rb.pendingTorque = 0.f;
            rb.forceStale = false;
        }
        rb.forceWritten = true;
    }
    inline void applyForce(RigidBodyComponent& rb, const glm::vec2& force_newtons) {
        // onFixedUpdate içinde (sabit adımda): kuvvet bu adıma verilir.
        if (PhysicsWorld::inFixedStep() && isValid(rb)) {
            b2Body_ApplyForceToCenter(getBodyId(rb), { force_newtons.x, force_newtons.y }, true);
            return;
        }
        beginForceWrite(rb);
        rb.pendingForce += force_newtons;
    }

    // Impulse: anlık darbe (kg·m/s). Zıplama, patlama vb. için.
    inline void applyImpulse(RigidBodyComponent& rb, const glm::vec2& impulse) {
        if (!isValid(rb)) return;
        b2Body_ApplyLinearImpulseToCenter(getBodyId(rb), { impulse.x, impulse.y }, true);
    }

    // Sürekli tork (N·m); applyForce gibi her karede çağrılır.
    inline void applyTorque(RigidBodyComponent& rb, float torque) {
        if (PhysicsWorld::inFixedStep() && isValid(rb)) {   // onFixedUpdate: bu adıma
            b2Body_ApplyTorque(getBodyId(rb), torque, true);
            return;
        }
        beginForceWrite(rb);
        rb.pendingTorque += torque;
    }

    // ── Pozisyon (teleport) ───────────────────────────────────────────────
    // Fizik cismini belirli bir pikseldeki konuma taşır. Transform'u da
    // değiştirmek gerekmez: nesnenin konumuna yazmak (setPosition) aynı işi
    // yapar, fizik sistemi gövdeyi Transform'a taşır.
    inline void teleport(RigidBodyComponent& rb, const glm::vec2& pixel_pos, float degrees = 0.f) {
        if (!isValid(rb)) return;
        b2Vec2 m = PhysicsWorld::toMetersVec(pixel_pos);
        b2Body_SetTransform(getBodyId(rb), m, b2MakeRot(glm::radians(degrees)));
        b2Body_SetAwake(getBodyId(rb), true);
    }

    // ── Kütle ve durum ─────────────────────────────────────────────────────
    inline float getMass(const RigidBodyComponent& rb) {
        if (!isValid(rb)) return 0.f;
        return b2Body_GetMass(getBodyId(rb));
    }

    inline void wakeUp(RigidBodyComponent& rb) {
        if (!isValid(rb)) return;
        b2Body_SetAwake(getBodyId(rb), true);
    }

    inline bool isAwake(const RigidBodyComponent& rb) {
        if (!isValid(rb)) return false;
        return b2Body_IsAwake(getBodyId(rb));
    }

} // namespace Physics
