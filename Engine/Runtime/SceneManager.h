#pragma once
#include "Core/Export.h"
#include <memory>
#include <vector>
#include <string>
#include <unordered_map>
#include <functional>
#include "Scene/Scene.h"

// ══════════════════════════════════════════════════════════════════════════════
//  Scene Manager
//
//  SAHNE DOSYALARI (her oyun için önerilen yol) — oyun ve editörün Oynat modu:
//    SceneManager::loadScene("Menu.json");            // her şeyi kapat, bunu aç
//    SceneManager::loadScene("level2.json", 0.4f);    // 0.4 sn kararıp açılarak
//    SceneManager::pushSceneFile("Pause.json");       // üstüne aç (alttaki donar)
//    SceneManager::pop();                             // üstteki kapanır, oyun sürer
//    SceneManager::reloadScene(0.3f);                 // bölümü baştan başlat
//  Script'lerde aynı çağrılar kısa adlarıyla vardır: loadScene, pushScene,
//  popScene, reloadScene. Sahneler arası veri için GameData kullanılır.
//
//  KOD TABANLI SAHNELER (isimle kayıt) de desteklenir:
//    SceneManager::registerScene("Menu",  [](){ return std::make_shared<MenuScene>(); });
//    SceneManager::registerScene("Game",  [](){ return std::make_shared<GameScene>(); });
//    SceneManager::push("Menu");          // Başlangıç sahnesi
//    SceneManager::replace("Game");       // Menüyü kapat, oyuna geç
//    SceneManager::push("PauseMenu");     // Oyunun üstüne pause menü koy
//    SceneManager::pop();                 // Pause'u kapat, oyuna dön
// ══════════════════════════════════════════════════════════════════════════════

using SceneFactory = std::function<std::shared_ptr<Scene>()>;

class SessionScope;

class MYENGINE_API SceneManager {
public:
    // Sahne türü kaydı — ismi ve nasıl oluşturulacağı. Hot reload modülünden
    // yapılan kayıtlar modül kapanırken kendiliğinden silinir (fabrikanın
    // kodu modüldedir); modül yeniden yüklenince yeniden kaydolur.
    static void registerScene(const std::string& name, SceneFactory factory);
    // Modülün kaydettiği sahne fabrikalarını siler (ScriptRegistry çağırır).
    static void unregisterModule(int moduleId);
    static bool hasScene(const std::string& name);

    // ── Sahne stack operasyonları ────────────────────────────────────────
    static void push(const std::string& name);     // Üste yeni sahne ekle
    // Hazır (zaten kurulmuş) bir sahne nesnesini doğrudan yığına it.
    // Editörün Oynat modu, dosyadan kurduğu RuntimeScene'i bununla push eder.
    static void pushScene(std::shared_ptr<Scene> scene);
    static void pop();                             // En üsttekini çıkar
    static void replace(const std::string& name);  // En üstekini değiştir
    // Tüm stack'i temizler. Kuyruktaki bekleyen geçişleri ve süren kararma
    // efektini de iptal eder (editör Durdur'da oyundan hiçbir şey sızmasın).
    static void clear();

    // Oyun oturumu (Runtime/GameSession): yığın, bekleyen geçişler ve kararma
    // boş başlar. Oturum bitince oturumun sahneleri HEMEN (oturum hâlâ
    // etkinken) kapanır — onDestroy'daki istekler reddedilir — ve önceki
    // yığın geri gelir. Kayıtlı sahne fabrikaları süreç düzeyindedir.
    static SessionScope beginSession();

    // Oyun "çık" dedi (script'ten quitGame()). Kararı uygulama verir
    // (Application::onQuitRequested): oyun çalıştırıcısı kapanır, editör
    // yalnız oynatmayı durdurur. İstek kare sonunda bir kez tüketilir.
    static void requestQuit();
    static bool consumeQuitRequest();

    // ── Sahne dosyaları ──────────────────────────────────────────────────
    // Yığındaki her şeyi kapatıp dosyadaki sahneyi açar. fadeSeconds > 0 ise
    // ekran kararır, sahne değişir, ekran açılır (toplam süre). Dosya
    // açılamazsa mevcut sahne olduğu gibi kalır.
    static void loadScene(const std::string& path, float fadeSeconds = 0.f);
    // Asenkron yükleme (C1.3): sahnenin görselleri arka planda çözülür, oyun
    // akmaya devam eder; hepsi yüklenince sahne loadScene gibi açılır. Bu
    // arada loadingProgress() ilerlemeyi verir (yükleme ekranı). Süren bir
    // asenkron yükleme varken gelen ikinci istek yok sayılır.
    static void  loadSceneAsync(const std::string& path, float fadeSeconds = 0.f);
    static float loadingProgress();   // 0..1; yükleme yoksa -1
    static bool  isLoading();
    // Dosyadaki sahneyi mevcut sahnenin ÜSTÜNE açar (duraklatma menüsü,
    // envanter...). Alttaki sahne donar; pop() ile kaldığı yerden sürer.
    static void pushSceneFile(const std::string& path);
    // En üstteki sahneyi kendi dosyasından yeniden açar (bölümü baştan başlat).
    static void reloadScene(float fadeSeconds = 0.f);
    // En üstteki sahnenin dosya yolu; dosyadan açılmadıysa boş.
    static std::string currentScenePath();

    // ── Geçiş efekti ─────────────────────────────────────────────────────
    // Application her kare çağırır (oyun duraklatıldıysa çağrılmaz).
    static void  update(float dt);
    // Ekranı örten geçiş perdesinin opaklığı (0 = yok, 1 = tam siyah).
    static float transitionAlpha();
    static bool  isTransitioning();

    // ── Güncel sahne erişimi ─────────────────────────────────────────────
    static Scene* getCurrent();
    static size_t getStackSize();
    // Ekranda görünen sahneler, alttan üste: en üstteki ve "üst katman"
    // (SceneSettings::overlay) olduğu sürece altındakiler. Yalnız en üstteki
    // güncellenir; alttakiler donuk çizilir (yarı saydam duraklatma menüsü).
    static std::vector<Scene*> visibleScenes();

    // Application tarafından çağrılır, pending işlemleri uygular
    static void processPending();

private:
    // Sahneler kapanırken (Durdur, sahne değişimi, pop) onların script'leri
    // onDestroy'da yeni geçiş isteyebilir: bu sürede istekler yok sayılır.
    // Yoksa Durdur'dan sonra editörde bir oyun sahnesi açılırdı.
    struct TeardownScope;
    static bool rejectDuringTeardown(const char* what);
    // Yığından çıkan sahneyi koruma altında kapatır; reveal ise ortaya çıkan
    // sahnenin örtüsünü kaldırır.
    static void popAndDestroy(bool reveal = true);
    // Alttaki sahneyi örter (Scene::setCovered) ve yenisini üste koyar.
    static void pushOnTop(std::shared_ptr<Scene> scene);
    static void activateTop();
};
