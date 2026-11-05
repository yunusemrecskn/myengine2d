#pragma once
#include "Platform/InputMap.h"
#include "Scene/ProjectSettings.h"
#include <functional>
#include <string>
#include <utility>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  SettingsWindow — Ayarlar (proje + editör) tek pencerede
//
//  Solda kategoriler, sağda seçilen kategorinin kartları:
//    PROJE : Genel · Görüntü · Girdi · Fizik katmanları
//    EDİTÖR: Çizim
//  Proje ayarları bir çalışma kopyasında düzenlenir; "Kaydet" project.json'a
//  ve input.json'a yazar, "Vazgeç" geri alır. Editör ayarları hemen kaydedilir.
//  Dışa aktarılan oyun ve "Ayrı pencerede oyna" aynı project.json'u okur.
// ══════════════════════════════════════════════════════════════════════════════
class EditorActions;

class SettingsWindow {
public:
    enum class Page { General, Display, Input, Physics, Audio, EditorRendering, Shortcuts };

    // Pencereyi bu projeyle açar (proje yoksa yalnız editör sayfası).
    void open(const std::string& projectRoot, Page page = Page::General);
    void draw();
    bool isOpen() const { return m_open || m_requestOpen; }

    // ── EditorApp'in bağladıkları ───────────────────────────────────────
    std::function<std::vector<std::string>()> sceneList;    // proje sahneleri (köke göreli)
    std::function<void(const ProjectInfo&)>   onProjectSaved;
    std::string editorRenderer = "auto";       // kayıtlı editör tercihi
    std::string rendererSource, rendererFallbackReason;
    std::string runningRenderer;               // şu an çalışan arka ucun anahtarı
    std::function<void(const std::string&)> onEditorRendererChanged;
    std::function<void()> onRestart;           // editörü yeniden başlat
    EditorActions* actions = nullptr;          // kısayol düzenleyici (C2.10)
    std::function<void()> onShortcutsChanged;  // kısayollar değişti: diske yaz

private:
    using ActionList = std::vector<std::pair<std::string, std::vector<InputMap::Binding>>>;

    void drawNavigation();
    void drawPage();
    void drawFooter();
    void drawGeneral();
    void drawDisplay();
    void drawScreenScaling();
    void drawInput();
    void drawPhysics();
    void drawAudio();
    void drawEditorRendering();
    void drawShortcuts();
    void captureShortcut();
    void stopShortcutCapture();
    // Arka uç kartları: value "auto"/"metal"/...; editor=true ise editörün listesi.
    bool rendererCards(const char* id, std::string& value, bool editor);
    void captureBinding();

    void loadProject();
    bool saveProject();
    static ActionList currentActions();
    static void applyActions(const ActionList& actions);

    bool        m_open = false;
    bool        m_requestOpen = false;
    Page        m_page = Page::General;
    std::string m_root;
    bool        m_hasProject = false;

    ProjectInfo m_info;            // düzenlenen kopya
    ActionList  m_actions;         // düzenlenen girdi eylemleri
    bool        m_dirty = false;
    std::string m_message;         // altta durum yazısı
    bool        m_messageError = false;
    bool        m_restartPending = false;

    // Tuş atama: hangi eylem, hangi tür bekleniyor (0 yok, 1 tuş, 2 kol düğmesi).
    int  m_captureAction = -1;
    int  m_captureKind = 0;
    int  m_captureFrames = 0;
    char m_newAction[64] = {};
    int  m_audioBus = 2;           // Ses sayfasında efektleri düzenlenen yol (Efekt)

    // Kısayol düzenleyici: tuşu beklenen eylem (boşsa yok).
    std::string m_captureShortcut;
    int         m_captureShortcutEnd = -1;   // yakalamanın bittiği kare (Esc pencereyi kapatmasın)
    char        m_shortcutFilter[64] = {};
    std::string m_shortcutNote;
};
