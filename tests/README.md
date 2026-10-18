# Başlıksız testler

Motorun otomatik testleri CMake ve CTest üzerinden derlenip çalıştırılır. Elle hazırlanmış tekil `g++` komutları yerine bu akış kullanılmalıdır; böylece üretim hedefiyle aynı bağımlılık ve derleyici ayarları uygulanır.

## Test hedefleri

| CTest adı | Çalıştırılabilir hedef | Güncel kontrol sayısı | Ana kapsam |
|---|---|---:|---|
| `engine_core` | `MyEngineCoreTests` | 173 | Entity/scene verisi, serileştirme, history, tilemap (çarpıştırıcılar haritanın çocuğu), parçacık, input edge, fizik sensörleri, quad köşe matematiği, instance/RGBA8 düzeni, UTF-8 çözme ve Unicode font glyph'leri, malzeme/ortam/ışık serileştirmesi, JobSystem, seri/paralel fizik determinizmi, gölge haritası, çokgen ve çizgi geometrisi, parallax, shader derleyicisi (çözümleme, ipuçları, satır numaralı hatalar, GLSL 330 / MSL / SPIR-V, ekran okuma, materyal serileştirme) |
| `game_exporter` | `MyEngineExporterTests` | 26 | Proje kökü, varlık toplama ve atlama kuralları, game.pak içeriği, açılış bilgisi, Info.plist ve paylaşım zip'i (macOS), yol taşması reddi |
| `gameplay_layer` | `MyEngineGameplayTests` | 75 | Matematik/rastgele yardımcıları, InputMap, sinyal, timer, tween, gruplar, fizik sorguları ve kamera |
| `scene_correctness` | `MyEngineSceneCorrectnessTests` | 114 | Script yaşam döngüsü, geç bağlama, ses/parçacık serileştirmesi, geçersiz JSON, atomik kayıt, sahne ayarları ve HUD metni, sahne geçişleri (üste açma, kararma, iptal), GameData, proje ayarları, editörün sahne/nesne şablonları (kaydet-yükle, kamera, yerleşim) ve sahne ağacı (dünya dönüşümü, ebeveyn değiştirme, döngü engeli, iç içe kaydet/yükle, alt ağaçla çoğaltma ve silme) ve prefab örnekleri (referansla kayıt, kaynak değişince güncellenme, örneğe eklenen çocuk, kayıp kaynak, döngü, bağlantıyı koparma, iç içe prefab) ve script hot reload kayıtları (modül etiketleme, bağları bırakma, adıyla yeniden bağlanma) ve projeler (şablondan oluşturma, slug, sürüm karşılaştırma, project.json göçü ve yedeği, yeni sürüm uyarısı, son projeler, güncelleme yanıtı) |
| `script_builder` | `MyEngineScriptBuilderTests` | 17 | Script SDK tanımı, Scripts/ kaynakları, gerçek derleme (macOS clang / Windows MSVC): artımlı derleme, başlık bağımlılığı, silinen script, hata satırları, Release yapısı |
| `sonfener` | `MyEngineSonFenerTests` | 52 | Örnek oyun (`templates/sonfener`) script'leriyle derlenir ve proje kökünde pencere açmadan klavye olaylarıyla oynanır: menü → üç bölüm → son; zıplama/koşu/atılma mesafeleri, kontrol noktası, ölüm ve dönüş, düşmanlar, sandık-kapı bulmacası, hareketli platform, ip köprü, yay, düşen platform, yükselen lav, duraklatma |

Bu sürümde toplam 425 kontrol vardır. Sayılar yeni regresyon testleri eklendikçe artabilir; doğrulamada CTest’in çıkış kodu esas alınır.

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
