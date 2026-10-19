#pragma once
#include "Core/Export.h"
#include <string>
#include <unordered_map>
#include <memory>
#include "Core/Types.h"

class Font;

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

    // ── Font ─────────────────────────────────────────────────────────────
    // Key: path + "@" + pixelSize. Aynı font iki boyutta ayrı ayrı cache'lenir.
    static Font* loadFont(const std::string& path, float pixelHeight = 32.f);
    static Font* getFont(const std::string& path, float pixelHeight = 32.f);

    // Texture'ın piksel boyutunu GL'den sorgular (id geçersizse false).
    // Editör, sürükle-bırak ile sahneye atılan sprite'ı GERÇEK boyutunda açar.
    static bool getTextureSize(unsigned int id, int& w, int& h);

    // ── Bilgi ────────────────────────────────────────────────────────────
    static size_t getLoadedTextureCount();
    static size_t getLoadedFontCount();
    static void   printStats();

private:
    static std::string makeFontKey(const std::string& path, float size);

};