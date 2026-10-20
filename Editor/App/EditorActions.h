#pragma once
#include "Editor/UI/EditorWidgets.h"
#include <imgui.h>
#include <functional>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  EditorActions — editör eylemlerinin tek kaydı (Faz B10)
//
//  Her eylem bir kez tanımlanır: kimlik, ad, arama sözcükleri, kısayol, simge,
//  ne zaman kullanılabileceği ve ne yaptığı. Başlık menüleri, sağ tık menüsü,
//  Hızlı Komut paleti, klavye kısayolları ve Hakkında'daki kısayol tablosu bu
//  kayıttan üretilir: bir eylemin adı, kısayolu ya da koşulu tek yerde değişir.
//
//      actions.add({ "scene.save", "Sahneyi kaydet" }).menu("Kaydet")
//             .keys({ ImGuiKey_S, true }).icon(Icon::Save)
//             .when([this] { return !m_playing; }).does([this] { saveScene(); });
// ══════════════════════════════════════════════════════════════════════════════
struct Shortcut {
    Shortcut(ImGuiKey key_ = ImGuiKey_None, bool primary_ = false, bool shift_ = false,
             bool whileTyping_ = false, bool engineInput_ = false)
        : key(key_), primary(primary_), shift(shift_), whileTyping(whileTyping_),
          engineInput(engineInput_) {}

    ImGuiKey key = ImGuiKey_None;
    bool primary = false;       // macOS'ta ⌘, diğerlerinde Ctrl (ikisi de kabul edilir)
    bool shift = false;
    // Yazı alanı odaktayken de çalışır (Ctrl/⌘+K, Ctrl/⌘+S). Değilse yalnız
    // yazı girişi yokken (tek tuşlar, Ctrl/⌘+Z).
    bool whileTyping = false;
    // Oyun tuşları gibi motorun girdisinden okunur (F5/F6/F7: oyun görünümü
    // odaktayken de çalışmalı); kayıt yalnız gösterir, editör kendisi tetikler.
    bool engineInput = false;

    // Aynı tuş birleşimi mi (davranış bayrakları hariç)?
    bool sameKeys(const Shortcut& o) const { return key == o.key && primary == o.primary && shift == o.shift; }
};

struct EditorAction {
    EditorAction(std::string id_, std::string title_) : id(std::move(id_)), title(std::move(title_)) {}

    std::string id;            // "scene.save"
    std::string title;         // paletteki ad: "Sahneyi kaydet"
    std::string menuTitle;     // menüdeki kısa ad ("Kaydet"); boşsa title
    std::string keywords;      // palette arama: "save scene"
    EditorUI::Icon iconId = EditorUI::Icon::Box;
    std::vector<Shortcut> shortcuts;   // ilki gösterilir
    std::vector<Shortcut> defaults;    // kayıttaki hali (captureDefaults; kısayol düzenleyici)
    bool inPalette = true;
    std::function<bool()> enabled;     // boşsa her zaman
    std::function<void()> run;

    // Akıcı tanım yardımcıları.
    EditorAction& menu(std::string label) { menuTitle = std::move(label); return *this; }
    EditorAction& search(std::string words) { keywords = std::move(words); return *this; }
    EditorAction& icon(EditorUI::Icon i) { iconId = i; return *this; }
    EditorAction& keys(Shortcut s) { shortcuts.push_back(s); return *this; }
    EditorAction& hidden() { inPalette = false; return *this; }
    EditorAction& when(std::function<bool()> condition) { enabled = std::move(condition); return *this; }
    EditorAction& does(std::function<void()> action) { run = std::move(action); return *this; }

    const std::string& label() const { return menuTitle.empty() ? title : menuTitle; }
};

class EditorActions {
public:
    // Aynı kimlik zaten varsa yerine geçer.
    EditorAction& add(EditorAction action);
    const EditorAction* find(const std::string& id) const;
    const std::vector<EditorAction>& all() const { return m_actions; }

    bool enabled(const EditorAction& action) const;
    bool enabled(const std::string& id) const;
    // Etkinse çalıştırır; çalıştıysa true.
    bool run(const std::string& id);

    // Klavye kısayolları (ImGui NewFrame ile Render arasında çağrılır): her
    // basılan kısayol için eşleşen etkin eylem çalışır. Değiştirici tuşlar
    // birebir eşleşir: ⌘/Ctrl+R (derle) ile R (ölçek) karışmaz.
    void handleShortcuts();
    // Menü öğesi: ad, kısayol yazısı ve etkinlik kayıttan. Çalıştıysa true.
    bool menuItem(const std::string& id, bool selected = false);

    static std::string formatShortcut(const Shortcut& shortcut);   // "Ctrl/⌘+S"
    std::string shortcutText(const std::string& id) const;        // ilk kısayol; yoksa boş

    // ── Kısayol düzenleyici (C2.10) ─────────────────────────────────────
    // Bütün eylemler kaydedildikten sonra bir kez: o anki kısayollar varsayılandır.
    void captureDefaults();
    // Oyun girdisinden okunan kısayollar (F5/F6/F7) burada değişmez.
    static bool editable(const EditorAction& action);
    // Eylemin kısayolu olur (yalnız bu). Aynı birleşimi kullanan başka eylemden
    // o kısayol kaldırılır; kaldırılan eylemin kimliği döner (yoksa boş).
    std::string setShortcut(const std::string& id, Shortcut shortcut);
    void clearShortcuts(const std::string& id);
    void resetShortcuts(const std::string& id);
    bool isDefault(const EditorAction& action) const;
    // Varsayılandan farklı kısayollar JSON metni olarak; yüklerken uygulanır.
    std::string overridesToJson() const;
    int  applyOverrides(const std::string& json);   // uygulanan eylem sayısı
    // Tuş yakalanırken (düzenleyici) kısayollar çalışmaz.
    void setCapturing(bool on) { m_capturing = on; }

private:
    std::vector<EditorAction> m_actions;
    bool m_capturing = false;
};
