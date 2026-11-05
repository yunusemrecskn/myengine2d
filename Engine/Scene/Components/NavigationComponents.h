#pragma once
// Yol bulma ajanı bileşenleri. Toplayıcı: Scene/Components/Components.h
#include <glm/glm.hpp>
#include <string>
#include <vector>
#include <cstdint>

// ─── Yol bulma ajanı (Godot NavigationAgent2D) ───────────────────────────
//  Hedefe sahnenin yol bulma ızgarası üzerinden (engellerin etrafından)
//  gider. Script navigateTo(hedef) der ya da followTarget bir nesnenin adını
//  verir (düşman oyuncuyu kovalar). autoMove açıkken ajan nesneyi kendisi
//  yürütür: Karakter Gövdesi varsa moveAndSlide ile (o zaman script ayrıca
//  moveAndSlide çağırmamalı), dinamik gövdeyse hızla, yoksa konumla.
struct NavigationAgentComponent {
    float       speed = 140.f;          // px/sn
    float       arriveDistance = 6.f;   // hedefe bu kadar yaklaşınca varılmış sayılır
    float       repathInterval = 0.4f;  // takip ederken yolun tazelenme aralığı (sn)
    bool        autoMove = true;
    std::string followTarget;           // boş değilse bu adlı/gruptaki nesneyi izler
    // Yerel kaçınma (C1.9): öteki ajanlara çarpmadan, onları yol üstünde
    // dolanarak yürür (örneklemeli RVO). Yerçekimli karakterde yok sayılır.
    bool        avoidance = false;
    float       radius = 12.f;          // kaçınmada ajanın gövde yarıçapı (px)

    // ── Durum (serileştirilmez) ─────────────────────────────────────────
    glm::vec2   target = { 0.f, 0.f };
    bool        active = false;
    bool        finished = false;
    bool        pathDirty = false;
    std::vector<glm::vec2> path;
    size_t      index = 0;
    float       timer = 0.f;
    glm::vec2   nextPoint = { 0.f, 0.f };   // autoMove kapalıyken script buraya yürür
    glm::vec2   velocity = { 0.f, 0.f };    // son karedeki hız (px/sn; komşuların kaçınması için)

    void navigateTo(const glm::vec2& point) {
        target = point;
        active = true;
        finished = false;
        pathDirty = true;
    }
    // Explicit cancellation also ends automatic following. Keep finished false:
    // obstacle changes retry unreachable finished paths, not cancelled ones.
    void stop() {
        active = false;
        finished = false;
        pathDirty = false;
        path.clear();
        index = 0;
        timer = 0.f;
        velocity = { 0.f, 0.f };
        followTarget.clear();
    }
};

// ─── Taşınabilir engel (Godot NavigationObstacle2D) ─────────────────────
//  Yol bulma ızgarasında bulunduğu hücreleri kapatır (ajan yarıçapı kadar
//  şişirilmiş). Hareket edince yalnız eski ve yeni hücreleri yenilenir;
//  yolu kesilen ajan yeniden yol arar. Fizik gerektirmez: itilen sandık,
//  açılıp kapanan kapı, yürüyen bir kalabalık. radius > 0 ise daire.
struct NavigationObstacleComponent {
    glm::vec2 size = { 32.f, 32.f };    // dikdörtgen (px; nesnenin ölçeğiyle)
    float     radius = 0.f;             // > 0: daire
    bool      enabled = true;

    // ── Durum (serileştirilmez) ─────────────────────────────────────────
    std::vector<glm::ivec2> cells;      // şu an kapattığı hücreler
    std::uint64_t gridSerial = 0;       // hücrelerin işlendiği ızgara
    glm::vec4     appliedShape{ 0.f };  // son işlenen merkez + yarım boyut (değişmediyse atlanır)
};
