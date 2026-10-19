#pragma once
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

class Scene;
class Selection;

// ══════════════════════════════════════════════════════════════════════════════
//  SceneHierarchyPanel — Sahnedeki nesnelerin listesi
//
//  • Sahne ağacı: çocuklar girintili, ok ile açılır/kapanır. Satırı başka
//    bir satırın üstüne sürüklemek onu çocuğu yapar; satırın üst/alt
//    kenarına bırakmak kardeş olarak sıralar; boş alana bırakmak köke taşır.
//    Nesne dünyada yerinde kalır.
//  • Arama (düz liste), tür ikonları, grup rozetleri
//  • "+" düğmesi ve boş alana sağ tık: hazır nesneler (EntityTemplates);
//    yeni nesne sahnede görünen alanın ortasında (spawnPosition) oluşur
//  • Çift tık ya da F2: yerinde yeniden adlandırma
//  • Ctrl/⌘ + tık seçime ekler/çıkarır, Shift + tık aralık seçer (C2.1); sil
//    ve çoğalt bütün seçime uygulanır
//  • Sağ tık: alt nesne ekle, ebeveynden ayır, yeniden adlandır, çoğalt, sil
//  • Prefab örnekleri: kök prefab renginde; kaynaktan gelen iç nesneler
//    gizlidir (Godot gibi). Sağ tık: prefab'ı aç, bağlantıyı kopar.
//  Yapısal değişiklikler structuralChange ile bildirilir (geri alma geçmişi).
// ══════════════════════════════════════════════════════════════════════════════
class SceneHierarchyPanel {
public:
    void draw(Scene* scene, entt::entity& selected, bool* structuralChange = nullptr,
              Selection* selection = nullptr);
    // Oynayan (geçici) sahne gösteriliyor: aynı ad uyarısı yok (üretilen çarpıştırıcılar,
    // spawn edilen mermiler aynı adı taşır; numaralandırmak kalıcı bir şey değiştirmez).
    bool runtimeScene = false;

    // Yeni nesnelerin oluşacağı dünya konumu (editör kamerasının merkezi).
    glm::vec2 spawnPosition{ 0.f, 0.f };
    // Prefab örneğinin kaynağını düzenlemek için açar (proje köküne göreli yol).
    std::function<void(const std::string&)> onOpenPrefab;

private:
    struct Frame;   // bir çizimin ortak durumu (SceneHierarchyPanel.cpp)
    void drawNode(Frame& f, entt::entity e, int depth);

    char         m_filter[96] = "";
    std::unordered_set<std::uint32_t> m_collapsed;   // kapalı düğümler
    // Kardeşiyle aynı adı taşıyan nesneler (birkaç karede bir hesaplanır).
    std::unordered_set<std::uint32_t> m_duplicateNames;
    int m_duplicateScanFrame = -1000;
    entt::entity m_renaming = entt::null;
    char         m_renameBuf[128] = "";
    bool         m_focusRename = false;
    bool         m_renamed = false;            // bu karede ad değişti
    entt::entity m_lastSelected = entt::null;  // seçim değişince ataları aç
    // Shift + tık aralığı: son tıklanan ve geçen karenin görünen satır sırası.
    entt::entity m_anchor = entt::null;
    std::vector<entt::entity> m_order, m_prevOrder;
};
