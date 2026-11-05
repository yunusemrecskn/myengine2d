# Çok iş parçacıklı sistem zamanlayıcısı

`SystemPipeline`, kayıt sırasını koruyan, veri erişimlerine göre bağımsız hesaplamaları aynı dalgada çalıştıran bir zamanlayıcıdır. Ortak `JobSystem` havuzunu kullanır; sistem başına yeni işletim sistemi iş parçacığı oluşturmaz.

## Çalışma sözleşmesi

Bir sistem `addPrepared(ad, erişimler, hazırlık)` ile kaydedilebilir:

1. `prepare(Scene&, dt)` ana iş parçacığında gerekli bileşenleri ve kararlı veri işaretçilerini toplar.
2. Dönen `Work::execute(begin, end)` yalnız kendisine verilen aralıktaki verileri işler. Sahne/registry yapısını değiştiremez, script/olay çağrısı veya grafik işlemi yapamaz. Aynı aralık iki işçiye verilmez.
3. Dalgadaki bütün görevler tamamlandıktan sonra `Work::complete()` kayıt sırasıyla ana iş parçacığında çalışır. Bildirimler ve nesne silme burada yapılır.

`Access::reads` ve `Access::writes`, kullanılan bütün ortak veriler için aynı isimlendirmeyi kullanmalıdır. Yazma–okuma, okuma–yazma ve yazma–yazma çakışmaları dalgayı böler. Salt okuma paylaşılabilir. Komşu olmayan sistemler sıra dışına taşınmaz. Eski `add` sistemleri tam bariyerdir; script, fizik ve kamera sırası korunur. Hazırlık sırasında da bildirilen erişim sınırları korunmalıdır; aynı dalganın tuttuğu bileşen işaretçilerini geçersiz kılacak nesne/bileşen ekleme, silme veya sıralama yapılmamalıdır. Yerleşik erişim adları bileşenlerin tam C++ adlarıdır (`SpriteComponent`, `ParticleEmitterComponent` vb.); varlık önbelleği `AssetManager` adını kullanır.

Zamanlayıcı keyfi C++ kodunun erişimlerini kendiliğinden keşfetmez. Yeni bir sistemin paralel kaydı, erişim bildiriminin ve worker kodunun bu sözleşmeye uygun olmasını gerektirir. Hazırlık/hesaplama sırasında pipeline yapısını değiştirme ve aynı pipeline'ı yeniden çalıştırma reddedilir. Normal seri sistemlerin kendini silmesi veya yeni sistem eklemesi desteklenmeye devam eder.

Worker istisnaları iş parçacığından dışarı kaçmaz. Gönderilmiş işler birleştirilir, ardından hata çağırana iletilir; başarısız dalganın commit'leri uygulanmaz. Daha önce yapılmış bileşen yazımlarını geri alan bir işlem/rollback sistemi yoktur.

## Yerleşik kullanım

- **Sprite animasyonları:** Varlık boyutu sorgusu ana iş parçacığında, kare/UV hesapları bağımsız bileşen aralıklarında, render değişiklik bildirimi birleştirme sonrasında yapılır. Varsayılan tane büyüklüğü 256; en az iki tane olmadan havuza gönderilmez.
- **CPU parçacıkları:** GPU yayıcı saatleri, dünya konumu ve rastgele doğumlar ana iş parçacığında hazırlanır. Farklı CPU yayıcılarının entegrasyon ve yaşayan parçacık sıkıştırması paralel çalışır. Doğum sırası ve RNG sırası korunur; otomatik silme join sonrasında yapılır. En az 4096 parçacık ve iki yayıcı gerekir. Tek büyük yayıcı kendi içinde bölünmez.
- Bu iki sistemin hesaplama evreleri aynı dalgada çalışabilir. Fizik çözücüsü ve yol arama mevcut kendi paralel işlerini kullanmaya devam eder.

Küçük işlerde doğrudan çalışma, `setParallelEnabled(false)` ile sahneye özel seri karşılaştırma ve `MYENGINE_WORKERS=1` ile tek işçi modu bulunur. `lastParallelJobs()` son çalıştırmada havuza gönderilen sistem görevlerinin sayısını verir. Sistem süreleri profiler için korunur; paralel sistemlerin süreleri toplanarak toplam kare süresi hesaplanmamalıdır.

Native script arayüz revizyonu **17**'dir; önceki modüller yeniden derlenmelidir.

## Doğrulama ve ölçüm

`MyEngineSystemSchedulerTests` gerçek işçi örtüşmesi, erişim çakışmaları, owner-thread hazırlık/commit, sıralı trace, worker hatalarının birleştirilmesi, pipeline mutasyonunun reddi ve yerleşik sistemlerin seri/paralel sonuç eşitliğini denetler. CTest aynı paketi dört ve bir işçiyle ayrı çalıştırır.

```sh
MYENGINE_USER_ROOT=/tmp/myengine-scheduler-qa ctest --test-dir build/mac-debug -R 'system_scheduler|runtime_lifecycle|scene_correctness|sonfener' --output-on-failure
MYENGINE_WORKERS=4 ./build/system-scheduler-release/MyEngineSystemSchedulerTests --bench
```

Benchmark, 40.000 sprite ve 32 yayıcıda toplam 262.144 CPU parçacığı içeren iki sistemin işlem süresini ölçer. Seri/paralel sırası altı turda değiştirilir. Sonuç tam oyun FPS'i veya GPU hızlanması değildir. Ölçüm öncesinde ilk on kare ısınma için çalıştırılır. Her turda mod başına 600 kare işlenir; sıfır dt, her ölçümde aynı iş yükünü korur.

## Bitirme I risk tablosunun karşılığı

| Risk | Uygulanan önlem ve doğrulama yeri |
|---|---|
| ECS–fizik koordinat/senkronizasyon uyuşmazlığı | `PhysicsWorld::syncBodiesBeforeStep` ve `syncMovedBodies`; sabit adım, dünya/yerel dönüşüm ve hareket eden gövde eşitlemesi. `test_scene_correctness.cpp` fizik/ebeveyn/kinematik hareket kontrollerini içerir. Yeni worker hesapları tamamlanmadan sahne silme yapılmaz. |
| Batch çizimde doku sınırı | `Renderer2D` slot dolunca batch'i gönderir. Uygun arka uçlarda ayrıca indeksli doku yolu vardır. OpenGL, shader oluşturulmadan önce fragment ve combined texture-unit sınırlarının batch'in 16 sampler gereksinimini karşıladığını sorgular; yetersiz cihazı açık hatayla reddeder. Bu çözüm Texture Array zorunluluğu getirmez. |
| Kütüphane sürümü/derleme uyumsuzluğu | Windows başlatıcısı vcpkg'yi `2026.07.29` etiketine sabitler. `tools/build_deps_mac.sh` dağıtım bağımlılıklarını açık sürümlerle kaynak koddan derler ve sürüm damgası tutar. Depoya alınmış kütüphaneler kaynak ağacıyla sürümlenir. SPIRV-Cross FetchContent etiketi sabittir. Geliştirme sırasında seçilen harici sistem paketleri bu dağıtım sabitlemesinin dışında kalır. |

Bu üç risk için uygulanmış önlem vardır. İşletim sistemi/sürücü veya harici geliştirme ortamlarından doğabilecek her hatanın ortadan kaldırıldığı iddia edilmez. Windows ve dağıtım betiklerinin burada açıklanan varlığı, bu değişiklik sırasında Windows üzerinde yeniden çalıştırıldıkları anlamına gelmez.

5 Kasım yerel Release ölçümünde dört işçiyle bu iki sistemin ortalama süresi seri **0,479 ms**, paralel **0,245 ms** oldu (yaklaşık **1,95×**). Beş işlevsel test paketi ve iki ASan/UBSan koşusu geçti. Bu ölçüm aynı uygulamanın seri/paralel seçeneklerini karşılaştırır; eski motor sürümüne göre genel FPS iddiası değildir. [Koşullar ve ham çıktılar](../bench/results/2026-11-05-system-scheduler/RESULTS.md).
