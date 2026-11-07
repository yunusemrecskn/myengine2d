# Başlıksız testler

## Birleşik kalite doğrulaması

`tools/qa.py` hazır bir CMake derlemesinde test, GPU, editör, dışa aktarma,
fuzz ve kararlılık aşamalarını çalıştırır. Başarısız veya çalıştırılamayan bir
kontrol başarılı sayılmaz; sonuçlar her adımdan sonra JSON ve Markdown'a yazılır.

```bash
cmake --preset mac-debug
cmake --build --preset mac-debug --parallel
python3 tools/qa.py --build build/mac-debug --profile smoke
python3 tools/qa.py --build build/mac-debug --profile full --stages gpu editor export soak
python3 tools/qa.py --build build/mac-asan --profile full --stages headless gpu fuzz
```

Tam kabul bu koşuların **birlikte**, ayrıca Release ve Windows testleriyle
değerlendirilmesini gerektirir. Release testleri için yapılandırmada
`-DBUILD_TESTING=ON` verin. Windows'ta `--build build/windows --config Debug`
veya `--config Release` kullanılır. GitHub Actions iş akışı elle başlatılır;
Debug/Release test günlüklerini ayrı artifact olarak saklar.

`--stages headless gpu editor export fuzz soak` aşama seçer. Varsayılan
`smoke` başlıksız testler, GPU doğruluğu/parite ve iki şablonun dışa aktarılıp
başlatılmasıdır. `full` ayrıca her backend'de iki pencere boyu ve iki şablonu,
100 oynat/durdur döngüsünü, 30 dakika kararlılığı ve üç fuzz hedefinde üçer
tohumla 120 saniyelik koşuları içerir. Grafik aşamaları gerçek sürücü/pencere
erişimi gerektirir; sandbox kısıtları ayrıca değerlendirilmelidir.

`--out` boş/yeni bir klasör olmalıdır; varsayılan `build/qa/<UTC zaman>/`.
`--soak-seconds`, `--fuzz-seconds`, `--play-cycles` tanı için kısaltılabilir;
kısaltılmış veya seçilmiş aşamalar tam profil kabulü olarak işaretlenmez.
Sanitizer fuzz koşusu `mac-asan` derlemesi gerektirir. macOS GUI ASan'da yalnız
Apple'ın harici `pdf_lexer_scan` işlevine mevcut dar kapsamlı suppression
uygulanır; leak sanitizer bu macOS akışında kapalıdır. Kararlılık koşusu FPS
ölçümü değildir; kaynak sayıları ve yeniden yükleme/boyutlandırma denetlenir.

Proje şablonları Unicode/boşluk içeren geçici kopyalarda denenir. Testlerin
kişisel kayıt/ayar/günlük klasörlerini kullanmaması için `MYENGINE_USER_ROOT`
altında `data/`, `cache/`, `logs/` kullanılır. Bu değişken verilmezse normal
platform yolları geçerlidir. `MYENGINE_NO_ERROR_DIALOGS=1` yalnız hata
penceresini kapatır; başarısız oyun başlangıcı yine 1 çıkış kodu döndürür.

`reliability` süreçler arası atomik yazma, Unicode yollar, sayısal bozuk
kayıtlar, tamsayı taşması, zamanlayıcı iptali ve olay yayını sırasında temizleme
regresyonlarını denetler. `qa_runner` eksik binary/çıktı, zaman aşımı ve sıfır
çıkış koduna rağmen hata günlüğü bulunan koşuların yeşile dönmesini önler.
`image_allocation_failures` gerçek 16-bit PNG çözümünün her tahsisini sırayla
başarısız kılar; 8/16-bit dönüşümünde tamponların sızmadığını denetler.
Script arayüzü kaynak uyumludur; ABI17 öncesi hazır native modüller yeni SDK
ile yeniden derlenmelidir.

`editor_documents` gerçek editörün ImGui modal kodunu pencere açmadan
çalıştıran 60 kontrol içerir: sekmeyi kaydet/at/iptal, Escape, başarısız kayıtta
kapatmayı engelleme, etkin olmayan sekmeleri kaydetme, çıkış politikası,
otomatik kayıt/kurtarma ve tanı gezinmesinin taşma sınırları. Görsel tahsis
hata testi PNG ve 16-bit PNM yollarında 12 kontrol çalıştırır.

Windows `reliability` ayrıca silme paylaşımı olmayan dosya kilidini açar:
kısa kilit kalkınca kayıt tamamlanmalı, kalıcı kilitte eski içerik korunmalıdır.
CI bu hedefi her yapılandırmada beş kez tekrarlar. SDL2'nin `vulkan` özelliği
manifestte açık olmalıdır; yalnız Vulkan yükleyicisini kurmak yeterli değildir.

Editör aşaması, macOS'ta yerel Cmd+W menüsünün editör sekmelerine yönlendirilmesini
de sınar. `MyEngineGLInitFailureChecks` (OpenGL açık, Windows dışı derlemeler)
gerçek bağlamda eksik extension loader'ı taklit eder; desteklenmeyen GL
işlevleri kaynak oluşturmadan reddedilmeli ve kısmi kapanış güvenli olmalıdır.
Bu programlar grafik oturumu gerektirdiğinden başlıksız CTest'e kayıtlı değildir.

Windows Actions yerel sürücü denemesinin günlüklerini ayrı saklar; hosted
runner'da fiziksel GPU desteği varsayılmaz. Ardından SHA256 ile sabitlenmiş
Mesa llvmpipe/lavapipe sürücüleri yalnız test binary klasörüne kopyalanır ve
OpenGL/Vulkan API doğruluğu zorunlu olarak sınanır. Bu sonuç fiziksel Windows
kartı veya Windows performansı kanıtı değildir; kurulum paketine Mesa eklenmez.
Vulkan doğrulaması zorunlu tutulur: SHA256 ile sabitlenmiş LunarG SDK
1.4.350.0 katmanı geçici runner'a kopyalanıp normal `ExplicitLayers` registry
yoluna kaydedilir. Grafik testlerinin çalışma sırasında değiştirdiği bayraklar
Windows CRT ve SDL ortamına birlikte yazılır; renderer'ın `std::getenv`
okumasının istenen değeri gördüğü her geçişte doğrulanır.
Yükseltilmiş Windows süreçleri sürücü ortam değişkenlerini yok sayabildiği için
ICD manifesti yalnız geçici runner'ın normal Vulkan registry yoluna da kaydedilir.

Motorun otomatik testleri CMake ve CTest üzerinden derlenip çalıştırılır. Elle hazırlanmış tekil `g++` komutları yerine bu akış kullanılmalıdır; böylece üretim hedefiyle aynı bağımlılık ve derleyici ayarları uygulanır.

## Test hedefleri

| CTest adı | Çalıştırılabilir hedef | Kontrol | Ana kapsam |
|---|---|---:|---|
| `engine_core` | `MyEngineCoreTests` | 249 | Entity/sahne verisi, serileştirme, geçmiş, tilemap ve karo ayarları, parçacık, girdi, fizik sensörleri, quad ve instance düzeni, UTF-8 ve fontlar (dinamik SDF atlası, zengin metin), malzeme/ortam/ışık, JobSystem, fizik determinizmi, gölge haritası, çokgen ve çizgi geometrisi, parallax, shader derleyicisi, **çökme işleyicisi** (alt süreç bilerek çöker; rapor ve yığın izi denetlenir) |
| `gameplay_layer` | `MyEngineGameplayTests` | 230 | A1 fizik ↔ Transform senkronu, kuvvetler, matematik/rastgele, InputMap, sinyal, zamanlayıcı, tween, gruplar, fizik sorguları, kamera, karakter gövdesi |
| `scene_correctness` | `MyEngineSceneCorrectnessTests` | 455 | Script yaşam döngüsü, sahne geçişleri, GameData ve kayıt v2, prefab örnekleri ve geçersiz kılmalar, sahne ağacı, etkin/görünür bayrakları, `onFixedUpdate` ve interpolasyon, varlık sistemi, ses veri yolları, ekran ölçekleme, UI v2, yol bulma ve kaçınma, y-sort, CanvasLayer, Path2D, SubViewport, girdi, sistem boru hattı, Son Fener'den çıkan hatalar |
| `editor_tools` | `MyEngineEditorTests` | 107 | Editörün pencere açmadan denenebilen parçaları: seçim ve kutu seçimi, pano, arama, varlık yeniden adlandırma/taşıma, geçmiş etiketleri, hizalama, canlı hata ayıklayıcı kanalı, kısayollar, çeviri tablosu, tema, shader galerisi, sprite dilimleme, yol düzenleme, durum makinesi, karo ayarları, güvenilen projeler, eylem kaydı |
| `baseline` | `MyEngineBaselineTests` | 82 | Serileştirici altın dosyaları (`tests/golden`: şablon sahneleri, her alanı dolu ve tamamen varsayılan sahne, eski biçimler) ve sistem çağrı sırası |
| `game_exporter` | `MyEngineExporterTests` | 46 | Proje kökü, varlık toplama ve atlama kuralları, game.pak, açılış bilgisi, Info.plist ve zip, sprite atlası (paketleme, uygunluk, sayfa yönü, kenar uzatma, manifest), pencere simgesi |
| `script_builder` | `MyEngineScriptBuilderTests` | 40 | Script SDK tanımı, gerçek derleme (macOS clang / Windows MSVC): artımlılık, başlık bağımlılığı, hata satırları, Release, modül ABI denetimi, `tests/sdk/KitchenSink.cpp` |
| `sonfener` | `MyEngineSonFenerTests` | 52 | Örnek oyun gerçek script'leriyle pencere açmadan klavye olaylarıyla oynanır: menü → üç bölüm → son |
| `fuzz_scene` · `fuzz_pak` · `fuzz_project` | `MyEngineFuzz_*` | 3 × 3000 girdi | Güvenilmeyen içerik okuyucuları bozuk girdiyle: sahne/prefab JSON'u (okunur, bir kare çalışır, yeniden yazılır ve okunur), oyun paketi, `project.json` |
| `architecture_layers` | `tools/check_layers.py --strict` | — | Katman kuralı: bir katman yalnız altındakileri içerir; başlıklarda değişken statik yok |
| `game_purity` | `tools/check_player.py` | — | Oyun çalıştırıcısında editör/ImGui sembolü, script SDK'sında editör başlığı yok (macOS) |
| `api_doc` | `tools/make_api_doc.py --check` | — | `docs/API.md` başlık yorumlarıyla aynı |
| `render_world` | `MyEngineRenderWorldTests` | 261 | SoA/COW snapshot, spatial differential, kararlı ID ve IEEE Y-sort; isteğe bağlı `1000000` argümanı kapasite için 3 ek kontrol |
| `render_extract` | `MyEngineRenderExtractTests` | 20 | Salt okunur hiyerarşi, bağımsız dirty abonesi, tracked worklist, yerel raw-write fallback ve snapshot cache |
| `render_graph` | `MyEngineRenderGraphTests` | 31 | Dependency/cycle/feedback/alias, transient reuse, bütçe, sabitlenmiş import sürümü ve callback sırasında destroy |
| `render_v2_resources` | `MyEngineV2ResourceTests` | 66 | Typed kimlik, immutable lease, texture/shader replace, buffer COW, worker retirement, context kapanışı, sized upload ve readback bütçesi |
| `render_lifetime` | `MyEngineRenderLifetimeTests` | 45 | Transactional framebuffer, cihaz dönemi/ABA, aralık/stride/overflow ve eski opak kimlikler |
| `render_report` | `tests/test_render_report.py` | 15 | Eşleşmiş bootstrap, kapsam, gerileme, güç koşulu; pilde kernel benchmark başlamadan ret |
| `render_performance_report` | `tests/test_render_performance.py` | 8 | Görüntü kanıtı bütünlüğü, tam eşleşmiş kapsam ve kabul kapıları |

Kontrol sayıları programlara aittir ve yeni regresyonlarla artar; doğrulamada
CTest'in çıkış kodu esas alınır. 27 Ekim V2 lease/sized-transfer kontrol
noktasında bütün CTest hedefleri **24/24**, ilgili ASAN/UBSAN hedefleri **5/5**
geçti. GPU doğruluk/parite ayrıca `tools/render_checks.py` ile çalıştırılır;
bu testler FPS kabulü veya performans karşılaştırması değildir.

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
python3 tools/render_checks.py --validation --out build/render-checks
```

Bu kontrolün geçerli olması için karşılaştırılan arka uçların derlenmiş ve o sistemde çalışabilir olması gerekir. Çalışmayan backend başarısızdır; atlanmaz. `MyEngineRenderTests` kalıcı ve GPU indirect çıktısını aynı backend'in referans yoluyla karşılaştırır; uçuştaki kaynak ömrü ve pencere yaşam döngüsünü de denetler. PNG'ler, günlükler ve `results.json` saklanır. Sanitizer, platform sınırları ve performans protokolü: [docs/RENDER.md](../docs/RENDER.md).

API'ler arası nearest örnekleme kabulünde `render_checks.py`, seçili 32×32 dokulara +1/1024 UV fazını açıkça uygular; bu 1/32 texel kaydırmadır. Piksel toleransları değişmez (`light`: 2, diğerleri: 1); maske yoktur. Binary'nin uyguladığı faz logdan doğrulanır. `MyEngineRhiParity` doğrudan çağrıldığında eski sıfır fazı korur. `--sampling-boundary-diagnostic`, sıfır fazdaki `light/shapes/shader` renk farklarını `passed:false, diagnostic:true` gözlemleri olarak kaydeder. Diğer eşitlikler, boyut/okuma hataları, çökmeler ve validation bu tanıda da başarısızlıktır. Windows CI günlük kontrolde Debug kullanır; `paket=true` veya `full_validation=true` Debug/Release matrisini açar. CTest ve GPU doğruluğu birer kez çalışır. `sampling_diag=true`, sınır tanısını ve ± fazları ayrıca açar; `full_validation=true` beş reliability tekrarını, `native_gpu=true` hosted runner üzerinde yerel GPU araştırmasını açar. [Deney ve sözleşme](../docs/WINDOWS_GRAFIK_INCELEME.md).

`ctest --test-dir build/mac-debug -R render_y_sort --output-on-failure` GPU gerektirmeden kararlı radix sıralamasını bağımsız referansla denetler. `MyEngineYSortTests --bench`, 10k/50k/100k girdide yalnız sıralama süresini ölçer; toplam FPS için `render_suite.py --profile coverage --scenarios ysort --count 50000` kullanılır. Sanitizer preset’inde bu bağımsız hedef de ASan/UBSan ile derlenir.

## Render ölçümü ve görsel eşdeğerlik

`MyEngineRenderBench` bir test değil ölçüm aracıdır ve CTest'e kayıtlı değildir (`MYENGINE_BUILD_BENCH`, varsayılan açık; Release preset'inde de derlenir). Render yolunda değişiklik yaparken önce ve sonra `--shots` ile son kareleri yazıp `compare` moduyla karşılaştırın; ayrıntılar kök README'nin "Render ölçüm aracı" bölümündedir.

Günlük performans karşılaştırması `python3 tools/render_suite.py --out bench/results/render-quick` ile yapılır: sabit altı senaryo, üç tekrar, birer saniye ve en çok beş dakika. Eski binary `--baseline` ile eklenir. Uzun seri yalnız `--profile proof`/`full` ile açıkça seçilir. Hareketli sprite testleri transform-only güncelleme, ayrı GPU akışları, sürüm geçmişi, karışık Compatibility/Tracked kullanımı, paralel paket sınırı ve değişmeyen karede sıfır geometri yüklemesini de denetler. Tam kısa profile 18 Tracked ek koşusu dahildir; bütün performans paketi aynı beş dakika sınırını paylaşır.

`render_light_grid` headless testi 256.000 örnekte muhafazakâr ışık kapsamasını, bit 31'i, ölçekleri, uniform prefix'ini ve geri dönüşleri denetler. `MyEngineRenderTests` ayrıca hareketli 32 ışık, gölge, normal map, alpha, katman maskesi, dönüşlü kamera ve hem genel hem kalıcı sprite yolunda grid açık/kapalı görüntülerini **tam eşitlikle** karşılaştırır. `lightgrid` ve `lightoverlap` benchmark'ları farklı yoğunlukları ayrı tutar.

İndeksli sprite kontrolü (`MyEngineRenderTests`): 270 doku ve sampler çiftleri, hareket/Y sırası/blend/katmanlar, tiled ışık/gölge ve normal-map fallback açık/kapalı bit eşitliği. Ayrıca 130 farklı tabloyla descriptor pool taşması ve cache temizliği, kare içi fiziksel doku değiştirme/silme, stale handle, buffer sürümleme ve eski pipeline'a dönüş sınanır. Desteklemeyen donanımda yalnız bu isteğe bağlı yetenek açıkça SKIP yazar; üç backend'in genel doğruluk kontrolü yine zorunludur. `MYENGINE_BINDLESS=0` tanı anahtarıdır.
# Vulkan / Metal: nominal ve termal karşılaştırma

`tools/vulkan_compare.py` aynı Release FrontierBench binary'siyle4K,
1m kayıt/100k görünür sprite kernel'ını karşılaştırır. Bu test gerçek Scene,
UI, metin, aydınlatma ve postprocess kabulünün yerine geçmez. Üretim
varsayılanları şu an driver/interpolated/solid0; aşağıdaki adaylar açıkça
seçilir. Deney anahtarları ve kalan işler `docs/VULKAN_ACIL_PLAN.md` içinde.

Önce `MyEngineFrontierBench`, `MyEngineRenderBench`, `MyEngineRenderTests` ve
`MyEngineRhiParity` Release hedeflerini derleyin. Son iki hedef için Release
build'de `BUILD_TESTING=ON` gerekir. Derleme/validation/profiling sırasında FPS
ölçmeyin; koşu boyunca kaynak veya binary değiştirmeyin.

```sh
python3 tools/vulkan_compare.py --out bench/results/vulkan-metal-nominal \
  --protocol nominal --configs vulkan-solid metal --modes static \
  --rounds 6 --seconds 10 --warmup 2 --pause-seconds 30 --gpu-timestamps 0
python3 tools/vulkan_compare.py --out bench/results/vulkan-metal-sustained \
  --protocol sustained --configs vulkan-solid metal --modes static \
  --rounds 6 --seconds 120 --warmup 2 --gpu-timestamps 0
```

İki protokol her koşuyu aynı nominal başlangıç kuralıyla başlatır. Nominal
bütün native termal örneklerde0 ister; sustained ölçüm sırasında1/2'yi ve
yavaş kareleri tutar. Critical3'te kısmi kanıt korunup koşu durur. AC,
pil boşalmıyor ve low-power0 her ikisinde zorunlu. Isı durumu Foundation
NSProcessInfo sınıfıdır; Celsius değildir. Nominale dönme süresi aşılırsa
seri eksik kalır; başarısız veya sıcak koşular seçilerek silinmez.

Hareketli/Y-sort karşılaştırmalarında `--frames` zorunludur; bütün backendler
aynı timed trajectory'yi tick1'den çalıştırır. Örneğin `--modes moving ysort
--frames 60000`; gerçek ölçüm süresi nominalde her koşu≥10s, sustained'de≥120s
olmalı. `comparison_eligible` süre/tekrar kapısını, `accepted:false` kernel'ın
tam renderer kabulü olmadığını belirtir. Kısa taramada6 tur/süre koşulları
aranmadığı için yalnız `diagnostic_passed` kullanılabilir.

Ham CSV bütün kareleri içerir ve zamanlama sonrasında yazılır. Toplam FPS
GPU drain dahil wall-time'dır. Son çeyrek FPS, p95/p99, güç sınırları,
native1Hz termal geçmiş, exact görüntü ve kaynak/binary SHA raporlanır.
GPU sorgu ayarı her backendde aynıdır: bu araçta varsayılan0; ayrıca
`--gpu-timestamps 1` ile profil karşılaştırması yapılabilir. Motorun mevcut
`RenderDeviceOptions` varsayılanı true olduğundan bu araç ayarını genel
üretim varsayılanı değişikliği diye yorumlamayın.

### Sistem zamanlayıcısı

`MyEngineSystemSchedulerTests` / CTest `system_scheduler` ve `system_scheduler_serial`:
çatışan veri erişimlerinde bariyer, bağımsız hesaplarda gerçek paralel çalışma,
ana iş parçacığı hazırlık/commit sözleşmesi, hata birleştirme ve yerleşik
animasyon/parçacık sonuçlarının seri/paralel eşitliği. `--bench` isteğe bağlı
CPU ölçümünü açar. Ayrıntılar: [sözleşme](../docs/SISTEM_ZAMANLAYICI.md).
