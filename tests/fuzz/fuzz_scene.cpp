// Fuzz: sahne / prefab JSON'u (C5.2). Okunan sahne bir kare çalıştırılır ve
// yeniden yazılır; yazılan metin tekrar okunabilmeli (gidiş-dönüş).
#include "FuzzTarget.h"
#include "Runtime/DefaultSystems.h"
#include "Scene/Scene.h"
#include "Scene/SceneSerializer.h"

void fuzzSeeds(std::vector<std::string>& out) {
    out.push_back(R"({"name":"F","entities":[{"Tag":{"name":"A"},"Transform":{"position":[1,2,0]},
        "Sprite":{"color":[1,0,0,1]},"RigidBody":{"type":"dynamic"},"BoxCollider":{"size":[10,10]},
        "Children":[{"Tag":{"name":"B"},"Light2D":{"radius":50}}]}]})");
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static const bool ready = [] { Runtime::useDefaultSystems(); return true; }();
    (void)ready;
    const std::string text(reinterpret_cast<const char*>(data), size);
    Scene scene("Fuzz");
    if (!SceneSerializer::deserializeFromString(scene, text)) return 0;
    scene.onUpdate(1.f / 60.f);   // okunan değerlerle bir kare: fizik, animasyon, arayüz, ışık
    std::string written;
    if (!SceneSerializer::serializeToString(scene, written)) fuzzFail("okunan sahne yazılamadı");
    Scene again("Fuzz2");
    if (!SceneSerializer::deserializeFromString(again, written)) fuzzFail("yazılan sahne yeniden okunamadı");
    return 0;
}
