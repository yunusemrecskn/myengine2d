#pragma once
#include "Editor/Content/SpriteSheet.h"
#include "Scene/Components/SpriteAnimationComponent.h"
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <string>
#include <vector>

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  SpriteSlicerPanel — sprite sayfası dilimleyici (C3.4)
//
//  Bir sprite sayfasını ızgaraya böler (sütun × satır ya da kare boyu, kenar
//  boşluğu, aralık; "Otomatik bul" saydam şeritlerden tahmin eder), karelere
//  tıklayarak klip kurar ya da her satırı klip yapar. Uygula: seçili nesnenin
//  Sprite + Sprite Animasyonu'na yazar; nesne yoksa görselden yeni nesne kurar.
// ══════════════════════════════════════════════════════════════════════════════
class SpriteSlicerPanel {
public:
    // target: düzenlenecek nesne (entt::null: Uygula yeni nesne kurar).
    void open(Scene& scene, const std::string& imagePath, entt::entity target);
    bool isOpen() const { return m_open; }
    // true: sahne değişti (geçmişe kaydedilir). spawnAt: yeni nesnenin yeri.
    // created: yeni kurulan nesne (seçmek için).
    bool draw(Scene* scene, glm::vec2 spawnAt, entt::entity* created);

private:
    void drawSheet(float width, float height);
    bool apply(Scene& scene, glm::vec2 spawnAt, entt::entity* created);
    void toggleFrame(int frame, bool range);

    bool  m_open = false;
    bool  m_focus = false;
    std::string m_path;
    entt::entity m_target = entt::null;
    SpriteSheet::Image m_image;
    SpriteSheet::Grid  m_grid;
    unsigned int m_texture = 0;
    int   m_mode = 0;                     // 0 sütun × satır, 1 kare boyu
    glm::vec2 m_cell{ 32.f, 32.f };
    std::vector<int> m_frames;            // seçilen kareler (tıklama sırası)
    int   m_lastFrame = -1;
    char  m_clipName[64] = "bekle";
    float m_fps = 10.f;
    bool  m_loop = true;
    std::vector<SpriteClip> m_clips;      // uygulanacak klipler (nesnenin mevcutları dahil)
    std::string m_status;
    // Boş kareler (görsel taraması pahalı: ızgara değişince yeniden).
    std::vector<char> m_empty;
    SpriteSheet::Grid m_emptyFor;
    bool emptyCell(int frame);
};
