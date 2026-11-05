# Frontier Renderer V2 — ayrıntılı tasarım ve uygulama planı

**Tarih:** 26 Ekim 2026  
**Durum:** Onaylanmış tasarım; uygulama tamamlanmadı.  
**Ana hedef:** Karma üretim sahnesinde 3840 × 2160 / 60 FPS.  
**Backendler:** OpenGL, Metal, Vulkan.  
**Geçiş modeli:** Yeni çekirdek + mevcut API için adaptör + karşılaştırma amacıyla korunan eski renderer.

**28 Ekim Vulkan uygulaması:** Ayrıntılı iş ve kabul sırası
[VULKAN_ACIL_PLAN.md](VULKAN_ACIL_PLAN.md) içinde; M4/macOS öncelikli.

Bu dosya, renderer denetiminin bulgularını, uygulanacak mimariyi, iş sırasını,
API sözleşmelerini, başarısızlık davranışlarını ve kabul koşullarını birlikte
tanımlar. Tasarlanan bir özelliğin burada anlatılması, kodda uygulanmış veya
ölçümle doğrulanmış olduğu anlamına gelmez. İşaretlenmemiş kontrol kutuları
yapılacak iştir. Sonuç kaydı yalnız kaynak değişikliği ve doğrulama kanıtıyla
güncellenir.

**28 Ekim uygulama önceliği:** Mimari kapsam korunur; FPS hedefi için iş
sırası daraltılmıştır. ABI14 asenkron readback doğrulanmış işlev kontrol
noktasıdır. Kalan feature/async-upload göçünden önce ölçüm koşulları ve
Vulkan statik darboğazı ele alınacaktır:

1. AC + şarj boşalmıyor + düşük güç kapalı + **termal state0** her koşu
   öncesi/sonrası zorunlu. State1 ve bilinmeyen termal durum artık reddedilir.
   Önceki0→1 geçişi içeren deneyler performans kabulüne dahil edilmez;
   orijinal ham veriler korunur.
2. Güncel kaynak/binary sabitlenir. Statik/hareketli/Y-sort ve gerçek
   Scene/ECS yükleri ayrı raporlanır; kernel sonucu bütün renderer kazancı
   diye sunulmaz. Metal çok dokulu ilk gerilemesi, uzun eski/yeni ve aynı
   binary kontrolünün koşul denetimiyle birlikte değerlendirilir.
3. Vulkan'ın4K statik darboğazı CPU hazırlığı/submit/slot wait/GPU süreleriyle
   ayrılır. Önce senkronizasyon, render-target geçişi, GPU pipeline örtüşmesi
   ve draw yükü araştırılır. MoltenVK adı tek başına neden sayılmaz;
   shader doğruluğu veya OpenGL performansı hedef uğruna düşürülmez.
4. Darboğaza yönelik değişiklik paketi frozen sürümle eşleşmiş ölçülür.
   Ortalama, p99, görüntü ve her backend gerilemesi birlikte değerlendirilir.
   Karşılaştırma için sabit nominal koşullarda6 tur /10s +2s ısınma hedeflenir.
   Kazanç kanıtlanmazsa paket performans başarısı olarak kabul edilmez.
5. Sonra async upload/region, tam material/feature ve runtime göçü aşağıdaki
   bağımlılık sırasıyla sürer. Hiçbir ana aşama kabul kapıları atlanarak kapatılmaz.

## 1. Kararlaştırılan kapsam ve başarı tanımı

### 1.1. Ürün hedefi

Üretim odaklı bir 2D renderer yapılacak. Sprite, Y-sort, tilemap, parçacık,
dünya metni, UI, polygon/path, özel shader, normal haritası, yerel ışık,
gölge, ekran efektleri ve çoklu görünüm aynı sahnede birlikte çalışacak.
Tek bir özel öğe, geri kalan sahnenin hızlı çizim yolunu kapatmayacak.

Kapasite hedefi 1 milyon kayıtlı render öğesi ve ana görünümde 100 bin görünür
sprite/eşdeğeridir. Mantıksal metin öğeleri ile ürettikleri glyph/quad sayısı
ayrı sayılacak. Kayıtlı ama görünmeyen öğeler her kare yeniden paketlenmeyecek.
Görünümler dünya verisini paylaşacak; her görünüm için ayrı bir dünya kopyası
oluşturulmayacak.

Ana performans profili kullanıcı seçimiyle **4K / 60 FPS** oldu. 1080p / 240
ve 1440p / 144 alternatifleri ana kabul profili değildir. Daha düşük
çözünürlükler CPU darboğazını ayırmak ve eski ölçümlerle karşılaştırmak için
test matrisinde kalacak.

### 1.2. Backend ilkeleri

- Üç backend aynı sahne ve materyal anlamını sunacak.
- Aynı sonucu üretmek için aynı algoritmayı kullanmaları gerekmeyecek.
- OpenGL'in performansı düşürülerek diğer backendlere üstünlük sağlanmayacak.
- Ortak arayüz OpenGL 3.3 özellikleriyle sınırlandırılmayacak; gelişmiş işler
  için CPU/raster alternatifleriyle açık yetenek seviyeleri bulunacak.
- Mevcut taban korunacak: OpenGL 3.3 / macOS 4.1 Core, Vulkan 1.3 ve mevcut
  Metal destek tabanı. Daha yeni API özellikleri isteğe bağlı hızlandırmadır.
- Metal/Vulkan'ın OpenGL'e göre üstünlüğü ayrı raporlanacak. Önceki %25 hedefi
  ölçüm hedefi olarak kalacak; toplu ilerleme kabulünün yerine geçmeyecek.
- Vulkan > Metal sıralaması hedeflenebilir; bütün cihazlar için garanti
  değildir. macOS Vulkan sonuçları MoltenVK, native Vulkan sonuçları ayrı
  etiketlenecek.

### 1.3. Görüntü ve uyumluluk

- Eski projeler `LegacyColor` ve eski sıralama anlamlarıyla açılacak.
- Yeni projeler `LinearColor` profiliyle başlayacak.
- Performans için çözünürlük, ışık sayısı, gölge veya görüntü doğruluğu sessizce
  düşürülmeyecek.
- Mevcut Godot benzeri `.shader` dili ve sahne dosyaları adaptörle desteklenecek.
- Native script modülleri ABI kesiminde yeniden derlenecek; uyumsuz modül açık
  hatayla reddedilecek. Mevcut başlangıç ABI değeri 9'dur.
- Bütün değişikliklerin birleşik sonucu ölçülecek. Geliştirme sırasında
  hedefli testler yapılacak; her küçük optimizasyon için tam performans
  matrisinin tekrar çalıştırılması zorunlu olmayacak.

### 1.4. Bu sürüme dahil olmayan işler

3D renderer, ray tracing zorunluluğu, mesh shader zorunluluğu, tam SVG belge
tarayıcısı, web renderer ve işletim sistemi HDR ekran çıkışı bu planın
teslimat şartı değildir. Yeni altyapı bunları sonradan eklemeyi engellemeyecek.
GPU sorting, async compute, descriptor buffer ve Metal 4 gibi özellikler
isimleri nedeniyle etkinleştirilmeyecek; yetenek ve ölçüm gerektirecek.

## 2. Başlangıç durumu ve korunacak kanıtlar

### 2.1. Mevcut çalışma ağacı

Depoda önceki performans çalışmasından çok sayıda değiştirilmiş ve henüz
izlenmeyen dosya var. Bunlar kullanıcı çalışmasının parçasıdır. Toplu reset,
checkout veya temizleme yapılmayacak. Yeni kaynak değişiklikleri bu durumun
üzerine uygulanacak ve ayrıca kaydedilecek.

Uygulama başlangıcında şu kontrol noktası oluşturuldu:

`bench/results/2026-10-26-frontier/`

- `before-source.tar.gz`: başlangıçtaki motor, test, araç, editör ve uygulama
  kaynaklarının arşivi.
- `before-source-sha256.json`: arşivlenen kaynakların içerik özetleri.
- `before-git-status.txt`: başlangıç çalışma ağacı durumu.
- `MyEngineRenderBench-before`: varsa mevcut Release benchmark kopyası.
- `before-binary-sha256.txt`: kopyalanan binary'nin içerik özeti.

Bu kontrol noktasının hazırlanması, Aşama 0'ın veya yeni renderer'ın
tamamlandığı anlamına gelmez. Binary'nin kaynak manifestiyle eşleşmesi ilk
derlemede ayrıca doğrulanacak; yalnız aynı klasörde bulunması kanıt sayılmaz.

### 2.2. Önceki ölçümün sonucu

Önceki çalışma kullanıcı durdurmasıyla **462/504 koşuda**, **25/28 tam
sahne/çözünürlük grubunda** kaldı. Apple M4, Release, offscreen koşulları
kullanıldı. Vulkan MoltenVK üzerinden çalıştı.

| Backend | Genel FPS değişimi | %95 eşleşmiş aralık |
|---|---:|---:|
| OpenGL | +%0,86 | +%0,33 … +%1,17 |
| Metal | +%1,81 | +%1,47 … +%2,25 |
| Vulkan | +%0,69 | -%0,63 … +%1,48 |

Vulkan için genel kazanç kanıtlanmadı. Y-sort 50 bin / 720p örneğinde Metal
621 → 553 FPS, Vulkan 601 → 534 FPS geriledi. Paket hazırlama yaklaşık
0,13 → 0,32 ms oldu. GPU komut aralığı da Metal'de yaklaşık 0,48 → 1,16 ms,
Vulkan'da 0,56 → 1,18 ms arttı. Aktarım yaklaşık 2 MB/kare olarak kaldı.

182/182 görüntü kontrolü geçti; bunlar 60 karelik kontrol noktalarıydı.
Önceki pan120 karşı örneğinin çözüldüğünü kanıtlamıyor. Son Debug GPU
kontrolleri 33/33, üç backend ASAN/UBSAN kontrolleri 3/3, çekirdek kontrolleri
249/249 geçti. Bu sonuçlar yeni V2 kodunun doğrulanması olarak kullanılamaz.

Ayrıntılı kaynaklar:

- [Önceki durdurma kaydı](../bench/results/2026-10-26-render-performance/STOPPED.md)
- [Önceki devam kaydı](../bench/results/2026-10-26-render-performance/RESUME.md)
- [Mevcut renderer belgesi](RENDER.md)
- [Önceki performans yol haritası](RENDER_ROADMAP.md)

Yeni ölçümlerde hem başlangıçtaki güncel renderer hem de önceki optimizasyon
öncesi güvenilir referans tutulacak. Gerilemiş bir başlangıcı seçerek
iyileşme oranı olduğundan büyük gösterilmeyecek.

## 3. Sorun envanteri ve düzeltme karşılıkları

`Ölçülmüş`: kayıtlı deneyde görülmüş davranış. `Kod`: kaynakta görülen açık
veya risk; çalışma zamanında her durumda tetiklendiği iddia edilmez.
`Sınır`: mevcut özellik veya mimari kapasitesi. `Doğrulanacak`: özel tekrar
üretme testi gereken konu.

| Kimlik | Öncelik / kanıt | Sorun | Yapılacak değişiklik |
|---|---|---|---|
| F01 | P0 / Ölçülmüş | Y-sort canonical/index yolu CPU ve GPU maliyetini artırıyor. | Geometri, sıra ve binding değişikliklerini ayır; paralel hazırlık; değişmeyen indeks yüklemesini atla; kazanmayan GPU yolunda CPU/instance yolunu seç. |
| F02 | P0 / Kod | Shader, target ve buffer kimlikleri nesilsiz yuva numarası. | Tür güvenli, nesil ve sahip dönemi doğrulanan kaynak havuzları. |
| F03 | P0 / Kod | GL texture kimliği yerel ad; diğer backendlerde texture nesli 12 bit ile sarabiliyor. | Bütün backendlerde opak kimlik; eski kimlik tekrar geçerli olmayacak; taşma sessiz sarılmayacak. |
| F04 | P0 / Kod | Framebuffer ve önbelleklerde güncel global cihaz/pointer eşitliği sahiplik sayılıyor. | Cihaz dönemi ve bağlama ait sahiplik; eski cihaz kaynağı yeni cihazda kullanılamayacak. |
| F05 | P0 / Kod | Framebuffer önce eski kaynağı siliyor; resize başarısızlığı bildirmiyor. | Önce yeni kaynağı oluştur, başarıda değiştir; eski geçerli kaynağı koru; sonuç döndür. |
| F06 | P0 / Kod | Vulkan ordered-sprite descriptor aralığı cihaz sınırıyla denetlenmiyor. | Boyut/offset/çarpım kontrolü, sayfalama ve güvenli alternatif yol. |
| F07 | P0 / Kod | Kalıcı cihaz hatası geçici beginFrame başarısızlığıyla aynı ele alınıyor. | Açık frame sonuçları ve sınırlı kurtarma; sonsuz başarısız döngü yok. |
| F08 | P0 / Kod | Görüntü raporu eksik karşılaştırma kümesini kabul edebilir. | Beklenen tam anahtar kümesi; eksik/fazla/tekrar kayıt reddi. |
| F09 | P1 / Kod | Tek özel bileşen bütün kök sprite hızlı yolunu kapatıyor. | Yerel uyumsuz aralıklar; türden bağımsız çizim öğeleri. |
| F10 | P1 / Kod | Topoloji değişimi büyük önbellekleri topluca kurduruyor. | Kararlı öğe kimlikleri ve artımlı ekleme/silme/taşıma. |
| F11 | P1 / Kod | Snapshot, quad, transform/appearance ve paket kopyaları çoğalıyor. | Tek kalıcı veri kaynağı, değişen sayfa sürümleri ve kompakt görünüm listeleri. |
| F12 | P1 / Kod | Küresel renderer/postprocess durumu ve render sırasında ECS yazımı. | Context, değişmez snapshot, görünüm başına durum; salt okunur çizim. |
| F13 | P1 / Kod | Vulkan ordered descriptor setleri her çizimde tekrar yazılıyor. | Fiziksel buffer sürümü ve aralığına bağlı binding cache. |
| F14 | P1 / Kod | Upload/hot reload yollarında genel kuyruk/cihaz beklemeleri. | Asenkron aktarım, ticket, completion tabanlı emeklilik. |
| F15 | P1 / Sınır | Materyal/texture kapasitesi ve özellik desteği hızlı yollara göre değişiyor. | Ortak materyal anlamı, yeteneğe göre texture tablo/array/atlas uygulaması. |
| F16 | P1 / Kod | Shader yerleşimleri/kodları tekrarlanıyor; render sırasında derleme var. | Ortak shader kaynağı, reflection, offline cook, pipeline ön ısıtma. |
| F17 | P1 / Sınır | Renk uzayı ve alpha sözleşmesi açık değil. | LegacyColor ve LinearColor; renk/veri dokusu ayrımı ve tek çıkış dönüşümü. |
| F18 | P1 / Sınır | 32 ışık üzerindeki görünür ışıklar eleniyor. | Değişken uzunluklu tile ışık listeleri; taşmada kayıpsız yol. |
| F19 | P1 / Kod | Gölge satırları değişmeyen durumda da hesaplanıp tam yükleniyor. | Işık/engelleyici revizyonları, uzamsal indeks ve bölgesel atlas güncellemesi. |
| F20 | P1 / Kod | Tilemap hash taraması ve dünya koordinatlı geometri taşıma maliyeti. | Yerel geometri, chunk revizyonu ve ayrı model dönüşümü. |
| F21 | P1 / Doğrulanacak | Tilemap/gölge dönüşümleri genel affine dönüşümde sınırlı. | Ortak dönüşüm ve bounds sözleşmesi; negatif/nonuniform ölçek testleri. |
| F22 | P1 / Kod | SubViewport adları global; aynı/önceki kare bağımlılığı örtük. | Kararlı ViewId, render graph ve açık history kenarları. |
| F23 | P1 / Sınır | Kod noktası/kerning çizimi shaping, bidi ve fallback zinciri sağlamıyor. | HarfBuzz + ICU + FreeType; glyph-run/layout cache. |
| F24 | P1 / Kod | UI layout ve metin hazırlığı tekrarlanıyor; font atlası tam yükleniyor. | Retained UI, artımlı invalidation, sayfalı atlas ve region upload. |
| F25 | P1 / Sınır | Genel path, karma clip/mask ve coverage AA sistemi yok. | Path2D, tessellation, coverage/mask sistemi. |
| F26 | P1 / Sınır | Bellek, pass maliyeti, kuyruk gecikmesi ve cihaz matrisi eksik. | Ortak profiler, byte bütçeleri, gerçek replay ve platform doğrulaması. |
| F27 | P0 / Tekrar üretildi | Y-sort kapalı CPU çizimleri transform/appearance değişikliklerini tüketince, yeniden açılan GPU canonical yolu yalnız o epoch'u kontrol edip önceki değişiklikleri kaçırıyor. | Her representation kendi son materialization epoch'undan sonraki bütün değişiklikleri yakalayacak; dormant geçiş testi eklenecek. |
| F28 | P0 / Tekrar üretildi | Vulkan FP16 renk aritmetiği, yeni karma alpha/mesh paket sınırlarında doğrudan referanstan 1/255 ayrılıyor; FP32 aynı testi geçiriyor. | Kesin görüntü eşitliği varsayılanında FP32; FP16 yalnız açık deney. Farkı tolerans artırarak kabul etme. |
| F29 | P0 / Tekrar üretildi ve düzeltildi | Yeni snapshot paketlerinin boş texture yuvaları Metal'de sampler validation hatası, Vulkan'da 146/255 fark üretti. | Context'in sahip olduğu beyaz texture ile bütün yuvaları doldur; bütün backendlerde karma mesh/clip golden'ı. |

Font atlası yeniden boyutlanırken mevcut kodda `Renderer2D::flush()` zaten
var; eksik flush hatası varmış gibi yeniden düzeltme yapılmayacak. Mevcut
Vulkan allocator, dirty journal, GPU culling ve shader çeviri altyapıları
da yok sayılmayacak; doğru parçaları yeniden kullanılacak.

## 4. Hedef mimari ve veri akışı

```mermaid
flowchart TD
    ECS[Scene / ECS / eski immediate API] --> Adapter[Uyumluluk adaptörleri]
    Adapter --> Delta[SceneDelta / değişiklik aktarımı]
    Delta --> World[RenderWorld: kalıcı SoA verisi]
    World --> Snapshot[FrameSnapshot: değişmez sayfa sürümleri]
    Snapshot --> Views[RenderView: görünürlük ve kararlı sıra]
    Views --> Graph[RenderGraph: kaynaklar ve pass bağımlılıkları]
    Graph --> Plan[CompiledRenderPlan / yetenek seçimi]
    Plan --> GL[OpenGL yürütücüsü]
    Plan --> Metal[Metal yürütücüsü]
    Plan --> Vulkan[Vulkan yürütücüsü]
    GL --> Complete[Completion / retirement / ölçümler]
    Metal --> Complete
    Vulkan --> Complete
```

### 4.1. Katman sorumlulukları

- **ECS adaptörü:** sahneyi okur, değişiklikleri ve interpolasyon sonucunu
  aktarır; RHI komutu göndermez.
- **RenderWorld:** dünya öğelerinin son bilinen durumunu ve revizyonlarını
  saklar; görünüme özel liste veya GPU komut tamponu saklamaz.
- **Snapshot:** bir karenin tutarlı veri sürümünü sabitler; ECS adresi tutmaz.
- **Görünüm hazırlığı:** konservatif bounds, görünürlük ve sıralama üretir;
  dünya verisini değiştirmez.
- **Renderer algoritmaları:** ışık, gölge, materyal gruplama, UI, postprocess
  ve CPU/GPU iş seçimlerini yapar.
- **Render graph:** kaynak kullanımı, sıra, ömür ve history ilişkilerini
  derler; sahneye veya Godot benzeri shader sözdizimine bağımlı değildir.
- **Backend:** kaynak/komut işlemlerini uygular; bloom veya sprite politikası
  gibi üst düzey algoritmaları ortak RHI arayüzüne yerleştirmez.

### 4.2. İş parçacığı modeli

ECS değişiklikleri ana iş parçacığında birleştirilir. Worker işleri ECS'ye
dağınık yazmak yerine kendi sonuçlarını üretir; mevcut bildirim kancaları
birleştirme sonrasında çağrılır. RenderWorld değişiklik aktarımı bu noktadan
sonra yapılır.

CPU extract, bounds, layout, sıralama ve paket hazırlığı iş sistemiyle
bölünebilir. Backend komutlarını kaydeden iş parçacığı context sahibidir.
OpenGL context'i aynı anda yalnız bu iş parçacığında kullanılabilir. Native
paralel kayıt ancak ilgili backend desteği ve ölçüm kazancı varsa açılır.

Snapshot sayfaları, onları kullanan CPU işleri ve GPU kareleri tamamlanana
kadar yaşar. Bütün dünya her kare kopyalanmaz; değişen sayfalar sürümlenir.
Thread'ler render sırasında kaynak havuzu veya scene component pointer'ı
üzerinden kilitsiz ortak değişiklik yapamaz.

## 5. Public API ve sahiplik sözleşmeleri

Bu bölümdeki isimler hedef arayüz isimleridir; şu an depoda var oldukları
iddia edilmez. Uygulama sırasında mevcut isimlerle çakışmayacak `RenderV2`
ad alanı kullanılacak.

### 5.1. Temel arayüzler

| Arayüz | Görev ve sözleşme |
|---|---|
| `RendererContext` | Bir cihaz dönemi, kaynak havuzları, kare kuyrukları, seçenekler, cache ve profiler'ın sahibi. Yıkımda yeni iş kabulünü durdurur ve kaynakları doğru completion ile bırakır. |
| `RenderWorld` | Kararlı render öğeleri, SoA sayfaları, değişiklik revizyonları ve uzamsal indeks. Sahneye ait servis tarafından sahiplenilir. |
| `FrameSnapshot` | Dünya revizyonu, interpolasyon zamanı, değişmez sayfa referansları ve kaynak sürümlerini tutar. Kayıt süresince değiştirilemez. |
| `RenderView` | Kararlı kimlik, kamera, viewport, clip, hedef, katman maskesi, renk profili ve efekt ayarları. Dünya kopyası değildir. |
| `RenderGraph` | Import edilmiş/kalıcı/geçici/history kaynaklar ve pass kullanımları. Başarıyla derlenmeden yürütülmez. |
| `RendererCapabilities` | Gerçek cihaz limitleri, desteklenen formatlar ve kullanılabilir yürütme yolları. API adına bakarak özellik varsaymaz. |

Yardımcı arayüzler `SceneDelta`, typed kaynak kimlikleri, `MaterialDesc`,
`PipelineKey`, `UploadTicket`, `ReadbackTicket`, `CompletionToken` ve
`CompiledRenderPlan` olacak. Bunlar ana arayüzlerin veri sözleşmeleridir;
birbirinden bağımsız yeni küresel sistemler oluşturmayacak.

### 5.2. Kimlikler

Yeni CPU kaynak kimlikleri tür parametreli olacak ve sahip dönemi, yuva,
nesil bilgisi taşıyacak. Texture kimliği shader veya buffer yerine
geçirilemeyecek. GPU'ya bu geniş kimlikler taşınmayacak; doğrulanmış kompakt
tablo indeksleri kullanılacak.

- Sahip dönemi context/world yeniden oluşturulunca değişir.
- Silinen yuvanın nesli tekrar kullanımdan önce artar.
- Nesil taşmasında yuva emekli edilir; eski kimlik yeniden geçerli olmaz.
- Varsayılan/boş kaynak açık sentinel'dır; yanlış kimlik backbuffer'a sessiz
  bağlanma anlamına gelmez.
- Eski 32 bit API adaptörü, kimlikleri kendi doğrulanmış tablosuyla yeni
  kimliklere çevirir. Eski opak kimlikler tekrar atanmaz; sayaç tükenirse
  oluşturma açık hata verir.
- Yerel GL/Metal/Vulkan nesnesine yalnız native interop arayüzünden erişilir.
  Dış kod public texture kimliğini doğrudan `GLuint` kabul edemez.

### 5.3. Kare ve hata sonuçları

Kare başlangıcı `Ready`, `TemporarilyUnavailable`, `RecreateRequired`,
`DeviceLost` veya `Fatal` sonucu döndürecek. Yalnız `Ready` için çizim ve
`endFrame` çağrılır. Pencerenin küçültülmesi cihaz kaybı değildir.

Resize/swapchain yeniden oluşturma eski geçerli offscreen kaynakları
gereksiz yere bozmayacak. Cihaz kaybında yeni iş durdurulacak, context dönemi
geçersizleşecek ve CPU asset tanımlarından tek kontrollü yeniden oluşturma
denenecek. Aynı hata tekrar ederse renderer açık başarısız sonuçla duracak;
sonsuz retry veya sessiz backend değiştirme olmayacak.

Completion token cihaz dönemi, kuyruk ve seri bilgisine bağlıdır. Birden
fazla kuyruk kullanan kaynak bütün kullanımları tamamlanmadan emekli edilmez.
Farklı kuyrukların seri numaraları doğrudan karşılaştırılmaz.

### 5.4. Kaynak oluşturma ve yenileme

Yeni kaynak tamamen oluşturulup doğrulandıktan sonra eski kaynakla yer
değiştirir. Başarısız create/resize/replace eski geçerli kaynağı korur ve
hatayı çağırana döndürür. Shader hot reload başarısızlığında son çalışan
sürüm korunur; ilk yükleme başarısızsa açık hata materyali kullanılır.

Boyut × stride, mip boyutu, offset + length ve kapasite büyütme hesapları
taşma denetimli yapılır. Sıfır uzunluk no-op olabilir; geçersiz aralık sessiz
kırpılmaz. Gerekli donanım sınırları oluşturma ve bağlama sırasında kontrol
edilir.

## 6. RenderWorld, değişiklikler ve kararlı sıralama

### 6.1. Veri düzeni

Transform, görünüm/UV/renk, materyal, bounds, sıralama ve topoloji verileri
ayrı SoA sayfalarında tutulacak. Statik veriler her kare tekrar yazılmayacak.
Dirty durumları en az transform, appearance, material, bounds, order,
visibility, topology, shadow ve UI layout ayrımını yapacak.

Materyal değişimi yalnız görünüm verisi değildir; binding ve paket sınırını
etkileyebilir. Transform değişimi her zaman order değişimi değildir. Y-sort
anahtarı aynı kaldığında veya yeniden sıralama aynı indeks dizisini
ürettiğinde order buffer tekrar yüklenmez.

Kayıtlı öğelerin ekleme/silme işlemleri boş yuva listesi ve kararlı kimlikle
artımlı yürütülür. Tek öğenin eklenmesi bütün dünya veya katman önbelleğini
silmez. Sıkıştırma yalnız açık bakım işidir; dış kimlikler değişmez.

### 6.2. Mevcut bildirimlerin kullanılması

`Engine/Scene/RenderChanges.*` kaldırılıp tekrar yazılmayacak. Script, fizik,
tween ve animasyon kancaları yeni dirty alanlarına uyarlanacak.

Eski API'den doğrudan component yazan kod için `Compatibility` taraması
korunacak. `Tracked` mod bildirim sözleşmesini gerektirir. Debug'da
bildirimsiz değişiklik algılanırsa tanı yazılır ve ilgili öğe uyumluluk
moduna döner. Bir öğenin ihlali bütün sahneyi pahalı moda geçirmez.

V2'nin performans testleri hangi güncelleme modunu kullandığını kaydedecek.
Eski referans Compatibility iken yeni sürümü açıklamadan Tracked ile
karşılaştırarak kazanç üretilmeyecek.

### 6.3. Sıralama anlamı

Sıralama alanı canvas/hiyerarşi kurallarını tanımlar. Anahtar; alan, katman,
Z/Y sırası ve kararlı ekleme sırasından oluşur. NaN, eşit Y, negatif sıfır ve
uç değerler için belirli sonuç üretilecek. Geçersiz bounds tanısı çizimi
güvensiz biçimde elemek yerine konservatif görünür kabul edecek.

Legacy adaptör mevcut tilemap → sprite/parçacık → dünya metni gibi alt
sıralama kurallarını açık alanlara çevirir. Yeni projeler tek öğe modelini
kullanabilir. Clip, ekran okuma, blend veya hedef değişimi sıralama bariyeridir.

Alpha çizimleri texture adına göre yeniden sıralanmaz. Batching yalnız
uyumlu komşu aralıkları birleştirir. GPU stable radix sort eklenirse aynı
tie-break ve alan kurallarını CPU referansıyla birebir uygular; sonuç için
CPU readback yapılmaz.

### 6.4. Görünürlük

Önce chunk/BVH düzeyinde kaba test, sonra gerekli öğelerde konservatif
AABB testi yapılır. Değişen bounds artımlı refit edilir. Görünümler kendi
görünür indeks listelerini üretir.

GPU stable compaction büyük ve uygun işlerde kullanılır. Yoğun sahnede
raster clipping, seyrek sahnede CPU listeleme veya GPU compaction seçimi
gerçek maliyet profiliyle belirlenir. Sabit sahne adı, benchmark özel durumu
veya yalnız API adına göre seçim yapılmaz.

Özel vertex shader yer değiştirme sınırı bildirebilir. Bildirmiyorsa öğe
cull edilmez. Parçacık sistemi ve path için bounds üreten bileşen çizimle
aynı dönüşüm uzayını kullanır.

## 7. Paketleme ve Y-sort gerilemesinin düzeltilmesi

Bu iş eski renderer'da da yeni renderer'da da korunması gereken bir
performans düzeltmesidir. Önce ölçülmüş karşı örnek yeniden üretilecek.

1. `SpritePackets::RootCache` içinde geometrinin değişmesiyle order içeriğinin
   değişmesi ayrılacak. Mevcut `layer.changed` tek başına indeks upload nedeni
   olmayacak.
2. Canonical transform ve appearance hazırlığı iş parçaları arasında
   bölünecek. Worker'lar ortak `vector::push_back` kullanmayacak; kendi dirty
   aralıklarını üretip sıralı birleştirecek.
3. Packet bounds ile indeks kodları ayrı güncellenecek. Hareket olduğunda
   bounds yenilenebilir; sıra/kod aynıysa indeks verisi korunacak.
4. Canonical veriler kaynak boyutu sınırına göre sayfalanacak. Paket indeksleri
   sayfa tabanına göre doğrulanacak; bütün dünyayı `VK_WHOLE_SIZE` ile bağlamak
   varsayılan olmayacak.
5. Vulkan ordered descriptor cache anahtarı fiziksel buffer kimliği,
   fiziksel sürüm, offset ve range içerecek. Uçuştaki descriptor değiştirilmez.
6. CPU instance paketleme ile GPU vertex pulling ayrı ölçülecek. GPU yolu
   kaybediyorsa otomatik profil o iş sınıfında CPU/instance yolunu kullanacak.
7. Geçişte görünüm farkı, bozuk indeks veya cache isabeti varmış gibi yanlış
   sayaç üretimi olmayacak. Zorla CPU ve zorla GPU seçenekleri tanı/test için
   kalacak.

Canonical stream'lerin dirty kontrolü yalnız `record.epoch == currentEpoch`
olamaz. CPU-only görünüm veya kapalı Y-sort ara karelerde değişiklikleri
tüketebilir. Kontrol, `record.epoch > lastMaterializedEpoch` üzerinden
yapılacak. Gelecekte otomatik CPU/GPU yol değişimi eklenirken packet CPU
temsilinin de kendi son hazırlık epoch'u tutulacak; yalnız canonical tarafı
güncellemek simetrik geçiş hatasını önlemez.

Çıkış koşulu: ysort-50000 720p/1080p gerilemesi düzelmiş olacak; değişmeyen
sırada indeks upload baytı sıfır olacak; sıra gerçekten değiştiğinde doğru
upload yapılacak; saydam piksel sonucu referansla aynı olacak.

## 8. Backend uygulama ayrıntıları

### 8.1. OpenGL

OpenGL 3.3 / macOS 4.1 Core doğruluk ve özellik bakımından tam backend olacak.
Compute veya SSBO zorunlu tutulmayacak. CPU görünürlük/sıralama, instancing,
texture buffer, texture array ve sınırlı texture tabloları temel yolu sağlar.

- Buffer streaming için mevcut range upload, orphaning ve fence yolları
  ölçülerek korunur. Persistent mapping yalnız ilgili uzantı varsa açılır.
- Işık verisi ve CPU tile listeleri texture buffer/integer texture üzerinden
  okunur; gerçek format ve boyut limitleri denetlenir.
- Kaynak opak kimlikleri yerel GL adlarına çevrilir. Dış native çizimden
  sonra state cache açıkça geçersizleştirilir.
- FBO oluşturma başarısızlığında eski hedef korunur. Stencil/mask ve resolve
  kaynakları graph tarafından açık kullanımlarla yönetilir.
- Modern GL uzantıları desteklenebilir; macOS yolu çalışmadan GL4.5/4.6
  özellikleri ortak kodda varsayılmaz.

### 8.2. Vulkan

- Mevcut buffer suballocation yaklaşımı geliştirilecek; alignment,
  dedicated-allocation gereksinimleri ve noncoherent flush/invalidate kuralları
  denetlenecek.
- Unified-memory cihazlarda uygun mapped yol, discrete cihazlarda
  device-local + staging yolu kullanılacak; zorlanmış iki yol da test edilecek.
- Descriptor set cache, kaynak emekliliği ve frame-local allocator aynı
  completion modeline bağlanacak. Descriptor indexing yalnız tüm gerekli
  feature ve limitler sağlandığında kullanılacak.
- `maxStorageBufferRange`, sampled-image/sampler limitleri, uniform aralıkları,
  alignment ve draw/dispatch limitleri yetenek tablosunda bulunacak.
- Barrier stage/access/layout bilgileri gerçek üretici-tüketici ilişkisini
  gösterecek. Genel `ALL_COMMANDS` bariyeri performans çözümü sayılmayacak.
- Mevcut pipeline cache sürümlenecek; anahtar shader içeriği, compiler sürümü,
  cihaz/driver, format ve varyantları kapsayacak.
- Hot reload pipeline silme işi completion kuyruğuna aktarılacak; pipeline
  başına `vkDeviceWaitIdle` kullanılmayacak.
- Async compute ve transfer queue yalnız graph'ta bağımsız iş ve ölçülmüş
  kazanç varsa açılacak. MoltenVK synchronous/async submit sonucu native
  Vulkan'a genellenmeyecek.

### 8.3. Metal

- Shared/private storage seçimi cihaz ailesi ve aktarım modeline göre yapılır.
- Argument buffer tier, texture table kapasitesi ve `maxBufferLength`
  sorgulanır. Dolaylı erişilen kaynakların residency/useResource bildirimleri
  eksiksiz yapılır.
- Heap aliasing yalnız graph ömrü ve GPU tamamlanma koşulları uygunsa açılır.
- Tracked/untracked kaynaklar için gerekli fence/event ilişkileri açık
  üretilir; otomatik hazard tracking bütün erişimleri kapsıyor varsayılmaz.
- Render pass load/store ve memoryless uygunluğu gerçek kullanım üzerinden
  seçilir. Tile tabanlı donanımda gereksiz ara hedef store/load azaltılır.
- Komut tamamlanma callback'i CPU kaynaklarını güvenli bırakır; render
  thread'inde her aktarım için `waitUntilCompleted` yapılmaz.
- Metal 4 yolu isteğe bağlı genişleme olarak kalır; mevcut Metal tabanı
  korunur ve aynı testleri geçer.

## 9. Render graph ve çoklu görünüm

### 9.1. Kaynak ve pass modeli

Kaynaklar import edilmiş dış kaynak, kalıcı renderer kaynağı, geçici kaynak
ve history kaynağı olarak ayrılır. Her pass okuduğu/yazdığı buffer aralığını
veya texture mip/layer alt kaynağını bildirir. Salt okuma ve yazma çakışmaları
bağımlılık oluşturur.

Derleyici tanımsız okuma, uyumsuz kullanım/format, aynı kaynak üzerinde
bildirilmemiş feedback, geçersiz view ve döngüleri yakalar. Derleme hatasında
kısmi graph yürütülmez. Pass adı ve kaynak adı hata raporunda gösterilir.

Geçici kaynak aliasing'i yalnız ömürlerin GPU yürütmesinde de çakışmadığı
kanıtlandığında yapılır. Aynı karede son kullanım yeterli değildir; diğer
uçuştaki kareler ve kuyruklar da hesaba katılır. Graph statik yapısı ve
parametreleri değişmediyse derlenmiş plan cache'ten kullanılabilir.

### 9.2. Tipik pass sırası

Kaynak hazırlama/upload → kaba görünürlük → sıralama/compaction → gölge
güncellemeleri → tile ışık listeleri → dünya çizimi → gerekli ekran
kopyaları/özel efektler → bloom/renk birleşimi → UI/overlay → readback isteği
→ present. Gerçek sıra bağımlılıklarla belirlenir; her sahnede bütün pass'ler
çalıştırılmaz.

UI'nin efekt öncesi veya sonrası olması açık ayardır. Legacy adaptör mevcut
davranışı korur. Overlay sahnelerinin alttaki sahneyi yanlışlıkla temizlemesi
veya ekran kopyasını yanlış anda alması engellenir.

### 9.3. Çoklu görünüm ve feedback

ViewId sahne etiketi veya component adresi değildir. Aynı isimli iki sahne
birbirinin texture kaydını ezemez. Kullanıcıya görünen `viewport:isim`
bağlantısı sahne kapsamındaki ViewId'ye çözülür.

Aynı karede başka görünüm çıktısı okuyan görünüm graph kenarı oluşturur.
Önceki kareyi okumak ayrı history kenarıdır ve ping-pong kaynak sürümleriyle
uygulanır. Aynı kare döngüsü otomatik kenar kesmeyle çözülmez; açık hata verir
ve kullanıcı feedback için previous-frame seçer. Legacy davranışın önceki
kare okumaları adaptörde açık history bağımlılığına çevrilir.

Resize veya başarısız yeniden oluşturma, son geçerli görünüm çıktısını
hemen silmez. Once/Disabled güncelleme kipleri, görünüm maskeleri, şeffaf
arka plan ve iç içe örnekleme test edilir. Mevcut component'lere render
sırasında textureID yazmak yerine çözülmüş view binding'i kullanılır.

## 10. Materyal, shader ve texture sistemi

### 10.1. Ortak shader hattı

Mevcut glslang → SPIR-V → SPIRV-Cross hattı kullanılacak. Hazır batch, mesh,
ışık ve postprocess shader'ları ortak kaynak/şablon sistemine alınacak.
CPU struct'ları ve shader binding yerleşimleri reflection'dan üretilecek;
elle tekrarlanan offset listeleri tek kaynak haline getirilecek.

`.shader` front-end mevcut dil alt kümesini koruyacak. Metadata ve hook
işlemleri lexer/AST ile yapılacak; yorum veya benzer isimli identifier'ı
yanlış değiştiren regex dönüşümleri kullanılmayacak. GLSL semantik derlemesi
glslang'ın sorumluluğunda kalacak.

Varyant anahtarı yalnız gerekli farkları içerir: shader içeriği, vertex veri
yolu, hedef format, blend/alpha, renk profili, lighting/normal, text/coverage,
clip ve texture erişim seviyesi. Görülen her feature kombinasyonu önceden
tam çapraz çarpımla derlenmez; kullanılan varyantlar cook/ön ısıtma listesine
alınır. Cache anahtarı compiler sürümlerini de kapsar.

### 10.2. Derleme ve hot reload

Dağıtılan projede shader cook çıktıları bulunacak; runtime compiler
bulunmaması özel materyalin sessizce varsayılan shader'a dönmesine neden
olmayacak. Eksik cook ilk yüklemede açık hata materyali ve tanı üretir.

Dosya okuma, parse, SPIR-V üretimi ve izin verilen backend hazırlığı worker
işi olabilir. Pipeline yayınlama güvenli frame sınırında atomik yapılır.
Yeni sürüm başarısızsa eski sürüm kullanılmaya devam eder. GPU'nun kullandığı
pipeline/descriptor/buffer değiştirilmeyip sürümlenir.

### 10.3. Texture ve sampler

Texture tanımı format, renk anlamı, alpha anlamı, boyut, mip zinciri ve
kullanım bayraklarını açık taşıyacak. Texture nesnesi ile sampler ayrılacak.
Renk, normal, maske ve veri dokuları aynı gamma dönüşümünden geçmeyecek.

Backend uygun olduğunda descriptor indexing veya argument buffer kullanır.
GL tabanı uyumlu boyut/format/mip gruplarında texture array, uygun varlıkta
atlas, kalan durumda sınırlı tablo kullanır. Array katman sınırı ve atlas
kenar/mip padding'i denetlenir. Repeat/mirror davranışı atlas yüzünden
değiştirilemez; gerekirse öğe atlas dışı yola alınır.

Region upload API'si mip, origin, extent, row pitch ve veri uzunluğu taşır.
R8 coverage ve RGBA8/RGBA16F kullanımları ayrı doğrulanır. Kısmi mip
güncellemesi alt seviyeleri geçersiz bırakıyorsa gerekli mip üretimi graph'a
eklenir. Readback ticket sonucunda origin/format açık olur; eski screenshot
API'si alt satır önce RGBA8 sözleşmesini korur.

## 11. Renk, alpha, HDR ve efekt sözleşmesi

### 11.1. LegacyColor

Mevcut UNORM/gamma benzeri hesap ve blend davranışı korunur. Bu profilde
optimizasyon aynı backendin referans görüntüsünü değiştiremez. Önceki 1/255
farkları nedeniyle reddedilen Vulkan varyantları yeni kontrol olmadan tekrar
varsayılan yapılmaz. Test toleransı optimizasyonu geçirmek için gevşetilmez.

### 11.2. LinearColor

- Renk asset'i `ColorSRGB`, normal/veri asset'i `LinearData` olarak işaretlenir.
- RGB örnekleme doğrusal uzaya çözülür; alpha'ya gamma uygulanmaz.
- Straight-alpha görüntü doğrusal RGB elde edildikten sonra premultiply
  edilir. Materyal çıktısı ve compositor premultiplied-alpha sözleşmesi taşır.
- Editörde renk olarak tanımlı tint/renk uniform'u doğrusal değere çevrilir;
  genel vec4 veri parametresi renk kabul edilmez.
- Işık ve bloom HDR gerekiyorsa RGBA16F doğrusal hedefte hesaplanır.
- Son SDR hedefe aktarımda çıkış dönüşümü bir kez yapılır.
- Varsayılan exposure 0'dır. Yeni profilin temel SDR ton eşleme davranışı
  clamp'tir; filmik görünüm bu geçişte sessizce eklenmez.

Premultiplication, Multiply/Add/Subtract blend, şeffaf kenar, emissive ve
normal haritası etkileşimleri ayrı referans testlerine sahip olacak. MSAA
gerektiren hedeflerde format/örnek sayısı/resolve graph'ta açık tutulacak;
varsayılan dünya çizimi 1×, UI/path AA coverage tabanlıdır.

### 11.3. Postprocess

Bloom, renk ayarı, vignette ve ekran okuyan custom materyaller graph pass'i
olacak. Mevcut efekt ayarları adaptörle taşınacak. Renk profilleri kendi
doğru eşik ve çalışma uzayını kullanacak. Compute bloom birleşimi ancak
doğruluk ve p95/p99 kazancı gösterirse açılacak; mevcut reddedilmiş fused
sonucu kendiliğinden kabul edilmiş sayılmayacak.

## 12. Işıklar ve gölgeler

### 12.1. Aydınlatma yolu

Saydam nesne sırasını koruyan tiled Forward+ kullanılacak. Tam deferred
renderer zorunlu yapılmayacak. Her görünüm kendi ışık listelerini üretir;
aynı ışığın veri kaydı dünyada paylaşılabilir.

Kapasite testi en az **512 görünür yerel ışık** ve **64 gölge üreten ışık**
içerir. Bunlar sabit shader dizi üst sınırı değildir. Tile listesi değişken
uzunluktadır; taşma sayacı ve kapasite büyütme/sayfalama bulunur. Görünür
ışığı kameraya uzak diye sessizce silmek kaldırılır.

OpenGL tabanında CPU binning ve texture buffer/integer texture listeleri
kullanılır. Vulkan/Metal'de uygun compute yolu eklenir. CPU ve GPU yolları
aynı ışık maskesi, falloff, normal, unshaded ve alpha sonucunu üretir.

512 ışığın bütün ekran pikselleri üzerinde üst üste binmesi doğruluk stres
testidir; bu en kötü durumun da 4K/60 garantisi olduğu varsayılmaz. Performans
referansında ışık örtüşme dağılımı fixture içinde sabitlenir ve raporlanır.

### 12.2. Gölge yolu

Başlangıçta mevcut 2D açısal gölge modeli korunup ölçeklenir. Işık ve
engelleyiciler kararlı kimlik ve revizyon taşır. Engelleyici segmentleri
uzamsal indekste saklanır; her ışık bütün dünya segmentlerini dolaşmaz.

Gölge cache anahtarı ışık dönüşümü/parametresi, etkileyen engelleyici
revizyonları, katman maskesi ve kalite ayarıdır. Değişmeyen gölge tekrar
üretilmez. Atlas satırı/bölgesi generation taşır; LRU yalnız GPU ve cache
kullanımı bitmiş bölgeleri geri alır. Aktarım yalnız değişen bölgedir.

Aktif ışığın geçerli gölgesi bellek baskısında sessizce kapatılmaz. Kapasite
büyütme veya kayıpsız daha yavaş yol kullanılır; yapılandırılmış bütçenin
aşılması açık sonuç üretir. Hareketli ışık/engelleyici güncellemesi sonraki
kareye sessizce ertelenerek stale gölge oluşturulmaz.

## 13. Tilemap, geometri ve parçacıklar

Tilemap chunk geometrisi yerel uzayda kalır; ayrı model dönüşümü dünya
konumu ve aydınlatma koordinatlarını üretir. Taşıma/döndürme/ölçekleme
geometriyi yeniden yükletmez. Aynı dönüşüm çizim, bounds ve occluder için
kullanılır.

Chunk değişikliği tile revision ile izlenir. Tracked API bir hücre yazınca
ilgili chunk ve gerekli komşu autotile chunk'ları kirlenir. Eski doğrudan
`tiles[]` yazımı uyumluluk hash taramasıyla yakalanır. Animasyonlu tile
değişimi yalnız ilgili chunk/material/frame verisini etkiler.

Parçacıklar ortak render öğeleri ve materyaller üzerinden çizilir. Mevcut
CPU simülasyon referansı korunur. GPU parçacık simülasyonu yalnız destekli
backend ve açık seçenekle kullanılır; deterministik replay testleri CPU
referansında çalışır. GPU yolunda bounds ve görünürlük konservatif olmalı,
sonuç için her kare CPU readback gerekmemelidir.

Polygon/line geometri cache'i component adresine değil kimlik/revizyona
bağlanır. Büyük mesh'ler kapasite sınırına göre bölünür; 65 bin vertex gibi
sınırlar veri kaybına yol açmaz. Özel materyal ve normal haritası kullanan
geometri diğer öğelerin batching'ini küresel olarak kapatmaz.

## 14. Metin, UI ve vektör

### 14.1. Metin hazırlama

Bağımlılıklar HarfBuzz, FreeType, ICU ve msdfgen olacak. Sürümler build
manifestinde sabitlenecek; desteklenen platformların build/package yollarına
eklenecek. Gerekli kütüphanenin eksikliği özellik testinde skip veya sessiz
düşük kaliteli alternatif sayılmayacak.

Akış: UTF-8 doğrulama → paragraf/bidi çözümleme → script/dil/font koşuları →
grapheme güvenli fallback → HarfBuzz shaping → satır kırma/ölçme ve gerekli
yeniden şekillendirme → glyph-run yerleşimi → atlas referansları.

HarfBuzz paragraf layout, satır kırma veya bidi motoru kabul edilmeyecek;
bunlar ICU ve layout katmanının sorumluluğudur. Fallback yalnız tek kod
noktasıyla seçilmez; birleşik işaret ve ZWJ kümeleri bölünmeyecek. Metin
seçimi/caret bilgisi Unicode cluster konumlarına bağlı olacak.

Layout cache anahtarı metin içeriği, font zinciri/sürümü, dil/yön,
ölçü/özellikler, wrap genişliği, DPI ve stil revizyonunu içerir. Sadece
transform değişimi shaping'i tekrar çalıştırmaz. RichText parse sonucu ve
auto-fit ölçümleri paylaşılır.

### 14.2. Glyph atlası

Küçük ekran metninde FreeType coverage, ölçeklenen metinde msdfgen MSDF,
bitmap renkli glyph'lerde RGBA atlas kullanılır. TTF/OTF ve bitmap renkli
glyph yolu kapsamdadır; tam SVG-in-font çizim motoru bu sürüme dahil değildir.

Atlas sayfaları sabit kapasitelidir; büyüyen tek bir atlas bütün eski UV'leri
değiştirmez. Anahtar font yüzü/sürümü, glyph ID, üretim modu ve gerekli
ölçü parametreleridir. Bölgesel upload yapılır. Glyph işi worker'da hazırlanır;
GPU'ya yayınlama frame güvenli noktada yapılır.

Aktif glyph sayfası uçuştaki kareden önce geri alınmaz. Cache tahliyesi
nesil/revizyonu geçersizleştirir. Benchmark asset ve glyph ön yüklemesini
tamamlar; runtime yeni glyph miss gecikmesi ayrı streaming testinde ölçülür.
Eksik font/glyph için görünür fallback ve tanı vardır; boş çizimle gizlenmez.

### 14.3. Retained UI

Layout, paint, text ve clip invalidation ayrı tutulur. Transform/opacity
değişikliği gerekiyorsa kompozisyon verisini yeniler; bütün alt ağacı tekrar
şekillendirmez. Scroll görünürlüğü, clip zinciri ve DPI değişimi açık
geçersizleştirme sebebidir.

UI komut listeleri kaynak sürümlerini tutar. Atlas/material değişince ilgili
liste yeniden bağlanır; silinmiş texture kimliği cache'ten çizilemez. Dünya
ve ekran UI'ı aynı materyal/clip altyapısını kullanır, farklı sıralama alanı
taşıyabilir.

### 14.4. Path ve clip

Path2D move/line/quadratic/cubic/close işlemleri, even-odd/nonzero dolgu,
stroke genişliği, cap, join, miter limiti ve dash destekler. Eğriler ekran
uzayında hata sınırıyla düzleştirilir; cache anahtarı ölçek toleransını içerir.
Tessellation için libtess2 kullanılır.

Basit dikdörtgen clip scissor'dır. Karma clip zinciri coverage mask/stencil
pass'leriyle uygulanır. AA fringe/coverage, iç içe maskeler, delikler ve
kendini kesen dolgular için referans görüntüler bulunur. Arayüzün içindeki
render tekniği ürün akışına veya sahne dosyasına zorunlu ayrıntı olarak
sızdırılmaz.

## 15. Bellek, aktarım ve kare kuyrukları

### 15.1. Başlangıç bütçeleri

| Alan | Başlangıç bütçesi | Davranış |
|---|---:|---|
| Geçici graph hedef cache'i | 512 MiB | Uygun ömürlerde alias/reuse; boş kaynakları LRU ile bırak. |
| Upload arena toplamı | 128 MiB | Bütün uçuştaki kareler dahil; taşmada ayrı büyük aktarımı açık say ve tamamlanınca bırak. |
| Glyph cache | 64 MiB | Kullanılmayan sayfaları generation güvenliğiyle tahliye et. |
| Renderer CPU kalıcı/cache hedefi | 512 MiB | Dünya ve snapshot kopyalarını sınırla; aşımı profiler'da açık göster. |

Bütçeler proje/cihaz profilinde değiştirilebilir. API'nin gerçek kaynak
limitleri her zaman üst sınırdır. Asset dokularının toplamı ayrı proje
bütçesidir; yukarıdaki sayılar bütün GPU belleğiymiş gibi raporlanmaz.
Pinned/görünür kaynaklar sırf bütçe tutturmak için bozulmaz. Gerçek fiziksel
resident miktarı sorgulanamıyorsa sayaç `estimated` olarak işaretlenir.

Committed, kullanılan, boş cache, uçuştaki eski sürüm, texture/target/buffer,
staging, descriptor ve peak miktarları ayrı izlenir. Unified memory'de aynı
fiziksel sayfa CPU ve GPU toplamına iki kez fiziksel tüketim olarak eklenmez.

### 15.2. Aktarım ve readback

Upload ticket tamamlanmadan kaynağı okuyan pass graph bağımlılığı taşır.
CPU source belleğinin ne zaman serbest kalacağı API'de açık olur: çağrı
veriyi arena'ya kopyalamışsa hemen, dış belleği tutuyorsa ticket süresince.
Her iki kullanım birbirine karıştırılmaz.

Readback ticket hazır olunca CPU veri formatı ve stride doğrulanır. Capture
gibi kullanıcı isteği dışında her kare senkron readback yapılmaz. Ticket
iptali GPU'nun kullandığı belleği erken bırakmaz.

### 15.3. 1/2/3 kare ve gecikme

Mevcut throughput ölçümünde üç kare en iyi genel sonuçtur. Başlangıçta Auto
bu M4 profili için üç seçer. One/Two/Three açık seçenekleri korunur.
Uçuştaki kare sayısı çalışma sırasında güvenli drain/rebuild olmadan
değiştirilmez.

VSync/present mode, kare derinliği ve CPU render snapshot kuyruğu ayrı
ayarlardır. Kuyrukta sınırsız snapshot birikmez. Düşük gecikme profili 1/2
kareyle ayrıca ölçülür. FPS artışı kuyruk gecikmesini artırıyorsa bu sonuç
raporda gizlenmez. CPU→submit/present zamanları gerçek input-to-photon
ölçümü olarak adlandırılmaz.

## 16. Ölçüm, rapor ve tanılama

### 16.1. Kaydedilecek bilgiler

Her ölçümde kaynak manifesti, binary SHA-256, build tipi, compiler, backend,
cihaz/driver, native/MoltenVK, çözünürlük, renk profili, frame depth,
presentation mode, asset fixture özeti, simülasyon adımı ve etkin seçenekler
saklanır. Uygulama flag'leri yalnız süreç başında parse edilir; hot loop'ta
her öğe için `getenv` yapılmaz.

CPU süreleri extract, değişiklik işleme, bounds/cull, sort, pack, layout,
upload hazırlığı, encode, slot wait, submit ve present olarak ayrılır. GPU
zamanları pass ve toplam komut aralığı düzeyinde tutulur. GPU zamanının
tersi, CPU dahil FPS gibi gösterilmez.

Draw/dispatch, pipeline/binding değişimi, descriptor cache hit/miss, upload
baytı, yeniden hesaplanan gölge, atlas miss, taranan/değişen öğe ve tam cache
yeniden kurulum sayaçları bulunur. Ölçüm kapalıyken öğe başına saat/atomik
yükü oluşturulmaz. Backend debug label/capture işaretleri pass adlarını taşır.

### 16.2. Rapor bütünlüğü

Beklenen anahtar `(case, backend/configuration, round)` kümesi önceden
oluşturulur. Görüntüler için de `(case, checkpoint, profile, left, right)`
kümesi bulunur. Eksik, fazla, tekrar veya başka binary'den gelen kayıt
matrisin tamamlanmış görünmesine neden olmaz.

Same-backend baseline ve cross-backend kontrolleri ayrı kapıdır. Boş
karşılaştırma listesinde `all([])` sonucu başarı sayılmaz. Kısmi çalışma
yalnız kısmi rapor üretir; `accepted` olamaz. Test edilen kontrol noktaları
açık yazılır; pan60 sonucu pan120 doğrulaması diye sunulmaz.

### 16.3. Deney protokolü

- Geliştirme taraması: kısa koşular ve hedefli karşı örnekler; kabul kanıtı
  sayılmaz.
- Son kabul: en az altı eşleşmiş tur, her koşuda en az iki saniye ısınma ve
  on saniye ölçüm. Sıra dengeli/alternatif yürütülür.
- Eski/yeni aynı içerik, kalite, sabit simülasyon adımı ve aynı kare
  yörüngesiyle karşılaştırılır. GPU tamamlanması throughput hesabına dahildir.
- Offscreen uncapped throughput, pencere sunumlu ölçüm ve gerçek oyun replay'i
  ayrı raporlanır. VSync tavanı renderer hızı diye sunulmaz.
- Ön yükleme ve pipeline/glyph ısıtma temel performansta tamamlanır. Cold
  start, hot reload ve streaming gecikmesi ayrıca ölçülür.
- Detaylı profiler/capture koşusu ile düşük ek yüklü FPS koşusu ayrılır.
- Aynı anda diğer GPU benchmark süreci çalıştırılmaz; güç/termal koşullar
  kaydedilir.

## 17. Test matrisi ve kabul eşikleri

### 17.1. Headless ve özellik testleri

Kimlik üretme/silme/yeniden kullanma/nesil taşması/cihaz dönemi; aralık
çarpım taşması; graph DAG/history/alias ömrü; stable sort eşitlik/NaN; dirty
birleştirme; spatial index güncelleme; text cluster/bidi/fallback; path
tessellation; rapor eksik/tekrar kayıt testleri eklenecek.

Testler yalnız uygulamadaki satırları tekrar etmez; bağımsız invariants,
referans algoritma veya bilinen karşı örnek kullanır. Kaynak havuzu ve graph
ömrü için rastgele işlem dizileriyle property/stress testleri bulunur.

### 17.2. GPU doğruluk senaryoları

| Grup | Zorunlu senaryolar |
|---|---|
| Kaynak ömrü | Çizimden hemen sonra destroy/replace; 1/2/3 kare; frame dışı ve içi yenileme; eski kimlik; iki context/yeniden oluşturma. |
| Boyutlar | Sıfır, bir, packet sınırı ±1, workgroup sınırı ±1, büyük capacity ve cihaz limitine yakın aralıklar. |
| Sıralama | Hareketli/eşit Y; hiyerarşi; karışık blend; clip bariyeri; özel materyal; text/sprite/tile birleşimi. |
| Görünürlük | Kamera pan/zoom/dönüş; negatif/nonuniform ölçek; custom vertex displacement; CPU/GPU zorlamaları. |
| Texture | Nearest/linear/mipmap; clamp/repeat/mirror; atlas kenarı; 16 ve 256 tablo sınırları; normal/data texture. |
| Renk | Legacy kesinlik; LinearColor gamma/alpha; PMA; HDR emissive/bloom; şeffaf kenar ve farklı hedef formatı. |
| Işık | 32 üzeri ışık; 512 görünür; tile taşması; 64 shadow caster; hareketli engelleyici; maske/unshaded. |
| Görünüm | Aynı isimli farklı sahneler; aynı kare bağımlılık; previous-frame feedback; döngü hatası; resize/Once/Disabled. |
| Metin | Türkçe; Arapça/İbranice karma yön; Devanagari; CJK fallback; birleşik işaret; ZWJ; font/atlas reload. |
| UI/path | İç içe clip; scroll; DPI; caret/selection; cubic/quadratic; delik; self-intersection; cap/join/dash. |

Legacy same-backend kontrolü mevcut kesinlik kuralını korur. Cross-backend
kontroller mevcut gerekçeli toleransları korur. Yeni LinearColor özellikleri
bağımsız doğrulanmış golden/reference ile test edilir. Bilinen hatayı
düzeltmek için değişen görüntü ayrıca adlandırılır; bütün testlere daha
gevşek tek tolerans uygulanmaz.

### 17.3. Performans senaryoları

Eski static/moving/sparse/multitex/moving_multitex/ysort/pan/ui/tilemap/
tileedit/lights/glow ve Level1/Level3 matrisi korunur. Eksik kalan Level1
1080p ve Level3 720p/1080p tamamlanır. Pan120 ayrı kontrol noktasıdır.

Yeni fixture'lar:

1. 1 milyon kayıtlı, 100 bin görünür karma öğe; hiyerarşi, custom materyal,
   normal haritası ve UI aynı sahnede.
2. 100 bin hareketli öğe ve Y-sort kesişmeleri; değişen sıra oranı ayrıca
   kaydedilir.
3. Büyük tilemap, kamera geçişi, yerel hücre boyama, animasyonlu tile ve
   harita dönüşümü.
4. 512 görünür ışık/64 shadow caster kapasitesi; düşük/orta/aşırı örtüşme ve
   statik/hareketli engelleyici alt durumları.
5. Ana görünüm + üç alt görünüm; paylaşılan materyaller ve açık history.
6. Yoğun çok dilli UI; statik layout, scroll, text değişimi ve atlas baskısı.
7. Resource churn, streaming/hot reload ve 15 dakikalık dayanıklılık.

Ana 4K referans fixture'ının dağılımı ve varlıkları ölçüm öncesinde dosyada
dondurulup hash'lenecek; sonuç görüldükten sonra hafifletilmeyecek. Bütün
kapasite streslerinin aynı anda en kötü durumda 60 FPS çalışması ayrı bir
iddiadır ve bu planın örtük garantisi değildir.

### 17.4. Kabul kararı

- Karma 4K referansta render kare süresi p95 ≤ 16,67 ms ve p99 ≤ 20 ms hedefi
  backend başına raporlanır. Gerçek oyun toplam kare süresi de ayrıca verilir.
- Birleşik karşılaştırmada genel geometrik FPS kazancının %95 güven
  aralığının alt sınırı 1'in üzerinde olmalıdır.
- Her backend ve her sahnenin ortalama/p95/p99 sonucu ayrı gösterilir.
  Genel ortalama yerel gerilemeyi saklayamaz.
- Süre oranı %95 güven aralığının alt sınırı 1,05 üzerindeyse doğrulanmış
  gerileme sayılır. Küçük mutlak süre gerekçesiyle gizlenmez.
- Doğrulanmış gerilemede ablation ile neden ayrılır; yanlış algoritma seçimi,
  CPU seri iş, GPU bant genişliği, binding, senkronizasyon, memory pressure
  veya ölçüm hatası araştırılır. Düzeltilmeden varsayılan geçiş yapılmaz.
- Bellek bütçeleri ve 15 dakika stabilite kontrolü geçmelidir. Sınırsız cache
  büyümesi, sızıntı veya kararlı durumda açıklanmayan genel cihaz beklemesi
  kabul edilmez.
- %25 native/MoltenVK-versus-GL hedefi ayrı sonuçtur. Vulkan'ın Metal'i
  geçmesi de ayrıca raporlanır; başarısız hedefler başarı gibi yazılmaz.
- Eksik cihaz veya matris tamamlanmış sayılmaz. Apple M4 sonuçları native
  Windows/Linux Vulkan doğrulaması yerine geçmez.

### 17.5. Platform doğrulaması

İlk geliştirme M4'te OpenGL, Metal ve MoltenVK ile yürütülür. Ardından
Windows ve Linux'ta native Vulkan/OpenGL; discrete ve unified-memory
farklılıkları doğrulanır. GL taban yetenekleri zorlanmış yol, Vulkan staging
ve doğrudan mapped yollar, texture-indexing kapalı yol ayrı çalıştırılır.

Debug API validation, Vulkan synchronization validation, Metal validation ve
ASAN/UBSAN kullanılır. Mevcut macOS `pdf_lexer_scan` harici hata suppression'ı
gerekirse aynı dar kapsamda korunur; motor hatası bastırılmaz. Boşluklu
suppression dosya yolu için mevcut araç kısıtı uygulanır ve koşu metadata'sına
yazılır.

## 18. Uygulama aşamaları ve bağımlılıklar

### Aşama 0 — Referans, tekrar üretme ve P0 güvenliği

- [x] Başlangıç kaynak arşivi, manifest ve çalışma ağacı kaydı oluştur.
- [x] Başlangıç binary/source eşleşmesini doğrula: önceki integrated binary SHA-256
  aynı; ortak 310 kaynak dosyası manifesti aynı. İkinci temiz referans derlemesi
  gerektiren değişiklik yapılmadı; dondurulmuş doğrulanmış binary korunuyor.
- [x] Y-sort tekrar üretmesini ve ilk düzeltme karşılaştırmasını kaydet.
- [x] Pan60/pan120 görüntülerini başlangıç, tarihsel ve doğrudan çizimle doğrula:
  48 capture, 36/36 kesin karşılaştırma; 720p/1080p ve üç backend.
- [x] Görüntü matrisi bütünlük kapısını düzelt ve negatif testleri ekle.
- [x] Transactional framebuffer create/resize ve cihaz sahipliğini düzelt.
- [x] Ready / geçici kullanılamama / kalıcı cihaz hatasını uygulama döngüsüne bağla.
- [ ] RecreateRequired/Fatal ayrımı ve kontrollü cihaz kurtarmasını tamamla.
- [x] Ordered-sprite logical descriptor aralıklarını cihaz limitiyle sınırla;
  count/stride taşması için ortak kontrol ve test ekle.
- [x] Buffer kapasite büyütmesini gerçek allocation limitiyle sınırla; culling
  descriptor'larını hizalı alt aralığa bağla ve fiziksel sürüm/aralıkla cache et.
- [ ] Texture allocation failure/format sınırları ve bütün upload/readback
  boyut/stride sınırlarının kalan denetimlerini tamamla.
  V2 create/replace artık açık byte span ve padded-row sınırı ister;
  senkron/asenkron RGBA8 readback byte bütçesini allocation öncesi denetler.
  Eski RHI ham pointer API'leri, genel native OOM cleanup ve region/async
  upload yolu açık.
- [x] Eski texture/target/shader/retained/sprite kimliklerini bütün backendlerde
  tekrar atanmayan runtime kimliklerine geçir; nesil taşması/epoch testlerini ekle.

**Çıkış:** Referans güvenilir; bilinen P0 karşı örnekleri testte; mevcut
görüntü kontrolleri geçiyor. Yalnız arşiv alınması aşamayı kapatmaz.

### Aşama 1 — Context ve kaynak çekirdeği

- [x] `RendererContext` kaynak sahipliğini ve typed kaynak havuzlarını kur;
  EngineContext başlangıç/kapanışına bağla.
- [ ] RendererCapabilities sözleşmesini ve bütün kaynak türlerini tamamla.
  Temel cihaz/buffer/texture/target limitleri ve sprite/culling yetenekleri
  uygulanıp test edildi; pipeline/material türleri ve format/transfer
  yetenek sözleşmesinin kalanı açık.
- [x] Typed shader havuzunu ve transactional shader yenilemeyi ekle.
- [x] V2 texture/target/instance/sprite/shader sürümlerini CPU lease ile tut;
  worker'daki son referansı allocation yapmayan owner-thread silme kuyruğuna
  taşı; eski snapshot ve packet cache'lerinde bütün materyal dokularını pinle.
- [ ] GL/Metal/Vulkan kaynaklarını ortak sahiplik/retirement modeline bağla.
  V2 CPU registry'si üç RHI adapter'ına bağlıdır; native GPU retirement mevcut
  backend mekanizmalarını kullanır. Eski ham RHI kaynaklarının göçü, ortak
  completion/queue token'ları ve tam in-flight fiziksel byte sayımı açık.
- [x] V2 texture verisini boyut/stride doğrulayarak tüket; padding'i ayır ve
  explicit senkron readback sonucunu format/boyut/stride ile doğrula.
- [ ] Upload/readback ticket ve byte sayaçlarını ekle.
  Asenkron offscreen RGBA8 readback ticket ve cihaz geneli staging/count
  bütçeleri üç backendde uygulandı (28 Ekim kaydı). Async upload/region,
  graph bağımlılıkları ve bütün transferlerin fiziksel byte sayımı açık.
- [ ] Yerel interop için scope, resource kullanım ve state invalidation ekle.
- [x] 1/2/3 kare, destroy/replace ve cihaz dönemi testlerini geçir.
  M4/macOS OpenGL/Metal/MoltenVK kanıtı: `verification/async-readback-queues`
  13/13 yapılandırma ve epoch/owner başsız testleri. Bu, native Windows/Linux
  kabulünün tamamlandığı veya ortak completion token modelinin bittiği anlamına gelmez.

**Bağımlılık:** Aşama 0. **Çıkış:** Üç backend aynı kaynak ömrü ve hata
semantiğini sağlar; grafik özellikleri henüz tamamen taşınmış olmayabilir.

### Aşama 2 — RenderWorld ve veri hazırlığı

- [x] SceneDelta/dirty sözleşmesini mevcut RenderChanges kancalarına bağla;
  bağımsız event aboneleri legacy tüketim kuyruğunu paylaşmak zorunda değil.
- [x] SoA dünya, kararlı öğe kimliği, snapshot ve sayfa sürümleri kur.
- [x] Spatial index, konservatif bounds, görünürlük ve stable order uygula.
- [ ] Sprite/mesh/tile/parçacık/text/UI öğe adaptörlerini ekle.
- [ ] Karma sahnede yerel packet ayrımı uygula; global fast-path kapılarını kaldır.
  Legacy katmanlarındaki komşu uygun sprite aralıkları ayrı retained cache
  kullanıyor. Kök canonical/indexed yolunun global koşulları ve bütün V2 öğe
  türlerinin entegrasyonu henüz tamamlanmadı.
- [ ] Y-sort canonical/bounds/index işlerini ayır ve paralelleştir.
- [ ] CPU/instance ve GPU yollarını zorlanabilir ve karşılaştırılabilir yap.

**Bağımlılık:** Aşama 1. **Çıkış:** Salt okunur render; tek özel öğe sahneyi
genel yavaş yola atmaz; hareket/sıra upload sayaçları doğru; temel legacy
görüntüler aynı.

### Aşama 3 — Graph, görünümler, materyal ve renk

- [x] Graph kaynak/pass modeli, derleyici, hata raporu ve plan cache'i ekle.
- [ ] Backend kullanım/barrier/load-store üretimini bağla.
- [ ] SubViewport ve screen-read davranışını ViewId/history modeline geçir.
- [ ] Postprocess'i graph pass'lerine taşı; transient reuse/aliasing ekle.
- [ ] Ortak shader/reflection/cook/pipeline cache hattını kur.
- [ ] Materyal tablosu ve texture erişim seviyelerini bütün öğelerde kullan.
- [ ] LegacyColor/LinearColor proje ayarını, asset metadata'sını ve golden'larını ekle.

**Bağımlılık:** Aşama 1–2. **Çıkış:** Çoklu görünüm/feedback ve kaynak
geçişleri doğrulanmış; eski profil korunuyor; yeni renk profili bağımsız
referansla doğru; render sırasında shader dosyası derlenmiyor.

### Aşama 4 — Üretim özelliklerinin tamamlanması

- [ ] CPU/GPU tiled Forward+; kayıpsız taşma ve katman maskeleri.
- [ ] Revision tabanlı gölge atlası ve engelleyici spatial index.
- [ ] Yerel tilemap geometrisi, artımlı chunk ve affine dönüşüm.
- [ ] Parçacık çizimini ortak materyal/görünürlük modeline bağla.
- [ ] HarfBuzz/ICU/FreeType/metin layout ve fallback zinciri.
- [ ] Coverage/MSDF/RGBA sayfalı atlas ve region upload.
- [ ] Retained UI, clip invalidation ve komut listesi cache'i.
- [ ] Path2D, libtess2, stroke/dash ve coverage/mask AA.

**Bağımlılık:** Aşama 2–3. **Çıkış:** Üretim özelliklerinin üç backendde
aynı semantiği ve kapasite testleri geçiyor. GPU hızlandırması olmayan
backendin özelliği eksik sayılmayacak; doğru CPU/raster yolu bulunacak.

### Aşama 5 — Backend optimizasyonu

- [ ] Vulkan descriptor cache, staging/device-local, pipeline ve indirect yollarını ölç.
- [ ] Metal argument buffer, heap, residency ve load/store yollarını ölç.
- [ ] GL texture array/tablo, streaming ve instancing yollarını ölç.
- [ ] CPU/GPU seçim eşiklerini iş miktarı/density/binding özelliklerine bağla.
- [ ] FP16, fused pass ve async queue denemelerini tek tek ablation olarak doğrula.
- [ ] Kazanmayan yolları otomatik profilde kapat; tanı için zorlanabilir bırak.

**Bağımlılık:** Aşama 3–4. **Çıkış:** Entegre özellikler altında kazanım;
görüntü/tail-frame/bellek gerilemesi yok. Özel benchmark sahne adına bağlı
optimizasyon yok.

### Aşama 6 — Birleşik kabul, paketleme ve varsayılan geçiş

- [ ] Tam legacy önce/sonra ve yeni özellik matrisini çalıştır.
- [ ] 4K hedefini ve altı eşleşmiş turu tamamla.
- [ ] 15 dakika dayanıklılık, validation, ASAN/UBSAN ve gerçek replay'i tamamla.
- [ ] Windows/Linux native Vulkan/OpenGL sonuçlarını ekle.
- [ ] Native ABI, SDK, asset/shader cook ve dağıtım paketlerini doğrula.
- [ ] Editör/Player seçim ve hata görünürlüğünü tamamla.
- [ ] Bütün kabul kapıları geçince V2'yi varsayılan yap.
- [ ] Eski renderer'ı geri dönüş ve karşılaştırma için koru; kaldırılması ayrı iş olsun.

**Bağımlılık:** Önceki aşamalar. **Çıkış:** Tam sonuç raporu; eksik matris,
cihaz veya özellik yok; belgelenmemiş kabul istisnası yok.

## 19. Depoya entegrasyon ve dosya haritası

Yeni modüller mevcut renderer'ı aniden değiştirerek değil,
`Engine/Renderer/V2/` altında geliştirilecek. Bu klasör ve aşağıdaki modüller
hedef yerleşimdir; uygulanmış dosya listesi değildir.

| Modül / mevcut giriş | Yapılacak iş |
|---|---|
| `Engine/Renderer/V2/` | Context, world, snapshot, view, graph, material, profiler, UI/text/path ortak çekirdekleri. |
| `Engine/RHI/GraphicsDevice.*`, `RHITypes.h` | Capabilities, hata sonuçları, güvenli kaynak ve transfer sözleşmeleri; eski API adaptörü. |
| `Engine/RHI/GLDevice.*`, `MetalDevice.mm`, `VulkanDevice.*` | Kaynak/komut uygulamaları ve feature seviyeleri. |
| `Engine/Renderer/Framebuffer.*` | Transactional oluşturma, sahip cihaz ve bool/result resize. |
| `Engine/Scene/RenderChanges.*` | Mevcut dirty bildirimlerini daha ayrıntılı revizyonlara bağlama. |
| `Engine/SceneRender/SceneRenderer.*`, `SpritePackets.*` | Scene extract/adaptör, global fast-path kapılarını kaldırma, geçiş sırasında Y-sort düzeltmesi. |
| `Engine/SceneRender/SubViewports.*` | ViewId, kaynak binding'i, graph/history; render sırasında ECS yazımını kaldırma. |
| `Engine/SceneRender/TilemapRenderer.*`, `LightGather.*` | Yerel geometri, revision ve ortak affine/occluder dönüşümü. |
| `Engine/Renderer/ShaderCompiler.*`, `ShaderSpirv.*`, `ShaderLibrary.*` | Lexer/metadata, reflection, cook, asenkron reload ve pipeline sürümleri. |
| `Engine/Renderer/Font.*`, `RichText.*`, `SceneRender/UIRenderer.*` | Legacy adaptör ile yeni shaping/layout/atlas/UI bağlantısı. |
| `Engine/Renderer/PostProcess.*`, `Lighting2D.*` | Graph algoritmalarına ve ölçeklenen ışık/gölge modeline geçiş. |
| `Engine/Runtime/Application.cpp`, `EngineContext.*`, `Platform/Window.*` | Snapshot sınırı, frame sonuçları, context ömrü ve kontrollü hata davranışı. |
| `Editor/Project/`, ayar panelleri, Player başlangıcı | Renderer/renk profili, shader cook ve sonuç görünürlüğü. |
| `CMakeLists.txt`, `vcpkg.json`, paketleme araçları | Sabit bağımlılıklar, yeni hedefler, shader/glyph cook ve platform paketleri. |
| `tests/`, `tools/render_*`, `tools/bench_*` | Headless/GPU karşı örnekleri, rapor bütünlüğü, 4K fixture ve replay protokolü. |

Dosyalar tek tek dev bir patch olarak değiştirilmek zorunda değildir.
Aşamalar derlenebilir dikey kesitler halinde ilerler; son performans kararı
birleşik sürüme aittir. Geçici iki implementasyonun aynı sahneyi iki kez
çizmesi veya ikisinin birden kaynak sahibi olması engellenir.

## 20. Geçiş, geri dönüş ve kayıt düzeni

Başlangıçta renderer seçimi `legacy` / `v2` olarak açık bir başlangıç
seçeneği olacak; hedef backend seçimi bundan bağımsız kalacak. Üç backendin
V2 yolu çalışmadan yalnız bir backendin sonucu yeni varsayılan sayılmayacak.

Mevcut sahne biçimi adaptörle korunur. Yeni renk profili ve açık view feedback
ayarları versioned proje/sahne metadata'sına eklenir. Eski dosya yokluğu
Legacy anlamına gelir. Kullanıcının projesi açılır açılmaz toplu yeniden
yazılmaz. Migration gerekiyorsa öncesi/sonrası ve geri okunabilirlik testleri
bulunur.

Bir aşamanın tamamlanma kaydı şu bilgileri içerir: değişen davranış,
etkilenen arayüz, kaynak manifesti, çalıştırılan kontroller, sonuç dosyası,
bilinen eksik ve sonraki bağımlılık. Başarısız deney silinmez; reddedilme
nedeniyle saklanır. Yeni tolerans veya daha hafif fixture ile üstü örtülmez.

27 Ekim kullanıcı kararı: commitler yerelde kalacak; GitHub'a push
yapılmayacak. Pildeyken FPS deneyi yapılmayacak. Güç koşulları sabitlenince
ayrı, eşleşmiş performans ölçümü alınacak; doğruluk testleri FPS kabulü sayılmaz.

Aktif sonuçlar `bench/results/2026-10-26-frontier/` altında tutulur.
Gerekli alt kayıtlar `verification/`, `measurements/`, `captures/`,
`rejected/` ve `RESULTS.md` olacaktır. Büyük geçici build ürünleri `build/`
altında kalır. Ham veriler, rapor ve görüntülerin içerik özetleri kaydedilir.

İlk uygulama önceliği F01–F08 ve Aşama 0'dır. Daha geniş özellik eklemeleri,
başlangıç doğruluğu ve kaynak ömrü açıkları gizlenerek öne alınmaz. Bu
öncelik planın geri kalanını iptal etmez; bütün aşamalar yukarıdaki çıkış
koşullarıyla ayrı takip edilir.

## 21. Teknik dayanaklar

Bu kaynaklar API davranışı ve tasarım gerekçesi içindir. Kaynaklardaki başka
uygulamalara ait hızlanmalar bu motorun ölçüm sonucu olarak kullanılmaz.

- [Vulkan descriptor aralıkları ve geçerlilik kuralları](https://docs.vulkan.org/spec/latest/chapters/descriptorsets.html)
- [Vulkan cihaz limitleri](https://docs.vulkan.org/spec/latest/chapters/limits.html)
- [Vulkan bellek ayırma rehberi](https://docs.vulkan.org/guide/latest/memory_allocation.html)
- [Metal kaynak senkronizasyonu](https://developer.apple.com/documentation/metal/resource-synchronization)
- [Metal memory heaps](https://developer.apple.com/documentation/metal/memory-heaps)
- [Metal özellik ve limit tabloları](https://developer.apple.com/metal/limits/)
- [MoltenVK uygulama modeli](https://github.com/KhronosGroup/MoltenVK)
- [OpenGL texture array sözleşmesi](https://wikis.khronos.org/opengl/Array_Texture)
- [HarfBuzz shaping kavramları](https://harfbuzz.github.io/shaping-concepts.html)
- [HarfBuzz'ın üstlenmediği layout işleri](https://harfbuzz.github.io/what-harfbuzz-doesnt-do.html)
- [ICU bidi](https://unicode-org.github.io/icu/userguide/transforms/bidi.html)
- [ICU sınır çözümleme](https://github.com/unicode-org/icu/blob/main/docs/userguide/boundaryanalysis/index.md)
- [Unicode Bidirectional Algorithm](https://unicode.org/reports/tr9/)
- [FreeType glyph retrieval/rendering](https://freetype.org/freetype2/docs/reference/ft2-glyph_retrieval.html)
- [msdfgen](https://github.com/Chlumsky/msdfgen)
- [libtess2](https://github.com/memononen/libtess2)

## 22. Güncel uygulama kaydı

### 26 Ekim 2026 — planın dosyaya alınması

- Başlangıç kaynak/binary kontrol noktası oluşturuldu.
- Bu ayrıntılı plan dosyası eklendi.
- Bu kayıt anında yeni renderer çekirdeği, P0 kod düzeltmeleri ve yeni
  testler henüz uygulanmadı.
- Önceki test/benchmark sonuçları başlangıç kanıtıdır; V2 başarısı değildir.
- Sonraki uygulama işi Aşama 0 kontrol listesidir.

### 27 Ekim 2026 — P0 düzeltmeleri ve V2 kaynak çekirdeği

Uygulananlar:

- Framebuffer create/resize başarısızlıkta eski hedefi koruyor; kaynak sahibini
  cihaz dönemiyle denetliyor. Yeniden kullanılan cihaz adresi eski hedefi
  geçerli yapmıyor.
- Kalıcı cihaz hatası ana döngüde durduruluyor; geçici unavailable sonucu
  aynı şekilde ele alınmıyor. Otomatik device-loss kurtarması henüz yok.
- Bütün backendlerde texture, target, shader, retained buffer ve sprite buffer
  kimlikleri runtime'da tek namespace'ten geliyor ve tekrar atanmıyor.
  Eski kimlik/wrong-kind erişimi reddediliyor. GL yerel texture adı yalnız
  nativeTexture sınırında veriliyor. Sayaç header'da mutable static taşımıyor.
- Vulkan ordered çizim logical byte range ile bağlanıyor; fiziksel buffer
  revizyonu ve aralığıyla descriptor cache yapılıyor. Metal/Vulkan ordered
  record kapasitesi cihaz limitine göre bildiriliyor.
- Y-sort canonical hazırlığı ve packet bounds/index işi paralel; hareket
  order veya texture kodunu değiştirmiyorsa indeks upload'u yapılmıyor.
- Rapor eksik, tekrar, yanlış toleranslı veya bilinmeyen görüntü çiftini
  tam matris saymıyor. Performans kabulü altı tur ve uzun protokol gerektiriyor.
- V2 ResourcePool tür/owner/generation doğruluyor; generation tükenince yuva
  emekli ediliyor. Aynı cihazdaki context'ler farklı owner kimliği taşıyor.
- V2 RendererContext doku, render hedefi ve iki buffer türünü mevcut backend
  kaynaklarına bağlıyor. Zayıf cihaz sahipliği, cihaz dönemi ve thread
  denetimleri var; yok olmuş/yeniden kurulmuş cihaza komut gönderilmiyor.
- EngineContext V2 kaynak context'ini cihaz açıkken kurup cihaz kapanmadan
  bırakıyor. Eski sahne çizim yolu halen varsayılan; ilk kaynak çekirdeği
  kontrol noktasında V2 RenderWorld/graph henüz uygulanmamıştı. Alttaki kayıt
  yeni çekirdeğin sonraki uygulamasını anlatır.
- Native modüller için ilk kaynak çekirdeği ABI revizyonu 11 oldu. Revizyon 10
  ilk P0 kontrol noktasıydı; allocation-limit sanal arayüzü 11'i gerektiriyor.

Doğrulama:

- Son Debug GPU doğruluk/parite: 33/33; V2 adapter görselleri dahil.
- GPU ASAN/UBSAN + API validation doğruluk: 3/3 backend.
- Debug seçilmiş çekirdek/sahne/render test hedefleri: 9/9.
- V2 kaynak ve ömür testleri ASAN/UBSAN: 2/2.
- Python render raporu testleri: 22/22; katman denetimi: 0 ihlal.
- Debug editör, benchmark ve GPU testleri; Release benchmark; sanitizer
  benchmark/test hedefleri derlendi. Release editör/Player son kaynaklarla
  henüz ayrıca derlenmedi.

İlk kısa Y-sort karşılaştırması: 36 koşu, üç eşleşmiş tur, iki çözünürlük,
14/14 görüntü. Başlangıç sürümüne göre Metal yaklaşık %10,2 / %10,7,
Vulkan %10,4 / %9,6 ilerledi. OpenGL yaklaşık -%0,4 / +%0,3.
Paket hazırlama yaklaşık 0,26 → 0,096 ms; upload 2,0 → 1,7 MB/kare.
Bu ölçüm sonradan eklenen kaynak kimliği/V2 context değişikliklerinden
önceki binary'ye aittir; yeni birleşik sürümün kabulü olarak kullanılmayacak.
Bir saniyelik kısa protokoldür; `accepted=false` doğru sonuçtur.

Son sınır düzeltmeleri:

- V2 kaynak işlemleri, backend başarıyla başlatılmadan yapılamıyor.
- Kaynak context'i kendi thread'ini ve gerçek cihaz thread'ini ayrı denetliyor.
- Vulkan allocation limiti Maintenance3 özelliklerinden, Metal buffer limiti
  gerçek cihazdan alınıyor. Kapasite yuvarlaması bu limiti aşamıyor.
- Culling source offset'i cihaz hizasına göre hesaplanıyor; shader indeks
  tabanı buna göre düzeltiliyor. Oversize/dispatch sınırında normal retained
  çizime dönülüyor; geometri sessizce atılmıyor.
- 5.125 descriptor pencere durumu, taşma ve kapasite yuvarlama testleri eklendi.
- Legacy UINT32_MAX değeri state-cache sentinel'ı için ayrıldı; kimlik
  tükenmesi bu değeri veya sıfırı canlı kaynak kimliği olarak yayınlamıyor.
- GPU test aracı, koşu sırasında binary değişirse doğrulamayı reddediyor.
- Yeni dormant Y-sort geçiş testi, düzeltme öncesi Metal'de 196/255 maksimum
  kanal farkı üretti. CPU canonical hazırlığı artık son kullanımından sonraki
  bütün transform/appearance revizyonlarını yakalıyor. Düzeltme sonrası üç
  backendde test geçti; kanıt `verification/canonical-resume-before/` ve
  `verification/canonical-resume-fixed/` altında.
- Ordered çizim kullanmayan yollarda GPU order metadata'sı ve gereksiz atomik
  yayınlama yapılmıyor. Bu değişiklik birleşik kısa ölçümden sonra uygulandı;
  önceki %0,67 sonucu bu son değişikliğin ölçümü değildir.
- Aynı binary ile 24 koşuluk CPU stream / GPU vertex-pulling tanısı yapıldı.
  Dört görüntü karşılaştırması kesin eşit. CPU instance yolu Metal'de yaklaşık
  %1,2 / %1,9, Vulkan'da %2,2 / %2,0 hızlı çıktı. Legacy varsayılanı instance
  yolu oldu; `MYENGINE_GPU_ORDER=1` deneysel yolu açıkça seçer. V2 için sahne
  maliyetine göre otomatik seçim henüz uygulanmadı. Bu sonuçlar gerçek GPU
  sort algoritmasının karşılaştırması değildir; her iki yol da CPU sort kullanır.

Kanıt kökü: `bench/results/2026-10-26-frontier/verification/`.
İlk karşılaştırma: `measurements/ysort-first/`. Birleşik kaynak/limit sürümü
`measurements/combined-first/` altında dört iş yükünde ölçülür; bunlar kısa
tanı koşularıdır. Pan kontrol noktaları `verification/pan-checkpoints/`
altındadır. Tam 4K / uzun protokol kabulü ve bütün V2 sahne entegrasyonu halen
tamamlanmadı.

### 27 Ekim 2026 — RenderWorld, snapshot yürütücüsü ve graph çekirdeği

Yeni çalışan modüller:

- `Renderer/V2/RenderWorld.*`: 256 öğelik ayrı transform, appearance,
  material, visibility, order ve topology sayfaları; tür/owner/generation
  doğrulanan kararlı kimlik; serbest yuva listesi; değişmez snapshot.
  Değişen stream sayfası copy-on-write ile ayrılır. Delta kimlikleri önce
  doğrulanır; gerekli COW allocation'ları scalar değişikliklerden önce yapılır.
- Snapshot'lar ECS işaretçisi tutmaz, dünyadan uzun yaşayabilir ve aynı anda
  farklı worker'larca okunabilir. Her görünüm kendi materialization sürümünü
  izler; eski snapshot veya birkaç kare çizilmeyen görünüm veri kaybetmez.
- Sayfa bounds'ları üzerinde persistent binary spatial hierarchy var.
  Değişen yapraklar refit edilir; geçersiz bounds ve displacement sınırı
  olmayan öğeler konservatif görünür kalır. Query katman maskesini uygular.
- Sıralama domain/layer/Z ve kararlı sequence üzerinden hazırlanır; Y-sort
  yalnız kendi domain grubunda ortak stable radix/float kurallarını kullanır.
  NaN, ±infinity, ±0 ve yeniden kullanılan yuvalar bağımsız referansla testli.
  Açık sequence0 geçerlidir; otomatik insertion sırasının sentinel'ı UINT64_MAX.
- `SceneRender/RenderWorldAdapter.*`: sıradan sprite, hiyerarşi, gizli ata,
  raw Compatibility yazımları, Tracked bildirimleri ve fizik render pozu için
  salt okunur extract. `RenderChanges` bağımsız event aboneleri sağlar;
  legacy kuyruğunun temizlenmesi yeni adaptörün değişikliklerini tüketmez.
  Debug doğrulamasında bildirimsiz yazan öğe adaptör içinde yerel polling'e
  döner; ECS tracking component'ı render sırasında değiştirilmez.
- `SnapshotRenderer.*`: ayrı ViewId'ler, komşu sprite/mesh paketleri, scissor,
  normal map binding'i, bağımsız stream dirty aralıkları ve statik snapshot
  cache'i. Çizim doğrudan context/RHI kullanır; global Renderer2D durumu veya
  ECS erişimi yoktur. Bütün liste preflight edilmeden draw gönderilmez.
- `RenderGraph.*`: versioned fiziksel image ilişkileri, producer/reader/writer
  bağımlılıkları, topological schedule, immutable plan cache'i, hazard/alias
  kayıtları ve eş boyut/formatlı geçici render hedefi reuse. Aynı texture'ı
  okuyup yazma, duplicate import, döngü, producer eksikliği, discard sonrası
  okuma ve yüklenemeyen attachment içeriği açık derleme hatasıdır.
  Executor typed import'ları doğrular, byte bütçesini allocation öncesi sınar,
  başarısız allocation'da önceki pool'u korur ve çağıranın hedefini geri bağlar.
- RHI geçiş takibiyle render → sample → yeniden render sırası üç backendde
  testlidir. Yeni graph executor şu anda sample/color/present/readback
  yolunu çalıştırır; storage/copy erişimlerini açıkça UnsupportedAccess ile
  reddeder. Native discard/load-store optimizasyonları ve postprocess/
  SubViewport geçişi tamamlanmış değildir.
- RHI texture/target extent ve byte taşması kontrolleri eklendi. GL/Vulkan
  limitleri gerçek cihazdan alınır; Metal engine-usable tavanı konservatif
  16k'dır ([Apple feature limits](https://developer.apple.com/metal/capabilities/)).
  GL texture replace yeni native nesne kurup başarıda public kimliği taşır.
  Eski gray/alpha depolama artık RGBA8 update semantiğiyle uyumludur.
  Render target eki bağımsız replace edilemez. Native ABI artık **12**.

Doğrulananlar ve korunan karşı örnekler:

- `verification/snapshot-first`: yeni texture tablosunda boş sampler hatası
  Metal validation ile, 146/255 görüntü farkı Vulkan ile tekrar üretildi.
  Context-owned beyaz texture bütün yuvalara bağlandıktan sonra Debug33/33
  ve sanitizer3/3 geçti (`snapshot-fixed*`).
- `verification/core-iteration`: yeni karma mesh/alpha retained aralık testi
  Vulkan FP16 ile 1/255 fark üretti. `mixed-fp32-diagnostic` aynı testi FP32
  zorlayınca geçirdi. Varsayılan artık FP32; `MYENGINE_VK_FLOAT16=1` yalnız
  deneydir ve bu bilinen golden farkını kabul ettirmez.
- `verification/order-fp32`: güncel üç-backend Debug doğruluk/parite **33/33**.
  Core headless ve ASAN/UBSAN testleri geçti; 60k karma IEEE/order anahtarı
  ve recycled slot differential testi de kapsamda.
- `verification/queue-matrix`: ASAN üç backend; açık1/2/3 kare üç backend;
  Vulkan device-local stream yolu: toplam **13/13 backend yapılandırması**.
- Bir milyon kayıt kapasite koşusu tam100k görünür öğe için100.096 öğeyi,
  391 sayfayı sınadı. `/usr/bin/time -l` tüm süreçte **268.206.080 bayt**
  maximum RSS bildirdi (~255,8 MiB). Bu sayıya GPU belleği dahil değildir.
  `build/frontier-world-capacity-memory-native.log` kanıttır.
- Debug editör/testler ve Release editör/Player/benchmark derlendi. Bu makine
  macOS deployment minimumunu veya Windows/Linux paketini doğrulamış sayılmaz.

Kapsam sınırı: sprite extract ve sprite/mesh execution çalışıyor; bütün öğe
adaptörleri, typed shader/material sürümleri, upload/readback ticket,
resource lease/retirement, LineerColor, production text/UI/path/lighting ve
editör/Player V2 seçimi henüz tamamlanmadı. Eski renderer varsayılan olarak
korunuyor. Bu kayıt hiçbir aşamanın bütün kabul kapılarının geçtiği iddiası
değildir.

`MyEngineFrontierBench` ve `tools/frontier_measure.py` yeni çekirdeğin
1m kayıt /100k görünür/4K tanısını yapar. Static,1000 öğe hareket ve Y-sort
profilleri vardır; frame depth gerçek effective değerle kaydedilir. GPU
drain, fixed-state image, source/binary hash ve tam case kapsamı denetlenir.
Rapor her zaman `accepted=false` der: ECS, gelişmiş ışık, text/UI ve
postprocess'i içermeyen bu kernel testi tam renderer kabulü değildir.
İlk bir turluk ölçüm `measurements/kernel-first`; FP32 + ortak radix sürümünün
üç tur/1-2-3 kare matrisi `measurements/kernel-order-fp32` altındadır.

Kaynak/binary kontrol noktası: `core-source.tar.gz`,
`core-source-sha256.json`, `core-binary-sha256.json` (508 kaynak dosyası).

### 27 Ekim 2026 — kaynak sürümleri, retirement ve sized transfer

Bu dilimde uygulananlar:

- Sahne adaptöründe Compatibility, hiyerarşi ve fizik worklist'leri ayrıldı.
  Statik Tracked köklerde bütün kayıt hash tablosu dolaşılmıyor; aynı world
  revision/interpolation için snapshot sayfa tablosu yeniden kopyalanmıyor.
  Yerel raw-write imzası, bildirilen ata hareketinin bildirimsiz çocuk renk
  yazımını gizlemesini önlüyor. Fallback unsupported → supported geçişinde
  korunuyor. `verification/extract-worklists*` ve `adapter-source.tar.gz`
  bu ayrı kontrol noktasını saklıyor. ECS kapasite FPS ölçümü henüz alınmadı.
- `ResourceLease.h`: texture/target/instance/split-sprite/shader için typed,
  immutable CPU sürümleri. Logical ID silinse veya tekrar kullanılsa eski
  lease doğru allocation'ı tutuyor. Farklı context/cihaz/thread sürüm çözemez.
- Context içinde allocation yapmayan intrusive retirement kuyruğu var.
  Son referans worker'da bırakılabilir; RHI destroy yalnız owner thread'in
  `collectGarbage()`/shutdown yolunda yapılır. Context'ten uzun yaşayan lease
  kapanmış registry kaydını dereference etmez ve GPU çağrısı yapmaz.
- Texture/shader replace yeni native kaynağı başarıyla kurmadan public ID'yi
  değiştirmez. Instance/sprite update lease varsa bütün canonical içerikten
  yeni native buffer kurar; yoksa mevcut update yolu kullanılır. Typed shader
  create/reload/destroy havuzu da eklendi. Native ABI artık **13**.
- Target'ın sampled texture lease'i bütün target allocation'ını pinler.
  `MaterialBinding` ve shadow view texture lease taşır; snapshot ve packet
  cache bütün kullanılan doku sürümlerini tutar. Silinen world yuvası material
  COW sayfasında referansını bırakır; eski snapshot kendi sayfasını korur.
- Graph planı explicit `importedVersion` tutabilir. ID import'ları execution
  başında bir defa pinlenir; pass callback'i ID silince sonraki pass yanlışlıkla
  hedef0'a bağlanmaz. ID/lease üzerinden aynı fiziksel hedefi ikinci kez import
  etme, çizim öncesi reddedilir. Context kapatılırsa yürütme hata döndürür.
- `TextureTransfer.h`: V2 unsized texture pointer API'si kaldırıldı.
  `TextureUpload{descriptor,dataBytes,rowStride}` bütün kaynak aralığını
  allocation/native çağrı öncesi doğrular. Sıkı satır no-extra-copy yolunda
  kalır; padded satırlar kanala uygun sıkı veriye kopyalanır. Son satır için
  gereksiz padding istenmez. Kısa/taşan veri replace'i eski kaynağı korur.
- Explicit senkron `readback(targetLease,maxBytes)` boyutu/bütçeyi native
  okuma öncesi sınar; dönen RGBA8 veri boyutu, extent ve row stride doğrulanır.
  Bu, async ticket değildir; graph upload bağımlılığı ve async region transfer
  sonraki iştir. Eski ham RHI kaynak ve pointer API'leri henüz tamamen göçmedi.
- `lifetimeStats` güncel/emekli/pending CPU sürümleri ve tahmini byte miktarını
  ayırır. Backend'e bırakılmış ama GPU retirement'ta bekleyen fiziksel nesneler
  henüz bu sayaçta değildir; gerçek residency ve toplam native in-flight
  bellek kabulü bu sayıdan türetilmez.
- Kullanıcı pilde olduğunu belirttiği için bu dilimde FPS deneyi yapılmadı.
  Kernel ölçüm aracı ortak güç kapısına bağlandı; başlangıç ve her koşu öncesi/
  sonrası güç/termal durumunu kaydeder. AC görünürken `discharging` durumu da
  reddedilir. Pille benchmark process'i başlamadığını doğrulayan test eklendi.

Güncel doğrulama:

- Debug bütün CTest hedefleri **24/24** (`build/frontier-leases-all-tests.log`).
- İlgili ASAN/UBSAN world/extract/graph/resource/lifetime hedefleri **5/5**.
- `verification/leases-verified`: üç backend doğruluk/parite **33/33**.
- `verification/leases-verified-queues`: ASAN üç backend; açık1/2/3 kare üç
  backend; Vulkan device-local: **13/13 backend yapılandırması**. Bütün suite
  binary hash'leri başlangıç/sonda aynı. Piksel toleransı artırılmadı.
- Python rapor/güç kabulü **23/23**; katman ihlali0; whitespace kontrolü temiz.
- Debug tüm hedefler; Release editör/Player/kernel/legacy benchmark derlendi.
  SDK/ABI ve gerçek native script derleme testi de CTest kapsamındadır.
- Yeni lease alanlarıyla 1m kayıt /100k görünür kapasite testi **264/264**
  kontrolü geçti;100.096 öğe/391 sayfa sınandı. Bu test sürecinin maximum RSS'si
  **332.169.216 bayt (~316,8 MiB)**. GPU dahil değildir ve eski255,8 MiB
  kaynak sürümünün ölçümüyle karıştırılmaz. Kanıt: `verification/leases-capacity`.

Kontrol noktası `leases-source.tar.gz`, `leases-source-sha256.json`,
`leases-binary-sha256.json` altında saklanır (507 kaynak,23 binary özeti).
Release FrontierBench/RenderBench `MyEngineFrontierBench-leases` ve
`MyEngineRenderBench-leases` olarak ayrıca dondurulur; bu dilimde çalıştırılmadı.
Önceki 81-run kernel matrisi
`core-source` sürümüne aittir; bu değişikliklerin FPS kazancı değildir.
Tam materyal/renk, feature adaptörleri, async transfer, native interop,
aydınlatma/metin/UI/path, runtime geçişi ve platform/uzun kabul işleri açıktır.
Hiçbir aşama bütün kabul kapılarıyla kapanmış olarak işaretlenmemiştir.

### 28 Ekim 2026 — asenkron readback ticket ve cihaz geneli staging bütçesi

Uygulanan parça:

- `RHI/AsyncReadback.h`: owner-thread native istek tablosu. Boyut, row-stride,
  hizalama, çıktı ve storage taşmaları allocation öncesi denetlenir. Metadata
  ve byte/count bütçesi GPU işi kurulmadan önce ayrılır. Varsayılan cihaz
  bütçesi128 MiB /64 istektir; bütün context'ler ve iptal edilmiş in-flight
  istekler aynı bütçeyi paylaşır. Sıfır quota desteği açıkça kapatır.
- Byte sayacı sıkı CPU çıktısını native padded staging'den ayırır. Native
  alignment/page-pool/driver allocation yükü ve gerçek residency bu sayaç
  değildir. Teslim edilen CPU görüntüsü çağırana aittir. Canlı/abandoned,
  peak staging, başlatılan/submit edilen/tamamlanan/hatalı/iptal edilen istek
  ve teslim edilen byte sayaçları ayrı tutulur.
- ReadbackReservation, submission öncesi C++ allocation/encoding hatasında
  native kaynağı ve metadata rezervasyonunu geri bırakır. Gönderilmiş işi
  exception veya cancel yüzünden GPU bitmiş kabul etmez. Tamamlanmanın
  belirsiz olduğu GL fence/Vulkan submission-device hatalarında kaynak
  poisoned olarak cihaz kapanışına kadar tutulur.
- OpenGL: PBO + glFenceSync + timeout0 glClientWaitSync. Enqueue, READ FBO ve
  pixel-pack buffer/alignment/row-length/skip/swap durumlarını saklayıp bounded
  transfer için ayarlar ve eski durumu geri kurar. Fence hazır olmadan map
  edilmez; Ready'de CPU resmi hazırlanır, PBO map/copy/unmap yapılır.
- Metal:256-byte satır hizalı shared staging, ayrı blit command buffer, güçlü
  source/staging/command referansları. Poll command-buffer status okur; hazır
  satırları sıkı RGBA8 çıktıya kopyalar. Frame semaforuna dahil olmayan bu
  command buffer'lar yalnız explicit waitIdle/shutdown'da ayrıca drain edilir.
- Vulkan: aynı graphics queue'da ayrı transient command pool, host-coherent
  staging ve kendi fence'i. Önceki image yazıları transfer-read'e, staging
  yazıları host-read'e bariyerle görünür yapılır; image'ın izlenen layout'u
  geri kurulur. Poll vkGetFenceStatus kullanır; endOneShot/queueWaitIdle yoluna
  girmez. Readback staging genel buffer suballocation pool'unu kullanmaz.
  Fence gözlemi tek başına host görünürlüğü sağlamadığı için explicit host
  bariyeri vardır ([Vulkan synchronization](https://docs.vulkan.org/spec/latest/chapters/synchronization.html)).
- `RendererContext`: context/slot/generation taşıyan ReadbackTicket havuzu;
  native submission öncesi public slot ayrılır. Ticket tam TargetLease sürümünü
  tutar. Pending çıktıyı değiştirmez; Ready veya tüketilmiş hatalı sonuç ticket'ı
  geçersizleştirir. İptal public ticket'ı hemen siler, native staging bitene
  kadar bütçede kalır. Context kapanışı kendi isteklerini iptal eder; stale
  context/cihaz dönemi yeni native kaynaklara erişemez. Capability ve cihaz
  geneli istatistikler V2 sınırına taşındı. Native arayüz ABI **14** oldu.

Doğrulama kanıtları:

- Debug bütün CTest hedefleri **26/26**: `build/frontier-async-final-all-tests.log`.
  Yeni native script ABI/SDK derlemesi de bu koşunun parçasıdır.
- İlgili ASAN/UBSAN world/extract/graph/resource/async/lifetime **6/6**:
  `build/frontier-async-final-headless-asan.log`. Async başsız hedefi **31**
  assertion içerir: bağımsız padding/output bütçesi, kota, iptal/bekleyen
  storage, allocation exception rollback, yabancı context/thread, target pin,
  tekrar poll, context kapanışı ve cihaz epoch değişimi.
- `verification/async-readback-final`: üç backend doğruluk/parite **33/33**.
  Yeni native test13×7 asimetrik görüntü, padding/sol-alt origin, aynı target'a
  sonraki çizim, ters tüketim sırası, ID destroy/pin, quota, cancel, context
  close ve ham RHI hedefinin destroy/reuse sonrasında eski görüntüyü sınar.
  Yeni readback kontrolleri tam piksel eşitliği ister; tolerans yükseltilmedi.
- `verification/async-readback-queues`: ASAN üç backend,1/2/3 kare üç backend ve
  Vulkan device-local = **13/13 backend yapılandırması**. Test binary SHA'ları
  suite başı/sonu sabittir. İlk33/33 ve sandbox kaynaklı başarısız CTest
  günlükleri korunur; normal oturumda son26/26 geçişi esas alınır.
- Python rapor/güç/eşleştirme kontrolleri **27/27**:
  `build/frontier-async-python.log`. Yeni karşılaştırma testi, genel ilerleme
  varken tek backend gerilemesinin de raporda kalmasını zorunlu kılar.
- Debug tüm hedefler, Release editör/Player/benchmark ve ilgili sanitizer
  hedefleri derlendi. Homebrew bağımlılıklarının macOS26/minimum12 link
  warning'i sürer; Windows/Linux veya minimum macOS doğrulaması değildir.

Kaynak checkpoint'i `async-readback-source.tar.gz` ve SHA manifestleri altında
**510 kaynak dosyası /25 binary SHA** ile saklanır. `async-readback-changes.json`
önceki lease sürümünden19 kaynak farkını kaydeder. Release benchmark kopyaları
`MyEngineFrontierBench-async-readback` ve `MyEngineRenderBench-async-readback`
olarak donduruldu. Eski ABI13 lease arşivi/binary'leri değiştirilmedi.

Kullanıcı şarjı bağlayıp FPS ölçümünü yeniden yetkilendirdi. Eşleşmiş tanı
`measurements/async-kernel-paired`162/162 ve18/18 exact image tamamladı;
ancak324 koşul kaydının37'si thermal1. Legacy108/108 ve42/42 image koşusunda
18 tur kaydının14'ü thermal1. Bu eski kapı nominal dışı duruma izin veriyordu.
Ham +%0,79/-%0,35 farklar kontrollü FPS kazancı/gerilemesi değildir.
`async-readback-conditions-audit.json` sonradan tespit edilen koşul değişimini
kaydeder; orijinal ölçümler silinmedi veya yeniden yazılmadı.

Metal moving/depth2 alarmı6 tur10s +2s ile12 koşuda araştırıldı;24/24 thermal0.
İlk p99 artışı tekrarlanmadı; ortalama FPS -%0,71 [CI -%1,42,-%0,03] küçük
düşüşü açık kaldı. Multitex eski/yeni/aynı binary kopyası kontrolü18 uzun
koşu ve2 exact image tamamladı;42 kaydın21'i thermal1 ve aynı binary'de%10
civarı oynamalar var. Koddan kaynaklanan kesin bir neden saptanmadı.

Ölçüm kapısı artık **nominal0** ister, fair1 ve bilinmeyen durumu reddeder.
Legacy araç capture/calibration/timing başı ve sonunda koşul kaydeder.
Yeni negatif/koşul geçişi testleriyle Python **29/29**, son bütün CTest
**26/26** geçti (`build/frontier-async-nominal-final-*`). Native motor kodu ve
frozen ABI14 benchmark binary'leri bu ölçüm aracı düzeltmesiyle değişmedi.

Yeni `measurements/async-static-nominal`9/9 koşu,3/3 exact image ve18/18
thermal0 ile geçti: GL1438,Metal2509,Vulkan1262 FPS. Upload0,draw10;
CPU draw Metal0,00742/Vulkan0,00767 ms. Vulkan submit0,07117 ve slot wait
0,68442 ms; Metal0,00188/0,37725 ms. Profil önceliği submit/senkronizasyon/
render-target geçişine daraltıldı. `VULKAN_STATIC_DIAGNOSIS.md` somut kod
yerlerini ve hipotezleri kaydeder; henüz optimizasyon veya kök neden kanıtı yoktur.

Açık kapsam: RGBA16F/HDR, backbuffer, kare içinde enqueue; async upload ve
region; graph producer/consumer transfer planlama; ortak queue/completion
semantiği; device recovery; bütün native fiziksel byte/residency sayaçları.
Mevcut FPS kernel'i ticket kullanmaz: bu deney native asenkron capture hızını
veya sahne içi readback kullanan uygulamanın kazancını ölçmez. Legacy renderer
varsayılan kaldı; tam feature/runtime göçü ve **7 aşamanın bütün kabul kapıları**
halen tamamlanmadı. Bu dilimde commit/push yapılmadı.
