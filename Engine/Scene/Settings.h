#pragma once
#include <filesystem>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Settings — oyuncunun ayarları, oyun kaydından ayrı (C0-9)
//
//  Ses düzeyi, dil, tam ekran, titreşim gibi tercihler burada tutulur ve
//  kendiliğinden kalıcıdır: değiştirmek yeter, oyun bir sonraki açılışta
//  aynı değerlerle başlar. GameData::load (kayıt yükleme) bunlara dokunmaz.
//
//      Settings::setFloat("muzik", 0.6f);
//      AudioEngine::setMusicVolume(Settings::getFloat("muzik", 0.8f));
//
//  Dosya kayıt klasöründeki player.settings.json'dır (GameData::saveDirectory:
//  oyunda kullanıcı klasörü, editörde projenin .myengine/saves klasörü).
//  Değişiklikler kare sonunda toplu yazılır (kaydırıcı sürüklenirken her kare
//  diske gitmez); kapanışta da yazılır.
// ══════════════════════════════════════════════════════════════════════════════
class Settings {
public:
    static void        setInt(const std::string& key, int value);
    static int         getInt(const std::string& key, int fallback = 0);
    static void        setFloat(const std::string& key, float value);
    static float       getFloat(const std::string& key, float fallback = 0.f);
    static void        setBool(const std::string& key, bool value);
    static bool        getBool(const std::string& key, bool fallback = false);
    static void        setString(const std::string& key, const std::string& value);
    static std::string getString(const std::string& key, const std::string& fallback = {});

    static bool has(const std::string& key);
    static void erase(const std::string& key);
    static std::vector<std::string> keys();

    // Bekleyen değişiklikleri hemen yazar (uygulama her kare sonunda çağırır).
    static void flush();
    // Ayar dosyası (kayıt klasörü ayarlı değilse boş: değerler yalnız bellekte).
    static std::filesystem::path file();
};
