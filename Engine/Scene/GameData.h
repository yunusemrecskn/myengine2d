#pragma once
#include <filesystem>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  GameData — Sahneler arasında taşınan oyun verisi
//
//  Sahne değişince sahnedeki her şey yok olur; skor, can, açılmış bölüm gibi
//  değerler burada yaşar. Anahtar-değer deposudur, oyuna özgü hiçbir şey
//  bilmez:
//
//      GameData::addInt("coins", 1);                 // bölümde
//      int coins = GameData::getInt("coins");        // sonuç ekranında
//      GameData::setBool("won", true);
//
//  Editörün Oynat modu her başlangıçta depoyu temizler (taze oyun). Dışa
//  aktarılan oyunda uygulama kapanana kadar yaşar.
//
//  KAYIT / YÜKLEME — depo diske yazılır ve geri okunur (oyun kaydı, ayarlar):
//
//      GameData::save();                 // "kayit" yuvasına
//      GameData::save("yuva2");          // birden çok kayıt yuvası
//      if (GameData::saveExists()) GameData::load();   // "Devam et"
//
//  Kayıtlar dışa aktarılan oyunda oyuncunun kullanıcı klasörüne (macOS:
//  ~/Library/Application Support/MyEngine/<Oyun>/saves, Windows:
//  %APPDATA%\MyEngine\<Oyun>\saves), editörde oynarken projenin
//  .myengine/saves klasörüne yazılır. Yazma tek adımdır: kapanma ya da
//  elektrik kesintisi yarım kayıt bırakmaz.
// ══════════════════════════════════════════════════════════════════════════════
class SessionScope;

class GameData {
public:
    static void        setInt(const std::string& key, int value);
    static int         getInt(const std::string& key, int fallback = 0);
    // Tamsayıya delta ekler ve YENİ değeri döndürür (yoksa 0'dan başlar).
    static int         addInt(const std::string& key, int delta);

    static void        setFloat(const std::string& key, float value);
    static float       getFloat(const std::string& key, float fallback = 0.f);

    static void        setBool(const std::string& key, bool value);
    static bool        getBool(const std::string& key, bool fallback = false);

    static void        setString(const std::string& key, const std::string& value);
    static std::string getString(const std::string& key, const std::string& fallback = {});

    static bool        has(const std::string& key);
    static void        erase(const std::string& key);
    static void        clear();
    // Depodaki bütün anahtarlar (sıralı).
    static std::vector<std::string> keys();

    // ── Kayıt / yükleme ─────────────────────────────────────────────────
    // Yuva adı dosya adıdır: harf, rakam, '-' ve '_' dışındakiler '_' olur.
    static bool save(const std::string& slot = "kayit");
    // Depoyu kayıttakiyle DEĞİŞTİRİR (önceki değerler silinir). Kayıt yoksa
    // ya da bozuksa false döner ve depo değişmez.
    static bool load(const std::string& slot = "kayit");
    static bool saveExists(const std::string& slot = "kayit");
    static bool deleteSave(const std::string& slot = "kayit");
    static std::vector<std::string> saveSlots();      // var olan yuvalar (sıralı)
    // Kaydın yazıldığı an (Unix saniyesi; yoksa 0): "Devam et — 2 saat önce".
    static long long saveTime(const std::string& slot = "kayit");

    // Kayıt klasörü (motor ayarlar: oyunda kullanıcı klasörü, editörde proje).
    static void setSaveDirectory(const std::filesystem::path& dir);
    static const std::filesystem::path& saveDirectory();

    // Oyun oturumu (Runtime/GameSession): depo boş başlar, kayıtlar verilen
    // klasöre yazılır (boşsa klasör değişmez). Oturum bitince önceki depo ve
    // klasör geri gelir: oyunun değerleri editöre ve sonraki Oynat'a taşınmaz.
    static SessionScope beginSession(const std::filesystem::path& saveDirectory = {});
};
