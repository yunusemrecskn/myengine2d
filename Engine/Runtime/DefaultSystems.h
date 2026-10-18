#pragma once

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  Varsayılan sahne sistemleri (Faz B6)
//
//  Sahnenin kare sırası burada tek yerde yazılıdır (tests/test_baseline.cpp
//  sırayı denetler): arayüz → script başlatma → fizik → parallax → script
//  güncelleme → yol bulma → sprite animasyonu → parçacık → ses kaynakları →
//  zamanlayıcı → tween → AnimationPlayer → kamera → silme kuyruğu.
//  Sahne katmanı sistemleri tanımaz; onları bu üst katman kaydeder.
// ══════════════════════════════════════════════════════════════════════════════
namespace Runtime {

// Verilen sahnenin boru hattını varsayılan sistemlerle kurar (öncekileri siler).
void installDefaultSystems(Scene& scene);

// Bundan sonra kurulan her sahne varsayılan sistemlerle başlar. Application
// açılırken çağırır; uygulamasız çalışan araçlar ve testler bir kez çağırır.
void useDefaultSystems();

} // namespace Runtime
