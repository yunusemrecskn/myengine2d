#pragma once
#include "Core/Export.h"
#include <SDL2/SDL.h>
#include <glm/glm.hpp>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Input — Klavye, fare, oyun kolu ve İSİMLİ EYLEMLER
//
//  İki seviye vardır:
//
//   1) Ham girdi — hızlı prototip ve editör için:
//        Input::isKeyHeld(SDLK_w)
//
//   2) İsimli eylem (ÖNERİLEN) — oyun kodu tuşlara değil ANLAMA bağlanır;
//      klavye/fare/gamepad farkı ve tuş değiştirme kendiliğinden gelir:
//        if (Input::action("jump").pressed()) zipla();
//        float yon = Input::axis("move_left", "move_right");   // -1 .. +1
//        glm::vec2 hareket = Input::vector();                  // WASD/ok/çubuk
//
//      Bağlamalar Platform/InputMap.h içinde tanımlanır ve JSON'a kaydedilebilir.
// ══════════════════════════════════════════════════════════════════════════════
class MYENGINE_API Input {
public:
    // Her frame başında çağrılır
    static void beginFrame();

    // SDL event'ini işle (Application::processEvents çağırır)
    static void processEvent(const SDL_Event& e);

    // Motor kapanırken açık oyun kollarını serbest bırakır.
    static void shutdown();

    // ── Klavye ──────────────────────────────────────────────────────────
    static bool isKeyHeld(SDL_Keycode key);
    static bool isKeyPressed(SDL_Keycode key);   // Bu frame basıldı
    static bool isKeyReleased(SDL_Keycode key);  // Bu frame bırakıldı
    // Bu karede basılan herhangi bir tuş (tuş atama ekranı için). Yoksa SDLK_UNKNOWN.
    static SDL_Keycode anyKeyPressed();
    // Bu karede basılan herhangi bir oyun kolu düğmesi. Yoksa -1.
    static int         anyPadButtonPressed();

    // ── Mouse ────────────────────────────────────────────────────────────
    static bool isMouseButtonHeld(int button);   // SDL_BUTTON_LEFT vs.
    static bool isMouseButtonPressed(int button);
    static bool isMouseButtonReleased(int button);

    static glm::vec2 getMousePosition();
    static glm::vec2 getMouseDelta();   // Bu frame'deki hareket
    static float     getMouseScrollY(); // Tekerlek

    // ── Mouse modu ────────────────────────────────────────────────────────
    static void captureMouse(bool capture); // FPS kamerası için

    // ── Oyun görüntüsü ───────────────────────────────────────────────────
    // Oyunun çizildiği alan (pencere noktası, sol üst köken). Varsayılan
    // pencerenin tamamıdır (Application her kare bildirir); editör Oynat'ta
    // görüntü panelini verir, durunca clearGameView ile bırakır.
    static void setWindowSize(const glm::vec2& size);
    static void setGameView(const glm::vec2& topLeft, const glm::vec2& size);
    static void clearGameView();
    // Farenin oyun görüntüsündeki yeri: 0..1, sol ALT köken (dışarıdaysa
    // aralığın dışında). Arayüz ve dünya tıklamaları buradan hesaplanır.
    static glm::vec2 getGameMouse();
    static bool      isMouseInGameView();
    // Oyun görüntüsünün boyutu (pencere noktası): dünya dönüşümleri için.
    static glm::vec2 getGameViewSize();

    // ── Oyun kolu (gamepad) ──────────────────────────────────────────────
    static bool  isPadConnected();
    static int   padCount();
    static bool  isPadButtonHeld(int button);      // SDL_CONTROLLER_BUTTON_*
    static bool  isPadButtonPressed(int button);
    static bool  isPadButtonReleased(int button);
    // Ham eksen değeri, -1..1 (ölü bölge uygulanmış).
    static float padAxis(int axis, float deadZone = 0.15f);
    // Titreşim (destekleyen kollarda). güç 0..1, süre saniye.
    static void  padRumble(float strength, float seconds);

    // ── İsimli eylemler ──────────────────────────────────────────────────
    static bool  isActionHeld(const std::string& action);
    static bool  isActionPressed(const std::string& action);
    static bool  isActionReleased(const std::string& action);
    // Analog güç: dijital bağlamada 0/1, çubuk/tetikte 0..1.
    static float actionStrength(const std::string& action);

    // Zincirlenebilir okunur sarmalayıcı: Input::action("jump").pressed()
    class ActionRef {
    public:
        explicit ActionRef(std::string name) : m_name(std::move(name)) {}
        bool  held()     const { return isActionHeld(m_name); }
        bool  pressed()  const { return isActionPressed(m_name); }
        bool  released() const { return isActionReleased(m_name); }
        float strength() const { return actionStrength(m_name); }
        explicit operator bool() const { return held(); }
    private:
        std::string m_name;
    };
    static ActionRef action(const std::string& name) { return ActionRef(name); }

    // İki eylemden tek eksen: (+pozitif) - (-negatif), sonuç -1..1.
    static float axis(const std::string& negative, const std::string& positive);

    // Dört eylemden yön vektörü. Varsayılanlar move_* eylemleridir.
    // normalize=true ise çapraz hareket hızlı olmaz (uzunluk <= 1).
    static glm::vec2 vector(const std::string& left  = "move_left",
                            const std::string& right = "move_right",
                            const std::string& down  = "move_down",
                            const std::string& up    = "move_up",
                            bool normalize = true);

private:
    static float rawActionStrength(const std::string& action);
    static bool  anyBindingPressed(const std::string& action);
    static bool  anyBindingReleased(const std::string& action);
    static void  openPad(int joystickIndex);
    static void  closePad(SDL_JoystickID instanceId);

    static std::unordered_map<SDL_Keycode, bool> s_currentKeys;
    static std::unordered_set<SDL_Keycode> s_pressedKeys;
    static std::unordered_set<SDL_Keycode> s_releasedKeys;

    static std::unordered_map<int, bool> s_currentMouseBtns;
    static std::unordered_set<int> s_pressedMouseBtns;
    static std::unordered_set<int> s_releasedMouseBtns;

    static std::unordered_map<int, bool> s_currentPadBtns;
    static std::unordered_set<int> s_pressedPadBtns;
    static std::unordered_set<int> s_releasedPadBtns;
    static std::vector<SDL_GameController*> s_pads;

    // Eylemin ÖNCEKİ kare durumu — kenar tespiti bağlama türünden bağımsız
    // çalışsın diye (analog çubuk da "bu kare basıldı" üretebilir).
    static std::unordered_map<std::string, bool> s_actionPrev;

    static glm::vec2 s_mousePos;
    static glm::vec2 s_mouseDelta;
    static float     s_scrollY;
    static glm::vec2 s_windowSize;
    static glm::vec2 s_gameViewMin;
    static glm::vec2 s_gameViewSize;
    static bool      s_gameViewSet;
};
