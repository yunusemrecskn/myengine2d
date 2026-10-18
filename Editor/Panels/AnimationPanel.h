#pragma once
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <functional>
#include <string>
#include <vector>

class Scene;
struct AnimationClip;
struct AnimationPlayerComponent;

// ══════════════════════════════════════════════════════════════════════════════
//  AnimationPanel — anahtar kareli animasyonların zaman çizelgesi
//
//  Seçili nesnenin (ya da seçili çocuğun atasındaki) Animasyon Oynatıcısını
//  düzenler: animasyon ekle/adlandır/sil, süre ve döngü, iz'ler (hedef +
//  özellik ya da olay), anahtarlar (çift tık ekler, sürüklenir, sağ tık eğri),
//  oynatma çizgisi ve önizleme.
//
//  Önizleme sahnenin özelliklerini geçici olarak değiştirir; çizgi oynadıkça
//  ya da anahtarlar değiştikçe uygulanır (durgunken Inspector'daki düzenleme
//  korunur, ◆ ile anahtara yazılır). Önizleme bitince (başka nesne/animasyon,
//  Oynat, panel kapanır) özellikler eski değerlerine döner. Geçmiş anlık
//  görüntüsü ve kaydetme önizlemesiz değerleri görür (Suspend).
// ══════════════════════════════════════════════════════════════════════════════
class AnimationPanel {
public:
    // scene: düzenlenen sahne (oynarken çalışan sahne yalnız izlenir).
    void draw(Scene* scene, entt::entity selected, bool playing, bool* open);

    // Önizlemenin değiştirdiği özellikleri eski değerlerine döndürür.
    void endPreview(Scene* scene);
    // Sahne yeniden kuruldu (geri al, sahne aç): eski tanıtıcılar geçersiz.
    void reset();
    bool previewActive() const { return m_preview; }

    // Önizlemesiz değerleri geçici olarak geri koyar (kayıt, geçmiş), sonra
    // kullanıcının o anki değerlerini yerine yazar.
    class Suspend {
    public:
        Suspend(AnimationPanel& panel, Scene* scene);
        ~Suspend();
        Suspend(const Suspend&) = delete;
        Suspend& operator=(const Suspend&) = delete;
    private:
        AnimationPanel& m_panel;
        Scene* m_scene;
        std::vector<glm::vec4> m_current;
    };

    std::function<void()> onChanged;    // anahtar/iz/animasyon değişti (geçmiş + kirli)

private:
    struct Saved {
        entt::entity entity;
        std::string  property;
        glm::vec4    value;
    };

    entt::entity choosePlayer(const entt::registry& reg, entt::entity selected) const;
    void applyPreview(entt::registry& reg, const AnimationClip& clip);
    void drawToolbar(entt::registry& reg, AnimationPlayerComponent& ap, AnimationClip& clip);
    void drawTimeline(entt::registry& reg, AnimationClip& clip);
    void drawKeyEditor(entt::registry& reg, AnimationClip& clip);
    void drawAddTrackPopup(entt::registry& reg, AnimationClip& clip);
    void addKeyAt(entt::registry& reg, AnimationClip& clip, int track, float time);
    float snapTime(float t) const;
    void changed() { if (onChanged) onChanged(); }

    Scene*       m_scene = nullptr;   // bu karede çizilen sahne
    entt::entity m_player = entt::null;
    int   m_clip = 0;
    float m_time = 0.f;
    bool  m_preview = false;          // özellikler sahneye uygulandı
    bool  m_previewPlaying = false;   // ▶ önizleme oynuyor
    bool  m_previewBackwards = false;
    bool  m_needApply = false;
    std::vector<Saved> m_saved;

    float m_pxPerSec = 220.f;         // yakınlık
    float m_scroll = 0.f;             // görünen ilk saniye
    float m_snap = 0.05f;             // anahtar zamanı adımı (0 = serbest)
    int   m_selTrack = -1, m_selKey = -1;
    int   m_dragTrack = -1, m_dragKey = -1;
    bool  m_scrubbing = false;
    char  m_rename[64]{};
    entt::entity m_addTarget = entt::null;
    int   m_ctxTrack = -1, m_ctxKey = -1;
};
