#pragma once
// C++ script bağlama bileşenleri. Toplayıcı: Scene/Components/Components.h
#include "Scene/ScriptProperties.h"
#include <glm/glm.hpp>
#include <string>
#include <vector>
#include <cstdint>
#include <functional>
#include <entt/entt.hpp>

// ─── NativeScript: C++ script bağlama ────────────────────────────────────
class Scene;   // ScriptBase'in sahne işaretçisi için (tanım Scene/Scene.h'da)

struct NativeScriptComponent {
    // Kullanım:
    //   auto& ns = registry.emplace<NativeScriptComponent>(entity);
    //   ns.bind<PlayerController>();
    struct ScriptBase {
        entt::entity entity = entt::null;
        entt::registry* registry = nullptr;
        // Script'in içinde yaşadığı sahne. Zamanlayıcı, tween, grup, olay ve
        // fizik sorgularına erişim buradan gelir; Scene::onUpdate doldurur.
        // Rahat API için Gameplay/Script.h içindeki `Script` tabanını kullan.
        Scene* scene = nullptr;
        virtual void onCreate() {}
        virtual void onUpdate(float /*dt*/) {}
        virtual void onDestroy() {}
        // Nesne (ya da bir atası) kapatılınca / yeniden açılınca (C1.1).
        // Duraklatmada çağrılmaz: donan nesne yalnız güncellenmez.
        virtual void onEnable() {}
        virtual void onDisable() {}
        // C1.2: sahnede birlikte başlayan bütün script'lerin onCreate'i bitince
        // bir kez (ilk onUpdate'ten önce); başka nesnelerin hazır olduğu yer.
        virtual void onReady() {}
        // Her sabit fizik adımından önce, sabit dt ile (kuvvet, hız: kare
        // hızından bağımsız fizik).
        virtual void onFixedUpdate(float /*fixedDt*/) {}
        // Bütün onUpdate'lerden ve animasyondan sonra, kameradan önce.
        virtual void onLateUpdate(float /*dt*/) {}
        virtual ~ScriptBase() = default;
        // Inspector'da düzenlenen değişkenler (Scene/ScriptProperties.h).
        virtual void properties(ScriptProperties& /*p*/) {}
    };

    ScriptBase* instance = nullptr;
    std::string scriptName;   // Serialization + registry lookup için
    // onCreate istisna attı ya da fabrika boş döndü: script bu bağlamada bir
    // daha kurulmaz (her kare yeniden kurulup aynı hatayı vermesin). Yeniden
    // bağlama (başka script, hot reload) sıfırlar. Kaydedilmez.
    bool startFailed = false;
    // Son karede etkin miydi (onEnable/onDisable geçişi için). Kaydedilmez.
    bool runtimeEnabled = true;
    bool runtimeReady = false;   // onReady çağrıldı (kaydedilmez)
    // Bu nesneye özel script ayarları (Inspector'da değiştirilenler; sahne
    // dosyasına yazılır, script başlarken değişkenlere konur).
    ScriptValueMap propertyValues;

    std::function<ScriptBase* ()>     instantiate;
    std::function<void(ScriptBase*)> destroy;

    // Template bind — runtime type olmadan kullanmak istersen.
    // Ama ScriptRegistry::bindTo(...) tercih edilir (scriptName otomatik set edilir).
    template<typename T>
    void bind() {
        instantiate = []() -> ScriptBase* { return new T(); };
        destroy = [](ScriptBase* s) { delete static_cast<T*>(s); s = nullptr; };
    }
};
