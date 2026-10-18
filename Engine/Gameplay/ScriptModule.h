#pragma once
#include <filesystem>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  ScriptModule — yeniden yüklenebilir oyun script'leri (C++ hot reload)
//
//  "Script host" derlemelerinde (MYENGINE_SCRIPT_HOST; şimdilik macOS) motor
//  çalıştırılabilir dosyanın içindedir ve sembollerini dışa açar. Projenin
//  Scripts/ klasörü ayrı bir modüle derlenir (Editor/ScriptBuilder); motor
//  modülü yükler, modülün statik kayıt nesneleri (MYENGINE_REGISTER_SCRIPT)
//  script'leri ScriptRegistry'ye bu sırada ekler.
//
//  Editör bir script değişince modülü yeniden derler ve:
//    1) bütün sahnelerde ScriptRegistry::releaseBindings (örnekler + fabrika
//       kopyaları bırakılır; script adları kalır),
//    2) unload (kayıtlar silinir, modül kapanır),
//    3) load (yeni kod; sahneler script'leri adıyla kendiliğinden bağlar).
//
//  Modül her yüklemede benzersiz bir geçici kopyadan açılır: derleme asıl
//  dosyanın üstüne yazabilir ve işletim sistemi eski kopyayı önbellekten
//  vermez. Host olmayan derlemelerde (Windows, Linux) script'ler
//  çalıştırılabilir dosyanın içindedir ve bu fonksiyonlar etkisizdir.
// ══════════════════════════════════════════════════════════════════════════════
namespace ScriptModule {

// Bu derlemede script'ler ayrı bir modül mü?
bool enabled();
// Yüklenecek modül dosyası (editör: projenin derleme klasörü; dışa aktarılan
// oyun: uygulamanın içi). Boşsa load başarısız olur.
void setModulePath(const std::filesystem::path& path);
// Modül dosyasının platforma göre adı (GameScripts.dylib / .dll / .so).
const char* defaultFileName();
std::filesystem::path modulePath();

// Modülü yükler. Başarısızsa error doldurulur (kayıtlı script olmaz).
bool load(std::string& error);
// Modülün kayıtlarını siler ve modülü kapatır. Çağırmadan ÖNCE bütün
// canlı sahnelerde ScriptRegistry::releaseBindings çağrılmalıdır.
void unload();
bool loaded();
// Kaçıncı yükleme (her başarılı load'da artar).
int generation();

} // namespace ScriptModule
