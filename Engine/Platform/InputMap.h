#pragma once
#include <SDL2/SDL.h>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  InputMap — İSİMLİ girdi eylemleri (Godot'un InputMap'i gibi)
//
//  SORUN: oyun kodu `Input::isKeyHeld(SDLK_a) || Input::isKeyHeld(SDLK_LEFT)`
//  gibi sabit tuşlara bağlanırsa; gamepad eklemek, tuş değiştirmek ya da
//  oyuncuya remap sunmak için OYUN KODUNU düzenlemek gerekir.
//
//  ÇÖZÜM: kod EYLEM adına bakar, adın hangi tuşa bağlı olduğu ayrı durur.
//
//      if (Input::action("jump").pressed()) zipla();
//      float yon = Input::axis("move_left", "move_right");   // -1 .. +1
//
//  Bağlamalar çalışma anında değişebilir ve JSON'a kaydedilebilir:
//
//      InputMap::bindKey("jump", SDLK_SPACE);
//      InputMap::bindPadButton("jump", SDL_CONTROLLER_BUTTON_A);
//      InputMap::save("input.json");     // oyuncunun tuş ayarları
//
//  Motor açılışta makul varsayılanları kurar (setupDefaults), böylece yeni
//  bir projede hiçbir şey ayarlamadan yön tuşları + zıplama çalışır.
// ══════════════════════════════════════════════════════════════════════════════
class SessionScope;

namespace InputMap {

// Bir eylemi tetikleyebilecek tek bir kaynak.
struct Binding {
    enum class Kind { Key, MouseButton, PadButton, PadAxis };
    Kind kind = Kind::Key;
    int  code = 0;          // SDL_Keycode / SDL_BUTTON_* / SDL_CONTROLLER_*
    // PadAxis için: eksenin hangi yönü sayılsın (+1 veya -1) ve ölü bölge.
    float axisDirection = 1.f;
    float deadZone = 0.35f;
};

// ── Bağlama kurulumu ─────────────────────────────────────────────────────
void addAction(const std::string& action);          // boş eylem oluşturur
void bindKey(const std::string& action, SDL_Keycode key);
void bindMouseButton(const std::string& action, int button);
void bindPadButton(const std::string& action, int button);   // SDL_CONTROLLER_BUTTON_*
void bindPadAxis(const std::string& action, int axis, float direction,
                 float deadZone = 0.35f);           // SDL_CONTROLLER_AXIS_*

void clearAction(const std::string& action);        // bağlamaları siler
void eraseAction(const std::string& action);        // eylemi tamamen siler
void clearAll();

bool hasAction(const std::string& action);
std::vector<std::string> actionNames();
const std::vector<Binding>* bindingsOf(const std::string& action);

// Bağlamanın insan-okur adı ("Space", "Sol Ok", "Pad A") — tuş ayarı ekranı için.
std::string describe(const Binding& binding);
std::string describeAction(const std::string& action);   // virgülle ayrılmış

// ── Anlık görüntü ────────────────────────────────────────────────────────
// Bütün eylemler ve bağlamaları, sırasıyla. Editör Oynat'ta alır, Durdur'da
// geri koyar: oyunun çalışırken yaptığı InputMap::bind… değişiklikleri
// editöre ve sonraki Oynat'a taşınmaz.
struct Snapshot {
    std::vector<std::pair<std::string, std::vector<Binding>>> actions;
};
Snapshot snapshot();
void restore(const Snapshot& snapshot);
// Oyun oturumu (Runtime/GameSession): oturum güncel bağlamalarla (projenin
// input.json'u) başlar; bitince oturumdan önceki bağlamalar geri gelir.
SessionScope beginSession();

// ── Oyun içi tuş atama (C1.11) ───────────────────────────────────────────
//  Tuş ayarı ekranı: Input::pressedBinding ile oyuncunun bastığı tuşu yakala,
//  rebind ile ata. Oyuncunun değişiklikleri kayıt klasöründe kendiliğinden
//  saklanır (Scene/PlayerInput); resetToDefaults oyunun bağlamalarına döner.
//
//      InputMap::Binding b;
//      if (bekliyor && Input::pressedBinding(b)) { InputMap::rebind("jump", b); bekliyor = false; }
enum class Device { KeyboardMouse, Gamepad };
Device deviceOf(const Binding& binding);
bool   sameBinding(const Binding& a, const Binding& b);   // tür, kod (eksende yön)
std::vector<Binding> bindingsFor(const std::string& action, Device device);
// Eylemin o aygıttaki index. bağlamasını binding yapar (yoksa ekler). Aynı
// bağlama başka eylemlerdeyse oradan kaldırılır (bir tuş iki işi yapmasın);
// kaldırıldığı eylemlerin adları döner.
std::vector<std::string> rebind(const std::string& action, const Binding& binding, int index = 0);
// Varsayılanlar: oyunun açılışındaki bağlamalar (projenin input.json'u +
// setupDefaults). Motor oyun başlarken kurar.
void setDefaults();
void resetToDefaults();
void resetAction(const std::string& action);
bool isDefault(const std::string& action);
// Bağlamalar her değiştiğinde artar (kalıcılık bunu izler).
std::uint64_t revision();
// Varsayılandan farklı eylemler (oyuncunun ayarı): JSON metni (fark yoksa boş) / geri uygula.
std::string overridesToJson();
bool        applyOverrides(const std::string& jsonText);

// ── Varsayılanlar ────────────────────────────────────────────────────────
// ui_left/right/up/down, ui_accept, ui_cancel, move_left/right/up/down,
// jump, fire, pause — klavye + gamepad. Zaten tanımlı eylemleri EZMEZ.
void setupDefaults();

// ── Kalıcılık (oyuncunun tuş ayarları) ───────────────────────────────────
bool save(const std::string& path);
bool load(const std::string& path);

}  // namespace InputMap
