#pragma once
#include <cstdint>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Localization — çok dilli oyun (Godot TranslationServer karşılığı)
//
//  Çeviriler CSV tablolarındadır; ilk satır dil kodlarıdır, ilk sütun anahtar:
//
//      anahtar,tr,en,de
//      MENU_START,Başla,Start,Starten
//      GOLD,"{0} altın","{0} gold","{0} Gold"
//
//  Projede translations.csv ya da translations/ klasöründeki .csv dosyaları
//  açılışta kendiliğinden yüklenir. Metin bileşenindeki yazı bir anahtarsa
//  ekranda çevirisi görünür (anahtar değilse yazı olduğu gibi kalır).
//  Script'ten:  tr("MENU_START")  ·  tr("GOLD", { std::to_string(n) })
//               setLanguage("en")  ·  language()
//  Dil "auto" ise sistem dili kullanılır (tablolarda yoksa ilk dil).
// ══════════════════════════════════════════════════════════════════════════════
class SessionScope;

namespace Localization {

// RFC 4180 CSV: tırnaklı alanlar, "" kaçışı, hücre içinde satır sonu, BOM.
std::vector<std::vector<std::string>> parseCsv(const std::string& text);
// Gereken hücreleri tırnaklayarak yazar (çeviri tablosu düzenleyicisi).
std::string writeCsv(const std::vector<std::vector<std::string>>& rows);

// CSV metnini tablolara ekler (aynı anahtar ezilir). Hata varsa false.
bool loadCsvText(const std::string& text, std::string* error = nullptr);
// Dosyadan (oyun paketinden ya da diskten).
bool loadCsv(const std::string& path, std::string* error = nullptr);
// Projenin tabloları: translations.csv ve translations/*.csv. Yüklenen dosya sayısı.
int  loadProject();
void clear();

std::vector<std::string> languages();             // tablolardaki diller (ilk görülme sırası)
// "tr", "en", "pt_BR"... ya da "auto" (sistem dili). Bilinmeyen dil seçilebilir:
// çevirisi olmayan anahtarlar ilk dile düşer.
void setLanguage(const std::string& code);
// Oyun oturumu (Runtime/GameSession): oturum güncel dille başlar; oyun dili
// değiştirirse oturum bitince önceki seçim geri gelir.
SessionScope beginSession();
std::string language();                            // etkin dil ("auto" çözülmüş)
std::string systemLanguage();                      // "tr", "en_US"... (bilinmiyorsa boş)
// İşletim sisteminin tercih ettiği dil. Platform katmanı (pencere açılırken) verir;
// Core SDL'siz kalır. Verilmemişse "auto" ilk dile düşer.
void setSystemLanguage(const std::string& code);

bool has(const std::string& key);
// Çeviri; bu dilde yoksa ana dile ("pt_BR" → "pt"), sonra ilk dile düşer;
// anahtar hiç yoksa metnin kendisi döner. Kopya döner: tablo başka bir
// iş parçacığında yeniden yüklense de sonuç geçerli kalır.
std::string translate(const std::string& key);
// {0}, {1}... yerine args.
std::string format(const std::string& key, const std::vector<std::string>& args);

// Dil ya da tablolar değişince artar (çeviriyi önbelleğe alanlar için).
std::uint64_t revision();

} // namespace Localization
