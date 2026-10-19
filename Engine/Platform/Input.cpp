#include "Platform/Input.h"
#include "Core/SessionScope.h"
#include <memory>
#include "Platform/InputMap.h"
#include "Core/Log.h"

#include <algorithm>
#include <cmath>

// ─── Statik üye tanımları ──────────────────────────────────────────────────
static std::unordered_map<SDL_Keycode, bool> s_currentKeys;
static std::unordered_set<SDL_Keycode>       s_pressedKeys;
static std::unordered_set<SDL_Keycode>       s_releasedKeys;
static std::unordered_set<SDL_Keycode>       s_typedKeys;        // basılan + tekrarlanan
static std::unordered_set<SDL_Keycode>       s_suppressedKeys;   // klavye bırakılınca basılı kalanlar
static std::string                           s_textEntered;
static std::string                           s_composition;
static bool                                  s_keyboardCaptured = false;
static std::unordered_map<int, bool>         s_currentMouseBtns;
static std::unordered_set<int>               s_pressedMouseBtns;
static std::unordered_set<int>               s_releasedMouseBtns;
static std::unordered_map<int, bool>         s_currentPadBtns;
static std::unordered_set<int>               s_pressedPadBtns;
static std::unordered_set<int>               s_releasedPadBtns;
static std::vector<SDL_GameController*>      s_pads;
// Eylemin ÖNCEKİ kare durumu — kenar tespiti bağlama türünden bağımsız
// çalışsın diye (analog çubuk da "bu kare basıldı" üretebilir).
static std::unordered_map<std::string, bool> s_actionPrev;
static std::unordered_map<std::string, float> s_virtualActions;   // ekran düğmeleri
static std::vector<Input::Touch>             s_touches;
static float s_padAxisPrev[SDL_CONTROLLER_AXIS_MAX] = {};         // tuş atama: eksen kenarı
static glm::vec2 s_mousePos   = {0.f, 0.f};
static glm::vec2 s_mouseDelta = {0.f, 0.f};
static float     s_scrollY    = 0.f;
static glm::vec2 s_windowSize   = {0.f, 0.f};
static glm::vec2 s_gameViewMin  = {0.f, 0.f};
static glm::vec2 s_gameViewSize = {0.f, 0.f};
static glm::vec2 s_gameLogical  = {0.f, 0.f};   // 0 = görüntünün kendi boyutu
static bool      s_gameViewSet  = false;
// Editörsüz oyunun ölçekli penceresi (setWindowGameView); editörün paneli önceliklidir.
static glm::vec2 s_windowViewMin  = {0.f, 0.f};
static glm::vec2 s_windowViewSize = {0.f, 0.f};
static glm::vec2 s_windowLogical  = {0.f, 0.f};

// Dokunmatik yüzey (trackpad) mi? Yalnız bilinen cihazlara sorulur: SDL
// bilinmeyen kimlikte video cihazını sıfırlamaya kalkar (video kapalıyken çöker).
static bool indirectTouch(SDL_TouchID id) {
    if (!SDL_WasInit(SDL_INIT_VIDEO)) return false;
    for (int i = 0; i < SDL_GetNumTouchDevices(); ++i) {
        if (SDL_GetTouchDevice(i) != id) continue;
        const SDL_TouchDeviceType type = SDL_GetTouchDeviceType(id);
        return type == SDL_TOUCH_DEVICE_INDIRECT_ABSOLUTE || type == SDL_TOUCH_DEVICE_INDIRECT_RELATIVE;
    }
    return false;
}

// Kenar olaylarını ayrı kümelerde tutmak, aynı kare içinde basılıp bırakılan
// bir tuşun hem pressed hem released olarak doğru raporlanmasını sağlar.
void Input::beginFrame() {
    // Eylemlerin ÖNCEKİ kare durumunu, olaylar işlenmeden ÖNCE anlık
    // durumdan al. Analog çubuk gibi olay üretmeyen kaynaklar için kenar
    // tespiti yalnız böyle mümkün.
    for (const std::string& name : InputMap::actionNames())
        s_actionPrev[name] = rawActionStrength(name) > 0.f;

    s_pressedKeys.clear();
    s_releasedKeys.clear();
    s_typedKeys.clear();
    s_textEntered.clear();
    s_pressedMouseBtns.clear();
    s_releasedMouseBtns.clear();
    s_pressedPadBtns.clear();
    s_releasedPadBtns.clear();
    s_mouseDelta     = {0.f, 0.f};
    s_scrollY        = 0.f;
    // Kalkan parmaklar bir kare görünür kaldı; artık listeden çıkar.
    s_touches.erase(std::remove_if(s_touches.begin(), s_touches.end(),
                                   [](const Touch& t) { return t.released; }),
                    s_touches.end());
    for (Touch& t : s_touches) {
        t.pressed = false;
        t.delta = { 0.f, 0.f };
    }
    for (int axis = 0; axis < SDL_CONTROLLER_AXIS_MAX; ++axis) s_padAxisPrev[axis] = padAxis(axis, 0.f);
}

// ─── Oyun kolu bağlantı yönetimi ───────────────────────────────────────────
void Input::openPad(int joystickIndex) {
    if (!SDL_IsGameController(joystickIndex)) return;
    SDL_GameController* pad = SDL_GameControllerOpen(joystickIndex);
    if (!pad) {
        LOG_WARN("Oyun kolu açılamadı: " << SDL_GetError());
        return;
    }
    s_pads.push_back(pad);
    const char* name = SDL_GameControllerName(pad);
    LOG_INFO("Oyun kolu bağlandı: " << (name ? name : "?"));
}

void Input::closePad(SDL_JoystickID instanceId) {
    for (auto it = s_pads.begin(); it != s_pads.end(); ++it) {
        SDL_Joystick* js = SDL_GameControllerGetJoystick(*it);
        if (js && SDL_JoystickInstanceID(js) == instanceId) {
            SDL_GameControllerClose(*it);
            s_pads.erase(it);
            LOG_INFO("Oyun kolu ayrıldı.");
            // Kol çekilirken basılı kalan tuşlar takılı kalmasın.
            for (auto& [button, held] : s_currentPadBtns)
                if (held) s_releasedPadBtns.insert(button);
            s_currentPadBtns.clear();
            return;
        }
    }
}

void Input::shutdown() {
    for (SDL_GameController* pad : s_pads) SDL_GameControllerClose(pad);
    s_pads.clear();
    s_currentPadBtns.clear();
    s_actionPrev.clear();
    s_virtualActions.clear();
    s_touches.clear();
}

// ─── SDL event işle ────────────────────────────────────────────────────────
void Input::processEvent(const SDL_Event& e) {
    switch (e.type) {
    case SDL_KEYDOWN: {
        const bool wasHeld = isKeyHeld(e.key.keysym.sym);
        s_currentKeys[e.key.keysym.sym] = true;
        if (!wasHeld && e.key.repeat == 0) s_pressedKeys.insert(e.key.keysym.sym);
        s_typedKeys.insert(e.key.keysym.sym);
        break;
    }
    case SDL_KEYUP:
        if (isKeyHeld(e.key.keysym.sym)) s_releasedKeys.insert(e.key.keysym.sym);
        s_currentKeys[e.key.keysym.sym] = false;
        s_suppressedKeys.erase(e.key.keysym.sym);
        break;

    case SDL_TEXTINPUT:
        s_textEntered += e.text.text;
        s_composition.clear();
        break;
    case SDL_TEXTEDITING:
        s_composition = e.edit.text;
        break;

    case SDL_MOUSEBUTTONDOWN: {
        const bool wasHeld = isMouseButtonHeld(e.button.button);
        s_currentMouseBtns[e.button.button] = true;
        if (!wasHeld) s_pressedMouseBtns.insert(e.button.button);
        break;
    }
    case SDL_MOUSEBUTTONUP:
        if (isMouseButtonHeld(e.button.button))
            s_releasedMouseBtns.insert(e.button.button);
        s_currentMouseBtns[e.button.button] = false;
        break;

    case SDL_MOUSEMOTION:
        s_mousePos   = { (float)e.motion.x, (float)e.motion.y };
        s_mouseDelta += glm::vec2{ (float)e.motion.xrel, (float)e.motion.yrel };
        break;

    case SDL_MOUSEWHEEL: {
        const float direction = e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.f : 1.f;
        s_scrollY += direction * (float)e.wheel.y;
        break;
    }

    // ── Oyun kolu ────────────────────────────────────────────────────────
    case SDL_CONTROLLERDEVICEADDED:
        openPad(e.cdevice.which);
        break;
    case SDL_CONTROLLERDEVICEREMOVED:
        closePad(e.cdevice.which);
        break;
    case SDL_CONTROLLERBUTTONDOWN: {
        const int button = e.cbutton.button;
        if (!isPadButtonHeld(button)) s_pressedPadBtns.insert(button);
        s_currentPadBtns[button] = true;
        break;
    }
    case SDL_CONTROLLERBUTTONUP: {
        const int button = e.cbutton.button;
        if (isPadButtonHeld(button)) s_releasedPadBtns.insert(button);
        s_currentPadBtns[button] = false;
        break;
    }

    // ── Dokunmatik ekran ─────────────────────────────────────────────────
    // Koordinatlar pencereye göre 0..1. Dokunmatik yüzeyler (trackpad) parmak
    // sayılmaz: konumları pencerenin değil yüzeyin üstündedir.
    case SDL_FINGERDOWN:
    case SDL_FINGERMOTION:
    case SDL_FINGERUP: {
        if (indirectTouch(e.tfinger.touchId)) break;
        const glm::vec2 scale = s_windowSize.x > 0.f && s_windowSize.y > 0.f ? s_windowSize : glm::vec2(1.f);
        const glm::vec2 at{ e.tfinger.x * scale.x, e.tfinger.y * scale.y };
        auto it = std::find_if(s_touches.begin(), s_touches.end(),
                               [&](const Touch& t) { return t.id == e.tfinger.fingerId && !t.released; });
        if (e.type == SDL_FINGERDOWN) {
            if (it == s_touches.end()) {
                Touch t;
                t.id = e.tfinger.fingerId;
                t.position = at;
                t.pressed = true;
                s_touches.push_back(t);
            }
        } else if (it != s_touches.end()) {
            it->delta += at - it->position;
            it->position = at;
            if (e.type == SDL_FINGERUP) it->released = true;
        }
        break;
    }

    case SDL_WINDOWEVENT:
        if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
            for (const auto& [key, held] : s_currentKeys)
                if (held) s_releasedKeys.insert(key);
            for (const auto& [button, held] : s_currentMouseBtns)
                if (held) s_releasedMouseBtns.insert(button);
            for (const auto& [button, held] : s_currentPadBtns)
                if (held) s_releasedPadBtns.insert(button);
            s_currentKeys.clear();
            s_currentMouseBtns.clear();
            s_currentPadBtns.clear();
            for (Touch& t : s_touches) t.released = true;
            SDL_SetRelativeMouseMode(SDL_FALSE);
        }
        break;

    default: break;
    }
}

// ─── Klavye sorguları ───────────────────────────────────────────────────────
bool Input::isKeyHeld(SDL_Keycode key) {
    auto it = s_currentKeys.find(key);
    return it != s_currentKeys.end() && it->second;
}

bool Input::isKeyPressed(SDL_Keycode key) {
    return s_pressedKeys.count(key) != 0;
}

bool Input::isKeyReleased(SDL_Keycode key) {
    return s_releasedKeys.count(key) != 0;
}

// ─── Mouse sorguları ────────────────────────────────────────────────────────
bool Input::isMouseButtonHeld(int btn) {
    auto it = s_currentMouseBtns.find(btn);
    return it != s_currentMouseBtns.end() && it->second;
}

bool Input::isMouseButtonPressed(int btn) {
    return s_pressedMouseBtns.count(btn) != 0;
}

bool Input::isMouseButtonReleased(int btn) {
    return s_releasedMouseBtns.count(btn) != 0;
}

glm::vec2 Input::getMousePosition() { return s_mousePos;   }

void Input::setWindowSize(const glm::vec2& size) { s_windowSize = size; }

void Input::setGameView(const glm::vec2& topLeft, const glm::vec2& size) {
    setGameView(topLeft, size, size);
}

void Input::setGameView(const glm::vec2& topLeft, const glm::vec2& size, const glm::vec2& logicalSize) {
    s_gameViewMin = topLeft;
    s_gameViewSize = size;
    s_gameLogical = logicalSize;
    s_gameViewSet = size.x > 0.f && size.y > 0.f;
}

void Input::setWindowGameView(const glm::vec2& topLeft, const glm::vec2& size, const glm::vec2& logicalSize) {
    s_windowViewMin = topLeft;
    s_windowViewSize = size;
    s_windowLogical = logicalSize;
}

namespace {
// Farenin çevrildiği dikdörtgen: editörün paneli, yoksa ölçekli pencere, yoksa pencere.
void gameRect(glm::vec2& origin, glm::vec2& size) {
    if (s_gameViewSet) {
        origin = s_gameViewMin;
        size = s_gameViewSize;
    } else if (s_windowViewSize.x > 0.f && s_windowViewSize.y > 0.f) {
        origin = s_windowViewMin;
        size = s_windowViewSize;
    } else {
        origin = { 0.f, 0.f };
        size = s_windowSize;
    }
}
} // namespace

void Input::clearGameView() { s_gameViewSet = false; }

SDL_Keycode Input::anyKeyPressed() {
    return s_pressedKeys.empty() ? SDLK_UNKNOWN : *s_pressedKeys.begin();
}

int Input::anyPadButtonPressed() {
    return s_pressedPadBtns.empty() ? -1 : *s_pressedPadBtns.begin();
}

glm::vec2 Input::getGameViewSize() {
    if (s_gameViewSet)
        return s_gameLogical.x > 0.f && s_gameLogical.y > 0.f ? s_gameLogical : s_gameViewSize;
    if (s_windowViewSize.x > 0.f && s_windowLogical.x > 0.f && s_windowLogical.y > 0.f) return s_windowLogical;
    return s_windowSize;
}

glm::vec4 Input::getGameViewRect() {
    glm::vec2 origin, size;
    gameRect(origin, size);
    return { origin.x, origin.y, size.x, size.y };
}

glm::vec2 Input::getGameMouse() {
    glm::vec2 origin, size;
    gameRect(origin, size);
    if (size.x <= 0.f || size.y <= 0.f) return { -1.f, -1.f };
    const glm::vec2 local = (s_mousePos - origin) / size;
    return { local.x, 1.f - local.y };
}

bool Input::isMouseInGameView() {
    const glm::vec2 m = getGameMouse();
    return m.x >= 0.f && m.y >= 0.f && m.x <= 1.f && m.y <= 1.f;
}
glm::vec2 Input::getMouseDelta()    { return s_mouseDelta;  }
float     Input::getMouseScrollY()  { return s_scrollY;     }

void Input::captureMouse(bool capture) {
    SDL_SetRelativeMouseMode(capture ? SDL_TRUE : SDL_FALSE);
}

SessionScope Input::beginSession() {
    struct Saved {
        std::unordered_map<std::string, bool> actionPrev;
        bool captured;
    };
    auto saved = std::make_shared<Saved>(Saved{ std::move(s_actionPrev),
                                                SDL_GetRelativeMouseMode() == SDL_TRUE });
    s_actionPrev.clear();
    s_virtualActions.clear();
    captureMouse(false);
    s_keyboardCaptured = false;
    s_suppressedKeys.clear();
    return SessionScope([saved] {
        s_actionPrev = std::move(saved->actionPrev);
        s_virtualActions.clear();   // oyunun ekran düğmeleri editörde basılı kalmasın
        captureMouse(saved->captured);
        s_keyboardCaptured = false;
        s_suppressedKeys.clear();
        s_composition.clear();
    });
}

// ─── Oyun kolu sorguları ────────────────────────────────────────────────────
bool Input::isPadConnected() { return !s_pads.empty(); }
int  Input::padCount()       { return static_cast<int>(s_pads.size()); }

bool Input::isPadButtonHeld(int button) {
    auto it = s_currentPadBtns.find(button);
    return it != s_currentPadBtns.end() && it->second;
}
bool Input::isPadButtonPressed(int button)  { return s_pressedPadBtns.count(button) != 0; }
bool Input::isPadButtonReleased(int button) { return s_releasedPadBtns.count(button) != 0; }

float Input::padAxis(int axis, float deadZone) {
    deadZone = std::clamp(deadZone, 0.f, 0.95f);   // 1'e yakın ölü bölge sıfıra bölerdi
    // Birden fazla kol varsa en güçlü sinyali veren kazanır (yerel çok oyunculu
    // için her kolun ayrı okunması gerekir; tek oyunculuda bu davranış doğru).
    float best = 0.f;
    for (SDL_GameController* pad : s_pads) {
        const float raw = SDL_GameControllerGetAxis(
            pad, static_cast<SDL_GameControllerAxis>(axis)) / 32767.f;
        if (std::abs(raw) > std::abs(best)) best = raw;
    }
    if (std::abs(best) < deadZone) return 0.f;
    // Ölü bölgeyi kırptıktan sonra kalan aralığı 0..1'e yeniden ölçekle;
    // aksi halde çubuk ölü bölge sınırında ani sıçrama yapar.
    const float sign = best < 0.f ? -1.f : 1.f;
    const float scaled = (std::abs(best) - deadZone) / (1.f - deadZone);
    return sign * std::min(scaled, 1.f);
}

void Input::padRumble(float strength, float seconds) {
    const Uint16 magnitude =
        static_cast<Uint16>(std::clamp(strength, 0.f, 1.f) * 65535.f);
    const Uint32 ms = static_cast<Uint32>(std::max(seconds, 0.f) * 1000.f);
    for (SDL_GameController* pad : s_pads)
        SDL_GameControllerRumble(pad, magnitude, magnitude, ms);
}

// ─── Yazı girişi ────────────────────────────────────────────────────────────
bool Input::keyCountsForActions(SDL_Keycode key) {
    return !s_keyboardCaptured && s_suppressedKeys.count(key) == 0;
}

bool Input::isKeyTyped(SDL_Keycode key) { return s_typedKeys.count(key) != 0; }
const std::string& Input::textEntered() { return s_textEntered; }
const std::string& Input::textComposition() { return s_composition; }

void Input::setTextInput(bool active, const glm::vec4& rect) {
    if (active) {
        SDL_Rect r{ static_cast<int>(rect.x), static_cast<int>(rect.y), static_cast<int>(rect.z), static_cast<int>(rect.w) };
        SDL_SetTextInputRect(&r);
        if (!SDL_IsTextInputActive()) SDL_StartTextInput();
    } else {
        s_composition.clear();
    }
    // Kapatılmaz: masaüstünde SDL yazı girişini baştan açık tutar (editörün ImGui'si de kullanır).
}

void Input::setKeyboardCaptured(bool captured) {
    if (s_keyboardCaptured && !captured)
        for (const auto& [key, held] : s_currentKeys)
            if (held) s_suppressedKeys.insert(key);
    s_keyboardCaptured = captured;
}

bool Input::isKeyboardCaptured() { return s_keyboardCaptured; }

// ─── İsimli eylemler ────────────────────────────────────────────────────────
// Bir eylemin ANLIK gücü: bağlamalarından en güçlü olanı.
float Input::rawActionStrength(const std::string& action) {
    float best = 0.f;   // ekran düğmesi (bağlaması olmayan eylemde de)
    if (const auto v = s_virtualActions.find(action); v != s_virtualActions.end()) best = v->second;
    const std::vector<InputMap::Binding>* bindings = InputMap::bindingsOf(action);
    if (!bindings) return best;

    for (const InputMap::Binding& b : *bindings) {
        float strength = 0.f;
        switch (b.kind) {
        case InputMap::Binding::Kind::Key:
            strength = keyCountsForActions(static_cast<SDL_Keycode>(b.code)) &&
                       isKeyHeld(static_cast<SDL_Keycode>(b.code)) ? 1.f : 0.f;
            break;
        case InputMap::Binding::Kind::MouseButton:
            strength = isMouseButtonHeld(b.code) ? 1.f : 0.f;
            break;
        case InputMap::Binding::Kind::PadButton:
            strength = isPadButtonHeld(b.code) ? 1.f : 0.f;
            break;
        case InputMap::Binding::Kind::PadAxis: {
            const float value = padAxis(b.code, b.deadZone);
            // Yalnız bağlamanın istediği yön sayılır (sol = -x, sağ = +x).
            const float directed = value * b.axisDirection;
            strength = directed > 0.f ? directed : 0.f;
            break;
        }
        }
        if (strength > best) best = strength;
    }
    return best;
}

// Aynı kare içinde basılıp bırakılan tuşlar önceki-kare karşılaştırmasıyla
// yakalanamaz; olay tabanlı kenarları da ayrıca yokluyoruz.
bool Input::anyBindingPressed(const std::string& action) {
    const std::vector<InputMap::Binding>* bindings = InputMap::bindingsOf(action);
    if (!bindings) return false;
    for (const InputMap::Binding& b : *bindings) {
        switch (b.kind) {
        case InputMap::Binding::Kind::Key:
            if (keyCountsForActions(static_cast<SDL_Keycode>(b.code)) &&
                isKeyPressed(static_cast<SDL_Keycode>(b.code))) return true;
            break;
        case InputMap::Binding::Kind::MouseButton:
            if (isMouseButtonPressed(b.code)) return true;
            break;
        case InputMap::Binding::Kind::PadButton:
            if (isPadButtonPressed(b.code)) return true;
            break;
        case InputMap::Binding::Kind::PadAxis:
            break;   // eksenler olay üretmez; önceki-kare karşılaştırması kapsar
        }
    }
    return false;
}

bool Input::anyBindingReleased(const std::string& action) {
    const std::vector<InputMap::Binding>* bindings = InputMap::bindingsOf(action);
    if (!bindings) return false;
    for (const InputMap::Binding& b : *bindings) {
        switch (b.kind) {
        case InputMap::Binding::Kind::Key:
            if (!s_keyboardCaptured && isKeyReleased(static_cast<SDL_Keycode>(b.code))) return true;
            break;
        case InputMap::Binding::Kind::MouseButton:
            if (isMouseButtonReleased(b.code)) return true;
            break;
        case InputMap::Binding::Kind::PadButton:
            if (isPadButtonReleased(b.code)) return true;
            break;
        case InputMap::Binding::Kind::PadAxis:
            break;
        }
    }
    return false;
}

// ─── Dokunmatik ─────────────────────────────────────────────────────────────
int Input::touchCount() { return static_cast<int>(s_touches.size()); }

Input::Touch Input::touch(int index) {
    if (index < 0 || index >= touchCount()) return {};
    return s_touches[static_cast<std::size_t>(index)];
}

glm::vec2 Input::getGameTouch(int index) {
    if (index < 0 || index >= touchCount()) return { -1.f, -1.f };
    glm::vec2 origin, size;
    gameRect(origin, size);
    if (size.x <= 0.f || size.y <= 0.f) return { -1.f, -1.f };
    const glm::vec2 local = (s_touches[static_cast<std::size_t>(index)].position - origin) / size;
    return { local.x, 1.f - local.y };
}

// ─── Tuş atama ve ekran düğmeleri ───────────────────────────────────────────
bool Input::pressedBinding(InputMap::Binding& out, bool includeMouse) {
    if (const SDL_Keycode key = anyKeyPressed(); key != SDLK_UNKNOWN) {
        out = {};
        out.kind = InputMap::Binding::Kind::Key;
        out.code = static_cast<int>(key);
        return true;
    }
    if (const int button = anyPadButtonPressed(); button >= 0) {
        out = {};
        out.kind = InputMap::Binding::Kind::PadButton;
        out.code = button;
        return true;
    }
    for (int axis = 0; axis < SDL_CONTROLLER_AXIS_MAX; ++axis) {
        const float now = padAxis(axis, 0.f);
        if (std::abs(now) > 0.5f && std::abs(s_padAxisPrev[axis]) <= 0.5f) {
            out = {};
            out.kind = InputMap::Binding::Kind::PadAxis;
            out.code = axis;
            out.axisDirection = now < 0.f ? -1.f : 1.f;
            return true;
        }
    }
    if (includeMouse && !s_pressedMouseBtns.empty()) {
        out = {};
        out.kind = InputMap::Binding::Kind::MouseButton;
        out.code = *s_pressedMouseBtns.begin();
        return true;
    }
    return false;
}

void Input::setVirtualAction(const std::string& action, float strength) {
    strength = std::clamp(strength, 0.f, 1.f);
    if (strength <= 0.f) s_virtualActions.erase(action);
    else s_virtualActions[action] = strength;
}

bool Input::isActionHeld(const std::string& action) {
    return rawActionStrength(action) > 0.f;
}

float Input::actionStrength(const std::string& action) {
    return rawActionStrength(action);
}

bool Input::isActionPressed(const std::string& action) {
    auto it = s_actionPrev.find(action);
    const bool wasHeld = it != s_actionPrev.end() && it->second;
    if (!wasHeld && isActionHeld(action)) return true;
    return anyBindingPressed(action);
}

bool Input::isActionReleased(const std::string& action) {
    auto it = s_actionPrev.find(action);
    const bool wasHeld = it != s_actionPrev.end() && it->second;
    if (wasHeld && !isActionHeld(action)) return true;
    return anyBindingReleased(action);
}

float Input::axis(const std::string& negative, const std::string& positive) {
    return actionStrength(positive) - actionStrength(negative);
}

glm::vec2 Input::vector(const std::string& left, const std::string& right,
                        const std::string& down, const std::string& up,
                        bool normalize) {
    glm::vec2 v{ axis(left, right), axis(down, up) };
    if (!normalize) return v;
    // Çapraz hareket düz hareketten hızlı olmasın; analog çubukta kısmi
    // eğim korunsun diye yalnız uzunluk 1'i aşarsa normalize ediyoruz.
    const float len = glm::length(v);
    return len > 1.f ? v / len : v;
}
