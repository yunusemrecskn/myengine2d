#pragma once
#include <Engine.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Son Fener — script'lerin ortak parçaları
//
//  Script'ler birbirini doğrudan çağırmaz, sahnenin olay kanalıyla konuşur:
//  diken oyuncuya HurtPlayer gönderir, oyuncu FlamesChanged yayar, HUD onu
//  dinler. Oyuncunun anlık durumu (konum, atılıyor mu...) sf::player()'da
//  durur; düşmanlar ve tuzaklar oradan okur.
// ══════════════════════════════════════════════════════════════════════════════
namespace sf {

// ── Oyuncuya komutlar ───────────────────────────────────────────────────────
struct HurtPlayer   { int amount = 1; glm::vec2 from{ 0.f, 0.f }; bool respawn = false; };
struct BouncePlayer { float speed = 620.f; };
struct HealPlayer   { int amount = 1; };
struct LockPlayer   { bool locked = true; };

// ── Oyuncudan ve dünyadan haberler ──────────────────────────────────────────
struct FlamesChanged  { int flames = 3; int maxFlames = 3; };
struct SparkCollected { int count = 0; };
struct CheckpointLit  { std::string id; };
struct PlayerDied     {};
struct PlayerRespawning {};
struct BeaconLit      {};
struct CameraFocus    { glm::vec2 point{ 0.f, 0.f }; float zoom = 1.f; float duration = 0.f; };
struct Toast          { std::string key; };

// ── Oyuncunun anlık durumu (PlayerScript her kare yazar) ────────────────────
struct PlayerState {
    bool      present = false;
    glm::vec2 position{ 0.f, 0.f };   // kapsülün merkezi (dünya)
    glm::vec2 velocity{ 0.f, 0.f };
    bool      dashing = false;
    bool      invulnerable = false;
    bool      dead = false;
    bool      onFloor = false;
    int       facing = 1;
    int       flames = 3;
};
inline PlayerState& player() {
    static PlayerState state;
    return state;
}

// ── Eksen hizalı kutu ve oyuncunun vuruş kutusu ─────────────────────────────
struct Box {
    glm::vec2 min{ 0.f, 0.f }, max{ 0.f, 0.f };
    bool overlaps(const Box& o) const {
        return min.x < o.max.x && o.min.x < max.x && min.y < o.max.y && o.min.y < max.y;
    }
};
inline Box boxAround(glm::vec2 center, glm::vec2 half) { return { center - half, center + half }; }
// Kapsülden biraz küçük: sıyırıp geçen temas hasar saymaz (adil his).
inline Box playerBox() { return boxAround(player().position + glm::vec2(0.f, -1.f), { 8.f, 18.f }); }
inline bool touchesPlayer(const Box& b) {
    const PlayerState& p = player();
    return p.present && !p.dead && b.overlaps(playerBox());
}

// ── Kayıt anahtarları (GameData; "kayit" yuvasına yazılır) ──────────────────
namespace key {
inline const char* level      = "sf.level";        // devam edilecek bölüm dosyası
inline const char* checkpoint = "sf.checkpoint";   // son yakılan meşalenin adı
inline const char* collected  = "sf.collected";    // bu bölümde toplananlar ("|ad|ad|")
inline const char* lit        = "sf.lit";          // bu bölümde yakılan meşaleler
inline const char* deaths     = "sf.deaths";       // bu bölümdeki ölümler
inline const char* time       = "sf.time";         // bu bölümde geçen süre (sn)
inline const char* sparks     = "sf.sparks";       // bu bölümde toplanan kıvılcım
inline const char* runSparks  = "sf.run.sparks";   // oyun boyunca
inline const char* runDeaths  = "sf.run.deaths";
inline const char* runTime    = "sf.run.time";
inline const char* master     = "sf.set.master";   // ayarlar (0..1, bool, dil)
inline const char* music      = "sf.set.music";
inline const char* shake      = "sf.set.shake";
inline const char* lang       = "sf.set.lang";
}

inline bool listHas(const char* k, const std::string& id) {
    return GameData::getString(k).find("|" + id + "|") != std::string::npos;
}
inline void listAdd(const char* k, const std::string& id) {
    if (listHas(k, id)) return;
    std::string s = GameData::getString(k);
    if (s.empty()) s = "|";
    GameData::setString(k, s + id + "|");
}

// Bölümün kendi ilerlemesini sıfırlar (yeni bölüme girerken).
inline void resetLevelProgress(const std::string& levelFile) {
    GameData::setString(key::level, levelFile);
    GameData::setString(key::checkpoint, "");
    GameData::setString(key::collected, "");
    GameData::setString(key::lit, "");
    GameData::setInt(key::deaths, 0);
    GameData::setFloat(key::time, 0.f);
    GameData::setInt(key::sparks, 0);
}

// ── Ayarlar: kayıttan ayrı, kendiliğinden kalıcı (Settings) ─────────────────
inline float masterVolume() { return Settings::getFloat(key::master, 0.8f); }
inline float musicVolume()  { return Settings::getFloat(key::music, 0.7f); }
inline bool  shakeEnabled() { return Settings::getBool(key::shake, true); }

// Sahnenin müziği sahne ayarındaki düzeyle başlar; oyuncunun müzik ayarı
// onun üstüne çarpılır.
inline void applyAudio(Scene& scene) {
    AudioEngine::setMasterVolume(masterVolume());
    AudioEngine::setMusicVolume(scene.settings().musicVolume * musicVolume());
}
inline void shake(Script& s, float strength, float duration) {
    if (shakeEnabled()) s.shakeCamera(strength, duration);
}

// ── Girdi: proje kökündeki input.json yoksa (ör. eski editör) aynı haritayı kur ──
inline void ensureInput() {
    if (!InputMap::hasAction("dash")) {
        InputMap::addAction("dash");
        InputMap::bindKey("dash", SDLK_LSHIFT);
        InputMap::bindKey("dash", SDLK_x);
        InputMap::bindKey("dash", SDLK_k);
        InputMap::bindPadButton("dash", SDL_CONTROLLER_BUTTON_X);
        InputMap::bindPadAxis("dash", SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 1.f, 0.5f);
    }
}

// ── Küçük yardımcılar ───────────────────────────────────────────────────────
inline glm::vec2 worldPos(Script& s, Entity e) {
    return e ? Hierarchy::world(s.reg(), e.getHandle()).position : glm::vec2{ 0.f, 0.f };
}
inline float approach(float value, float target, float delta) {
    return value < target ? std::min(value + delta, target) : std::max(value - delta, target);
}
inline float damp(float value, float target, float rate, float dt) {
    return target + (value - target) * std::exp(-rate * dt);
}
inline glm::vec2 damp(glm::vec2 value, glm::vec2 target, float rate, float dt) {
    return target + (value - target) * std::exp(-rate * dt);
}
inline std::string formatTime(float seconds) {
    const int total = static_cast<int>(seconds);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d:%02d", total / 60, total % 60);
    return buf;
}

// Parçacık patlaması: toplamalı, ışıktan etkilenmeyen kıvılcımlar.
inline void burst(Scene& scene, glm::vec2 at, int count, glm::vec4 c0, glm::vec4 c1,
                  float speed = 160.f, float life = 0.6f, float size = 5.f, float gravity = -120.f) {
    // Karanlık mağarada görünsün: toplamalı karışım, ışıktan etkilenmez.
    BurstStyle style;
    style.speed = speed;
    style.life = life;
    style.size = size;
    style.gravity = gravity;
    style.blend = BlendMode::Add;
    style.unshaded = true;
    style.layer = 14;
    ParticleSystem::spawnBurst(scene, at, count, c0, c1, style);
}

// Etiketin rengini değiştirir (arayüz yazısını belirip kaybolur yapmak için).
inline void setLabelAlpha(Script& s, const std::string& name, float alpha) {
    if (Entity e = s.find(name))
        if (auto* l = s.reg().try_get<UILabelComponent>(e.getHandle())) l->color.a = alpha;
}
inline void setPanelAlpha(Script& s, const std::string& name, float alpha) {
    if (Entity e = s.find(name))
        if (auto* p = s.reg().try_get<UIPanelComponent>(e.getHandle())) p->style.color.a = alpha;
}

} // namespace sf
