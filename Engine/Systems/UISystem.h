#pragma once
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <string>
#include <vector>

class Scene;
class Font;
struct UIRectComponent;
struct UIScrollComponent;
struct UILineEditComponent;
struct UIDropdownComponent;

// ══════════════════════════════════════════════════════════════════════════════
//  UISystem — arayüz yerleşimi ve etkileşimi (bileşenler: Scene/Components/UIComponents.h)
//
//  Yerleşim : UIRect'lerin dikdörtgenleri ağaç sırasıyla, kapsayıcılar
//             çocuklarını en küçük boyutlarına göre dizer. SceneRenderer her
//             çizimde hedefin boyutuyla çağırır.
//  Etkileşim: fare (Input::getGameMouse: editörün Oynat görüntüsünde de doğru),
//             klavye/gamepad odağı (ui_up/down/left/right, ui_accept eylemleri).
//             Scene::onUpdate script'lerden ÖNCE çağırır; olaylar tarama
//             bittikten sonra sahnenin EventBus'ına yayılır.
// ══════════════════════════════════════════════════════════════════════════════

// Olaylar: scene.events().on<UIButtonPressed>(...) ya da Script::onClick.
struct UIButtonPressed { entt::entity button; };
struct UIValueChanged  { entt::entity control; float value; };   // kaydırıcı
struct UIToggled       { entt::entity control; bool on; };       // onay kutusu, açılır düğme
struct UITextChanged   { entt::entity control; std::string text; };   // metin kutusu: her değişiklikte
struct UITextSubmitted { entt::entity control; std::string text; };   // metin kutusu: Enter
struct UIItemSelected  { entt::entity control; int index; std::string text; };   // açılır liste
struct UITabChanged    { entt::entity control; int index; };                       // sekmeler

namespace UI {

// Referans çözünürlük: UI birimlerinin tasarlandığı ekran boyutu (oyunun
// pencere boyutu). Oyun çalıştırıcısı ve editör projeden kurar.
void      setReferenceSize(const glm::vec2& size);
glm::vec2 referenceSize();
// Hedef piksel boyutu için ölçek (UI birimi → piksel): en-boy korunur.
float     scaleFor(const glm::vec2& targetPx);

// Sahnedeki arayüz durumu (registry bağlamında saklanır).
struct State {
    glm::vec2    rootSize{ 0.f, 0.f };       // UI birimi (hedef / ölçek)
    float        scale = 1.f;                 // UI birimi → hedef pikseli
    entt::entity focused = entt::null;        // klavye/gamepad odağı
    entt::entity hovered = entt::null;        // farenin altındaki etkileşimli nesne
    entt::entity pressedOn = entt::null;      // fare bu kontrolün üstünde basıldı
    bool         pointerOver = false;         // fare fareyi yakalayan bir arayüzün üstünde
    bool         keyboardFocus = false;       // son etkileşim klavye/gamepad: odak çerçevesi görünür
    glm::vec2    lastMouse{ -1.f, -1.f };
    // İpucu: farenin altındaki ipuçlu nesne ve ne zamandan beri orada.
    entt::entity tipFor = entt::null;
    double       tipSince = 0.0;              // saniye (steady_clock)
    bool         tipVisible = false;
    glm::vec2    tipAt{ 0.f, 0.f };           // UI birimi (fare)
    entt::entity scrollDrag = entt::null;     // çubuğu sürüklenen kaydırma kutusu
    entt::entity editing = entt::null;        // yazılan metin kutusu
    entt::entity openDropdown = entt::null;   // açık açılır liste (en üstte çizilir, tıklamayı alır)
    std::vector<std::string> virtualActions;  // ekran düğmelerinin basılı tuttuğu eylemler
    State() = default;
    State(const State&) = delete;
    State& operator=(const State&) = delete;
    // Yazarken sahne kapanırsa klavye oyuna geri verilir.
    ~State();
};
State&       state(entt::registry& reg);
const State* tryState(const entt::registry& reg);

// Bütün UIRect'lerin dikdörtgenleri (UI birimi). scale yazı ölçümü içindir.
void layout(entt::registry& reg, const glm::vec2& rootSize, float scale);

// Fare ve odak; olayları yayar. Yerleşim bir kez yapılmamışsa bir şey yapmaz.
void update(Scene& scene);

// Görünür arayüz nesneleri, ağaç sırasıyla (çizim sırası).
void collectDrawOrder(const entt::registry& reg, std::vector<entt::entity>& out);

// Noktanın (UI birimi) altındaki en üst nesne; mouseFilter Ignore olanlar atlanır.
entt::entity pick(const entt::registry& reg, const glm::vec2& point);
// Düğme, kaydırıcı, onay kutusu (devre dışı değilse).
bool isInteractive(const entt::registry& reg, entt::entity e);
void focus(entt::registry& reg, entt::entity e);   // entt::null: odak yok
bool pointerOverUI(const entt::registry& reg);
// Bir metin kutusuna yazılıyor mu (klavye arayüzde).
bool isEditingText(const entt::registry& reg);
// Metin kutusunun yazısını değiştirir (imleç sona; olay yaymaz). Yazmayı bırakmak: stopEditing.
void setLineEditText(entt::registry& reg, entt::entity e, const std::string& text);
void stopEditing(entt::registry& reg);
// Metin kutusunda gösterilen yazı (parola ise •) ve imlecin o yazıdaki bayt konumu.
std::string lineEditDisplay(const UILineEditComponent& edit, std::size_t& caretOut);

// Yazı: font, fontSize · scale piksel boyutunda yüklenir (keskin çizim).
Font*     fontFor(const std::string& path, float fontSize, float scale);
glm::vec2 measureText(const Font& font, const std::string& text);   // piksel, çok satırlı
// maxWidth (piksel) aşılırsa kelime sınırından böler (çok uzun kelime de bölünür).
std::vector<std::string> wrapText(const Font& font, const std::string& text, float maxWidth);
// Zengin metnin [img] simgeleri (C1.7): doku (varlık yöneticisinden) ve en-boy oranı.
unsigned richImageTexture(const std::string& path);
float    richImageAspect(const std::string& path);

// İçerik + minSize'tan en küçük boyut (UI birimi).
glm::vec2 minimumSize(const entt::registry& reg, entt::entity e, float scale);

// Kaydırma çubuğunun yolu ve tutamacı (UI birimi); axis 0 yatay, 1 dikey.
// Çubuk gerekmiyorsa (içerik sığıyor) false.
bool scrollBar(const UIRectComponent& rect, const UIScrollComponent& scroll, int axis,
               glm::vec2& trackMin, glm::vec2& trackMax, glm::vec2& thumbMin, glm::vec2& thumbMax);
// Kaydırma kutusunu nesne görünecek kadar kaydırır (sonraki yerleşimde uygulanır).
void scrollIntoView(entt::registry& reg, entt::entity e);
// İpucunun yazı tipi: nesnenin, içindekilerin ya da sahnedeki ilk etiketin fontu.
std::string tooltipFont(const entt::registry& reg, entt::entity e, float& fontSize);
// İpucu gecikmesi (saniye).
inline constexpr double kTooltipDelay = 0.5;
// Metin kutusunda yazının kenardan uzaklığı (UI birimi).
inline constexpr float kLineEditPadding = 10.f;

// Açık açılır listenin dikdörtgeni ve satır yüksekliği (UI birimi): kutunun
// altında, sığmazsa üstünde.
void dropdownList(const UIRectComponent& rect, const UIDropdownComponent& dropdown, const glm::vec2& rootSize,
                  glm::vec2& listMin, glm::vec2& listMax, float& rowHeight);

}  // namespace UI
