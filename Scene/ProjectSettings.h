#pragma once
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  ProjectSettings — Oyun projesinin ayarları (proje kökündeki project.json)
//
//  Şimdilik tek alan: oyun açıldığında yüklenecek BAŞLANGIÇ SAHNESİ. Dışa
//  aktarılan oyun ve editörsüz çalıştırma bu sahneyle başlar; editörde
//  sahne listesinde ★ ile işaretlenir.
//
//      { "startScene": "Menu.json" }
//
//  Yollar proje köküne göredir.
// ══════════════════════════════════════════════════════════════════════════════
namespace ProjectSettings {

// Başlangıç sahnesi (proje köküne göre). Dosya ya da alan yoksa boş.
std::string startScene(const std::string& projectRoot = ".");

// Başlangıç sahnesini kaydeder. scenePath mutlak ya da köke göreli olabilir;
// dosyaya köke göreli yazılır. Başarısızsa false.
bool setStartScene(const std::string& scenePath, const std::string& projectRoot = ".");

// Projedeki sahne dosyaları (köke göreli, alfabetik). Sahne = "entities"
// dizisi olan .json; prefab'lar, ayar dosyaları, gizli ve derleme klasörleri
// atlanır.
std::vector<std::string> findSceneFiles(const std::string& projectRoot = ".");

// Oyun açılırken yüklenecek sahne: project.json'daki başlangıç sahnesi; o
// yoksa projedeki ilk sahne dosyası. Hiç sahne yoksa boş.
std::string resolveStartScene(const std::string& projectRoot = ".");

} // namespace ProjectSettings
