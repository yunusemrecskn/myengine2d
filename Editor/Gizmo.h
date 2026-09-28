#pragma once
#include <glm/glm.hpp>

struct TransformComponent;

// ══════════════════════════════════════════════════════════════════════════════
//  Gizmo — Viewport transform tutamaçları (Unity/Godot tarzı)
//
//  Üç mod (kısayollar EditorApp'te: Q=Yok, W=Taşı, E=Döndür, R=Ölçek):
//    • MOVE   — kırmızı X oku, yeşil Y oku, turuncu merkez (serbest taşıma)
//    • ROTATE — halka; sürükleyince Z ekseni etrafında döndürür
//    • SCALE  — eksen uçlarında kareler (tek eksen), merkez kare (uniform)
//
//  Tutamaç boyutları 1/zoom ile ölçeklenir → ekranda HEP aynı boyutta
//  görünürler (profesyonel editör hissiyatının küçük ama kritik detayı).
//
//  Snap: ctx.snap açıkken taşıma snapMove katlarına, döndürme snapAngle
//  katlarına yuvarlanır (EditorApp, Ctrl basılıyken geçici snap da verir).
//
//  Çizim DebugDraw primitifleriyle overlay pass'inde yapılır — yeni shader yok.
// ══════════════════════════════════════════════════════════════════════════════
class Gizmo {
public:
    enum class Mode { None, Move, Rotate, Scale };

    struct Ctx {
        glm::vec2 mouseWorld{ 0.f, 0.f };
        bool  mouseDown     = false;   // LMB şu an basılı
        bool  mouseClicked  = false;   // LMB bu frame basıldı
        float zoom          = 1.f;
        bool  snap          = false;
        float snapMove      = 16.f;    // px
        float snapAngle     = 15.f;    // derece
    };

    Mode mode = Mode::Move;

    // Girdi işler + transform'u günceller.
    // true → gizmo fareyi kullanıyor; viewport'un kendi seç/sürükle
    // davranışı bu frame BASTIRILMALI.
    bool update(TransformComponent& t, const glm::vec2& halfSize, const Ctx& c);

    // Tutamaçları çizer (Renderer2D::beginScene ↔ endScene ARASINDA çağır).
    void draw(const TransformComponent& t, const glm::vec2& halfSize,
              float zoom) const;

    bool isDragging()   const { return m_active != Part::None; }
    bool finishedDrag() const { return m_finished; }   // bu frame bırakıldı → history push

private:
    enum class Part {
        None, Center, AxisX, AxisY,
        ScaleX, ScaleY, ScaleUniform, RotateRing
    };

    Part hitTest(const TransformComponent& t, const glm::vec2& mw,
                 float zoom) const;

    Part m_hot    = Part::None;   // imleç üstünde (vurgu için)
    Part m_active = Part::None;   // sürüklenen
    bool m_finished = false;

    glm::vec2 m_startMouse{ 0.f, 0.f };
    glm::vec2 m_startPos{ 0.f, 0.f };
    glm::vec3 m_startScale{ 1.f, 1.f, 1.f };
    float m_startRot   = 0.f;
    float m_startDist  = 1.f;
    float m_startAngle = 0.f;
};
