#include "Runtime/SceneManager.h"
#include "Core/SessionScope.h"
#include "Runtime/RuntimeScene.h"
#include "Assets/AssetManager.h"
#include "Scene/SceneSerializer.h"
#include "Gameplay/ScriptRegistry.h"
#include "Core/Types.h"
#include <algorithm>
#include <exception>

namespace {
enum class ActionType { Push, PushExisting, Pop, Replace, Clear, LoadFile, PushFile };
struct PendingAction {
    // Varsayilan uye baslaticilari: {type, name} seklindeki kisa
    // olusturmalarda scenePtr icin uyari uretilmesini onler.
    ActionType             type      = ActionType::Pop;
    std::string            sceneName;
    std::shared_ptr<Scene> scenePtr;   // PushExisting için
};

// Ad tabanli eylemleri kuyruga alan tek nokta: her cagri yerinde butun
// alanlari tekrar yazmaya (ve unutmaya) gerek kalmaz.
PendingAction makeAction(ActionType type, std::string name) {
    PendingAction a;
    a.type = type;
    a.sceneName = std::move(name);
    return a;
}

// Kararma efekti: Out = ekran kararıyor, In = yeni sahne açılıyor.
struct Transition {
    enum class Phase { None, Out, In } phase = Phase::None;
    float       t = 0.f;
    float       half = 0.f;
    std::string target;
};

struct FactoryEntry {
    SceneFactory factory;
    int          module = 0;   // kaydı yapan script modülü (0 = statik)
};

// Durum yalnız bu dosyada (B9a).
std::unordered_map<std::string, FactoryEntry> s_factories;
std::vector<std::shared_ptr<Scene>>           s_stack;   // alttan üste
std::vector<PendingAction>                    s_pending;
Transition                                    s_transition;
int                                           s_teardownDepth = 0;

std::shared_ptr<Scene> createRegisteredScene(const std::string& name) {
    const auto found=s_factories.find(name);
    if(found==s_factories.end()) {LOG_ERROR("Scene not registered: "<<name);return {};}
    try {
        // A factory may register/replace factories, including itself.
        const auto factory=found->second.factory;
        auto scene=factory?factory():nullptr;
        if(!scene) LOG_ERROR("Scene factory returned null: "<<name);
        return scene;
    } catch(const std::exception& error) {
        LOG_ERROR("Scene factory failed ("<<name<<"): "<<error.what());
    } catch(...) {
        LOG_ERROR("Scene factory failed ("<<name<<"): unknown exception");
    }
    return {};
}

// Süren asenkron yükleme (C1.3).
struct AsyncLoad {
    std::string                    path;
    float                          fade = 0.f;
    std::shared_ptr<AssetPrefetch> prefetch;
};
AsyncLoad s_async;

// Yığın tamamen değişince: yaşayan sahnelerin kullanmadığı dokular bırakılır
// (yolu sahnede geçen ya da tanıtıcısı bir bileşende duran kalır).
void releaseUnusedTextures(const std::vector<std::shared_ptr<Scene>>& stack) {
    if (!AssetManager::unloadOnSceneChange()) return;
    std::unordered_set<std::string> paths;
    std::unordered_set<unsigned int> ids;
    for (const auto& scene : stack) {
        SceneSerializer::collectImages(*scene, paths);
        auto& reg = scene->getRegistry();
        for (auto [e, c] : reg.view<SpriteComponent>().each()) ids.insert(c.textureID);
        for (auto [e, c] : reg.view<Polygon2DComponent>().each()) ids.insert(c.textureID);
        for (auto [e, c] : reg.view<Line2DComponent>().each()) ids.insert(c.textureID);
        for (auto [e, c] : reg.view<TilemapComponent>().each()) ids.insert(c.tilesetTexture);
        for (auto [e, c] : reg.view<ParticleEmitterComponent>().each()) ids.insert(c.textureID);
        for (auto [e, c] : reg.view<GPUParticlesComponent>().each()) ids.insert(c.textureID);
        for (auto [e, c] : reg.view<UIImageComponent>().each()) ids.insert(c.textureID);
        for (auto [e, c] : reg.view<UIPanelComponent>().each()) ids.insert(c.style.textureID);
    }
    AssetManager::unloadUnused(paths, ids);
}
} // namespace

struct SceneManager::TeardownScope {
    TeardownScope() { ++s_teardownDepth; }
    ~TeardownScope() { --s_teardownDepth; }
    TeardownScope(const TeardownScope&) = delete;
    TeardownScope& operator=(const TeardownScope&) = delete;
};

bool SceneManager::rejectDuringTeardown(const char* what) {
    if (s_teardownDepth <= 0) return false;
    LOG_WARN("Kapanan sahnenin istediği geçiş yok sayıldı (" << what
             << "): sahne kapanırken onDestroy yeni sahne açamaz.");
    return true;
}

void SceneManager::popAndDestroy(bool reveal) {
    if (s_stack.empty()) return;
    // Sahneyi yığından alıp koruma altında bırakıyoruz: yıkıcısı (script
    // onDestroy'ları) burada, istekler reddedilirken çalışır.
    std::shared_ptr<Scene> leaving = std::move(s_stack.back());
    s_stack.pop_back();
    {
        TeardownScope guard;
        leaving.reset();
    }
    // Ortaya çıkan sahnenin bekleyen sesleri sürer. Bütün yığın kapanırken
    // (reveal=false) sürdürülmez: hemen ardından o sahne de kapanacak.
    if (reveal && !s_stack.empty()) s_stack.back()->setCovered(false);
}

void SceneManager::pushOnTop(std::shared_ptr<Scene> scene) {
    if (!s_stack.empty()) s_stack.back()->setCovered(true);
    s_stack.push_back(std::move(scene));
}

void SceneManager::activateTop() {
    if (s_stack.empty()) return;
    if (auto* runtime = dynamic_cast<RuntimeScene*>(s_stack.back().get())) runtime->activate();
}

void SceneManager::registerScene(const std::string& name, SceneFactory factory) {
    FactoryEntry entry;
    entry.factory = std::move(factory);
    entry.module = ScriptRegistry::currentModule();
    if (entry.module != 0) ScriptRegistry::addModuleUnloadHook(&SceneManager::unregisterModule);
    s_factories[name] = std::move(entry);
    LOG_INFO("Scene registered: " << name);
}

void SceneManager::unregisterModule(int moduleId) {
    for (auto it = s_factories.begin(); it != s_factories.end();) {
        if (it->second.module == moduleId) it = s_factories.erase(it);
        else ++it;
    }
}

bool SceneManager::hasScene(const std::string& name) { return s_factories.count(name) != 0; }

// NOT: Push/pop/replace anında uygulanmaz; frame sonunda processPending()
// tarafından uygulanır. Böylece sahne kendi onUpdate'inden "replace" çağırsa bile
// mevcut güncelleme güvenli şekilde biter.

void SceneManager::push(const std::string& name) {
    if (rejectDuringTeardown("push")) return;
    s_pending.push_back(makeAction(ActionType::Push, name));
}

void SceneManager::pushScene(std::shared_ptr<Scene> scene) {
    if (rejectDuringTeardown("pushScene")) return;
    PendingAction a;
    a.type = ActionType::PushExisting;
    a.scenePtr = std::move(scene);
    s_pending.push_back(std::move(a));
}

void SceneManager::pop() {
    if (rejectDuringTeardown("pop")) return;
    s_pending.push_back(makeAction(ActionType::Pop, {}));
}

void SceneManager::replace(const std::string& name) {
    if (rejectDuringTeardown("replace")) return;
    s_pending.push_back(makeAction(ActionType::Replace, name));
}

static bool s_quitRequested = false;

void SceneManager::requestQuit() { s_quitRequested = true; }

bool SceneManager::consumeQuitRequest() {
    const bool requested = s_quitRequested;
    s_quitRequested = false;
    return requested;
}

void SceneManager::clear() {
    if (rejectDuringTeardown("clear")) return;
    // Temizleme kendinden önce kuyruğa girmiş geçişleri geçersiz kılar:
    // aksi halde Durdur'dan hemen sonra bekleyen bir loadScene yeni bir
    // sahne (ve müziğini) başlatırdı.
    s_pending.clear();
    s_transition = {};
    s_async = {};
    s_pending.push_back(makeAction(ActionType::Clear, {}));
}

SessionScope SceneManager::beginSession() {
    struct Saved {
        std::vector<std::shared_ptr<Scene>> stack;
        std::vector<PendingAction>         pending;
        Transition                         transition;
        bool                               quitRequested;
    };
    auto saved = std::make_shared<Saved>(Saved{ std::move(s_stack), std::move(s_pending),
                                                std::move(s_transition), s_quitRequested });
    s_stack = {};
    s_pending.clear();
    s_transition = {};
    s_quitRequested = false;
    s_async = {};   // oturumlar arasında asenkron yükleme taşınmaz
    return SessionScope([saved] {
        s_async = {};
        // Oturumun sahneleri şimdi kapanır; bekleyen geçişleri uygulanmaz.
        s_pending.clear();
        s_transition = {};
        while (!s_stack.empty()) popAndDestroy(/*reveal=*/false);
        s_pending.clear();   // onDestroy'da kuyruğa girmiş olabilecekler
        s_stack = std::move(saved->stack);
        s_pending = std::move(saved->pending);
        s_transition = std::move(saved->transition);
        s_quitRequested = saved->quitRequested;
    });
}

void SceneManager::loadScene(const std::string& path, float fadeSeconds) {
    if (rejectDuringTeardown("loadScene")) return;
    if (path.empty()) {
        LOG_WARN("SceneManager::loadScene: boş yol");
        return;
    }
    if (fadeSeconds <= 0.f) {
        s_pending.push_back(makeAction(ActionType::LoadFile, path));
        return;
    }
    // Süren bir geçiş varken gelen ikinci istek yok sayılır: aynı karede
    // hem "kazandın" hem "öldün" tetiklenirse sahne iki kez değişmesin.
    if (s_transition.phase != Transition::Phase::None) return;
    s_transition.phase  = Transition::Phase::Out;
    s_transition.t      = 0.f;
    s_transition.half   = fadeSeconds * 0.5f;
    s_transition.target = path;
}

void SceneManager::pushSceneFile(const std::string& path) {
    if (rejectDuringTeardown("pushSceneFile")) return;
    s_pending.push_back(makeAction(ActionType::PushFile, path));
}

void SceneManager::reloadScene(float fadeSeconds) {
    const std::string path = currentScenePath();
    if (path.empty()) {
        LOG_WARN("SceneManager::reloadScene: açık sahne bir dosyadan gelmiyor");
        return;
    }
    loadScene(path, fadeSeconds);
}

std::string SceneManager::currentScenePath() {
    if (s_stack.empty()) return {};
    if (auto* runtime = dynamic_cast<RuntimeScene*>(s_stack.back().get()))
        return runtime->sourcePath();
    return {};
}

void SceneManager::loadSceneAsync(const std::string& path, float fadeSeconds) {
    if (rejectDuringTeardown("loadSceneAsync")) return;
    if (path.empty()) {
        LOG_WARN("SceneManager::loadSceneAsync: boş yol");
        return;
    }
    if (s_async.prefetch) {
        LOG_WARN("Asenkron yükleme sürüyor; yeni istek yok sayıldı: " << path);
        return;
    }
    s_async = { path, fadeSeconds, std::make_shared<AssetPrefetch>(SceneSerializer::referencedImages(path)) };
    LOG_INFO("Asenkron yükleme başladı: " << path);
}

float SceneManager::loadingProgress() { return s_async.prefetch ? s_async.prefetch->progress() : -1.f; }
bool SceneManager::isLoading() { return s_async.prefetch != nullptr; }

void SceneManager::update(float dt) {
    // Asenkron yükleme: çözülen görseller GPU'ya; hepsi hazırsa sahne açılır.
    if (s_async.prefetch) {
        s_async.prefetch->update();
        if (s_async.prefetch->done()) {
            const AsyncLoad finished = std::move(s_async);
            s_async = {};
            loadScene(finished.path, finished.fade);
        }
    }
    Transition& tr = s_transition;
    if (tr.phase == Transition::Phase::None) return;
    tr.t += dt;
    if (tr.t < tr.half) return;
    if (tr.phase == Transition::Phase::Out) {
        // Ekran tam karardı: sahneyi değiştir, açılma aşamasına geç.
        s_pending.push_back(makeAction(ActionType::LoadFile, tr.target));
        tr.phase = Transition::Phase::In;
        tr.t = 0.f;
    } else {
        tr = {};
    }
}

float SceneManager::transitionAlpha() {
    const Transition& tr = s_transition;
    if (tr.phase == Transition::Phase::None || tr.half <= 0.f) return 0.f;
    const float k = std::clamp(tr.t / tr.half, 0.f, 1.f);
    return tr.phase == Transition::Phase::Out ? k : 1.f - k;
}

bool SceneManager::isTransitioning() {
    return s_transition.phase != Transition::Phase::None;
}

Scene* SceneManager::getCurrent() {
    if (s_stack.empty()) return nullptr;
    return s_stack.back().get();
}

size_t SceneManager::getStackSize() {
    return s_stack.size();
}

std::vector<Scene*> SceneManager::visibleScenes() {
    std::size_t first = s_stack.size();
    while (first > 0) {
        --first;
        if (!s_stack[first]->settings().overlay) break;
    }
    std::vector<Scene*> out;
    for (std::size_t i = first; i < s_stack.size(); ++i) out.push_back(s_stack[i].get());
    return out;
}

void SceneManager::processPending() {
    // Kuyruk önce alınır: kapanan sahnenin script'i (onDestroy) ya da açılan
    // sahne yeni bir geçiş isteyebilir; üzerinde dönülen vektöre eklemek
    // yineleyiciyi geçersiz kılardı. Yeni istekler sonraki karede uygulanır.
    std::vector<PendingAction> actions;
    actions.swap(s_pending);
    for (const auto& action : actions) {
        switch (action.type) {

        case ActionType::Push: {
            auto scene=createRegisteredScene(action.sceneName);
            if(!scene) break;
            pushOnTop(std::move(scene));
            activateTop();
            LOG_INFO("Scene pushed: " << action.sceneName
                     << " (stack size: " << s_stack.size() << ")");
            break;
        }

        case ActionType::PushExisting: {
            if (action.scenePtr) {
                pushOnTop(action.scenePtr);
                activateTop();
                LOG_INFO("Scene pushed (existing) (stack size: " << s_stack.size() << ")");
            }
            break;
        }

        case ActionType::Pop: {
            if (s_stack.empty()) {
                LOG_WARN("SceneManager::pop() on empty stack");
                break;
            }
            popAndDestroy();
            LOG_INFO("Scene popped (stack size: " << s_stack.size() << ")");
            break;
        }

        case ActionType::Replace: {
            auto scene=createRegisteredScene(action.sceneName);
            if(!scene) break;
            popAndDestroy(/*reveal=*/false);   // alttaki örtülü kalır
            pushOnTop(std::move(scene));
            activateTop();
            LOG_INFO("Scene replaced with: " << action.sceneName);
            break;
        }

        case ActionType::Clear: {
            while (!s_stack.empty()) popAndDestroy(/*reveal=*/false);
            LOG_INFO("Scene stack cleared");
            break;
        }

        case ActionType::LoadFile: {
            // Yeni sahne ÖNCE kurulur: dosya bozuksa eski sahne yerinde kalır.
            // Yan etkileri (müzik) eski sahneler kapandıktan sonra başlar.
            auto scene = std::make_shared<RuntimeScene>(action.sceneName);
            if (!scene->isLoaded()) break;
            while (!s_stack.empty()) popAndDestroy(/*reveal=*/false);
            s_stack.push_back(std::move(scene));
            activateTop();
            releaseUnusedTextures(s_stack);
            LOG_INFO("Sahne açıldı: " << action.sceneName);
            break;
        }

        case ActionType::PushFile: {
            auto scene = std::make_shared<RuntimeScene>(action.sceneName,
                                                        /*applyMusic=*/false);
            if (!scene->isLoaded()) break;
            pushOnTop(std::move(scene));
            activateTop();
            LOG_INFO("Sahne üstüne açıldı: " << action.sceneName
                     << " (stack size: " << s_stack.size() << ")");
            break;
        }
        }
    }
}
