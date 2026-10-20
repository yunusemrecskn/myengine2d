# Başlıksız testler

Motorun otomatik testleri CMake ve CTest üzerinden derlenip çalıştırılır. Elle hazırlanmış tekil `g++` komutları yerine bu akış kullanılmalıdır; böylece üretim hedefiyle aynı bağımlılık ve derleyici ayarları uygulanır.

## Test hedefleri

| CTest adı | Çalıştırılabilir hedef | Kontrol | Ana kapsam |
|---|---|---:|---|
| `engine_core` | `MyEngineCoreTests` | 227 | Entity/sahne verisi, serileştirme, geçmiş, tilemap ve karo ayarları, parçacık, girdi, fizik sensörleri, quad ve instance düzeni, UTF-8 ve fontlar (dinamik SDF atlası, zengin metin), malzeme/ortam/ışık, JobSystem, fizik determinizmi, gölge haritası, çokgen ve çizgi geometrisi, parallax, shader derleyicisi, **çökme işleyicisi** (alt süreç bilerek çöker; rapor ve yığın izi denetlenir) |
| `gameplay_layer` | `MyEngineGameplayTests` | 221 | A1 fizik ↔ Transform senkronu, kuvvetler, matematik/rastgele, InputMap, sinyal, zamanlayıcı, tween, gruplar, fizik sorguları, kamera, karakter gövdesi |
| `scene_correctness` | `MyEngineSceneCorrectnessTests` | 454 | Script yaşam döngüsü, sahne geçişleri, GameData ve kayıt v2, prefab örnekleri ve geçersiz kılmalar, sahne ağacı, etkin/görünür bayrakları, `onFixedUpdate` ve interpolasyon, varlık sistemi, ses veri yolları, ekran ölçekleme, UI v2, yol bulma ve kaçınma, y-sort, CanvasLayer, Path2D, SubViewport, girdi, sistem boru hattı, Son Fener'den çıkan hatalar |
| `editor_tools` | `MyEngineEditorTests` | 106 | Editörün pencere açmadan denenebilen parçaları: seçim ve kutu seçimi, pano, arama, varlık yeniden adlandırma/taşıma, geçmiş etiketleri, hizalama, canlı hata ayıklayıcı kanalı, kısayollar, çeviri tablosu, tema, shader galerisi, sprite dilimleme, yol düzenleme, durum makinesi, karo ayarları, güvenilen projeler, eylem kaydı |
| `baseline` | `MyEngineBaselineTests` | 82 | Serileştirici altın dosyaları (`tests/golden`: şablon sahneleri, her alanı dolu ve tamamen varsayılan sahne, eski biçimler) ve sistem çağrı sırası |
| `game_exporter` | `MyEngineExporterTests` | 45 | Proje kökü, varlık toplama ve atlama kuralları, game.pak, açılış bilgisi, Info.plist ve zip, sprite atlası (paketleme, uygunluk, sayfa yönü, kenar uzatma, manifest), pencere simgesi |
| `script_builder` | `MyEngineScriptBuilderTests` | 39 | Script SDK tanımı, gerçek derleme (macOS clang / Windows MSVC): artımlılık, başlık bağımlılığı, hata satırları, Release, modül ABI denetimi, `tests/sdk/KitchenSink.cpp` |
| `sonfener` | `MyEngineSonFenerTests` | 52 | Örnek oyun gerçek script'leriyle pencere açmadan klavye olaylarıyla oynanır: menü → üç bölüm → son |
| `fuzz_scene` · `fuzz_pak` · `fuzz_project` | `MyEngineFuzz_*` | 3 × 3000 girdi | Güvenilmeyen içerik okuyucuları bozuk girdiyle: sahne/prefab JSON'u (okunur, bir kare çalışır, yeniden yazılır ve okunur), oyun paketi, `project.json` |
| `architecture_layers` | `tools/check_layers.py --strict` | — | Katman kuralı: bir katman yalnız altındakileri içerir; başlıklarda değişken statik yok |
| `game_purity` | `tools/check_player.py` | — | Oyun çalıştırıcısında editör/ImGui sembolü, script SDK'sında editör başlığı yok (macOS) |
| `api_doc` | `tools/make_api_doc.py --check` | — | `docs/API.md` başlık yorumlarıyla aynı |

Toplam 1226 kontrol. Sayılar yeni regresyon testleri eklendikçe artar; doğrulamada CTest'in çıkış kodu esas alınır.

## Yeni test yazmak

Bütün test programları `tests/TestHarness.h`'ı kullanır:

```cpp
#include "TestHarness.h"

int main() {
    const TestHarness::Init harness("Benim testlerim");   // tamponsuz çıktı + çökme raporu
    TestHarness::section("[C9.1] Yeni özellik");
    CHECK(1 + 1 == 2, "toplama çalışır");
    return TestHarness::finish("Benim testlerim");        // 0 = hepsi geçti
}
```

Sayaçlar satır içi işlevlerin yerel statiğidir; bir test programı birden çok dosyaya bölünebilir. Yeni test programını `CMakeLists.txt`'teki `add_test` bloğuna ve Windows için `windows_test_init.cpp` döngüsüne ekleyin.

## Sanitizer ve fuzz

```bash
tools/sanitize.sh        # ASan + UBSan: derle, ctest, her fuzz hedefi 30 sn
tools/sanitize.sh 300    # fuzz süresi
build/mac-debug/MyEngineFuzz_scene --seconds 120 --seed 7 tests/golden templates/sonfener
build/mac-debug/MyEngineFuzz_scene --repro cokme.bin    # çöken girdiyi tek başına çalıştır
```

Sürücü önce çekirdekleri olduğu gibi, sonra bozarak verir; tohum aynıysa dizi aynıdır. `--keep-last dosya` her girdiyi çağırmadan önce dosyaya yazar (çöken girdiyi yakalamak için). İlk sanitizer + fuzz koşuları dört tanımsız davranış buldu, hepsi düzeltildi: `Navigation`'da sınır dışı float→int çevirisi (dev nesne konumunda ızgara boyu), `AssetManager::loadFont`'ta dev font boyu, `ParticleSystem`'de dev yayma hızı ve `SpriteAnimationSystem`'de sütun × satır taşması. Çöken girdiler `tests/fuzz/corpus/scene/` altında durur ve her ctest koşusunda yeniden denenir.

## macOS preset akışı

Vulkan bağımlılıkları kurulmadıysa yapılandırırken Vulkan arka ucunu kapatın:

```bash
cmake --preset mac-debug -DMYENGINE_ENABLE_VULKAN=OFF
cmake --build --preset mac-debug --parallel
ctest --preset mac-debug
```

## Windows / Visual Studio preset akışı

Bağımlılıkları vcpkg ile sağlıyorsanız toolchain dosyasını yapılandırmaya verin:

```powershell
cmake --preset windows-vs2022 -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" -DMYENGINE_ENABLE_VULKAN=OFF
cmake --build --preset windows-debug --parallel
ctest --preset windows-debug
```

Vulkan SDK kuruluysa `MYENGINE_ENABLE_VULKAN=OFF` seçeneği kaldırılabilir.

## Preset kullanmadan çalıştırma

```bash
cmake -S . -B build/test -DCMAKE_BUILD_TYPE=Debug -DMYENGINE_ENABLE_VULKAN=OFF -DBUILD_TESTING=ON
cmake --build build/test --parallel
ctest --test-dir build/test --output-on-failure
```

Çok yapılandırmalı bir üreticide, örneğin Visual Studio’da, yapılandırmayı ayrıca belirtin:

```powershell
cmake --build build/test --config Debug --parallel
ctest --test-dir build/test -C Debug --output-on-failure
```

## Tek bir test grubunu çalıştırma

CTest adını düzenli ifadeyle filtreleyebilirsiniz:

```bash
ctest --test-dir build/test -R game_exporter --output-on-failure
```

Preset yapısında aynı filtre geçerlidir:

```bash
ctest --preset mac-debug -R scene_correctness --output-on-failure
```

Hata ayrıntısını artırmak için `ctest` komutuna `-V` ekleyin. Test programlarını doğrudan çalıştırmak mümkündür, ancak CI ve yerel tam doğrulama için CTest tercih edilmelidir.

## RHI görüntü karşılaştırması

`MyEngineRhiParity` grafik bağlamı ve kullanılabilir sürücü gerektirdiği için varsayılan başlıksız CTest grubuna kayıtlı değildir. OpenGL, Metal veya Vulkan çıktılarını aynı makinede karşılaştırmak için depo kökünden şu aracı kullanın:

```bash
./tools/rhi_parity.sh
```

Bu kontrolün geçerli olması için karşılaştırılan arka uçların derlenmiş ve o sistemde çalışabilir olması gerekir.

## Render ölçümü ve görsel eşdeğerlik

`MyEngineRenderBench` bir test değil ölçüm aracıdır ve CTest'e kayıtlı değildir (`MYENGINE_BUILD_BENCH`, varsayılan açık; Release preset'inde de derlenir). Render yolunda değişiklik yaparken önce ve sonra `--shots` ile son kareleri yazıp `compare` moduyla karşılaştırın; ayrıntılar kök README'nin "Render ölçüm aracı" bölümündedir.
