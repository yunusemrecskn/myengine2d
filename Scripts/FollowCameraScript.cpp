#include <Engine.h>

// ══════════════════════════════════════════════════════════════════════════════
//  FollowCameraScript — Kamerayı oyuncuya bağlar
//
//  ARTIK TAKİBİ KENDİ YAPMIYOR: takip, yumuşatma, seviye sınırları ve sarsıntı
//  CameraComponent'in kendi alanlarıdır ve motor tarafından işletilir
//  (Scene::updateCameras). Bu script yalnızca hedefi bir kez bağlar.
//
//  Yani aynı davranış SCRIPT YAZMADAN da elde edilir: Inspector'da kameranın
//  "Takip hedefi" alanına "Player" yazmak yeterlidir. Script, JSON'da bu alan
//  ayarlanmamış eski sahneler için makul bir varsayılan kurar.
// ══════════════════════════════════════════════════════════════════════════════
struct FollowCameraScript : Script {
    std::string targetTag = "Player";
    float smoothing = 0.18f;     // saniye; küçük = daha sıkı takip

    void onCreate() override {
        auto* cam = tryGet<CameraComponent>();
        if (!cam) return;
        if (cam->followTag.empty()) {
            cam->followTag = targetTag;
            cam->followSmoothing = smoothing;
        }
    }
};

// Motor bu satır sayesinde script'i kendisi tanır; başka hiçbir yere
// kayıt eklemek gerekmez.
MYENGINE_REGISTER_SCRIPT(FollowCameraScript, "FollowCamera");
