#pragma once
// Yol ve yol takipçisi bileşenleri (C1.10c). Toplayıcı: Scene/Components/Components.h
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <vector>

// ─── Yol (Godot Path2D) ──────────────────────────────────────────────────
//  Yerel uzayda noktalardan geçen bir yol: hareketli platform, devriye rotası,
//  kayan kamera. smooth açıkken noktalardan geçen yumuşak bir eğri (Catmull-Rom),
//  kapalıyken düz çizgiler. Yol Takipçisi çocuklar (ya da yolu adıyla seçenler)
//  bu yol boyunca ilerler. Editörde sahnede çizilir ve noktaları sürüklenir.
//
//  Bezier tutamaçları (C3.3): handles doluysa (nokta başına giriş xy + çıkış zw,
//  noktaya göre) yol kübik Bezier eğrisidir ve smooth'a bakılmaz; tutamaçları
//  sıfır olan nokta köşedir. Boşsa yukarıdaki davranış.
struct Path2DComponent {
    std::vector<glm::vec2> points = { { -128.f, 0.f }, { 0.f, 64.f }, { 128.f, 0.f } };
    bool closed = false;     // son nokta ilkine bağlanır (tur atan rota)
    bool smooth = false;     // noktalardan geçen yumuşak eğri
    std::vector<glm::vec4> handles;   // boş ya da points kadar: (giriş.x, giriş.y, çıkış.x, çıkış.y)

    bool hasHandles() const { return !handles.empty() && handles.size() == points.size(); }

    // ── Durum (serileştirilmez): yolun kısa doğrulara bölünmüş hali ─────
    std::vector<glm::vec2> baked;      // yerel uzay
    std::vector<float>     distances;  // her baked noktaya kadarki yol uzunluğu
    std::uint64_t          bakedKey = 0;
};

// ─── Yol takipçisi (Godot PathFollow2D) ──────────────────────────────────
//  Yol nesnesinin çocuğuysa onun yolunda (yerel uzay), path alanı bir nesnenin
//  adıysa o yolda (dünya uzayı) ilerler. speed > 0 iken kendisi yürür; 0 iken
//  script progress'i yazar. Kinematik gövdeli bir platform yolu izlerken
//  üstündekini taşır (fizikten önce çalışır). Stop modunda sona varınca
//  finished olur; script progress'i ve finished'i sıfırlayarak yeniden başlatır.
struct PathFollow2DComponent {
    enum class EndMode : std::uint8_t { Loop, PingPong, Stop };
    float       progress = 0.f;        // yolun başından uzaklık (px)
    float       speed = 0.f;           // px/sn; 0 = script yürütür
    EndMode     endMode = EndMode::Loop;
    bool        rotate = false;        // gidiş yönüne döner
    glm::vec2   offset = { 0.f, 0.f }; // x: yol boyunca, y: yola dik (sol) kayma (px)
    std::string path;                  // boşsa ebeveynin yolu

    // ── Durum (serileştirilmez) ─────────────────────────────────────────
    float direction = 1.f;   // gidip gelmede yön
    bool  finished = false;  // Stop: sona vardı
    float length = 0.f;      // izlenen yolun uzunluğu (son karede)
    entt::entity runtimePath = entt::null;   // path adının son çözümü
};
