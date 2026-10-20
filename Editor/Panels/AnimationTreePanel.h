#pragma once
#include <entt/entt.hpp>
#include <imgui.h>
#include <array>
#include <string>
#include <vector>

class Scene;
struct AnimationTreeComponent;

// ══════════════════════════════════════════════════════════════════════════════
//  AnimationTreePanel — animasyon durum makinesi grafiği (C3.2)
//
//  Seçili nesnenin Animasyon Ağacı: solda parametreler ve seçilen durumun ya
//  da geçişin ayarları, sağda durumlar (kutular) ve geçişler (oklar).
//    • Çift tık / sağ tık > Yeni durum: durum ekler; kutuyu sürükleyerek taşınır.
//    • Kutunun sağındaki noktadan başka kutuya sürükle: geçiş.
//    • "Herhangi durum" kutusundan çıkan geçiş her durumdan geçerlidir.
//    • Boş alanı sürükle (ya da orta tuş): görünümü kaydır; tekerlek: yakınlaştır.
//      Delete: seçileni sil.
//  Oynarken çalışan durum vurgulanır; parametreler canlı değiştirilip denenebilir.
// ══════════════════════════════════════════════════════════════════════════════
class AnimationTreePanel {
public:
    // true: ağaç değişti (EditorApp geçmişe kaydeder).
    bool draw(Scene* scene, entt::entity selected, bool playing, bool* open);
    // Görsel doğrulama: durumu ya da geçişi seç (-1: yok).
    void selectForTest(int state, int transition) { m_testSelect = { state, transition }; }

private:
    bool drawSidebar(entt::registry& reg, entt::entity e, AnimationTreeComponent& tree, bool playing);
    bool drawParams(AnimationTreeComponent& tree, bool playing);
    bool drawStateProps(entt::registry& reg, entt::entity e, AnimationTreeComponent& tree);
    bool drawTransitionProps(AnimationTreeComponent& tree);
    bool drawCanvas(AnimationTreeComponent& tree, bool playing);
    void removeState(AnimationTreeComponent& tree, int index);
    void select(int state, int transition);

    entt::entity m_entity = entt::null;
    int    m_state = -1;          // seçili durum
    int    m_transition = -1;     // seçili geçiş
    ImVec2 m_pan{ 260.f, 80.f };  // grafik kökeninin tuvaldeki yeri
    float  m_zoom = 1.f;          // tekerlekle yakınlaştırma (ortalama sığdırır)
    int    m_drag = -2;           // sürüklenen durum (-1: herhangi durum kutusu yok, -2: hiçbiri)
    bool   m_dragMoved = false;
    bool   m_panning = false;
    int    m_linkFrom = -2;       // çizilen geçişin kaynağı (-1 = herhangi durum, -2 = yok)
    ImVec2 m_menuAt{ 0.f, 0.f };  // sağ tık menüsünün grafik konumu
    int    m_menuState = -2;
    bool   m_frame = true;        // bir sonraki çizimde görünümü durumlara ortala
    bool   m_viewTouched = false; // kullanıcı kaydırdı/taşıdı: tuval boyu değişince yeniden ortalanmaz
    ImVec2 m_lastCanvas{ 0.f, 0.f };
    // Ad düzenleme tamponları (yazarken liste sırası değişmesin).
    std::array<char, 64> m_stateName{};
    int    m_stateNameFor = -1;
    std::vector<std::array<char, 64>> m_paramNames;
    std::array<int, 2> m_testSelect{ -2, -2 };
};
