#pragma once
#include "Core/Export.h"
#include <string>
#include <unordered_map>
#include <memory>
#include "Core/Types.h"
#include <unordered_set>
#include <vector>

class Font;

// Arka planda ön yükleme (C1.3): dokular bir iş parçacığında çözülür, update()
// ana iş parçacığında GPU'ya yükler. Nesne bırakılınca iş parçacığı durur.
class MYENGINE_API AssetPrefetch {
public:
    explicit AssetPrefetch(std::vector<std::string> paths);
    ~AssetPrefetch();
    AssetPrefetch(const AssetPrefetch&) = delete;
    AssetPrefetch& operator=(const AssetPrefetch&) = delete;
    // Ana iş parçacığı: çözülenlerden en çok maxUploads tanesini yükler.
    void  update(int maxUploads = 8);
    float progress() const;   // 0..1 (yüklenen ya da açılamayan / toplam)
    bool  done() const;
private:
    struct State;
    std::unique_ptr<State> m_state;
};

// ══════════════════════════════════════════════════════════════════════════════
//  Asset Manager
//  Tüm texture/font/ses dosyaları buradan yüklenir ve cache'lenir.
//  Aynı dosya ikinci kez istenirse zaten yüklü olanı döndürür.
// ══════════════════════════════════════════════════════════════════════════════
class MYENGINE_API AssetManager {
public:
    static void init();
    static void shutdown();

    // ── Texture ──────────────────────────────────────────────────────────
    static unsigned int loadTexture(const std::string& path);
    static unsigned int getTexture(const std::string& path);
    static bool         hasTexture(const std::string& path);
    static void         unloadTexture(const std::string& path);
    // Diskte değişen doku dosyalarını (değişiklik zamanı) yeniden okur;
    // tanıtıcılar aynı kalır, sahnedeki sprite'lar yeni resmi çizer. Paketli
    // oyunda bir şey yapmaz. Dönen değer: yenilenen doku sayısı.
    static int          reloadChanged();
    // İçe aktarma ayarı (Assets/AssetMeta) değişince yüklü dokuyu yeniden kurar
    // (tanıtıcı aynı kalır). Doku yüklü değilse false.
    static bool         reimport(const std::string& path);
    // Kullanılmayan dokuları bırakır: yolu keepPaths'te ya da tanıtıcısı
    // keepIds'te olanlar kalır. Dönen değer: bırakılan doku sayısı.
    static int          unloadUnused(const std::unordered_set<std::string>& keepPaths,
                                     const std::unordered_set<unsigned int>& keepIds);
    // Sahne yığını tamamen değişince kullanılmayan dokular bırakılsın mı (oyunda
    // açık; editör oynarken kapatır: düzenleme sahnesinin dokuları korunur).
    static void         setUnloadOnSceneChange(bool on);
    static bool         unloadOnSceneChange();

    // ── Sanal dokular (C1.10d) ───────────────────────────────────────────
    // "şema:ad" biçimli yol (ör. "viewport:Mini Harita") dosya değildir: bir
    // sistemin çizdiği dokuya verilen addır. loadTexture/getTexture onu kayıttan
    // çözer; kayıtlı değilse sessizce 0 döner. Sahibi dokuyu kendisi siler.
    static bool         isVirtualPath(const std::string& path);
    static void         setVirtualTexture(const std::string& path, unsigned int id);   // 0 → kaldır
    // Kayıt hâlâ bu tanıtıcıyı gösteriyorsa kaldırır (başka sahibi yazdıysa dokunmaz).
    static void         removeVirtualTexture(const std::string& path, unsigned int id);
    static size_t       virtualTextureCount();

    // ── Sprite atlası (C3.4b) ────────────────────────────────────────────
    // Dışa aktarılan oyunda küçük sprite görselleri atlas sayfalarına paketlenir
    // (atlas/atlas.json). Atlas yüklüyken loadTexture o yollara atlasın bölgesini
    // gösteren bir doku görünümü döner; sahne dosyaları değişmez.
    static bool loadAtlas(const std::string& manifestPath);
    static bool inAtlas(const std::string& path);
    static void clearAtlas();

    // ── Font ─────────────────────────────────────────────────────────────
    // Key: path + "@" + pixelSize. Aynı font iki boyutta ayrı ayrı cache'lenir.
    static Font* loadFont(const std::string& path, float pixelHeight = 32.f);
    static Font* getFont(const std::string& path, float pixelHeight = 32.f);

    // Texture'ın piksel boyutunu GL'den sorgular (id geçersizse false).
    // Editör, sürükle-bırak ile sahneye atılan sprite'ı GERÇEK boyutunda açar.
    static bool getTextureSize(unsigned int id, int& w, int& h);

    // ── Bilgi ────────────────────────────────────────────────────────────
    static size_t getLoadedTextureCount();
    // Yüklü dokular (yol, piksel boyutu), büyükten küçüğe (profiler, C2.9).
    struct TextureInfo {
        std::string path;
        int         width = 0;
        int         height = 0;
    };
    static std::vector<TextureInfo> textureList(std::size_t limit = 0);
    static size_t getLoadedFontCount();
    static void   printStats();

private:
    static std::string makeFontKey(const std::string& path, float size);

};