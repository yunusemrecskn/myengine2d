#pragma once
#include <entt/entt.hpp>
#include <glm/glm.hpp>

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  SceneHierarchyPanel — Sahnedeki nesnelerin listesi
//
//  • Arama, tür ikonları, grup rozetleri
//  • "+" düğmesi ve boş alana sağ tık: hazır nesneler (EntityTemplates);
//    yeni nesne sahnede görünen alanın ortasında (spawnPosition) oluşur
//  • Çift tık ya da F2: yerinde yeniden adlandırma
//  • Sağ tık: yeniden adlandır, çoğalt, sil
//  Yapısal değişiklikler structuralChange ile bildirilir (geri alma geçmişi).
// ══════════════════════════════════════════════════════════════════════════════
class SceneHierarchyPanel {
public:
    void draw(Scene* scene, entt::entity& selected, bool* structuralChange = nullptr);

    // Yeni nesnelerin oluşacağı dünya konumu (editör kamerasının merkezi).
    glm::vec2 spawnPosition{ 0.f, 0.f };

private:
    char         m_filter[96] = "";
    entt::entity m_renaming = entt::null;
    char         m_renameBuf[128] = "";
    bool         m_focusRename = false;
};
