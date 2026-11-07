# Kalite doğrulaması — 29–30 Ekim 2026

> Güncel Windows notu (7 Kasım): `9977fa6` üzerinde Debug/Release zorunlu adımları ve paket işi geçti. Ek tanı ayrıştırıcısı `c02bacd` ile düzeltildi; kalan isteğe bağlı tekrarlar süreyi kısaltma isteğiyle durduruldu. Tam koşu yeşil olarak işaretlenmez. [Güncel kanıt/kapsam](../bench/results/2026-11-07-windows/README.md). Aşağıdaki bölüm 29–30 Ekim'in tarihsel kaydıdır; ABI güncelde 17'dir.

Yerel doğrulamalar tamamlandı ve oturum güvenli biçimde kapatıldı.
Son Windows çalışması `e0149ab` üzerinde GitHub Actions'ta devam ediyor;
bu sonuç gelmediği için platformlar arası planın tamamı bitmiş sayılmıyor.
Tek kalan kabul bu çalışmanın zorunlu grafik ve paket sonuçlarının incelenmesi.
Yerelde açık QA süreci kalmadı; yeni test veya kaynak değişikliği başlatılmadı.
Başarısız, kesilmiş veya sürücü bulunamayan koşular başarılı sayılmadı.
Kullanıcının önceki kaynak değişiklikleri korundu; asıl deponun index'i
bu çalışma için stage/commit edilmedi.

## Uygulanan düzeltmeler

- Atomik kayıt geçici dosyaları süreçler arasında benzersiz ve exclusive
  oluşturuluyor. Unicode yollar, yazma/flush/close hataları denetleniyor;
  başarısızlıkta önceki içerik korunuyor. Windows'taki geçici paylaşım
  kilitleri sınırlı yeniden denemeyle karşılanıyor; kalıcı kilit hata döndürüyor.
- Dışa aktarma ayrı klasörde hazırlanıyor. Yayınlama başarısızsa önceki
  uygulama geri getiriliyor; proje kökünü çıktı olarak seçmek reddediliyor.
- Dinleyici içinden EventBus temizlenirken oluşan use-after-free düzeltildi.
  Native script modülü bırakılmadan arka plan işleri tamamlanıyor; kapanış
  sırasında yeni iş gönderimi havuzu yeniden başlatmıyor.
- Başlangıçtaki çıkış isteği korunuyor. Başarısız oyun başlangıcı hata koduyla
  kapanıyor. Otomasyon hata pencerelerini kapatabiliyor; hatalar gizlenmiyor.
- Sayısal kayıt taşmaları, geçersiz float→int dönüşümleri ve iptal edilmiş
  bekleyen zamanlayıcının etkin sayılması düzeltildi.
- stb_image 8/16-bit dönüşümlerinde tahsis hatası giriş tamponunu sızdırmıyor.
  PNG ve PNM yollarında her tahsis sırayla başarısız kılınarak doğrulandı.
- Görsel yükleme yönü iş parçacığına özel hale getirildi; paralel çözücülerin
  başka bir yükleyicinin yön ayarından etkilenmesi engellendi.
- Vulkan editöründe ilk kare font atlası assertion çökmesi düzeltildi.
- macOS Cmd+W, birden çok sahne açıkken etkin sahne sekmesini kapatıyor.
  Kirli sekmede kaydet/at/iptal politikası uygulanıyor; kapanışta native menü
  geri yükleniyor. Önceki uygulamayı kapatma davranışı gerçek klavyeyle
  yeniden üretildi ve düzeltmeden sonra sınandı.
- Kod editörünün tanı gezinmesinde boş/aşırı büyük liste ve tamsayı taşması
  korundu. Statik analizdeki bölme uyarısı bu yolda kapandı.
- GLEW'in başarılı olup gerekli OpenGL işlevlerinin bulunmadığı başlangıç
  reddediliyor. Önceki kütüphane kontrollü testte SIGSEGV ile çöktü;
  yeni kod altı başlangıç/kapanış kontrolünü geçti.
- Windows SDL2 bağımlılığında Vulkan özelliği açık hale getirildi.
- OpenGL makas dikdörtgenleri native çağrıdan önce gerçek çizim hedefinin
  sınırlarına 64-bit aritmetikle kırpılıyor. Windows Mesa sürücüsünde
  yeniden üretilen INT_MAX koordinat taşması için aynı GPU regresyonu korunuyor.

Windows grafik testindeki bayraklar hem CRT hem SDL ortamına yazılıyor ve
`std::getenv` ile her geçişte doğrulanıyor. Bu, referans/optimizasyon, CPU/GPU
culling ve hata enjeksiyonunun gerçekten seçildiğini denetliyor. CI, zorunlu
Vulkan doğrulamasını koruyarak SHA256 ile sabitlenmiş LunarG SDK 1.4.350.0
katmanını yalnız geçici runner'a kuruyor
([resmî kurulum belgesi](https://vulkan.lunarg.com/doc/view/1.4.350.0/windows/getting_started.html)).

Proje/sahne biçimleri ve script API imzaları korunuyor. Native modül ABI'si
16: eski hazır modüller güncel SDK ile yeniden derlenmelidir.

## Doğrulamalar

| Kontrol | Sonuç / kanıt |
|---|---|
| macOS Debug CTest | 37/37 — `build/qa/scissor-debug/ctest.log` |
| macOS Release CTest | 37/37 — `build/qa/scissor-release/ctest.log` |
| macOS ASan/UBSan CTest | 37/37 — `build/qa/scissor-asan/ctest.log` |
| macOS kullanım matrisi | Son kaynakta Debug 39/39, Release 26/26, sanitizer 23/23 dış kontrol geçti; `build/qa/scissor-*/` |
| Son test altyapısı regresyonu | Üretim kodu aynı; `final-env-debug` 10/10, `final-env-release` 10/10, `final-env-asan` 9/9; üç backend, kaynak/binary değişmezliği dahil geçti |
| GPU / editör | OpenGL, Metal, Vulkan; iki şablon × iki boyut; Debug ve sanitizer'da ayrı ayrı 300 oynat/durdur döngüsü |
| Dışa aktarma | Debug/Release uygulama üretimi, başlatma ve bozuk modül reddi geçti |
| Belge politikası | Üretim ImGui modal kodunda 60 kontrol; yerel macOS menüsünde 8; eksik GL başlangıcında 6 |
| Uzun fuzz | ASan/UBSan altında sahne/paket/proje × 7/42/1337; dokuz 120 saniyelik koşu geçti; `build/qa/completion2-asan-fuzz/` |
| Kararlılık | Üç backend de 1800 saniyeyi tamamladı; kaynak/binary kontrolleri geçti; `build/qa/completion2-soak-*/` |
| Windows CTest | Debug ve Release 36/36; gerçek paylaşım kilidi ve beş tekrarlı reliability kontrolü geçti |
| Windows kurulum | SDL Vulkan özelliği açık kaynakta kurulum, Unicode projeyi dışa aktarma, zip açma ve kaldırma geçti |
| Windows grafik | Son çalışma [40972753886](https://github.com/MemoryHearth/MyEngine2D/actions/runs/40972753886) sürüyor; henüz PASS değil. Önceki yazılım GPU hataları için kırpma, ortam aktarımı ve katman kurulumu düzeltildi; yeniden doğrulama bekliyor |
| Kısa performans | `build/qa/scissor-performance/`: bütün koşular tamamlandı; 54 eşikli gerileme kontrolünde işaretlenen gerileme yok |
| Statik analiz | 156 üretim biriminin taraması ve değişen dosyaların tekrar analizi tamamlandı; aşağıdaki değerlendirmeler geçerli |

Performans karşılaştırması bu devam oturumunun başındaki sabit binary ile
aynı altı senaryo, üç backend ve üç tekrarla yapıldı. Termal baskıyla kesilen
ilk deneme korunuyor. Tamamlanan denemede iki saniye ara, AC/boşalmayan pil,
düşük güç modu kapalı ve nominal termal durum koşulları uygulandı.
`complete:true`, `quick_protocol:true`, `regressions:[]`; ayrı renderer hız
ve tasarım hedefinin `accepted:false` sonucu başarılı olarak sunulmuyor.
Bu kısa karşılaştırma bütün performans hedeflerinin karşılandığı iddiası değildir.

## Kaynak izi ve sınırlar

- Son test dalı: `codex/quality-audit-20261029`.
- Son üretim düzeltmesi: `aebf407`; son test/CI düzeltmesi: `e0149ab`.
- Son Windows kabulü: https://github.com/MemoryHearth/MyEngine2D/actions/runs/40972753886
- 30 dakika/fuzz koşularının kaynak SHA256'sı:
  `2f15cf3dbd338c5d7de09cd1346e3bed2f5e0a22fb4a69a72d99e6c19a1022e6`.
  Bunlardan sonra Windows'a özel kayıt/bağımlılık, editör ve GL başlangıç/kırpma
  düzeltmeleri yapıldı; sahne/paket/proje okuyucuları değiştirilmedi.
  Etkilenen yollar son kaynak üzerinde ayrıca test edildi; Windows yeniden kabulü bekliyor.
- Tam yerel kabulün kaynak SHA256'sı:
  `77c795ac8f70f6b9c3798f67d105e6cf1e9d5fc51b60eaa7197d22003a9741bc`.
  Sonraki değişiklikler yalnız grafik testinin ortam ayarlaması ve Windows CI
  doğrulama katmanı kurulumu; üretim motor/editör kodu aynı. Son test kaynağı:
  `b3301cc6c9c01d3f14792e15d48442114b54e8e689a41ad8f71a7f2eb4eae1e0`.
- Kararlılıkta doku sayıları 27–28, render hedefleri 14'te kaldı.
  RSS başlangıç/son değerleri OpenGL 180.2/184.7 MiB, Metal 159.7/178.4 MiB,
  Vulkan 169.5/170.6 MiB; ham örnekler `build/qa/completion-soak-summary.json`.
  Bunlar genel sızıntısızlık kanıtı değildir. macOS leak sanitizer kapalıdır;
  GUI ASan'da yalnız harici Apple PDF lexer için dar suppression kullanılır.
- Windows hosted runner'ın native sürücü denemesi ayrı tutuluyor. Mesa
  llvmpipe/lavapipe ile API testleri fiziksel Windows GPU'sunu veya Windows
  performansını doğrulamaz. Sürücü yalnız geçici CI runner'da kullanılır;
  uygulama paketine eklenmez. Yükseltilmiş süreçlerin sürücü ortam değişkenlerini
  yok sayması nedeniyle manifest runner'ın normal Vulkan registry yoluna kaydedilir
  ([Khronos loader belgesi](https://github.com/KhronosGroup/Vulkan-Loader/blob/main/docs/LoaderDriverInterface.md#exception-for-elevated-privileges)).
- Vulkan shader rollback analiz uyarısında iki vektör rollback kurulmadan önce
  boyutlandırılıyor ve çağrılan pipeline yolları bunları küçültmüyor. GPU hata
  enjeksiyonu bu yolları sınadı. stb uyarısındaki PNM yolu tahsis hata testiyle
  doğrulandı. Kalan ImGui/tokenizer/registration dead-store uyarıları gözden
  geçirildi; tüm uyarılar silinmiş veya araç çıktısı sıfırlanmış gibi sunulmuyor.

Manuel kurtarma kopyası `build/qa/manual/recovery-preserved/` altında;
Cmd+W önce/sonra kaydı `build/qa/manual-close-key/verification.json`.
Birleştirilmiş oturum durumu `build/qa/completion-state.json`; geçmişte kullanıcı
isteği veya bağlantı kopmasıyla kesilen koşuların FAIL kayıtları korunuyor.
Tekrarlama komutları ve kapsam: `tests/README.md`, `tools/qa.py`.

## Kalan tek kabul

GitHub Actions çalışması `40972753886`, commit `e0149ab`, özel dal
`codex/quality-audit-20261029`. Kapanış anında Debug/Release derleme-test
ve paket işleri sürüyordu. `Windows-QA-Debug` ve `Windows-QA-Release`
artifact'larındaki `qa/software-gpu-*` sonuçları incelenmeli; başarısız
veya zaman aşımına uğramış kontrol başarıya çevrilmemeli. Önceki kaynakta
36/36 başlıksız test ve kurulum başarısı son GPU kabulünün yerine geçmez.

Son test/CI düzeltmesi yalnız `tests/render_correctness.cpp` ve
`.github/workflows/windows.yml` dosyalarını değiştirdi. Üretim kodunun
son tam macOS kabulü ve performans binary'si değişmedi. Son yerel GPU
yeniden doğrulamalarının tüm istenen kontrolleri geçti.
