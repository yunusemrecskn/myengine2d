# Sistem zamanlayıcısı — 5 Kasım 2026

Erişim çakışmalarına göre dalga oluşturan `SystemPipeline::addPrepared` ve yerleşik sprite animasyonu / CPU parçacığı bağlantıları.

## Doğrulama

- Debug CTest: `system_scheduler`, `system_scheduler_serial`, `runtime_lifecycle`, `scene_correctness`, `sonfener`: **5/5 geçti**.
- ASan + UBSan: dört ve bir işçiyle scheduler testleri: **2/2 geçti**.
- Zamanlayıcı paketi: **14 kontrol**; gerçek işçi örtüşmesi, RAW/WAR/WAW bariyerleri, ana iş parçacığında hazırlık/commit, deterministik trace, hata birleştirme, mutasyon reddi, tam seri/paralel sonuç eşitliği ve autoDestroy.
- Mimari katman denetimi: **0 ihlal**.
- Kullanıcı verisi yolları sandbox içinde `/tmp/myengine-scheduler-qa` ve `/tmp/myengine-scheduler-asan` olarak yalıtıldı. İlk yalıtılmamış sahne testinde izin dışındaki önbellek dizini oluşturulamadığı için yol kontrolü başarısızdı; yalıtılmış tekrar geçti.

## Release CPU ölçümü

| İşçi | Seri | Paralel | Seri / paralel |
|---|---|---|---|
| 4 (ana iş parçacığı dahil) | 0,479 ms | 0,245 ms | 1,95× |

40.000 aktif sprite animasyonu; 32 yayıcıda 262.144 yaşayan CPU parçacığı. On ısınma karesi, altı eşleşmiş tur, mod başına turda 600 kare. Tur sırası dönüşümlü. Sabit sıfır dt, sabit veri miktarı; ölü parçacıklar veya kapalı sprite'larla yükün azalması önlendi. Ölçüm `SystemPipeline::run` çağrısını, hazırlık/commit ve görev dağıtım maliyetlerini içerir.

Karşılaştırma aynı yeni uygulamanın `setParallelEnabled(false/true)` seçenekleridir; korunmuş eski motor binary'siyle karşılaştırma değildir. Tam oyun, GPU veya uçtan uca FPS ölçümü değildir. Tek yerel Release koşusudur; farklı cihazlarda aynı hızlanma garanti edilmez. Sanitizers veri yarışlarını kanıtlayan bir ThreadSanitizer testi değildir.

CPU ölçüm derlemesi: Release, `MYENGINE_BUILD_EDITOR=OFF`, `MYENGINE_BUILD_BENCH=OFF`, Metal açık, OpenGL/Vulkan ve özel shader derleyicisi kapalı. Bu testte grafik aygıtı oluşturulmaz. Debug derlemesinde mevcut grafik seçenekleri korunmuştur. Windows ve grafik görsel eşitlik paketi bu değişiklikte yeniden çalıştırılmadı.

```sh
MYENGINE_USER_ROOT=/tmp/myengine-scheduler-qa ctest --test-dir build/mac-debug -R '^(system_scheduler|system_scheduler_serial|runtime_lifecycle|scene_correctness|sonfener)$' --output-on-failure
MYENGINE_USER_ROOT=/tmp/myengine-scheduler-asan ctest --test-dir build/mac-asan -R '^system_scheduler' --output-on-failure
MYENGINE_WORKERS=4 ./build/system-scheduler-release/MyEngineSystemSchedulerTests --bench
```

Ham çıktılar: [benchmark](benchmark.log), [işlevsel testler](tests.log), [sanitizers](sanitizers.log).

Risk tablosunun karşılığı ve kullanım sözleşmesi: [Sistem zamanlayıcısı](../../../docs/SISTEM_ZAMANLAYICI.md).
