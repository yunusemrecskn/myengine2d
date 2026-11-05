#include "Editor/App/EditorApp.h"
#include "Editor/App/EditorAppInternal.h"
#include "Editor/Viewport/Picking.h"
#include "Systems/SpriteAnimationSystem.h"
#include "Editor/ImGuiBackend/ImGuiBackend.h"
#include "Editor/Tools/CodeCompletion.h"
#include "Editor/Content/AssetTypes.h"
#include "Editor/Content/ScriptTemplates.h"
#include "Platform/InputMap.h"
#include "Renderer/ShaderLibrary.h"
#include <chrono>
#include "Editor/Tools/NativeFileDialog.h"
#include "Editor/Shell/NativeMenu.h"
#include "Editor/Content/EntityTemplates.h"
#include "Editor/UI/EditorAnim.h"
#include "Editor/UI/EditorTheme.h"
#include "Editor/UI/CodeTheme.h"
#include "Scene/Scene.h"
#include "Runtime/SceneManager.h"
#include "Scene/SceneSerializer.h"
#include "Scene/Hierarchy.h"
#include "Scene/Components/Components.h"
#include "Renderer/Renderer2D.h"
#include "SceneRender/DebugDraw.h"
#include "Renderer/Font.h"
#include "Platform/Input.h"
#include "Core/Log.h"
#include "Runtime/RuntimeScene.h"
#include "Audio/AudioEngine.h"
#include "Scene/ProjectSettings.h"
#include "Scene/GameData.h"
#include "SceneRender/SceneRenderer.h"
#include "Scene/Import/TiledImporter.h"
#include "Assets/AssetManager.h"
#include "Platform/PlatformPaths.h"
#include "Core/FileUtil.h"
#include "Core/Localization.h"
#include "Platform/Process.h"
#include "Systems/ParticleSystem.h"
#include "Systems/UISystem.h"
#include "Editor/UI/EditorWidgets.h"
#include "Gameplay/ScriptModule.h"
#include "Editor/Tools/ScriptBuilder.h"
#include "Gameplay/ScriptRegistry.h"
#include "Editor/Tools/GameExporter.h"
#include "nlohmann/json.hpp"

#include <imgui.h>
#include <imgui_internal.h>   // DockBuilder API
#include <imgui_impl_sdl2.h>
#include <SDL2/SDL.h>
#include "RHI/GraphicsDevice.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cstring>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <system_error>
#include <unordered_map>
#include <fstream>
#include <limits>
#include <iterator>
#include <utility>
#include <vector>

namespace EditorAppInternal {

// Ayarlar > Çizim > "Şimdi yeniden başlat": editör kapanınca main yeniden açar.
bool g_restartRequested = false;


bool sameFile(const std::filesystem::path& a, const std::filesystem::path& b) {
    if (a.lexically_normal() == b.lexically_normal()) return true;
    std::error_code ec;
    return std::filesystem::equivalent(a, b, ec);
}

bool isScriptSourceFile(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".cpp" || ext == ".cc" || ext == ".cxx";
}

// Derleyicinin hataları → bir dosyanın satır işaretleri. Başka bir dosyadaki
// hata (script'in kendi başlığı, yanlış kullanılan motor şablonu) onu bu
// dosyaya bağlayan satıra (#include, "requested here") konur.
std::vector<CodeDiagnostic> diagnosticsForFile(const std::vector<ScriptBuilder::Diagnostic>& all,
                                               const std::filesystem::path& file) {
    std::vector<CodeDiagnostic> out;
    for (const ScriptBuilder::Diagnostic& d : all) {
        if (d.severity == ScriptBuilder::Diagnostic::Severity::Note) continue;
        CodeDiagnostic c;
        c.error = d.severity == ScriptBuilder::Diagnostic::Severity::Error;
        if (sameFile(d.file, file)) {
            c.line = d.line;
            c.column = d.column;
            c.message = d.message;
        } else if (!d.originFile.empty() && sameFile(d.originFile, file)) {
            c.line = d.originLine;
            c.column = d.originColumn;
            c.message = d.file.filename().u8string() + ":" + std::to_string(d.line) + ": " + d.message;
        } else {
            continue;
        }
        if (c.line > 0) out.push_back(std::move(c));
    }
    return out;
}

bool pathIsInside(const std::filesystem::path& child,
                  const std::filesystem::path& parent) {
    if (child.empty() || parent.empty()) return false;
    if (child == parent) return true;
    const std::filesystem::path relative = child.lexically_relative(parent);
    return !relative.empty() && !relative.is_absolute() &&
           relative.begin() != relative.end() && *relative.begin() != "..";
}

std::string portableProjectPath(const std::string& path, const std::string& projectRoot) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path absolute = fs::weakly_canonical(path, ec);
    const fs::path root = fs::weakly_canonical(projectRoot, ec);
    if (ec || absolute.empty() || root.empty()) return path;
    if (absolute == root) return ".";
    const fs::path relative = absolute.lexically_relative(root);
    if (relative.empty() || relative.is_absolute() ||
        relative.begin() == relative.end() || *relative.begin() == "..")
        return path;
    return relative.generic_string();
}

// Menü ve açılır listelerde grup başlığı: küçük ve soluk (tıklanır öğeyle karışmaz).
void MenuSection(const char* label) {
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::pal().textDim);
    ImGui::PushFont(nullptr, 12.f);
    ImGui::SeparatorText(label);
    ImGui::PopFont();
    ImGui::PopStyleColor();
}

// Proje klasöründeki dosyalar (köke göreli, '/' ayraçlı); gizli klasörler
// (.myengine, .git) ve derleme çıktıları atlanır. Kod tamamlama için.
std::vector<std::string> projectFiles(const std::string& root,
                                      const std::function<bool(const std::string&)>& match) {
    namespace fs = std::filesystem;
    std::vector<std::string> out;
    if (root.empty()) return out;
    std::error_code ec;
    fs::recursive_directory_iterator it(fs::u8path(root), fs::directory_options::skip_permission_denied, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().u8string();
        if (it->is_directory(ec)) {
            if (!name.empty() && (name[0] == '.' || name == "build")) it.disable_recursion_pending();
            continue;
        }
        if (match(name)) out.push_back(it->path().lexically_relative(fs::u8path(root)).generic_u8string());
        if (out.size() >= 2000) break;
    }
    std::sort(out.begin(), out.end());
    return out;
}

// Arayüz fontunun mantıksal puntosu. Retina yoğunluğu ImGui tarafından
// otomatik uygulanır; bu değer "kaç punto" demektir, "kaç piksel" değil.
// ImGui eksik bir font dosyasında nullptr döndürmez, doğrudan assert atar.
// Aday listelerinin gerçekten yedeğe düşebilmesi için varlığı önce biz sorarız.
ImFont* tryLoadFont(ImFontAtlas* atlas, const char* path, float size,
                    const ImFontConfig* cfg, const ImWchar* ranges) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return nullptr;
    return atlas->AddFontFromFileTTF(path, size, cfg, ranges);
}



// Yüklenen arayüz fontunun yolu. Kod fontlarına YEDEK olarak birleştirilir:
// retro/eşit genişlikli fontların çoğunda ş, ı, ğ, İ ve "—" gibi glifler
// yoktur; bunlar yoksa konsol ve kod editörü "?" gösterirdi.
std::string s_uiFontPath;

// Aynı font dosyası atlasa yalnız BİR kez eklenir; kullanıcı listede ileri
// geri gezindiğinde atlas şişmez. ImGui 1.92'de bir font her puntoda
// çizilebildiği için önbellek anahtarı yalnız dosya + yüz indeksidir.
ImFont* loadCachedFont(ImFontAtlas* atlas, const std::string& path,
                       unsigned int face, float baseSize) {
    static std::unordered_map<std::string, ImFont*> cache;
    const std::string key = path + "#" + std::to_string(face);
    const auto it = cache.find(key);
    if (it != cache.end()) return it->second;

    ImFontConfig cfg;
    cfg.FontNo = face;
    // Kod fontunda alt-piksel konumlandırma kapalıdır: her glif tam piksele
    // oturur, sütunlar hizalı ve gövdeler keskin kalır.
    cfg.OversampleH = 1;
    cfg.OversampleV = 1;
    cfg.PixelSnapH = true;
    ImFont* font = tryLoadFont(atlas, path.c_str(), baseSize, &cfg);
    if (font && !s_uiFontPath.empty()) {
        // Eksik glifler arayüz fontundan gelir. Kod fontunda bulunan glifler
        // her zaman önceliklidir; birleştirme yalnız boşlukları doldurur.
        ImFontConfig fallback;
        fallback.MergeMode = true;
        fallback.OversampleH = 1;
        fallback.OversampleV = 1;
        tryLoadFont(atlas, s_uiFontPath.c_str(), baseSize, &fallback);
    }
    cache[key] = font;
    return font;
}

} // namespace EditorAppInternal

using namespace EditorAppInternal;
using namespace Picking;

// ════════════════════════════════════════════════════════════════════════════
//  Yaşam döngüsü
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::onInit() {
    // Oynarken sahne değişince dokular bırakılmaz: düzenleme sahnesi (yığında
    // değil) aynı dokuları kullanır, Durdur'dan sonra boş görünürdü (C1.3).
    AssetManager::setUnloadOnSceneChange(false);
    // Konsol sink'ini EN BAŞTA bağla — içerik kaydının logları da yakalansın
    m_console.attach();
    setupActions();
    // Kısayol düzenleyici (C2.10): kayıttaki hali varsayılan, kullanıcının değiştirdikleri üstüne.
    m_actions.captureDefaults();
    if (const std::filesystem::path prefs = editorPreferencesPath();
        !prefs.empty() && !std::getenv("MYENGINE_EDITOR_NO_PERSIST")) {
        std::string text;
        if (FileUtil::readFile(prefs.parent_path() / "shortcuts.json", text)) m_actions.applyOverrides(text);
    }
    m_settings.actions = &m_actions;
    m_settings.onShortcutsChanged = [this] {
        if (std::getenv("MYENGINE_EDITOR_NO_PERSIST")) return;
        if (const std::filesystem::path prefs = editorPreferencesPath(); !prefs.empty())
            FileUtil::writeFileAtomically(prefs.parent_path() / "shortcuts.json", m_actions.overridesToJson() + "\n");
    };
    [[maybe_unused]] const std::filesystem::path editorHostRoot =
        std::filesystem::current_path();

    // Son proje, sahne ve tema işletim sisteminin kullanıcı ayarları
    // klasöründe tutulur; motor deposuna editör artığı yazılmaz.
    EditorPreferences preferences;
    std::string savedProject, savedScene;
    if (loadEditorPreferences(preferences)) {
        savedProject = preferences.projectRoot;
        savedScene = preferences.scenePath;
        preferences.theme = std::clamp(
            preferences.theme, 0, static_cast<int>(EditorTheme::Id::COUNT) - 1);
        m_theme = static_cast<EditorTheme::Id>(preferences.theme);
        m_showGradient = preferences.gradient;
        m_showConsole = preferences.showConsole;
        m_showProfiler = preferences.showProfiler;
        m_showTiles = preferences.showTiles;
        m_showHistory = preferences.showHistory;
        m_showAnimTree = preferences.showAnimTree;
        m_snap = preferences.snap;
        m_snapMove = std::clamp(preferences.snapMove, 1.f, 1024.f);
        m_snapAngle = std::clamp(preferences.snapAngle, 1.f, 180.f);
        m_showGrid = preferences.showGrid;
        m_showRulers = preferences.showRulers;
        m_snapObjects = preferences.snapObjects;
        m_showCode = preferences.showCode;
        m_showGameView = preferences.showGameView;
        if (preferences.layoutVersion < kLayoutVersion) {
            // Yeni varsayılan yerleşim: eski dock düzeni bir kez atılır ve
            // ana çalışma panelleri görünür başlar (ör. kapatılıp kaybolmuş
            // bir Hiyerarşi yeni yerleşimde de gizli kalmasın).
            m_resetLayout = true;
            m_prefsDirty = true;
            m_showConsole = true;
            m_showGameView = true;
        }
        preferences.codeTheme = std::clamp(
            preferences.codeTheme, 0, static_cast<int>(CodeTheme::Id::COUNT) - 1);
        m_code.setTheme(static_cast<CodeTheme::Id>(preferences.codeTheme));
        m_lastCodeTheme = m_code.theme();

    }

    // ── Açılacak proje ──────────────────────────────────────────────────
    // Sıra: MYENGINE_PROJECT (otomasyon, ekran görüntüleri) → son açılan
    // proje → açılış ekranı (Proje Yöneticisi). Motor hiçbir projeyi kendi
    // içinden açmaz: şablonlar salt okunurdur, kullanıcı kopyasıyla çalışır.
    {
        const std::filesystem::path prefsFile = editorPreferencesPath();
        std::filesystem::path recentFile =
            prefsFile.empty() ? std::filesystem::path{} : prefsFile.parent_path() / "recent_projects.json";
        // Görsel doğrulama: son projeler listesi verilen dosyadan (ekran görüntüleri).
        if (const char* recent = std::getenv("MYENGINE_EDITOR_RECENT_FILE"); recent && recent[0])
            recentFile = recent;
        m_projectManager.init(recentFile);
        // Güvenilen projeler (C2.12). İlk kez: son projeler zaten açılıp
        // derlenmişti, güvenilir sayılır.
        {
            std::vector<std::string> previous;
            for (const RecentProject& p : m_projectManager.recent().items()) previous.push_back(p.path);
            m_trust.init(prefsFile.empty() ? std::filesystem::path{}
                                           : prefsFile.parent_path() / "trusted_projects.json",
                         previous);
        }
        std::string candidate = savedProject;
        std::string sceneHint = savedScene;
        bool explicitProject = false;   // açıkça verilen proje güvenilir sayılır
        if (const char* env = std::getenv("MYENGINE_PROJECT"); env && env[0]) {
            candidate = env;
            sceneHint.clear();
            explicitProject = !std::getenv("MYENGINE_EDITOR_UNTRUSTED");   // görsel doğrulama
        }
        std::string error, note;
        if (!candidate.empty() && checkProjectRoot(candidate, error, note)) {
            std::error_code ec;
            const std::filesystem::path root = std::filesystem::weakly_canonical(candidate, ec);
            m_projectRoot = root.string();
            std::filesystem::current_path(root, ec);
            m_hasProject = true;
            m_scenePath.clear();
            if (!sceneHint.empty()) {
                const std::filesystem::path requested =
                    std::filesystem::path(sceneHint).is_absolute()
                        ? std::filesystem::path(sceneHint) : root / sceneHint;
                const std::filesystem::path scene = std::filesystem::weakly_canonical(requested, ec);
                if (!ec && std::filesystem::is_regular_file(scene, ec) && pathIsInside(scene, root))
                    m_scenePath = scene.string();
            }
            ProjectInfo info;
            ProjectSettings::load(m_projectRoot, info);
            m_projectManager.recent().touch(m_projectRoot, info.name);
            if (!note.empty()) m_status = note;
            // Son proje kısıtlı modda açılmışsa yine öyle açılır (sorulmaz;
            // üstteki şeritten güvenilebilir).
            if (explicitProject || !ProjectTrust::hasCode(root)) m_trust.trust(m_projectRoot);
            m_restricted = !m_trust.trusted(m_projectRoot);
        } else {
            if (!candidate.empty() && !error.empty())
                m_projectManager.setMessage("Son proje açılamadı: " + error, true);
            m_showProjectManager = true;
            m_projectRoot.clear();
        }
        m_projectManager.onOpen = [this](const std::string& root, std::string& openError) {
            return openProject(root, openError);
        };
        m_projectManager.onClose = [this] {
            if (m_hasProject) m_showProjectManager = false;
        };
        m_projectManager.onCreated = [this](const std::string& root) { m_trust.trust(root); };
        m_projectManager.onUpdateClicked = [this] { openUrl(m_updates.releasePage()); };
    }

    // ── Ayarlar penceresi ────────────────────────────────────────────────
    m_editorRenderer = preferences.renderer.empty() ? "auto" : preferences.renderer;
    m_settings.sceneList = [this] {
        refreshSceneList();
        return m_sceneList;
    };
    m_settings.onProjectSaved = [this](const ProjectInfo& info) {
        applyProjectSettings(info);
        m_startScene = info.startScene;
        m_sceneListDirty = true;
        m_gameLanguage = info.game.language.empty() ? "auto" : info.game.language;
        if (!m_playing) Localization::setLanguage(m_gameLanguage);
        m_projectManager.recent().touch(m_projectRoot, info.name);
        markDirty(m_dirty);
        m_status = "Proje ayarları kaydedildi.";
    };
    m_settings.onEditorRendererChanged = [this](const std::string& key) {
        m_editorRenderer = key;
        persistEditorPreferences();
    };
    m_settings.onRestart = [this] {
        g_restartRequested = true;
        requestQuit();
    };

    // ── Güncelleme denetimi (günde en çok bir kez, arka planda) ─────────
    m_checkUpdates = preferences.checkUpdates;
    m_lastUpdateCheck = preferences.lastUpdateCheck;
    m_updates.setKnown(preferences.knownVersion, preferences.knownPage);
    if (m_checkUpdates && m_updates.enabled() && !editorPreferencesPath().empty()) {
        const long long now = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        if (now - m_lastUpdateCheck > 20 * 3600) {
            m_lastUpdateCheck = now;
            m_updates.start();
        }
    }

    // ── Çökme tespiti: kilit dosyası temiz kapanışta silinir ─────────────
    if (const std::filesystem::path prefsFile = editorPreferencesPath(); !prefsFile.empty()) {
        m_sessionLock = prefsFile.parent_path() / "session.lock";
        std::error_code ec;
        if (std::filesystem::exists(m_sessionLock, ec))
            LOG_WARN("Önceki editör oturumu beklenmedik şekilde kapandı. Kaydedilmemiş sahne "
                     "değişiklikleri varsa sahne açılınca geri yükleme önerilir. Günlük: "
                     << (PlatformPaths::logDirectory() / "editor.log.1").string());
        FileUtil::writeFileAtomically(m_sessionLock, "editor\n");
    }

    // Görsel doğrulama: temayı ada ya da sıraya göre zorla (kalıcı değildir;
    // ekran görüntüleri MYENGINE_EDITOR_NO_PERSIST ile alınır).
    if (const char* theme = std::getenv("MYENGINE_EDITOR_THEME"); theme && theme[0]) {
        static const char* keys[] = { "grafit", "midnight", "ocean", "forest",
                                      "neon", "light", "sunset", "custom" };
        static_assert(std::size(keys) == static_cast<std::size_t>(EditorTheme::Id::COUNT));
        for (int i = 0; i < static_cast<int>(EditorTheme::Id::COUNT); ++i)
            if (std::strcmp(theme, keys[i]) == 0 || std::atoi(theme) == i + 1 ||
                std::strcmp(theme, EditorTheme::name(static_cast<EditorTheme::Id>(i))) == 0)
                m_theme = static_cast<EditorTheme::Id>(i);
    }

    // Alt sınıf: font + script + sahne kayıtları
    onRegisterContent();

    // ── ImGui ───────────────────────────────────────────────────────────
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    const std::filesystem::path preferencesFile = editorPreferencesPath();
    if (!preferencesFile.empty()) {
        m_imguiIniPath = (preferencesFile.parent_path() / "imgui.ini").string();
        io.IniFilename = m_imguiIniPath.c_str();
    } else {
        // Kalıcılık kapalı (MYENGINE_EDITOR_NO_PERSIST): ImGui'nin varsayılanı
        // çalışma dizinindeki imgui.ini'yi okuyup yazmaktır — bu da proje
        // klasörüne yazmak demekti. Yerleşim bu oturumda hiç diske gitmez.
        io.IniFilename = nullptr;
    }
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;   // docking branch
    // Sayı alanları (Konum, Açı, px...) tek tıkla yazma kipine geçer; sürüklemek
    // değeri eskisi gibi değiştirir. Varsayılanda yazmak için çift tık gerekiyordu.
    io.ConfigDragClickToInputText = true;
    // Özel temanın renkleri (C2.10c) temadan önce okunur.
    if (const std::filesystem::path prefs = editorPreferencesPath();
        !prefs.empty() && !std::getenv("MYENGINE_EDITOR_NO_PERSIST")) {
        std::string text;
        if (FileUtil::readFile(prefs.parent_path() / "custom_theme.json", text)) ThemeEditorPanel::fromJson(text);
    }
    EditorTheme::Apply(m_theme);

    // Platform + renderer arka uçlarını aktif backend'e göre kurar
    // (OpenGL / Metal / Vulkan).
    if (GraphicsDevice* dev = m_window.getDevice()) {
        if (!ImGuiBackend::init(*dev))
            LOG_ERROR("ImGui arka ucu başlatılamadı: "
                      << RHI::backendName(dev->backend()));
    }

    // ── Arayüz fontu ────────────────────────────────────────────────────
    //  Inter, ekran arayüzleri için tasarlanmış modern bir fonttur: küçük
    //  puntolarda Arial'den belirgin biçimde okunaklıdır ve Türkçe glifleri
    //  (ı, ş, ğ, İ, ç, ö, ü) tam olarak içerir.
    //
    //  Retina'da keskinlik: ImGui 1.92 glifleri io.DisplayFramebufferScale'e
    //  göre otomatik olarak yüksek yoğunlukta rasterize eder, bu yüzden burada
    //  elle ölçekleme YAPILMAZ — sadece mantıksal punto verilir.
    {
        static const ImWchar ranges[] = {
            0x0020, 0x00FF,   // Latin temel + ek
            0x0100, 0x017F,   // Latin Extended-A (ı, ş, ğ, İ ...)
            0x0218, 0x021B,   // Ș/ș/Ț/ț
            0x2010, 0x203A,   // tipografik tire, tırnak, oklar
            0,
        };

        ImFontConfig cfg;
        cfg.OversampleH = 2;      // yatay örnekleme: ince gövdelerde daha yumuşak kenar
        cfg.OversampleV = 1;
        cfg.PixelSnapH  = false;  // metin ölçekli arayüzde titremesin

        // Arayüz fontu motorun kendi verisindedir (proje klasöründe değil).
        const std::string engineFonts =
            (PlatformPaths::engineDataDirectory() / "Assets" / "fonts").string();
        const std::string candidates[] = {
            engineFonts + "/Inter.ttf",
            "Assets/fonts/Inter.ttf",
            "/System/Library/Fonts/SFNS.ttf",
            "C:/Windows/Fonts/segoeui.ttf",
        };
        ImFont* loaded = nullptr;
        for (const std::string& candidate : candidates) {
            const char* path = candidate.c_str();
            loaded = tryLoadFont(io.Fonts, path, kUiFontSize, &cfg, ranges);
            if (loaded) {
                // Mutlak yol: proje değişince çalışma dizini değişse de kod
                // fontu sonradan değiştirildiğinde yedek bulunabilsin.
                std::error_code ec;
                s_uiFontPath = std::filesystem::absolute(path, ec).string();
                if (ec) s_uiFontPath = path;
                LOG_INFO("Arayüz fontu: " << path);
                break;
            }
        }
        if (!loaded)
            LOG_WARN("Arayüz fontu bulunamadı; ImGui varsayılanı kullanılacak.");

        // Simge fontu (Lucide, ISC): her boyutta keskin, tutarlı çizgili simgeler.
        // Bulunamazsa simgeler eskisi gibi çizgilerle çizilir.
        for (const std::string& candidate : { engineFonts + "/Lucide.ttf", std::string("Assets/fonts/Lucide.ttf") }) {
            ImFontConfig iconCfg;
            iconCfg.OversampleH = 2;
            iconCfg.PixelSnapH = false;
            if (ImFont* icons = tryLoadFont(io.Fonts, candidate.c_str(), kUiFontSize, &iconCfg)) {
                EditorUI::SetIconFont(icons);
                break;
            }
        }
    }

    // ── Kod fontu ───────────────────────────────────────────────────────
    //  Arayüz fontu oransaldır: kodda girinti ve sütunlar kaymasın diye kod
    //  editörü eşit genişlikli (monospace) bir yüz kullanır. Kullanılabilir
    //  fontlar diskten taranır; kullanıcı listeden seçer (Kod Editörü >
    //  Görünüm). Seçim tercihlerde ADIYLA saklanır.
    {
        EditorUI::BuildCodeFontCatalog();
        const auto& catalog = EditorUI::CodeFontCatalog();
        int index = -1;
        if (!preferences.codeFontName.empty()) {
            for (int i = 0; i < static_cast<int>(catalog.size()); ++i)
                if (catalog[static_cast<std::size_t>(i)].name == preferences.codeFontName) {
                    index = i;
                    break;
                }
        }
        if (index < 0 && !catalog.empty()) index = 0;   // ilk bulunan yedek
        const float size = std::clamp(preferences.codeFontSize, 10.f, 26.f);
        if (!applyCodeFont(index, size))
            LOG_WARN("Eşit genişlikli kod fontu bulunamadı; "
                     "kod editörü arayüz fontunu kullanacak.");
    }

    // ── Konsol fontu ────────────────────────────────────────────────────
    //  Günlük, kod editöründe seçilen yüzden bağımsız olarak ekran için
    //  tasarlanmış okunaklı bir eşit genişlikli fontla çizilir.
    {
        const std::string engineFonts =
            (PlatformPaths::engineDataDirectory() / "Assets" / "fonts").string();
        const std::string candidates[] = {
            engineFonts + "/JetBrainsMono-Regular.ttf",
            engineFonts + "/CascadiaCode-Regular.ttf",
            "/System/Library/Fonts/SFNSMono.ttf",
            "/System/Library/Fonts/Menlo.ttc",
            "C:/Windows/Fonts/consola.ttf",
        };
        ImFont* consoleFont = nullptr;
        for (const std::string& candidate : candidates) {
            const char* path = candidate.c_str();
            consoleFont = loadCachedFont(io.Fonts, path, 0, 14.f);
            if (consoleFont) { LOG_INFO("Konsol fontu: " << path); break; }
        }
        EditorUI::SetConsoleFont(consoleFont);   // nullptr → arayüz fontu
    }


    // Editör kendi çizimini yönetir; motorun varsayılan sahne çizimi kapalı
    m_useDefaultSceneRender = false;

    // Viewport framebuffer'ı
    m_fbo.create((int)m_viewportSize.x, (int)m_viewportSize.y);
    m_gameFbo.create(640, 360);   // v3.5: Oyun Önizleme hedefi

    // ── Editör sahnesi (SceneManager DIŞINDA) ───────────────────────────
    // Son açılan sahne yoksa projenin başlangıç sahnesiyle (project.json ya
    // da projedeki ilk sahne) açılır; motor belirli bir oyunu varsaymaz.
    // Projenin script'leri: güncel modül hemen yüklenir (sahne script adlarını
    // bağlayabilsin), değilse arka planda derlenir.
    if (m_hasProject) switchScriptProject(m_projectRoot);
    if (m_hasProject) {
        std::error_code ec;
        m_startScene = ProjectSettings::startScene(m_projectRoot);
        if (m_scenePath.empty() || !std::filesystem::is_regular_file(m_scenePath, ec)) {
            const std::string start = ProjectSettings::resolveStartScene(m_projectRoot);
            if (!start.empty())
                m_scenePath = (std::filesystem::path(m_projectRoot) / start).string();
        }
    }
    // Görsel doğrulama: belirli bir sahneyle aç (proje köküne göreli ya da mutlak);
    // "A.json|B.json": diğerleri ek sekmelerde açılır.
    std::vector<std::string> extraTabs;
    if (const char* scene = std::getenv("MYENGINE_EDITOR_SCENE"); scene && scene[0]) {
        std::string list = scene;
        for (std::size_t bar = list.rfind('|'); bar != std::string::npos; bar = list.rfind('|')) {
            extraTabs.insert(extraTabs.begin(), list.substr(bar + 1));
            list.resize(bar);
        }
        const std::filesystem::path p(list);
        m_scenePath = (p.is_absolute() ? p : std::filesystem::path(m_projectRoot) / p).string();
    }
    m_animation.reset();   // önceki sahnenin (projenin) önizlemesi kalmasın
    m_editScene = std::make_shared<Scene>("Editor");
    if (!m_hasProject) {
        m_status = "Bir proje aç ya da yeni proje oluştur";
    } else if (!m_scenePath.empty() && SceneSerializer::deserialize(*m_editScene, m_scenePath)) {
        m_status = "Yüklendi: " + m_scenePath;
        auto cam = m_editScene->getPrimaryCamera();
        if (cam != entt::null) {
            auto& t = m_editScene->getRegistry().get<TransformComponent>(cam);
            m_camPos = { t.position.x, t.position.y };
        }
    } else if (m_scenePath.empty()) {
        // Sahnesi olmayan proje: boş sahne + ilk sahneyi oluşturma penceresi.
        loadBlankScene();
        m_openNewScenePopup = true;
        m_status = "Projede sahne yok — ilk sahneni oluştur";
    } else {
        m_status = "Boş sahne (yüklenemedi: " + m_scenePath + " — " + SceneSerializer::lastError() + ")";
    }
    // NOT: edit modunda fizik YOK — düzenleme sırasında nesneler düşmesin.

    // v3: geçmişin tabanı = az önce yüklenen sahne
    m_history.reset(*m_editScene);
    markDirty(false);
    if (m_hasProject) checkAutosave();
    for (const std::string& extra : extraTabs) {
        const std::filesystem::path p(extra);
        openSceneTab((p.is_absolute() ? p : std::filesystem::path(m_projectRoot) / p).string());
    }

    // Görsel doğrulama: adı verilen nesne seçili açılır ("A|B|C": çoklu seçim).
    if (const char* pick = std::getenv("MYENGINE_EDITOR_SELECT"); pick && pick[0]) selectByNames(pick);

    // ── Proje paneli ────────────────────────────────────────────────────
    // Proje paneli bir içerik çalışma alanıdır; motorun kaynak ağacını açan
    // gizli bir "geliştirici modu" yoktur. Eski tek-klasörlü örnekte motor
    // girişleri kesin olarak filtrelenir. Kullanıcı paneldeki "Proje Aç" ile
    // başka bir oyun içerik kökü seçebilir.
    m_assets.setHiddenRootEntries({
        // Motor, editör ve motor verileri (fontlar)
        "Engine", "Editor", "Assets",
        // Derleme / araç / üçüncü parti
        "cmake", "tests", "docs", "ThirdParty", "export", "tools", "bench",
        // Uygulama giriş noktası
        "main.cpp",
        // Derleme sistemi dosyaları
        "CMakeLists.txt", "CMakePresets.json", "compile_commands.json",
        "MyEngine.command",
        // Windows başlatıcı/paketleyici ve bağımlılık listesi
        "MyEngine.bat", "Paketle-Windows.bat", "vcpkg.json", "dist",
        // Motor dokümanları
        "README.md", "CHANGELOG_v3.md",
        "VISUAL_STUDIO_KURULUM.md",
    });
#ifdef MYENGINE_SOURCE_DIR
    // Motor kara listesi yalnız birleşik eski örnek kaynak kökünde geçerli.
    // Son açılan harici proje geri yüklense bile Assets/Core gibi kullanıcı
    // klasörleri gizlenmez.
    m_assets.setHiddenRootFilterAnchor(MYENGINE_SOURCE_DIR);
#else
    m_assets.setHiddenRootFilterAnchor(editorHostRoot.string());
#endif
    m_assets.onRootChangeRequested = [this](const std::string& root) {
        std::string error, note;
        if (!checkProjectRoot(root, error, note)) {
            m_status = "Proje açılmadı: " + error;
            m_assets.setStatus(m_status, true);
            return false;
        }
        // Güvenilmeyen, kodlu proje: script'leri çalışmadan önce sorulur (C2.12).
        // Kodsuz proje sorulmadan güvenilir sayılır; çalıştırılacak bir şey yok.
        const std::string key = ProjectTrust::key(root);
        const bool current = m_hasProject && key == ProjectTrust::key(m_projectRoot);
        if (!current && key != m_trustDecision && !m_trust.trusted(root)) {
            if (ProjectTrust::hasCode(std::filesystem::u8path(root))) {
                m_pendingTrustRoot = root;
                m_openTrustPopup = true;
                return false;
            }
            m_trust.trust(root);
        }
        // Kaydedilmemiş sahne sessizce atılmasın: sahne değiştirmedeki gibi sorulur.
        if (anySceneDirty() && !m_forceProjectSwitch) {
            m_pendingProjectRoot = root;
            m_pendingScenePath.clear();
            m_pendingNewScene = false;
            m_openSceneSwitchPopup = true;
            m_showProjectManager = false;
            return false;
        }
        if (m_playing) stopPlay();   // oyun sahneleri eski projenin dosyalarıdır
        if (!note.empty()) m_status = note;
        return true;
    };
    m_assets.onRootChanged = [this](const std::string& root) {
        std::error_code ec;
        const std::filesystem::path nextRoot =
            std::filesystem::weakly_canonical(root, ec);
        const std::filesystem::path previousRoot =
            std::filesystem::weakly_canonical(m_projectRoot, ec);
        const bool changed = !nextRoot.empty() && nextRoot != previousRoot;

        m_projectRoot = root;
        m_hasProject = true;
        m_showProjectManager = false;
        const std::filesystem::path path(root);
        ProjectInfo projectInfo;
        ProjectSettings::load(root, projectInfo);
        applyProjectSettings(projectInfo);
        m_projectManager.recent().touch(nextRoot.empty() ? root : nextRoot.string(),
                                        projectInfo.name);
        const std::string name = projectInfo.name.empty() ? path.filename().string()
                                                          : projectInfo.name;
        if (changed) {
            // Seçilen klasör artık bütün proje bağlamıdır: göreli asset yolları,
            // Play geçicisi ve export aynı kökten çözülür.
            std::filesystem::current_path(nextRoot, ec);
            m_code.closeAll();
            m_restricted = !m_trust.trusted(nextRoot.string());
            m_trustDecision.clear();
            switchScriptProject(nextRoot.string());

            m_startScene = ProjectSettings::startScene(nextRoot.string());
            m_sceneListDirty = true;
            resetSceneTabs();   // eski projenin sekmeleri kapanır
            const std::string start = ProjectSettings::resolveStartScene(nextRoot.string());
            if (!start.empty()) {
                openScene((nextRoot / start).string(), /*force=*/true);
                m_status = "Proje açıldı: " + (name.empty() ? root : name) + " — " + start;
            } else {
                // Sahnesi olmayan proje: boş bir sahneyle açılır ve ilk sahneyi
                // şablondan oluşturmak için Yeni Sahne penceresi gösterilir.
                loadBlankScene();
                m_openNewScenePopup = true;
                m_status = "Proje açıldı: " + (name.empty() ? root : name) +
                           " — ilk sahneni oluştur";
            }
        } else {
            m_status = "Proje klasörü: " + (name.empty() ? root : name);
            markDirty(m_dirty);
        }
        persistEditorPreferences();
    };
    if (m_hasProject) m_assets.setRoot(m_projectRoot);
    m_assets.onOpenScene = [this](const std::string& p) { requestOpenScene(p); };
    m_assets.onOpenTable = [this](const std::string& p) {
        std::string error;
        if (m_translationTable.dirty() && m_translationTable.path() != p)
            m_status = "Açık çeviri tablosunda kaydedilmemiş değişiklik var; önce kaydedin.";
        else if (!m_translationTable.open(p, &error))
            m_status = error;
    };
    m_assets.onOpenText  = [this](const std::string& p) {
        m_code.openFile(p);
        m_showCode = true;
    };

    // v3: Proje panelinden prefab örnekle / Tiled içe aktar / sprite ekle
    m_assets.onInstantiatePrefab = [this](const std::string& p) {
        entt::entity h = SceneSerializer::instantiatePrefab(*m_editScene, p);
        if (h != entt::null) Hierarchy::makeNameUnique(m_editScene->getRegistry(), h);
        if (h != entt::null) {
            m_selected = h;
            pushHistory();
            m_status = "Prefab eklendi: " + p;
        } else m_status = "Prefab açılamadı: " + p;
    };
    m_assets.onImportTilemap = [this](const std::string& p) {
        std::string err;
        int n = TiledImporter::importTMJ(*m_editScene, p, &err);
        if (n > 0) { pushHistory(); m_status = std::to_string(n) + " tilemap katmanı aktarıldı"; }
        else m_status = "Tiled aktarılamadı: " + err;
    };
    m_assets.onSpawnSprite = [this](const std::string& p) {
        handleViewportDrop(p, m_camPos);   // kamera merkezine bırak
    };
    // Dilimleyici (C3.4): seçili nesne bu görseli gösteriyorsa ona, değilse yeni nesneye.
    m_assets.onSliceSheet = [this](const std::string& p) {
        if (m_playing || !m_editScene) return;
        const std::string rel = portableProjectPath(p, m_projectRoot);
        auto& reg = m_editScene->getRegistry();
        const auto* sprite = m_selected != entt::null && reg.valid(m_selected) ? reg.try_get<SpriteComponent>(m_selected) : nullptr;
        m_slicer.open(*m_editScene, rel, sprite && sprite->texturePath == rel ? m_selected : entt::null);
    };
    // C2.8: ayrı penceredeki oyunun günlüğü Konsol'a, panel düğmeleri editöre.
    m_debugClient.onLog = [](int level, const std::string& text) {
        Log::write(static_cast<Log::Level>(std::clamp(level, 0, 2)), "[oyun] " + text);
    };
    m_remotePanel.onStart = [this] { if (!m_playing && m_hasProject) playInSeparateWindow(); };
    m_remotePanel.onAttach = [this](long long pid) { attachDebugger(pid); };
    // C2.5: yeniden adlandır / taşı / sil → açık sahneler, geçmiş ve belgeler.
    m_assets.canModify = [this](const std::filesystem::path& p, bool deleting, std::string& reason) {
        return canModifyAsset(p, deleting, reason);
    };
    m_assets.onMoved = [this](const AssetRefactor::Move& move, const AssetRefactor::Result& result, bool refs) {
        afterAssetMove(move, result, refs);
    };
    m_assets.onDeleted = [this](const std::filesystem::path& p, bool) { afterAssetDelete(p); };

    // Profiler yalnız bir grafik değil, performans testinin tek giriş noktasıdır.
    m_profiler.onStressTest = [this](int count) { spawnStressTest(count); };
    m_profiler.onClearStress = [this]() { clearStressTest(); };
    m_profiler.vsyncEnabled = getConfig().vsync;

    // Kod editöründe bir dosya kaydedilince: eğer kaydedilen dosya şu an açık
    // sahnenin JSON'u ise sahneyi diskten yeniden yükle (görsel tazelik).
    // Script (.cpp/.h) kaydı hot reload açıksa modülü derleyip yeniden yükler;
    // kapalıysa (Release, Windows) motor yeniden derlenmelidir.
    m_hotReload.onBuildSucceeded = [this](bool relinked) {
        // Derleme "güncel" çıktıysa ve aynı modül zaten yüklüyse yeniden yükleme yok.
        if (relinked || !ScriptModule::loaded() ||
            ScriptModule::modulePath() != m_hotReload.moduleFile())
            reloadScripts();
    };
    m_hotReload.onNoScripts = [this] { unloadScripts(); };
    // Konsoldaki derleyici hatasına tıklayınca dosya o satırda açılır.
    m_console.onLocation = [this](const std::string& message, bool open) {
        const std::filesystem::path root = m_hotReload.project();
        ScriptBuilder::Diagnostic d;
        if (root.empty() || !ScriptBuilder::parseDiagnostic(message, root, d)) return false;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(d.file, ec)) return false;
        if (open) {
            m_code.openFileAt(d.file.u8string(), d.line, d.column);
            m_showCode = true;
            m_focusCodePanel = true;
        }
        return true;
    };
    m_code.onFontSelected = [this](int index) { m_pendingCodeFont = index; };
    m_code.onFontSizeSelected = [this](float size) {
        // Punto değişimi atlasın YAPISINI değiştirmez (ImGui 1.92 glifi istenen
        // ölçüde pişirir), bu yüzden kare ortasında güvenle uygulanır.
        EditorUI::SetCodeFonts(EditorUI::CodeFont(), EditorUI::CodeFontBold(), size);
        m_prefsDirty = true;
    };
    m_code.onAfterSave = [this](const std::string& p) {
        namespace fs = std::filesystem;
        std::error_code ec;
        bool sameAsScene = fs::equivalent(p, m_scenePath, ec);
        if (sameAsScene && !m_playing) {
            // Açık sahnenin dosyası metin olarak kaydedildi. Görsel editörde
            // kaydedilmemiş değişiklik varsa sessizce atılmaz: sorulur.
            if (m_dirty) m_openSceneChangedPopup = true;
            else reloadSceneFromDisk();
        } else if (fs::path(p).extension() == ".shader") {
            // Kayıt anında derle: sahne beklemeden yeni shader'la çizilir.
            ShaderLibrary::pollChanges();
            const std::string rel = fs::path(p).lexically_relative(fs::current_path(ec)).generic_string();
            const ShaderLibrary::Shader* sh = ShaderLibrary::load(rel.empty() ? p : rel);
            if (sh && !sh->error.empty()) {
                const std::string first = sh->error.substr(0, sh->error.find('\n'));
                m_status = "Shader derlenemedi (" + fs::path(p).filename().string() + "): " + first;
            } else {
                m_status = "Shader derlendi: " + fs::path(p).filename().string();
            }
        } else {
            const std::string ext = fs::path(p).extension().string();
            const bool script = ext == ".cpp" || ext == ".h" || ext == ".hpp";
            if (script && m_hotReload.enabled()) {
                m_hotReload.requestBuild();
                m_status = "Kaydedildi: " + fs::path(p).filename().string() +
                           " — script'ler derleniyor, bitince yeni kod yüklenecek";
            } else {
                m_status = "Kaydedildi: " + p +
                    (script ? "  (bu platformda script'ler motora gömülü)" : "");
            }
        }
    };

    // Kod tamamlama: tırnak içindeki öneriler projeden ve açık sahneden gelir
    // (action("…") eylemleri, playSound("…") sesler, spawn("…") prefab'lar...).
    {
        CodeCompletion::Providers providers;
        providers.actions = [] { return InputMap::actionNames(); };
        providers.audioFiles = [this] {
            return projectFiles(m_hasProject ? m_projectRoot : std::string(),
                                [](const std::string& name) {
                                    return AssetTypes::isAudio(AssetTypes::lowerExtension(name));
                                });
        };
        providers.prefabFiles = [this] {
            return projectFiles(m_hasProject ? m_projectRoot : std::string(), [](const std::string& name) {
                return name.size() > 12 && name.compare(name.size() - 12, 12, ".prefab.json") == 0;
            });
        };
        providers.sceneFiles = [this] {
            return m_hasProject ? ProjectSettings::findSceneFiles(m_projectRoot) : std::vector<std::string>{};
        };
        providers.entityNames = [this] {
            std::vector<std::string> names;
            if (!m_editScene) return names;
            for (auto [e, tag] : m_editScene->getRegistry().view<TagComponent>().each())
                if (std::find(names.begin(), names.end(), tag.name) == names.end()) names.push_back(tag.name);
            return names;
        };
        providers.groupNames = [this] {
            std::vector<std::string> names;
            if (!m_editScene) return names;
            for (auto [e, groups] : m_editScene->getRegistry().view<GroupComponent>().each())
                for (const std::string& g : groups.groups)
                    if (std::find(names.begin(), names.end(), g) == names.end()) names.push_back(g);
            return names;
        };
        providers.animationNames = [this] {
            std::vector<std::string> names;
            if (!m_editScene) return names;
            for (auto [e, player] : m_editScene->getRegistry().view<AnimationPlayerComponent>().each())
                for (const AnimationClip& clip : player.animations)
                    if (std::find(names.begin(), names.end(), clip.name) == names.end()) names.push_back(clip.name);
            return names;
        };
        CodeCompletion::setProviders(std::move(providers));
    }

    // Tekrarlanabilir UI doğrulaması ve geliştirici açılış akışı. Normal
    // kullanıcıda bu değişkenler yoktur; editör standart yerleşimle açılır.
    if (const char* openFile = std::getenv("MYENGINE_EDITOR_OPEN_FILE")) {
        if (openFile[0]) {
            m_code.openFile(openFile);
            m_showCode = true;
            m_focusCodePanel = true;
        }
    }
    if (const char* focus = std::getenv("MYENGINE_EDITOR_FOCUS")) {
        const std::string target(focus);
        if (target == "project") m_focusProjectPanel = true;
        else if (target == "profiler") {
            m_showProfiler = true;
            m_focusProfilerPanel = true;
        } else if (target == "animation") {
            m_focusAnimationPanel = true;
        } else if (target == "code") {
            m_showCode = true;
            m_focusCodePanel = true;
        } else if (target == "commands") {
            m_openCommandPalette = true;
        } else if (target.rfind("menu-", 0) == 0) {
            static const char* names[] = { "menu-file", "menu-edit", "menu-view", "menu-help" };
            for (int i = 0; i < 4; ++i)
                if (target == names[i]) m_openHeaderMenu = i;
        } else if (target == "export") {
            m_openExportPopup = true;
        } else if (target == "about") {
            m_openAboutPopup = true;
        } else if (target == "console") {
            m_showConsole = true;
            m_focusRequest = "Konsol";
        } else if (target == "tiles") {
            m_showTiles = true;
            m_focusRequest = "Tile Paleti";
        } else if (target == "settings") {
            m_openSettings = true;
        } else if (target == "play") {
            startPlay();
        } else if (target == "play-profiler") {   // sistem süreleriyle profiler
            startPlay();
            m_showProfiler = true;
            m_focusProfilerPanel = true;
        } else if (target == "newscene") {
            m_openNewScenePopup = true;
        } else if (target == "add-menu") {
            m_openAddMenu = true;
        } else if (target == "game") {
            m_showGameView = true;
            m_focusRequest = kGameViewWindow;
        }
    }

    EditorNativeMenu::setCloseHandler([this] {
        if (!m_playing && m_tabs.size() > 1) requestCloseSceneTab(m_activeTab);
        else requestQuit();
    });
    LOG_INFO("Editor started.");
}

void EditorApp::onShutdown() {
    EditorNativeMenu::setCloseHandler({});
    if (m_exportJob && m_exportJob->thread.joinable()) m_exportJob->thread.join();
    m_hotReload.wait();
    persistEditorPreferences();
    if (!m_sessionLock.empty()) {
        std::error_code ec;
        std::filesystem::remove(m_sessionLock, ec);
    }
    m_console.detach();
    // Oynarken kapanırsa: oyun sahneleri ve gizli oynatma klasörü de gider.
    if (m_playing) stopPlay();
    m_editScene.reset();
    ImGuiBackend::shutdown();
    ImGui::DestroyContext();
}

bool EditorApp::onEvent(const SDL_Event& e) {
    // Finder/Gezgin'den sürüklenen dosya: projeye eklenir (bkz. onUpdate).
    if (e.type == SDL_DROPFILE) {
        if (e.drop.file) {
            if (m_droppedFiles.empty()) {
                // Sürükleme sırasında SDL fare konumunu güncellemez: bırakma
                // anının konumu ekran konumundan hesaplanır.
                int gx = 0, gy = 0, wx = 0, wy = 0;
                SDL_GetGlobalMouseState(&gx, &gy);
                SDL_GetWindowPosition(m_window.getSDLWindow(), &wx, &wy);
                m_dropPoint = { static_cast<float>(gx - wx), static_cast<float>(gy - wy) };
                const glm::vec2 local = m_dropPoint - m_viewportTopLeft;
                m_dropOnViewport = m_viewportVisible && local.x >= 0.f && local.y >= 0.f &&
                                   local.x < m_viewportSize.x && local.y < m_viewportSize.y;
            }
            m_droppedFiles.emplace_back(e.drop.file);
            SDL_free(e.drop.file);
        }
        return true;
    }
    ImGui_ImplSDL2_ProcessEvent(&e);
    ImGuiIO& io = ImGui::GetIO();

    // Editöre dönülünce (resim başka programda düzenlendi) değişen dokular
    // sahnede hemen güncellenir. Oynarken Oynat'ın kendisi yeniler.
    if (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED && !m_playing)
        AssetManager::reloadChanged();

    // Pencere kapatma (X / Alt+F4): kaydedilmemiş değişiklik varsa önce onay sor.
    bool isQuit = (e.type == SDL_QUIT) ||
        (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_CLOSE &&
         e.window.windowID == SDL_GetWindowID(m_window.getSDLWindow()));
    if (isQuit) {
        requestQuit();   // scenes, code and translations share one close policy
        return true;
    }

    // Fare olayları: ImGui istiyorsa VE viewport'un üstünde değilsek yut
    bool isMouse = (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP ||
                    e.type == SDL_MOUSEWHEEL || e.type == SDL_MOUSEMOTION);
    if (isMouse && io.WantCaptureMouse && !m_viewportHovered)
        return true;

    // Klavye/metin: bir ImGui alanına yazılıyorsa yut (oyuna sızmasın)
    bool isKey = (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP || e.type == SDL_TEXTINPUT);
    if (isKey && io.WantTextInput)
        return true;

    return false;  // aksi halde motor (Input + F1/F12) işlesin
}

// ════════════════════════════════════════════════════════════════════════════
//  Güncelleme — kısayollar
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::onUpdate(float) {
    m_console.drainPending();
    sweepTick();
    // Düzenlerken değişen dokular ve içe aktarma ayarları (yan dosya) saniyede
    // bir denetlenir: resim yan yana açık bir programda kaydedilince sahne
    // hemen güncellenir (odak değişimi beklenmez). Yüklü doku başına bir stat.
    {
        static auto lastCheck = std::chrono::steady_clock::now();
        const auto now = std::chrono::steady_clock::now();
        if (!m_playing && now - lastCheck > std::chrono::seconds(1)) {
            lastCheck = now;
            AssetManager::reloadChanged();
        }
    }
    // Pencereye bırakılan dosyalar: Proje panelinin açık klasörüne kopyalanır;
    // sahne görünümüne bırakıldıysa sahneye de konur (görsel → sprite, ses →
    // ses kaynağı, prefab → örnek).
    if (!m_droppedFiles.empty()) {
        std::vector<std::string> files;
        files.swap(m_droppedFiles);
        if (!m_hasProject || m_showProjectManager) {
            m_status = "Dosya eklemek için önce bir proje açın.";
        } else {
            int added = 0;
            for (const std::string& file : files) {
                const std::string imported = m_assets.importExternalFile(std::filesystem::u8path(file));
                if (imported.empty()) continue;
                ++added;
                if (m_dropOnViewport && !m_playing && m_editScene)
                    handleViewportDrop(imported, screenToWorld(m_dropPoint - m_viewportTopLeft));
            }
            if (added > 0 && !m_dropOnViewport)
                m_status = std::to_string(added) + " dosya projeye eklendi (Proje paneli). "
                           "Sahneye koymak için sürükleyin.";
            m_focusProjectPanel = m_focusProjectPanel || (added > 0 && !m_dropOnViewport);
        }
    }
    m_updates.poll();
    if (m_updates.available()) {
        const std::string text = "Yeni sürüm " + m_updates.latestVersion() + " — indir";
        if (m_projectManager.updateText != text) {
            m_projectManager.updateText = text;
            persistEditorPreferences();   // bilinen sürüm çevrimdışı da gösterilsin
        }
    }
    autosaveTick();
    // Script değişti mi? Derleme arka planda; bitince reloadScripts.
    m_hotReload.update();
    // Derlemenin hata konumları açık dosyalara (kaydedilmiş metin). Bu
    // derlemede derlenmeyen .cpp'lerin önceki işaretleri geçerli kalır.
    if (m_hotReload.diagnosticsSerial() != m_seenDiagnosticsSerial) {
        m_seenDiagnosticsSerial = m_hotReload.diagnosticsSerial();
        const auto& compiled = m_hotReload.compiledSources();
        for (const std::string& path : m_code.openPaths()) {
            const std::filesystem::path file = std::filesystem::u8path(path);
            if (isScriptSourceFile(file) &&
                std::none_of(compiled.begin(), compiled.end(),
                             [&](const std::filesystem::path& c) { return sameFile(c, file); }))
                continue;
            m_code.setFileDiagnostics(path, diagnosticsForFile(m_hotReload.diagnostics(), file));
        }
    }
    // .shader dosyaları (dış editörde de değişebilir): yarım saniyede bir;
    // çeviri tabloları da.
    {
        static auto lastShaderPoll = std::chrono::steady_clock::now();
        const auto now = std::chrono::steady_clock::now();
        if (now - lastShaderPoll > std::chrono::milliseconds(500)) {
            lastShaderPoll = now;
            ShaderLibrary::pollChanges();
            refreshTranslations();
        }
    }
    // Görsel/otomatik doğrulama: belirli bir karede derlemeyi zorla.
    static const int reloadAtFrame = [] {
        const char* v = std::getenv("MYENGINE_EDITOR_RELOAD_AT_FRAME");
        return v ? std::atoi(v) : -1;
    }();
    if (reloadAtFrame > 0 && ImGui::GetFrameCount() == reloadAtFrame) m_hotReload.requestBuild();
    // Açılışta istenen kod editörü odağı (MYENGINE_EDITOR_OPEN_FILE /
    // _FOCUS=code): ilk karelerde dock yerleşimi sekmeleri yeniden seçer;
    // istek yerleşim oturduktan sonra bir kez daha verilir.
    static const bool envCodeFocus = [] {
        const char* file = std::getenv("MYENGINE_EDITOR_OPEN_FILE");
        const char* focus = std::getenv("MYENGINE_EDITOR_FOCUS");
        return (file && file[0]) || (focus && std::string(focus) == "code");
    }();
    if (envCodeFocus && ImGui::GetFrameCount() == 10) m_focusCodePanel = true;
    // Görsel doğrulama: kod editöründe _TYPE_LINE satırının sonuna _TYPE metnini
    // yazar (kod tamamlama listesinin ekran görüntüsü için).
    static const char* envType = std::getenv("MYENGINE_EDITOR_TYPE");
    if (envType && envType[0]) {
        if (ImGui::GetFrameCount() == 20) {
            const char* file = std::getenv("MYENGINE_EDITOR_OPEN_FILE");
            const char* line = std::getenv("MYENGINE_EDITOR_TYPE_LINE");
            if (file && file[0]) m_code.openFileAt(file, line ? std::atoi(line) : 1, 9999);
        }
        if (ImGui::GetFrameCount() == 30) ImGui::GetIO().AddInputCharactersUTF8(envType);
        // _TYPE_ACCEPT=1: listede bir aşağı inip Tab ile kabul eder.
        static const bool accept = std::getenv("MYENGINE_EDITOR_TYPE_ACCEPT") != nullptr;
        const int f = ImGui::GetFrameCount();
        if (accept && (f == 34 || f == 35)) ImGui::GetIO().AddKeyEvent(ImGuiKey_DownArrow, f == 34);
        if (accept && (f == 38 || f == 39)) ImGui::GetIO().AddKeyEvent(ImGuiKey_Tab, f == 38);
    }
    // Görsel doğrulama: zaman çizelgesi yerleşim oturduktan sonra da öne gelsin.
    static const bool envAnimFocus = [] {
        const char* focus = std::getenv("MYENGINE_EDITOR_FOCUS");
        return focus && std::string(focus) == "animation";
    }();
    if (envAnimFocus && ImGui::GetFrameCount() == 10) m_focusAnimationPanel = true;
    // Görsel doğrulama: oynatma başlayınca dock sekmeleri değişir; profiler sonra öne gelir.
    static const bool envPlayProfiler = [] {
        const char* focus = std::getenv("MYENGINE_EDITOR_FOCUS");
        return focus && std::string(focus) == "play-profiler";
    }();
    if (envPlayProfiler && ImGui::GetFrameCount() == 60) m_focusProfilerPanel = true;
    // Görsel doğrulama: _FOCUS=add-component (seçili nesnenin "Bileşen ekle" menüsü).
    static const bool envAddComponent = [] {
        const char* focus = std::getenv("MYENGINE_EDITOR_FOCUS");
        return focus && std::string(focus) == "add-component";
    }();
    if (envAddComponent && ImGui::GetFrameCount() == 30)
        m_inspector.openAddComponentMenu(std::getenv("MYENGINE_EDITOR_ADD_FILTER"));
    // Görsel doğrulama: _FOCUS=quick-open | find-files (arama metni _ADD_FILTER).
    if (ImGui::GetFrameCount() == 30)
        if (const char* focus = std::getenv("MYENGINE_EDITOR_FOCUS")) {
            const char* text = std::getenv("MYENGINE_EDITOR_ADD_FILTER");
            if (std::strcmp(focus, "quick-open") == 0) m_openQuickOpen = true;
            if (std::strcmp(focus, "theme-editor") == 0) openThemeEditor();
            if (std::strcmp(focus, "shader-gallery") == 0) m_inspector.openShaderGallery();
            if (std::strcmp(focus, "table") == 0 && text && m_hasProject)   // _FOCUS=table (CSV _ADD_FILTER)
                m_translationTable.open((std::filesystem::path(m_projectRoot) / std::filesystem::u8path(text)).u8string());
            // _FOCUS=asset-rename | asset-delete | asset-select (dosya _ADD_FILTER, köke göreli).
            if (std::strncmp(focus, "asset-", 6) == 0 && text && m_hasProject &&
                m_assets.reveal(std::filesystem::path(m_projectRoot) / std::filesystem::u8path(text))) {
                if (std::strcmp(focus, "asset-rename") == 0) m_assets.beginRename();
                if (std::strcmp(focus, "asset-delete") == 0) m_assets.beginDelete();
            }
            if (std::strcmp(focus, "code-find") == 0 && text) m_code.openFind(text);
            if (std::strcmp(focus, "find-files") == 0 && text && m_hasProject) {
                m_showFindInFiles = true;
                std::snprintf(m_findFilesQuery, sizeof(m_findFilesQuery), "%s", text);
                m_findFilesHits = TextSearch::searchFiles(std::filesystem::path(m_projectRoot), text, false);
                m_findFilesDone = text;
            }
        }
    if (ImGui::GetFrameCount() == 31)   // açıldıktan sonra arama kutusuna
        if (const char* focus = std::getenv("MYENGINE_EDITOR_FOCUS"); focus && std::strcmp(focus, "quick-open") == 0)
            if (const char* text = std::getenv("MYENGINE_EDITOR_ADD_FILTER"))
                std::snprintf(m_quickFilter, sizeof(m_quickFilter), "%s", text);
    // Görsel doğrulama: _ACTIONS="edit.duplicate,edit.undo,..." eylemleri 50. kareden
    // başlayarak onar kare arayla sırayla çalıştırır.
    if (const char* list = std::getenv("MYENGINE_EDITOR_ACTIONS"); list && ImGui::GetFrameCount() >= 50 &&
        ImGui::GetFrameCount() % 10 == 0) {
        std::string ids = list;
        const int index = (ImGui::GetFrameCount() - 50) / 10;
        for (int i = 0; i < index && !ids.empty(); ++i) {
            const std::size_t comma = ids.find(',');
            ids = comma == std::string::npos ? std::string() : ids.substr(comma + 1);
        }
        if (!ids.empty()) m_actions.run(ids.substr(0, ids.find(',')));
    }
    // Görsel doğrulama: _CLICK="x,y" (pencere noktası) 60. karede sol tık basılır,
    // 61. karede bırakılır (tek tıkla düzenleme gibi fare davranışları için).
    if (const int f = ImGui::GetFrameCount(); f == 60 || f == 61)
        if (const char* click = std::getenv("MYENGINE_EDITOR_CLICK")) {
            float x = 0.f, y = 0.f;
            if (std::sscanf(click, "%f,%f", &x, &y) == 2) {
                ImGui::GetIO().AddMousePosEvent(x, y);
                ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, f == 60);
            }
        }
    // Görsel doğrulama: _GUIDES="v:0,h:-120" 20. karede kılavuz ekler (diske yazılmaz).
    if (ImGui::GetFrameCount() == 20 && m_hasProject)
        if (const char* list = std::getenv("MYENGINE_EDITOR_GUIDES")) {
            std::string spec = list;
            for (std::size_t at = 0; at < spec.size();) {
                const std::size_t comma = std::min(spec.find(',', at), spec.size());
                const std::string item = spec.substr(at, comma - at);
                if (item.size() > 2 && item[1] == ':')
                    sceneGuides().push_back({ item[0] == 'v', std::strtof(item.c_str() + 2, nullptr) });
                at = comma + 1;
            }
        }
    // Görsel doğrulama: _REMOTE_SELECT="Ad" → ayrı penceredeki oyunda o nesne izlenir.
    if (const char* name = std::getenv("MYENGINE_EDITOR_REMOTE_SELECT");
        name && m_debugClient.connected() && m_debugClient.watched < 0)
        for (const DebugClient::Item& item : m_debugClient.items)
            if (item.name == name) {
                m_debugClient.watch(item.id);
                break;
            }
    // Görsel doğrulama: _FOCUS=history → Geçmiş paneli 10. karede açılır.
    if (ImGui::GetFrameCount() == 10) {
        if (const char* focus = std::getenv("MYENGINE_EDITOR_FOCUS"); focus && std::strcmp(focus, "history") == 0) {
            m_showHistory = true;
            m_focusRequest = "Geçmiş";
        } else if (focus && std::strncmp(focus, "animtree", 8) == 0) {   // _FOCUS=animtree[:s1|:t0]: durum makinesi
            m_focusAnimTree = true;
            if (focus[8] == ':' && (focus[9] == 's' || focus[9] == 't'))
                m_animTree.selectForTest(focus[9] == 's' ? std::atoi(focus + 10) : -1, focus[9] == 't' ? std::atoi(focus + 10) : -1);
        }
    }
    // Görsel doğrulama: _ASSET_MOVE="eski|yeni" (köke göreli) 40. karede taşır.
    if (ImGui::GetFrameCount() == 40 && m_hasProject)
        if (const char* spec = std::getenv("MYENGINE_EDITOR_ASSET_MOVE"); spec && std::strchr(spec, '|')) {
            const std::string text = spec;
            const std::size_t bar = text.find('|');
            const std::filesystem::path root(m_projectRoot);
            m_assets.moveAsset(root / std::filesystem::u8path(text.substr(0, bar)),
                               root / std::filesystem::u8path(text.substr(bar + 1)), true);
        }
    // Görsel doğrulama: _SLICE=<görsel> 30. karede dilimleyiciyi açar (yeni nesne için).
    if (ImGui::GetFrameCount() == 30 && m_editScene)
        if (const char* sheet = std::getenv("MYENGINE_EDITOR_SLICE"); sheet && sheet[0])
            m_slicer.open(*m_editScene, sheet, entt::null);
    // Görsel doğrulama: _POINT=N seçili nesnenin N. noktasını seçer (tutamaçlar görünür).
    if (ImGui::GetFrameCount() == 30)
        if (const char* point = std::getenv("MYENGINE_EDITOR_POINT"); point && point[0]) {
            m_pointEntity = m_selected;
            m_pointSelected = std::atoi(point);
        }
    // Görsel doğrulama: _OPEN_PROJECT=<kök> 30. karede başka projeyi açar (güven sorusu).
    if (ImGui::GetFrameCount() == 30)
        if (const char* other = std::getenv("MYENGINE_EDITOR_OPEN_PROJECT"); other && other[0]) {
            std::string error;
            if (!openProject(other, error)) m_status = "Proje açılamadı: " + error;
        }
    // Görsel doğrulama: _FOCUS=tab-N → 25. karede N. sahne sekmesine geçilir.
    if (ImGui::GetFrameCount() == 25)
        if (const char* focus = std::getenv("MYENGINE_EDITOR_FOCUS"); focus && std::strncmp(focus, "tab-", 4) == 0)
            switchSceneTab(std::atoi(focus + 4));
    // Görsel doğrulama: _SELECT seçimi script'ler derlendikten sonra da yinelenir
    // (açılırken pencereye denk gelen bir tıklama seçimi değiştirmiş olabilir).
    if (const char* pick = std::getenv("MYENGINE_EDITOR_SELECT");
        pick && pick[0] && m_editScene && ImGui::GetFrameCount() % 300 == 0 && !m_playing)
        selectByNames(pick);
    // Görsel doğrulama: _FOCUS=settings[-general|-display|-input|-physics|-audio|-editor]
    static const std::string envSettings = [] {
        const char* focus = std::getenv("MYENGINE_EDITOR_FOCUS");
        const std::string f = focus ? focus : "";
        return f.rfind("settings", 0) == 0 ? f : std::string();
    }();
    if (!envSettings.empty() && ImGui::GetFrameCount() == 12) {
        using P = SettingsWindow::Page;
        P page = P::General;
        if (envSettings == "settings-display") page = P::Display;
        else if (envSettings == "settings-input") page = P::Input;
        else if (envSettings == "settings-physics") page = P::Physics;
        else if (envSettings == "settings-audio") page = P::Audio;
        else if (envSettings == "settings-editor") page = P::EditorRendering;
        else if (envSettings == "settings-shortcuts") page = P::Shortcuts;
        openSettings(page);
    }

    // F5 oynat/durdur, F6 duraklat/sürdür, F7 tek kare: oyun görünümü odaktayken
    // de çalışsın diye motorun girdisinden okunur (eylemler: EditorAppActions).
    // NOT: ESC oyunundur (duraklatma menüsü vb.); Oynat'tan çıkış F5 ya da
    // araç çubuğundaki Durdur ile yapılır.
    if (Input::isKeyPressed(SDLK_F5)) m_actions.run("play.toggle");
    if (Input::isKeyPressed(SDLK_F6)) m_actions.run("play.pause");
    if (Input::isKeyPressed(SDLK_F7)) m_actions.run("play.step");

    // v3.5: Duraklatma — bayrak Application::run'daki sahne güncellemesini keser.
    // Kare-kare: duraklatılmışken Step, sahneyi SABİT 1/60 sn ilerletir
    // (deterministik hata ayıklama — "şu çarpışma tam hangi karede oluyor?").
    m_scenePaused = m_playing && m_paused;
    if (m_playSession) m_playSession->setPaused(m_scenePaused);   // ses de donar
    if (m_playing && m_paused && m_stepOnce) {
        if (auto* cur = SceneManager::getCurrent())
            cur->onUpdate(1.f / 60.f);
        m_stepOnce = false;
    }

}

// ImGui kısayolları yalnızca NewFrame() ile Render() arasında sorgulanabilir.
// Eski onUpdate yolu bir önceki frame'in IO durumunu okuyordu ve debug ImGui'de
// assertion üretebiliyordu.
void EditorApp::handleEditorShortcuts() {
    // Bütün klavye kısayolları eylem kaydındadır (Editor/App/EditorAppActions.cpp).
    m_actions.handleShortcuts();
}

// ════════════════════════════════════════════════════════════════════════════
//  Render — FBO'ya sahne + ImGui arayüzü
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::onRender() {
    // Açık proje yokken (ya da Proje Yöneticisi açıkken) yalnız açılış ekranı.
    if (m_showProjectManager) {
        GraphicsDevice* dev = m_window.getDevice();
        if (dev) {
            dev->bindRenderTarget(kDefaultRenderTarget);
            dev->setViewport(0, 0, m_window.getDrawableWidth(), m_window.getDrawableHeight());
        }
        applyPendingCodeFont();
        ImGuiBackend::newFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();
        EditorAnim::newFrame();
        m_projectManager.draw(m_hasProject);
        drawTrustPopup();
        drawQuitConfirmPopup();
        ImGui::Render();
        ImGuiBackend::render(ImGui::GetDrawData());
        return;
    }

    Scene* active = m_playing ? SceneManager::getCurrent() : m_editScene.get();

    // Dock'ta arkada kalan sahne sekmeleri CPU/GPU maliyeti üretmemeli.
    if (!m_playing && m_particlePreview && m_editScene &&
        (m_viewportVisible || m_gameViewVisible))
        ParticleSystem::update(*m_editScene, getDeltaTime(), /*onlyPreview=*/true);

    // ── 1) Aktif sahneyi framebuffer'a çiz ──────────────────────────────
    // vw/vh mantıksal (ImGui) boyuttur ve kamera/izdüşüm onunla kurulur;
    // hedef doku ise ekranın piksel yoğunluğunda (Retina'da 2×) açılır:
    // görüntü alanı yarım çözünürlükte bulanık çizilmez.
    int vw = std::max(1, (int)m_viewportSize.x);
    int vh = std::max(1, (int)m_viewportSize.y);
    const float pixelScale = m_window.getWidth() > 0
        ? std::clamp(static_cast<float>(m_window.getDrawableWidth()) / m_window.getWidth(), 1.f, 4.f)
        : 1.f;
    auto pixels = [pixelScale](int logical) {
        return std::max(1, static_cast<int>(std::lround(logical * pixelScale)));
    };
    if (m_viewportVisible) {
    m_fbo.resize(pixels(vw), pixels(vh));

    m_fbo.bind();
    // Oynarken oyunun gerçek arka planı (üst katmanda alttaki sahnenin);
    // düzenlerken editörün zemini.
    const std::vector<Scene*> visible = m_playing ? SceneManager::visibleScenes() : std::vector<Scene*>{};
    if (!visible.empty()) {
        const glm::vec4 bg = visible.front()->settings().environment.background;
        Renderer2D::clear(bg.r, bg.g, bg.b, bg.a);
    } else {
        Renderer2D::clear(0.10f, 0.11f, 0.14f, 1.f);
    }

    if (m_playing) {
        m_playLayout = renderGameScaled(vw, vh);
        SceneRenderer::drawFadeOverlay(SceneManager::transitionAlpha());
    } else if (active) {
        // ── Edit modu: animasyonlu sprite'ların ÖNİZLEME karesini ayarla ──
        // Edit modunda sahne onUpdate çalışmaz (fizik/script dursun diye), bu yüzden
        // SpriteAnimation sistemi UV hesaplamaz. Sonuç: spritesheet'li sprite'lar
        // (coin, karakter) tüm sheet'i tek quad'a sıkıştırıp "çizgi çizgi" görünür.
        // Burada her animasyonlu sprite için currentFrame'in UV'sini hesaplayıp
        // statik bir önizleme veriyoruz (kutular gibi tek-doku sprite'lar etkilenmez).
        {
            auto& reg = m_editScene->getRegistry();
            reg.view<SpriteAnimationComponent, SpriteComponent>().each(
                [](auto& anim, auto& sprite) {
                    if (anim.columns < 1 || anim.rows < 1) return;
                    if (!anim.activeClip() && anim.frameCount <= 1) return;
                    SpriteAnimationSystem::syncSheetSize(anim, sprite);
                    anim.frameUV(anim.displayFrame(), sprite.uvOffset, sprite.uvSize);
                });
        }

        glm::mat4 vp = editorViewProj((float)vw, (float)vh);
        m_lastEditVP = vp;

        // Gradient arka plan (tema rengine uygun) — sahneden ÖNCE, en arkada.
        // Kendi beginScene/endScene'inde: renderSceneTo kendi batch'ini açıp kapatır,
        // bu yüzden gradient'i onun DIŞINDA, ayrı bir flush'ta çizmeliyiz.
        if (m_showGradient) {
            Renderer2D::beginScene(vp);
            drawGradientBackground((float)vw, (float)vh);
            Renderer2D::endScene();
        }

        renderSceneTo(active, vw, vh, &vp, m_previewParallax);

        // Overlay: grid + seçim çerçevesi (aynı VP ile)
        Renderer2D::beginScene(vp);
        if (m_showGrid) {
            // Izgara kenetleme adımını gösterir (çizgiler nesnelerin oturduğu
            // yerlerdir); uzaklaşınca çizgiler sıklaşmasın diye adım katlanır.
            float G = (m_snap && m_snapMove > 0.f) ? m_snapMove : 64.f;
            while (G * m_zoom < 12.f) G *= 2.f;
            float left = m_camPos.x - (vw * 0.5f) / m_zoom;
            float right = m_camPos.x + (vw * 0.5f) / m_zoom;
            float bot = m_camPos.y - (vh * 0.5f) / m_zoom;
            float top = m_camPos.y + (vh * 0.5f) / m_zoom;
            float x0 = std::floor(left / G) * G;
            float y0 = std::floor(bot / G) * G;
            // Açık temada ızgara koyu, koyu temalarda açık çizilir.
            const float ink = EditorTheme::pal().light ? 0.f : 1.f;
            glm::vec4 cGrid = { ink, ink, ink, 0.07f };
            glm::vec4 cAxis = { ink, ink, ink, 0.24f };
            for (float x = x0; x <= right; x += G)
                DebugDraw::drawLine({ x, bot }, { x, top },
                    std::abs(x) < 0.5f ? cAxis : cGrid, 1.f);
            for (float y = y0; y <= top; y += G)
                DebugDraw::drawLine({ left, y }, { right, y },
                    std::abs(y) < 0.5f ? cAxis : cGrid, 1.f);
        }
        // v3: primary oyun kamerasının göreceği çerçeve (beyaz, ince)
        if (m_showCamPreview) {
            auto camEnt = m_editScene->getPrimaryCamera();
            if (camEnt != entt::null) {
                auto& reg = m_editScene->getRegistry();
                auto& cam = reg.get<CameraComponent>(camEnt);
                auto& ct  = reg.get<TransformComponent>(camEnt);
                // Oyunun taban çözünürlüğü (ekran ölçeklemede kameranın gördüğü alan;
                // kapalıyken oyun penceresinin açılış boyutu).
                const ScreenScaling& screen = Application::screenScaling();
                float gw = static_cast<float>(screen.baseWidth)  / std::max(cam.zoom, 0.01f);
                float gh = static_cast<float>(screen.baseHeight) / std::max(cam.zoom, 0.01f);
                const ImVec4 a = EditorTheme::pal().accent;
                const glm::vec2 camWorld = Hierarchy::world(reg, camEnt).position;
                (void)ct;
                DebugDraw::drawRect(camWorld, { gw, gh },
                    0.f, { a.x, a.y, a.z, 0.55f }, 1.5f / m_zoom);
                // Takipteki ölü bölge: hedef bu kutunun içinde kaldıkça kamera durur.
                if (!cam.followTag.empty() && (cam.deadZone.x > 0.f || cam.deadZone.y > 0.f))
                    DebugDraw::drawRect(camWorld, cam.deadZone * 2.f, 0.f, { a.x, a.y, a.z, 0.35f }, 1.f / m_zoom);
            }
        }

        // Işık engelleyicilerin çokgenleri ve seçili ışığın erişim çemberi
        // (Godot editörü gibi): ışıklar oyunda görünmez, burada görünür.
        {
            auto& reg = m_editScene->getRegistry();
            const float px = 1.f / m_zoom;
            reg.view<TransformComponent, LightOccluder2DComponent>().each(
                [&](entt::entity e, const TransformComponent&, const LightOccluder2DComponent& o) {
                    const size_t n = o.points.size();
                    if (n < 2) return;
                    const Hierarchy::World w = Hierarchy::world(reg, e);
                    const glm::vec4 col = e == m_selected ? glm::vec4(1.f, 0.78f, 0.25f, 0.95f)
                                                          : glm::vec4(1.f, 0.78f, 0.25f, 0.45f);
                    const size_t edges = o.closed && n > 2 ? n : n - 1;
                    for (size_t i = 0; i < edges; ++i)
                        DebugDraw::drawLine(w.apply(o.points[i]), w.apply(o.points[(i + 1) % n]),
                                            col, 1.5f * px);
                });
            if (m_selected != entt::null && reg.valid(m_selected)) {
                if (const auto* l = reg.try_get<Light2DComponent>(m_selected)) {
                    const glm::vec2 c = Hierarchy::world(reg, m_selected).position;
                    DebugDraw::drawCircle(c, l->radius, glm::vec4(l->color, 0.7f), 1.5f * px, 64);
                }
                // Taşınabilir yol bulma engeli: kapattığı alan.
                if (const auto* ob = reg.try_get<NavigationObstacleComponent>(m_selected)) {
                    const Hierarchy::World w = Hierarchy::world(reg, m_selected);
                    const glm::vec4 col(1.f, 0.45f, 0.35f, 0.85f);
                    const glm::vec2 scale{ glm::length(w.axisX), glm::length(w.axisY) };
                    if (ob->radius > 0.f)
                        DebugDraw::drawCircle(w.position, ob->radius * std::max(scale.x, scale.y), col, 1.5f * px, 64);
                    else
                        DebugDraw::drawRect(w.position, ob->size * scale, 0.f, col, 1.5f * px);
                }
                // Konumsal sesin duyulma alanı: iç çember tam düzey, dış çemberde sessiz.
                if (const auto* a = reg.try_get<AudioSourceComponent>(m_selected); a && a->positional) {
                    const glm::vec2 c = Hierarchy::world(reg, m_selected).position;
                    const glm::vec4 col(0.45f, 0.8f, 1.f, 0.85f);
                    if (a->minDistance > 0.f) DebugDraw::drawCircle(c, a->minDistance, col, 1.5f * px, 64);
                    DebugDraw::drawCircle(c, a->maxDistance, glm::vec4(col.r, col.g, col.b, 0.4f), 1.5f * px, 96);
                }
            }
        }

        // Seçim çerçevesi arayüzde (drawViewport) çizilir; burada yalnız
        // transform tutamaçları (Q/W/E/R) sahneyle aynı VP'de çizilir.
        if (m_selected != entt::null && m_editScene->getRegistry().valid(m_selected)) {
            auto& reg = m_editScene->getRegistry();
            if (reg.all_of<TransformComponent>(m_selected) && !isScreenSpace(reg, m_selected))
                m_gizmo.draw(worldProxy(reg, m_selected), gizmoHalfSize(reg, m_selected), m_zoom);
        }
        Renderer2D::endScene();
    }
    m_fbo.unbind();
    }

    // ── v3.5: Oyun Önizleme — primary kameranın gördüğü kare ─────────────
    // Panel boyutu = "oyuncunun çözünürlüğü": panel neyse oyuncu onu görür.
    // Play modunda ana viewport zaten oyunu gösterdiğinden yalnız EDIT'te çizilir.
    if (m_showGameView && m_gameViewVisible && !m_playing && m_editScene &&
        m_editScene->getPrimaryCamera() != entt::null) {
        int gw = std::max(8, (int)m_gameViewSize.x);
        int gh = std::max(8, (int)m_gameViewSize.y);
        m_gameFbo.resize(pixels(gw), pixels(gh));
        m_gameFbo.bind();
        const glm::vec4 bg = m_editScene->settings().environment.background;
        Renderer2D::clear(bg.r, bg.g, bg.b, bg.a);
        m_previewLayout = renderSceneScaled(m_editScene.get(), gw, gh);   // ana kamera, ekran ölçeklemeli
        m_gameFbo.unbind();
    }
    // ImGui pencerenin tamamına çizer: hedefi backbuffer'a geri al.
    GraphicsDevice* dev = m_window.getDevice();
    if (dev) {
        dev->bindRenderTarget(kDefaultRenderTarget);
        dev->setViewport(0, 0, m_window.getDrawableWidth(),
                         m_window.getDrawableHeight());
    }

    // ── 2) ImGui arayüzü ────────────────────────────────────────────────
    // Font atlasına yeni bir font eklemek kare ORTASINDA yapılamaz; kullanıcının
    // font seçimi burada, kare açılmadan önce uygulanır.
    applyPendingCodeFont();
    ImGuiBackend::newFrame();
    ImGui_ImplSDL2_NewFrame();
    driveTilePaintCheck();   // backend'in fare konumundan sonra: onu ezer
    ImGui::NewFrame();
    // Animasyon durumlarını ilerlet (yumuşak hover/seçim geçişleri).
    EditorAnim::newFrame();
    handleEditorShortcuts();

    // ── v3.5 Host penceresi: menü + ARAÇ ÇUBUĞU + dock + DURUM ÇUBUĞU ───
    {
        ImGuiViewport* mvp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(mvp->WorkPos);
        ImGui::SetNextWindowSize(mvp->WorkSize);
        ImGui::SetNextWindowViewport(mvp->ID);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        // Uygulama zemini: başlık, etkinlik ve durum çubukları ile kartlar
        // (paneller) arasındaki boşluklar bu renktedir.
        ImGui::PushStyleColor(ImGuiCol_WindowBg, EditorTheme::pal().canvas);
        ImGui::Begin("##EditorHost", nullptr,
            ImGuiWindowFlags_NoDocking |
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(3);
    }

    drawToolbar();   // tek satırlık başlık: menüler · oynatma · sahne · kaydet
    drawRestrictedBanner();

    // Durum çubuğu yüksekliği font/tema boşluklarına göre türetilir; sabit
    // bir sayı font büyüyünce metni kırpardı.
    // Rozetlerin (yazı + 6 px) üstünde ve altında nefes payı kalsın.
    const float kStatusH = ImGui::GetTextLineHeight() + 20.f;
    unsigned int dockId = ImGui::GetID("EditorDockspace");
    ImGuiDockNode* existingDock = ImGui::DockBuilderGetNode(dockId);
    const bool hasSavedLayout = existingDock &&
        (existingDock->IsSplitNode() || existingDock->Windows.Size > 0);
    // Eski sürümlerde EDIT/PLAY iki ayrı pencere kimliğiydi. Bir kez yeni
    // sabit kimliğe geçirerek Play'e basınca viewport'un dock değiştirmesini
    // ve eski imgui.ini düzeninin onu yüzer bırakmasını önleriz.
    const bool hasStableViewport =
        ImGui::FindWindowSettingsByID(ImHashStr("Viewport###Viewport")) != nullptr;
    if (m_resetLayout ||
        (m_firstFrame && (!hasSavedLayout || !hasStableViewport))) {
        setupDockLayout(dockId);
        m_resetLayout = false;
    }
    m_firstFrame = false;
    // Solda dikey etkinlik çubuğu, sağında dock alanı.
    drawActivityBar(kStatusH);
    ImGui::SameLine(0.f, 0.f);

    // Sekme çubuklarındaki pencere menüsü (▼) ve düğüm kapatma çarpısı
    // gizlenir: sekme başına tek bir, gerektiğinde görünen çarpı yeter.
    ImGui::DockSpace(dockId, ImVec2(0.f, -kStatusH),
                     ImGuiDockNodeFlags_PassthruCentralNode |
                     ImGuiDockNodeFlags_NoWindowMenuButton |
                     ImGuiDockNodeFlags_NoCloseButton);

    drawStatusBar();
    ImGui::End();   // ##EditorHost
    Scene* uiScene = m_playing ? SceneManager::getCurrent() : m_editScene.get();

    // Bir panele odaklanma isteği o paneli AÇMAYI da kapsar. Sıra önemlidir:
    // SetWindowFocus kapalı (bu kare hiç çizilmemiş) bir pencereye giderse
    // hiçbir şey olmaz, bu yüzden bayraklar çizimlerden ÖNCE açılır.
    if (m_focusCodePanel)     m_showCode     = true;
    if (m_focusProfilerPanel) m_showProfiler = true;

    // Ana paneller: her zaman çizilir, sekmelerinde kapatma çarpısı yoktur.
    bool structural = false;                     // hiyerarşi oluştur/sil/çoğalt
    m_hierarchy.spawnPosition = m_camPos;        // yeni nesne görünen alanın ortasında
    m_hierarchy.onOpenPrefab = [this](const std::string& source) { openPrefab(source); };
    m_inspector.onOpenPrefab = [this](const std::string& source) { openPrefab(source); };
    m_inspector.onOpenAnimation = [this] { m_focusAnimationPanel = true; };
    m_inspector.onOpenAnimationTree = [this] { m_focusAnimTree = true; };
    m_inspector.onOpenSlicer = [this](entt::entity e) {
        auto& reg = m_editScene->getRegistry();
        const auto* sprite = reg.valid(e) ? reg.try_get<SpriteComponent>(e) : nullptr;
        if (!sprite || sprite->texturePath.empty()) { m_status = "Önce Sprite'a bir görsel verin."; return; }
        m_slicer.open(*m_editScene, sprite->texturePath, e);
    };
    m_inspector.onEditLayers = [this] { openSettings(SettingsWindow::Page::Physics); };
    m_inspector.onNewScript = (m_hasProject && !m_playing)
        ? std::function<void()>([this] { createScriptForSelected(); }) : std::function<void()>();
    m_inspector.onOpenScript = m_hasProject
        ? std::function<void(const std::string&)>([this](const std::string& n) { openScriptSource(n); })
        : std::function<void(const std::string&)>();
    m_inspector.onOpenText = [this](const std::string& p) {
        m_code.openFile(p);
        m_showCode = true;
        m_focusCodePanel = true;
    };
    m_inspector.onUnpackPrefab = [this](entt::entity e) {
        if (!m_playing && m_editScene && SceneSerializer::unpackPrefab(*m_editScene, e)) {
            pushHistory(/*force=*/true);
            m_status = "Prefab bağlantısı koparıldı: içi artık düzenlenebilir";
        }
    };
    m_hierarchy.runtimeScene = m_playing;
    if (uiScene) m_selection.sync(m_selected, uiScene->getRegistry());
    m_hierarchy.draw(uiScene, m_selected, &structural, &m_selection);
    if (uiScene) m_selection.sync(m_selected, uiScene->getRegistry());
    if (structural && !m_playing) pushHistory();

    // Seçim yokken Inspector sahnenin kendisini gösterir.
    {
        SceneInspectorInfo info;
        std::string file = relativeToProject(
            m_playing ? SceneManager::currentScenePath() : m_scenePath);
        const std::string playPrefix = std::string(kPlayTempDir) + "/";
        if (file.rfind(playPrefix, 0) == 0) file = file.substr(playPrefix.size());
        info.file = file;
        info.isStartScene = !file.empty() && file == m_startScene;
        info.dirty = m_dirty && !m_playing;
        info.editable = !m_playing;
        info.makeStartScene = [this] { makeStartScene(); };
        info.addCamera = [this] {
            if (!m_editScene) return;
            m_selected = EntityTemplates::create(*m_editScene, EntityTemplates::Kind::Camera,
                                                 m_camPos);
            pushHistory();
        };
        m_inspector.draw(uiScene, m_selected, &info, &m_selection);
    }
    drawViewport();
    m_assets.draw();
    if (m_focusProjectPanel) {
        ImGui::SetWindowFocus("Proje");
        m_focusProjectPanel = false;
    }
    if (m_showCode) m_code.draw(&m_showCode);
    if (m_focusCodePanel) {
        ImGui::SetWindowFocus("Kod Editörü");
        m_focusCodePanel = false;
    }
    if (m_showConsole) m_console.draw(&m_showConsole);
    if (m_focusAnimationPanel) m_showAnimation = true;
    m_animation.onChanged = [this] { if (!m_playing) pushHistory(/*force=*/true); };
    if (m_showAnimation) {
        m_animation.draw(uiScene, m_selected, m_playing, &m_showAnimation);
        if (!m_showAnimation) m_animation.endPreview(m_editScene.get());   // panel kapandı
    }
    if (m_focusAnimationPanel) {
        ImGui::SetWindowFocus("Animasyon");
        m_focusAnimationPanel = false;
    }
    if (!m_playing) {
        entt::entity created = entt::null;
        if (m_slicer.draw(m_editScene.get(), m_camPos, &created)) {
            if (created != entt::null) m_selected = created;
            pushHistory();
        }
    }
    if (m_focusAnimTree) m_showAnimTree = true;
    if (m_showAnimTree) {
        // Eski yerleşimlerde (ini'de yok) ilk açılışta Sahne görünümünün yanına: grafik geniş alan ister.
        if (const ImGuiWindow* viewport = ImGui::FindWindowByName("Sahne###Viewport"); viewport && viewport->DockId)
            ImGui::SetNextWindowDockID(viewport->DockId, ImGuiCond_FirstUseEver);
        if (m_animTree.draw(uiScene, m_selected, m_playing, &m_showAnimTree) && !m_playing) pushHistory();
    }
    if (m_focusAnimTree) {
        ImGui::SetWindowFocus("Durum Makinesi");
        m_focusAnimTree = false;
    }
    m_profiler.stressActionsEnabled = !m_playing;
    if (m_showProfiler) m_profiler.draw(&m_showProfiler);
    if (m_focusProfilerPanel) {
        ImGui::SetWindowFocus("Profiler");
        m_focusProfilerPanel = false;
    }
    if (m_showTiles && m_tiles.draw(uiScene, m_selected, &m_showTiles) && !m_playing)
        pushHistory();                            // boyut/temizle → geçmiş
    m_translationTable.draw();
    if (m_themeEditor.draw()) {
        if (m_theme == EditorTheme::Id::Custom) EditorTheme::Apply(m_theme);
        m_customThemeDirty = true;
    }
    if (m_customThemeDirty && !ImGui::IsAnyItemActive()) {   // sürüklerken her kare yazılmaz
        m_customThemeDirty = false;
        if (const std::filesystem::path prefs = editorPreferencesPath();
            !prefs.empty() && !std::getenv("MYENGINE_EDITOR_NO_PERSIST"))
            FileUtil::writeFileAtomically(prefs.parent_path() / "custom_theme.json", ThemeEditorPanel::toJson() + "\n");
    }
    m_debugClient.update();
    if (m_showRemote) {
        if (const ImGuiWindow* console = ImGui::FindWindowByName("Konsol"); console && console->DockId)
            ImGui::SetNextWindowDockID(console->DockId, ImGuiCond_FirstUseEver);
        m_remotePanel.draw(m_debugClient, &m_showRemote);
    }
    if (m_showHistory) {
        // Eski yerleşimlerde (ini'de yok) ilk açılışta Inspector'ın yanına.
        if (const ImGuiWindow* inspector = ImGui::FindWindowByName("Inspector"); inspector && inspector->DockId)
            ImGui::SetNextWindowDockID(inspector->DockId, ImGuiCond_FirstUseEver);
        const int step = m_historyPanel.draw(m_history, &m_showHistory, !m_playing);
        if (step >= 0) jumpHistory(step);
    }

    drawGameView();
    if (m_focusViewportPanel) {
        ImGui::SetWindowFocus("Sahne###Viewport");
        m_focusViewportPanel = false;
    }
    if (m_focusRequest) {
        ImGui::SetWindowFocus(m_focusRequest);
        m_focusRequest = nullptr;
    }
    drawImportTilemapPopup();
    drawSceneSwitchPopup();
    drawCloseTabPopup();
    drawInstallCompilerPopup();
    drawSaveAsPopup();
    drawNewScenePopup();
    drawExportPopup();
    m_settings.draw();
    drawCommandPalette();
    drawQuickOpen();
    drawFindInFiles();
    drawSceneChangedPopup();
    drawAboutPopup();
    drawQuitConfirmPopup();
    drawRecoverPopup();
    drawTrustPopup();

    // v3: profiler örneği (bu frame'in ölçümleri)
    {
        auto st = Renderer2D::getStats();
        m_profiler.push(getFrameTimeMS(), (float)st.drawCalls,
                        (float)st.quadCount, (float)Application::lastCulled(),
                        st.sceneCpuMs, st.flushQuadFull, st.flushTextureFull);
        // GPU süresi ve tahmini bellek (C2.9); doku listesi yarım saniyede bir.
        if (GraphicsDevice* device = RHI::device()) {
            m_profiler.pushGpu(device->lastGpuFrameMs(), RHI::backendName(device->backend()));
            if (ImGui::GetFrameCount() % 30 == 0) {
                const GraphicsDevice::ResourceStats rs = device->resourceStats();
                ProfilerPanel::MemoryInfo memory;
                memory.textures = rs.textures;
                memory.textureMB = static_cast<double>(rs.textureBytes) / (1024.0 * 1024.0);
                memory.targets = rs.targets;
                memory.targetMB = static_cast<double>(rs.targetBytes) / (1024.0 * 1024.0);
                for (const AssetManager::TextureInfo& t : AssetManager::textureList(6))
                    memory.largest.push_back({ t.path, { t.width, t.height } });
                m_profiler.setMemory(std::move(memory));
            }
        }
        // Oynayan sahnenin sistem süreleri (SystemPipeline).
        std::vector<std::pair<std::string, float>> systems;
        if (Scene* playing = m_playing ? SceneManager::getCurrent() : nullptr)
            for (const auto& stage : playing->systems().stages())
                systems.emplace_back(stage.name, stage.lastMs);
        m_profiler.setSystems(systems);
    }

    // v3: Inspector/menü etkileşimi BİTTİĞİNDE sahneyi geçmişe kaydet.
    // (push, içerik aynıysa kayıt atmaz — boşa tıklamalar geçmişi kirletmez.)
    // Sahneyi değiştiremeyen panellerdeki etkileşim (kod editöründe yazmak,
    // konsol, proje paneli, profiler) bütün sahneyi yeniden serileştirmez.
    if (!m_playing) {
        const bool uiActive = ImGui::IsAnyItemActive();
        if (uiActive && !m_wasUsingUI) {
            const ImGuiWindow* w = ImGui::GetCurrentContext()->ActiveIdWindow;
            const char* root = (w && w->RootWindow) ? w->RootWindow->Name : "";
            static const char* const kNonScene[] = { "Kod Editörü", "Konsol", "Proje",
                                                     "Profiler", kGameViewWindow };
            m_uiTouchesScene = std::none_of(std::begin(kNonScene), std::end(kNonScene),
                [root](const char* name) { return std::strcmp(root, name) == 0; });
        }
        if (m_wasUsingUI && !uiActive && m_uiTouchesScene) pushHistory();
        m_wasUsingUI = uiActive;
    }

    // Kod editörü görünüm ayarları diske yazılır — ama kullanıcı punto
    // kaydırıcısını sürüklerken her kare dosya yazmamak için etkileşim
    // bitene kadar beklenir.
    if (m_code.theme() != m_lastCodeTheme) {
        m_lastCodeTheme = m_code.theme();
        m_prefsDirty = true;
    }
    // Sahne görünümü ayarları (araç kutusu, Görünüm listesi) değişince yazılır.
    if (const std::array<float, 6> view = { float(m_snap), m_snapMove, m_snapAngle, float(m_showGrid),
                                            float(m_showRulers), float(m_snapObjects) };
        view != m_lastViewPrefs) {
        if (ImGui::GetFrameCount() > 1) m_prefsDirty = true;
        m_lastViewPrefs = view;
    }
    if (m_prefsDirty && !ImGui::IsAnyItemActive()) {
        persistEditorPreferences();
        m_prefsDirty = false;
    }

    ImGui::Render();
    if (m_window.getDevice())
        ImGuiBackend::render(ImGui::GetDrawData());
}

// Görsel doğrulama: "A|B|C" adlı nesneler seçilir (sonuncusu birincil).
void EditorApp::selectByNames(const std::string& names) {
    if (!m_editScene) return;
    auto& reg = m_editScene->getRegistry();
    std::vector<entt::entity> found;
    std::size_t start = 0;
    while (start <= names.size()) {
        const std::size_t end = std::min(names.find('|', start), names.size());
        const std::string name = names.substr(start, end - start);
        reg.view<TagComponent>().each([&](entt::entity e, const TagComponent& tag) {
            if (!name.empty() && tag.name == name) found.push_back(e);
        });
        start = end + 1;
    }
    if (found.empty()) return;
    m_selected = found.back();
    m_selection.sync(m_selected, reg);
    m_selection.set(m_selected, found);
}
