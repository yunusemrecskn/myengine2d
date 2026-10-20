#pragma once
#include <string>
#include <unordered_set>
#include <vector>
#include "Scene/Scene.h"

// ══════════════════════════════════════════════════════════════════════════════
//  Scene Serializer (v3)
//
//  Sahnenin entity'lerini ve component'lerini JSON'a kaydeder / yükler.
//  v3 ile eklendi:
//    • Tilemap ve ParticleEmitter component'leri de serialize edilir.
//    • serializeToString / deserializeFromString — editörün UNDO/REDO
//      sistemi anlık görüntüleri (snapshot) bellekte JSON metni olarak tutar.
//    • duplicateEntity — entity'yi TÜM component'leriyle kopyalar (Ctrl+D).
//    • Prefab'lar: bir nesneyi (alt ağacıyla) .prefab.json olarak kaydet,
//      başka sahnelere BAĞLI örnek olarak koy; kaynak değişince örnekler de
//      değişir (Godot'taki iç içe sahneler).
//
//  Desteklenen component'ler: Tag, Transform, Sprite, Camera, Text, AudioSource,
//  RigidBody, BoxCollider, CircleCollider, SpriteAnimation, Script(isim),
//  Tilemap, ParticleEmitter. (Script'in kendisi değil adı yazılır; yüklemede
//  ScriptRegistry aynı sınıfı yeniden bağlar.)
// ══════════════════════════════════════════════════════════════════════════════

class SceneSerializer {
public:
    // ── Dosya tabanlı ────────────────────────────────────────────────────
    static bool serialize(Scene& scene, const std::string& path);
    // Mevcut entity'ler TEMİZLENMEZ. Girdi önce geçici sahnede tamamen
    // doğrulanır; hata halinde canlı sahneye hiçbir entity eklenmez.
    static bool deserialize(Scene& scene, const std::string& path);
    // Son başarısız deserialize çağrısının nedeni ("entity.AnimationPlayer…: unknown ease"); başarıda boş.
    static const std::string& lastError();

    // ── Bellek tabanlı (editör geçmişi / undo-redo) ─────────────────────
    static bool serializeToString(Scene& scene, std::string& out);
    static bool deserializeFromString(Scene& scene, const std::string& jsonText);

    // ── Entity araçları ─────────────────────────────────────────────────
    // src'yi tüm component'leriyle kopyalar; kopyanın adı "(kopya)" alır,
    // konumu hafifçe kaydırılır, Camera.primary kapatılır (iki primary olmasın).
    // Başarısızsa entt::null döner.
    static entt::entity duplicateEntity(Scene& scene, entt::entity src);

    // ── Pano (C2.2) ─────────────────────────────────────────────────────
    // Nesneleri alt ağaçlarıyla ve dünya dönüşümleriyle metne yazar: başka
    // sahneye, başka editör penceresine yapıştırılabilir (sistem panosu).
    static std::string copyEntities(Scene& scene, const std::vector<entt::entity>& roots);
    static bool isClipboardText(const std::string& text);

    // ── Canlı hata ayıklayıcı (C2.8) ────────────────────────────────────
    // Nesnenin kendi bileşenleri (yerel dönüşüm, çocuklar olmadan), JSON metni.
    static std::string entityComponents(Scene& scene, entt::entity e);
    // Tek bileşeni JSON değerinden yazar: Tag (ad), Transform ve alanları
    // yansımayla tanımlı bileşenler. Özel biçimli bileşenler (Tilemap, script
    // özellikleri...) ve nesnede olmayan bileşen reddedilir.
    static bool applyComponent(Scene& scene, entt::entity e, const std::string& key,
                               const std::string& valueJson, std::string* error = nullptr);
    // Pano metnindeki nesneleri sahneye ekler: parent verilmişse onun çocuğu
    // olarak (dünyada aynı yerde), değilse kök. Adlar kardeşler arasında
    // benzersiz olur, ikinci ana kamera olmaz. Eklenen kökler döner.
    static std::vector<entt::entity> pasteEntities(Scene& scene, const std::string& text,
                                                   entt::entity parent = entt::null);

    // ── Prefab'lar (iç içe sahneler) ────────────────────────────────────
    // Nesneyi alt ağacıyla .prefab.json olarak yazar (tek köklü bir sahne
    // dosyası; editörde sahne gibi açılıp düzenlenir) ve nesneyi o prefab'ın
    // ÖRNEĞİNE çevirir (Godot: "Dalı sahne olarak kaydet").
    static bool saveEntityAsPrefab(Scene& scene, entt::entity e,
                                   const std::string& path);

    // Prefab (ya da herhangi bir sahne) dosyasından BAĞLI bir örnek kurar.
    // Sahneye yalnız referans yazılır; kaynak değişince örnekler de değişir.
    // Birden çok köklü sahnede kökler dosya adında ortak bir kökün altına girer.
    // announce=false: günlüğe yazmaz (oyunda sık üretilen mermi, efekt).
    static entt::entity instantiatePrefab(Scene& scene, const std::string& path,
                                          bool announce = true);

    // Örneğin bağlantısını koparır: alt ağaç sıradan nesnelere döner ve
    // bundan sonra sahneye olduğu gibi yazılır. İç içe örnekler örnek kalır.
    static bool unpackPrefab(Scene& scene, entt::entity instanceRoot);

    // Asenkron yükleme ve doku boşaltma (C1.3): sahnenin başvurduğu görsel
    // dosyaları; prefab örneklerinin içindekiler de (kaynakları okunarak).
    static std::vector<std::string> referencedImages(const std::string& scenePath);
    static void collectImages(Scene& scene, std::unordered_set<std::string>& out);

    // Bir nesnenin ait olduğu en dıştaki örnek kökü (parça değilse kendisi).
    static entt::entity outermostInstance(const entt::registry& reg, entt::entity e);

    // Örnek kökünde geçersiz kılmalar (C0-3): kökün bileşenleri örnekte
    // değiştirilebilir, eklenip kaldırılabilir; sahneye yalnız prefab'dan farkı
    // yazılır ("Prefab": { "overrides": {...}, "removed": [...] }). Prefab
    // düzenlenince değiştirilmemiş alanlar örneklere yine gelir.
    // Prefab'dan farklı olan bileşenlerin dosya anahtarları ("Script", "Sprite"...).
    static std::vector<std::string> prefabOverrides(Scene& scene, entt::entity instanceRoot);
    // Bir bileşeni (boş: hepsini) prefab'daki haline döndürür.
    static bool revertPrefabOverride(Scene& scene, entt::entity instanceRoot,
                                     const std::string& componentKey = {});
};
