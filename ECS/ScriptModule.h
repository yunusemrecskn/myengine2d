#pragma once
#include <filesystem>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  ScriptModule — yeniden yüklenebilir oyun script'leri (C++ hot reload)
//
//  Geliştirme derlemelerinde (MYENGINE_HOT_RELOAD) Scripts/ klasörü motorun
//  içine değil, çalıştırılabilir dosyanın yanındaki ayrı bir modüle derlenir.
//  Motor açılışta modülü yükler; modülün statik kayıt nesneleri
//  (MYENGINE_REGISTER_SCRIPT) script'leri ScriptRegistry'ye bu sırada ekler.
//
//  Editör bir script değişince yalnız modülü yeniden derler ve:
//    1) bütün sahnelerde ScriptRegistry::releaseBindings (örnekler + fabrika
//       kopyaları bırakılır; script adları kalır),
//    2) unload (kayıtlar silinir, modül kapanır),
//    3) load (yeni kod; sahneler script'leri adıyla kendiliğinden bağlar).
//
//  Modül her yüklemede benzersiz bir geçici kopyadan açılır: derleme asıl
//  dosyanın üstüne yazabilir ve işletim sistemi eski kopyayı önbellekten
//  vermez. Hot reload kapalı derlemelerde (Release, Windows) script'ler
//  çalıştırılabilir dosyanın içindedir ve bu fonksiyonlar etkisizdir.
// ══════════════════════════════════════════════════════════════════════════════
namespace ScriptModule {

// Bu derlemede script'ler ayrı bir modül mü?
bool enabled();
// Modül dosyası (çalıştırılabilir dosyanın yanında).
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
