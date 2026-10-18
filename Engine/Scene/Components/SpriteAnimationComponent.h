#pragma once
// Sprite sayfası animasyonu bileşenleri. Toplayıcı: Scene/Components/Components.h
#include <glm/glm.hpp>
#include <string>
#include <vector>
#include <cstdint>

// ─── SpriteAnimation: Spritesheet animasyonu ─────────────────────────────
struct SpriteAnimationComponent {
    int   frameCount = 1;
    int   currentFrame = 0;
    float fps = 12.f;
    float timer = 0.f;
    bool  loop = true;
    bool  playing = true;

    // Spritesheet boyutları (kaç sütun, kaç satır)
    int columns = 1;
    int rows = 1;

    // Karenin sayfadaki UV dikdörtgeni. Kareler soldan sağa, satırlar görselin
    // ÜSTÜNDEN sayılır (kare 0 = sol üst). Dokular dikey çevrilerek yüklendiği
    // için v ekseni alttan başlar; satır burada çevrilir (tilemap ile aynı kural).
    void frameUV(int frame, glm::vec2& uvOffset, glm::vec2& uvSize) const {
        const int cols = columns < 1 ? 1 : columns;
        const int rws  = rows < 1 ? 1 : rows;
        const int col = frame % cols;
        const int row = (frame / cols) % rws;
        uvOffset = { col / static_cast<float>(cols), (rws - 1 - row) / static_cast<float>(rws) };
        uvSize   = { 1.f / cols, 1.f / rws };
    }
};
