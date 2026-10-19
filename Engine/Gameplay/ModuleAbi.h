#pragma once
#include "Gameplay/ScriptRegistry.h"
#include "Scene/Components/Components.h"
#include "Scene/Scene.h"
#include <cstdint>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  Script modülü ABI kimliği (Faz B9d)
//
//  ScriptBuilder her modüle myengine_module_abi() adlı küçük bir işlev ekler
//  (üretilmiş kaynak); ScriptModule modülü yükledikten sonra onu çağırır ve
//  motorun kendi değerleriyle karşılaştırır. Uyuşmazsa modülün kayıtları
//  silinir ve modül kapatılır:
//    • layout: script'lerin doğrudan kullandığı türlerin boyutları. Modül
//      eski başlıklarla derlenmişse (motor güncellendi, modül yeniden
//      derlenmedi) farklıdır; o modülün kodu bileşenleri yanlış okurdu.
//    • probe: bir motor işlevinin modülden görülen adresi (macOS/Linux). Modül
//      motor kodunu kendine gömmüşse (-undefined dynamic_lookup ile bağlanıp
//      motor kütüphanesini de içeren bir dylib) farklıdır: modül statik
//      verinin ikinci bir kopyasına yazardı (kayıtlar, sahne yığını).
// ══════════════════════════════════════════════════════════════════════════════
extern "C" {
struct MyEngineModuleAbi {
    int           version;   // bu yapının biçimi (ModuleAbi::kVersion)
    std::uint64_t layout;
    const void*   probe;
};
}

namespace ModuleAbi {

constexpr int kVersion = 1;
constexpr const char* kSymbol = "myengine_module_abi";

// Script arayüzünün sürümü: boyutu değiştirmeyen değişikliklerde (ScriptBase'e
// sanal işlev eklemek sanal tabloyu kaydırır) el ile artırılır.
// 2: onEnable/onDisable (C1.1). 3: onReady, onFixedUpdate, onLateUpdate (C1.2).
constexpr std::uint64_t kInterfaceRevision = 3;

// Script'lerin doğrudan kullandığı türlerin boyutlarının özeti (FNV-1a).
constexpr std::uint64_t layout() {
    const std::uint64_t sizes[] = {
        kInterfaceRevision,
        sizeof(NativeScriptComponent::ScriptBase), sizeof(NativeScriptComponent), sizeof(Entity), sizeof(Scene),
        sizeof(TransformComponent), sizeof(SpriteComponent), sizeof(RigidBodyComponent),
        sizeof(BoxColliderComponent), sizeof(CharacterBodyComponent), sizeof(TextComponent),
        sizeof(AnimationPlayerComponent), sizeof(UIButtonComponent), sizeof(std::string),
        sizeof(SpriteAnimationComponent), sizeof(CameraComponent), sizeof(ParticleEmitterComponent),
        sizeof(EntityStateComponent), sizeof(AudioSourceComponent), sizeof(UIRectComponent),
    };
    std::uint64_t hash = 1469598103934665603ull;
    for (const std::uint64_t size : sizes) {
        hash ^= size;
        hash *= 1099511628211ull;
    }
    return hash;
}

// Bir motor işlevinin bu derleme biriminden görülen adresi.
inline const void* probe() { return reinterpret_cast<const void*>(&ScriptRegistry::currentModule); }

inline MyEngineModuleAbi current() { return { kVersion, layout(), probe() }; }

// Modülün kimliği motorunkiyle uyuşuyor mu? Uyuşmuyorsa nedeni error'a yazılır.
// checkProbe: adres karşılaştırması (Windows'ta içe aktarma tablosu yüzünden yapılmaz).
inline bool compatible(const MyEngineModuleAbi* module, std::string& error, bool checkProbe) {
    const MyEngineModuleAbi engine = current();
    if (!module) {
        error = "modülde ABI kimliği yok (eski bir motorla derlenmiş): script'leri yeniden derleyin";
        return false;
    }
    if (module->version != engine.version || module->layout != engine.layout) {
        error = "modül bu motorun başlıklarıyla derlenmemiş: script'leri yeniden derleyin";
        return false;
    }
    if (checkProbe && module->probe != engine.probe) {
        error = "modül motor kodunun ikinci bir kopyasını içeriyor (motor kütüphanesiyle bağlanmış)";
        return false;
    }
    return true;
}

} // namespace ModuleAbi
