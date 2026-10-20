#pragma once
// Sprite sayfası animasyonu bileşenleri. Toplayıcı: Scene/Components/Components.h
#include <glm/glm.hpp>
#include <algorithm>
#include <string>
#include <vector>
#include <cstdint>

// ─── SpriteClip: sayfada adlı kare dizisi (C0-2) ─────────────────────────
//  Godot'taki SpriteFrames animasyonu: "bekle", "kos", "zipla"... Kareler
//  sayfa indeksidir (0 = sol üst, soldan sağa, satır satır) ve oynatma
//  sırasıyla yazılır; aralık da (2,3,4,5) dağınık kareler de olabilir.
struct SpriteClip {
    std::string      name;
    std::vector<int> frames;
    float fps  = 12.f;
    bool  loop = true;
};

// ─── SpriteAnimation: Spritesheet animasyonu ─────────────────────────────
//  Klipsiz: 0..frameCount-1 kareleri fps/loop ile oynar.
//  Klipli: clip'te adı yazan klip oynar (kendi kareleri, hızı ve döngüsüyle);
//  sahne açılınca clip'teki klip başlar. Script'ten playFrames("kos").
struct SpriteAnimationComponent {
    int   frameCount = 1;
    int   currentFrame = 0;      // gösterilen sayfa karesi
    float fps = 12.f;
    float timer = 0.f;
    bool  loop = true;
    bool  playing = true;

    // Spritesheet boyutları (kaç sütun, kaç satır)
    int columns = 1;
    int rows = 1;
    // Sayfanın kenar boşluğu ve kareler arası aralık (piksel; C3.4): hazır sprite
    // paketlerinde kareler çoğu zaman 1-2 piksel aralıklıdır. Sıfırsa ızgara
    // görselin tamamını eşit böler.
    glm::vec2 margin{ 0.f, 0.f };
    glm::vec2 spacing{ 0.f, 0.f };
    glm::vec2 sheetSize{ 0.f, 0.f };   // çalışma zamanı: dokunun piksel boyu (boşluk/aralık için; kaydedilmez)

    std::vector<SpriteClip> clips;
    std::string clip;            // oynayan (ve başlangıç) klibi; boş: klipsiz
    int clipIndex = 0;           // çalışma zamanı: klipteki sıra (kaydedilmez)
    float speedScale = 1.f;      // çalışma zamanı: hız çarpanı (AnimationTree durumu; kaydedilmez)

    // Karenin sayfadaki UV dikdörtgeni. Kareler soldan sağa, satırlar görselin
    // ÜSTÜNDEN sayılır (kare 0 = sol üst). Dokular dikey çevrilerek yüklendiği
    // için v ekseni alttan başlar; satır burada çevrilir (tilemap ile aynı kural).
    void frameUV(int frame, glm::vec2& uvOffset, glm::vec2& uvSize) const {
        const int cols = columns < 1 ? 1 : columns;
        const int rws  = rows < 1 ? 1 : rows;
        const int col = frame % cols;
        const int row = (frame / cols) % rws;
        if (hasGaps() && sheetSize.x > 0.f && sheetSize.y > 0.f) {
            // Piksel dikdörtgeni: kenar boşluğu + (kare + aralık) adımları.
            const glm::vec2 cell = cellSize(sheetSize);
            const float left = margin.x + col * (cell.x + spacing.x);
            const float top  = margin.y + row * (cell.y + spacing.y);
            uvOffset = { left / sheetSize.x, (sheetSize.y - top - cell.y) / sheetSize.y };
            uvSize   = { cell.x / sheetSize.x, cell.y / sheetSize.y };
            return;
        }
        uvOffset = { col / static_cast<float>(cols), (rws - 1 - row) / static_cast<float>(rws) };
        uvSize   = { 1.f / cols, 1.f / rws };
    }
    bool hasGaps() const { return margin != glm::vec2(0.f) || spacing != glm::vec2(0.f); }
    // Bir karenin piksel boyu (sheet: dokunun piksel boyu).
    glm::vec2 cellSize(const glm::vec2& sheet) const {
        const int cols = columns < 1 ? 1 : columns, rws = rows < 1 ? 1 : rows;
        return { std::max(1.f, (sheet.x - 2.f * margin.x - (cols - 1) * spacing.x) / cols),
                 std::max(1.f, (sheet.y - 2.f * margin.y - (rws - 1) * spacing.y) / rws) };
    }

    const SpriteClip* findClip(const std::string& name) const {
        for (const SpriteClip& c : clips)
            if (c.name == name) return &c;
        return nullptr;
    }
    // Oynayan klip (adı yoksa ya da karesi yoksa nullptr: klipsiz davranış).
    const SpriteClip* activeClip() const {
        if (clip.empty()) return nullptr;
        const SpriteClip* c = findClip(clip);
        return c && !c->frames.empty() ? c : nullptr;
    }

    // Klibi oynatır. Aynı klip oynuyorsa baştan başlatmaz (restart: başlatır);
    // biten döngüsüz klip yeniden başlar. Klip yoksa false.
    bool play(const std::string& name, bool restart = false) {
        const SpriteClip* c = findClip(name);
        if (!c || c->frames.empty()) return false;
        if (clip == name && playing && !restart) return true;
        clip = name;
        clipIndex = 0;
        timer = 0.f;
        playing = true;
        currentFrame = c->frames.front();
        return true;
    }
    // Döngüsüz klip son karesine varıp durdu mu.
    bool finished() const {
        const SpriteClip* c = activeClip();
        return c && !c->loop && !playing && clipIndex >= static_cast<int>(c->frames.size()) - 1;
    }
    // Gösterilecek sayfa karesi (klipte sıradaki kare), sayfanın içinde.
    int displayFrame() const {
        const int sheet = std::max(1, columns) * std::max(1, rows);
        if (const SpriteClip* c = activeClip()) {
            const int i = std::clamp(clipIndex, 0, static_cast<int>(c->frames.size()) - 1);
            return std::clamp(c->frames[static_cast<std::size_t>(i)], 0, sheet - 1);
        }
        return std::clamp(currentFrame, 0, std::max(0, std::min(frameCount, sheet) - 1));
    }
};
