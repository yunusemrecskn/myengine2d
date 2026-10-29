#include "Editor/App/EditorApp.h"
#include "Scene/SceneSerializer.h"
#include "Core/FileUtil.h"
#include "TestHarness.h"
#include "Platform/Process.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <filesystem>
#include <chrono>
#include <functional>
#include <iostream>
#include <limits>

// Drive the production modal code in a headless ImGui context.
// Explicit template instantiation keeps test access out of the editor API.
#define ACCESS(T, tag, member) \
    struct tag { friend auto access(tag); }; \
    template<auto M> struct tag##Access { friend auto access(tag) { return M; } }; \
    template struct tag##Access<&T::member>;
ACCESS(EditorApp, Root, m_projectRoot)
ACCESS(EditorApp, HasProject, m_hasProject)
ACCESS(EditorApp, Path, m_scenePath)
ACCESS(EditorApp, SceneData, m_editScene)
ACCESS(EditorApp, History, m_history)
ACCESS(EditorApp, Dirty, m_dirty)
ACCESS(EditorApp, Tabs, m_tabs)
ACCESS(EditorApp, Active, m_activeTab)
ACCESS(EditorApp, LastAutosave, m_lastAutosave)
ACCESS(EditorApp, OpenTab, openSceneTab)
ACCESS(EditorApp, EnsureTabs, ensureSceneTabs)
ACCESS(EditorApp, MarkDirty, markDirty)
ACCESS(EditorApp, RequestClose, requestCloseSceneTab)
ACCESS(EditorApp, DrawClose, drawCloseTabPopup)
ACCESS(EditorApp, Autosave, autosaveTick)
ACCESS(EditorApp, AutosavePath, autosavePath)
ACCESS(EditorApp, Save, saveScene)
ACCESS(EditorApp, SaveAll, saveAllScenes)
ACCESS(EditorApp, RequestQuit, requestQuit)
ACCESS(EditorApp, DrawQuit, drawQuitConfirmPopup)
ACCESS(EditorApp, QuitRequested, m_quitRequested)
ACCESS(EditorApp, CheckAutosave, checkAutosave)
ACCESS(EditorApp, DrawRecovery, drawRecoverPopup)
ACCESS(EditorApp, Status, m_status)
ACCESS(Application, Running, m_running)
ACCESS(CodeEditorPanel, CodeDocs, m_docs)
ACCESS(CodeEditorPanel, DiagnosticJump, jumpToDiagnostic)
#undef ACCESS

template<class Tag> decltype(auto) field(EditorApp& app, Tag tag) { return app.*access(tag); }
template<class Tag, class... Args> decltype(auto) invoke(EditorApp& app, Tag tag, Args&&... args) {
    return (app.*access(tag))(std::forward<Args>(args)...);
}
namespace fs = std::filesystem;

void frame(EditorApp& app, void (EditorApp::*draw)(), ImGuiID activate = 0, ImGuiWindow* window = nullptr) {
    ImGui::NewFrame();
    if (activate) {
        auto& g = *GImGui;
        g.NavWindow = window;
        g.NavInputSource = ImGuiInputSource_Keyboard;
        g.NavActivateId = g.NavActivateDownId = g.NavActivatePressedId = activate;
    }
    (app.*draw)();
    ImGui::Render();
}
template<class Tag> void draw(EditorApp& app, Tag tag) { frame(app, access(tag)); }
template<class Tag> void button(EditorApp& app, Tag tag, const char* title, const char* text) {
    draw(app, tag);
    draw(app, tag);
    auto* window = ImGui::FindWindowByName(title);
    CHECK(window && window->Active, "requested production popup is visible");
    if (window) frame(app, access(tag), window->GetID(text), window);
}
std::size_t count(Scene& scene) { return scene.getRegistry().view<TagComponent>().size(); }
std::size_t countFile(const fs::path& path) {
    Scene scene("read-back");
    CHECK(SceneSerializer::deserialize(scene, path.string()), "saved scene can be read back");
    return count(scene);
}
void change(EditorApp& app) {
    field(app, SceneData{})->createEntity("unsaved change");
    invoke(app, MarkDirty{}, true);
}
fs::path autosave(EditorApp& app) {
    field(app, LastAutosave{}) = std::chrono::steady_clock::now() - std::chrono::seconds(61);
    invoke(app, Autosave{});
    auto path = invoke(app, AutosavePath{}, field(app, Path{}));
    CHECK(fs::is_regular_file(path), "real autosave writes the dirty scene");
    return path;
}
void initialize(EditorApp& app, const fs::path& root) {
    field(app, Root{}) = root.string();
    field(app, HasProject{}) = true;
    field(app, Path{}) = (root / "A.json").string();
    field(app, SceneData{}) = std::make_shared<Scene>("probe");
    SceneSerializer::deserialize(*field(app, SceneData{}), field(app, Path{}));
    field(app, History{}).reset(*field(app, SceneData{}));
    invoke(app, EnsureTabs{});
}

int main() {
    const TestHarness::Init harness("Editor document dialogs");
    fs::path root = fs::temp_directory_path() / ("myengine_editor_documents_" +
        std::to_string(Process::currentId()) + "_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root);
    Scene initial("probe"); initial.createEntity("saved entity");
    CHECK(SceneSerializer::serialize(initial, (root / "A.json").string()), "fixture A saved");
    CHECK(SceneSerializer::serialize(initial, (root / "B.json").string()), "fixture B saved");
    ImGui::CreateContext();
    auto& io = ImGui::GetIO(); io.DisplaySize = {1280, 800}; io.DeltaTime = 1.f / 60;
    io.IniFilename = nullptr; io.LogFilename = nullptr;
    io.Fonts->AddFontDefault();
    unsigned char* pixels; int width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    {
        EditorApp app; initialize(app, root);
        invoke(app, OpenTab{}, (root / "B.json").string());
        CHECK(field(app, Tabs{}).size() == 2, "two real scene tabs open");
        change(app); auto recovery = autosave(app);
        invoke(app, RequestClose{}, field(app, Active{}));
        button(app, DrawClose{}, "Sekme kapatılsın mı?", "İptal");
        CHECK(field(app, Tabs{}).size() == 2 && field(app, Dirty{}), "close cancel retains tab and dirty changes");
        CHECK(GImGui->OpenPopupStack.empty() && fs::is_regular_file(recovery), "cancel closes popup and preserves recovery");
        CHECK(countFile(root / "B.json") == 1, "cancel never changes saved scene");

        invoke(app, RequestClose{}, field(app, Active{})); draw(app, DrawClose{});
        io.AddKeyEvent(ImGuiKey_Escape, true); draw(app, DrawClose{});
        io.AddKeyEvent(ImGuiKey_Escape, false); draw(app, DrawClose{});
        CHECK(GImGui->OpenPopupStack.empty() && field(app, Tabs{}).size() == 2 && field(app, Dirty{}), "Escape cancels tab closure safely");

        invoke(app, RequestClose{}, field(app, Active{}));
        button(app, DrawClose{}, "Sekme kapatılsın mı?", "Kaydet ve kapat");
        CHECK(field(app, Tabs{}).size() == 1 && !field(app, Dirty{}), "save-and-close returns to unchanged tab");
        CHECK(countFile(root / "B.json") == 2 && !fs::exists(recovery), "save-and-close commits edits and removes recovery");

        invoke(app, OpenTab{}, (root / "B.json").string()); change(app); recovery = autosave(app);
        invoke(app, RequestClose{}, field(app, Active{}));
        button(app, DrawClose{}, "Sekme kapatılsın mı?", "Kaydetmeden kapat");
        CHECK(field(app, Tabs{}).size() == 1 && !fs::exists(recovery), "discard closes only the requested tab and its recovery");
        CHECK(countFile(root / "B.json") == 2, "discard preserves previously saved file bytes");

        invoke(app, OpenTab{}, (root / "B.json").string()); change(app);
        fs::create_directories(root / "blocked.json"); field(app, Path{}) = (root / "blocked.json").string();
        invoke(app, RequestClose{}, field(app, Active{}));
        button(app, DrawClose{}, "Sekme kapatılsın mı?", "Kaydet ve kapat");
        CHECK(field(app, Tabs{}).size() == 2 && field(app, Dirty{}) && !GImGui->OpenPopupStack.empty(), "failed save vetoes close and preserves dirty document");
        button(app, DrawClose{}, "Sekme kapatılsın mı?", "İptal");
        field(app, Path{}) = (root / "B.json").string(); autosave(app);
        invoke(app, OpenTab{}, (root / "A.json").string()); change(app); autosave(app);
        CHECK(invoke(app, SaveAll{}), "save-all handles inactive dirty scene tabs");
        CHECK(countFile(root / "A.json") == 2 && countFile(root / "B.json") == 3 && !field(app, Dirty{}), "save-all commits both active and inactive scenes");

        change(app); recovery = autosave(app); field(app, Running{}) = true;
        invoke(app, RequestQuit{});
        button(app, DrawQuit{}, "Kaydedilmemiş Değişiklikler", "İptal");
        CHECK(field(app, Running{}) && !field(app, QuitRequested{}) && field(app, Dirty{}), "quit cancel keeps application and dirty scene alive");
        CHECK(fs::exists(recovery), "quit cancel preserves recovery");
        invoke(app, RequestQuit{});
        button(app, DrawQuit{}, "Kaydedilmemiş Değişiklikler", "Kaydet ve Çık");
        CHECK(!field(app, Running{}) && countFile(root / "A.json") == 3 && !fs::exists(recovery), "save-and-quit commits changes before stopping");

        change(app); recovery = autosave(app); field(app, Running{}) = true;
        invoke(app, RequestQuit{});
        button(app, DrawQuit{}, "Kaydedilmemiş Değişiklikler", "Kaydetmeden Çık");
        CHECK(!field(app, Running{}) && countFile(root / "A.json") == 3 && !fs::exists(recovery), "discard-and-quit preserves saved scene and clears recovery");
    }
    {
        EditorApp app; initialize(app, root);
        const std::size_t before = countFile(root / "A.json");
        change(app); auto recovery = autosave(app);
        fs::last_write_time(recovery, fs::last_write_time(root / "A.json") + std::chrono::seconds(2));
        invoke(app, OpenTab{}, (root / "B.json").string());
        invoke(app, OpenTab{}, (root / "A.json").string());
        // Explicitly simulate a fresh document loading the saved state.
        auto saved = std::make_shared<Scene>("saved"); SceneSerializer::deserialize(*saved, (root / "A.json").string());
        field(app, SceneData{}) = saved; field(app, Dirty{}) = false;
        invoke(app, CheckAutosave{});
        button(app, DrawRecovery{}, "Kaydedilmemiş değişiklikler", "Geri yükle");
        CHECK(field(app, Dirty{}) && count(*field(app, SceneData{})) == before + 1, "restore loads newer autosave and marks it unsaved");
        CHECK(countFile(root / "A.json") == before && fs::exists(recovery), "restore alone preserves saved file and recovery");
        CHECK(invoke(app, Save{}) && countFile(root / "A.json") == before + 1 && !fs::exists(recovery), "explicit save commits recovered changes");

        change(app); recovery = autosave(app);
        fs::last_write_time(recovery, fs::last_write_time(root / "A.json") + std::chrono::seconds(2));
        saved = std::make_shared<Scene>("saved"); SceneSerializer::deserialize(*saved, (root / "A.json").string());
        field(app, SceneData{}) = saved; field(app, Dirty{}) = false;
        invoke(app, CheckAutosave{});
        button(app, DrawRecovery{}, "Kaydedilmemiş değişiklikler", "Yok say");
        CHECK(!field(app, Dirty{}) && !fs::exists(recovery) && count(*saved) == before + 1, "ignore removes only recovery and retains saved content");

        fs::create_directories(recovery.parent_path()); FileUtil::writeFileAtomically(recovery, "{ corrupt recovery");
        fs::last_write_time(recovery, fs::last_write_time(root / "A.json") + std::chrono::seconds(2));
        invoke(app, CheckAutosave{});
        button(app, DrawRecovery{}, "Kaydedilmemiş değişiklikler", "Geri yükle");
        CHECK(!field(app, Dirty{}) && field(app, SceneData{}) == saved && fs::exists(recovery), "corrupt recovery cannot replace healthy scene or destroy evidence");
        CHECK(field(app, Status{}) == "Kurtarma kopyası okunamadı", "corrupt recovery reports failure");
    }
    {
        const auto source = root / "code.cpp";
        CHECK(FileUtil::writeFileAtomically(source, "int main() {}"), "diagnostic navigation fixture saved");
        CodeEditorPanel panel;
        panel.openFile(source.string());
        auto& docs = panel.*access(CodeDocs{});
        CHECK(docs.size() == 1, "code document opens for diagnostic navigation");
        if (!docs.empty()) {
            auto& doc = docs.front();
            (panel.*access(DiagnosticJump{}))(doc, 1);
            CHECK(doc.diagnosticCursor == -1, "empty diagnostics do not divide or change the cursor");
            panel.setFileDiagnostics(source.string(), {{30, 1, true, "third"}, {10, 1, true, "first"}, {20, 1, false, "second"}});
            (panel.*access(DiagnosticJump{}))(doc, 1);
            CHECK(doc.jumpLine == 10, "diagnostic navigation starts in source line order");
            (panel.*access(DiagnosticJump{}))(doc, -1);
            CHECK(doc.jumpLine == 30, "diagnostic navigation wraps backwards");
            doc.diagnosticCursor = 2; // line 20, sorted position 1
            (panel.*access(DiagnosticJump{}))(doc, std::numeric_limits<int>::max());
            CHECK(doc.jumpLine == 30, "large positive diagnostic steps never overflow signed arithmetic");
            doc.diagnosticCursor = 2;
            (panel.*access(DiagnosticJump{}))(doc, std::numeric_limits<int>::min());
            CHECK(doc.jumpLine == 30, "large negative diagnostic steps wrap safely");
        }
    }
    ImGui::DestroyContext();
    std::error_code ignored; fs::remove_all(root, ignored);
    return TestHarness::finish("Editor document dialogs");
}
