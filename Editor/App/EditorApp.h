#pragma once
#include "Runtime/Application.h"
#include "Renderer/Framebuffer.h"
#include "Editor/Panels/AnimationPanel.h"
#include "Editor/Panels/SceneHierarchyPanel.h"
#include "Editor/Panels/InspectorPanel.h"
#include "Editor/Panels/AssetPanel.h"
#include "Editor/Panels/CodeEditorPanel.h"
#include "Editor/UI/EditorTheme.h"
#include "Editor/App/EditorHistory.h"
#include "Editor/UI/Gizmo.h"
#include "Editor/App/EditorActions.h"
#include "Editor/App/Selection.h"
#include "Editor/Tools/TextSearch.h"
#include "Editor/Panels/ConsolePanel.h"
#include "Editor/Panels/ProfilerPanel.h"
#include "Editor/Panels/TilePalettePanel.h"
#include "Editor/Content/EntityTemplates.h"
#include "Editor/Tools/ScriptHotReload.h"
#include "Editor/Panels/ProjectManager.h"
#include "Editor/Project/ProjectTrust.h"
#include "Editor/Panels/HistoryPanel.h"
#include "Editor/Panels/AnimationTreePanel.h"
#include "Editor/Panels/SpriteSlicerPanel.h"
#include "Editor/Panels/RemoteGamePanel.h"
#include "Editor/Panels/TranslationTablePanel.h"
#include "Editor/Panels/ThemeEditorPanel.h"
#include "Editor/Play/DebugClient.h"
#include "Editor/Viewport/Snapping.h"
#include "Editor/Tools/UpdateChecker.h"
#include "Editor/Panels/SettingsWindow.h"
#include <array>
#include <chrono>
#include <map>
#include "Physics/PhysicsWorld.h"
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <memory>
#include <string>
#include <vector>
#include <atomic>
#include <mutex>
#include <thread>
#include "Editor/Tools/GameExporter.h"
#include "Runtime/GameSession.h"

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  EditorApp — Dear ImGui tabanlı görsel editör
//
//  Düzen:
//    • Başlık (tek satır) — Dosya/Düzen/Görünüm/Yardım · sahne ▾ | Oynat ▾ ·
//                           Duraklat · Tek kare | Geri al · Yinele · Kaydet ▾
//    • Sol etkinlik çubuğu — Sahne, Oyun, Kod, Dosyalar, Konsol, Performans,
//                           Tile Paleti; en altta ⚙ (tema galerisi, yerleşim)
//    • Hiyerarşi | Sahne · Oyun · Kod | Inspector; altta Proje · Konsol
//    • Sahne görünümü — sol üstte araç kutusu (Q/W/E/R, kenetleme, + Ekle),
//                       sağ altta yakınlaştırma + Görünüm ▾, sağ tık menüsü
//
//  Seçim yokken Inspector sahnenin ayarlarını gösterir. Yeni sahneler
//  şablondan (EntityTemplates) oluşturulur ve hemen projeye kaydedilir.
//
//  UNDO/REDO: her düzenleme sonrası sahnenin JSON anlık görüntüsü alınır
//  (EditorHistory). Ctrl+Z / Ctrl+Y, 64 adım, içerik-karşılaştırmalı dedupe.
//
//  Kısayollar: F5 Play/Stop · Ctrl+S kaydet · Ctrl+N yeni sahne · Ctrl+O sahne
//  listesi · Ctrl+Z/Y geri al/yinele · Ctrl+D çoğalt · Del sil · F seçiliye
//  odaklan · Q/W/E/R gizmo modu · Ctrl (basılı tut) snap'i geçici tersine
//  çevirir · F1 collider görünümü.
//
//  İki mod:
//    • EDIT — fizik/script durur; parçacıklar istenirse önizlenir.
//    • PLAY — sahne geçici JSON'a yazılır, TAZE kopya çalışır; Stop'ta
//             editör sahnesi olduğu gibi durur (hiç ellenmemiştir).
// ══════════════════════════════════════════════════════════════════════════════
class EditorApp : public Application {
public:
    using Application::Application;

    // Alt sınıf burada font + script + (opsiyonel) sahne kaydını yapar.
    virtual void onRegisterContent() {}

    // Editörün kayıtlı çizim arka ucu ("auto", "metal", "opengl", "vulkan").
    // main() pencereyi açmadan önce okur.
    static std::string savedRenderer();
    // Ayarlar > Çizim > "Şimdi yeniden başlat" istendi mi (main çıkışta açar).
    static bool restartRequested();

protected:
    void onInit() override;
    void onUpdate(float dt) override;
    void onRender() override;
    void onShutdown() override;
    bool onEvent(const SDL_Event& e) override;
    void onQuitRequested() override;   // oyunun quitGame(): yalnız oynatma durur
    int  idleWaitMs() override;        // odak dışında düşük kare hızı
    // Editör taraması (MYENGINE_EDITOR_SWEEP=1): bütün yüzeyleri sırayla açar (Editor/App/Sweep.cpp).
    struct Sweep;
    std::shared_ptr<Sweep> m_sweep;
    void sweepTick();

private:
    // ── UI çizimi (parça parça) ─────────────────────────────────────────
    void handleEditorShortcuts();
    void drawViewport();
    void setupDockLayout(unsigned int dockspaceId);
    void drawThemeMenu();                     // "Tema" alt menüsü (galeri)
    void drawThemeGallery();                  // tema kartları (her tema kendi renkleriyle)
    void drawGradientBackground(float vw, float vh);
    void drawImportTilemapPopup();            // Dosya > Tiled haritası içe aktar
    void drawToolbar();                       // başlık: menüler + oynatma + sahne + kaydet
    void drawActivityBar(float height);       // sol dikey gezinme çubuğu
    void drawViewportOverlay();               // Sahne panelinin "Görünüm ▾" katmanı
    void drawSceneTools();                    // Sahne panelinde sol üst araç kutusu
    void drawViewportContextMenu();           // Sahnede sağ tık: buraya ekle / nesne
    void drawViewportEmptyHint();             // boş sahnede yol gösteren ipucu
    // Dünya noktasındaki en üstteki nesne (sprite, metin, collider, kamera...).
    entt::entity pickEntityAt(const glm::vec2& world) const;
    // Katmanlar bu karede bu dikdörtgeni kaplar: altındaki tıklamalar sahneye
    // geçmez (bir sonraki karede kontrol edilir).
    void addViewOverlayRect(ImVec2 mn, ImVec2 mx);
    bool mouseOverViewOverlay() const;
    // Hazır nesneyi verilen noktada (kenetleme açıksa ızgaraya oturtarak) ekler.
    void spawnTemplate(EntityTemplates::Kind kind, glm::vec2 at);
    void drawStatusBar();                     // v3.5: alt durum çubuğu
    void drawGameView();                      // v3.5: Oyun Önizleme paneli
    void drawExportPopup();                   // v3.5: exe dışa aktarma
    void startExport();
    // Oyunu editörsüz, ayrı pencerede çalıştırır (MyEnginePlayer --project).
    void playInSeparateWindow();
    void drawAboutPopup();
    void drawCommandPalette();
    void drawQuickOpen();          // Ctrl/⌘+P: dosya ya da @nesne (C2.4)
    void openProjectFile(const std::string& relativePath);
    void drawFindInFiles();        // Ctrl/⌘+Shift+F
    void requestQuit();
    // Eylem kaydını kurar (Editor/App/EditorAppActions.cpp); bir kez, onInit'te.
    void setupActions();
    void makeStartScene();                    // açık sahneyi başlangıç sahnesi yap
    void drawQuitConfirmPopup();
    // Açık sahnenin JSON'u başka yerde (kod editörü) kaydedilince.
    void reloadSceneFromDisk();
    void drawSceneChangedPopup();

    // ── Projeler ─────────────────────────────────────────────────────────
    // Projeyi açar: denetler (kaydedilmemiş değişiklik, salt okunur şablon,
    // project.json), gerekirse eski biçimi taşır, son projelere ekler.
    bool openProject(const std::string& root, std::string& error);
    // Proje panelinden gelen kök değişimi için aynı denetim (açmadan).
    bool checkProjectRoot(const std::string& root, std::string& error, std::string& note);
    void showProjectManager();
    void openUrl(const std::string& url);
    // Proje güveni (C2.12): listede olmayan, kodlu proje açılmadan önce sorulur.
    // Kısıtlı modda proje kodu derlenmez/yüklenmez; Oynat ve dışa aktarma kapalı.
    enum class TrustAnswer { Trust, Restricted, Cancel };
    void drawTrustPopup();
    void answerTrust(TrustAnswer answer);
    void drawRestrictedBanner();
    void setProjectTrusted(bool trusted);   // açık proje: güven ver / kaldır
    // Kısıtlı moddaysa durum çubuğuna nedenini yazar ve true döner.
    bool refuseRestricted(const char* what);
    // Projenin oyun ayarlarından editöre gelenler: girdi eylemleri (input.json),
    // çarpışma katmanı adları, arayüz referans boyutu. Proje açılınca ve
    // Ayarlar kaydedilince.
    void applyProjectSettings(const ProjectInfo& info);
    void openSettings(SettingsWindow::Page page = SettingsWindow::Page::General);
    // Inspector > Script: seçili nesnenin adıyla Scripts/ altına script yazar,
    // nesneye bağlar, kod panelinde açar.
    void createScriptForSelected();
    // Kayıtlı script adının kaynak dosyasını kod panelinde açar.
    void openScriptSource(const std::string& registryName);

    // ── Otomatik kayıt ve kurtarma ───────────────────────────────────────
    // Kaydedilmemiş sahne değişiklikleri aralıklarla .myengine/autosave'e
    // yazılır; editör çökerse sahne yeniden açılınca geri yükleme önerilir.
    void autosaveTick();
    std::filesystem::path autosavePath(const std::string& scenePath) const;
    void clearAutosave();
    void checkAutosave();
    void drawRecoverPopup();

    // ── Çeviri ───────────────────────────────────────────────────────────
    // translations.csv ve translations/*.csv: proje açılınca ve dosyalar
    // değişince (dış editörde de) yeniden yüklenir; dil project.json'dan.
    void refreshTranslations(bool force = false);
    void setGameLanguage(const std::string& code);   // project.json'a yazar
    void drawLanguageMenu();
    std::string m_translationSig;
    std::string m_gameLanguage = "auto";

    // ── Play / Stop ──────────────────────────────────────────────────────
    void startPlay();
    void stopPlay();
    // Derlenen script modülünü yükler (oynuyorsa oyunu yeni kodla yeniden başlatır).
    void reloadScripts(bool announce = true);
    // Yüklü modülü bırakır (önce sahnelerdeki script örnekleri).
    void unloadScripts();
    // Açılan projenin script'lerine geçer: eski modül bırakılır, yenisi
    // güncelse hemen yüklenir, değilse arka planda derlenir.
    void switchScriptProject(const std::string& root);
    // macOS: Xcode Komut Satırı Araçları kurulumunu başlatır.
    void installScriptCompiler();

    // ── v3: düzenleme eylemleri ──────────────────────────────────────────
    bool pushHistory(bool force = false);     // sahneyi geçmişe kaydet (+dirty)
    void doUndo();
    void doRedo();
    void duplicateSelected();                 // Ctrl+D
    void deleteSelected();                    // Del
    void selectByNames(const std::string& names);   // görsel doğrulama ("A|B")
    void copySelected(bool cut);              // Ctrl/⌘+C, Ctrl/⌘+X (sistem panosu)
    void pasteClipboard(const glm::vec2* at = nullptr);   // Ctrl/⌘+V; at: ilk nesne oraya
    void focusSelected();                     // F — kamerayı seçiliye getir
    bool saveScene();                         // Ctrl+S ortak yolu; yazılamazsa false
    // force=false iken kaydedilmemiş değişiklik varsa açmaz; kullanıcıya
    // sormak için requestOpenScene / requestNewScene kullanılır.
    void openScene(const std::string& path, bool force = false);  // + geçmişi sıfırla
    void newScene(bool force = false);        // "Yeni Sahne" penceresini açar
    // Şablondan sahne kurar, projeye <name>.json olarak kaydeder ve açar.
    bool createScene(const std::string& name, int templateKind);
    // Inspector'da sahne ayarlarını göster (seçimi bırakır, Inspector'ı öne alır).
    void showSceneSettings();
    // Diskte olmayan, yalnız kameralı bir sahneyle başlar (sahnesiz proje).
    void loadBlankScene();

    // ── Sahne yönetimi (araç çubuğundaki sahne listesi) ─────────────────
    void requestOpenScene(const std::string& path);  // açıksa sekmesine geçer, değilse yeni sekme
    void requestNewScene();
    void openPrefab(const std::string& source);      // prefab'ı düzenlemek için aç
    void refreshSceneList();
    std::string relativeToProject(const std::string& path) const;
    void drawSceneSwitchPopup();

    // ── Sahne sekmeleri (C2.3, Editor/Document/SceneTabs.cpp) ──────────────
    //  Etkin sekmenin durumu m_editScene/m_scenePath/m_history/m_dirty/
    //  m_selected/m_selection/m_camPos/m_zoom üyelerindedir (kodun geri kalanı
    //  değişmez); diğer sekmeler m_tabs'ta bekler, sekme değişince takas edilir.
    struct SceneTab {
        int                    id = 0;   // ImGui kimliği (sekme kapanınca kaymasın)
        std::shared_ptr<Scene> scene;
        std::string            path;
        EditorHistory          history;
        bool                   dirty = false;
        entt::entity           selected = entt::null;
        Selection              selection;
        glm::vec2              camPos{ 0.f, 0.f };
        float                  zoom = 1.f;
    };
    void ensureSceneTabs();
    void stashActiveTab();
    void restoreSceneTab(int index);
    void switchSceneTab(int index);
    void openSceneTab(const std::string& path);   // açıksa geçer; değilse yeni sekmede açar
    void requestCloseSceneTab(int index);
    void closeSceneTab(int index);
    bool saveSceneTab(int index);
    int  findSceneTab(const std::string& path) const;
    bool anySceneDirty() const;
    bool saveAllScenes();
    void clearAllAutosaves();
    void resetSceneTabs();
    void drawSceneTabs();
    void drawCloseTabPopup();
    std::vector<SceneTab> m_tabs;

    // ── Varlık işlemleri (C2.5, Editor/Document/AssetOps.cpp) ──────────────
    bool canModifyAsset(const std::filesystem::path& path, bool deleting, std::string& reason);
    void afterAssetMove(const AssetRefactor::Move& move, const AssetRefactor::Result& result,
                        bool referencesUpdated);
    void afterAssetDelete(const std::filesystem::path& path);
    int  m_activeTab = 0;
    int  m_nextTabId = 1;
    bool m_tabSelectRequest = false;   // ImGui sekme çubuğunda etkin sekmeyi seçtir
    int  m_closeTabId = 0;             // "kaydedilsin mi?" sorulan sekme
    bool m_openCloseTabPopup = false;
    // Script derleyicisinin kurulumu: ne indirileceğini söyleyen onay penceresi.
    void drawInstallCompilerPopup();
    void startScriptCompilerInstall();
    void drawSaveAsPopup();
    void drawNewScenePopup();
    void markDirty(bool dirty);               // pencere başlığına ● ekler/siler
    void jumpHistory(int step);               // Geçmiş panelinde tıklanan adıma git
    void persistEditorPreferences() const;    // proje, tema ve panel görünürlüğü
    // Kod fontunu katalogdan uygular. false: uygun font yok, arayüz fontuna düşüldü.
    bool applyCodeFont(int catalogIndex, float size);
    void applyPendingCodeFont();              // kare açılmadan önce çağrılır
    void spawnStressTest(int count);          // Araçlar > stres testi
    void clearStressTest();
    void handleViewportDrop(const std::string& path, const glm::vec2& world);
    // Karo boyama (Tile Paleti araçları): araç hücreleri, uygulama, önizleme.
    void updateTilePainting(const glm::vec2& mouseWorld, bool erase);
    std::vector<Autotile::Cell> tileToolCells(const TilemapComponent& map);
    void drawTilePreview(ImDrawList* dl);
    void driveTilePaintCheck();               // görsel doğrulama (_FOCUS=tiles-paint)
    void savePrefabOfSelected();

    // ── Yardımcılar ──────────────────────────────────────────────────────
    glm::mat4 editorViewProj(float vpW, float vpH) const;
    glm::vec2 screenToWorld(const glm::vec2& localPx) const;
    glm::vec2 worldToScreen(const glm::vec2& world) const;   // ekran (ImGui) koordinatı

    // ── Durum ─────────────────────────────────────────────────────────────
    std::shared_ptr<Scene> m_editScene;
    Framebuffer m_fbo;
    SceneHierarchyPanel m_hierarchy;
    InspectorPanel      m_inspector;
    AssetPanel          m_assets;
    CodeEditorPanel     m_code;
    ConsolePanel        m_console;
    ProfilerPanel       m_profiler;
    TilePalettePanel    m_tiles;
    EditorHistory       m_history;
    Gizmo               m_gizmo;
    // Menüler, palet, kısayollar ve Hakkında tablosu bu kayıttan üretilir.
    EditorActions       m_actions;
    ScriptHotReload     m_hotReload;
    std::uint64_t       m_seenDiagnosticsSerial = 0;   // kod editörüne aktarılan son derleme
    ProjectManagerPanel m_projectManager;
    SettingsWindow      m_settings;
    std::string         m_editorRenderer = "auto";     // editörün kayıtlı arka ucu
    UpdateChecker       m_updates;
    bool                m_checkUpdates = true;
    long long           m_lastUpdateCheck = 0;
    std::chrono::steady_clock::time_point m_lastAutosave = std::chrono::steady_clock::now();
    std::string         m_recoverPath;           // önerilen otomatik kayıt
    bool                m_openRecoverPopup = false;
    std::filesystem::path m_sessionLock;         // çökme tespiti (kapanışta silinir)
    bool                m_hasProject = false;          // bir proje açık mı
    bool                m_showProjectManager = false;  // açılış ekranı görünüyor
    entt::entity        m_selected = entt::null;
    Selection           m_selection;   // çoklu seçim (C2.1); m_selected birincildir

    // Ana çalışma panelleri (Sahne, Hiyerarşi, Inspector, Proje) her zaman
    // yerleşimdedir ve kapatılamaz: kaybolan bir Hiyerarşi'yi menüde aramak
    // gerekmez. İkincil panellerin görünürlüğü aşağıdaki m_show* bayraklarıdır.

    // Kod editörü görünümü. Font değişimi atlası büyüttüğü için kare
    // ortasında değil, bir sonraki karenin başında uygulanır.
    int  m_pendingCodeFont = -1;
    bool m_prefsDirty = false;
    CodeTheme::Id m_lastCodeTheme = CodeTheme::Id::OneDark;

    bool  m_playing    = false;
    bool  m_paused     = false;   // v3.5: PLAY duraklatıldı (çizim sürer)
    bool  m_stepOnce   = false;   // v3.5: duraklatılmışken 1 kare ilerle
    // Oynat sürerken var; Durdur'da yıkılır ve oyunun değiştirdiği global
    // durumu (ses, girdi eylemleri, fare, tohum) geri alır.
    std::unique_ptr<GameSession> m_playSession;
    bool  m_firstFrame = true;
    bool  m_resetLayout = false;
    bool  m_focusProjectPanel = false;
    bool  m_focusProfilerPanel = false;
    bool  m_focusViewportPanel = false;
    bool  m_focusCodePanel = false;
    // Etkinlik çubuğundan gelen genel odak isteği (pencere adı); paneller
    // çizildikten sonra uygulanır.
    const char* m_focusRequest = nullptr;
    // Sahne görünümü katmanlarının (araç kutusu, Görünüm ▾) ekran
    // dikdörtgenleri: bir önceki kareninkiler tıklama kontrolünde kullanılır.
    std::vector<glm::vec4> m_viewOverlayRects, m_viewOverlayRectsNext;
    // Sahnede sağ tık menüsü: tıklanan dünya noktası ve altındaki nesne.
    glm::vec2    m_ctxWorld{ 0.f, 0.f };
    entt::entity m_ctxEntity = entt::null;
    bool         m_ctxPressed = false;   // sağ tuş sahnede basıldı
    bool         m_leftPressInView = false;  // sol tuş sahnede basıldı (taşıma)
    bool         m_midPressInView = false;   // orta tuş sahnede basıldı (kaydırma)

    EditorTheme::Id m_theme = EditorTheme::Id::Grafit;
    bool m_showGradient = true;
    bool m_openSettings = false;              // ayarlar (dişli) listesini aç
    int  m_openHeaderMenu = -1;               // başlık menüsünü aç (0 Dosya … 3 Yardım)
    bool m_openSceneList = false;             // Ctrl/⌘+O: başlıktaki sahne listesini aç

    // Çıkış onayı
    bool m_quitRequested = false;
    bool m_openQuitPopup = false;

    // Serbest editör kamerası
    glm::vec2 m_camPos = { 0.f, 0.f };
    float     m_zoom   = 1.f;

    // Viewport durumu
    glm::vec2 m_viewportSize = { 1280.f, 720.f };
    bool      m_viewportHovered = false;
    bool      m_viewportVisible = true;    // dock sekmesi gerçekten çiziliyor mu?
    glm::vec2 m_viewportTopLeft = { 0.f, 0.f };
    glm::mat4 m_lastEditVP = glm::mat4(1.f);

    // v3: düzenleme/oturum durumu
    bool  m_dirty            = false;   // kaydedilmemiş sahne değişikliği
    bool  m_wasUsingUI       = false;   // ImGui etkileşimi bitti → history push
    bool  m_uiTouchesScene   = true;    // etkin öğe sahneyi değiştirebilen bir panelde
    bool  m_openSceneChangedPopup = false;
    glm::vec2 m_dragGrab{ 0.f, 0.f };   // serbest taşıma: nesne − imleç (dünya)
    // Çoklu seçim (C2.1): kutu seçimi ve toplu taşıma.
    bool      m_boxSelecting = false;
    bool      m_boxAdd = false;          // Shift/⌘: kutudakiler seçime eklenir
    glm::vec2 m_boxStart{ 0.f, 0.f }, m_boxEnd{ 0.f, 0.f };   // dünya
    bool      m_clickedSelected = false; // seçili nesneye tıklandı: sürüklenmezse tekli seçim olur
    std::vector<std::pair<entt::entity, glm::vec2>> m_groupStarts;   // toplu taşımada başlangıçlar
    glm::vec2 m_dragOrigin{ 0.f, 0.f };  // birincilin sürükleme başındaki dünya konumu
    bool  m_dragMoved        = false;   // serbest sürükleme oldu → bırakınca push
    bool  m_paintedThisDrag  = false;   // tile boyandı → bırakınca push
    bool  m_tileDrag         = false;   // boyama sürüklemesi sahnede başladı
    glm::ivec2 m_tileFrom{ 0 };         // sürüklemenin başladığı hücre
    glm::ivec2 m_tileAt{ 0 };           // imlecin altındaki hücre
    bool  m_snap             = false;   // ızgaraya yapış (Ctrl geçici tersler)
    float m_snapMove         = 16.f;
    float m_snapAngle        = 15.f;
    // ── Cetvel, kılavuzlar ve hizalama (C2.7, Editor/Viewport/Guides.cpp) ──
    bool  m_snapObjects      = true;    // nesnelere ve kılavuzlara hizala
    bool  m_showRulers       = true;
    std::array<float, 6> m_lastViewPrefs{};
    std::vector<Snapping::Line> m_alignLines;     // sürüklemede oturulan hizalar (çizilir)
    Snapping::Box m_dragBox;                      // sürüklemenin başında seçimin kutusu
    std::map<std::string, std::vector<Snapping::Line>> m_guides;   // sahne (köke göreli) → kılavuzlar
    std::string m_guidesRoot;                     // m_guides hangi projenin
    int   m_guideDrag = -1;                       // sürüklenen kılavuz; -2 = cetvelden yeni
    bool  m_guideVertical = false;
    float m_guideAt = 0.f;
    float m_rulerHover = 0.f;                     // cetvelin üstünde bekleme (ipucu)
    std::vector<Snapping::Line>& sceneGuides();
    void  saveGuides();
    bool  guideInput(const glm::vec2& mouseLocal);    // true: fare cetvelde / kılavuzda
    void  drawRulers();
    glm::vec2 alignDrag(const glm::vec2& delta);      // sürükleme kayması → hizalama düzeltmesi
    Snapping::Box selectionBox() const;
    float rulerInset() const;                         // cetvel açıkken araç kutusunun kayması
    // ── Sahnede nokta düzenleme (C3.3, Editor/Viewport/PointEditing.cpp) ──
    // Seçili nesnenin yolu/çokgeni/çizgisi: noktalar sürüklenir, eğriye çift tıkla
    // nokta eklenir, sağ tık menüsü siler; yolda Bezier tutamaçları (Alt+sürükle).
    int   m_pointHover = -1;                    // imlecin altındaki nokta
    int   m_pointSelected = -1;                 // seçili nokta (tutamaçları görünür, Delete siler)
    int   m_pointDrag = -1;                     // sürüklenen nokta
    int   m_handleDrag = -1;                    // sürüklenen tutamaç: 0 giriş, 1 çıkış
    bool  m_pointMoved = false;
    bool  m_pointPullHandles = false;           // Alt+sürükle: noktadan tutamaç çek
    int   m_pointMenu = -1;                     // sağ tık menüsünün noktası
    entt::entity m_pointEntity = entt::null;    // nokta seçiminin nesnesi
    bool  pointEditInput(const glm::vec2& mouseWorld, const glm::vec2& mouseLocal);   // true: fare noktada
    void  drawPointHandles(ImDrawList* dl);
    void  drawPointMenu();
    bool  deleteSelectedPoint();                // Delete: seçili nokta varsa onu siler
    bool  m_particlePreview  = true;    // EDIT modunda parçacık önizleme
    bool  m_showCamPreview   = true;    // primary kameranın çerçevesi
    bool  m_previewParallax  = false;   // düzenleme görünümünde parallax kayması
    bool  m_showConsole      = true;    // alt çalışma alanının varsayılan sekmesi
    bool  m_showProfiler     = false;   // ikincil paneller gerektiğinde açılır
    bool  m_showAnimation    = false;   // zaman çizelgesi (Animasyon Oynatıcı kartından açılır)
    bool  m_focusAnimationPanel = false;
    AnimationPanel m_animation;
    bool  m_showTiles        = false;
    bool  m_showHistory      = false;   // Geçmiş paneli (C2.6)
    HistoryPanel m_historyPanel;
    AnimationTreePanel m_animTree;            // durum makinesi grafiği (C3.2)
    SpriteSlicerPanel  m_slicer;              // sprite sayfası dilimleyici (C3.4)
    bool  m_showAnimTree     = false;
    bool  m_focusAnimTree    = false;
    // Canlı hata ayıklayıcı (C2.8): ayrı penceredeki oyun buraya bağlanır.
    DebugClient     m_debugClient;
    RemoteGamePanel m_remotePanel;
    bool            m_showRemote = false;
    TranslationTablePanel m_translationTable;   // C2.10b
    ThemeEditorPanel      m_themeEditor;        // C2.10c: özel tema renkleri
    bool                  m_customThemeDirty = false;
    void openThemeEditor();
    void attachDebugger(long long pid);
    bool  m_showCode         = false;
    bool  m_openImportPopup  = false;
    char  m_importBuf[260]   = "ornekler/ornek_harita.tmj";

    // v3.5: Oyun Önizleme (Unity 'Game view' — primary kameranın canlı görüntüsü)
    bool        m_showGameView  = true;
    bool        m_gameViewVisible = false; // gizli dock sekmesi için pahalı FBO'yu atla
    Framebuffer m_gameFbo;
    glm::vec2   m_gameViewSize  = { 640.f, 360.f };
    ScreenLayout m_playLayout;     // Oynat görüntüsünde oyunun yerleşimi (ekran ölçekleme; fare)
    ScreenLayout m_previewLayout;  // Oyun önizlemesinin yerleşimi

    // v3.5: dışa aktarma iletişim kutusu durumu
    bool m_openExportPopup = false;
    bool m_openAboutPopup  = false;
    bool m_openCommandPalette = false;
    int  m_commandSelection = 0;
    char m_commandFilter[128]{};
    // Hızlı Aç ve Dosyalarda Ara (C2.4)
    bool m_openQuickOpen = false;
    char m_quickFilter[160]{};
    int  m_quickSelection = 0;
    std::vector<std::string> m_quickFiles;   // açılışta taranan proje dosyaları
    bool m_showFindInFiles = false;
    bool m_focusFindInFiles = false;
    char m_findFilesQuery[160]{};
    bool m_findFilesCase = false;
    std::vector<TextSearch::FileHit> m_findFilesHits;
    std::string m_findFilesDone;             // son aranan metin
    char m_expDir[512]  = "export";
    char m_expName[96]  = "Oyunum";
    char m_expTitle[128] = "Oyunum";
    char m_expScene[260] = "";
    char m_expVersion[32] = "1.0.0";
    char m_expIcon[260] = "";
    std::string m_expLanguage = "auto";
    int  m_expW = 1280, m_expH = 720;
    bool m_expFull = false;
    bool m_expZip = true;
    bool m_expAtlas = true;
    // Dışa aktarma arka planda (script derleme saniyeler sürebilir).
    struct ExportJob {
        std::thread       thread;
        std::atomic<bool> done{ false };
        std::mutex        mutex;
        std::string       progress;     // son ilerleme satırı
        bool              ok = false;
        std::string       summary, error;
        ExportReport      report;
    };
    std::unique_ptr<ExportJob> m_exportJob;
    bool m_exportFinished = false;      // pencere sonuç görünümünde

    // Ayarlar
    bool        m_playMusic    = false;   // Oynat modunda sahne müziği çalsın mı
    bool        m_showGrid     = true;
    std::string m_scenePath;
    std::string m_projectRoot  = ".";
    std::string m_status       = "Hazır";
    std::string m_imguiIniPath;

    // Oynat modu düzenlenen sahneyi bu klasöre (proje kökünde, gizli) aynı
    // dosya adıyla yazar ve oradan açar; Durdur'da klasör silinir.
    static constexpr const char* kPlayTempDir = ".editor_play";

    // ── Sahne yönetimi ───────────────────────────────────────────────────
    std::vector<std::string> m_sceneList;          // proje köküne göreli
    bool        m_sceneListDirty = true;
    std::string m_startScene;                      // project.json başlangıç sahnesi
    std::string m_pendingScenePath;                // onay bekleyen geçiş
    bool        m_pendingNewScene = false;
    // Onay bekleyen proje değişimi (kaydedilmemiş sahne varken başka proje
    // açılıyor). Onaydan sonra geçiş yapılırken istek yeniden sorulmaz.
    std::string m_pendingProjectRoot;
    bool        m_forceProjectSwitch = false;
    // Proje güveni (C2.12). m_trustDecision: "kısıtlı modda aç" denen kök
    // (anahtar); geçiş onaylanınca tekrar sorulmaz.
    ProjectTrust m_trust;
    bool        m_restricted = false;
    std::string m_pendingTrustRoot;
    std::string m_trustDecision;
    bool        m_openTrustPopup = false;
    // Finder/Gezgin'den pencereye bırakılan dosyalar (sonraki karede eklenir)
    // ve bırakıldıkları an fare sahne görünümünün üstünde miydi.
    std::vector<std::string> m_droppedFiles;
    bool        m_dropOnViewport = false;
    glm::vec2   m_dropPoint{ 0.f, 0.f };   // bırakıldığı yer (pencere noktası)
    bool        m_openSceneSwitchPopup = false;
    bool m_openInstallCompilerPopup = false;
    bool        m_openSaveAsPopup = false;
    char        m_saveAsName[128] = "";
    bool        m_openNewScenePopup = false;
    bool        m_openAddMenu = false;       // görsel doğrulama: "Ekle" listesi açık başlar
    ImVec2      m_addMenuPos{ 0.f, 0.f };     // "Ekle" listesinin açılacağı yer (düğmenin altı)
    char        m_newSceneName[128] = "";
    int         m_newSceneKind = 0;
};
