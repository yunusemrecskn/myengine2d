#pragma once
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  AssetRefactor — varlık yeniden adlandırma / taşıma / silme çekirdeği
//  (C2.5; ImGui'siz, test edilir)
//
//  Projede varlıklar köke göreli, '/' ayraçlı ve tırnaklı yazılır: sahnelerde
//  "art/oyuncu.png", script'lerde spawn("prefabs/kivilcim.prefab.json"),
//  project.json'da "startScene". Taşımada bu tırnaklı yollar bütün metin
//  dosyalarında (sahne, prefab, script, shader, çeviri...) yeni yola yazılır;
//  klasör taşınınca altındaki her yol ("art/...") da. Yan dosyalar dosyayla
//  gider: oyuncu.png.meta (UUID, içe aktarma ayarı) ve karo görselinin
//  oyuncu.tileset.json'u.
// ══════════════════════════════════════════════════════════════════════════════
namespace AssetRefactor {

struct Move {
    std::string from, to;     // köke göreli, '/' ayraçlı
    bool directory = false;
};

// Metindeki tırnaklı başvuruları yeni yola yazar; değişen başvuru sayısı.
int rewrite(std::string& text, const Move& move);
// path taşınan yolun kendisi ya da (klasörse) altındaysa yeni yeri; değilse boş.
std::string remap(const std::string& path, const Move& move);
// Dosyanın yanında var olan yan dosyaları (köke göreli).
std::vector<std::string> sidecars(const std::filesystem::path& root, const std::string& rel);

struct FileRefs {
    std::string path;   // köke göreli
    int count = 0;
};
// Diske dokunmaz: hangi metin dosyalarında kaç başvuru var. Taşınan yolun
// kendisi (ve klasörün içi) de taranır: kendine başvuran sahne gibi.
std::vector<FileRefs> findReferences(const std::filesystem::path& root, const std::string& rel,
                                     bool directory);
int totalReferences(const std::vector<FileRefs>& refs);

struct Result {
    bool ok = false;
    std::string error;                 // ok değilse ne oldu (hiçbir şey taşınmadı)
    std::vector<std::string> warnings; // taşındı ama bir yan dosya / başvuru yazılamadı
    std::vector<std::pair<std::string, std::string>> moved;   // yan dosyalar dahil
    std::vector<std::string> rewritten;                        // güncellenen dosyalar (yeni yerleri)
    int references = 0;
};
// Yolu ve yan dosyalarını taşır; updateReferences ise başvuruları yazar.
// Hedef zaten varsa (yalnız harf büyüklüğü değişen ad hariç), kökün dışındaysa
// ya da klasör kendi içine taşınıyorsa hiçbir şeye dokunmaz.
Result move(const std::filesystem::path& root, const Move& move, bool updateReferences);

} // namespace AssetRefactor
