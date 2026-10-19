#pragma once
#include "Core/Export.h"
#include <SDL2/SDL.h>
#include <glm/glm.hpp>
#include <cstdint>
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
class SessionScope;
namespace InputMap { struct Binding; }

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

    // ── Yazı girişi (C1.8b; arayüzün metin kutusu kullanır) ──────────────
    // Basılan ya da basılı tutulup tekrarlanan tuş (silme, ok tuşları).
    static bool isKeyTyped(SDL_Keycode key);
    // Bu karede yazılan metin (UTF-8; klavye düzeni ve IME onayı dahil).
    static const std::string& textEntered();
    // IME'nin henüz onaylanmamış yazısı (Çince/Japonca giriş penceresi) ve imleci.
    static const std::string& textComposition();
    // Yazı girişini açar/kapatır; rect: IME penceresinin konacağı imleç kutusu
    // (pencere noktası, sol üst köken).
    static void setTextInput(bool active, const glm::vec4& rect = glm::vec4(0.f));
    // Klavye arayüzde (metin kutusuna yazılıyor): tuş bağlamalı eylemler basılı
    // sayılmaz. Bırakılınca hâlâ basılı olan tuşlar, bırakılana kadar sayılmaz
    // (Enter ile gönderip zıplamasın).
    static void setKeyboardCaptured(bool captured);
    static bool isKeyboardCaptured();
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

    // Oyun oturumu (Runtime/GameSession): fare serbest ve eylem kenar durumu
    // boş başlar; oturum bitince önceki fare modu ve eylem durumu geri gelir.
    static SessionScope beginSession();

    // ── Oyun görüntüsü ───────────────────────────────────────────────────
    // Oyunun çizildiği alan (pencere noktası, sol üst köken). Varsayılan
    // pencerenin tamamıdır (Application her kare bildirir); editör Oynat'ta
    // görüntü panelini verir, durunca clearGameView ile bırakır.
    static void setWindowSize(const glm::vec2& size);
    static void setGameView(const glm::vec2& topLeft, const glm::vec2& size);
    // Ekran ölçeklemeyle (C1.6): fare yine dikdörtgene göre çevrilir, ama
    // kameranın gördüğü boyut oyunun mantıksal çözünürlüğüdür (logicalSize).
    static void setGameView(const glm::vec2& topLeft, const glm::vec2& size, const glm::vec2& logicalSize);
    // Pencerenin tamamına çizen oyun (editörsüz) ölçeklenince: fare dikdörtgeni
    // ve mantıksal boyut; size 0 ise ölçekleme yok (pencerenin tamamı).
    static void setWindowGameView(const glm::vec2& topLeft, const glm::vec2& size, const glm::vec2& logicalSize);
    static void clearGameView();
    // Farenin oyun görüntüsündeki yeri: 0..1, sol ALT köken (dışarıdaysa
    // aralığın dışında). Arayüz ve dünya tıklamaları buradan hesaplanır.
    static glm::vec2 getGameMouse();
    static bool      isMouseInGameView();
    // Oyunun mantıksal boyutu (kamera 1× yakınlıkta bu kadar dünya görür):
    // ölçekleme yoksa oyun görüntüsünün boyutu (pencere noktası).
    static glm::vec2 getGameViewSize();
    // Farenin çevrildiği oyun dikdörtgeni (pencere noktası): x, y (sol üst), genişlik, yükseklik.
    static glm::vec4 getGameViewRect();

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

    // ── Dokunmatik ekran (C1.11) ─────────────────────────────────────────
    //  Ekrana değen parmaklar (bu karede kalkanlar dahil, kalkınca bir kare
    //  daha listede durur). Dokunmatik yüzey (trackpad) parmak sayılmaz. İlk
    //  parmak ayrıca fare olarak da gelir: arayüz düğmeleri dokunmayla çalışır.
    struct Touch {
        std::int64_t id = 0;
        glm::vec2    position{ 0.f };   // pencere noktası (sol üst köken)
        glm::vec2    delta{ 0.f };      // bu karedeki hareket
        bool         pressed = false;   // bu karede değdi
        bool         released = false;  // bu karede kalktı
    };
    static int       touchCount();
    static Touch     touch(int index);
    // Parmağın oyun görünümündeki yeri, getGameMouse gibi (0..1, y yukarı).
    static glm::vec2 getGameTouch(int index);

    // ── Oyun içi tuş atama (C1.11) ───────────────────────────────────────
    // Bu karede basılan ilk tuş, kol düğmesi ya da ekseni (yarıdan fazla
    // itilen) bağlama olarak verir; includeMouse ise fare düğmeleri de.
    // Tuş ayarı ekranında "bir tuşa bas" beklemesi için (InputMap::rebind).
    static bool pressedBinding(InputMap::Binding& out, bool includeMouse = false);

    // ── Ekran düğmeleri ──────────────────────────────────────────────────
    // Bir eylemi bağlamalardan bağımsız "basılı" yapar (0..1). Eylem kenarları
    // (pressed/released) bunu da görür. Arayüz düğmesinin "Girdi eylemi"
    // alanı (dokunmatik kontroller) bunu her kare yazar.
    static void  setVirtualAction(const std::string& action, float strength);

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
    static bool  keyCountsForActions(SDL_Keycode key);   // klavye arayüzde değil, tuş bastırılmış değil
    static bool  anyBindingPressed(const std::string& action);
    static bool  anyBindingReleased(const std::string& action);
    static void  openPad(int joystickIndex);
    static void  closePad(SDL_JoystickID instanceId);
    // Girdi durumu Input.cpp'de dosyaya özeldir (B9a).
};
