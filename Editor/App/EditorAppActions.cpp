#include "Editor/App/EditorApp.h"
#include "Scene/ProjectSettings.h"
#include "Runtime/Application.h"
#include <filesystem>
#include <imgui.h>

// ════════════════════════════════════════════════════════════════════════════
//  Editör eylemleri (Faz B10): menüler, Hızlı Komut, kısayollar, sağ tık menüsü
//  ve Hakkında tablosu bu listeden üretilir (Editor/App/EditorActions.h).
//  Sıra paletteki ve Hakkında'daki sıradır.
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::setupActions() {
    using EditorUI::Icon;
    EditorActions& a = m_actions;
    auto editing = [this] { return !m_playing; };
    auto hasSelection = [this] { return !m_playing && m_selected != entt::null; };

    // ── Oynatma (oyun görünümü odaktayken de: motorun girdisinden okunur) ──
    a.add({ "play.toggle", "Oyunu oynat / durdur" }).search("play run stop oynat")
        .icon(Icon::Play).keys({ ImGuiKey_F5, false, false, false, true })
        .when([this] { return m_playing || !m_restricted; })
        .does([this] { if (m_playing) stopPlay(); else startPlay(); });
    a.add({ "play.pause", "Duraklat / sürdür" }).search("pause duraklat")
        .icon(Icon::Pause).keys({ ImGuiKey_F6, false, false, false, true })
        .when([this] { return m_playing; })
        .does([this] {
            m_paused = !m_paused;
            if (!m_paused) m_stepOnce = false;
        });
    a.add({ "play.step", "Tek kare ilerle" }).search("step frame kare")
        .icon(Icon::Step).keys({ ImGuiKey_F7, false, false, false, true })
        .when([this] { return m_playing && m_paused; })
        .does([this] { m_stepOnce = true; });
    a.add({ "play.window", "Ayrı pencerede oyna" }).search("play window pencere editörsüz")
        .icon(Icon::Monitor).when([this] { return !m_playing && m_hasProject && !m_restricted; })
        .does([this] { playInSeparateWindow(); });

    // ── Sahne ──
    a.add({ "scene.save", "Sahneyi kaydet" }).menu("Kaydet").search("save scene")
        .icon(Icon::Save).keys({ ImGuiKey_S, true, false, true })
        .when([this] { return m_code.hasFocus() || !m_playing; })
        .does([this] {
            if (m_code.hasFocus()) m_code.saveActive();   // kod editörü odakta → kodu kaydet
            else saveScene();
        });
    a.add({ "scene.saveAs", "Sahneyi farklı kaydet..." }).menu("Farklı kaydet...")
        .search("save as scene yeni ad").icon(Icon::Save).when(editing)
        .does([this] { m_openSaveAsPopup = true; });
    a.add({ "scene.new", "Yeni sahne..." }).search("new scene sahne olustur sablon")
        .icon(Icon::Plus).keys({ ImGuiKey_N, true }).when(editing)
        .does([this] { requestNewScene(); });
    a.add({ "scene.open", "Sahne aç..." }).search("open scene liste sahneler")
        .icon(Icon::Scene).keys({ ImGuiKey_O, true }).when(editing)
        .does([this] { m_openSceneList = true; });
    a.add({ "scene.settings", "Sahne ayarları (yerçekimi, müzik)" }).menu("Sahne ayarları")
        .search("scene settings gravity music").icon(Icon::Scene).when(editing)
        .does([this] { showSceneSettings(); });
    a.add({ "scene.makeStart", "Bu sahneyi başlangıç sahnesi yap" }).menu("Başlangıç sahnesi yap")
        .search("start scene baslangic ilk").icon(Icon::Play)
        .when([this] {
            std::error_code ec;
            return !m_playing && std::filesystem::exists(m_scenePath, ec) &&
                   relativeToProject(m_scenePath) != m_startScene;
        })
        .does([this] { makeStartScene(); });

    // ── Düzenleme ──
    a.add({ "edit.undo", "Geri al" }).search("undo").icon(Icon::Undo)
        .keys({ ImGuiKey_Z, true }).when([this] { return !m_playing && m_history.canUndo(); })
        .does([this] { doUndo(); });
    a.add({ "edit.redo", "Yinele" }).search("redo").icon(Icon::Redo)
        .keys({ ImGuiKey_Y, true }).keys({ ImGuiKey_Z, true, true })
        .when([this] { return !m_playing && m_history.canRedo(); })
        .does([this] { doRedo(); });
    a.add({ "scene.closeTab", "Sahne sekmesini kapat" }).menu("Sekmeyi kapat").search("close tab sekme kapat")
        .icon(Icon::Scene).keys({ ImGuiKey_W, true })
        .when([this] { return !m_playing && m_tabs.size() > 1; })
        .does([this] { requestCloseSceneTab(m_activeTab); });
    // Pano (C2.2): sistem panosunda JSON; başka sahneye ve editör penceresine yapıştırılır.
    a.add({ "edit.copy", "Seçili nesneleri kopyala" }).menu("Kopyala").search("copy kopyala pano clipboard")
        .icon(Icon::Copy).keys({ ImGuiKey_C, true }).when(hasSelection)
        .does([this] { copySelected(false); });
    a.add({ "edit.cut", "Seçili nesneleri kes" }).menu("Kes").search("cut kes pano clipboard")
        .icon(Icon::Copy).keys({ ImGuiKey_X, true }).when(hasSelection)
        .does([this] { copySelected(true); });
    a.add({ "edit.paste", "Panodaki nesneleri yapıştır" }).menu("Yapıştır").search("paste yapıştır pano clipboard")
        .icon(Icon::Copy).keys({ ImGuiKey_V, true })
        .when([this] {
            const char* text = ImGui::GetClipboardText();
            return !m_playing && m_editScene && text && SceneSerializer::isClipboardText(text);
        })
        .does([this] { pasteClipboard(); });
    a.add({ "edit.duplicate", "Seçili nesneyi çoğalt" }).menu("Çoğalt").search("duplicate copy kopya")
        .icon(Icon::Copy).keys({ ImGuiKey_D, true }).when(hasSelection)
        .does([this] { duplicateSelected(); });
    {
        // Proje paneli odaktayken Sil tuşu dosyaya gider (asset.delete), nesneye değil.
        EditorAction& erase = a.add({ "edit.delete", "Seçili nesneyi sil" }).menu("Sil")
            .search("delete remove").icon(Icon::Trash).keys({ ImGuiKey_Delete })
            .when([this, hasSelection] { return hasSelection() && !m_assets.hasFocus(); })
            .does([this] { if (!deleteSelectedPoint()) deleteSelected(); });   // seçili nokta önce
#if defined(__APPLE__)
        erase.keys({ ImGuiKey_Backspace });   // Mac klavyelerindeki "delete" tuşu
#else
        (void)erase;
#endif
    }
    // Varlıklar (C2.5): Proje panelinde seçili dosya / klasör.
    const auto assetSelected = [this] { return !m_playing && m_assets.hasFocus() && m_assets.hasSelection(); };
    a.add({ "asset.rename", "Seçili dosyayı yeniden adlandır" })
        .search("rename dosya yeniden adlandır varlık asset").icon(Icon::File)
        .keys({ ImGuiKey_F2 }).when(assetSelected).does([this] { m_assets.beginRename(); });
    {
        EditorAction& trash = a.add({ "asset.delete", "Seçili dosyayı Çöp Sepeti'ne taşı" })
            .search("delete trash dosya sil çöp varlık asset").icon(Icon::Trash)
            .keys({ ImGuiKey_Delete }).when(assetSelected).does([this] { m_assets.beginDelete(); });
#if defined(__APPLE__)
        trash.keys({ ImGuiKey_Backspace });
#else
        (void)trash;
#endif
    }
    a.add({ "edit.focus", "Seçiliye odaklan" }).search("focus frame kamera")
        .icon(Icon::Crosshair).keys({ ImGuiKey_F }).when(hasSelection)
        .does([this] { focusSelected(); });
    a.add({ "edit.savePrefab", "Seçili nesneyi prefab olarak kaydet" }).menu("Prefab olarak kaydet")
        .search("prefab save").icon(Icon::Save).when(hasSelection)
        .does([this] { savePrefabOfSelected(); });
    a.add({ "gizmo.select", "Seç aracı" }).search("select tool gizmo").icon(Icon::Cursor)
        .keys({ ImGuiKey_Q }).when(editing).does([this] { m_gizmo.mode = Gizmo::Mode::None; });
    a.add({ "gizmo.move", "Taşı aracı" }).search("move tool gizmo").icon(Icon::Move)
        .keys({ ImGuiKey_W }).when(editing).does([this] { m_gizmo.mode = Gizmo::Mode::Move; });
    a.add({ "gizmo.rotate", "Döndür aracı" }).search("rotate tool gizmo").icon(Icon::Rotate)
        .keys({ ImGuiKey_E }).when(editing).does([this] { m_gizmo.mode = Gizmo::Mode::Rotate; });
    a.add({ "gizmo.scale", "Ölçekle aracı" }).search("scale tool gizmo").icon(Icon::Scale)
        .keys({ ImGuiKey_R }).when(editing).does([this] { m_gizmo.mode = Gizmo::Mode::Scale; });

    // ── Proje ──
    a.add({ "project.quickOpen", "Hızlı Aç (dosya ya da @nesne)" }).menu("Hızlı Aç...")
        .search("quick open dosya bul ac goto file").icon(Icon::Crosshair)
        .keys({ ImGuiKey_P, true, false, true }).when(editing)
        .does([this] { m_openQuickOpen = true; });
    a.add({ "project.findInFiles", "Dosyalarda ara" }).menu("Dosyalarda ara...")
        .search("find in files grep ara metin").icon(Icon::Crosshair)
        .keys({ ImGuiKey_F, true, true, true })
        .does([this] { m_showFindInFiles = true; m_focusFindInFiles = true; });
    a.add({ "project.files", "Proje dosyalarını göster" }).search("asset browser klasor panel")
        .icon(Icon::Folder).does([this] { m_focusProjectPanel = true; });
    a.add({ "project.manager", "Proje Yöneticisi..." }).search("project manager sablon yeni proje")
        .icon(Icon::Home).when(editing).does([this] { showProjectManager(); });
    a.add({ "project.open", "Başka proje klasörü aç..." }).menu("Proje aç...")
        .search("project root klasor sec").icon(Icon::Folder).when(editing)
        .does([this] {
            m_focusProjectPanel = true;
            m_assets.chooseProjectRoot();
        });
    a.add({ "project.settings", "Ayarlar..." }).search("settings proje ayarlari tercihler")
        .icon(Icon::Gear).keys({ ImGuiKey_Comma, true, false, true })
        .when([this] { return !m_settings.isOpen(); })
        .does([this] {
            openSettings(m_hasProject ? SettingsWindow::Page::General
                                      : SettingsWindow::Page::EditorRendering);
        });
    a.add({ "view.shortcuts", "Kısayolları düzenle..." }).search("shortcut keybinding kisayol tus")
        .icon(Icon::Keyboard).when([this] { return !m_settings.isOpen(); })
        .does([this] { openSettings(SettingsWindow::Page::Shortcuts); });
    a.add({ "project.newFolder", "Projede yeni klasör oluştur" }).search("folder dizin yeni")
        .icon(Icon::Plus).when(editing)
        .does([this] {
            m_focusProjectPanel = true;
            m_assets.beginCreateFolder();
        });
    a.add({ "project.import", "Projeye dosya ekle..." }).search("import copy asset ekle")
        .icon(Icon::Import).when(editing)
        .does([this] {
            m_focusProjectPanel = true;
            m_assets.chooseFileToImport();
        });
    a.add({ "project.importTiled", "Tiled haritası içe aktar..." }).search("tiled tmx harita import")
        .icon(Icon::Import).when(editing).does([this] { m_openImportPopup = true; });
    a.add({ "game.export", "Oyunu dışa aktar..." }).search("export build paket")
        .icon(Icon::Export).when([this] { return !m_playing && !m_restricted; })
        .does([this] { m_openExportPopup = true; });
    a.add({ "scripts.rebuild", "Script'leri yeniden derle (hot reload)" }).menu("Script'leri yeniden derle")
        .search("script derle reload cpp").icon(Icon::Refresh).keys({ ImGuiKey_R, true })
        .when([this] {
            return m_hotReload.enabled() && !m_restricted &&
                   m_hotReload.state() != ScriptHotReload::State::Building;
        })
        .does([this] { m_hotReload.requestBuild(); });
    // Proje güveni (C2.12): kısıtlı moddan çıkış ve geri dönüş.
    a.add({ "project.trust", "Bu projeye güven (script'leri derle ve çalıştır)" }).menu("Bu projeye güven")
        .search("trust guven kisitli mod restricted script").icon(Icon::Code)
        .when([this] { return m_hasProject && !m_playing && m_restricted; })
        .does([this] { setProjectTrusted(true); });
    a.add({ "project.untrust", "Bu projeye güveni kaldır (kısıtlı mod)" }).menu("Güveni kaldır (kısıtlı mod)")
        .search("trust guven kaldir kisitli mod restricted").icon(Icon::Code)
        .when([this] { return m_hasProject && !m_playing && !m_restricted; })
        .does([this] { setProjectTrusted(false); });
#if defined(__APPLE__)
    a.add({ "scripts.installCompiler", "Script derleyicisini kur..." })
        .search("xcode command line tools derleyici clang").icon(Icon::Code)
        .when([this] { return m_hotReload.enabled(); })
        .does([this] { installScriptCompiler(); });
#endif

    // ── Görünüm ve yardım ──
    a.add({ "view.colliders", "Çarpıştırıcıları göster / gizle" }).search("collider debug fizik")
        .icon(Icon::Box).keys({ ImGuiKey_F1, false, false, false, true })   // Application işler
        .does([] { Application::setShowColliders(!Application::showColliders()); });
    a.add({ "view.console", "Konsolu göster" }).search("log console").icon(Icon::Terminal)
        .does([this] {
            m_showConsole = true;
            ImGui::SetWindowFocus("Konsol");
        });
    a.add({ "view.profiler", "Performans / Profiler'ı göster" }).search("fps frame draw call stres test")
        .icon(Icon::Chart)
        .does([this] {
            m_showProfiler = true;
            m_focusProfilerPanel = true;
        });
    a.add({ "view.remote", "Canlı oyun panelini göster (hata ayıklayıcı)" })
        .search("debugger hata ayıklayıcı canlı oyun remote lldb")
        .icon(Icon::Monitor)
        .does([this] {
            m_showRemote = true;
            m_focusRequest = "Canlı Oyun";
        });
    a.add({ "view.themeEditor", "Özel temayı düzenle..." }).search("theme color renk tema ozel")
        .icon(Icon::Layers).does([this] { openThemeEditor(); });
    a.add({ "view.history", "Geçmiş panelini göster" }).search("history undo geçmiş adım geri al")
        .icon(Icon::Undo)
        .does([this] {
            m_showHistory = true;
            m_focusRequest = "Geçmiş";
        });
    a.add({ "view.animationTree", "Durum makinesini göster (Animasyon Ağacı)" })
        .search("animation tree state machine durum makinesi geçiş").icon(Icon::Play)
        .does([this] { m_focusAnimTree = true; });
    a.add({ "view.resetLayout", "Yerleşimi sıfırla" }).search("layout dock reset panel")
        .icon(Icon::Refresh).does([this] { m_resetLayout = true; });
    a.add({ "palette.open", "Hızlı komut..." }).hidden().icon(Icon::Terminal)
        .keys({ ImGuiKey_K, true, false, true }).does([this] { m_openCommandPalette = true; });
    a.add({ "help.about", "Kısayollar ve hakkında" }).search("about shortcuts kisayol surum")
        .icon(Icon::Info).does([this] { m_openAboutPopup = true; });
    a.add({ "app.quit", "Çık" }).search("quit exit kapat").icon(Icon::Back)
        .does([this] { requestQuit(); });
}

// Açık sahneyi oyunun başlangıç sahnesi yapar (project.json).
void EditorApp::makeStartScene() {
    if (ProjectSettings::setStartScene(m_scenePath, m_projectRoot)) {
        m_startScene = relativeToProject(m_scenePath);
        m_status = "Başlangıç sahnesi: " + m_startScene;
    } else {
        m_status = "project.json yazılamadı";
    }
}
