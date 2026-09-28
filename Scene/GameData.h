#pragma once
#include <string>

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
// ══════════════════════════════════════════════════════════════════════════════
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
};
