#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  VirtualFS — oyun varlıklarını paketten (game.pak) ya da diskten okur
//
//  Dışa aktarılan oyunun bütün varlıkları (sahneler, görseller, sesler,
//  fontlar, shader'lar) tek bir pakettedir: macOS'ta Oyun.app içinde
//  game.pak, Windows'ta .exe'nin sonuna eklenmiş paket. Motorun varlık
//  okuyan yerleri (sahne, doku, font, ses, shader, girdi haritası) buradan
//  okur. Paket bağlı değilse ya da dosya pakette yoksa disk kullanılır
//  (editör ve geliştirme bu yoldan çalışır).
//
//  Yollar pakette proje köküne göreli, "/" ayraçlı tutulur ("img/hero.png").
//  "./img\\hero.png" gibi yazımlar aynı girdiye çözülür.
//
//  Paket biçimi (küçük endian):
//      "MEPAK001"                         8 bayt
//      veri blokları                      (girdiler art arda)
//      dizin: sayı(u32) + her girdi için
//             yol uzunluğu(u16) yol(bayt) konum(u64) boyut(u64)
//      dizin konumu(u64) "MEPAKEND"       16 bayt, dosyanın SONUNDA
//  Konumlar paketin başına göredir; paket başka bir dosyanın (ör. .exe)
//  sonuna eklenebilir — sondaki dizin konumu ile başlangıç bulunur.
// ══════════════════════════════════════════════════════════════════════════════
#include <vector>

namespace VirtualFS {

// Paketi bağlar (dosyanın kendisi ya da sonuna paket eklenmiş bir dosya).
bool mount(const std::filesystem::path& file, std::string& error);
void unmount();
bool mounted();
// Bağlı paketteki girdi sayısı.
std::size_t entryCount();

// Paket önce, yoksa disk. Okunamazsa false.
bool readFile(const std::string& path, std::string& out);
bool exists(const std::string& path);
// Yalnız pakette mi? (Diske düşmeden.)
bool inPack(const std::string& path);
// Klasördeki dosyalar (göreli yollar, sıralı; alt klasörler dahil): paketteki
// girdiler ve diskteki dosyalar birlikte. extension boş değilse ona göre süzer.
std::vector<std::string> list(const std::string& directory, const std::string& extension = {});

// "./a\\b/../c.png" → "a/c.png" (göreli yollar için; mutlak yol olduğu gibi).
std::string normalize(const std::string& path);

} // namespace VirtualFS

namespace PakWriter {

struct Entry {
    std::string           name;     // paketteki yol ("img/hero.png")
    std::filesystem::path source;   // diskteki dosya (boşsa data kullanılır)
    std::string           data;
};

// Paketi yazar. append=true: hedef dosya silinmez, paket sonuna eklenir
// (Windows'ta tek dosya .exe). Başarısızsa false + error.
bool write(const std::filesystem::path& target, const std::vector<Entry>& entries,
           std::string& error, bool append = false, std::uint64_t* bytesWritten = nullptr);

} // namespace PakWriter
