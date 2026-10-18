#pragma once
#include <string>
#include <unordered_map>
#include <functional>
#include <type_traits>
#include <vector>
#include "Scene/Components/Components.h"
#include "Core/Types.h"

// ══════════════════════════════════════════════════════════════════════════════
//  Script Registry
//  Native script'leri İSİMLE kayıtlı tutar — böylece JSON'dan yüklerken
//  script adını string olarak okuyup aynı sınıfı bağlayabiliriz.
//
//  Script yazarken kayıt işini elle yapmaya gerek YOKTUR. Scripts/ klasörüne
//  bir .cpp koyup dosyanın sonuna kayıt makrosunu yazmak yeterlidir:
//
//    struct PlayerScript : Script { ... };
//    MYENGINE_REGISTER_SCRIPT(PlayerScript, "Player");
//
//  CMake, Scripts/*.cpp dosyalarını otomatik derlemeye alır; makro da türü
//  main() çalışmadan önce kaydeder. Editörün Inspector listesinde ad anında
//  görünür.
//
//  Entity'e script ekleme:
//    ScriptRegistry::bindTo(registry, entity, "Player");
// ══════════════════════════════════════════════════════════════════════════════

class ScriptRegistry {
public:
    using ScriptFactory = std::function<NativeScriptComponent::ScriptBase*()>;
    using ScriptDeleter = std::function<void(NativeScriptComponent::ScriptBase*)>;

    // Yeni script türünü kaydet.
    //
    // announce=false yalnız otomatik kayıt (MYENGINE_REGISTER_SCRIPT) için
    // kullanılır: makro main()'den ÖNCE, statik başlatma sırasında çalışır ve
    // o anda günlük sink'i ile std::cout henüz kurulmuş olmayabilir. Kayıtların
    // dökümü sonradan logRegistered() ile tek seferde yazılır.
    template<typename T>
    static void registerScript(const std::string& name, bool announce = true) {
        static_assert(std::is_base_of<NativeScriptComponent::ScriptBase, T>::value,
            "T must inherit from NativeScriptComponent::ScriptBase");

        FactoryEntry entry;
        entry.instantiate = []() -> NativeScriptComponent::ScriptBase* { return new T(); };
        entry.destroy     = [](NativeScriptComponent::ScriptBase* s) { delete static_cast<T*>(s); };
        entry.module      = currentModule();
        factories()[name] = entry;
        if (announce) LOG_INFO("Script registered: " << name);
    }

    // Entity'nin NativeScriptComponent'ini isimle bind eder. Script henüz
    // kayıtlı değilse bile ad component'te tutulur; böylece sahneyi tekrar
    // kaydetmek eksik script referansını silmez. Kayıtlıysa true döner.
    //
    // Var olan farklı bir instance yeniden bind edilmeden önce onDestroy +
    // doğru deleter ile tam olarak bir kez sonlandırılır.
    static bool bindTo(entt::registry& reg, entt::entity e,
                       const std::string& name);

    // Scene ve EnTT on_destroy callback'i için ortak, idempotent yaşam döngüsü
    // sonlandırıcısı. onDestroy/deleter exception'ları sınırı aşmaz.
    static void destroyInstance(NativeScriptComponent& component) noexcept;

    // Registry'deki tüm kayıtlı script isimlerini alfabetik sırada döndürür.
    // Otomatik kayıt sırası bağlayıcıya göre değişebildiğinden sıralama
    // editör listelerinin kararlı kalması için burada yapılır.
    static std::vector<std::string> getNames();

    static bool has(const std::string& name) {
        return factories().count(name) > 0;
    }

    // Otomatik kaydolan scriptleri tek satırda günlüğe yazar. Günlük altyapısı
    // hazır olduktan sonra (uygulama başlangıcında) bir kez çağrılır.
    static void logRegistered();

    // ── Hot reload: script modülü ───────────────────────────────────────
    // Script'ler yeniden yüklenebilir bir modülde derlendiğinde (Gameplay/ScriptModule)
    // modül açılırken yapılan kayıtlar o modülün kimliğiyle işaretlenir.
    // 0 = çalıştırılabilir dosyanın içindeki (statik) kayıtlar.
    static void beginModule(int moduleId);
    static void endModule();
    static int  currentModule();
    // Modülün kayıtlarını siler. Önce releaseBindings ile bütün sahnelerdeki
    // örnekler ve fabrika kopyaları bırakılmış olmalıdır (kodları modüldedir).
    static void unregisterModule(int moduleId);
    // unregisterModule'un, modülün kodu kapanmadan ÖNCE haber verdiği
    // dinleyiciler: modülden gelen başka kayıtlar (SceneManager'ın sahne
    // fabrikaları) da bırakılır. Aynı fonksiyon iki kez eklenmez.
    using ModuleUnloadHook = void (*)(int moduleId);
    static void addModuleUnloadHook(ModuleUnloadHook hook);
    // Registry'deki script örneklerini yok eder ve bileşenlerdeki fabrika
    // kopyalarını bırakır; script ADI korunur. Modül yeniden yüklenince
    // Scene::onUpdate script'i adıyla kendiliğinden yeniden bağlar.
    // Dönen değer: bırakılan bileşen sayısı.
    static int releaseBindings(entt::registry& reg);

    // ── Çalışan script koruması ─────────────────────────────────────────
    // Bir script'in geri çağrısı (onCreate, onUpdate, olay dinleyicisi,
    // zamanlayıcı) sürerken kendi nesnesi silinirse onDestroy hemen çağrılır,
    // ama nesne belleği geri çağrı bitene dek tutulur: silmenin ardından gelen
    // satırlar silinmiş belleğe dokunmaz. En dıştaki kapsam kapanınca silinir.
    class RunningScope {
    public:
        explicit RunningScope(NativeScriptComponent::ScriptBase* script);
        ~RunningScope();
        RunningScope(const RunningScope&) = delete;
        RunningScope& operator=(const RunningScope&) = delete;
    };
    // Ertelenmiş silmeleri hemen yapar (modül kapanmadan önce).
    static void flushDeferred();

    // ── Script ayarları (Gameplay/ScriptProperties.h) ────────────────────────
    // Script'in bildirdiği ayarlar ve varsayılanları. Script kayıtlı değilse
    // ya da ayar bildirmiyorsa boş. Sonuç modül yeniden yüklenene dek saklanır.
    static const std::vector<ScriptProperties::Info>& describe(const std::string& name);
    // Bileşendeki kayıtlı değerleri çalışan örneğin değişkenlerine yazar.
    static void applyProperties(NativeScriptComponent& component);
    // Çalışan örneğin o anki değerleri (örnek yoksa boş).
    static std::vector<ScriptProperties::Info> readProperties(const NativeScriptComponent& component);

private:
    struct FactoryEntry {
        ScriptFactory instantiate;
        ScriptDeleter destroy;
        int           module = 0;   // kaydı yapan modül (0 = statik)
    };

    // Fonksiyon içi static: statik başlatma sırası sorununa karşı güvenlidir.
    // Otomatik kaydolan scriptler main()'den önce çalıştığı için harita
    // "ilk kullanımda" kurulmak zorundadır.
    static std::unordered_map<std::string, FactoryEntry>& factories();
};

// ── Otomatik kayıt ───────────────────────────────────────────────────────────
// Global bir nesnenin constructor'ı türü main()'den önce kaydeder.
template<typename T>
struct ScriptAutoRegister {
    explicit ScriptAutoRegister(const char* name) {
        ScriptRegistry::registerScript<T>(name, /*announce=*/false);
    }
};

#define MYENGINE_SCRIPT_CONCAT_IMPL(a, b) a##b
#define MYENGINE_SCRIPT_CONCAT(a, b) MYENGINE_SCRIPT_CONCAT_IMPL(a, b)

// Script dosyasının sonuna yazılır:  MYENGINE_REGISTER_SCRIPT(PlayerScript, "Player");
#define MYENGINE_REGISTER_SCRIPT(Type, Name)                                   \
    static const ScriptAutoRegister<Type>                                      \
        MYENGINE_SCRIPT_CONCAT(myengine_script_autoregister_, __LINE__){Name}
