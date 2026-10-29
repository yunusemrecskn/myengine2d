#include "Editor/App/EditorApp.h"
#include "Scene/Reflection/ComponentRegistry.h"
#include "Scene/ProjectSettings.h"
#include "Scene/Components/Components.h"
#include "Core/Log.h"
#include "Runtime/SceneManager.h"
#include <algorithm>
#include <imgui.h>
#include <imgui_internal.h>
#include <cstdlib>
#include <filesystem>
#include <functional>

// ════════════════════════════════════════════════════════════════════════════
//  Editör taraması (MYENGINE_EDITOR_SWEEP=1)
//
//  Editörün bütün yüzeylerini sırayla açar: projedeki her sahne ve prefab,
//  her nesnenin Inspector'ı, bütün bileşenleri taşıyan bir nesne, çoklu
//  seçim, Ayarlar'ın her sayfası, ikincil paneller, listeler, kod editörü,
//  Oynat / duraklat / tek kare / durdur. Debug derlemede ImGui'nin yapı
//  doğrulamaları (Begin/End, Push/Pop eşleşmesi) açıktır: bir yüzey bozuksa
//  tarama çökme raporuyla durur. Sonda "[TARAMA] bitti" yazar ve çıkar.
//
//      MYENGINE_EDITOR_SWEEP=1 MYENGINE_EDITOR_NO_PERSIST=1 MYENGINE_MUTE=1 \
//      MYENGINE_PROJECT=<proje kopyası> MyEngine.app/Contents/MacOS/MyEngine
// ════════════════════════════════════════════════════════════════════════════
struct EditorApp::Sweep {
    struct Step {
        std::string           what;
        std::function<void()> run;
        int                   frames = 0;   // adımdan sonra beklenecek kare
    };
    std::vector<Step> steps;
    std::size_t       next = 0;
    int               wait = 0;
    bool              built = false;
    bool              failed = false;

    // Sıradaki adımın hemen arkasına (adım kendi alt adımlarını üretir).
    void insertNext(std::vector<Step> more) {
        steps.insert(steps.begin() + static_cast<std::ptrdiff_t>(next), more.begin(), more.end());
    }
};

void EditorApp::sweepTick() {
    static const bool enabled = [] {
        const char* v = std::getenv("MYENGINE_EDITOR_SWEEP");
        return v && v[0] && v[0] != '0';
    }();
    if (!enabled || ImGui::GetFrameCount() < 40) return;   // proje ve yerleşim otursun
    if (!m_sweep) m_sweep = std::make_shared<Sweep>();
    Sweep& s = *m_sweep;
    namespace fs = std::filesystem;
    using Step = Sweep::Step;

    if (!s.built) {
        s.built = true;
        const fs::path root = fs::u8path(m_projectRoot);

        // Bir sahnenin her nesnesi bir kare seçili (Inspector'ın bütün kartları).
        auto selectEach = [this, &s] {
            if (!m_editScene) return;
            std::vector<Step> more;
            for (const entt::entity e : m_editScene->getRegistry().view<TagComponent>())
                more.push_back({ "nesne", [this, e] {
                    if (m_editScene && m_editScene->getRegistry().valid(e)) m_selection.set(m_selected = e, { e });
                }, 0 });
            s.insertNext(std::move(more));
        };
        std::vector<std::string> documents;
        if (m_hasProject) {
            for (const std::string& rel : ProjectSettings::findSceneFiles(m_projectRoot))
                documents.push_back((root / fs::u8path(rel)).u8string());
            std::error_code ec;
            for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
                 !ec && it != end; it.increment(ec)) {
                const std::string name = it->path().filename().u8string();
                if (it->is_directory(ec) && !name.empty() && name[0] == '.') it.disable_recursion_pending();
                else if (name.size() > 12 && name.compare(name.size() - 12, 12, ".prefab.json") == 0)
                    documents.push_back(it->path().u8string());
            }
        }
        for (const std::string& doc : documents) {
            s.steps.push_back({ "belge aç: " + doc, [this, doc] { openSceneTab(doc); }, 3 });
            s.steps.push_back({ "nesneleri seç", selectEach, 0 });
        }

        // Bütün bileşenler tek nesnede (her kart en az bir kez), sonra çoklu seçim.
        s.steps.push_back({ "bütün bileşenler", [this] {
            if (!m_editScene) return;
            auto& reg = m_editScene->getRegistry();
            const entt::entity e = m_editScene->createEntity("Tarama").getHandle();
            for (const ComponentInfo& info : ComponentRegistry::all())
                if (info.emplace && info.has && !info.has(reg, e)) info.emplace(reg, e);
            m_selection.set(m_selected = e, { e });
        }, 4 });
        s.steps.push_back({ "bileşen ekle listesi", [this] { m_inspector.openAddComponentMenu(nullptr); }, 3 });
        s.steps.push_back({ "bileşen ara", [this] { m_inspector.openAddComponentMenu("a"); }, 3 });
        s.steps.push_back({ "çoklu seçim", [this] {
            if (!m_editScene) return;
            std::vector<entt::entity> items;
            for (const entt::entity e : m_editScene->getRegistry().view<TagComponent>()) {
                items.push_back(e);
                if (items.size() == 3) break;
            }
            if (!items.empty()) m_selection.set(m_selected = items.front(), items);
        }, 3 });
        s.steps.push_back({ "çoğalt / geri al / yinele", [this] {
            m_actions.run("edit.duplicate");
            m_actions.run("edit.undo");
            m_actions.run("edit.redo");
            m_actions.run("edit.undo");
        }, 3 });

        // Ayarlar'ın her sayfası.
        using P = SettingsWindow::Page;
        for (const P page : { P::General, P::Display, P::Input, P::Physics, P::Audio, P::EditorRendering, P::Shortcuts })
            s.steps.push_back({ "ayarlar sayfası", [this, page] { openSettings(page); }, 4 });

        // İkincil paneller ve listeler.
        s.steps.push_back({ "Ekle menüsü", [this] { m_openAddMenu = true; }, 3 });
        s.steps.push_back({ "paneller", [this] {
            m_showProfiler = m_showHistory = m_showAnimTree = m_showRemote = true;
            m_showFindInFiles = true;
        }, 6 });
        s.steps.push_back({ "hızlı aç", [this] { m_openQuickOpen = true; }, 3 });
        s.steps.push_back({ "komut paleti", [this] { m_actions.run("palette.open"); }, 3 });
        s.steps.push_back({ "hakkında", [this] { m_actions.run("help.about"); }, 3 });
        s.steps.push_back({ "tema editörü", [this] { openThemeEditor(); }, 3 });
        s.steps.push_back({ "kod editörü", [this, root] {
            std::error_code ec;
            for (fs::recursive_directory_iterator it(root / "Scripts", ec), end; !ec && it != end; it.increment(ec))
                if (it->path().extension() == ".cpp") {
                    m_code.openFileAt(it->path().u8string(), 1, 1);
                    m_showCode = true;
                    break;
                }
        }, 5 });
        s.steps.push_back({ "tile paleti ve animasyon", [this] {
            if (!m_editScene) return;
            auto& reg = m_editScene->getRegistry();
            for (const entt::entity e : reg.view<TilemapComponent>()) { m_selection.set(m_selected = e, { e }); break; }
            m_showTiles = true;
        }, 4 });
        s.steps.push_back({ "animasyon paneli", [this] {
            if (!m_editScene) return;
            auto& reg = m_editScene->getRegistry();
            for (const entt::entity e : reg.view<AnimationPlayerComponent>()) { m_selection.set(m_selected = e, { e }); break; }
            m_showAnimation = true;
        }, 4 });
        s.steps.push_back({ "proje yöneticisi", [this] { m_showProjectManager = true; }, 4 });
        s.steps.push_back({ "proje yöneticisinden dön", [this] { m_showProjectManager = false; }, 3 });

        // Oynat: oyun bir süre çalışır, duraklar, tek kare ilerler, durur.
        s.steps.push_back({ "oynat", [this] { if (!m_playing) m_actions.run("play.toggle"); }, 120 });
        s.steps.push_back({ "duraklat", [this] { m_actions.run("play.pause"); }, 5 });
        s.steps.push_back({ "tek kare", [this] { m_actions.run("play.step"); }, 5 });
        s.steps.push_back({ "durdur", [this] { if (m_playing) m_actions.run("play.toggle"); }, 10 });
        // QA: başarılı görünen fakat hiç başlayamamış bir Oynat da hatadır.
        int cycles = 0;
        if (const char* value = std::getenv("MYENGINE_EDITOR_PLAY_CYCLES"))
            cycles = std::clamp(std::atoi(value), 0, 1000);
        if (cycles > 0) s.steps.push_back({ "QA başlangıç sahnesi ve script derlemesi", [this, &s] {
            m_hotReload.wait();
            m_hotReload.update();
            if (m_hotReload.state() != ScriptHotReload::State::Idle) {
                s.failed = true; LOG_ERROR("[TARAMA] Script derlemesi tamamlanamadı");
            }
            const std::string start = ProjectSettings::resolveStartScene(m_projectRoot);
            if (!start.empty()) openSceneTab((fs::u8path(m_projectRoot) / fs::u8path(start)).u8string());
        }, 4 });
        for (int i = 0; i < cycles; ++i) {
            s.steps.push_back({ "QA oynat", [this, &s] {
                startPlay();
                if (!m_playing) { s.failed = true; LOG_ERROR("[TARAMA] Oynat başlayamadı"); }
            }, 3 });
            s.steps.push_back({ "QA duraklat / tek kare", [this] {
                m_actions.run("play.pause"); m_actions.run("play.step");
            }, 2 });
            s.steps.push_back({ "QA durdur", [this, &s] {
                stopPlay();
                if (m_playing || SceneManager::getCurrent()) {
                    s.failed = true; LOG_ERROR("[TARAMA] Oynat oturumu kapanmadı");
                }
            }, 2 });
        }
    }

    if (s.wait > 0) {
        --s.wait;
        return;
    }
    // Önceki adımın açtığı liste ve pencereler kapanır (bir sonraki karede).
    if (GImGui) GImGui->OpenPopupStack.resize(0);
    if (s.next >= s.steps.size()) {
        if (s.failed) { LOG_ERROR("[TARAMA] başarısız"); quit(); return; }
        LOG_INFO("[TARAMA] bitti: " << s.steps.size() << " adım, ImGui doğrulaması temiz");
        quit();
        return;
    }
    Sweep::Step step = s.steps[s.next++];   // adım listeye yeni adım ekleyebilir: kopya
    if (step.what != "nesne") LOG_INFO("[TARAMA] " << s.next << "/" << s.steps.size() << " " << step.what);
    step.run();
    s.wait = step.frames;
}
