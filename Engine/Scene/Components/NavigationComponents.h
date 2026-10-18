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

    // ── Durum (serileştirilmez) ─────────────────────────────────────────
    glm::vec2   target = { 0.f, 0.f };
    bool        active = false;
    bool        finished = false;
    bool        pathDirty = false;
    std::vector<glm::vec2> path;
    size_t      index = 0;
    float       timer = 0.f;
    glm::vec2   nextPoint = { 0.f, 0.f };   // autoMove kapalıyken script buraya yürür

    void navigateTo(const glm::vec2& point) {
        target = point;
        active = true;
        finished = false;
        pathDirty = true;
    }
    void stop() { active = false; path.clear(); }
};
