#pragma once
#include <array>
#include <string>
#include <vector>
#include "Audio/AudioMix.h"
#include "Core/ScreenFit.h"

// ══════════════════════════════════════════════════════════════════════════════
//  ProjectSettings — Oyun projesinin ayarları (proje kökündeki project.json)
//
//      {
//        "name": "Uzay Macerası",
//        "formatVersion": 1,            // proje dosyası biçimi (göç için)
//        "engineVersion": "3.14.0",     // projeyi son açan motor
//        "startScene": "Menu.json",     // oyun bu sahneyle başlar
//        "game": {                      // dışa aktarılan oyunun ayarları
//          "title": "Uzay Macerası", "width": 1280, "height": 720,
//          "fullscreen": false, "version": "1.0.0",
//          "bundleId": "com.myengine.uzay-macerasi", "icon": "ikon.png",
//          "stretch": "viewport", "aspect": "keep", "integerScale": true   // yalnız varsayılan dışıysa
//        },
//        "audio": {                     // ses veri yolları (yalnız varsayılandan farklılar)
//          "music": { "volume": 0.8 }, "ambient": { "lowPass": 900, "echoAmount": 0.3 }
//        }
//      }
//
//  Bilinmeyen alanlar korunur: yeni bir motor sürümünün eklediği ayarlar eski
//  sürümde açılıp kaydedilince kaybolmaz. Yollar proje köküne göredir.
// ══════════════════════════════════════════════════════════════════════════════

// Dışa aktarılan oyunun kimliği ve penceresi.
struct GameSettings {
    std::string title;                 // pencere başlığı (boşsa proje adı)
    int         width  = 1280;
    int         height = 720;
    bool        fullscreen = false;
    std::string version  = "1.0.0";    // oyunun sürümü (macOS Info.plist)
    std::string bundleId;              // com.myengine.<ad> (boşsa addan türetilir)
    std::string icon;                  // proje içi PNG (boşsa motorun ikonu)
    std::string language = "auto";     // çeviri dili: "auto" (sistem dili), "tr", "en"...
    // Çizim arka ucu: "auto" (platformun en iyisi), "metal", "opengl", "vulkan".
    // Oyunun çalıştığı makinede yoksa ya da açılamazsa diğerleri denenir.
    std::string renderer = "auto";
    // Ekran ölçekleme (C1.6; Core/ScreenFit.h). width × height taban çözünürlüktür.
    StretchMode   stretch = StretchMode::Disabled;
    StretchAspect aspect = StretchAspect::Keep;
    bool          integerScale = false;
    bool          pixelSnap = false;
    // Açılış penceresi; 0 = taban çözünürlük (küçük pixel-art tabanı büyük pencerede açmak için).
    int           windowWidth = 0;
    int           windowHeight = 0;

    ScreenScaling screenScaling() const {
        ScreenScaling s;
        s.mode = stretch;
        s.aspect = aspect;
        s.integerScale = integerScale;
        s.pixelSnap = pixelSnap;
        s.baseWidth = width;
        s.baseHeight = height;
        return s;
    }
    int openWidth() const { return windowWidth > 0 ? windowWidth : width; }
    int openHeight() const { return windowHeight > 0 ? windowHeight : height; }
};

// Taban çözünürlüğün ve açılış penceresinin sınırları (pixel-art tabanları küçük olabilir).
inline constexpr int kMinGameSize = 64;
inline constexpr int kMaxGameSize = 16384;

// Çarpışma katmanlarının adları (Inspector'daki onay kutuları). Fizik yalnız
// bitleri kullanır; adlar editör içindir. Boş ad "Katman N" gösterilir.
inline constexpr int kCollisionLayerCount = 16;
struct PhysicsLayerSettings {
    // Script API'sinin hız birimi: "pixels" (px/sn, yeni projeler) ya da
    // "meters" (m/sn; bu ayardan önce oluşturulmuş projeler — davranış korunur).
    std::string scriptUnits = "pixels";
    // Fizik interpolasyonu (C1.2): dinamik gövdeler çizimde son iki fizik
    // pozu arasında oranlanır (yüksek tazelemeli ekranda akıcı hareket).
    bool interpolation = true;
    std::array<std::string, kCollisionLayerCount> names{
        "Genel", "Oyuncu", "Düşman", "Toplanabilir", "Zemin", "Mermi", "Tetik" };
    std::string displayName(int index) const {
        if (index < 0 || index >= kCollisionLayerCount) return {};
        return names[static_cast<std::size_t>(index)].empty()
                   ? "Katman " + std::to_string(index + 1)
                   : names[static_cast<std::size_t>(index)];
    }
};

struct ProjectInfo {
    std::string  name;
    int          formatVersion = 0;    // 0 = alan yok (sürümsüz eski proje)
    std::string  engineVersion;
    std::string  startScene;
    GameSettings game;
    PhysicsLayerSettings layers;
    AudioMix     audio{};              // ses veri yolları (C1.4; Ayarlar > Ses)
};

namespace ProjectSettings {

// Bu motorun yazdığı project.json biçimi. Biçim değişince artar ve
// prepareForOpen eski projeleri bir kez yeni biçime taşır.
inline constexpr int kFormatVersion = 1;

// Bu derlemenin sürümü ("3.14.0").
const char* engineVersion();

// Klasörde project.json var mı?
bool isProject(const std::string& projectRoot);

// project.json'u okur. Eksik alanlar varsayılandır (ad boşsa klasör adı).
// Dosya yoksa ya da bozuksa false (info yine varsayılanlarla doldurulur).
bool load(const std::string& projectRoot, ProjectInfo& info);
// Alanları dosyaya yazar; dosyadaki bilinmeyen alanlar korunur. Atomik.
bool save(const std::string& projectRoot, const ProjectInfo& info,
          std::string* error = nullptr);

// Proje açılmadan önce: eski biçimli project.json'u yedekleyip
// (.myengine/yedek/) bu sürümün biçimine taşır ve engineVersion'ı günceller.
enum class OpenResult { Ok, Upgraded, NewerFormat, Invalid };
OpenResult prepareForOpen(const std::string& projectRoot, std::string& message);

// Ses veri yollarının JSON'u ("audio" bölümüyle aynı biçim; dışa aktarılan
// oyunun game_boot.json'u da kullanır). Hepsi varsayılansa "{}".
std::string audioMixJson(const AudioMix& mix);
// Eksik alanlar varsayılandır. JSON bozuksa false (mix varsayılanlarla dolar).
bool parseAudioMix(const std::string& json, AudioMix& mix);

// "Uzay Macerası" → "uzay-macerasi" (bundle kimliği, dosya adı için).
std::string slug(const std::string& name);

// İki "a.b.c" sürümünü karşılaştırır: <0, 0, >0.
int compareVersions(const std::string& a, const std::string& b);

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
