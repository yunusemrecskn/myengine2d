#include "Editor/EditorApp.h"
#include "Editor/ImGuiBackend/ImGuiBackend.h"
#include "Editor/CodeCompletion.h"
#include "Editor/AssetTypes.h"
#include "Editor/ScriptTemplates.h"
#include "Platform/InputMap.h"
#include "Renderer/ShaderLibrary.h"
#include <chrono>
#include "Editor/NativeFileDialog.h"
#include "Editor/EntityTemplates.h"
#include "Editor/EditorAnim.h"
#include "Editor/EditorTheme.h"
#include "Editor/CodeTheme.h"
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
#include "Editor/EditorWidgets.h"
#include "Gameplay/ScriptModule.h"
#include "Editor/ScriptBuilder.h"
#include "Gameplay/ScriptRegistry.h"
#include "Editor/GameExporter.h"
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

namespace {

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

// Varsayılan dock yerleşimi değiştiğinde artırılır. Kayıtlı sürüm daha eskiyse
// kullanıcının eski imgui.ini düzeni bir kez yeni varsayılanla değiştirilir;
// aksi halde eski düzen yeni yerleşimi hep ezerdi.
constexpr int kLayoutVersion = 3;

// Ayarlar > Çizim > "Şimdi yeniden başlat": editör kapanınca main yeniden açar.
bool g_restartRequested = false;

struct EditorPreferences {
    int layoutVersion = 0;
    std::string projectRoot;
    std::string scenePath;
    int theme = static_cast<int>(EditorTheme::Id::Grafit);
    bool gradient = true;
    bool showConsole = true;
    bool showProfiler = false;
    bool showTiles = false;
    bool showCode = false;
    bool showGameView = true;
    // Kod editörü görünümü. Font ADIYLA saklanır (indeks değil): kullanıcı
    // fontu kaldırırsa ya da projeyi başka makineye taşırsa liste kayar,
    // ad ise anlamını korur.
    int         codeTheme = static_cast<int>(CodeTheme::Id::OneDark);
    std::string codeFontName;
    float       codeFontSize = 14.f;
    // Güncelleme denetimi
    bool        checkUpdates = true;
    std::string renderer = "auto";        // editörün çizim arka ucu (Ayarlar > Çizim)
    long long   lastUpdateCheck = 0;      // Unix saniyesi
    std::string knownVersion, knownPage;  // bilinen en yeni sürüm (çevrimdışı da göster)
};

std::filesystem::path editorPreferencesPath() {
    // Görsel regresyon/CI çalıştırmaları gerçek kullanıcının son projesini ve
    // dock düzenini değiştirmesin. Normal uygulama bu değişkeni tanımlamaz.
    if (const char* disabled = std::getenv("MYENGINE_EDITOR_NO_PERSIST")) {
        if (disabled[0] != '\0' && std::strcmp(disabled, "0") != 0)
            return {};
    }
    char* base = SDL_GetPrefPath("MyEngine", "MyEngine2D");
    if (!base) return {};
    std::filesystem::path path(base);
    SDL_free(base);
    return path / "editor_state.json";
}

bool loadEditorPreferences(EditorPreferences& preferences) {
    const std::filesystem::path path = editorPreferencesPath();
    if (path.empty()) return false;
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return false;
    try {
        const nlohmann::json data = nlohmann::json::parse(stream);
        preferences.layoutVersion = data.value("layoutVersion", 0);
        preferences.projectRoot = data.value("projectRoot", std::string{});
        preferences.scenePath = data.value("scenePath", std::string{});
        preferences.theme = data.value("theme", preferences.theme);
        preferences.gradient = data.value("gradient", true);
        preferences.showConsole = data.value("showConsole", true);
        preferences.showProfiler = data.value("showProfiler", false);
        preferences.showTiles = data.value("showTiles", false);
        preferences.showCode = data.value("showCode", false);
        preferences.showGameView = data.value("showGameView", true);
        preferences.codeTheme = data.value("codeTheme", preferences.codeTheme);
        preferences.codeFontName = data.value("codeFontName", std::string{});
        preferences.codeFontSize = data.value("codeFontSize", 14.f);
        preferences.checkUpdates = data.value("checkUpdates", true);
        preferences.renderer = data.value("renderer", std::string("auto"));
        preferences.lastUpdateCheck = data.value("lastUpdateCheck", 0LL);
        preferences.knownVersion = data.value("knownVersion", std::string{});
        preferences.knownPage = data.value("knownPage", std::string{});
        return true;
    } catch (...) {
        return false;
    }
}

void saveEditorPreferences(const EditorPreferences& preferences) {
    const std::filesystem::path path = editorPreferencesPath();
    if (path.empty()) return;
    const std::filesystem::path temporary = path.string() + ".tmp";
    nlohmann::json data = {
        {"layoutVersion", preferences.layoutVersion},
        {"projectRoot", preferences.projectRoot},
        {"scenePath", preferences.scenePath},
        {"theme", preferences.theme},
        {"gradient", preferences.gradient},
        {"showConsole", preferences.showConsole},
        {"showProfiler", preferences.showProfiler},
        {"showTiles", preferences.showTiles},
        {"showCode", preferences.showCode},
        {"showGameView", preferences.showGameView},
        {"codeTheme", preferences.codeTheme},
        {"codeFontName", preferences.codeFontName},
        {"codeFontSize", preferences.codeFontSize},
        {"checkUpdates", preferences.checkUpdates},
        {"renderer", preferences.renderer},
        {"lastUpdateCheck", preferences.lastUpdateCheck},
        {"knownVersion", preferences.knownVersion},
        {"knownPage", preferences.knownPage},
    };
    std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
    if (!stream) return;
    stream << data.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
    stream.close();
    if (!stream) return;
    std::error_code ec;
    std::filesystem::rename(temporary, path, ec);
    if (ec) {
        std::filesystem::remove(path, ec);
        ec.clear();
        std::filesystem::rename(temporary, path, ec);
    }
}

bool pathIsInside(const std::filesystem::path& child,
                  const std::filesystem::path& parent) {
    if (child.empty() || parent.empty()) return false;
    if (child == parent) return true;
    const std::filesystem::path relative = child.lexically_relative(parent);
    return !relative.empty() && !relative.is_absolute() &&
           relative.begin() != relative.end() && *relative.begin() != "..";
}

} // namespace

// Menü ve açılır listelerde grup başlığı: küçük ve soluk (tıklanır öğeyle karışmaz).
static void MenuSection(const char* label) {
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::pal().textDim);
    ImGui::PushFont(nullptr, 12.f);
    ImGui::SeparatorText(label);
    ImGui::PopFont();
    ImGui::PopStyleColor();
}

// Oyun görünümü penceresi. Görünen ad kısadır ("Oyun"); ### sonrası kimliktir.
static constexpr const char* kGameViewWindow = "Oyun###GameView";

// Proje klasöründeki dosyalar (köke göreli, '/' ayraçlı); gizli klasörler
// (.myengine, .git) ve derleme çıktıları atlanır. Kod tamamlama için.
static std::vector<std::string> projectFiles(const std::string& root,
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
static ImFont* tryLoadFont(ImFontAtlas* atlas, const char* path, float size,
                           const ImFontConfig* cfg = nullptr,
                           const ImWchar* ranges = nullptr) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return nullptr;
    return atlas->AddFontFromFileTTF(path, size, cfg, ranges);
}

static constexpr float kUiFontSize = 15.f;

// Yüklenen arayüz fontunun yolu. Kod fontlarına YEDEK olarak birleştirilir:
// retro/eşit genişlikli fontların çoğunda ş, ı, ğ, İ ve "—" gibi glifler
// yoktur; bunlar yoksa konsol ve kod editörü "?" gösterirdi.
static std::string s_uiFontPath;

// Aynı font dosyası atlasa yalnız BİR kez eklenir; kullanıcı listede ileri
// geri gezindiğinde atlas şişmez. ImGui 1.92'de bir font her puntoda
// çizilebildiği için önbellek anahtarı yalnız dosya + yüz indeksidir.
static ImFont* loadCachedFont(ImFontAtlas* atlas, const std::string& path,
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

// ════════════════════════════════════════════════════════════════════════════
//  Yaşam döngüsü
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::onInit() {
    // Konsol sink'ini EN BAŞTA bağla — içerik kaydının logları da yakalansın
    m_console.attach();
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
        std::string candidate = savedProject;
        std::string sceneHint = savedScene;
        if (const char* env = std::getenv("MYENGINE_PROJECT"); env && env[0]) {
            candidate = env;
            sceneHint.clear();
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
                                      "neon", "light", "sunset" };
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
    // Görsel doğrulama: belirli bir sahneyle aç (proje köküne göreli ya da mutlak).
    if (const char* scene = std::getenv("MYENGINE_EDITOR_SCENE"); scene && scene[0]) {
        const std::filesystem::path p(scene);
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

    // Görsel doğrulama: adı verilen nesne seçili açılır.
    if (const char* pick = std::getenv("MYENGINE_EDITOR_SELECT"); pick && pick[0]) {
        m_editScene->getRegistry().view<TagComponent>().each(
            [&](entt::entity e, const TagComponent& tag) {
                if (tag.name == pick) m_selected = e;
            });
    }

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
        // Kaydedilmemiş sahne sessizce atılmasın: sahne değiştirmedeki gibi sorulur.
        if (m_dirty && !m_forceProjectSwitch) {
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
            switchScriptProject(nextRoot.string());

            m_startScene = ProjectSettings::startScene(nextRoot.string());
            m_sceneListDirty = true;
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
        } else if (target == "game") {
            m_showGameView = true;
            m_focusRequest = kGameViewWindow;
        }
    }

    LOG_INFO("Editor started.");
}

void EditorApp::onShutdown() {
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
        (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_CLOSE);
    if (isQuit) {
        bool sceneDirty = m_dirty;   // v3: sahne kirliliği gerçekten izleniyor
        if (m_code.anyDirty() || sceneDirty) {
            m_quitRequested = true;
            m_openQuitPopup = true;
            return true;            // kapatmayı şimdilik durdur, onay göster
        }
        return false;               // temiz → motorun kapatmasına izin ver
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
    if (envAddComponent && ImGui::GetFrameCount() == 30) m_inspector.openAddComponentMenu();
    // Görsel doğrulama: _SELECT seçimi script'ler derlendikten sonra da yinelenir
    // (açılırken pencereye denk gelen bir tıklama seçimi değiştirmiş olabilir).
    if (const char* pick = std::getenv("MYENGINE_EDITOR_SELECT");
        pick && pick[0] && m_editScene && ImGui::GetFrameCount() % 300 == 0 && !m_playing) {
        m_editScene->getRegistry().view<TagComponent>().each([&](entt::entity e, const TagComponent& tag) {
            if (tag.name == pick) m_selected = e;
        });
    }
    // Görsel doğrulama: _FOCUS=settings[-general|-display|-input|-physics|-editor]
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
        else if (envSettings == "settings-editor") page = P::EditorRendering;
        openSettings(page);
    }

    // F5 → Play/Stop
    if (Input::isKeyPressed(SDLK_F5)) {
        if (m_playing) stopPlay(); else startPlay();
    }
    // NOT: ESC oyunundur (duraklatma menüsü vb.); Oynat'tan çıkış F5 ya da
    // araç çubuğundaki Durdur ile yapılır.

    // v3.5: F6 = Duraklat/Sürdür, F7 = tek kare (araç çubuğuyla aynı işlev)
    if (m_playing && Input::isKeyPressed(SDLK_F6)) {
        m_paused = !m_paused;
        if (!m_paused) m_stepOnce = false;
    }
    if (m_playing && m_paused && Input::isKeyPressed(SDLK_F7))
        m_stepOnce = true;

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
    ImGuiIO& io = ImGui::GetIO();
    // macOS'ta Command, Windows/Linux'ta Ctrl beklenen ana kısayol tuşudur.
    // İkisini de kabul etmek çoklu-platform kullanımını doğal tutar.
    const bool primary = io.KeyCtrl || io.KeySuper;
    if (primary && ImGui::IsKeyPressed(ImGuiKey_K, false))
        m_openCommandPalette = true;
    if (primary && ImGui::IsKeyPressed(ImGuiKey_P, false))
        m_focusProjectPanel = true;
    if (primary && ImGui::IsKeyPressed(ImGuiKey_Comma, false) && !m_settings.isOpen())
        openSettings();

    if (primary && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
        if (m_code.hasFocus()) {
            m_code.saveActive();                 // kod editörü odakta → kodu kaydet
        } else if (!m_playing) {
            saveScene();
        }
    }

    // ── v3 kısayolları (yazı alanı odaklı DEĞİLKEN) ─────────────────────
    if (!m_playing && !io.WantTextInput) {
        if (primary && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            if (io.KeyShift) doRedo(); else doUndo();
        }
        if (primary && ImGui::IsKeyPressed(ImGuiKey_Y, false)) doRedo();
        if (primary && ImGui::IsKeyPressed(ImGuiKey_D, false)) duplicateSelected();
        if (primary && ImGui::IsKeyPressed(ImGuiKey_N, false)) requestNewScene();
        if (primary && ImGui::IsKeyPressed(ImGuiKey_O, false)) m_openSceneList = true;
        if (primary && ImGui::IsKeyPressed(ImGuiKey_R, false)) m_hotReload.requestBuild();

        // Tek tuş kısayolları yalnız değiştirici tuşsuzken: ⌘/Ctrl+R kodu
        // derlerken gizmo'yu da Ölçek'e almasın.
        if (!primary && !io.KeyAlt) {
            bool erase = ImGui::IsKeyPressed(ImGuiKey_Delete, false);
#if defined(__APPLE__)
            // Mac klavyelerindeki "delete" tuşu Backspace'tir (ileri silme yok).
            erase = erase || ImGui::IsKeyPressed(ImGuiKey_Backspace, false);
#endif
            if (erase) deleteSelected();
            if (ImGui::IsKeyPressed(ImGuiKey_F, false)) focusSelected();

            // Gizmo modu (Unity dizilimi)
            if (ImGui::IsKeyPressed(ImGuiKey_Q, false)) m_gizmo.mode = Gizmo::Mode::None;
            if (ImGui::IsKeyPressed(ImGuiKey_W, false)) m_gizmo.mode = Gizmo::Mode::Move;
            if (ImGui::IsKeyPressed(ImGuiKey_E, false)) m_gizmo.mode = Gizmo::Mode::Rotate;
            if (ImGui::IsKeyPressed(ImGuiKey_R, false)) m_gizmo.mode = Gizmo::Mode::Scale;
        }
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  Sahnede seçim yardımcıları — bir nesnenin kapladığı alan
// ════════════════════════════════════════════════════════════════════════════
namespace {

// Nesnenin sahnede kapladığı dikdörtgen (dünya birimi; dönüş derece).
struct VisualBounds {
    glm::vec2 center{ 0.f, 0.f };
    glm::vec2 size{ 0.f, 0.f };
    float     rotationDeg = 0.f;
    int       layer = 0;
};

// Metnin kutusu. Konum, ortalanmamış metinde sol üst köşe, ortalanmışta
// merkezdir (SceneRenderer ile aynı kural).
bool textBox(const TextComponent& txt, glm::vec2 pos, VisualBounds& out, float scaleMul = 1.f) {
    if (!txt.font || txt.text.empty()) return false;
    const std::string& shown = Localization::translate(txt.text);   // çizilen metin
    float widest = 0.f;
    int lines = 0;
    for (std::size_t start = 0;;) {
        const std::size_t end = shown.find('\n', start);
        widest = std::max(widest, txt.font->measureWidth(
            shown.substr(start, end == std::string::npos ? std::string::npos : end - start)));
        ++lines;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    const float scale = txt.scale * scaleMul;
    const float w = widest * scale;
    const float h = txt.font->getLineHeight() * scale * static_cast<float>(lines);
    if (txt.centered) {
        pos.x -= w * 0.5f;
        pos.y += txt.font->getAscent() * scale * 0.5f;
    }
    out.center = { pos.x + w * 0.5f, pos.y - h * 0.5f };
    out.size = { w, h };
    out.rotationDeg = 0.f;
    out.layer = txt.layer;
    return w > 0.f && h > 0.f;
}

// Ekrana sabit nesne: HUD metni ya da arayüz kutusu (kamerayla kaymaz).
bool isScreenSpace(const entt::registry& reg, entt::entity e) {
    if (reg.all_of<UIRectComponent>(e)) return true;
    const auto* txt = reg.try_get<TextComponent>(e);
    return txt && txt->screenSpace;
}

// Kapsayıcının dizdiği arayüz nesnesi (elle taşınmaz).
bool uiManaged(const entt::registry& reg, entt::entity e) {
    const entt::entity parent = Hierarchy::parent(reg, e);
    return parent != entt::null && reg.all_of<UIContainerComponent>(parent);
}

// Sahnede tıklanarak seçilebilen arayüz nesnesi: görünür ve bir görseli var
// (salt kapsayıcı/kutu ekranı kaplayıp dünyayı seçilemez yapmasın; o
// Hiyerarşi'den seçilir).
bool uiPickable(const entt::registry& reg, entt::entity e) {
    const auto* r = reg.try_get<UIRectComponent>(e);
    if (!r || !r->shown) return false;
    return reg.any_of<UIPanelComponent, UILabelComponent, UIImageComponent, UIButtonComponent,
                      UIProgressBarComponent, UISliderComponent, UICheckBoxComponent>(e);
}

// Ekrana sabit nesnenin kutusu, görüntünün piksel uzayında (sol alt köken, y yukarı).
bool hudBounds(const entt::registry& reg, entt::entity e, const glm::vec2& viewSize,
               VisualBounds& out) {
    if (const auto* r = reg.try_get<UIRectComponent>(e)) {
        const UI::State* st = UI::tryState(reg);
        if (!st || st->rootSize.x <= 0.f || st->rootSize.y <= 0.f || !r->shown) return false;
        const glm::vec2 k = viewSize / st->rootSize;
        out.center = r->center() * k;
        out.size = r->size() * k;
        out.rotationDeg = 0.f;
        out.layer = 0;
        return out.size.x > 0.f && out.size.y > 0.f;
    }
    const auto* t = reg.try_get<TransformComponent>(e);
    const auto* txt = reg.try_get<TextComponent>(e);
    if (!t || !txt || !txt->screenSpace) return false;
    return textBox(*txt, { txt->anchor.x * viewSize.x + t->position.x,
                           txt->anchor.y * viewSize.y + t->position.y }, out);
}

// Görünür bir kapsamı olmayan nesneler (boş nesne, kamera, ses, parçacık
// yayıcı, fontu seçilmemiş metin) için false döner: bunlar sahnede küçük bir
// ikonla gösterilir ve o ikondan seçilir.
// Nesnenin dünyadaki konum/açı/ölçeği (ağaçtaki nesnede ebeveynler dahil).
struct EditorPose { glm::vec2 position; float rotationDeg; glm::vec2 scale; };
EditorPose poseOf(const entt::registry& reg, entt::entity e, const TransformComponent& t) {
    if (!Hierarchy::hasParent(reg, e))
        return { { t.position.x, t.position.y }, t.rotation.z, { t.scale.x, t.scale.y } };
    const Hierarchy::World w = Hierarchy::world(reg, e);
    return { w.position, w.rotationDegrees(), w.scale() };
}

bool visualBounds(const entt::registry& reg, entt::entity e, VisualBounds& out) {
    const auto* t = reg.try_get<TransformComponent>(e);
    if (!t) return false;
    const EditorPose pose = poseOf(reg, e, *t);
    const glm::vec2 pos = pose.position;
    const glm::vec2 scale{ std::abs(pose.scale.x), std::abs(pose.scale.y) };
    auto withOffset = [&](glm::vec2 offset) {
        const float r = glm::radians(pose.rotationDeg);
        offset *= scale;
        return pos + glm::vec2(offset.x * std::cos(r) - offset.y * std::sin(r),
                               offset.x * std::sin(r) + offset.y * std::cos(r));
    };
    if (const auto* s = reg.try_get<SpriteComponent>(e)) {
        out = { pos, s->size * scale, pose.rotationDeg, s->layer };
        return out.size.x > 0.f && out.size.y > 0.f;
    }
    // Çokgen ve çizgi: yerel noktaların kutusu (çizgide yarım kalınlık payı).
    auto pointsBox = [&](const std::vector<glm::vec2>& pts, float pad, int layer) {
        if (pts.empty()) return false;
        glm::vec2 mn(std::numeric_limits<float>::max()), mx(std::numeric_limits<float>::lowest());
        for (const glm::vec2& p : pts) { mn = glm::min(mn, p); mx = glm::max(mx, p); }
        mn -= glm::vec2(pad);
        mx += glm::vec2(pad);
        out = { withOffset((mn + mx) * 0.5f), (mx - mn) * scale, pose.rotationDeg, layer };
        return out.size.x > 0.f && out.size.y > 0.f;
    };
    if (const auto* pg = reg.try_get<Polygon2DComponent>(e)) return pointsBox(pg->points, 0.f, pg->layer);
    if (const auto* ln = reg.try_get<Line2DComponent>(e))
        return pointsBox(ln->points, ln->width * 0.5f, ln->layer);
    if (const auto* txt = reg.try_get<TextComponent>(e); txt && !txt->screenSpace)
        if (textBox(*txt, pos, out, Hierarchy::hasParent(reg, e) ? scale.x : 1.f)) return true;
    if (const auto* tm = reg.try_get<TilemapComponent>(e)) {
        const glm::vec2 sz{ tm->width * tm->cellSize, tm->height * tm->cellSize };
        out = { { pos.x + sz.x * 0.5f, pos.y - sz.y * 0.5f }, sz, 0.f, tm->layer };
        return sz.x > 0.f && sz.y > 0.f;
    }
    if (const auto* bc = reg.try_get<BoxColliderComponent>(e)) {
        out = { withOffset(bc->offset), bc->size * scale, pose.rotationDeg, 0 };
        return out.size.x > 0.f && out.size.y > 0.f;
    }
    if (const auto* cc = reg.try_get<CircleColliderComponent>(e)) {
        const float d = std::abs(cc->radius) * std::max(scale.x, scale.y) * 2.f;
        out = { withOffset(cc->offset), { d, d }, 0.f, 0 };
        return d > 0.f;
    }
    if (const auto* cap = reg.try_get<CapsuleColliderComponent>(e)) {
        const glm::vec2 size = cap->horizontal ? glm::vec2{ cap->height, cap->radius * 2.f }
                                               : glm::vec2{ cap->radius * 2.f, cap->height };
        out = { withOffset(cap->offset), size * scale, pose.rotationDeg, 0 };
        return out.size.x > 0.f && out.size.y > 0.f;
    }
    if (const auto* pc = reg.try_get<PolygonColliderComponent>(e)) return pointsBox(pc->points, 0.f, 0);
    if (const auto* ch = reg.try_get<ChainColliderComponent>(e)) return pointsBox(ch->points, 4.f, 0);
    return false;
}

bool insideBox(const VisualBounds& b, const glm::vec2& p) {
    const float r = glm::radians(-b.rotationDeg);
    const glm::vec2 d = p - b.center;
    const glm::vec2 local{ d.x * std::cos(r) - d.y * std::sin(r),
                           d.x * std::sin(r) + d.y * std::cos(r) };
    return std::abs(local.x) <= b.size.x * 0.5f && std::abs(local.y) <= b.size.y * 0.5f;
}

// Görünmeyen nesnenin sahnedeki ikonu.
EditorUI::Icon markerIcon(const entt::registry& reg, entt::entity e) {
    if (reg.all_of<CameraComponent>(e))          return EditorUI::Icon::Camera;
    if (reg.all_of<Light2DComponent>(e))         return EditorUI::Icon::Light;
    if (reg.all_of<ParticleEmitterComponent>(e)) return EditorUI::Icon::Spark;
    if (reg.all_of<AudioSourceComponent>(e))     return EditorUI::Icon::Sound;
    if (reg.all_of<TextComponent>(e))            return EditorUI::Icon::Text;
    return EditorUI::Icon::Crosshair;
}

// Gizmo tutamaçlarının yerleştiği yarı boyut: sprite'ta görselin kenarı,
// diğerlerinde sabit bir kutu.
glm::vec2 gizmoHalfSize(const entt::registry& reg, entt::entity e) {
    const auto* t = reg.try_get<TransformComponent>(e);
    if (const auto* sp = reg.try_get<SpriteComponent>(e); t && sp) {
        const glm::vec2 s = poseOf(reg, e, *t).scale;
        return { sp->size.x * 0.5f * std::abs(s.x), sp->size.y * 0.5f * std::abs(s.y) };
    }
    return { 20.f, 20.f };
}

// Gizmo dünya uzayında çalışır. Ağaçtaki nesne için dünya dönüşümüyle bir
// vekil kurulur; gizmo onu değiştirince sonuç yerel dönüşüme geri yazılır.
TransformComponent worldProxy(const entt::registry& reg, entt::entity e) {
    TransformComponent proxy = reg.get<TransformComponent>(e);
    if (!Hierarchy::hasParent(reg, e)) return proxy;
    const EditorPose pose = poseOf(reg, e, proxy);
    const Hierarchy::World w = Hierarchy::world(reg, e);
    proxy.position = { pose.position.x, pose.position.y, w.z };
    proxy.rotation = { 0.f, 0.f, pose.rotationDeg };
    proxy.scale = { pose.scale.x, pose.scale.y, proxy.scale.z };
    return proxy;
}

void applyWorldProxy(entt::registry& reg, entt::entity e, const TransformComponent& proxy) {
    Hierarchy::setWorldTransform(reg, e, { proxy.position.x, proxy.position.y },
                                 proxy.rotation.z, { proxy.scale.x, proxy.scale.y });
}

} // namespace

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
    // Oynarken oyunun gerçek arka planı; düzenlerken editörün zemini.
    if (m_playing && active) {
        const glm::vec4 bg = active->settings().environment.background;
        Renderer2D::clear(bg.r, bg.g, bg.b, bg.a);
    } else {
        Renderer2D::clear(0.10f, 0.11f, 0.14f, 1.f);
    }

    if (m_playing) {
        renderSceneTo(active, vw, vh, nullptr);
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
                    if (anim.frameCount <= 1 || anim.columns < 1 || anim.rows < 1) return;
                    int frame = anim.currentFrame;
                    if (frame < 0 || frame >= anim.frameCount) frame = 0;
                    anim.frameUV(frame, sprite.uvOffset, sprite.uvSize);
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

        renderSceneTo(active, vw, vh, &vp);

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
                float gw = (float)m_window.getWidth()  / std::max(cam.zoom, 0.01f);
                float gh = (float)m_window.getHeight() / std::max(cam.zoom, 0.01f);
                const ImVec4 a = EditorTheme::pal().accent;
                const glm::vec2 camWorld = Hierarchy::world(reg, camEnt).position;
                (void)ct;
                DebugDraw::drawRect(camWorld, { gw, gh },
                    0.f, { a.x, a.y, a.z, 0.55f }, 1.5f / m_zoom);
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
        renderSceneTo(m_editScene.get(), gw, gh, nullptr);  // nullptr = primary kamera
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
    m_hierarchy.draw(uiScene, m_selected, &structural);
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
        info.makeStartScene = [this] {
            if (ProjectSettings::setStartScene(m_scenePath, m_projectRoot)) {
                m_startScene = relativeToProject(m_scenePath);
                m_status = "Başlangıç sahnesi: " + m_startScene;
            }
        };
        info.addCamera = [this] {
            if (!m_editScene) return;
            m_selected = EntityTemplates::create(*m_editScene, EntityTemplates::Kind::Camera,
                                                 m_camPos);
            pushHistory();
        };
        m_inspector.draw(uiScene, m_selected, &info);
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
    m_profiler.stressActionsEnabled = !m_playing;
    if (m_showProfiler) m_profiler.draw(&m_showProfiler);
    if (m_focusProfilerPanel) {
        ImGui::SetWindowFocus("Profiler");
        m_focusProfilerPanel = false;
    }
    if (m_showTiles && m_tiles.draw(uiScene, m_selected, &m_showTiles) && !m_playing)
        pushHistory();                            // boyut/temizle → geçmiş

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
    drawInstallCompilerPopup();
    drawSaveAsPopup();
    drawNewScenePopup();
    drawExportPopup();
    m_settings.draw();
    drawCommandPalette();
    drawSceneChangedPopup();
    drawAboutPopup();
    drawQuitConfirmPopup();
    drawRecoverPopup();

    // v3: profiler örneği (bu frame'in ölçümleri)
    {
        auto st = Renderer2D::getStats();
        m_profiler.push(getFrameTimeMS(), (float)st.drawCalls,
                        (float)st.quadCount, (float)Application::lastCulled(),
                        st.sceneCpuMs, st.flushQuadFull, st.flushTextureFull);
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
    if (m_prefsDirty && !ImGui::IsAnyItemActive()) {
        persistEditorPreferences();
        m_prefsDirty = false;
    }

    ImGui::Render();
    if (m_window.getDevice())
        ImGuiBackend::render(ImGui::GetDrawData());
}

// ════════════════════════════════════════════════════════════════════════════
//  Viewport — FBO dokusunu göster + etkileşim
//
//  Sahne görünümü doğrudan düzenlenir: nesnenin üstüne gelince çerçevesi
//  belirir, tıklayınca seçilir, sürükleyince taşınır. Sağ tık (sürüklemeden)
//  o noktaya nesne ekleme menüsünü açar; sağ/orta tuşla sürüklemek kaydırır.
//  Görünmeyen nesneler (kamera, boş nesne, ses, parçacık yayıcı) küçük bir
//  ikonla gösterilir ve ikonundan seçilir.
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawViewport() {
    // Bu karenin tıklama kontrolü, bir önceki karede çizilen katmanlara göre
    // yapılır (katmanlar görüntünün ÜSTÜNDE ve görüntüden SONRA çizilir).
    m_viewOverlayRects.swap(m_viewOverlayRectsNext);
    m_viewOverlayRectsNext.clear();

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    // Başlık sabittir; EDIT/PLAY durumu başlık ve durum çubuğunda görünür.
    // "###Viewport" kimliği eski kayıtlı yerleşimlerle uyumu korur.
    m_viewportVisible = ImGui::Begin("Sahne###Viewport");
    if (!m_viewportVisible) {
        m_viewportHovered = false;
        ImGui::End();
        ImGui::PopStyleVar();
        return;
    }

    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (avail.x > 16 && avail.y > 16)
        m_viewportSize = { avail.x, avail.y };

    // FBO dokusu (OpenGL: alt-sol köken → V'yi ters çevir)
    ImGui::Image((ImTextureID)ImGuiBackend::textureId(m_fbo.getColorTexture()),
                 ImVec2(m_viewportSize.x, m_viewportSize.y),
                 ImVec2(0, 1), ImVec2(1, 0));

    const ImVec2 rmin = ImGui::GetItemRectMin();
    const ImVec2 rmax = ImGui::GetItemRectMax();
    m_viewportTopLeft = { rmin.x, rmin.y };
    m_viewportHovered = ImGui::IsItemHovered();
    // Oynarken fare bu görüntüye göre çevrilir (arayüz tıklamaları).
    if (m_playing) Input::setGameView({ rmin.x, rmin.y }, m_viewportSize);
    else Input::clearGameView();
    // Katmanların (araç kutusu, görünüm, ipucu kartı) ve açık listelerin
    // altındaki tıklamalar sahneye geçmez.
    if (mouseOverViewOverlay() ||
        ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
        m_viewportHovered = false;

    ImGuiIO& io = ImGui::GetIO();
    const glm::vec2 mouseLocal = { io.MousePos.x - rmin.x, io.MousePos.y - rmin.y };
    entt::entity hovered = entt::null;

    // ── Etkileşim yalnız edit modunda ───────────────────────────────────
    // Sahnede başlayan sürükleme (taşıma, gizmo, boyama, kaydırma) imleç
    // görüntünün dışına çıksa da sürer; tuş bırakılınca biter.
    const bool dragFromView = (ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
                               (m_leftPressInView || m_gizmo.isDragging() || m_paintedThisDrag)) ||
                              (ImGui::IsMouseDown(ImGuiMouseButton_Middle) && m_midPressInView);
    if (!m_playing && (m_viewportHovered || dragFromView)) {
        // Tekerlek zoom (imleç altındaki nokta sabit kalacak şekilde)
        if (io.MouseWheel != 0.f && m_viewportHovered) {
            glm::vec2 before = screenToWorld(mouseLocal);
            m_zoom *= (io.MouseWheel > 0.f) ? 1.1f : (1.f / 1.1f);
            m_zoom = std::clamp(m_zoom, 0.1f, 8.f);
            m_lastEditVP = editorViewProj(m_viewportSize.x, m_viewportSize.y);
            glm::vec2 after = screenToWorld(mouseLocal);
            m_camPos += (before - after);
        }

        // Orta/sağ tuş ile kaydır — yalnız basış sahnede başladıysa (panelden
        // ya da bir katmandan sürüklenip gelen fare sahneyi kaydırmasın).
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) m_midPressInView = true;
        if ((m_midPressInView && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) ||
            (m_ctxPressed && ImGui::IsMouseDragging(ImGuiMouseButton_Right))) {
            ImVec2 d = io.MouseDelta;
            m_camPos.x -= d.x / m_zoom;
            m_camPos.y += d.y / m_zoom;   // ekran-Y ters
        }

        const glm::vec2 mouseWorld = screenToWorld(mouseLocal);
        auto& reg = m_editScene->getRegistry();

        // ── 1) GIZMO (öncelik onun) ─────────────────────────────────────
        bool gizmoUsed = false;
        if (m_selected != entt::null && reg.valid(m_selected) &&
            !isScreenSpace(reg, m_selected)) {
            if (auto* t = reg.try_get<TransformComponent>(m_selected)) {
                Gizmo::Ctx gc;
                gc.mouseWorld   = mouseWorld;
                gc.mouseDown    = ImGui::IsMouseDown(ImGuiMouseButton_Left);
                gc.mouseClicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
                gc.zoom      = m_zoom;
                gc.snap      = (m_snap != io.KeyCtrl);   // Ctrl geçici tersler
                gc.snapMove  = m_snapMove;
                gc.snapAngle = m_snapAngle;

                if (Hierarchy::hasParent(reg, m_selected)) {
                    TransformComponent proxy = worldProxy(reg, m_selected);
                    gizmoUsed = m_gizmo.update(proxy, gizmoHalfSize(reg, m_selected), gc);
                    if (gizmoUsed) applyWorldProxy(reg, m_selected, proxy);
                } else {
                    gizmoUsed = m_gizmo.update(*t, gizmoHalfSize(reg, m_selected), gc);
                }
                if (m_gizmo.finishedDrag()) pushHistory();
            }
        }

        // ── 2) TILE BOYAMA (Tile Paleti > Boyama modu) ──────────────────
        bool painting = false;
        if (!gizmoUsed && m_tiles.paintMode &&
            m_selected != entt::null && reg.valid(m_selected) &&
            reg.all_of<TilemapComponent>(m_selected)) {
            painting = true;                        // boyarken seçim/taşıma kapalı
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                paintTiles(mouseWorld, m_tiles.eraser || io.KeyShift || m_tiles.gid == 0);
                m_paintedThisDrag = true;
            }
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && m_paintedThisDrag) {
                m_paintedThisDrag = false;
                pushHistory();                      // fırça darbesi = tek undo adımı
            }
        }

        // ── 3) SEÇİM + serbest taşıma (gizmo/boyama devrede değilse) ────
        if (!gizmoUsed && !painting) {
            const entt::entity under = pickEntityAt(mouseWorld);
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !m_gizmo.isDragging())
                hovered = under;
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && m_viewportHovered) {
                m_selected = under;
                m_dragMoved = false;
                m_leftPressInView = true;
                // Tutulan nokta: nesne imlecin altında aynı yerde kalır (mutlak
                // konum; kenetleme adımlara yuvarlayabilsin diye kayma toplanmaz).
                if (under != entt::null && reg.all_of<TransformComponent>(under))
                    m_dragGrab = Hierarchy::world(reg, under).position - mouseWorld;
            }

            // Seçili nesneyi sol-sürükle ile taşı (gizmo'suz hızlı yol).
            // Ekran metni piksel uzayındadır: yakınlaştırmadan bağımsız kayar.
            if (m_leftPressInView && m_selected != entt::null && reg.valid(m_selected) &&
                ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                if (auto* t = reg.try_get<TransformComponent>(m_selected)) {
                    if (auto* ui = reg.try_get<UIRectComponent>(m_selected)) {
                        // Arayüz: kaymalar UI birimiyle (görüntü → kök ölçeği).
                        const UI::State* st = UI::tryState(reg);
                        if (st && !uiManaged(reg, m_selected) && m_viewportSize.x > 0.f &&
                            m_viewportSize.y > 0.f) {
                            const glm::vec2 d = glm::vec2(io.MouseDelta.x, -io.MouseDelta.y) *
                                                (st->rootSize / m_viewportSize);
                            ui->offsetMin += d;
                            ui->offsetMax += d;
                        }
                    } else if (isScreenSpace(reg, m_selected)) {
                        t->position.x += io.MouseDelta.x;
                        t->position.y -= io.MouseDelta.y;
                    } else {   // dünya uzayında taşı (çocukta yerele çevrilir)
                        glm::vec2 target = mouseWorld + m_dragGrab;
                        // Gizmo gibi: kenetleme açıksa adıma yuvarlanır (Ctrl geçici tersler).
                        if ((m_snap != io.KeyCtrl) && m_snapMove > 0.f)
                            target = glm::round(target / m_snapMove) * m_snapMove;
                        Hierarchy::setWorldPosition(reg, m_selected, target);
                    }
                    m_dragMoved = true;
                }
            }
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && m_dragMoved) {
                m_dragMoved = false;
                pushHistory();                      // sürükleme = tek undo adımı
            }
        }

        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) m_ctxPressed = true;
    }

    // Basış bilgisi tuş bırakılınca sıfırlanır.
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))   m_leftPressInView = false;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle)) m_midPressInView = false;

    // ── Sağ tık: sürüklenmeden bırakıldıysa bağlam menüsü ───────────────
    if (m_ctxPressed && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
        m_ctxPressed = false;
        const float th = io.MouseDragThreshold;
        if (!m_playing && m_viewportHovered &&
            io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Right] < th * th) {
            m_ctxWorld = screenToWorld(mouseLocal);
            m_ctxEntity = pickEntityAt(m_ctxWorld);
            if (m_ctxEntity != entt::null) m_selected = m_ctxEntity;
            ImGui::OpenPopup("##viewport_ctx");
        }
    }

    // ── v3: Proje panelinden sürükle-bırak hedefi ───────────────────────
    // (hover şartı aranmaz — ImGui drop hedefini kendi yönetir)
    if (!m_playing && ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("ASSET_PATH")) {
            std::string dropped((const char*)pl->Data);
            handleViewportDrop(dropped, screenToWorld(mouseLocal));
        }
        ImGui::EndDragDropTarget();
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const auto& pal = EditorTheme::pal();
    if (!m_playing && m_editScene) {
        // ── Seçim/üzerine gelme çerçeveleri ve görünmeyen nesne ikonları ──
        const auto& reg = m_editScene->getRegistry();
        dl->PushClipRect(rmin, rmax, true);

        auto outline = [&](entt::entity e, ImU32 col, float thickness) {
            VisualBounds b;
            ImVec2 pts[4];
            if (hudBounds(reg, e, m_viewportSize, b)) {
                const glm::vec2 h = b.size * 0.5f;
                const ImVec2 c(rmin.x + b.center.x, rmin.y + m_viewportSize.y - b.center.y);
                pts[0] = ImVec2(c.x - h.x, c.y - h.y); pts[1] = ImVec2(c.x + h.x, c.y - h.y);
                pts[2] = ImVec2(c.x + h.x, c.y + h.y); pts[3] = ImVec2(c.x - h.x, c.y + h.y);
            } else if (visualBounds(reg, e, b)) {
                const float r = glm::radians(b.rotationDeg);
                const glm::vec2 ax = glm::vec2(std::cos(r), std::sin(r)) * (b.size.x * 0.5f);
                const glm::vec2 ay = glm::vec2(-std::sin(r), std::cos(r)) * (b.size.y * 0.5f);
                const glm::vec2 corners[4] = { b.center - ax - ay, b.center + ax - ay,
                                               b.center + ax + ay, b.center - ax + ay };
                for (int i = 0; i < 4; ++i) {
                    const glm::vec2 s = worldToScreen(corners[i]);
                    pts[i] = ImVec2(s.x, s.y);
                }
            } else {
                return;   // işaretli nesne: halkası vurgulanır
            }
            dl->AddPolyline(pts, 4, col, ImDrawFlags_Closed, thickness);
        };

        const auto view = reg.view<const TransformComponent>();
        for (const entt::entity e : view) {
            VisualBounds b;
            if (isScreenSpace(reg, e) || visualBounds(reg, e, b)) continue;
            const auto& t = view.get<const TransformComponent>(e);
            const glm::vec2 s = worldToScreen(poseOf(reg, e, t).position);
            const ImVec2 c(s.x, s.y);
            const bool sel = e == m_selected, hov = e == hovered;
            dl->AddCircleFilled(c, 12.f, EditorTheme::U32(EditorTheme::alpha(pal.bg0, 0.88f)));
            dl->AddCircle(c, 12.f, EditorTheme::U32(sel ? pal.accent : (hov ? pal.text : pal.border)),
                          0, sel ? 2.f : 1.2f);
            EditorUI::DrawIcon(dl, markerIcon(reg, e), c, 6.f,
                               EditorTheme::U32(sel ? pal.accent : pal.text), 1.5f);
        }

        if (hovered != entt::null && hovered != m_selected && reg.valid(hovered))
            outline(hovered, EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.55f)), 1.5f);
        if (m_selected != entt::null && reg.valid(m_selected))
            outline(m_selected, EditorTheme::U32(pal.accent), 2.f);
        dl->PopClipRect();

        drawSceneTools();
        drawViewportOverlay();
        drawViewportEmptyHint();
        drawViewportContextMenu();

        // "Ekle" listesi: araç kutusundaki ve boş sahne kartındaki düğmeler
        // açar; nesne görünen alanın ortasına eklenir.
        if (ImGui::BeginPopup("##viewport_add")) {
            EntityTemplates::Kind kind{};
            if (EntityTemplates::drawMenu(kind)) spawnTemplate(kind, m_camPos);
            ImGui::EndPopup();
        }
    } else if (m_playing) {
        // Oynarken görüntünün çevresinde ince renkli çerçeve: burada yapılan
        // değişikliklerin kalıcı olmadığını bir bakışta hatırlatır.
        const ImU32 col = m_paused ? IM_COL32(226, 168, 58, 200) : IM_COL32(206, 66, 58, 200);
        dl->AddRect(ImVec2(rmin.x + 1.f, rmin.y + 1.f), ImVec2(rmax.x - 1.f, rmax.y - 1.f),
                    col, 0.f, 0, 2.f);
    }

    ImGui::End();
    ImGui::PopStyleVar();
}

// ════════════════════════════════════════════════════════════════════════════
//  Sahne seçimi — imlecin altındaki nesne
//
//  Öncelik: ekran metni (HUD, her şeyin üstünde) > görünmeyen nesnenin ikonu
//  (küçük hedef, bilinçli tıklama) > çizim katmanı yüksek olan. Eşitlikte
//  küçük olan kazanır: büyük bir zeminin üstündeki küçük nesne seçilebilsin.
// ════════════════════════════════════════════════════════════════════════════
entt::entity EditorApp::pickEntityAt(const glm::vec2& world) const {
    if (!m_editScene) return entt::null;
    const auto& reg = m_editScene->getRegistry();
    const glm::vec2 screen = worldToScreen(world);
    const glm::vec2 hud{ screen.x - m_viewportTopLeft.x,
                         m_viewportSize.y - (screen.y - m_viewportTopLeft.y) };
    const float markerRadius = 12.f / std::max(m_zoom, 0.01f);

    constexpr int kHudRank = 1 << 20;
    constexpr int kMarkerRank = 1 << 19;
    entt::entity best = entt::null;
    int bestRank = std::numeric_limits<int>::min();
    float bestArea = std::numeric_limits<float>::max();
    auto consider = [&](entt::entity e, int rank, float area) {
        if (rank > bestRank || (rank == bestRank && area < bestArea)) {
            best = e; bestRank = rank; bestArea = area;
        }
    };

    std::unordered_map<entt::entity, int> uiOrder;
    {
        std::vector<entt::entity> order;
        UI::collectDrawOrder(reg, order);
        for (size_t i = 0; i < order.size(); ++i) uiOrder[order[i]] = static_cast<int>(i);
    }
    const auto view = reg.view<const TransformComponent>();
    for (const entt::entity e : view) {
        VisualBounds b;
        if (isScreenSpace(reg, e)) {
            if (reg.all_of<UIRectComponent>(e)) {
                // Arayüz: çizim sırasında üstte olan kazanır (HUD metninin de üstünde).
                const auto it = uiOrder.find(e);
                if (it != uiOrder.end() && uiPickable(reg, e) && hudBounds(reg, e, m_viewportSize, b) &&
                    insideBox(b, hud))
                    consider(e, kHudRank + 4096 + it->second, b.size.x * b.size.y);
                continue;
            }
            if (hudBounds(reg, e, m_viewportSize, b) && insideBox(b, hud))
                consider(e, kHudRank + b.layer, b.size.x * b.size.y);
            continue;
        }
        if (visualBounds(reg, e, b)) {
            if (insideBox(b, world)) consider(e, b.layer, b.size.x * b.size.y);
        } else {
            const auto& t = view.get<const TransformComponent>(e);
            if (glm::length(world - poseOf(reg, e, t).position) <= markerRadius)
                consider(e, kMarkerRank, 0.f);
        }
    }
    // Prefab'ın iç parçasına tıklamak örneğin kökünü seçer (Godot gibi).
    return best == entt::null ? best : SceneSerializer::outermostInstance(reg, best);
}

void EditorApp::addViewOverlayRect(ImVec2 mn, ImVec2 mx) {
    m_viewOverlayRectsNext.push_back({ mn.x, mn.y, mx.x, mx.y });
}

bool EditorApp::mouseOverViewOverlay() const {
    const ImVec2 mp = ImGui::GetIO().MousePos;
    for (const glm::vec4& r : m_viewOverlayRects)
        if (mp.x >= r.x && mp.x <= r.z && mp.y >= r.y && mp.y <= r.w) return true;
    return false;
}

void EditorApp::spawnTemplate(EntityTemplates::Kind kind, glm::vec2 at) {
    if (m_playing || !m_editScene) return;
    if (m_snap && m_snapMove > 0.f) at = glm::round(at / m_snapMove) * m_snapMove;
    m_selected = EntityTemplates::createFor(*m_editScene, kind, at, m_selected);
    pushHistory();
    if (const auto* tag = m_editScene->getRegistry().try_get<TagComponent>(m_selected))
        m_status = "Eklendi: " + tag->name;
}

// Katman zemini: yarı saydam, yuvarlatılmış "hap". İçerik önce çizilir
// (kanal 1), zemin boyutu içerikten öğrenilip arkasına (kanal 0) konur.
namespace {
struct OverlayPill {
    ImDrawList* dl;
    explicit OverlayPill(ImVec2 at) : dl(ImGui::GetWindowDrawList()) {
        dl->ChannelsSplit(2);
        dl->ChannelsSetCurrent(1);
        ImGui::SetCursorScreenPos(at);
        ImGui::BeginGroup();
    }
    // Zemini çizer, kanalları birleştirir ve kapladığı dikdörtgeni döndürür.
    ImRect finish(float pad) {
        ImGui::EndGroup();
        const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
        const ImRect r(ImVec2(mn.x - pad, mn.y - pad), ImVec2(mx.x + pad, mx.y + pad));
        const auto& pal = EditorTheme::pal();
        dl->ChannelsSetCurrent(0);
        // Sahne her renkte olabilir: hafif gölge + opak'a yakın, panelden bir
        // ton açık zemin katmanı her arka planda seçilir kılar.
        const ImVec4 bg = pal.light ? pal.bg1 : EditorTheme::mix(pal.bg1, pal.bg2, 0.6f);
        dl->AddRectFilled(ImVec2(r.Min.x, r.Min.y + 2.f), ImVec2(r.Max.x, r.Max.y + 3.f),
                          IM_COL32(0, 0, 0, pal.light ? 28 : 70), 12.f);
        dl->AddRectFilled(r.Min, r.Max, EditorTheme::U32(EditorTheme::alpha(bg, 0.96f)), 11.f);
        dl->AddRect(r.Min, r.Max, EditorTheme::U32(pal.border), 11.f);
        dl->ChannelsMerge();
        return r;
    }
};
} // namespace

// ════════════════════════════════════════════════════════════════════════════
//  Sahne araç kutusu — sol üstte: seç/taşı/döndür/ölçekle · kenetle · ekle
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawSceneTools() {
    using EditorUI::Icon;
    using EditorUI::ToolButton;
    const ImVec2 BTN(30.f, 28.f);
    const float pad = 5.f;

    OverlayPill pill(ImVec2(m_viewportTopLeft.x + 10.f + pad, m_viewportTopLeft.y + 10.f + pad));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.f, 0.f));

    struct Tool { const char* id; Icon icon; Gizmo::Mode mode; const char* tip; };
    static const Tool tools[] = {
        { "st_sel", Icon::Cursor, Gizmo::Mode::None,   "Seç  (Q)\nTıkla seç, sürükle taşı." },
        { "st_mov", Icon::Move,   Gizmo::Mode::Move,   "Taşı  (W)\nOklarla tek eksende taşı." },
        { "st_rot", Icon::Rotate, Gizmo::Mode::Rotate, "Döndür  (E)" },
        { "st_scl", Icon::Scale,  Gizmo::Mode::Scale,  "Ölçekle  (R)" },
    };
    for (int i = 0; i < 4; ++i) {
        if (i) ImGui::SameLine();
        if (ToolButton(tools[i].id, tools[i].icon, m_gizmo.mode == tools[i].mode, true,
                       tools[i].tip, BTN))
            m_gizmo.mode = tools[i].mode;
    }

    EditorUI::VSep(16.f);
    // Kenetleme: simgenin yanında durumu yazar (açıkken adım, kapalıyken "Serbest").
    char tip[320];
    std::snprintf(tip, sizeof(tip),
        "Izgaraya kenetle: %s\n"
        "Açıkken taşınan nesneler %.0f px'lik ızgaraya, döndürülenler %.0f° adımlara oturur.\n"
        "Ctrl basılıyken geçici olarak tersine döner. Adımı ▾ menüsünden seç.",
        m_snap ? "AÇIK" : "kapalı", m_snapMove, m_snapAngle);
    char snapLabel[24];
    if (m_snap) std::snprintf(snapLabel, sizeof(snapLabel), "%.0f px", m_snapMove);
    else std::snprintf(snapLabel, sizeof(snapLabel), "Serbest");
    const float snapW = BTN.y + ImGui::CalcTextSize("000 px").x + 12.f;
    const float snapX = ImGui::GetCursorScreenPos().x;
    if (ToolButton("st_snap", Icon::Magnet, m_snap, true, tip, ImVec2(snapW, BTN.y), 0, snapLabel))
        m_snap = !m_snap;
    ImGui::SameLine(0.f, 1.f);
    EditorUI::DropdownArrow("st_snap_more", "##snap_opts", snapX, ImVec2(16.f, BTN.y),
                            true, "Kenetleme adımı");

    EditorUI::VSep(16.f);
    const float addX = ImGui::GetCursorScreenPos().x;
    const float addW = ImGui::CalcTextSize("Ekle").x + BTN.y + 12.f;
    if (ToolButton("st_add", Icon::Plus, ImGui::IsPopupOpen("##viewport_add"), true,
                   "Nesne ekle\nGörünen alanın ortasına eklenir.\n"
                   "İpucu: sahnede sağ tıklayıp tam o noktaya da ekleyebilirsin.",
                   ImVec2(addW, BTN.y), 0, "Ekle")) {
        ImGui::SetNextWindowPos(ImVec2(addX, ImGui::GetItemRectMax().y + 8.f));
        ImGui::OpenPopup("##viewport_add");
    }

    ImGui::PopStyleVar();
    const ImRect r = pill.finish(pad);
    addViewOverlayRect(r.Min, r.Max);

    if (ImGui::BeginPopup("##snap_opts")) {
        ImGui::MenuItem("Izgaraya kenetle", nullptr, &m_snap);
        MenuSection("Taşıma adımı");
        for (float v : { 4.f, 8.f, 16.f, 32.f, 64.f }) {
            char lbl[16]; std::snprintf(lbl, sizeof(lbl), "%.0f px", v);
            if (ImGui::MenuItem(lbl, nullptr, m_snapMove == v)) { m_snapMove = v; m_snap = true; }
        }
        MenuSection("Dönme adımı");
        for (float v : { 5.f, 15.f, 30.f, 45.f, 90.f }) {
            char lbl[16]; std::snprintf(lbl, sizeof(lbl), "%.0f°", v);
            if (ImGui::MenuItem(lbl, nullptr, m_snapAngle == v)) { m_snapAngle = v; m_snap = true; }
        }
        ImGui::Separator();
        ImGui::SetNextItemWidth(110.f);
        ImGui::DragFloat("Özel adım", &m_snapMove, 1.f, 1.f, 256.f, "%.0f px");
        ImGui::EndPopup();
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  Görünüm katmanı — sağ altta yakınlaştırma + "Görünüm ▾" listesi
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawViewportOverlay() {
    using EditorUI::Icon;
    const auto& pal = EditorTheme::pal();
    const ImVec2 BTN(0.f, 28.f);
    const float pad = 5.f;

    char zoomLabel[16];
    std::snprintf(zoomLabel, sizeof(zoomLabel), "%%%d", (int)std::lround(m_zoom * 100.f));
    const float zoomW = ImGui::CalcTextSize("%100").x + 16.f;
    const float viewW = ImGui::CalcTextSize("Görünüm").x + BTN.y + 12.f, arrowW = 16.f;
    const float totalW = zoomW + viewW + arrowW + 2.f * 2.f;

    // Sağ ALT köşe: üst köşeler oyunun ekran yazılarına (skor, can) kalır.
    OverlayPill pill(ImVec2(m_viewportTopLeft.x + m_viewportSize.x - totalW - 10.f - pad,
                            m_viewportTopLeft.y + m_viewportSize.y - BTN.y - 10.f - pad));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.f, 0.f));

    // Yakınlaştırma göstergesi: tıklayınca %100'e döner.
    ImGui::PushStyleColor(ImGuiCol_Text, pal.textDim);
    ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.5f, 0.5f));
    if (ImGui::Selectable(zoomLabel, false, 0, ImVec2(zoomW, BTN.y)))
        m_zoom = 1.f;
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("Yakınlaştırma — tıkla: %%100\nFare tekerleği ile değiştir");

    ImGui::SameLine();
    const float anchorX = ImGui::GetCursorScreenPos().x;
    if (EditorUI::ToolButton("vp_view", Icon::Grid, false, true,
                             "Sahne görünümü seçenekleri", ImVec2(viewW, BTN.y), 0,
                             "Görünüm")) {
        // Liste düğmenin ÜSTÜNE açılır (sahnenin alt kenarındayız).
        ImGui::SetNextWindowPos(ImVec2(anchorX, ImGui::GetItemRectMin().y - 8.f),
                                ImGuiCond_Always, ImVec2(0.f, 1.f));
        ImGui::OpenPopup("##viewport_view");
    }
    ImGui::SameLine(0.f, 1.f);
    if (EditorUI::DropdownArrow("vp_view_more", "##viewport_view", anchorX,
                                ImVec2(arrowW, BTN.y))) {
        // DropdownArrow listeyi aşağı konumlar; burada yukarı açılsın.
        ImGui::SetNextWindowPos(ImVec2(anchorX, ImGui::GetItemRectMin().y - 8.f),
                                ImGuiCond_Always, ImVec2(0.f, 1.f));
    }
    ImGui::PopStyleVar();
    const ImRect r = pill.finish(pad);
    addViewOverlayRect(r.Min, r.Max);

    if (ImGui::BeginPopup("##viewport_view")) {
        MenuSection("Göster");
        ImGui::MenuItem("Izgara", nullptr, &m_showGrid);
        if (bool show = Application::showColliders(); ImGui::MenuItem("Çarpıştırıcılar", "F1", &show))
            Application::setShowColliders(show);
        ImGui::MenuItem("Oyun kamerasının çerçevesi", nullptr, &m_showCamPreview);
        ImGui::MenuItem("Parçacık önizleme", nullptr, &m_particlePreview);
        ImGui::MenuItem("Degrade arka plan", nullptr, &m_showGradient);
        MenuSection("Yakınlaştırma");
        const float presets[] = { 0.25f, 0.5f, 1.f, 2.f, 4.f };
        for (float z : presets) {
            char lbl[16];
            std::snprintf(lbl, sizeof(lbl), "%%%d", (int)(z * 100.f));
            if (ImGui::MenuItem(lbl, nullptr, std::fabs(m_zoom - z) < 0.001f)) m_zoom = z;
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Seçiliye odaklan", "F", false, m_selected != entt::null))
            focusSelected();
        if (ImGui::MenuItem("Başlangıca dön")) { m_camPos = { 0,0 }; m_zoom = 1.f; }
        ImGui::EndPopup();
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  Sağ tık menüsü — tıklanan nesnenin eylemleri ve "buraya ekle"
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawViewportContextMenu() {
    if (!ImGui::BeginPopup("##viewport_ctx")) return;
    auto& reg = m_editScene->getRegistry();
    const bool hasEntity = m_ctxEntity != entt::null && reg.valid(m_ctxEntity);

    auto addHere = [this] {
        EntityTemplates::Kind kind{};
        if (EntityTemplates::drawMenu(kind)) spawnTemplate(kind, m_ctxWorld);
    };

    if (hasEntity) {
        const auto* tag = reg.try_get<TagComponent>(m_ctxEntity);
        MenuSection(tag ? tag->name.c_str() : "Nesne");
        m_selected = m_ctxEntity;
        if (ImGui::MenuItem("Çoğalt", "Ctrl/⌘+D")) duplicateSelected();
        if (ImGui::MenuItem("Odaklan", "F")) focusSelected();
        if (ImGui::MenuItem("Prefab olarak kaydet")) savePrefabOfSelected();
        ImGui::Separator();
        if (ImGui::MenuItem("Sil", "Del")) deleteSelected();
        ImGui::Separator();
        if (ImGui::BeginMenu("Buraya ekle")) {
            addHere();
            ImGui::EndMenu();
        }
    } else {
        addHere();
        ImGui::Separator();
        if (ImGui::MenuItem("Görünümü buraya ortala")) m_camPos = m_ctxWorld;
        if (ImGui::MenuItem("Sahne ayarları")) showSceneSettings();
    }
    ImGui::EndPopup();
}

// ════════════════════════════════════════════════════════════════════════════
//  Boş sahne kartı — kamera dışında hiçbir şey yoksa ilk adımı gösterir
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawViewportEmptyHint() {
    if (!m_editScene) return;
    const auto& reg = m_editScene->getRegistry();
    for (const entt::entity e : reg.view<const TransformComponent>())
        if (!reg.all_of<CameraComponent>(e)) return;

    const auto& pal = EditorTheme::pal();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 size(380.f, 170.f);
    const ImVec2 c(m_viewportTopLeft.x + m_viewportSize.x * 0.5f,
                   m_viewportTopLeft.y + m_viewportSize.y * 0.5f);
    const ImVec2 mn(c.x - size.x * 0.5f, c.y - size.y * 0.5f);
    const ImVec2 mx(mn.x + size.x, mn.y + size.y);
    if (m_viewportSize.x < size.x + 40.f || m_viewportSize.y < size.y + 120.f) return;

    dl->AddRectFilled(mn, mx, EditorTheme::U32(EditorTheme::alpha(pal.bg0, 0.94f)), 16.f);
    dl->AddRect(mn, mx, EditorTheme::U32(pal.border), 16.f);

    // Aksan daire içinde +
    const ImVec2 ic(c.x, mn.y + 36.f);
    dl->AddCircleFilled(ic, 17.f, EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.18f)));
    EditorUI::DrawIcon(dl, EditorUI::Icon::Plus, ic, 8.f, EditorTheme::U32(pal.accent), 2.f);

    auto centered = [&](const char* text, float y, const ImVec4& col) {
        const ImVec2 ts = ImGui::CalcTextSize(text);
        dl->AddText(ImVec2(c.x - ts.x * 0.5f, y), EditorTheme::U32(col), text);
    };
    centered("Sahne henüz boş", mn.y + 62.f, pal.text);
    centered("Sahnede sağ tıkla ya da Proje panelinden", mn.y + 86.f, pal.textDim);
    centered("bir görseli buraya sürükle.", mn.y + 104.f, pal.textDim);

    const float bw = 150.f;
    ImGui::SetCursorScreenPos(ImVec2(c.x - bw * 0.5f, mx.y - 42.f));
    if (EditorUI::FilledButton("empty_add", EditorUI::Icon::Plus, "Nesne ekle",
                               EditorTheme::U32(pal.accent), ImVec2(bw, 30.f))) {
        ImGui::SetNextWindowPos(ImVec2(c.x - bw * 0.5f, ImGui::GetItemRectMax().y + 6.f));
        ImGui::OpenPopup("##viewport_add");
    }
    addViewOverlayRect(mn, mx);
}

// ════════════════════════════════════════════════════════════════════════════
//  Etkinlik çubuğu — solda dikey gezinme (VS Code / Godot çalışma alanları)
//
//  Her öğe bir çalışma alanını öne getirir: panel kapalıysa açar, dock
//  sekmesini seçer ve odaklar. Aktif öğe, hedef paneli şu an görünür olandır.
// ════════════════════════════════════════════════════════════════════════════
namespace {
// Pencere bu karede görünür mü? (dock sekmesi seçili ve pencere çiziliyor)
bool isPanelShown(const char* name) {
    ImGuiWindow* w = ImGui::FindWindowByName(name);
    if (!w || !w->WasActive) return false;
    return !w->DockIsActive || w->DockTabIsVisible;
}
} // namespace

void EditorApp::drawActivityBar(float statusBarHeight) {
    using EditorUI::Icon;
    const auto& pal = EditorTheme::pal();
    constexpr float kBarW = 48.f;
    constexpr float kItem = 44.f;

    // Zemin uygulamanın tuvalidir (host penceresi); çubuk başlık ve durum
    // çubuğuyla tek bir çerçeve oluşturur, paneller bunun içinde kart gibi durur.
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.f, 0.f, 0.f, 0.f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.f, 2.f));
    ImGui::BeginChild("##ActivityBar", ImVec2(kBarW, -statusBarHeight), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const float x = (kBarW - kItem) * 0.5f;
    ImGui::SetCursorPos(ImVec2(x, 6.f));

    struct Item {
        const char* id;
        Icon        icon;
        const char* tip;
        bool        active;
    };
    const Item scene[] = {
        { "act_scene", Icon::Scene,  "Sahne\nNesneleri yerleştir ve düzenle",
          isPanelShown("Sahne###Viewport") },
        { "act_game",  Icon::Camera, "Oyun\nKameranın gördüğü canlı görüntü",
          m_showGameView && isPanelShown(kGameViewWindow) },
        { "act_code",  Icon::Code,   "Kod Editörü\nScript ve shader dosyaları",
          m_showCode && isPanelShown("Kod Editörü") },
    };
    const Item tools[] = {
        { "act_files", Icon::Folder,   "Dosyalar (Ctrl+P)\nProje klasörü",
          isPanelShown("Proje") },
        { "act_console", Icon::Terminal, "Konsol\nMotor günlükleri",
          m_showConsole && isPanelShown("Konsol") },
        { "act_perf",  Icon::Chart,    "Performans\nFPS, kare süresi, draw call",
          m_showProfiler && isPanelShown("Profiler") },
        { "act_tiles", Icon::Grid,     "Tile Paleti\nTilemap boyama",
          m_showTiles && isPanelShown("Tile Paleti") },
    };

    for (int i = 0; i < 3; ++i) {
        ImGui::SetCursorPosX(x);
        if (EditorUI::ActivityButton(scene[i].id, scene[i].icon, scene[i].active,
                                     scene[i].tip, kItem)) {
            if (i == 0) m_focusViewportPanel = true;
            if (i == 1) { m_showGameView = true; m_focusRequest = kGameViewWindow; }
            if (i == 2) { m_showCode = true;     m_focusCodePanel = true; }
        }
    }

    // Grup ayırıcı
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x + 12.f, p.y + 4.f),
                                            ImVec2(p.x + kBarW - 12.f, p.y + 4.f),
                                            EditorTheme::U32(pal.border), 1.f);
        ImGui::Dummy(ImVec2(kBarW, 10.f));
    }

    for (int i = 0; i < 4; ++i) {
        ImGui::SetCursorPosX(x);
        if (EditorUI::ActivityButton(tools[i].id, tools[i].icon, tools[i].active,
                                     tools[i].tip, kItem)) {
            if (i == 0) m_focusProjectPanel = true;
            if (i == 1) { m_showConsole = true;  m_focusRequest = "Konsol"; }
            if (i == 2) { m_showProfiler = true; m_focusProfilerPanel = true; }
            if (i == 3) { m_showTiles = true;    m_focusRequest = "Tile Paleti"; }
        }
    }

    // Altta: ayarlar (tema, yerleşim, yardım) — açılır liste çubuğun sağında.
    ImGui::SetCursorPos(ImVec2(x, ImGui::GetWindowHeight() - kItem - 8.f));
    if (EditorUI::ActivityButton("act_settings", Icon::Gear, ImGui::IsPopupOpen("##settings"),
                                 "Ayarlar\nTema, yerleşim, kısayollar", kItem)) {
        ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMax().x + 6.f,
                                       ImGui::GetItemRectMax().y),
                                ImGuiCond_Always, ImVec2(0.f, 1.f));
        ImGui::OpenPopup("##settings");
    }
    // Açılıştaki panel odaklamaları açık listeleri kapatır; istek birkaç kare bekler.
    if (m_openSettings && ImGui::GetFrameCount() > 5) {
        m_openSettings = false;
        ImGui::SetNextWindowPos(ImVec2(ImGui::GetWindowPos().x + kBarW + 6.f,
                                       ImGui::GetWindowPos().y + ImGui::GetWindowHeight() - 8.f),
                                ImGuiCond_Always, ImVec2(0.f, 1.f));
        ImGui::OpenPopup("##settings");
    }
    if (ImGui::BeginPopup("##settings")) {
        MenuSection("Tema");
        drawThemeGallery();
        ImGui::Separator();
        if (ImGui::MenuItem("Yerleşimi sıfırla")) m_resetLayout = true;
        if (ImGui::MenuItem("Bütün ayarlar...", "Ctrl/⌘+,"))
            openSettings(m_hasProject ? SettingsWindow::Page::General
                                      : SettingsWindow::Page::EditorRendering);
        if (m_updates.enabled() &&
            ImGui::MenuItem("Güncellemeleri denetle", nullptr, &m_checkUpdates)) {
            if (m_checkUpdates) m_updates.start();
            persistEditorPreferences();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Hızlı Komut...", "Ctrl/⌘+K")) m_openCommandPalette = true;
        if (ImGui::MenuItem("Kısayollar ve Hakkında")) m_openAboutPopup = true;
        ImGui::EndPopup();
    }

    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

// ════════════════════════════════════════════════════════════════════════════
//  Dock yerleşimi (ilk açılış)
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::setupDockLayout(unsigned int dockspaceId) {
    ImGui::DockBuilderRemoveNode(dockspaceId);
    ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->Size);

    //  ┌──────────┬──────────────────────────┬────────────┐
    //  │Hiyerarşi │  Sahne │ Oyun │ Kod      │ Inspector  │
    //  │          │                          │ (Tile      │
    //  │          ├──────────────────────────┤  Paleti)   │
    //  │          │  Proje │ Konsol │ ...    │            │
    //  └──────────┴──────────────────────────┴────────────┘
    // Sahneyle çalışan paneller yanlarda, dosyalarla çalışanlar altta; Sahne
    // görünümü daima en büyük alanı alır.
    ImGuiID center = dockspaceId;
    // Inspector özellik ızgarası (etiket + alan) için sağ sütun geniştir.
    ImGuiID left   = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left,  0.16f, nullptr, &center);
    ImGuiID right  = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.31f, nullptr, &center);
    ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down,  0.30f, nullptr, &center);

    ImGui::DockBuilderDockWindow("Hiyerarşi", left);
    ImGui::DockBuilderDockWindow("Inspector", right);
    ImGui::DockBuilderDockWindow("Tile Paleti", right);
    ImGui::DockBuilderDockWindow("Proje", bottom);
    ImGui::DockBuilderDockWindow("Konsol", bottom);
    ImGui::DockBuilderDockWindow("Profiler", bottom);
    ImGui::DockBuilderDockWindow("Animasyon", bottom);
    ImGui::DockBuilderDockWindow("Sahne###Viewport", center);
    ImGui::DockBuilderDockWindow(kGameViewWindow, center);
    ImGui::DockBuilderDockWindow("Kod Editörü", center);
    ImGui::DockBuilderFinish(dockspaceId);

    // Açılışta seçili sekmeler: ortada Sahne, altta Proje. Aynı karede kod
    // editörüne odak istendiyse (dosya açıldı) ortada o kalır.
    m_focusProjectPanel = true;
    if (!m_focusCodePanel) m_focusViewportPanel = true;
}

// ════════════════════════════════════════════════════════════════════════════
//  Play / Stop
// ════════════════════════════════════════════════════════════════════════════
// ════════════════════════════════════════════════════════════════════════════
//  Script hot reload — derlenen modülü çalışırken yükle
//  Modülün kodu (script sınıfları, fabrika fonksiyonları, zamanlayıcı ve olay
//  geri çağrıları) kapanmadan önce hiçbir yerde kalmamalı: oynanıyorsa oyun
//  durdurulur, düzenleme sahnesindeki bağlar bırakılır; yeni modül
//  yüklendikten sonra script'ler adlarıyla yeniden bağlanır ve oyun
//  yeniden başlatılır.
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::unloadScripts() {
    if (!ScriptModule::loaded()) return;
    if (m_playing) stopPlay();
    SceneManager::processPending();
    if (m_editScene) ScriptRegistry::releaseBindings(m_editScene->getRegistry());
    ScriptModule::unload();
}

void EditorApp::switchScriptProject(const std::string& root) {
    if (!m_hotReload.enabled()) return;
    unloadScripts();
    m_hotReload.setProject(root.empty() ? std::filesystem::path{} : std::filesystem::path(root));
    // Kod editörü: yazarken denetim bu projenin derleme ayarlarıyla.
    if (root.empty()) {
        m_code.setSyntaxChecker({});
    } else {
        m_code.setSyntaxChecker([projectRoot = std::filesystem::path(root)](
                                    const std::string& path, const std::string& text,
                                    std::vector<CodeDiagnostic>& out) {
            const std::filesystem::path file = std::filesystem::u8path(path);
            if (!FileUtil::isInside(file, projectRoot)) return false;   // başka projenin dosyası
            const ScriptBuilder::CheckResult result = ScriptBuilder::checkSyntax(projectRoot, file, text);
            if (!result.ran) return false;
            out = diagnosticsForFile(result.diagnostics, file);
            return true;
        });
    }
    if (root.empty()) return;
    // Güncel modül varsa beklemeden yüklenir; arka plandaki derleme yine doğrular.
    ScriptBuilder::Request request;
    request.projectRoot = root;
    if (ScriptBuilder::upToDate(request)) {
        reloadScripts(/*announce=*/false);
        return;
    }
    // Derleyici yok ama hazır derlenmiş modül var (şablonla gelen): yüklenir;
    // script'leri değiştirmek için derleyici gerekir.
    ScriptBuilder::Toolchain toolchain;
    std::string error;
    std::error_code ec;
    if (!ScriptBuilder::findToolchain(toolchain, error) &&
        ScriptBuilder::moduleCompatible(m_hotReload.moduleFile())) {
        reloadScripts(/*announce=*/false);
        m_status = "Script'ler hazır derlenmiş haliyle yüklendi. Değiştirmek için derleyici "
                   "gerekir (durum çubuğundaki DERLEYİCİ YOK).";
    }
}

void EditorApp::installScriptCompiler() {
    m_openInstallCompilerPopup = true;   // önce ne kurulacağı söylenir
}

void EditorApp::drawInstallCompilerPopup() {
    const char* kTitle = "Script derleyicisi kurulsun mu?";
    if (m_openInstallCompilerPopup) { ImGui::OpenPopup(kTitle); m_openInstallCompilerPopup = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.f);
    ImGui::TextUnformatted("Oyun script'leri (C++) bir derleyiciyle derlenir. Bu bilgisayarda henüz yok.");
    ImGui::Spacing();
#if defined(_WIN32)
    ImGui::TextUnformatted("Kurulacak: Microsoft Visual Studio Build Tools 2022 (yalnız C++ derleyicisi).");
    ImGui::TextDisabled("İndirme yaklaşık 2-6 GB. Windows yönetici izni ister; kurulum kendi "
                        "penceresinde ilerler. Bitince editörü yeniden açmanız gerekmez.");
#elif defined(__APPLE__)
    ImGui::TextUnformatted("Kurulacak: Apple Xcode Komut Satırı Araçları (Xcode'un tamamı değil).");
    ImGui::TextDisabled("İndirme yaklaşık 1-2 GB. Apple'ın kurulum penceresi açılır; onay "
                        "verince kurulum orada ilerler.");
#else
    ImGui::TextUnformatted("Dağıtımınızın paket yöneticisiyle clang ya da g++ kurun.");
#endif
    ImGui::TextDisabled("Script'ler kurulum bitince kendiliğinden derlenir.");
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    if (ImGui::Button("Kurulumu başlat", ImVec2(150, 0))) {
        startScriptCompilerInstall();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Vazgeç", ImVec2(100, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void EditorApp::startScriptCompilerInstall() {
    ScriptBuilder::requestToolchainInstall();
#if defined(_WIN32)
    m_status = "Visual Studio Build Tools (C++) kurulumu başlatıldı; indirme birkaç GB "
               "sürebilir. Kurulum bitince script'ler kendiliğinden derlenir.";
#else
    m_status = "Xcode Komut Satırı Araçları kurulumu açıldı. Kurulum bitince script'ler "
               "kendiliğinden derlenir.";
#endif
    LOG_INFO(m_status);
}

void EditorApp::reloadScripts(bool announce) {
    const bool wasPlaying = m_playing;
    if (wasPlaying) stopPlay();
    // Durdur, oyun sahnelerini bir sonraki karede siler; modül kapanmadan ÖNCE
    // silinmeleri gerekir (script örnekleri ve fabrikaları modülün kodudur).
    // onUpdate sahne güncellemesinin dışında çalıştığı için burada güvenlidir.
    SceneManager::processPending();
    if (m_editScene) ScriptRegistry::releaseBindings(m_editScene->getRegistry());
    ScriptModule::unload();

    std::string error;
    ScriptModule::setModulePath(m_hotReload.moduleFile());
    if (!ScriptModule::load(error)) {
        m_status = "Script modülü yüklenemedi: " + error;
        LOG_ERROR(m_status);
        return;
    }
    if (m_editScene) {
        auto& reg = m_editScene->getRegistry();
        std::vector<std::pair<entt::entity, std::string>> bound;
        reg.view<NativeScriptComponent>().each([&](entt::entity e, NativeScriptComponent& ns) {
            if (!ns.scriptName.empty()) bound.emplace_back(e, ns.scriptName);
        });
        for (const auto& [e, name] : bound) ScriptRegistry::bindTo(reg, e, name);
    }
    ScriptRegistry::logRegistered();
    if (wasPlaying) startPlay();
    if (!announce) return;
    char secs[32];
    std::snprintf(secs, sizeof(secs), "%.1f", m_hotReload.lastBuildSeconds());
    m_status = std::string("Script'ler güncellendi (") + secs + " sn)" +
               (wasPlaying ? " — oyun yeni kodla yeniden başladı" : "");
}

void EditorApp::startPlay() {
    m_paused = false; m_stepOnce = false;
    if (m_playing || !m_editScene) return;
    m_animation.endPreview(m_editScene.get());   // oyun önizlemesiz sahneyle başlar
    namespace fs = std::filesystem;
    // Düzenlenen sahne (kaydedilmemiş değişiklikler dahil) gizli bir klasöre
    // AYNI dosya adıyla yazılır ve oyundaki gibi RuntimeScene olarak açılır.
    // Klasör Durdur'a kadar yaşar: script'in reloadScene'i düzenlenen hali
    // yeniden yükler. Diğer sahnelere geçişler (loadScene) diskteki dosyalardır.
    std::error_code ec;
    const fs::path playDir = fs::path(m_projectRoot) / kPlayTempDir;
    fs::create_directories(playDir, ec);
    std::string fileName = fs::path(m_scenePath).filename().string();
    if (fileName.empty()) fileName = "Sahne.json";
    const fs::path playFile = playDir / fileName;
    if (!SceneSerializer::serialize(*m_editScene, playFile.string())) {
        m_status = "Oynatılamadı: sahne yazılamadı";
        return;
    }

    // Dışarıda (çizim programında) değişen resimler oyunda güncel görünsün.
    if (const int changed = AssetManager::reloadChanged())
        LOG_INFO("Değişen " << changed << " doku yeniden yüklendi.");
    GameData::clear();                         // her Oynat taze bir oyundur
    // Oyun kayıtları (GameData::save) editörde projenin içinde kalır.
    GameData::setSaveDirectory(std::filesystem::path(m_projectRoot) / ".myengine" / "saves");
    RuntimeScene::setMusicEnabled(m_playMusic);
    m_playSession = std::make_unique<PlaySession>();   // sahne kurulmadan önce: tohum, girdi
    auto scene = std::make_shared<RuntimeScene>(playFile.string());
    if (!scene->isLoaded()) {
        m_playSession.reset();
        fs::remove_all(playDir, ec);
        m_status = "Oynatılamadı: sahne kurulamadı (Konsol'a bakın)";
        return;
    }
    SceneManager::clear();
    SceneManager::pushScene(scene);
    m_playing = true;
    m_selected = entt::null;
    m_status = "Oynanıyor";
    LOG_INFO("Editor: PLAY");
}

void EditorApp::onQuitRequested() {
    // Oyunun "Çıkış" düğmesi editörü kapatmaz: oynatma durur, sahne düzenlemeye döner.
    if (m_playing) {
        stopPlay();
        m_status = "Oyun çıkış istedi: oynatma durduruldu";
    }
}

void EditorApp::stopPlay() {
    m_paused = false; m_stepOnce = false; m_scenePaused = false;
    if (!m_playing) return;
    SceneManager::clear();         // oyun sahnelerini (ve süren geçişi) at
    SceneManager::processPending();   // hemen: oyun bir kare daha güncellenmesin
    m_playSession.reset();         // sesler susar; girdi, fare, ses düzeyi, tohum geri gelir
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::path(m_projectRoot) / kPlayTempDir, ec);
    m_playing = false;
    m_selected = entt::null;
    m_status = "Düzenleme";
    Localization::setLanguage(m_gameLanguage);   // oyun setLanguage dediyse
    LOG_INFO("Editor: STOP");
}

// ════════════════════════════════════════════════════════════════════════════
//  Çeviri tabloları
// ════════════════════════════════════════════════════════════════════════════
namespace {
// Menülerde dilin adı ("en" → "İngilizce (en)"); bilinmeyen kod olduğu gibi.
std::string languageLabel(const std::string& code) {
    static const std::unordered_map<std::string, const char*> names = {
        { "tr", "Türkçe" }, { "en", "İngilizce" }, { "de", "Almanca" }, { "fr", "Fransızca" },
        { "es", "İspanyolca" }, { "it", "İtalyanca" }, { "pt", "Portekizce" }, { "ru", "Rusça" },
        { "ja", "Japonca" }, { "zh", "Çince" }, { "ko", "Korece" }, { "ar", "Arapça" },
        { "pl", "Lehçe" }, { "nl", "Felemenkçe" }, { "az", "Azerbaycanca" }, { "uk", "Ukraynaca" },
    };
    const auto it = names.find(code.substr(0, code.find('_')));
    return it == names.end() ? code : std::string(it->second) + " (" + code + ")";
}
} // namespace

void EditorApp::refreshTranslations(bool force) {
    namespace fs = std::filesystem;
    std::vector<fs::path> files;
    std::string sig = m_hasProject ? m_projectRoot : std::string();
    if (m_hasProject) {
        std::error_code ec;
        const fs::path root = fs::u8path(m_projectRoot);
        if (fs::is_regular_file(root / "translations.csv", ec)) files.push_back(root / "translations.csv");
        if (fs::is_directory(root / "translations", ec)) {
            for (auto it = fs::recursive_directory_iterator(root / "translations", ec);
                 !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                std::string ext = it->path().extension().string();
                std::transform(ext.begin(), ext.end(), ext.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (it->is_regular_file(ec) && ext == ".csv") files.push_back(it->path());
            }
        }
        std::sort(files.begin(), files.end());
        for (const fs::path& f : files) {
            const long long stamp = static_cast<long long>(fs::last_write_time(f, ec).time_since_epoch().count());
            sig += "|" + f.generic_u8string() + ":" + std::to_string(stamp) + ":" +
                   std::to_string(static_cast<unsigned long long>(fs::file_size(f, ec)));
        }
    }
    if (!force && sig == m_translationSig) return;
    const bool first = m_translationSig.empty();
    m_translationSig = sig;
    Localization::clear();
    if (!m_hasProject) return;
    ProjectInfo info;
    ProjectSettings::load(m_projectRoot, info);
    m_gameLanguage = info.game.language.empty() ? "auto" : info.game.language;
    // Arayüz, oyunun pencere boyutuna göre tasarlanır (Sahne görüntüsünde de).
    UI::setReferenceSize({ static_cast<float>(info.game.width), static_cast<float>(info.game.height) });
    int loaded = 0;
    for (const fs::path& f : files) {
        std::string error;
        if (Localization::loadCsv(f.u8string(), &error)) ++loaded;
        else LOG_WARN(error);
    }
    if (!m_playing) Localization::setLanguage(m_gameLanguage);
    if (loaded > 0 && !first)
        m_status = "Çeviriler yenilendi: " + std::to_string(Localization::languages().size()) + " dil";
}

void EditorApp::setGameLanguage(const std::string& code) {
    m_gameLanguage = code.empty() ? "auto" : code;
    Localization::setLanguage(m_gameLanguage);
    ProjectInfo info;
    ProjectSettings::load(m_projectRoot, info);
    info.game.language = m_gameLanguage;
    if (info.formatVersion == 0) info.formatVersion = ProjectSettings::kFormatVersion;
    if (ProjectSettings::save(m_projectRoot, info))
        m_status = "Oyun dili: " + (m_gameLanguage == "auto" ? std::string("otomatik (sistem dili)")
                                                             : languageLabel(m_gameLanguage));
    else
        m_status = "project.json yazılamadı";
}

void EditorApp::drawLanguageMenu() {
    if (!ImGui::BeginMenu("Oyun dili", m_hasProject)) {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Metinler translations.csv tablosundan bu dilde gösterilir;\n"
                              "dışa aktarılan oyun da bu dille açılır.");
        return;
    }
    const std::string system = Localization::systemLanguage();
    const std::string autoLabel = "Otomatik (oyuncunun dili" +
        (system.empty() ? std::string(")") : ": " + system + ")");
    if (ImGui::MenuItem(autoLabel.c_str(), nullptr, m_gameLanguage == "auto"))
        setGameLanguage("auto");
    const std::vector<std::string> langs = Localization::languages();
    if (!langs.empty()) ImGui::Separator();
    for (const std::string& code : langs)
        if (ImGui::MenuItem(languageLabel(code).c_str(), nullptr, m_gameLanguage == code))
            setGameLanguage(code);
    if (langs.empty()) {
        ImGui::Separator();
        ImGui::TextDisabled("Projede çeviri tablosu yok.\n"
                            "Proje köküne translations.csv ekleyin:\n"
                            "  anahtar,tr,en\n"
                            "  MENU_START,Başla,Start");
    }
    ImGui::EndMenu();
}

// ════════════════════════════════════════════════════════════════════════════
//  Tema menüsü / gradient / çıkış onayı
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawThemeMenu() {
    if (!ImGui::BeginMenu("Tema")) return;
    drawThemeGallery();
    ImGui::EndMenu();
}

void EditorApp::drawThemeGallery() {
    // Galeri: her tema, kendi renkleriyle çizilmiş küçük bir editör
    // önizlemesidir. Tıklamak menüyü kapatmaz; temalar yan yana denenebilir.
    const auto& cur = EditorTheme::pal();
    const ImVec2 card(136.f, 70.f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int i = 0; i < static_cast<int>(EditorTheme::Id::COUNT); ++i) {
        const auto id = static_cast<EditorTheme::Id>(i);
        const EditorTheme::Palette p = EditorTheme::palette(id);
        if (i % 2) ImGui::SameLine(0.f, 10.f);
        ImGui::PushID(i);
        const bool clicked = ImGui::InvisibleButton("##theme", ImVec2(card.x, card.y + 24.f));
        const bool hov = ImGui::IsItemHovered();
        const bool sel = m_theme == id;
        const ImVec2 mn = ImGui::GetItemRectMin();
        const ImVec2 mx(mn.x + card.x, mn.y + card.y);
        auto col = [](const ImVec4& v) { return EditorTheme::U32(v); };

        dl->AddRectFilled(mn, mx, col(p.canvas), 10.f);
        // başlık: logo noktası + ortada Oynat hapı
        dl->AddCircleFilled(ImVec2(mn.x + 11.f, mn.y + 9.f), 3.5f, col(p.accent));
        dl->AddRectFilled(ImVec2(mn.x + card.x * 0.5f - 11.f, mn.y + 5.f),
                          ImVec2(mn.x + card.x * 0.5f + 11.f, mn.y + 13.f), col(p.accent2), 4.f);
        // sol panel: seçili satır aksan renginde
        const ImVec2 lp0(mn.x + 6.f, mn.y + 18.f), lp1(mn.x + 44.f, mx.y - 6.f);
        dl->AddRectFilled(lp0, lp1, col(p.bg0), 5.f);
        dl->AddRectFilled(ImVec2(lp0.x + 4.f, lp0.y + 6.f), ImVec2(lp1.x - 4.f, lp0.y + 12.f),
                          col(EditorTheme::alpha(p.accent, 0.85f)), 2.f);
        for (int r = 0; r < 3; ++r)
            dl->AddRectFilled(ImVec2(lp0.x + 5.f, lp0.y + 17.f + r * 8.f),
                              ImVec2(lp1.x - 8.f - r * 4.f, lp0.y + 20.f + r * 8.f),
                              col(EditorTheme::alpha(p.textDim, 0.7f)), 1.5f);
        // sahne görünümü: temanın degradesi + bir nesne
        const ImVec2 v0(mn.x + 48.f, mn.y + 18.f), v1(mx.x - 6.f, mx.y - 6.f);
        const ImU32 top = ImGui::ColorConvertFloat4ToU32(ImVec4(p.gradTop[0], p.gradTop[1], p.gradTop[2], 1.f));
        const ImU32 bot = ImGui::ColorConvertFloat4ToU32(ImVec4(p.gradBot[0], p.gradBot[1], p.gradBot[2], 1.f));
        dl->AddRectFilledMultiColor(v0, v1, top, top, bot, bot);
        const ImVec2 oc((v0.x + v1.x) * 0.5f, (v0.y + v1.y) * 0.5f + 2.f);
        dl->AddRectFilled(ImVec2(oc.x - 9.f, oc.y - 9.f), ImVec2(oc.x + 9.f, oc.y + 9.f),
                          col(p.accent), 3.f);
        dl->AddRect(ImVec2(oc.x - 12.f, oc.y - 12.f), ImVec2(oc.x + 12.f, oc.y + 12.f),
                    col(p.accentHi), 3.f, 0, 1.2f);

        dl->AddRect(mn, mx, col(sel ? cur.accent : (hov ? cur.textDim : cur.border)), 10.f, 0,
                    sel ? 2.f : 1.f);
        dl->AddText(ImVec2(mn.x + 3.f, mx.y + 5.f), col(sel || hov ? cur.text : cur.textDim),
                    EditorTheme::name(id));
        if (clicked && !sel) {
            m_theme = id;
            EditorTheme::Apply(m_theme);     // anında uygula
            m_status = std::string("Tema: ") + EditorTheme::name(id);
            persistEditorPreferences();
        }
        ImGui::PopID();
    }
}

void EditorApp::drawGradientBackground(float vw, float vh) {
    // Editör kamerasının gördüğü dünya dikdörtgenini kapla; tema gradient renkleri.
    EditorTheme::Palette p = EditorTheme::palette(m_theme);
    glm::vec4 top = { p.gradTop[0], p.gradTop[1], p.gradTop[2], 1.f };
    glm::vec4 bot = { p.gradBot[0], p.gradBot[1], p.gradBot[2], 1.f };

    float halfW = (vw * 0.5f) / m_zoom;
    float halfH = (vh * 0.5f) / m_zoom;
    glm::vec3 center = { m_camPos.x, m_camPos.y, 0.f };
    glm::vec2 size = { halfW * 2.2f, halfH * 2.2f };   // biraz taşır (kenar boşluğu olmasın)

    // alt köşeler = bot, üst köşeler = top (dikey degrade)
    Renderer2D::drawQuadGradient(center, size, bot, bot, top, top);
}

void EditorApp::requestQuit() {
    if (m_code.anyDirty() || m_dirty) { m_quitRequested = true; m_openQuitPopup = true; }
    else quit();
}

void EditorApp::reloadSceneFromDisk() {
    auto sc = std::make_shared<Scene>("Editor");
    if (!SceneSerializer::deserialize(*sc, m_scenePath)) {
        m_status = "Sahne dosyası okunamadı: " + m_scenePath + " — " + SceneSerializer::lastError();
        return;
    }
    m_animation.reset();   // eski sahnenin önizlemesi sahneyle birlikte gider
    m_editScene = sc;
    m_selected = entt::null;
    m_history.reset(*m_editScene);   // diskteki hal = kaydedilmiş hal
    clearAutosave();
    markDirty(false);
    m_status = "Sahne JSON'dan tazelendi: " + m_scenePath;
}

void EditorApp::drawSceneChangedPopup() {
    const char* title = "Sahne dosyası değişti";
    if (m_openSceneChangedPopup) { ImGui::OpenPopup(title); m_openSceneChangedPopup = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextUnformatted("Açık sahnenin dosyası kod editöründe kaydedildi, ama sahnede");
    ImGui::TextUnformatted("kaydedilmemiş değişiklikler var.");
    ImGui::Separator();
    if (ImGui::Button("Dosyadaki hali yükle", ImVec2(170, 0))) {
        reloadSceneFromDisk();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Sahnedeki değişiklikleri koru", ImVec2(210, 0))) {
        // Sahne kirli kalır; kaydedilince dosyadaki metin değişikliklerinin üstüne yazar.
        m_status = "Sahnedeki değişiklikler korundu; kaydedince dosyanın üstüne yazılır.";
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void EditorApp::drawQuitConfirmPopup() {
    if (m_openQuitPopup) { ImGui::OpenPopup("Kaydedilmemiş Değişiklikler"); m_openQuitPopup = false; }

    // ortala
    ImVec2 cn = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(cn, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

    if (ImGui::BeginPopupModal("Kaydedilmemiş Değişiklikler", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Kaydedilmemiş değişiklikler var:");
        ImGui::Separator();
        if (m_dirty)
            ImGui::BulletText("Sahne: %s", m_scenePath.c_str());
        for (auto& d : m_code.dirtyList())
            ImGui::BulletText("%s", d.c_str());
        ImGui::Separator();

        if (ImGui::Button("Kaydet ve Çık", ImVec2(130, 0))) {
            const bool codeSaved = m_code.saveAll();
            if (m_dirty) saveScene();
            if (codeSaved && !m_dirty) {
                m_quitRequested = false;
                ImGui::CloseCurrentPopup();
                quit();
            } else {
                m_status = "Çıkış durduruldu: bazı değişiklikler kaydedilemedi.";
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Kaydetmeden Çık", ImVec2(140, 0))) {
            clearAutosave();   // değişiklikler bilerek atıldı: kurtarma önerilmesin
            ImGui::CloseCurrentPopup();
            quit();
        }
        ImGui::SameLine();
        if (ImGui::Button("İptal", ImVec2(90, 0))) {
            m_quitRequested = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  Kamera / koordinat yardımcıları
// ════════════════════════════════════════════════════════════════════════════
glm::mat4 EditorApp::editorViewProj(float vpW, float vpH) const {
    CameraComponent cam; cam.zoom = m_zoom;
    glm::mat4 proj = cam.getProjection(vpW, vpH);
    glm::mat4 view = glm::translate(glm::mat4(1.f),
                       glm::vec3(-m_camPos.x, -m_camPos.y, 0.f));
    return proj * view;
}

// Viewport-içi piksel (sol-üst köken) → dünya koordinatı
glm::vec2 EditorApp::screenToWorld(const glm::vec2& localPx) const {
    float nx = (localPx.x / m_viewportSize.x) * 2.f - 1.f;
    float ny = 1.f - (localPx.y / m_viewportSize.y) * 2.f;   // Y ters
    glm::mat4 inv = glm::inverse(m_lastEditVP);
    glm::vec4 w = inv * glm::vec4(nx, ny, 0.f, 1.f);
    return { w.x, w.y };
}

// Dünya koordinatı → ekran (ImGui) koordinatı; sahne görüntüsünün üstüne
// çizilen işaret ve çerçeveler için.
glm::vec2 EditorApp::worldToScreen(const glm::vec2& world) const {
    const glm::vec4 clip = m_lastEditVP * glm::vec4(world.x, world.y, 0.f, 1.f);
    const float w = std::abs(clip.w) > 1e-6f ? clip.w : 1.f;
    return { m_viewportTopLeft.x + (clip.x / w * 0.5f + 0.5f) * m_viewportSize.x,
             m_viewportTopLeft.y + (0.5f - clip.y / w * 0.5f) * m_viewportSize.y };
}

// ════════════════════════════════════════════════════════════════════════════
//  v3 — Düzenleme eylemleri
// ════════════════════════════════════════════════════════════════════════════
bool EditorApp::pushHistory(bool force) {
    if (m_playing || !m_editScene) return false;
    if (!force) {
        // Stres testi gibi devasa sahnelerde her etkileşimde MB'larca JSON
        // dump'lamak hissedilir takılma yaratır — otomatik kayıt askıya alınır.
        int ents = (int)m_editScene->getRegistry().view<TagComponent>().size();
        if (ents > 5000) {
            m_status = "Geçmiş askıda (>5000 entity — stres modu)";
            // Değişiklik karşılaştırılamaz ama kaybolmamalı: kapanışta soru
            // çıksın ve otomatik kayıt çalışsın.
            markDirty(true);
            return false;
        }
    }
    // Önizlemenin geçici değerleri geçmişe girmesin.
    AnimationPanel::Suspend noPreview(m_animation, m_editScene.get());
    if (m_history.push(*m_editScene)) { markDirty(!m_history.atSaved()); return true; }
    return false;
}

void EditorApp::doUndo() {
    if (m_playing) return;
    m_animation.endPreview(m_editScene.get());
    if (m_history.undo(m_editScene)) {
        m_animation.reset();
        m_selected = entt::null;      // handle'lar yeniden kuruldu
        markDirty(!m_history.atSaved());   // kaydedilmiş hale dönüldüyse temiz
        m_status = "Geri alındı";
    }
}

void EditorApp::doRedo() {
    if (m_playing) return;
    m_animation.endPreview(m_editScene.get());
    if (m_history.redo(m_editScene)) {
        m_animation.reset();
        m_selected = entt::null;
        markDirty(!m_history.atSaved());
        m_status = "Yinelendi";
    }
}

void EditorApp::duplicateSelected() {
    if (m_playing || m_selected == entt::null || !m_editScene) return;
    entt::entity h = SceneSerializer::duplicateEntity(*m_editScene, m_selected);
    if (h != entt::null) {
        Hierarchy::makeNameUnique(m_editScene->getRegistry(), h);   // "Coin" → "Coin 2"
        m_selected = h;
        pushHistory();
        m_status = "Çoğaltıldı";
    }
}

void EditorApp::deleteSelected() {
    if (m_playing || m_selected == entt::null || !m_editScene) return;
    if (!m_editScene->getRegistry().valid(m_selected)) { m_selected = entt::null; return; }
    m_editScene->destroyEntity(Entity(m_selected, m_editScene.get()));
    m_selected = entt::null;
    pushHistory();
    m_status = "Silindi";
}

void EditorApp::focusSelected() {
    if (m_selected == entt::null || !m_editScene) return;
    auto& reg = m_editScene->getRegistry();
    if (!reg.valid(m_selected)) return;
    if (reg.all_of<TransformComponent>(m_selected)) {
        m_camPos = Hierarchy::world(reg, m_selected).position;
        m_status = "Odaklandı";
    }
}

void EditorApp::saveScene() {
    if (m_playing || !m_editScene) return;
    AnimationPanel::Suspend noPreview(m_animation, m_editScene.get());   // önizlemesiz kaydet
    if (SceneSerializer::serialize(*m_editScene, m_scenePath)) {
        clearAutosave();
        m_history.markSaved(*m_editScene);
        markDirty(false);
        m_status = "Kaydedildi: " + m_scenePath;
        persistEditorPreferences();
    } else {
        m_status = "KAYDEDİLEMEDİ: " + m_scenePath;
    }
}

void EditorApp::openScene(const std::string& path, bool force) {
    if (m_dirty && !force) {
        m_status = "Sahne açılmadı: önce değişiklikleri kaydedin.";
        return;
    }
    auto sc = std::make_shared<Scene>("Editor");
    if (SceneSerializer::deserialize(*sc, path)) {
        m_animation.reset();   // eski sahnenin önizlemesi sahneyle birlikte gider
        m_editScene = sc;
        m_selected  = entt::null;
        m_scenePath = path;
        m_history.reset(*m_editScene);
        // Kamerayı sahnenin kamerasına getir: açılan sahne boş görünmesin.
        const entt::entity cam = m_editScene->getPrimaryCamera();
        if (cam != entt::null) {
            const auto& t = m_editScene->getRegistry().get<TransformComponent>(cam);
            m_camPos = { t.position.x, t.position.y };
        }
        markDirty(false);
        const std::string rel = relativeToProject(path);
        m_status = rel.size() > 12 && rel.compare(rel.size() - 12, 12, ".prefab.json") == 0
            ? "Prefab düzenleniyor: " + rel + " — kaydedince bütün örnekler güncellenir"
            : "Açıldı: " + rel;
        persistEditorPreferences();
        checkAutosave();
    } else {
        m_status = "Açılamadı: " + relativeToProject(path) + " — " + SceneSerializer::lastError();
    }
}

void EditorApp::newScene(bool force) {
    if (m_playing) return;
    if (m_dirty && !force) {
        m_status = "Yeni sahne oluşturulmadı: önce değişiklikleri kaydedin.";
        return;
    }
    m_openNewScenePopup = true;
}

void EditorApp::loadBlankScene() {
    m_animation.reset();
    m_editScene = std::make_shared<Scene>("Editor");
    // Her sahnenin bir kamerası olmalı; yoksa Oynat'ta hiçbir şey görünmez.
    EntityTemplates::buildScene(*m_editScene, EntityTemplates::SceneKind::Empty);
    m_selected = entt::null;
    m_camPos = { 0.f, 0.f };
    m_scenePath = (std::filesystem::path(m_projectRoot) / "Sahne.json").string();
    m_history.reset(*m_editScene);
    markDirty(false);
}

bool EditorApp::createScene(const std::string& name, int templateKind) {
    namespace fs = std::filesystem;
    if (m_playing || name.empty()) return false;
    const fs::path target = fs::path(m_projectRoot) / (name + ".json");
    std::error_code ec;
    if (fs::exists(target, ec)) return false;

    Scene scene("Editor");
    EntityTemplates::buildScene(scene, static_cast<EntityTemplates::SceneKind>(templateKind));
    if (!SceneSerializer::serialize(scene, target.string())) {
        m_status = "Sahne oluşturulamadı: " + target.filename().string();
        return false;
    }
    m_sceneListDirty = true;
    openScene(target.string(), /*force=*/true);

    // Projenin ilk sahnesi oyunun da başlangıç sahnesi olur.
    const std::string rel = relativeToProject(target.string());
    if (m_startScene.empty() && ProjectSettings::findSceneFiles(m_projectRoot).size() <= 1 &&
        ProjectSettings::setStartScene(target.string(), m_projectRoot))
        m_startScene = rel;
    m_status = "Yeni sahne: " + rel;
    return true;
}

void EditorApp::showSceneSettings() {
    // Seçim yokken Inspector sahnenin kendisini (yerçekimi, müzik,
    // başlangıç sahnesi) gösterir.
    m_selected = entt::null;
    m_focusRequest = "Inspector";
}

void EditorApp::drawNewScenePopup() {
    namespace fs = std::filesystem;
    using EntityTemplates::SceneKind;
    const char* kTitle = "Yeni Sahne";
    if (m_openNewScenePopup) {
        m_openNewScenePopup = false;
        std::error_code ec;
        std::string name = "YeniSahne";
        for (int n = 2; fs::exists(fs::path(m_projectRoot) / (name + ".json"), ec); ++n)
            name = "YeniSahne" + std::to_string(n);
        std::snprintf(m_newSceneName, sizeof(m_newSceneName), "%s", name.c_str());
        m_newSceneKind = 0;
        ImGui::OpenPopup(kTitle);
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(kTitle, nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
        return;

    const auto& pal = EditorTheme::pal();
    ImGui::TextDisabled("Bir başlangıç noktası seç; her şeyi sonra değiştirebilirsin.");
    ImGui::Spacing();

    // Şablon kartları (2 × 2). Çift tık doğrudan oluşturur.
    bool create = false;
    const ImVec2 card(272.f, 88.f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int i = 0; i < static_cast<int>(SceneKind::COUNT); ++i) {
        if (i % 2) ImGui::SameLine(0.f, 10.f);
        ImGui::PushID(i);
        const auto& info = EntityTemplates::sceneInfo(static_cast<SceneKind>(i));
        if (ImGui::InvisibleButton("##card", card)) m_newSceneKind = i;
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            m_newSceneKind = i;
            create = true;
        }
        const bool sel = m_newSceneKind == i;
        const bool hov = ImGui::IsItemHovered();
        const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
        const ImVec4 bg = sel ? EditorTheme::alpha(pal.accent, 0.14f) : (hov ? pal.bg2 : pal.bg1);
        dl->AddRectFilled(mn, mx, EditorTheme::U32(bg), 12.f);
        dl->AddRect(mn, mx, EditorTheme::U32(sel ? pal.accent : pal.border), 12.f, 0,
                    sel ? 2.f : 1.f);
        const ImVec2 ic(mn.x + 32.f, mn.y + 32.f);
        dl->AddCircleFilled(ic, 18.f, EditorTheme::U32(EditorTheme::alpha(pal.accent, sel ? 0.28f : 0.14f)));
        EditorUI::DrawIcon(dl, info.icon, ic, 8.f, EditorTheme::U32(pal.accent), 1.8f);
        dl->AddText(ImVec2(mn.x + 62.f, mn.y + 16.f), EditorTheme::U32(pal.text), info.title);
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(mn.x + 62.f, mn.y + 38.f),
                    EditorTheme::U32(pal.textDim), info.description, nullptr, card.x - 74.f);
        ImGui::PopID();
    }

    ImGui::Spacing();
    ImGui::Spacing();
    ImGui::TextUnformatted("Sahne adı");
    ImGui::SetNextItemWidth(card.x * 2.f + 10.f);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputText("##new_scene_name", m_newSceneName, sizeof(m_newSceneName),
                                        ImGuiInputTextFlags_EnterReturnsTrue);
    const std::string name = m_newSceneName;
    const bool validName = !name.empty() &&
        name.find_first_of("/\\\\:*?\"<>|") == std::string::npos && name[0] != '.';
    const fs::path target = fs::path(m_projectRoot) / (name + ".json");
    std::error_code ec;
    const bool exists = validName && fs::exists(target, ec);
    if (!validName)
        ImGui::TextColored(ImVec4(0.96f, 0.42f, 0.38f, 1.f), "Geçerli bir ad yazın.");
    else if (exists)
        ImGui::TextColored(ImVec4(0.98f, 0.80f, 0.30f, 1.f), "Bu adla bir sahne zaten var.");
    else
        ImGui::TextDisabled("Konum: %s", relativeToProject(target.string()).c_str());
    ImGui::Spacing();

    // Düğmeler sağa yaslı: İptal · Oluştur
    const float bw = 110.f;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + card.x * 2.f + 10.f - bw * 2.f - 8.f);
    if (ImGui::Button("İptal", ImVec2(bw, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
        ImGui::CloseCurrentPopup();
    ImGui::SameLine(0.f, 8.f);
    const bool canCreate = validName && !exists;
    if (!canCreate) ImGui::BeginDisabled();
    ImGui::PushStyleColor(ImGuiCol_Button, pal.accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accentHi);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal.accentLo);
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::onAccent());
    if (ImGui::Button("Oluştur", ImVec2(bw, 0))) create = true;
    ImGui::PopStyleColor(4);
    if (!canCreate) ImGui::EndDisabled();

    if ((create || enter) && canCreate && createScene(name, m_newSceneKind))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// ════════════════════════════════════════════════════════════════════════════
//  Sahne yönetimi — liste, geçiş onayı, farklı kaydet, sahne ayarları
// ════════════════════════════════════════════════════════════════════════════
std::string EditorApp::relativeToProject(const std::string& path) const {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root = fs::weakly_canonical(m_projectRoot, ec);
    const fs::path full = fs::weakly_canonical(path, ec);
    const fs::path rel = full.lexically_relative(root);
    if (!rel.empty() && *rel.begin() != "..") return rel.generic_string();
    return path;
}

void EditorApp::refreshSceneList() {
    m_sceneList = ProjectSettings::findSceneFiles(m_projectRoot);
    m_startScene = ProjectSettings::startScene(m_projectRoot);
    m_sceneListDirty = false;
}

void EditorApp::requestOpenScene(const std::string& path) {
    if (m_playing) {
        m_status = "Oynarken sahne değiştirilemez; önce Durdur'a basın.";
        return;
    }
    if (m_dirty) {
        m_pendingScenePath = path;
        m_pendingNewScene = false;
        m_openSceneSwitchPopup = true;
        return;
    }
    openScene(path);
}

void EditorApp::openPrefab(const std::string& source) {
    namespace fs = std::filesystem;
    const fs::path p(source);
    const fs::path full = p.is_absolute() ? p : fs::path(m_projectRoot) / p;
    std::error_code ec;
    if (!fs::exists(full, ec)) {
        m_status = "Prefab bulunamadı: " + source;
        return;
    }
    requestOpenScene(full.string());
}

void EditorApp::requestNewScene() {
    if (m_playing) return;
    if (m_dirty) {
        m_pendingScenePath.clear();
        m_pendingNewScene = true;
        m_openSceneSwitchPopup = true;
        return;
    }
    newScene();
}

void EditorApp::drawSceneSwitchPopup() {
    const char* kTitle = "Sahne değiştirilsin mi?";
    if (m_openSceneSwitchPopup) { ImGui::OpenPopup(kTitle); m_openSceneSwitchPopup = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    ImGui::Text("\"%s\" sahnesinde kaydedilmemiş değişiklikler var.",
                std::filesystem::path(m_scenePath).filename().string().c_str());
    if (!m_pendingProjectRoot.empty())
        ImGui::TextDisabled("\"%s\" projesi açılmadan önce ne yapılsın?",
                            std::filesystem::path(m_pendingProjectRoot).filename().u8string().c_str());
    else
        ImGui::TextDisabled(m_pendingNewScene
            ? "Yeni sahneye geçmeden önce ne yapılsın?"
            : "\"%s\" açılmadan önce ne yapılsın?",
            relativeToProject(m_pendingScenePath).c_str());
    ImGui::Spacing();

    auto proceed = [this] {
        if (!m_pendingProjectRoot.empty()) {
            const std::string root = std::exchange(m_pendingProjectRoot, std::string{});
            m_forceProjectSwitch = true;
            m_assets.setRoot(root);
            m_forceProjectSwitch = false;
            persistEditorPreferences();
        } else if (m_pendingNewScene) {
            newScene(/*force=*/true);
        } else {
            openScene(m_pendingScenePath, /*force=*/true);
        }
        m_pendingScenePath.clear();
        m_pendingNewScene = false;
    };
    if (ImGui::Button("Kaydet ve geç", ImVec2(130, 0))) {
        saveScene();
        if (!m_dirty) { proceed(); ImGui::CloseCurrentPopup(); }
    }
    ImGui::SameLine();
    if (ImGui::Button("Kaydetmeden geç", ImVec2(140, 0))) {
        proceed();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("İptal", ImVec2(90, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        m_pendingScenePath.clear();
        m_pendingNewScene = false;
        m_pendingProjectRoot.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void EditorApp::drawSaveAsPopup() {
    namespace fs = std::filesystem;
    const char* kTitle = "Sahneyi Farklı Kaydet";
    if (m_openSaveAsPopup) {
        const std::string stem = fs::path(m_scenePath).stem().string();
        std::snprintf(m_saveAsName, sizeof(m_saveAsName), "%s", stem.c_str());
        ImGui::OpenPopup(kTitle);
        m_openSaveAsPopup = false;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    // Sahne, açık sahnenin klasörüne kaydedilir (yoksa proje köküne).
    fs::path dir = fs::path(m_scenePath).parent_path();
    if (dir.empty()) dir = m_projectRoot;
    std::string name = m_saveAsName;
    const bool validName = !name.empty() &&
        name.find_first_of("/\\\\:*?\"<>|") == std::string::npos && name[0] != '.';
    const fs::path target = dir / (name + ".json");
    std::error_code ec;
    const bool exists = validName && fs::exists(target, ec);

    ImGui::TextUnformatted("Sahne adı");
    ImGui::SetNextItemWidth(280.f);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputText("##scene_name", m_saveAsName, sizeof(m_saveAsName),
                                        ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::TextDisabled("Konum: %s", relativeToProject(target.string()).c_str());
    if (!validName) ImGui::TextColored(ImVec4(0.96f, 0.42f, 0.38f, 1.f), "Geçerli bir ad yazın.");
    else if (exists) ImGui::TextColored(ImVec4(0.98f, 0.80f, 0.30f, 1.f),
                                        "Bu adla bir sahne var; üzerine yazılacak.");
    ImGui::Spacing();

    if (!validName) ImGui::BeginDisabled();
    if (ImGui::Button("Kaydet", ImVec2(110, 0)) || (enter && validName)) {
        // Eski adın kurtarma kopyası kalmasın: o sahne açılınca bu oturumun
        // değişikliklerini "kurtarma" diye önerirdi.
        const std::string previous = m_scenePath;
        m_scenePath = target.string();
        saveScene();
        if (!m_dirty && previous != m_scenePath) {
            std::error_code rm;
            if (const auto old = autosavePath(previous); !old.empty()) std::filesystem::remove(old, rm);
        }
        m_sceneListDirty = true;
        ImGui::CloseCurrentPopup();
    }
    if (!validName) ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("İptal", ImVec2(90, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

bool EditorApp::applyCodeFont(int catalogIndex, float size) {
    const std::vector<EditorUI::CodeFontEntry>& catalog = EditorUI::CodeFontCatalog();
    if (catalogIndex < 0 ||
        catalogIndex >= static_cast<int>(catalog.size())) {
        // Font yoksa kod editörü arayüz fontuna düşer; punto yine geçerlidir.
        EditorUI::SetCodeFonts(nullptr, nullptr, size);
        m_code.setFontName({});
        return false;
    }

    const EditorUI::CodeFontEntry& entry = catalog[static_cast<std::size_t>(catalogIndex)];
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    ImFont* regular = loadCachedFont(atlas, entry.regularPath, entry.regularFace, size);
    if (!regular) {
        LOG_WARN("Kod fontu yüklenemedi: " << entry.regularPath);
        EditorUI::SetCodeFonts(nullptr, nullptr, size);
        m_code.setFontName({});
        return false;
    }
    ImFont* bold = entry.boldPath.empty()
                       ? nullptr
                       : loadCachedFont(atlas, entry.boldPath, entry.boldFace, size);
    EditorUI::SetCodeFonts(regular, bold, size);
    m_code.setFontName(entry.name);
    LOG_INFO("Kod fontu: " << entry.name
             << (bold ? " (+kalın)" : " (kalın yüz yok)"));
    return true;
}

void EditorApp::applyPendingCodeFont() {
    if (m_pendingCodeFont < 0) return;
    const int index = m_pendingCodeFont;
    m_pendingCodeFont = -1;
    applyCodeFont(index, EditorUI::CodeFontSize());
    m_prefsDirty = true;
}

// ════════════════════════════════════════════════════════════════════════════
//  Projeler
// ════════════════════════════════════════════════════════════════════════════
bool EditorApp::checkProjectRoot(const std::string& root, std::string& error,
                                 std::string& note) {
    namespace fs = std::filesystem;
    error.clear();
    note.clear();
    if (m_playing) {
        error = "Oynarken proje değiştirilemez; önce oyunu durdurun.";
        return false;
    }
    // Kaydedilmemiş SAHNE burada reddedilmez: geçiş isteği onu "Kaydet /
    // Kaydetme / Vazgeç" sorusuyla ele alır (eskiden bu satır soruyu hiç
    // göstermeden reddediyordu). Kod editörünün sekmeleri ayrıca kaydedilmeli.
    if (m_code.anyDirty()) {
        error = "Önce kod editöründeki değişiklikleri kaydedin.";
        return false;
    }
    std::error_code ec;
    const fs::path path = fs::weakly_canonical(fs::u8path(root), ec);
    if (ec || path.empty() || !fs::is_directory(path, ec)) {
        error = "Klasör bulunamadı: " + root;
        return false;
    }
    // Paketlenmiş uygulamada şablonlar uygulamanın içindedir: düzenlemek
    // imzayı bozar ve güncellemede kaybolur. Kullanıcı kopyasıyla çalışır.
    const fs::path engine = PlatformPaths::engineDataDirectory();
    const fs::path resources = PlatformPaths::resourceDirectory();
    if (!engine.empty() && !resources.empty() && FileUtil::isInside(engine, resources) &&
        FileUtil::isInside(path, engine)) {
        error = "Bu bir şablon ve uygulamanın içinde durur, değiştirilemez. "
                "Proje Yöneticisi'nde bu şablonla yeni bir proje oluşturun.";
        return false;
    }
    if (!ProjectSettings::isProject(path.string())) {
        // project.json'u olmayan eski proje (v3: sahneler kök klasörde): projeye
        // çevrilir. Yalnız kökteki sahnelere bakılır — alt klasörlerinde sahne
        // olan her klasör (ör. motorun kaynak ağacı) proje sayılmasın.
        const std::vector<std::string> scenes = ProjectSettings::findSceneFiles(path.string());
        const bool rootScene = std::any_of(scenes.begin(), scenes.end(), [](const std::string& s) {
            return s.find('/') == std::string::npos;
        });
        if (!rootScene) {
            error = "Bu klasör bir MyEngine projesi değil (project.json yok).";
            return false;
        }
        ProjectInfo info;
        ProjectSettings::load(path.string(), info);
        info.formatVersion = ProjectSettings::kFormatVersion;
        info.engineVersion = ProjectSettings::engineVersion();
        info.game.title = info.name;
        info.game.bundleId = "com.myengine." + ProjectSettings::slug(info.name);
        std::string saveError;
        if (!ProjectSettings::save(path.string(), info, &saveError)) {
            error = "project.json oluşturulamadı: " + saveError;
            return false;
        }
        note = "Klasör projeye çevrildi (project.json oluşturuldu).";
        return true;
    }
    std::string message;
    switch (ProjectSettings::prepareForOpen(path.string(), message)) {
        case ProjectSettings::OpenResult::Ok:
            return true;
        case ProjectSettings::OpenResult::Upgraded:
        case ProjectSettings::OpenResult::NewerFormat:
            note = message;
            return true;
        case ProjectSettings::OpenResult::Invalid:
            break;
    }
    error = message;
    return false;
}

bool EditorApp::openProject(const std::string& root, std::string& error) {
    namespace fs = std::filesystem;
    std::string note;
    if (!checkProjectRoot(root, error, note)) return false;
    std::error_code ec;
    const fs::path path = fs::weakly_canonical(fs::u8path(root), ec);
    m_assets.setRoot(path.string());
    // Kaydedilmemiş sahne: onay penceresi açıldı, geçiş onaydan sonra.
    if (!m_pendingProjectRoot.empty()) return true;
    const bool opened = m_hasProject && fs::weakly_canonical(m_projectRoot, ec) == path;
    if (!opened) {
        error = "Proje açılamadı.";
        return false;
    }
    m_showProjectManager = false;
    if (!note.empty()) m_status = note;
    markDirty(m_dirty);
    persistEditorPreferences();
    return true;
}

void EditorApp::openUrl(const std::string& url) {
    if (url.empty()) return;
    if (SDL_OpenURL(url.c_str()) != 0) m_status = "Bağlantı açılamadı: " + url;
}

std::filesystem::path EditorApp::autosavePath(const std::string& scenePath) const {
    std::string rel = relativeToProject(scenePath);
    if (rel.empty()) return {};
    for (char& c : rel) if (c == '/' || c == '\\' || c == ':') c = '_';
    return std::filesystem::path(m_projectRoot) / ".myengine" / "autosave" / rel;
}

void EditorApp::autosaveTick() {
    using Clock = std::chrono::steady_clock;
    if (!m_hasProject || !m_dirty || m_playing || !m_editScene || m_scenePath.empty()) {
        if (!m_dirty) m_lastAutosave = Clock::now();
        return;
    }
    if (Clock::now() - m_lastAutosave < std::chrono::seconds(60)) return;
    m_lastAutosave = Clock::now();
    const std::filesystem::path path = autosavePath(m_scenePath);
    std::string text;
    AnimationPanel::Suspend noPreview(m_animation, m_editScene.get());
    if (path.empty() || !SceneSerializer::serializeToString(*m_editScene, text)) return;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (FileUtil::writeFileAtomically(path, text))
        m_status = "Otomatik kaydedildi (kurtarma kopyası)";
}

void EditorApp::clearAutosave() {
    const std::filesystem::path path = autosavePath(m_scenePath);
    std::error_code ec;
    if (!path.empty()) std::filesystem::remove(path, ec);
}

void EditorApp::checkAutosave() {
    namespace fs = std::filesystem;
    const fs::path path = autosavePath(m_scenePath);
    std::error_code ec;
    if (path.empty() || !fs::is_regular_file(path, ec)) return;
    const auto saved = fs::last_write_time(path, ec);
    if (ec) return;
    // Hiç kaydedilmemiş sahnenin dosyası yoktur: kopya her zaman daha yenidir
    // (eskiden zaman okunamayınca kopya siliniyordu).
    std::error_code sceneEc;
    const bool sceneExists = fs::is_regular_file(m_scenePath, sceneEc);
    const auto scene = sceneExists ? fs::last_write_time(m_scenePath, sceneEc)
                                   : fs::file_time_type::min();
    if (!sceneExists || (!sceneEc && saved > scene)) {
        m_recoverPath = path.string();
        m_openRecoverPopup = true;
    } else {
        fs::remove(path, ec);   // sahne daha yeni: kopya eskidi
    }
}

void EditorApp::drawRecoverPopup() {
    const char* kTitle = "Kaydedilmemiş değişiklikler";
    if (m_openRecoverPopup) {
        ImGui::OpenPopup(kTitle);
        m_openRecoverPopup = false;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(kTitle, nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
        return;
    const auto& pal = EditorTheme::pal();
    const float W = 460.f;
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + W);
    ImGui::Text("%s için otomatik kaydedilmiş, son kayıttan daha yeni bir kopya var.",
                relativeToProject(m_scenePath).c_str());
    ImGui::TextColored(pal.textDim, "Editör beklenmedik şekilde kapanmış ya da değişiklikler "
                                    "kaydedilmeden çıkılmış olabilir.");
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    const float bw = 140.f;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + W - bw * 2.f - 8.f);
    if (ImGui::Button("Yok say", ImVec2(bw, 0))) {
        std::error_code ec;
        std::filesystem::remove(m_recoverPath, ec);
        m_recoverPath.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine(0.f, 8.f);
    ImGui::PushStyleColor(ImGuiCol_Button, pal.accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accentHi);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal.accentLo);
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::onAccent());
    if (ImGui::Button("Geri yükle", ImVec2(bw, 0))) {
        std::string text;
        auto scene = std::make_shared<Scene>("Editor");
        if (FileUtil::readFile(m_recoverPath, text) &&
            SceneSerializer::deserializeFromString(*scene, text)) {
            m_animation.reset();   // eski sahnenin önizlemesi sahneyle birlikte gider
            m_editScene = scene;
            m_selected = entt::null;
            m_history.reset(*m_editScene, /*saved=*/false);
            markDirty(true);   // diske yazılmadı: kullanıcı kaydedince kalıcı olur
            m_status = "Kurtarma kopyası geri yüklendi — kaydetmeyi unutmayın";
        } else {
            m_status = "Kurtarma kopyası okunamadı";
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::PopStyleColor(4);
    ImGui::EndPopup();
}

void EditorApp::showProjectManager() {
    m_projectManager.setMessage({}, false);
    m_showProjectManager = true;
}

std::string EditorApp::savedRenderer() {
    EditorPreferences preferences;
    if (!loadEditorPreferences(preferences)) return "auto";
    return preferences.renderer.empty() ? "auto" : preferences.renderer;
}

bool EditorApp::restartRequested() { return g_restartRequested; }

void EditorApp::applyProjectSettings(const ProjectInfo& info) {
    // Girdi eylemleri: projenin input.json'u, eksikler motorun varsayılanı.
    InputMap::clearAll();
    if (m_hasProject)
        InputMap::load((std::filesystem::u8path(m_projectRoot) / "input.json").u8string());
    InputMap::setupDefaults();
    m_inspector.setLayerNames(info.layers);
    PhysicsWorld::setScriptPixelUnits(info.layers.scriptUnits == "pixels");
    UI::setReferenceSize({ static_cast<float>(info.game.width), static_cast<float>(info.game.height) });
}

void EditorApp::openSettings(SettingsWindow::Page page) {
    m_settings.editorRenderer = m_editorRenderer;
    m_settings.runningRenderer = RHI::backendKey(m_window.getBackend());
    m_settings.open(m_hasProject ? m_projectRoot : std::string(), page);
}

void EditorApp::createScriptForSelected() {
    if (!m_editScene || !m_hasProject || m_selected == entt::null) return;
    auto& reg = m_editScene->getRegistry();
    if (!reg.valid(m_selected)) return;
    const auto* tag = reg.try_get<TagComponent>(m_selected);
    std::string registry, error;
    const std::filesystem::path file = ScriptTemplates::create(std::filesystem::u8path(m_projectRoot),
                                                               tag ? tag->name : "Yeni", registry, error);
    if (file.empty()) {
        m_status = "Script oluşturulamadı: " + error;
        return;
    }
    // Ad hemen bağlanır: derleme bitince script kendiliğinden çalışır.
    ScriptRegistry::bindTo(reg, m_selected, registry);
    pushHistory();
    m_code.openFile(file.u8string());
    m_showCode = true;
    m_focusCodePanel = true;
    m_hotReload.requestBuild();
    m_status = "Script oluşturuldu: Scripts/" + file.filename().u8string() +
               " — kaydettikçe derlenir; nesneye \"" + registry + "\" olarak bağlandı.";
}

void EditorApp::openScriptSource(const std::string& registryName) {
    const std::filesystem::path file =
        ScriptTemplates::findSource(std::filesystem::u8path(m_projectRoot), registryName);
    if (file.empty()) {
        m_status = "\"" + registryName + "\" script'inin kaynağı Scripts/ içinde bulunamadı.";
        return;
    }
    m_code.openFile(file.u8string());
    m_showCode = true;
    m_focusCodePanel = true;
}

void EditorApp::persistEditorPreferences() const {
    EditorPreferences preferences;
    preferences.layoutVersion = kLayoutVersion;
    // Açık proje yokken (açılış ekranı) son proje bilgisi silinmez.
    EditorPreferences previous;
    const bool hadPrevious = loadEditorPreferences(previous);
    preferences.projectRoot  = m_hasProject ? m_projectRoot : (hadPrevious ? previous.projectRoot : "");
    preferences.scenePath    = m_hasProject ? m_scenePath : (hadPrevious ? previous.scenePath : "");
    preferences.theme        = static_cast<int>(m_theme);
    preferences.gradient     = m_showGradient;
    preferences.showConsole  = m_showConsole;
    preferences.showProfiler = m_showProfiler;
    preferences.showTiles    = m_showTiles;
    preferences.showCode     = m_showCode;
    preferences.showGameView = m_showGameView;
    preferences.codeTheme    = static_cast<int>(m_code.theme());
    preferences.codeFontName = m_code.fontName();
    preferences.codeFontSize = EditorUI::CodeFontSize();
    preferences.checkUpdates = m_checkUpdates;
    preferences.renderer = m_editorRenderer;
    preferences.lastUpdateCheck = m_lastUpdateCheck;
    preferences.knownVersion = m_updates.latestVersion();
    preferences.knownPage = m_updates.releasePage();
    saveEditorPreferences(preferences);
}

void EditorApp::markDirty(bool dirty) {
    m_dirty = dirty;
    if (!m_hasProject) {
        SDL_SetWindowTitle(m_window.getSDLWindow(), "MyEngine 2D");
        return;
    }
    const std::string scene = std::filesystem::path(m_scenePath).filename().string();
    const std::string project = std::filesystem::path(m_projectRoot).filename().string();
    std::string title = scene.empty() ? "Adsız Sahne" : scene;
    if (dirty) title += "  ●";
    if (!project.empty() && project != ".") title += " — " + project;
    title += " — MyEngine 2D";
    SDL_SetWindowTitle(m_window.getSDLWindow(), title.c_str());
}

void EditorApp::savePrefabOfSelected() {
    if (m_selected == entt::null || !m_editScene) return;
    auto& reg = m_editScene->getRegistry();
    if (!reg.valid(m_selected)) return;

    // Dosya adı = nesnenin adı. Türkçe harfler korunur; yalnız dosya adında
    // sorun çıkaran karakterler "_" olur.
    std::string name = "Nesne";
    if (auto* tag = reg.try_get<TagComponent>(m_selected)) name = tag->name;
    std::string safe;
    for (char c : name) {
        const unsigned char u = static_cast<unsigned char>(c);
        safe += (u < 0x20 || std::strchr("/\\:*?\"<>| .", c)) ? '_' : c;
    }
    if (safe.empty()) safe = "Nesne";
    // Başka bir prefab'ın üstüne yazılmaz: ad çakışırsa sayı eklenir. Nesne
    // zaten bu dosyanın örneğiyse aynı dosya güncellenir.
    namespace fs = std::filesystem;
    std::string currentSource;
    if (const auto* inst = reg.try_get<PrefabInstanceComponent>(m_selected))
        currentSource = inst->source;
    fs::path path = fs::path(m_projectRoot) / (safe + ".prefab.json");
    std::error_code ec;
    for (int n = 2; fs::exists(path, ec) && relativeToProject(path.string()) != currentSource; ++n)
        path = fs::path(m_projectRoot) / (safe + "_" + std::to_string(n) + ".prefab.json");

    if (SceneSerializer::saveEntityAsPrefab(*m_editScene, m_selected, path.string())) {
        pushHistory(/*force=*/true);   // nesne artık prefab örneği
        m_sceneListDirty = true;
        m_status = "Prefab kaydedildi: " + relativeToProject(path.string()) +
                   " — nesne artık onun örneği; Proje panelinden başka sahnelere sürükleyebilirsin";
    } else {
        m_status = "Prefab kaydedilemedi (Konsol'a bakın)";
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  v3 — Stres testi (performans gösterimi)
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::spawnStressTest(int count) {
    if (!m_editScene) return;
    if (m_playing) {
        m_status = "Stres testi için önce Play modunu durdurun.";
        return;
    }

    // Her çalıştırma bağımsız bir ölçüm üretir. Önceki test sprite'larını
    // sessizce değiştir; 2.500 ardından 10.000 seçildiğinde toplam 12.500
    // nesne ölçülmesi FPS sonucunu yanıltmasın.
    auto& registry = m_editScene->getRegistry();
    std::vector<entt::entity> previous;
    registry.view<TagComponent>().each(
        [&](entt::entity entity, const TagComponent& tag) {
            if (tag.name == "__stress") previous.push_back(entity);
        });
    for (entt::entity entity : previous)
        m_editScene->destroyEntity(Entity(entity, m_editScene.get()));

    static const glm::vec4 palette[6] = {
        { 0.95f, 0.45f, 0.40f, 1.f }, { 0.98f, 0.75f, 0.30f, 1.f },
        { 0.45f, 0.85f, 0.50f, 1.f }, { 0.35f, 0.70f, 0.95f, 1.f },
        { 0.70f, 0.55f, 0.95f, 1.f }, { 0.95f, 0.55f, 0.80f, 1.f },
    };
    int side = (int)std::ceil(std::sqrt((double)count));
    const float spacing = 56.f;
    const float off = side * spacing * 0.5f;

    for (int i = 0; i < count; i++) {
        Entity e = m_editScene->createEntity("__stress");
        auto& t = e.getComponent<TransformComponent>();
        t.position = { (i % side) * spacing - off,
                       (i / side) * spacing - off, 0.f };
        auto& sp = e.addComponent<SpriteComponent>();
        sp.textureID = Renderer2D::getWhiteTextureID();
        sp.size  = { 40.f, 40.f };
        sp.color = palette[i % 6];
        sp.layer = 1;
    }
    pushHistory(/*force=*/true);
    m_status = std::to_string(count) +
        " sprite üretildi — Profiler'a ve Culled sayacına bak, sonra zoom out yap";
    LOG_INFO("Stres testi: " << count << " sprite. Kamerayı gezdirerek culling'i izleyin.");
}

void EditorApp::clearStressTest() {
    if (!m_editScene || m_playing) return;
    auto& reg = m_editScene->getRegistry();
    std::vector<entt::entity> victims;
    reg.view<TagComponent>().each([&](entt::entity e, const TagComponent& tag) {
        if (tag.name == "__stress") victims.push_back(e);
    });
    for (auto e : victims)
        m_editScene->destroyEntity(Entity(e, m_editScene.get()));
    if (victims.empty()) {
        m_status = "Temizlenecek stres sprite'ı yok.";
        return;
    }
    pushHistory(/*force=*/true);
    m_status = std::to_string(victims.size()) + " stres sprite'ı silindi";
}

// ════════════════════════════════════════════════════════════════════════════
//  v3 — Sürükle-bırak & tile boyama & Tiled içe aktarma
// ════════════════════════════════════════════════════════════════════════════
static std::string lowerExt(const std::string& path) {
    size_t dot = path.find_last_of('.');
    if (dot == std::string::npos) return "";
    std::string ext = path.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    return ext;
}
static bool hasSuffix(const std::string& s, const char* suf) {
    size_t n = std::strlen(suf);
    return s.size() >= n && s.compare(s.size() - n, n, suf) == 0;
}

static std::string portableProjectPath(const std::string& path,
                                       const std::string& projectRoot) {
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

void EditorApp::handleViewportDrop(const std::string& path, const glm::vec2& world) {
    if (!m_editScene) return;
    std::string ext = lowerExt(path);

    // ── Görsel → gerçek boyutunda sprite entity ─────────────────────────
    if (AssetTypes::isImage(ext)) {
        unsigned int tex = AssetManager::loadTexture(path);
        if (!tex) { m_status = "Doku yüklenemedi: " + path; return; }

        namespace fs = std::filesystem;
        Entity e = m_editScene->createEntity(fs::path(path).stem().string());
        Hierarchy::makeNameUnique(m_editScene->getRegistry(), e.getHandle());
        auto& t = e.getComponent<TransformComponent>();
        t.position = { world.x, world.y, 0.f };
        auto& sp = e.addComponent<SpriteComponent>();
        sp.textureID   = tex;
        sp.texturePath = portableProjectPath(path, m_projectRoot);
        int w = 64, h = 64;
        if (AssetManager::getTextureSize(tex, w, h))
            sp.size = { (float)w, (float)h };
        m_selected = e.getHandle();
        pushHistory();
        m_status = "Sprite eklendi: " + path;
        return;
    }

    // ── Prefab → örnekle ve bırakılan noktaya taşı ──────────────────────
    if (hasSuffix(path, ".prefab.json")) {
        entt::entity h = SceneSerializer::instantiatePrefab(*m_editScene, path);
        if (h != entt::null) {
            Hierarchy::makeNameUnique(m_editScene->getRegistry(), h);
            if (auto* t = m_editScene->getRegistry().try_get<TransformComponent>(h))
                t->position = { world.x, world.y, 0.f };
            m_selected = h;
            pushHistory();
            m_status = "Prefab örneği: " + path;
        } else m_status = "Prefab açılamadı: " + path;
        return;
    }

    // ── Tiled haritası ──────────────────────────────────────────────────
    if (ext == ".tmj") {
        std::string err;
        int n = TiledImporter::importTMJ(*m_editScene, path, &err);
        if (n > 0) {
            pushHistory();
            m_status = std::to_string(n) + " katman aktarıldı" +
                       (err.empty() ? "" : ("  (" + err + ")"));
        } else m_status = "Tiled aktarılamadı: " + err;
        return;
    }

    // ── Sahne dosyası → aç ──────────────────────────────────────────────
    // Her .json sahne değildir (project.json, oyun verisi): içeriğe bakılır.
    if (ext == ".json") {
        if (AssetPanel::isSceneFile(path)) requestOpenScene(path);
        else m_status = "Sahne dosyası değil: " + std::filesystem::path(path).filename().u8string() +
                        " (kod editöründe açmak için Proje panelinde çift tıklayın)";
        return;
    }

    // ── Ses → AudioSource'lu entity ─────────────────────────────────────
    if (AssetTypes::isAudio(ext)) {
        namespace fs = std::filesystem;
        Entity e = m_editScene->createEntity(fs::path(path).stem().string());
        Hierarchy::makeNameUnique(m_editScene->getRegistry(), e.getHandle());
        e.getComponent<TransformComponent>().position = { world.x, world.y, 0.f };
        auto& a = e.addComponent<AudioSourceComponent>();
        a.filePath = portableProjectPath(path, m_projectRoot);
        a.playOnStart = true;
        m_selected = e.getHandle();
        pushHistory();
        m_status = "AudioSource eklendi: " + path;
        return;
    }

    m_status = "Bu dosya türü viewport'a bırakılamaz: " + ext;
}

void EditorApp::paintTiles(const glm::vec2& world, bool erase) {
    auto& reg = m_editScene->getRegistry();
    auto* t  = reg.try_get<TransformComponent>(m_selected);
    auto* tm = reg.try_get<TilemapComponent>(m_selected);
    if (!t || !tm) return;

    const float cell = std::max(1.f, tm->cellSize);
    int c = (int)std::floor((world.x - t->position.x) / cell);
    int r = (int)std::floor((t->position.y - world.y) / cell);

    int b = std::max(1, m_tiles.brush);
    int off = b / 2;
    for (int dr = 0; dr < b; dr++)
        for (int dc = 0; dc < b; dc++)
            tm->set(c + dc - off, r + dr - off, erase ? 0 : m_tiles.gid);
}

void EditorApp::drawImportTilemapPopup() {
    if (m_openImportPopup) {
        ImGui::OpenPopup("Tiled Haritası İçe Aktar");
        m_openImportPopup = false;
    }
    ImVec2 cn = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(cn, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

    if (ImGui::BeginPopupModal("Tiled Haritası İçe Aktar", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("Tiled'da 'Tile Layer Format: CSV' ve JSON (.tmj) "
                           "olarak kaydedilmiş bir harita seçin. Tileset gömülü "
                           "ya da .tsj olabilir.");
        ImGui::SetNextItemWidth(360.f);
        ImGui::InputText("##tmjpath", m_importBuf, sizeof(m_importBuf));
        ImGui::Separator();

        if (ImGui::Button("İçe Aktar", ImVec2(120, 0))) {
            std::string err;
            int n = TiledImporter::importTMJ(*m_editScene, m_importBuf, &err);
            if (n > 0) {
                pushHistory();
                m_status = std::to_string(n) + " katman aktarıldı" +
                           (err.empty() ? "" : ("  (" + err + ")"));
                ImGui::CloseCurrentPopup();
            } else {
                m_status = "Tiled aktarılamadı: " + err;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("İptal", ImVec2(90, 0)))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  BAŞLIK ÇUBUĞU — tek satır
//    sol:  logo · Dosya Düzen Görünüm Yardım · sahne çipi (▾ sahneler)
//    orta: Oynat ▾ · Duraklat · Tek kare
//    sağ:  geri al · yinele · Kaydet ▾
//  Sahne araçları (seç/taşı/döndür/ölçekle, kenetleme, ekle) Sahne panelinin
//  üstündedir; başlıkta yalnız bütün editörü ilgilendiren eylemler durur.
// ════════════════════════════════════════════════════════════════════════════
namespace {
// Başlık çubuğu dar aralıkla çizilir; açılan listeler normal, ferah
// aralıkla çizilsin diye liste süresince stil geri alınır.
struct HeaderPopupStyle {
    HeaderPopupStyle() {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.f, 8.f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.f, 10.f));
    }
    ~HeaderPopupStyle() { ImGui::PopStyleVar(2); }
};
} // namespace

void EditorApp::drawToolbar() {
    using EditorUI::Icon;
    using EditorUI::ToolButton;
    const auto& pal = EditorTheme::pal();
    const ImVec2 BTN(30.f, 28.f);
    const float kBarH = 46.f;
    const bool edit = !m_playing;

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.f, 0.f, 0.f, 0.f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.f, 0.f));
    ImGui::BeginChild("##Header", ImVec2(0.f, kBarH), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos();
    const float y = (kBarH - BTN.y) * 0.5f;

    // ── Logo: aksan renginde yuvarlak kare, içinde ikinci renkte elmas ───
    {
        const ImVec2 mn(wp.x + 14.f, wp.y + (kBarH - 26.f) * 0.5f);
        const ImVec2 mx(mn.x + 26.f, mn.y + 26.f);
        dl->AddRectFilled(mn, mx, EditorTheme::U32(pal.accent), 8.f);
        const ImVec2 c((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f);
        dl->AddQuadFilled(ImVec2(c.x, c.y - 7.f), ImVec2(c.x + 7.f, c.y),
                          ImVec2(c.x, c.y + 7.f), ImVec2(c.x - 7.f, c.y),
                          EditorTheme::U32(EditorTheme::onAccent()));
        dl->AddCircleFilled(ImVec2(mx.x - 1.f, mn.y + 1.f), 4.f, EditorTheme::U32(pal.accent2));
    }
    ImGui::SetCursorPos(ImVec2(50.f, y));

    // ── Menüler: tıkla aç; biri açıkken diğerlerinin üstüne gelmek geçer ──
    struct HeaderMenu { const char* label; const char* button; const char* popup; };
    static const HeaderMenu menus[] = {
        { "Dosya",   "##hb_file", "##hm_file" },
        { "Düzen",   "##hb_edit", "##hm_edit" },
        { "Görünüm", "##hb_view", "##hm_view" },
        { "Yardım",  "##hb_help", "##hm_help" },
    };
    bool anyMenuOpen = false;
    for (const HeaderMenu& m : menus) anyMenuOpen |= ImGui::IsPopupOpen(m.popup);

    auto sceneListItems = [this] {
        const std::string current = relativeToProject(m_scenePath);
        if (m_sceneList.empty()) ImGui::TextDisabled("Projede sahne dosyası yok.");
        for (const std::string& rel : m_sceneList) {
            const bool isCurrent = rel == current;
            if (ImGui::MenuItem(rel.c_str(), rel == m_startScene ? "başlangıç" : nullptr,
                                isCurrent, !m_playing) && !isCurrent)
                requestOpenScene((std::filesystem::path(m_projectRoot) / rel).string());
        }
    };

    auto menuBody = [&](int index) {
        const bool hasSel = edit && m_selected != entt::null;
        switch (index) {
        case 0:   // Dosya
            MenuSection("Proje");
            if (ImGui::MenuItem("Proje Yöneticisi...", nullptr, false, edit)) showProjectManager();
            if (ImGui::MenuItem("Proje aç...", nullptr, false, edit)) m_assets.chooseProjectRoot();
            if (ImGui::MenuItem("Proje ayarları...", "Ctrl/⌘+,", false, edit && m_hasProject)) openSettings();
            MenuSection("Sahne");
            if (ImGui::MenuItem("Yeni sahne...", "Ctrl/⌘+N", false, edit)) requestNewScene();
            if (ImGui::BeginMenu("Sahne aç", edit)) {
                if (ImGui::IsWindowAppearing()) refreshSceneList();
                sceneListItems();
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Kaydet", "Ctrl/⌘+S", false, edit)) saveScene();
            if (ImGui::MenuItem("Farklı kaydet...", nullptr, false, edit)) m_openSaveAsPopup = true;
            if (ImGui::MenuItem("Sahne ayarları", nullptr, false, edit)) showSceneSettings();
            MenuSection("İçe aktar");
            if (ImGui::MenuItem("Projeye dosya ekle...", nullptr, false, edit)) {
                m_focusProjectPanel = true;
                m_assets.chooseFileToImport();
            }
            if (ImGui::MenuItem("Tiled haritası içe aktar...", nullptr, false, edit))
                m_openImportPopup = true;
            MenuSection("Oyun");
            if (ImGui::MenuItem("Oyunu dışa aktar...", nullptr, false, edit))
                m_openExportPopup = true;
            if (m_hotReload.enabled()) {
                if (ImGui::MenuItem("Script'leri yeniden derle", "Ctrl/⌘+R",
                                    false, m_hotReload.state() != ScriptHotReload::State::Building))
                    m_hotReload.requestBuild();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Çık")) requestQuit();
            break;
        case 1:   // Düzen
            MenuSection("Sahne");
            if (ImGui::MenuItem("Geri al", "Ctrl/⌘+Z", false, edit && m_history.canUndo())) doUndo();
            if (ImGui::MenuItem("Yinele", "Ctrl/⌘+Y", false, edit && m_history.canRedo())) doRedo();
            MenuSection("Seçili nesne");
            if (ImGui::BeginMenu("Nesne ekle", edit)) {
                EntityTemplates::Kind kind{};
                if (EntityTemplates::drawMenu(kind)) spawnTemplate(kind, m_camPos);
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Çoğalt", "Ctrl/⌘+D", false, hasSel)) duplicateSelected();
            if (ImGui::MenuItem("Sil", "Del", false, hasSel)) deleteSelected();
            if (ImGui::MenuItem("Seçiliye odaklan", "F", false, hasSel)) focusSelected();
            if (ImGui::MenuItem("Prefab olarak kaydet", nullptr, false, hasSel))
                savePrefabOfSelected();
            MenuSection("Sahne görünümü");
            ImGui::MenuItem("Izgaraya kenetle", nullptr, &m_snap, edit);
            break;
        case 2: { // Görünüm
            MenuSection("Paneller");
            bool changed = false;
            changed |= ImGui::MenuItem("Oyun", nullptr, &m_showGameView);
            changed |= ImGui::MenuItem("Kod Editörü", nullptr, &m_showCode);
            changed |= ImGui::MenuItem("Konsol", nullptr, &m_showConsole);
            changed |= ImGui::MenuItem("Profiler", nullptr, &m_showProfiler);
            if (ImGui::MenuItem("Animasyon", nullptr, &m_showAnimation) && m_showAnimation)
                m_focusAnimationPanel = true;
            changed |= ImGui::MenuItem("Tile Paleti", nullptr, &m_showTiles);
            if (changed) m_prefsDirty = true;
            ImGui::Separator();
            drawThemeMenu();
            if (ImGui::MenuItem("Yerleşimi sıfırla")) m_resetLayout = true;
            break;
        }
        case 3:   // Yardım
            if (ImGui::MenuItem("Hızlı komut...", "Ctrl/⌘+K")) m_openCommandPalette = true;
            if (ImGui::MenuItem("Kısayollar ve hakkında")) m_openAboutPopup = true;
#if defined(__APPLE__)
            if (m_hotReload.enabled()) {
                ImGui::Separator();
                if (ImGui::MenuItem("Script derleyicisini kur...")) installScriptCompiler();
            }
#endif
            break;
        default: break;
        }
    };

    for (int i = 0; i < 4; ++i) {
        if (i) ImGui::SameLine(0.f, 2.f);
        const ImVec2 sz(ImGui::CalcTextSize(menus[i].label).x + 20.f, BTN.y);
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton(menus[i].button, sz);
        const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
        const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup);
        const bool open = ImGui::IsPopupOpen(menus[i].popup);
        const bool requested = m_openHeaderMenu == i && ImGui::GetFrameCount() > 5;
        if (requested) m_openHeaderMenu = -1;
        if (!open && (clicked || requested || (hovered && anyMenuOpen)))
            ImGui::OpenPopup(menus[i].popup);

        const bool lit = ImGui::IsPopupOpen(menus[i].popup);
        if (lit || hovered)
            dl->AddRectFilled(pos, ImVec2(pos.x + sz.x, pos.y + sz.y),
                              EditorTheme::U32(lit ? pal.bg2 : pal.bg1), 7.f);
        const ImVec2 ts = ImGui::CalcTextSize(menus[i].label);
        dl->AddText(ImVec2(pos.x + (sz.x - ts.x) * 0.5f, pos.y + (sz.y - ts.y) * 0.5f),
                    EditorTheme::U32(lit || hovered ? pal.text
                                                    : EditorTheme::mix(pal.text, pal.textDim, 0.3f)),
                    menus[i].label);

        ImGui::SetNextWindowPos(ImVec2(pos.x, pos.y + sz.y + 6.f));
        if (HeaderPopupStyle popupStyle; ImGui::BeginPopup(menus[i].popup)) {
            menuBody(i);
            ImGui::EndPopup();
        }
    }

    // ── Sahne çipi: açık sahnenin adı; tıklayınca sahne listesi ──────────
    EditorUI::VSep(18.f);
    {
        std::string label = std::filesystem::path(m_scenePath).stem().string();
        if (label.empty()) label = "Adsız";
        if (label.size() > 24) label = label.substr(0, 23) + "…";
        const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
        const ImVec2 sz(std::clamp(ts.x + 66.f, 130.f, 280.f), BTN.y);
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##scene_chip", sz);
        const bool hovered = ImGui::IsItemHovered();
        const bool open = ImGui::IsPopupOpen("##scene_list");
        if ((ImGui::IsItemClicked(ImGuiMouseButton_Left) || m_openSceneList) && !open) {
            m_sceneListDirty = true;              // liste her açılışta tazelenir
            ImGui::OpenPopup("##scene_list");
        }
        m_openSceneList = false;                  // Ctrl/⌘+O isteği tüketildi
        const ImVec2 mx(pos.x + sz.x, pos.y + sz.y);
        dl->AddRectFilled(pos, mx, EditorTheme::U32(open ? pal.bg2 : (hovered ? pal.bg2 : pal.bg1)), 8.f);
        const float cy = pos.y + sz.y * 0.5f;
        EditorUI::DrawIcon(dl, Icon::Scene, ImVec2(pos.x + 17.f, cy), 6.f,
                           EditorTheme::U32(pal.accent), 1.6f);
        dl->AddText(ImVec2(pos.x + 32.f, cy - ts.y * 0.5f), EditorTheme::U32(pal.text), label.c_str());
        if (m_dirty)   // kaydedilmemiş değişiklik: adın yanında ikinci renkte nokta
            dl->AddCircleFilled(ImVec2(pos.x + 32.f + ts.x + 9.f, cy), 3.5f,
                                EditorTheme::U32(pal.accent2));
        EditorUI::DrawChevron(dl, ImVec2(mx.x - 14.f, cy + 0.5f), 3.6f,
                              EditorTheme::U32(pal.textDim));
        if (hovered && !open && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
            ImGui::SetTooltip("Sahne: %s%s\nTıkla: projedeki sahneler",
                              relativeToProject(m_scenePath).c_str(),
                              m_dirty ? "\nKaydedilmemiş değişiklik var." : "");

        ImGui::SetNextWindowPos(ImVec2(pos.x, mx.y + 6.f));
        if (HeaderPopupStyle popupStyle; ImGui::BeginPopup("##scene_list")) {
            if (m_sceneListDirty) refreshSceneList();
            MenuSection("Projedeki sahneler");
            sceneListItems();
            ImGui::Separator();
            if (ImGui::MenuItem("Yeni sahne...", "Ctrl/⌘+N", false, edit)) requestNewScene();
            if (ImGui::MenuItem("Farklı kaydet...", nullptr, false, edit)) m_openSaveAsPopup = true;
            const std::string current = relativeToProject(m_scenePath);
            const bool onDisk = std::filesystem::exists(m_scenePath);
            if (ImGui::MenuItem("Başlangıç sahnesi yap", nullptr, current == m_startScene,
                                edit && onDisk && current != m_startScene)) {
                if (ProjectSettings::setStartScene(m_scenePath, m_projectRoot)) {
                    m_startScene = current;
                    m_status = "Başlangıç sahnesi: " + current;
                } else {
                    m_status = "project.json yazılamadı";
                }
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Oyun bu sahneyle açılır (dışa aktarılan oyun dahil).");
            if (ImGui::MenuItem("Sahne ayarları", nullptr, false, edit)) showSceneSettings();
            ImGui::EndPopup();
        }
    }
    ImGui::SameLine();
    const float afterLeftX = ImGui::GetCursorPosX();

    // ── ORTA: oynatma grubu (hafif zeminli tek kontrol) ──────────────────
    {
        const ImVec2 PLAY(m_playing ? 100.f : 92.f, BTN.y);
        const float arrowW = 16.f;
        const float groupW = PLAY.x + 1.f + arrowW + 4.f + BTN.x + 4.f + BTN.x;
        const float cx = std::max((ImGui::GetWindowWidth() - groupW) * 0.5f, afterLeftX + 24.f);
        dl->AddRectFilled(ImVec2(wp.x + cx - 4.f, wp.y + y - 4.f),
                          ImVec2(wp.x + cx + groupW + 4.f, wp.y + y + BTN.y + 4.f),
                          EditorTheme::U32(pal.bg1), 11.f);

        ImGui::SetCursorPos(ImVec2(cx, y));
        const ImU32 GREEN = IM_COL32(52, 178, 98, 255);
        const ImU32 RED   = IM_COL32(222, 72, 64, 255);
        const ImU32 AMBER = IM_COL32(236, 172, 52, 255);
        if (EditorUI::FilledButton("tb_play", m_playing ? Icon::Stop : Icon::Play,
                                   m_playing ? "Durdur" : "Oynat", m_playing ? RED : GREEN, PLAY,
                                   m_playing ? "Durdur ve editöre dön  (F5)" : "Oynat  (F5)")) {
            if (m_playing) stopPlay(); else startPlay();
        }
        ImGui::SameLine(0.f, 1.f);
        EditorUI::DropdownArrow("tb_play_more", "##play_opts", wp.x + cx,
                                ImVec2(arrowW, BTN.y), true, "Oynatma ayarları");
        if (HeaderPopupStyle popupStyle; ImGui::BeginPopup("##play_opts")) {
            MenuSection("Oynatma");
            if (ImGui::MenuItem("Ayrı pencerede oyna", nullptr, false, edit && m_hasProject))
                playInSeparateWindow();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                ImGui::SetTooltip("Oyunu editörsüz, dışa aktarılmış gibi kendi penceresinde açar\n"
                                  "(Ayarlar > Görüntü'deki pencere boyutu ve çizim arka ucuyla).");
            ImGui::Separator();
            ImGui::MenuItem("Oynarken müzik çal", nullptr, &m_playMusic);
            {
                // GameData::save kayıtları (editörde projenin .myengine/saves klasörü).
                const std::filesystem::path saves =
                    std::filesystem::path(m_projectRoot) / ".myengine" / "saves";
                std::error_code ec;
                const bool anySave = m_hasProject && std::filesystem::is_directory(saves, ec) &&
                                     !std::filesystem::is_empty(saves, ec);
                if (ImGui::MenuItem("Oyun kayıtlarını sil", nullptr, false, edit && anySave)) {
                    std::filesystem::remove_all(saves, ec);
                    m_status = ec ? "Oyun kayıtları silinemedi: " + ec.message()
                                  : "Oyun kayıtları silindi; oyun sıfırdan başlar.";
                }
            }
            drawLanguageMenu();
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        if (ToolButton("tb_pause", Icon::Pause, m_paused, m_playing,
                       m_playing ? "Duraklat  (F6)\nSimülasyon donar, çizim sürer."
                                 : "Duraklat  (F6)\nÖnce Oynat'a basın.",
                       BTN, AMBER)) {
            m_paused = !m_paused;
            if (!m_paused) m_stepOnce = false;
        }
        ImGui::SameLine();
        if (ToolButton("tb_step", Icon::Step, false, m_playing && m_paused,
                       (m_playing && m_paused) ? "Tek kare ilerlet  (F7)"
                                               : "Tek kare ilerlet  (F7)\nÖnce oyunu duraklatın.",
                       BTN))
            m_stepOnce = true;
    }

    // ── SAĞ: geçmiş + kaydet ─────────────────────────────────────────────
    {
        const ImVec2 SAVE(96.f, BTN.y);
        const float groupW = BTN.x * 2.f + 4.f + 17.f + SAVE.x + 1.f + 16.f;
        ImGui::SameLine();
        ImGui::SetCursorPos(ImVec2(std::max(ImGui::GetCursorPosX() + 24.f,
                                            ImGui::GetWindowWidth() - groupW - 14.f), y));

        if (ToolButton("tb_undo", Icon::Undo, false,
                       edit && m_history.canUndo(), "Sahnede geri al  (Ctrl/⌘+Z)", BTN))
            doUndo();
        ImGui::SameLine();
        if (ToolButton("tb_redo", Icon::Redo, false,
                       edit && m_history.canRedo(), "Sahnede yinele  (Ctrl/⌘+Y)", BTN))
            doRedo();

        EditorUI::VSep(18.f);

        // Kaydedilmemiş değişiklik varken düğme aksan rengiyle dolar.
        const float saveX = ImGui::GetCursorScreenPos().x;
        if (EditorUI::FilledButton("tb_save", Icon::Save, "Kaydet",
                                   EditorTheme::U32(m_dirty ? pal.accent : pal.bg1), SAVE,
                                   m_dirty ? "Sahneyi kaydet  (Ctrl/⌘+S)\nKaydedilmemiş değişiklik var.\n"
                                             "Kod panelindeyken Ctrl/⌘+S açık dosyayı kaydeder."
                                           : "Sahneyi kaydet  (Ctrl/⌘+S)",
                                   edit))
            saveScene();
        ImGui::SameLine(0.f, 1.f);
        EditorUI::DropdownArrow("tb_save_more", "##save_opts", saveX,
                                ImVec2(16.f, BTN.y), edit, "Diğer kayıt seçenekleri");
        if (HeaderPopupStyle popupStyle; ImGui::BeginPopup("##save_opts")) {
            if (ImGui::MenuItem("Kaydet", "Ctrl/⌘+S")) saveScene();
            if (ImGui::MenuItem("Farklı kaydet...")) m_openSaveAsPopup = true;
            if (ImGui::MenuItem("Seçiliyi prefab olarak kaydet", nullptr, false,
                                m_selected != entt::null))
                savePrefabOfSelected();
            ImGui::EndPopup();
        }
    }

    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

// ════════════════════════════════════════════════════════════════════════════
//  DURUM ÇUBUĞU: sol=mod rozeti + durum mesajı, sağ=canlı metrikler
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawStatusBar() {
    const auto& pal = EditorTheme::pal();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.f, 0.f, 0.f, 0.f));
    ImGui::BeginChild("##StatusBar", ImVec2(0.f, 0.f), false,
                      ImGuiWindowFlags_NoScrollbar);

    // Bütün öğeler aynı orta çizgiye hizalanır: rozetler, durum yazısı, FPS
    // hapı ve metrikler. (AlignTextToFramePadding yazıyı rozetten aşağı itiyordu.)
    const float line = ImGui::GetTextLineHeight();
    const float midY = ImGui::GetWindowHeight() * 0.5f;
    const float badgeY = midY - (line + 6.f) * 0.5f;
    const float textY = midY - line * 0.5f;
    ImGui::SetCursorPos(ImVec2(14.f, badgeY));

    // mod rozeti
    if (m_playing) {
        if (m_paused)
            EditorUI::Badge("DURAKLATILDI", IM_COL32(236, 172, 52, 255),
                            IM_COL32(20, 20, 20, 255));
        else
            EditorUI::Badge("OYNANIYOR", IM_COL32(222, 72, 64, 255),
                            IM_COL32_WHITE, /*pulsing*/ true);
    } else {
        EditorUI::Badge("DÜZENLEME", EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.16f)),
                        EditorTheme::U32(pal.accent));
    }

    // Script derleme durumu (hot reload)
    if (m_hotReload.state() == ScriptHotReload::State::Building) {
        ImGui::SameLine(0.f, 8.f);
        ImGui::SetCursorPosY(badgeY);
        EditorUI::Badge("SCRIPT DERLENİYOR", EditorTheme::U32(EditorTheme::alpha(pal.accent2, 0.22f)),
                        EditorTheme::U32(pal.accent2), /*pulsing*/ true);
    } else if (m_hotReload.state() == ScriptHotReload::State::NoCompiler) {
        ImGui::SameLine(0.f, 8.f);
        ImGui::SetCursorPosY(badgeY);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        EditorUI::Badge("DERLEYİCİ YOK", EditorTheme::U32(EditorTheme::alpha(pal.accent2, 0.22f)),
                        EditorTheme::U32(pal.accent2));
        const ImVec2 end(ImGui::GetItemRectMax());
        if (ImGui::IsMouseHoveringRect(at, end)) {
            ImGui::SetTooltip("%s\nTıkla: kurulumu başlat", m_hotReload.lastError().c_str());
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) installScriptCompiler();
        }
    } else if (m_hotReload.state() == ScriptHotReload::State::Failed) {
        ImGui::SameLine(0.f, 8.f);
        ImGui::SetCursorPosY(badgeY);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        EditorUI::Badge("SCRIPT HATASI", IM_COL32(222, 72, 64, 255), IM_COL32_WHITE);
        const ImVec2 end(ImGui::GetItemRectMax());
        if (ImGui::IsMouseHoveringRect(at, end)) {
            ImGui::SetTooltip("%s\nTıkla: Konsol", m_hotReload.lastError().c_str());
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                m_showConsole = true;
                m_focusRequest = "Konsol";
            }
        }
    }

    if (m_updates.available()) {
        ImGui::SameLine(0.f, 8.f);
        ImGui::SetCursorPosY(badgeY);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        EditorUI::Badge("GÜNCELLEME", EditorTheme::U32(EditorTheme::alpha(pal.accent2, 0.22f)),
                        EditorTheme::U32(pal.accent2));
        const ImVec2 end(ImGui::GetItemRectMax());
        if (ImGui::IsMouseHoveringRect(at, end)) {
            ImGui::SetTooltip("MyEngine %s çıktı.\nTıkla: indirme sayfası", m_updates.latestVersion().c_str());
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) openUrl(m_updates.releasePage());
        }
    }

    ImGui::SameLine(0.f, 10.f);
    ImGui::SetCursorPosY(textY);
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::mix(pal.text, pal.textDim, 0.3f));
    ImGui::TextUnformatted(m_status.c_str());
    ImGui::PopStyleColor();

    // sağ blok: sade metrikler. FPS tıklanabilir → Profiler (ayrıntılı
    // kare süresi, draw call, culling ve sahne CPU grafikleri orada).
    {
        auto st = Renderer2D::getStats();
        Scene* sc = m_playing ? SceneManager::getCurrent() : m_editScene.get();
        int ents = sc ? (int)sc->getRegistry().view<TagComponent>().size() : 0;

        char fps[32];
        std::snprintf(fps, sizeof(fps), "%.0f FPS", getFPS());
        char right[128];
        std::snprintf(right, sizeof(right), "%u çizim   ·   %d nesne   ·   %%%d",
                      st.drawCalls, ents, (int)(m_zoom * 100.f));

        const float gap = 18.f;
        const float fpsW = ImGui::CalcTextSize(fps).x + 12.f;
        const float w = fpsW + gap + ImGui::CalcTextSize(right).x;
        ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 20.f,
                                 ImGui::GetWindowWidth() - w - 14.f));
        // FPS, Profiler'ı açıp kapatan küçük bir haptır (açıkken aksan tonunda).
        {
            const ImVec2 size(fpsW, line + 6.f);
            ImGui::SetCursorPosY(midY - size.y * 0.5f);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##fps", size)) {
                m_showProfiler = !m_showProfiler;
                m_focusProfilerPanel = m_showProfiler;
            }
            const bool hov = ImGui::IsItemHovered();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 mx(at.x + size.x, at.y + size.y);
            if (m_showProfiler || hov)
                dl->AddRectFilled(at, mx, EditorTheme::U32(m_showProfiler
                                          ? EditorTheme::alpha(pal.accent, 0.18f) : pal.bg2),
                                  size.y * 0.5f);
            const ImVec2 ts = ImGui::CalcTextSize(fps);
            dl->AddText(ImVec2(at.x + (size.x - ts.x) * 0.5f, at.y + (size.y - ts.y) * 0.5f),
                        EditorTheme::U32(m_showProfiler ? pal.accent : pal.textDim), fps);
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Profiler'ı aç/kapat\n%s",
                              getConfig().vsync ? "VSync açık: FPS ekran hızına kilitli."
                                                : "VSync kapalı: ham FPS ölçülüyor.");
        ImGui::SameLine(0.f, gap);
        ImGui::SetCursorPosY(textY);
        ImGui::TextDisabled("%s", right);
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();
}

// ════════════════════════════════════════════════════════════════════════════
//  v3.5 — OYUN ÖNİZLEME: primary kameranın CANLI görüntüsü (Unity 'Game')
//  Panel neyse oyuncunun çözünürlüğü odur — kamerayı editörde kaydır,
//  oyuncunun tam olarak ne göreceğini yan panelde izle.
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawGameView() {
    if (!m_showGameView) {
        m_gameViewVisible = false;
        return;
    }
    m_gameViewVisible = EditorUI::BeginPanel(kGameViewWindow, &m_showGameView);
    if (!m_gameViewVisible) { ImGui::End(); return; }

    if (m_playing) {
        ImGui::TextDisabled("Oynarken oyun Sahne sekmesinde görünür.");
        ImGui::End();
        return;
    }
    if (!m_editScene || m_editScene->getPrimaryCamera() == entt::null) {
        ImGui::TextWrapped("Sahnede ana kamera yok.");
        ImGui::TextDisabled("Sahnede + Ekle > Kamera ile ekleyin;\n"
                            "Inspector'da 'Ana kamera' işaretli olsun.");
        ImGui::End();
        return;
    }

    ImVec2 avail = ImGui::GetContentRegionAvail();
    avail.x = std::max(avail.x, 8.f);
    avail.y = std::max(avail.y, 8.f);
    m_gameViewSize = { avail.x, avail.y };   // GL fazı gelecek frame bu boyuta çizer

    ImGui::Image((ImTextureID)ImGuiBackend::textureId(m_gameFbo.getColorTexture()),
                 avail, ImVec2(0, 1), ImVec2(1, 0));

    // köşe: çözünürlük etiketi
    ImDrawList* dl = ImGui::GetWindowDrawList();
    char res[48];
    std::snprintf(res, sizeof(res), "%dx%d", (int)avail.x, (int)avail.y);
    ImVec2 p(ImGui::GetItemRectMin().x + 8.f, ImGui::GetItemRectMax().y - 24.f);
    dl->AddRectFilled(p, ImVec2(p.x + ImGui::CalcTextSize(res).x + 12.f, p.y + 18.f),
                      IM_COL32(0, 0, 0, 140), 4.f);
    dl->AddText(ImVec2(p.x + 6.f, p.y + 2.f), IM_COL32(230, 230, 230, 220), res);

    ImGui::End();
}

// ════════════════════════════════════════════════════════════════════════════
//  v3.5 — DIŞA AKTARMA diyaloğu
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawExportPopup() {
    namespace fs = std::filesystem;
    const char* kTitle = "Oyunu Dışa Aktar";
    static std::string lastErr;
    if (m_openExportPopup) {
        ImGui::OpenPopup(kTitle);
        m_openExportPopup = false;
        m_exportFinished = false;
        lastErr.clear();
        // Ayarlar projenin kendisinden (project.json → game); her dışa aktarmada
        // aynı değerlerle başlanır.
        ProjectInfo info;
        ProjectSettings::load(m_projectRoot, info);
        const std::string defaultScene = m_startScene.empty()
            ? relativeToProject(m_scenePath) : m_startScene;
        std::snprintf(m_expScene, sizeof(m_expScene), "%s", defaultScene.c_str());
        std::string appName;
        for (char c : info.name)
            if (std::string("/\\:*?\"<>|").find(c) == std::string::npos) appName += c;
        std::snprintf(m_expName, sizeof(m_expName), "%s", appName.empty() ? "Oyun" : appName.c_str());
        std::snprintf(m_expTitle, sizeof(m_expTitle), "%s",
                      (info.game.title.empty() ? info.name : info.game.title).c_str());
        std::snprintf(m_expVersion, sizeof(m_expVersion), "%s", info.game.version.c_str());
        std::snprintf(m_expIcon, sizeof(m_expIcon), "%s", info.game.icon.c_str());
        m_expLanguage = info.game.language.empty() ? "auto" : info.game.language;
        m_expW = info.game.width;
        m_expH = info.game.height;
        m_expFull = info.game.fullscreen;
        m_sceneListDirty = true;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(600.f, 0.f), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal(kTitle, nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
        return;
    if (m_sceneListDirty) refreshSceneList();

    const auto& pal = EditorTheme::pal();
    const float W = 576.f;
    const bool running = m_exportJob && !m_exportJob->done.load();

    // İş bittiyse sonucu al.
    if (m_exportJob && m_exportJob->done.load()) {
        if (m_exportJob->thread.joinable()) m_exportJob->thread.join();
        if (m_exportJob->ok) {
            m_exportFinished = true;
            m_status = "Dışa aktarıldı: " + m_exportJob->summary;
            LOG_INFO(m_status);
        } else {
            lastErr = m_exportJob->error;
            LOG_ERROR("Dışa aktarma başarısız: " << lastErr);
        }
    }

    auto accentButton = [&](const char* label, ImVec2 size, bool enabled = true) {
        if (!enabled) ImGui::BeginDisabled();
        ImGui::PushStyleColor(ImGuiCol_Button, pal.accent);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accentHi);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal.accentLo);
        ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::onAccent());
        const bool clicked = ImGui::Button(label, size);
        ImGui::PopStyleColor(4);
        if (!enabled) ImGui::EndDisabled();
        return clicked;
    };

    // ── Sonuç görünümü ───────────────────────────────────────────────────
    if (m_exportFinished && m_exportJob) {
        const ExportReport& rep = m_exportJob->report;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        dl->AddCircleFilled(ImVec2(p.x + 22.f, p.y + 22.f), 22.f,
                            EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.18f)));
        dl->AddLine(ImVec2(p.x + 12.f, p.y + 23.f), ImVec2(p.x + 19.f, p.y + 30.f),
                    EditorTheme::U32(pal.accent), 3.f);
        dl->AddLine(ImVec2(p.x + 19.f, p.y + 30.f), ImVec2(p.x + 33.f, p.y + 14.f),
                    EditorTheme::U32(pal.accent), 3.f);
        ImGui::SetCursorScreenPos(ImVec2(p.x + 60.f, p.y + 2.f));
        ImGui::BeginGroup();
        ImGui::PushFont(nullptr, 18.f);
        ImGui::TextUnformatted("Oyun hazır");
        ImGui::PopFont();
        ImGui::TextDisabled("%s", m_exportJob->summary.c_str());
        ImGui::EndGroup();
        ImGui::Dummy(ImVec2(W, 8.f));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + W);
        ImGui::TextColored(pal.textDim, "Oynamak için: %s", rep.app.string().c_str());
        if (!rep.zip.empty())
            ImGui::TextColored(pal.textDim, "Paylaşmak için: %s", rep.zip.filename().string().c_str());
#if defined(__APPLE__)
        ImGui::Spacing();
        ImGui::TextColored(pal.accent2,
            "Uygulama Apple'a kayıtlı (notarize) değil: indiren kişi ilk açılışta "
            "uygulamaya sağ tıklayıp \"Aç\"ı seçmeli (Sistem Ayarları > Gizlilik ve "
            "Güvenlik > \"Yine de Aç\").");
#endif
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        const float bw = 150.f;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + W - bw * 3.f - 16.f);
        const fs::path reveal = rep.zip.empty() ? rep.app : rep.zip;
        if (ImGui::Button("Klasörde göster", ImVec2(bw, 0))) {
#if defined(__APPLE__)
            std::thread([reveal] { Process::run({ "/usr/bin/open", "-R", reveal.string() }); }).detach();
#elif defined(_WIN32)
            std::thread([reveal] { Process::run({ "explorer.exe", "/select," + reveal.string() }); }).detach();
#endif
        }
        ImGui::SameLine(0.f, 8.f);
        if (ImGui::Button("Oyunu aç", ImVec2(bw, 0))) {
            const fs::path app = rep.app;
#if defined(__APPLE__)
            std::thread([app] { Process::run({ "/usr/bin/open", app.string() }); }).detach();
#else
            std::thread([app] { Process::run({ app.string() }); }).detach();
#endif
        }
        ImGui::SameLine(0.f, 8.f);
        if (accentButton("Tamam", ImVec2(bw, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            m_exportJob.reset();
            m_exportFinished = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
        return;
    }

    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + W);
    ImGui::TextDisabled("Tek dosyalık, dağıtılabilir bir oyun üretir: oyun çalıştırıcısı, "
                        "bütün varlıklar (tek pakette) ve derlenmiş script'ler. Oynayan kişi "
                        "motoru kurmaz; dosyaya çift tıklar.");
    ImGui::PopTextWrapPos();
    ImGui::Spacing();

    if (running) ImGui::BeginDisabled();
    ImGui::PushItemWidth(-FLT_MIN);
    if (ImGui::BeginTable("##export_props", 2, ImGuiTableFlags_SizingFixedFit, ImVec2(W, 0.f))) {
        ImGui::TableSetupColumn("##l", ImGuiTableColumnFlags_WidthFixed, 150.f);
        ImGui::TableSetupColumn("##v", ImGuiTableColumnFlags_WidthStretch);
        auto label = [&](const char* text) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(pal.textDim, "%s", text);
            ImGui::TableSetColumnIndex(1);
            ImGui::SetNextItemWidth(-FLT_MIN);
        };
        auto browseRow = [&](const char* id, char* buf, size_t size, bool folder) {
            const float browseW = ImGui::CalcTextSize("Seç...").x + 24.f;
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - browseW - 4.f);
            ImGui::InputText(id, buf, size);
            ImGui::SameLine(0.f, 4.f);
            ImGui::PushID(id);
            if (ImGui::Button("Seç...", ImVec2(browseW, 0.f))) {
                if (folder) {
                    if (auto dir = NativeFileDialog::chooseFolder("Dışa aktarma klasörü", m_projectRoot))
                        std::snprintf(buf, size, "%s", dir->string().c_str());
                } else if (auto file = NativeFileDialog::chooseFile("Oyunun ikonu (PNG)", m_projectRoot)) {
                    std::snprintf(buf, size, "%s", relativeToProject(file->string()).c_str());
                }
            }
            ImGui::PopID();
        };

        label("Uygulama adı");
        ImGui::InputText("##exp_name", m_expName, sizeof(m_expName));
        label("Pencere başlığı");
        ImGui::InputText("##exp_title", m_expTitle, sizeof(m_expTitle));
        label("Sürüm");
        ImGui::InputText("##exp_version", m_expVersion, sizeof(m_expVersion));
        label("Başlangıç sahnesi");
        if (EditorUI::BeginCombo("##exp_scene", m_expScene[0] ? m_expScene : "Seç...")) {
            for (const std::string& rel : m_sceneList)
                if (ImGui::Selectable(rel.c_str(), rel == m_expScene))
                    std::snprintf(m_expScene, sizeof(m_expScene), "%s", rel.c_str());
            ImGui::EndCombo();
        }
        label("Pencere boyutu");
        {
            const float half = (ImGui::GetContentRegionAvail().x - 4.f) * 0.5f;
            ImGui::SetNextItemWidth(half);
            ImGui::DragInt("##expw", &m_expW, 4, 320, 7680, "Genişlik %d");
            ImGui::SameLine(0.f, 4.f);
            ImGui::SetNextItemWidth(half);
            ImGui::DragInt("##exph", &m_expH, 4, 240, 4320, "Yükseklik %d");
        }
        label("Tam ekran");
        ImGui::Checkbox("##exp_full", &m_expFull);
        label("İkon (PNG)");
        browseRow("##exp_icon", m_expIcon, sizeof(m_expIcon), false);
        if (const std::vector<std::string> langs = Localization::languages(); !langs.empty()) {
            label("Dil");
            const std::string current = m_expLanguage == "auto"
                ? std::string("Otomatik (oyuncunun sistem dili)") : languageLabel(m_expLanguage);
            if (EditorUI::BeginCombo("##exp_lang", current.c_str())) {
                if (ImGui::Selectable("Otomatik (oyuncunun sistem dili)", m_expLanguage == "auto"))
                    m_expLanguage = "auto";
                for (const std::string& code : langs)
                    if (ImGui::Selectable(languageLabel(code).c_str(), m_expLanguage == code))
                        m_expLanguage = code;
                ImGui::EndCombo();
            }
        }
        label("Hedef klasör");
        browseRow("##exp_dir", m_expDir, sizeof(m_expDir), true);
#if defined(__APPLE__)
        label("Paylaşım dosyası");
        ImGui::Checkbox("Ayrıca .zip oluştur##exp_zip", &m_expZip);
#endif
        ImGui::EndTable();
    }
    ImGui::PopItemWidth();
    if (running) ImGui::EndDisabled();

    if (running) {
        std::string progress;
        {
            std::lock_guard<std::mutex> lock(m_exportJob->mutex);
            progress = m_exportJob->progress;
        }
        ImGui::Spacing();
        const ImVec2 c = ImGui::GetCursorScreenPos();
        const float t = static_cast<float>(ImGui::GetTime());
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->PathArcTo(ImVec2(c.x + 9.f, c.y + 9.f), 7.f, t * 6.f, t * 6.f + 4.2f, 20);
        dl->PathStroke(EditorTheme::U32(pal.accent), 0, 2.2f);
        ImGui::SetCursorScreenPos(ImVec2(c.x + 26.f, c.y));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + W - 30.f);
        ImGui::TextColored(pal.textDim, "%s", progress.empty() ? "Hazırlanıyor..." : progress.c_str());
        ImGui::PopTextWrapPos();
    } else if (!lastErr.empty()) {
        ImGui::Spacing();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + W);
        ImGui::TextColored(ImVec4(0.96f, 0.42f, 0.38f, 1.f), "%s", lastErr.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::Spacing();

    // Düğmeler sağa yaslı: İptal · Dışa aktar (ana eylem aksan renginde)
    const float bw = 120.f;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + W - bw * 2.f - 8.f);
    if (running) ImGui::BeginDisabled();
    if (ImGui::Button("İptal", ImVec2(bw, 0)) || (!running && ImGui::IsKeyPressed(ImGuiKey_Escape))) {
        lastErr.clear();
        m_exportJob.reset();
        ImGui::CloseCurrentPopup();
    }
    if (running) ImGui::EndDisabled();
    ImGui::SameLine(0.f, 8.f);
    if (accentButton(running ? "Çalışıyor..." : "Dışa aktar", ImVec2(bw, 0), !running)) {
        lastErr.clear();
        startExport();
    }
    ImGui::EndPopup();
}

void EditorApp::startExport() {
    if (m_exportJob && m_exportJob->thread.joinable()) m_exportJob->thread.join();
    UI::setReferenceSize({ static_cast<float>(m_expW), static_cast<float>(m_expH) });
    // Değerler projeye yazılır: bir sonraki dışa aktarma aynı ayarlarla başlar.
    ProjectInfo info;
    ProjectSettings::load(m_projectRoot, info);
    info.game.title = m_expTitle;
    info.game.version = m_expVersion[0] ? m_expVersion : "1.0.0";
    info.game.width = m_expW;
    info.game.height = m_expH;
    info.game.fullscreen = m_expFull;
    info.game.icon = m_expIcon;
    info.game.language = m_expLanguage;
    if (info.formatVersion == 0) info.formatVersion = ProjectSettings::kFormatVersion;
    ProjectSettings::save(m_projectRoot, info);
    if (m_gameLanguage != m_expLanguage) {
        m_gameLanguage = m_expLanguage;
        if (!m_playing) Localization::setLanguage(m_gameLanguage);
    }

    ExportOptions o;
    o.projectRoot = m_projectRoot;
    o.outDir   = m_expDir;
    o.exeName  = m_expName[0] ? m_expName : "Oyun";
    o.scene    = m_expScene;
    o.title    = m_expTitle;
    o.width    = m_expW;
    o.height   = m_expH;
    o.fullscreen = m_expFull;
    o.version  = info.game.version;
    o.bundleId = info.game.bundleId;
    o.icon     = m_expIcon;
    o.language = m_expLanguage;
    o.renderer = info.game.renderer;
    o.scriptUnits = info.layers.scriptUnits;
    o.zip      = m_expZip;

    m_exportJob = std::make_unique<ExportJob>();
    ExportJob* job = m_exportJob.get();
    o.onLine = [job](const std::string& line) {
        if (line.empty()) return;
        std::lock_guard<std::mutex> lock(job->mutex);
        job->progress = line;
    };
    job->thread = std::thread([job, o] {
        std::string summary, error;
        ExportReport report;
        const bool ok = GameExporter::run(o, summary, error, &report);
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->ok = ok;
            job->summary = summary;
            job->error = error;
            job->report = report;
        }
        job->done = true;
    });
}

void EditorApp::playInSeparateWindow() {
    namespace fs = std::filesystem;
    if (!m_hasProject) return;
    if (m_dirty) saveScene();   // çalıştırıcı diskteki sahneyi okur
    fs::path player = GameExporter::playerTemplate();
#if defined(__APPLE__)
    if (!player.empty()) player = player / "Contents" / "MacOS" / "MyEnginePlayer";
#endif
    if (player.empty()) player = PlatformPaths::executablePath();   // gömülü script'li motor
    const std::string root = m_projectRoot;
    std::thread([player, root] { Process::run({ player.string(), "--project", root }); }).detach();
    m_status = "Oyun ayrı pencerede başlatıldı (dışa aktarılmış hali gibi)";
}

// ════════════════════════════════════════════════════════════════════════════
//  HIZLI KOMUT — modern uygulamalardaki Ctrl/⌘+K iş akışı
//  Menülerde yol aramadan tüm önemli eylemler yazılarak bulunabilir.
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawCommandPalette() {
    using EditorUI::Icon;
    enum CommandId {
        FocusProject, OpenProject, NewFolder, ImportFile,
        NewSceneCmd, SaveSceneAs, SceneSettingsCmd, SetStartScene,
        SaveScene, PlayStop, Undo, Redo, ExportGame,
        ShowConsole, ShowProfiler, ResetLayout, RebuildScripts,
    };
    struct Command {
        CommandId id;
        const char* title;
        const char* keywords;
        const char* shortcut;
        Icon icon;
        bool editOnly;
    };
    static const Command commands[] = {
        { FocusProject, "Proje dosyalarını göster", "asset browser klasor panel", "Ctrl/⌘+P", Icon::Folder, false },
        { OpenProject,  "Başka proje klasörü aç...", "project root klasor sec", "", Icon::Folder, true },
        { NewFolder,    "Projede yeni klasör oluştur", "folder dizin yeni", "", Icon::Plus, true },
        { ImportFile,   "Projeye dosya ekle...", "import copy asset ekle", "", Icon::Import, true },
        { SaveScene,    "Sahneyi kaydet", "save scene", "Ctrl/⌘+S", Icon::Save, true },
        { SaveSceneAs,  "Sahneyi farklı kaydet...", "save as scene yeni ad", "", Icon::Save, true },
        { NewSceneCmd,  "Yeni sahne...", "new scene sahne olustur sablon", "Ctrl/⌘+N", Icon::Plus, true },
        { SceneSettingsCmd, "Sahne ayarları (yerçekimi, müzik)", "scene settings gravity music", "", Icon::Scene, true },
        { SetStartScene, "Bu sahneyi başlangıç sahnesi yap", "start scene baslangic ilk", "", Icon::Play, true },
        { PlayStop,     "Oyunu oynat / durdur", "play run stop", "F5", Icon::Play, false },
        { Undo,         "Geri al", "undo", "Ctrl/⌘+Z", Icon::Undo, true },
        { Redo,         "Yinele", "redo", "Ctrl/⌘+Y", Icon::Redo, true },
        { ExportGame,   "Oyunu dışa aktar...", "export build paket", "", Icon::Export, true },
        { RebuildScripts, "Script'leri yeniden derle (hot reload)", "script derle reload cpp", "Ctrl/⌘+R", Icon::Refresh, false },
        { ShowConsole,  "Konsolu göster", "log console", "", Icon::Terminal, false },
        { ShowProfiler, "Performans / Profiler'ı göster", "fps frame draw call stres test", "", Icon::Chart, false },
        { ResetLayout,  "Yerleşimi sıfırla", "layout dock reset panel", "", Icon::Refresh, false },
    };

    if (m_openCommandPalette) {
        m_commandFilter[0] = '\0';
        m_commandSelection = 0;
        ImGui::OpenPopup("Hızlı Komut");
        m_openCommandPalette = false;
    }

    ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float popupWidth = std::min(580.f, viewport->WorkSize.x - 32.f);
    const float popupHeight = std::min(430.f, viewport->WorkSize.y - 32.f);
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.38f));
    ImGui::SetNextWindowSize(ImVec2(popupWidth, popupHeight),
                             ImGuiCond_Appearing);
    // Başlıktaki kapatma düğmesi (open=false olunca ImGui pencereyi kapatır).
    bool open = true;
    if (!ImGui::BeginPopupModal("Hızlı Komut", &open,
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings))
        return;

    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1.f);
    const bool changed = ImGui::InputTextWithHint(
        "##command_search", "Bir komut ara... (örn. FPS, proje, kaydet)",
        m_commandFilter, sizeof(m_commandFilter));
    if (changed) m_commandSelection = 0;

    auto folded = [](const char* value) {
        std::string result = value ? value : "";
        std::transform(result.begin(), result.end(), result.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return result;
    };
    const std::string needle = folded(m_commandFilter);
    std::vector<int> matches;
    for (int i = 0; i < static_cast<int>(std::size(commands)); ++i) {
        const std::string haystack = folded(commands[i].title) + " " +
                                     folded(commands[i].keywords);
        if (needle.empty() || haystack.find(needle) != std::string::npos)
            matches.push_back(i);
    }

    if (!matches.empty()) {
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, false))
            m_commandSelection = std::min(m_commandSelection + 1,
                                           static_cast<int>(matches.size()) - 1);
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, false))
            m_commandSelection = std::max(m_commandSelection - 1, 0);
    } else {
        m_commandSelection = 0;
    }

    ImGui::Spacing();
    ImGui::BeginChild("##command_results", ImVec2(0.f, -34.f), false);
    int execute = -1;
    for (int row = 0; row < static_cast<int>(matches.size()); ++row) {
        const int index = matches[row];
        const Command& command = commands[index];
        const bool enabled = !command.editOnly || !m_playing;
        ImGui::PushID(index);
        if (!enabled) ImGui::BeginDisabled();
        if (EditorUI::RowSelectable("##command", command.title,
                                    row == m_commandSelection, &command.icon))
            execute = index;
        if (ImGui::IsItemHovered()) m_commandSelection = row;
        EditorUI::RowTrailingText(command.shortcut);
        if (!enabled) ImGui::EndDisabled();
        ImGui::PopID();
    }
    if (matches.empty()) {
        ImGui::Spacing();
        ImGui::TextDisabled("Eşleşen komut yok.");
    }
    ImGui::EndChild();

    if (!matches.empty() && ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
        const int index = matches[static_cast<std::size_t>(m_commandSelection)];
        if (!commands[index].editOnly || !m_playing) execute = index;
    }
    ImGui::TextDisabled("↑↓ seç  •  Enter çalıştır  •  Esc kapat");

    // Esc paleti kapatır (altta yazdığı gibi); arama kutusu Esc'yi yutsa da
    // tuşun bu karedeki basılışı okunur.
    if (execute >= 0 || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();

    if (execute < 0) return;
    switch (commands[execute].id) {
        case FocusProject:
            m_focusProjectPanel = true;
            break;
        case OpenProject:
            m_focusProjectPanel = true;
            m_assets.chooseProjectRoot();
            break;
        case NewFolder:
            m_focusProjectPanel = true;
            m_assets.beginCreateFolder();
            break;
        case ImportFile:
            m_focusProjectPanel = true;
            m_assets.chooseFileToImport();
            break;
        case SaveScene:
            saveScene();
            break;
        case SaveSceneAs:
            m_openSaveAsPopup = true;
            break;
        case NewSceneCmd:
            requestNewScene();
            break;
        case SceneSettingsCmd:
            showSceneSettings();
            break;
        case SetStartScene:
            if (ProjectSettings::setStartScene(m_scenePath, m_projectRoot)) {
                m_startScene = relativeToProject(m_scenePath);
                m_status = "Başlangıç sahnesi: " + m_startScene;
            }
            break;
        case PlayStop:
            if (m_playing) stopPlay(); else startPlay();
            break;
        case Undo:
            doUndo();
            break;
        case Redo:
            doRedo();
            break;
        case RebuildScripts:
            if (m_hotReload.enabled()) m_hotReload.requestBuild();
            else m_status = "Bu platformda script'ler motora gömülü; hot reload yok.";
            break;
        case ExportGame:
            m_openExportPopup = true;
            break;
        case ShowConsole:
            m_showConsole = true;
            ImGui::SetWindowFocus("Konsol");
            break;
        case ShowProfiler:
            m_showProfiler = true;
            m_focusProfilerPanel = true;
            break;
        case ResetLayout:
            m_resetLayout = true;
            break;
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  v3.5 — Hakkında / Kısayollar
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawAboutPopup() {
    if (m_openAboutPopup) {
        ImGui::OpenPopup("Hakkında");
        m_openAboutPopup = false;
    }
    ImVec2 cn = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(cn, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

    if (!ImGui::BeginPopupModal("Hakkında", nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize))
        return;

    ImGui::Text("MyEngine 2D — sürüm %s", ProjectSettings::engineVersion());
    if (GraphicsDevice* device = m_window.getDevice()) {
        ImGui::TextDisabled("SDL2 · %s · %s · EnTT · Box2D v3 · Dear ImGui",
                            RHI::backendName(device->backend()),
                            device->deviceName());
    } else {
        ImGui::TextDisabled("SDL2 · EnTT · Box2D v3 · Dear ImGui");
    }
    ImGui::Separator();

    if (ImGui::BeginTable("##keys", 2,
            ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
        auto row = [](const char* k, const char* v) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextUnformatted(k);
            ImGui::TableNextColumn(); ImGui::TextDisabled("%s", v);
        };
        row("F5",            "Oynat / Durdur");
        row("F6 / F7",       "Duraklat / Tek kare ilerle");
        row("Q / W / E / R", "Seç / Taşı / Döndür / Ölçekle");
        row("Ctrl/⌘+Z / Y",  "Geri al / Yinele");
        row("Ctrl/⌘+D · Del", "Çoğalt · Sil");
        row("F",             "Seçiliye odaklan");
        row("Ctrl/⌘+S",      "Kaydet");
        row("Ctrl/⌘+N",      "Yeni sahne");
        row("Ctrl/⌘+O",      "Sahne listesi (sahne aç)");
        row("Sağ tık (sahne)", "Buraya nesne ekle / nesne eylemleri");
        row("Ctrl/⌘+K",      "Hızlı komut araması");
        row("Ctrl/⌘+P",      "Proje dosyalarını göster");
        row("Ctrl (bas-tut)","Kenetlemeyi geçici tersine çevir");
        row("F1",            "Çarpıştırıcıları göster");
        row("Tekerlek",      "Yakınlaştır / uzaklaştır");
        row("Sağ / orta tuşla sürükle", "Görünümü kaydır");
        ImGui::EndTable();
    }

    ImGui::Spacing();
    // Tek düğme sağa yaslı (diğer pencerelerle aynı düzen).
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - 120.f);
    if (ImGui::Button("Kapat", ImVec2(120, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}
