# Render backend'leri ve performans doğrulaması

## 28 Ekim: asenkron RGBA8 readback

`RendererContext::enqueueReadback(targetId/targetLease, maxBytes)` belirli
offscreen hedef sürümünü tutan typed `ReadbackTicket` üretir. İstek yalnız
kare kaydı dışında verilebilir. `pollReadback(ticket, image)` GPU'yu beklemez:
`Pending` çıktıyı değiştirmez; `Ready` sıkı RGBA8, sol-alt kökenli resmi verir
ve ticket'ı tüketir. Başarısız tamamlanma da ticket'ı tüketir. Kimlik context,
generation ve cihaz dönemiyle korunur; enqueue/poll/cancel owner thread ister.
Bir ticket'ın kopyası bağımsız bir istek değildir.

`cancelReadback(ticket)` public kimliği hemen geçersizleştirir. Backend,
tamamlanmamış kopyanın staging buffer'ını GPU tamamlanana kadar tutar.
Context kapanışı kendi isteklerini iptal eder; cihaz kapanışı kalan native
işleri açıkça drain eder. Enqueue/poll/cancel/collect yollarında `waitIdle`,
queue wait veya bloklayan fence beklemesi yoktur. Ready sırasında CPU resmi
oluşturma/kopyalama maliyeti vardır; asenkron, CPU maliyetinin sıfır olduğu
anlamına gelmez. Kaynak hedefin public kimliği silinse de kuyruktaki kopya
eski içeriği korur.

`RenderDeviceOptions::readback` cihaz kurulmadan önce ayarlanır. Varsayılan
bütçe **128 MiB staging / 64 istek**; sıfır byte veya sıfır istek özelliği
kapatır. Bütçe bütün context'lerde ortaktır; iptal edilen ama GPU'da bekleyen
istekler dahil sayılır. `maxBytes` sıkı CPU çıktısının ayrıca üst sınırıdır.
Metal'in padded satırları staging bütçesinde tam boyutuyla yer alır.
`capabilities().asyncReadback` format/kare/backbuffer desteğini ve limitleri;
`readbackStats()` cihazın staging, peak, completed/failed/cancelled ve teslim
edilen byte sayaçlarını verir. Sayaçlar gerçek resident bellek veya sürücü
allocation hizalamasını kapsamaz; teslim edilen CPU resimleri çağırana aittir.

Native yollar OpenGL PBO + sıfır süreli fence sorgusu, Metal shared buffer +
blit command buffer durumu ve Vulkan staging + ayrı command pool/fence'tir.
Vulkan'da transfer-write → host-read bariyeri ve host-coherent bellek kullanılır;
fence gözlemi tek başına host görünürlüğü sağlamaz
([Vulkan synchronization](https://docs.vulkan.org/spec/latest/chapters/synchronization.html)).
Vulkan readback buffer'ları genel suballocation pool'una girmez; iptal ve
allocation hatasında staging rezervasyonu bağımsız geri alınabilir.

Şimdilik HDR/RGBA16F, backbuffer ve kare içi enqueue açıkça unsupported'tur;
senkron capture'a otomatik dönüş yoktur. Async upload, region upload, graph
producer/consumer zamanlaması, ortak completion token ve device recovery
bu değişiklikle tamamlanmış değildir. Eski renderer varsayılan kalır.
Native script modülleri güncel **ABI 14** ile yeniden derlenmelidir.

`tools/frontier_measure.py --baseline <frozen-FrontierBench>
--baseline-source <source-sha256.json>` aynı 4K/1m kayıt/100k görünür kernel
işini eski/yeni binary'de dönüşümlü sırayla çalıştırır. Eşleşme round, mode,
backend ve depth üzerinden kurulur; her koşudan önce/sonra güç/termal durum ve
binary/source hash korunumu kaydedilir. Önce/sonra ve backend görüntüleri
kesin eşitlik ister; gerilemeler toplu ortalama kazancının altında gizlenmez.
Kontrollü macOS ölçümünde AC, boşalmayan pil, düşük güç kapalı ve **thermal
state0** zorunludur; fair/state1 ve bilinmeyen durum da reddedilir. Legacy
performans aracı artık yalnız tur sonunda değil her koşu öncesi/sonrası bu
durumu kaydeder. Aynı binary kontrolünde termal0→1 geçişi ve büyük CPU/FPS
oynaması görüldüğü için eski karma termal deneyler kabul kanıtı değildir.
Bu kernel işinde readback ticket kullanılmaz; ölçüm asenkron capture hızlanması
veya tam renderer kabulü değildir (`accepted=false`).

## 27 Ekim: V2 kaynak sürümleri ve sized transfer

`RendererContext` texture, target, instance, split-sprite ve shader için typed
kimlik ve immutable CPU lease sağlar. `lease(id)` belirli allocation sürümünü
tutar. Texture/shader replace yeni native nesneyi başarıyla kurduktan sonra
kimliğin güncel sürümünü değiştirir; eski lease eski içeriği korur. Lease'li
instance/sprite update copy-on-write yapar; lease yoksa mevcut update yolu
korunur. `destroy(id)` kimliği hemen geçersizleştirir; son CPU okuyucu bitene
kadar native nesne yaşar. GPU kullanımları mevcut backend retirement yoluyla
korunur. Bütün eski RHI ham kaynaklarının bu modele göçü henüz bitmemiştir.

Lease kopyaları worker'a ve snapshot'a taşınabilir. Son referans yalnız
silme kuyruğuna ekler; `collectGarbage()` render thread'inde RHI'ya bırakır.
Snapshot/graph executor bu kuyruğu toplar. Context kapanışı bütün native
erişimi geçersizleştirir; sonradan bırakılan lease metadata'sı RHI çağrısı
yapmaz. Context'in kendisi owner thread'inde ve doğru cihaz seçiliyken
kapatılmalıdır; başka current device'a native silme gönderilmez.

`ItemData::material.textureVersion/normalVersion`, `RenderView::shadowVersion`
ve graph'ın `GraphTextureDesc::importedVersion` alanları kaynak sürümünü
tutar. Packet cache aynı paketteki bütün texture slot'larını pinler.
Graph ID import'larını yürütme başında sabitler; callback içindeki destroy
sonraki pass'i backbuffer'a yönlendiremez. ID ve lease üzerinden gizlenmiş
aynı hedef import'u çizimden önce reddedilir. Typed shader kaynak sahipliği
çalışır; V2 snapshot custom-material/reflection yürütücüsü henüz tamamlanmadı.

V2 texture create/replace artık `TextureUpload{descriptor, dataBytes,
rowStride}` alır. `rowStride=0` sıkı dizilimdir; son satırın arkasında padding
istenmez. Null kaynak yalnız allocation içindir ve byte/stride sıfır olmalıdır.
Kaynak veri çağrı dönmeden tüketilir; geçersiz span okunmaz ve başarısız
replace eski sürümü korur. `readback(targetLease, maxBytes)` explicit senkron
capture'dır: bütçe önceden kontrol edilir, sonuç RGBA8/sol-alt köken/stride
ile doğrulanır. Async readback ayrı ticket arayüzüyle yukarıda anlatılır;
async upload ve region upload henüz uygulanmadı. Bu bölümün ilk kontrol
noktası ABI 13'tür; güncel kaynak ABI 14'tür.

`lifetimeStats()` CPU sürümlerini, emekli lease'leri ve tahmini allocation
baytlarını ayrı gösterir. RHI'ya bırakıldıktan sonra hâlâ GPU retirement
kuyruğunda yaşayan fiziksel nesneler bu V2 sayacında tutulmaz; gerçek resident
bellek ve bütün native in-flight byte sayımı henüz tamamlanmamıştır.

## 26 Ekim: ortak kare kuyruğu ve toplu performans doğrulaması

`AppConfig::renderDevice.frameDepth`, `FrameDepth::Auto/One/Two/Three` olabilir.
Metal/Vulkan Auto 3 yuva kullanır; OpenGL kuyruğunu sürücü yönetir ve
`GraphicsDevice::framesInFlight()` 0 döndürür. Ayarlar yalnız cihaz kurulmadan
önce `configure()` ile değişir. Tanı önceliği `MYENGINE_FRAMES_IN_FLIGHT=0..3` →
Vulkan için eski `MYENGINE_VK_FRAMES_IN_FLIGHT` → AppConfig → Auto şeklindedir.
0 Auto demektir. `MYENGINE_GPU_TIMESTAMPS=0|1` üç backend için ortak ölçüm
anahtarıdır; varsayılan 1 korunur. Timestamp kapatma render algoritması kazanımı
sayılmaz. Yeni RHI yerleşimi ve kalıcı çizim sırası arayüzü nedeniyle native
modüller güncel **ABI 14** ile yeniden derlenmelidir.

`tools/render_performance.py --stage integrated` bütün değişiklikleri bir arada,
korunmuş önceki binary ile 720p/1080p geniş sahne grubunda karşılaştırır. Üç
eşleşmiş tur, en az 1 saniye hedef ölçüm ve kaynak/binary kimlikleri kullanılır.
Hareketli yüklerde bütün seçenekler aynı simülasyon kare sayısını çalıştırır.
Değişmeyen yerleşik yüklerde her kare aynı işi yaptığı için aynı hedef süre
kullanılır; çok hızlı backend yüzünden OpenGL'e gereksiz uzun koşu yüklenmez.
Toplam FPS son GPU drain'ini içerir; yakalama ve dosya yazımı dışarıdadır.

Kullanıcının güncel kararıyla toplu başarı ölçütü, önce/sonra genel hız oranının
%95 güven aralığı alt sınırının 1 üzerinde olması, aynı backend'de görüntünün
korunması ve açıklanmamış engelleyici gerileme bulunmamasıdır. Ortalama/p95/p99
sürelerinde güven aralığıyla kanıtlanan %5 üzeri gerilemeler ayrıca listelenir;
mutlak ms alt sınırı küçük karelerde kaybı gizlemez. Her sahnede güncel OpenGL'den
%25 üstünlük ayrı hedef olarak raporlanır; altı eşleşmiş turla güven aralığı alt
sınırının 1,25'e ulaşması gerekir. `--stage proof` altı tur / 10 saniye / 2 saniye
ısınma ile uzun doğrulama içindir. Önceden var olan pan çapraz-backend farkı,
aynı backend önce/sonra eşitliğinden ayrı gösterilir; toleranslar artırılmaz.

```bash
python3 tools/render_performance.py --stage integrated --baseline build/render-before-hotpath/MyEngineRenderBench --out build/render-integrated
python3 tools/render_performance.py --stage proof --baseline build/render-before-hotpath/MyEngineRenderBench --out build/render-proof
./build/mac-release/MyEngineRenderBench vulkan --only ysort --count 50000 --frame-depth 3 --instrumentation full
```

`--instrumentation full` varsayılanı GPU ve render aşama ölçümlerini açar;
`throughput` bunları kapatır ve çıktıda açıkça etiketlenir. `slot_wait_*`,
`submit_*`, `present_*` CPU çağrı süreleridir; girişten ekrana gecikme değildir.
Doku/hedef bellek değerleri tahminidir. Vulkan `buffer_reserved_bytes`, engine'in
ayırdığı buffer belleğini kapsar; diğer backend'lerde bu alan bilinmiyorsa null
olur. Sürücü iç belleği sayılmaz. `device_memory_allocations`, `buffer_pool_hits`
ve `gpu_order_draws` kaynak kullanımını ve seçilen yolu doğrulamaya yardım eder.

Metal/Vulkan, uygun Y-sort kök sprite katmanlarında transform/görünüm verisini
kalıcı GPU akışlarında tutar; CPU radix sırası 8 baytlık kayıt/materyal indeksleri
olarak gönderilir. Bu yol 4096+ sıradan sprite, mevcut 16 doku yolu ve desteklenen
cihazlar içindir. İndeksli 256 doku, özel shader ve desteklenmeyen sahneler mevcut
çizimi kullanır. Varsayılan yol sıralanmış instance akışıdır. M4'te aynı
binary ile yapılan kısa Y-sort karşılaştırmasında bu yol vertex pulling'den
yaklaşık %1–2 hızlı bulundu. `MYENGINE_GPU_ORDER=1` GPU indeks yolunu açıkça
etkinleştirir; `0` veya değişkenin yokluğu instance akışını seçer. Bu seçim
gerçek GPU sıralaması değildir: her iki yolda da Y-sort CPU'da yapılır.
OpenGL kirli
aralıkları tamamlanan buffer sürümlerine yükler; en fazla üç sürüm ve güvenli tam
orphan geri dönüşü vardır. `MYENGINE_GL_RANGE_UPLOADS=0` eski tam yüklemeyi seçer.

Vulkan küçük host-visible buffer'ları hizalı 2 MiB sayfalardan alt tahsis eder;
boşlukları birleştirir ve bellek tipi başına en fazla bir boş sayfa saklar.
`MYENGINE_VK_BUFFER_POOL=0` ayrı tahsise döner. Ayrık GPU'da sprite verisi
staging üzerinden device-local sürümlere aktarılır; birleşik bellekte doğrudan
yazılır. `MYENGINE_VK_DEVICE_LOCAL_STREAMS=1` staging yolunu tanı için zorlar.
Beyaz 1×1 doku içeriği kanıtlanan Vulkan özelleştirmesi açıktır;
`MYENGINE_VK_SOLID_TEXTURE=0` kapatır. Half-I/O, Vulkan fused bloom ve ek HDR
hedef sürümleri isteğe bağlı kalır. Son ölçümler ve sınırlamalar:
[26 Ekim sonuçları](../bench/results/2026-10-26-render-performance/RESULTS.md).

Editör ve oyun için backend ayrı seçilir. **Ayarlar → Editör → Çizim**, editörün backend'ini değiştirir; yeni seçim yeniden başlatınca uygulanır. **Ayarlar → Proje → Görüntü → Oyunun çizim arka ucu**, ayrı pencerede çalıştırılan ve dışa aktarılan oyunu belirler. Derlenmemiş seçenekler devre dışıdır. Çalışan backend, seçimin kaynağı ve varsa geri dönüş nedeni editör ayarlarında gösterilir.

Öncelik: `--rhi` komut satırı → `MYENGINE_RHI` → kayıtlı tercih → platform varsayılanı. `auto`, daha düşük öncelikli tercihi geçersiz kılar ve platform varsayılanını seçer. Örnekler:

```bash
./build/mac-debug/MyEngine.app/Contents/MacOS/MyEngine --rhi metal
MYENGINE_RHI=opengl ./build/mac-debug/MyEngine.app/Contents/MacOS/MyEngine
./build/mac-debug/MyEngine.app/Contents/MacOS/MyEngine --rhi vulkan --project Templates/sonfener
```

Uygulama istenen backend'i açamazsa diğer derlenmiş backend'leri dener ve nedeni gösterir. Ölçüm ve grafik testleri **geri dönüş yapmaz**: seçilen backend çalışmıyorsa koşu başarısız olur. macOS Vulkan, MoltenVK üzerinden çalışır; bu sonuçlar yerel Windows/Linux Vulkan performansını kanıtlamaz.

Yeni native ışık eleme uygulaması ve kısa sonuçları: [32 hareketli ışık deneyi ve ana sahne gerileme kontrolü](../bench/results/2026-10-24-light-grid/RESULTS.md). Metal/Vulkan 16×16 dünya hücresinde 32-bit maskelerle yalnız ilgili ışıkları işler; CPU küçük maskeleri hazırlar, GPU set bitlerini artan ışık sırasıyla gezer. Bu fiziksel GPU tile belleği veya tam 3D clustering değildir. 8'den az ışık ve yoğun örtüşmede tam listeye dönülür. Normal map, gölge ve alpha sırası korunur. Global 32 ışık sınırı ve public shader prefix'i değişmez; native uniform verisi 1040 bayt artar. `MYENGINE_TILED_LIGHTS=0` tanı için eski döngüyü seçer.

24 Ekim radix ve bloom uygulamasının [ölçümleri, doğrulaması ve açık işleri](../bench/results/2026-10-24-render-fused/RESULTS.md) kaydedildi. 50 bin hareketli Y-sort sahnesi üç backend’de 2,42–2,49× hızlandı; bu kazanım bütün sahnelerde aynı oranı kanıtlamaz. Vulkan’ın bazı ana sahne hedefleri ve hareketli kamera görüntü farkı açıktır. [Önceki kapanış](../bench/results/2026-10-24-render-closeout/RESULTS.md) ve [23 Ekim toparlama kaydı](../bench/results/2026-10-23-render-recovery/RESULTS.md) korunur.

## Uygulanan render yolları

- **Kalıcı sprite paketleri:** uygun katmanlarda instance verisi GPU'da tutulur. Transform, renk, UV, flip, sampler, blend ve doku bilgisi değer üzerinden karşılaştırılır; doğrudan bileşen alanına yazan mevcut script'ler değişiklik bildirimi gerektirmez. Yalnız değişen paketler yüklenir. Transform değişikliği UV, atlas çözümü ve paketlenmiş renkleri yeniden hesaplamaz. Ardışık eş geometrilerin sin/cos sonucu tam hassasiyetle tekrar kullanılır. Büyük gruplarda hazırlık ve değişen paketlerin sınır hesabı JobSystem ile paralel yapılır; GPU çağrıları ana iş parçacığında kalır.
- **Adaptif görünürlük:** küçük veya çoğu görünmez sahnelerde CPU culling kullanılır. Yoğun kök sprite gruplarında üç backend de kalıcı paket sınırlarını eler ve rasterizer'ın kırpmasını kullanır. Bu yol, Mac'teki kontrollü tanıda compute sıkıştırmadan daha hızlı çıktı; kamera hareket ederken instance verisi yeniden yüklenmez.
- **Sırası korunan GPU compaction seçeneği:** Metal/Vulkan compute, yerel prefix scan → grup prefix scan → scatter aşamalarıyla görünür instance'ları sıkıştırır ve indirect draw argümanlarını üretir. Şeffaf sprite sırası korunur. `MYENGINE_GPU_CULLING=1` ile zorlanır ve piksel testleriyle doğrulanır. Ölçülen ucuz 2D quad iş yüklerinde ek dispatch maliyeti nedeniyle varsayılan değildir.
- **Kareye ait mapped arena:** geçici instance verisi Metal/Vulkan upload alanına doğrudan yazılır. Kalıcı tamponlar sürümlenir; GPU'nun kullandığı içerik değiştirilmez ve tamamlanan sürümler yeniden kullanılır.
- **Descriptor ve pipeline tekrar kullanımı:** Vulkan doku descriptor'larını fiziksel kaynak revizyonuyla önbellekler; aynı handle ile doku yenilemek önbelleği geçersiz kılar. Sık kullanılan built-in pipeline çeşitleri başlangıçta hazırlanır. Disk pipeline cache'i aygıt/sürücü UUID'si ve shader kimliğiyle ayrılır; bozuk veya eski kayıt boş cache'e döner.
- **Shader çeşitleri:** ışıksız ve tek dokulu built-in çizimler daha küçük fragment yolları kullanır. Işıksız Metal/Vulkan vertex yolları normal yönü ve ekran UV'si hesabını atlar; Vulkan bunu pipeline specialization constant ile yapar. Vulkan varsayılan renk hesabı FP32'dir. FP16 deneysel olarak zorlanabilir; karma alpha/mesh paketlerinde 1/255 fark ürettiği için kesin görüntü eşitliği profilinde otomatik seçilmez. Özel shader'lar tam yolu kullanır.
- **Güvenli kaynak ömrü:** Vulkan buffer emekliliği tamamlanmış fence seri numarasına bağlıdır. Metal completion ve Vulkan query sonuçları kare kimliğiyle alınır; aynı GPU örneği tekrar sayılmaz.

Normal map, nine-slice, özel malzeme veya uygun olmayan dönüşümler mevcut çizim yolunu kullanır. Alpha, katman, hierarchy ve Y-sort sırası değişmez. Uygun yalın kök sprite’larda transform ve görünüm GPU’da ayrı 32 baytlık akışlardır; dönüş değişikliği UV/renk akışını yenilemez. Genel quad ve compute-culling yolu mevcut 64 baytlık düzenini korur. Bu tekniklerin her sahnede hızlanma sağlaması beklenmez; kabul kararı aşağıdaki ölçümlerle verilir.

RHI sanal arayüzüne birleşik HDR küçültme, compute yazılabilir hedef ve indeksli sprite gönderimi eklendiği için native script modülü ABI revizyonu önce **7** oldu; 26 Ekim startup/veri yerleşimi ile **12**, 27 Ekim V2 kaynak sürümleri/sized transfer ile **13** oldu. Eski modül güvenli biçimde reddedilir; script'leri yeniden derlemek gerekir.

Vulkan üç karelik kaynak kuyruğu kullanır; bu, CPU/GPU örtüşmesini artırırken iki kareye göre ek bir karelik kaynak ve bekleyen iş alanı tutar. Metal geçici command buffer/drawable/encoder nesnelerini dar autorelease scope'larında bırakır. Script modülü kopyaları süreç kimliğine ait alt klasörde tutulur; bir editörün temizliği başka süreçte yüklenmekte olan modülü silemez.

Tanı için ortam değişkenleri:

| Değişken | Kullanım |
|---|---|
| `MYENGINE_RENDER_REFERENCE=1` | Kalıcı sprite paketlerini kapatır; aynı backend'de piksel doğruluk referansı sağlar. Optimizasyon öncesi binary'nin yerine geçmez. |
| `MYENGINE_GPU_CULLING=0` / `1` / `2` | CPU görünürlük / compute compaction / kaba paket + raster clipping tanı yolları. Varsayılan adaptif seçimdir. |
| `MYENGINE_TILED_LIGHTS=0` / `1` | Native bölgesel ışık maskelerini kapatır / adaptif yolu açar (varsayılan). Yoğun örtüşme yine tam listeye döner. |
| `MYENGINE_Y_SORT=compare` / `radix` / `auto` | Y-sort algoritmasını seçer; varsayılan auto, 4096 ve üzeri öğede kararlı radix kullanır. |
| `MYENGINE_VK_FLOAT16=1` | FP16 renk aritmetiği deneyi; karma alpha/mesh golden'ında 1/255 farkı biliniyor. Varsayılan kapalı. |
| `MYENGINE_VK_NO_FLOAT16=1` | Açık FP16 deneyini de kapatır ve FP32 yolunu zorlar. |
| `MYENGINE_VK_VALIDATION=1` | Vulkan validation layer ve debug messenger; bulunamazsa hata. |
| `MYENGINE_PIPELINE_CACHE_DIR` | Vulkan disk cache dizinini değiştirir. |

## Kalıcı kayıtlar ve bildirimli güncellemeler

Yalın kök sprite sahnelerinde kayıtlar generational entity kimliğiyle korunur; ECS adresleri kareler arasında saklanmaz. Değişmeyen sıralı listeler ve paketler yeniden kurulmaz. Hierarchy, özel materyal, nine-slice, normal map ve karışık şekil sahneleri mevcut çizim yoluna döner. Y-sort, görünürlük, katman, doku/sampler/blend ve oluşturma/silme değişiklikleri kayıtları gerektiği ölçüde yeniler.

Paralel hazırlıkta değişiklik bayrakları sprite başına ortak atomik yazmak yerine iş parçası başına bir kez yayınlanır. Bileşen havuzları yalnız hazırlık çağrısı süresince ödünç alınır; her sprite için registry tip tablosu tekrar aranmaz ve ECS adresleri sonraki kareye saklanmaz. Yoğun görünürlük yolunda yalnız hareket, bütün kayıtların görünürlük taramasını tetiklemez; paket sınırları güncellenir. Bildirim kuyruğu entity neslini de doğrulayan seyrek indeksle çözülür; yoğun değişikliklerde kayıtlar ek indeks listesi kopyalamadan doğrusal işlenir. Özel sprite geri dönüşünden çıkarken paketler yeniden kurulur. Debug denetimi yeni kurulan kaydı kaçırılmış yazım saymaz ve geçerli Tracked modunu korur.

Varsayılan `Compatibility` modu doğrudan bileşen yazımlarını her kare değer üzerinden denetler. İsteğe bağlı `Tracked` modu bildirim kuyruğundan çalışır:

```cpp
scene.setRenderUpdateMode(entity.getHandle(), RenderUpdateMode::Tracked);
{
    auto edit = scene.editTransform(entity.getHandle());
    edit->position.x += 10.f;
}
// Ham referans elde tutulup sonradan değiştiriliyorsa:
scene.markRenderDirty(entity.getHandle(), RenderDirty::Transform);
```

Script’te `setRenderUpdateMode`, `editTransform`, `editSprite`, `markRenderDirty` yardımcıları bulunur. Mevcut `setPosition`, `translate`, `setRotation` ve mutable component erişimleri bildirim üretir. Fizik/interpolasyon, tween, animasyon ve editör değişiklikleri bildirimlerle bütünleşir. Bildirimler ana thread’de toplanır; render hazırlığı işçileri ECS yapısını değiştirmez. Tracked modu açıkken ham yazımın bildirilmesi kullanım sözleşmesidir; Debug kaçırılan yazımı yakalar, nesneyi Compatibility’ye döndürür ve bir kez uyarır. Eski kod için bu moda geçiş zorunlu değildir. Mod ve kuyruk sahne dosyasına kaydedilmez.

Metal/Vulkan iki GPU akışını bağımsız sürümler. Güvenli eski bir sürüme dönüldüğünde kaçırılmış aralıkların birleşimi mevcut kanonik veriden yüklenir. Geçmiş 32 revizyonla sınırlıdır; yetersiz geçmiş tam akış yenilemesine döner. Paket başına 32’den çok ayrı aralık tek tam aralık olarak aktarılır. OpenGL aynı ayrılmış yerleşimi kullanır; güvenli orphaning ile yalnız değişen akışı bütünüyle yeniler. Bu backend farkı aktarım sayaçlarında saklanır.

Post-processing aynı Dual-Kawase filtresini ve HDR hedeflerini korur. Tam 2:1 küçültmede piksel merkezi dört komşu texelin ortasına denk gelir: prefilter'ın dört okuması ve downsample'ın merkez/köşe ağırlıkları tek doğrusal filtreli okumaya indirgenir. Tek sayılı boyutlarda genel filtre kullanılır; upsample değişmez. Bu indirgeme üç backend'de de uygulanır ve önceki filtreyle mevcut 1/255 post toleransında karşılaştırılır. Tamamen yazılan hedeflerde Metal/Vulkan gereksiz yükleme yapmaz; additive upsample içeriği korur. Post shader’ları geçiş ve composite özelliklerine göre uzmanlaştırılır. Vulkan post descriptor’ları fiziksel doku revizyonuyla önbelleklenir.

Vulkan render hedefi yazımlarını önce fragment örneklemesine görünür kılar; hazır shader'ların sonraki vertex işini gereksiz yere durdurmaz. Özel shader doku okuması gerektiğinde vertex görünürlüğü ayrıca ve dynamic rendering kapsamı dışında sağlanır. Dış/native pass bütün bekleyen hedefler için bu yükseltmeyi yapar. Transient, retained ve mesh yolunda aynı karede render hedefinden vertex örnekleme testleri ve synchronization validation bu sözleşmeyi denetler.

Metal/Vulkan, uygun boyutlarda bloom'un ilk 2–4 seviyesini tek compute çağrısında üretebilir. Metal'de varsayılan açıktır. Vulkan'da ortalama kazanımına rağmen ölçülen p95/p99 gerilemesi nedeniyle varsayılan kapalıdır; deneysel yol `MYENGINE_FUSED_BLOOM=1` ile açılır. 8×8 iş grubu ara değerleri paylaşımlı bellekte küçültür; her seviyede RGBA16F yuvarlaması korunur. Global atomik veya iş grupları arası bağımlılık yoktur. Tek sayılı küçültmeler ve desteklenmeyen cihazlar aynı raster filtresine döner. Bu, [SPD'deki bölgesel paylaşımlı bellek yaklaşımından](https://gpuopen.com/fidelityfx-spd/) yararlanan, motorun filtre sözleşmesine özel bir uygulamadır; AMD SDK entegrasyonu veya bütün piramidi tek çağrıda üretme iddiası değildir. OpenGL ortak filtre iyileştirmelerini korur.

İsteğe bağlı post-processing ara hedef sürümleme tamamlanma seri numarasını kullanır: aynı boyutta en çok üç sürüm, toplam en çok 12 zincir tutulur. Böylece yeni kare önceki karenin okuduğu HDR hedeflerini gereksiz yere üzerine yazmaz. Bellek sınırına ulaşılırsa mevcut senkronizasyonla güvenli yeniden kullanım sürer. Compute yazma izni yalnız küçültme hedeflerine verilir; sahne ve ekran kopyası sıradan HDR hedefleridir. `MYENGINE_FUSED_BLOOM` ve `MYENGINE_POST_VERSIONS` başlangıç ortamında `1` ile ilgili yolu açar, `0` ile kapatır; birleşik bloom varsayılanı Metal açık, Vulkan kapalıdır; HDR hedef sürümleme iki backend’de de varsayılan kapalıdır. Metal’de ayrı deneme, tek senkronize zincirin sürümlü zincirden daha hızlı olduğunu gösterdi; sürümlü bloom’un p95 gerilemesi de varsayılanda tutulmadı. Ölçüm ortam kaydı bu değerleri saklar. Vulkan deneyinin daha yüksek throughput sonucu, başarılı p95/p99 kabulü diye sunulmaz.

CPU kayıtlarında GPU quad verisi ayrı dizidedir; değişmeyen sprite'ların denetimi bu veriyi her kare taramaz. Bu iyileştirme üç backend'e de uygulanır. Birleşik bloom testleri 2/3/4 seviyeyi, kısmi iş gruplarını, HDR içeriği, kaynak/hedef çakışması reddini ve tekrar kullanımı eski geçişlerle karşılaştırır.

Y-sort, hem yalın kök sprite hem genel/hiyerarşik çizim yolunda küçük Y/index dizilerinde kararlı 4 × 8-bit CPU radix sıralaması kullanır. 4096 altı listelerde `stable_sort` kalır. Scratch kapasitesi tekrar kullanılır; zaten sıralı girdi ve değişmeyen byte geçişleri erken tamamlanır. Eşit Y ve ±0 çizim sırasını korur; NaN değerleri kararlı olarak sona yerleştirilir. Ek scratch maliyeti 8 bayt/öğedir. `MyEngineYSortTests`, bağımsız referans sıralamayla sınır boyutları, rastgele bitler, negatif değerler, sonsuz, NaN ve eşitlik sırasını denetler; `--bench` izole sıralama ölçümü yapar. Sahne FPS sonucu ayrı ölçülür:

```bash
python3 tools/render_suite.py --profile coverage --scenarios ysort --count 50000 \
  --baseline build/render-before-fused/MyEngineRenderBench --out build/ysort-proof \
  --frames 120 --seconds .5 --warmup 30 --warmup-seconds .1 --reps 3 --max-seconds 60
```

## Doğruluk

```bash
cmake --preset mac-debug -DMYENGINE_BUILD_BENCH=ON
cmake --build --preset mac-debug --parallel 4
ctest --preset mac-debug
python3 tools/render_checks.py --build build/mac-debug --out build/render-checks --validation
```

`render_checks.py`, derlenmiş backend'lerin her birini gerçekten açar. Kalıcı/indirect yolun referansla piksel eşitliği; 4095/4096/8193/10000/10001 sprite; alpha sırası; doğrudan bileşen değişiklikleri; Y-sort/hierarchy; yeniden paketleme; doku yenileme; uçuştaki tampon güncelleme/silme; resize/minimize/restore denetlenir. Ayrıca batch, post, ışık, şekil, özel shader ve viewport görüntüleri backend'ler arasında karşılaştırılır. Günlükler, PNG'ler, fark görüntüleri, binary SHA-256 ve sonuçlar çıktı dizininde kalır. Başarısız sürücü atlanmaz.

Hareketli kayıt regresyon kontrolleri bütün sprite'ların hareketini, CPU/yoğun görünürlük geçişlerini, kamera değişimini ve bildirimli nine-slice geri dönüşünü kapsar. Önbellek yeniden kurulurken Tracked modunun korunması ayrıca doğrulanır; gerçek bildirimsiz yazımın Debug geri dönüşü ayrı sınanır.

Sanitizer derlemesi:

```bash
cmake --preset mac-asan -DMYENGINE_BUILD_BENCH=ON
cmake --build --preset mac-asan --parallel 4
ctest --preset mac-asan
ASAN_OPTIONS=detect_leaks=0:abort_on_error=1:strict_string_checks=1:detect_stack_use_after_return=1 \
UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
python3 tools/render_checks.py --build build/mac-asan --out build/render-checks-asan --validation
```

Bu macOS kurulumunda CoreGraphics `pdf_lexer_scan`, SDL/AppKit pencere açılışında sistem tema PDF'sini okurken ASan taşması bildirdi. İlk izler `build/render-checks-asan/` içinde korunur. Bu sistem sorunu için isteğe bağlı, yalnız o fonksiyona ait `tests/asan-macos.supp` bulunur. Yeniden koşarken `ASAN_OPTIONS` değerine `:suppressions=tests/asan-macos.supp` eklenir ve farklı bir çıktı dizini kullanılır. Motorun sanitizer enstrümantasyonu açık kalır. Bu istisnayla alınan sonuçlar istisnasız sanitizer sonucu diye sunulmaz. Mekanizma: [Clang ASan harici kütüphane istisnaları](https://clang.llvm.org/docs/AddressSanitizer.html#suppressing-reports-in-external-libraries).

## Kısa ve kontrollü performans protokolü

Varsayılan `quick` profili **6 senaryo × 3 backend × 3 tekrar** çalıştırır. Her koşu en az **360 kare VE 1 saniye**, ısınma **60 kare VE 0,2 saniye** sürer. Önceki binary eklenirse 54 yerine 108 ana zamanlı koşu olur. Tam kısa profile Tracked static/moving için üç backend’de 18 ayrı ek koşu dahil edilir; bunlar ana Compatibility karşılaştırmasına karıştırılmaz. Tipik hedef birkaç dakikadır; bütün yakalama ve ölçüm bölümünün varsayılan **300 saniye sınırı** vardır. Süre dolarsa rapor eksik olur ve kabul verilmez. Bu kısa karşılaştırma, uzun süreli termal/kararlılık testi diye sunulmaz.

Sabit kısa grup ölçümden önce belirlenmiştir: 100 bin static/moving/sparse ve 10 bin multitex/lights/glow. Hiçbir ana senaryo sonuçtan çıkarılmaz. Her Metal/Vulkan–senaryo çifti en az 1,10× hız ve %95 güven aralığının 1,00× üzerinde alt ucunu sağlamalıdır. Genel alt sınır 1,20× olarak korunur. Tasarım hedefi ayrıca her sahnede 1,25× ve genel ortalamada 2,00× olarak raporlanır. Filtrelenmiş senaryo kümesi genel kabul veremez. p95/p99 ve piksel denetimleri korunur. Uzun `proof`/`full` profilleri yalnız açıkça seçilince çalışır.

Varsayılan offscreen ölçüm Metal drawable veya Vulkan swapchain görüntüsü **edinmez ve sunmaz**. `--window` gerçek pencere yolunu ölçer. İkisi ayrı raporlanır. Zamanlanan bölüm GPU kuyruğunun son işini beklemeyi içerir; ekran okuma, PNG yazma, JSON/CSV ve sıkıştırma dışarıdadır. Ham karelerde CPU, begin/end beklemesi ve tamamlanan GPU zamanı bulunur. OpenGL query ring'i bazı GPU örneklerini kaçırabilir; örnek kapsamı raporda saklanır.

`transform_bytes` ve `appearance_bytes` ayrılmış akışların gerçek API aktarımını sayar; eski sürümün kaçırdığı değişiklikler için gerekli tekrar yüklemeler dahildir. `scanned_records`, `changed_records` ve `rebuilt_orders` kayıt işini gösterir. `gather/cache/order/cull/pack/upload/encode_p50_ms` isteğe bağlı aşama süreleridir; kapsamları yalın kök sprite kayıt yoludur. Desteklenmeyen sahneler toplam CPU/GPU süresinde kalır. `upload_bytes` geometriyi (instance, vertex, index) sayar; doku ve uniform aktarımını kapsamaz. Tampon sayacı API'nin açık depolama ayırma/yenileme işlemleridir; sürücünün iç tahsisleri değildir. Vulkan descriptor sayacı post-processing dahil `VkWriteDescriptorSet` işlemlerini sayar. GPU süreleri örtüşen command buffer'ların gecikmesi, kare ortalaması ise kuyruğu bitirilmiş throughput'tur; GPU süresinin tersinden FPS hesaplanmaz. Coarse/indirect yolda quad sayısı gönderilen adayları sayabilir.

Önceki motoru aynı ölçüm koduyla, render değişikliklerinden **önce** derleyip binary'yi ve kaynak manifestini saklayın. Bu çalışma için dondurulmuş referans `build/render-baseline/` altındadır. Mevcut sürümün `MYENGINE_RENDER_REFERENCE` yolu performans baseline'ı değildir.

```bash
cmake --preset mac-release -DMYENGINE_BUILD_BENCH=ON
cmake --build --preset mac-release --parallel 4

# Varsayılan kısa karşılaştırma; en çok 5 dakika.
python3 tools/render_suite.py --out bench/results/render-quick \
  --baseline build/render-baseline/MyEngineRenderBench --require-acceptance

# Daha da kısa tanı; kabul kararı verilmez.
python3 tools/render_suite.py --profile smoke --out build/render-diagnostic \
  --baseline build/render-baseline/MyEngineRenderBench \
  --frames 240 --seconds 0 --warmup 30 --warmup-seconds 0 --reps 2 --pause 0

# İsteğe bağlı uzun protokol: 6 tekrar; 1200 kare VE 10 sn.
python3 tools/render_suite.py --profile proof --out bench/results/render-proof \
  --baseline build/render-baseline/MyEngineRenderBench

# Hareketli kamera + kalıcı veri: eski baseline'da olmayan ek senaryo.
python3 tools/render_suite.py --profile gpu --out bench/results/render-gpu

# Ayrı ve kısa kapsam taraması: 26 koşul, 3 backend; kabul testi değildir.
# Hareketli Y-sort, %1 entity yenileme, kamera, şekiller, UI, parçacıklar,
# tilemap düzenleme, yoğun alpha, tek sayılı HDR ve gerçek sunum dahil.
python3 tools/render_suite.py --profile coverage --out bench/results/render-coverage

python3 tools/render_suite.py --report bench/results/render-proof
```

macOS'ta priz ve düşük güç modunun kapalı olması başlangıçta ve her zamanlanan koşunun öncesinde/sonrasında zorunludur. AC raporlanırken pil hâlâ `discharging` ise ölçüm reddedilir. Aynı kapı `tools/frontier_measure.py` kernel ölçümüne de uygulanır; güç/termal örnekleri `states.jsonl` içinde tutulur. Derleme, başka benchmark veya GPU testi ölçüm sırasında çalıştırılmamalıdır. Backend sırası turlarda dengelenir. Isınma ve görüntü doğrulama zamanlamadan ayrıdır. Devam etmek için aynı protokol ve binary SHA-256 ile `--resume` kullanılır.

Uzun profilin sabit ana grubu: 100 bin static/moving/sparse ve 10 bin multitex/tilemap/tileedit/text/lights/glow/overdraw. Pencere, UI ve 1080p efekt sonuçları ayrıca raporlanır. Backend'ler arası ve eski/yeni görüntüler toleransla karşılaştırılır; hata tüm çalışmayı başarısız yapar. Kısa profil 16, uzun profil 120 sabit simülasyon karesinden sonra görüntü alır; bu yakalamalar zamanlanan koşulardan ayrıdır.

Kanal toleransı genel olarak 1/255, ışıkta 2/255'tir. Metin için yalnız farklı backend karşılaştırması 2/255 kullanır: dondurulmuş eski OpenGL–Metal SDF çıktılarında da en fazla 2 fark vardır; aynı backend'in eski/yeni metin çıktısı 1 toleransla denetlenir. İlk tanıdaki Metal metni eski Metal ile bit düzeyinde aynıdır. İlk durdurulan koşunun delilleri `build/render-diagnostic/` altında korunur.

`--offscreen-only`, sunum etkisini ayrı incelemek; `--culling cpu|gpu|coarse`, görünürlük yollarını kontrollü karşılaştırmak içindir. Nihai varsayılan yol `auto`dur. `--require-acceptance` kullanıldığında veri toplama tamamlanmış olsa bile performans kapısı geçmezse süreç başarısız döner.

Ana hedef eşit senaryo ağırlığıyla **1,20× geometrik ortalama** ve tur bazlı bootstrap %95 güven aralığının alt ucunun **1,00× üzerinde** olmasıdır. Üç tekrarlı kısa aralığın belirsizliği uzun profile göre daha az veriyle hesaplanır; kapsam `acceptance_scope=quick` olarak saklanır. Hedefi tutturmayan sonuç açıkça işaretlenir. En az üç eşleşmiş tekrarda aynı backend'in eski sürümüne göre ortalama artışı hem %5 hem 0,05 ms’yi aşarsa; p95/p99 artışı hem %5 hem 0,1 ms'yi aşıp turların en az %80'inde tekrarlanırsa engelleyici gerileme sayılır. Tek turdan gerileme kararı verilmez.

`environment.json`, binary kimliği, derleme bayrakları ve donanımı; `source.patch` ve `untracked-sources.json`, kaynak durumunu; `states.jsonl`, güç/termal kayıtlarını; `runs.jsonl` ve sıkıştırılmış `raw/`, bütün örnekleri; `images.json` ve `shots/`, görsel delili taşır. `report.md` ve `summary.json` bu verilerden yeniden üretilir. Termal telemetri okunamıyorsa durum bilinmiyordur.

Windows/Linux'ta Release binary'leri aynı araçla, örneğin `--build build/linux-release --backends opengl vulkan` ile ölçülür. Fiziksel aygıt ve sürücü farklı olduğundan Mac sonuçları bu platformlara taşınmaz.

## Kaynak incelemesi ve mimari tercihleri

Mevcut yol **2D forward rendering** kullanır: sprite rengi ve aydınlatma aynı çizimde hesaplanır. Post-processing ayrıca çalışır. Deferred G-buffer veya clustered/tiled ışık listesi henüz uygulanmış değildir; hareketli sprite yolunun CPU maliyetini bunlar çözmez.

İncelenen birincil kaynaklar ve bu motora yansıması:

| Kaynak | İlgili yaklaşım | Motordaki durum |
|---|---|---|
| [Godot canvas renderer](https://github.com/godotengine/godot/blob/master/servers/rendering/renderer_rd/renderer_canvas_render_rd.cpp), [MultiUmaBuffer](https://github.com/godotengine/godot/blob/master/servers/rendering/multi_uma_buffer.h) | Instance verisi için tekrar kullanılan mapped tamponlar; durum değişince batch ayırma | Mapped arena ve kaynak sürümleme var; transform güncellemesi sabit sprite verisinden ayrıldı. Kod buradan kopyalanmadı. |
| [Godot CPU rendering incelemesi, Eylül 2026](https://godotengine.org/article/rendering-cpu-optimizations/) | CPU/GPU darboğazını ayırma; kare başına gereksiz geometri işi ve kaynak oluşturmayı kaldırma | Ayrı CPU/GPU/kuyruk ölçümü; değişmeyen UV/renk işi kaldırıldı; paket sınırları paralel hazırlanıyor. |
| [Haar/Aaltonen, GPU-Driven Rendering Pipelines, SIGGRAPH 2015](https://advances.realtimerendering.com/s2015/aaltonenhaar_siggraph2015_combined_final_footer_220dpi.pdf) | GPU görünürlük ve indirect çizim ile CPU çizim hazırlığını azaltma | Sırası korunan compute compaction + indirect yol var. Ucuz şeffaf 2D quad'larda dispatch maliyeti ölçüldüğü için adaptif görünürlük varsayılan. Bütün sahnenin GPU tarafından yönetildiği iddia edilmiyor. |
| [Harris/Sengupta/Owens, GPU Gems 3: Parallel Prefix Sum](https://developer.nvidia.com/gpugems/gpugems3/part-vi-gpu-computing/chapter-39-parallel-prefix-sum-scan-cuda) | Scan + scatter ile sırayı koruyan stream compaction | Metal/Vulkan görünürlük yolunda blok scan, blok toplamları ve stable scatter uygulanmış durumda; CUDA kodu kullanılmıyor. |
| [Olsson/Billeter/Assarsson, Clustered Deferred and Forward Shading, HPG 2012](https://www.cse.chalmers.se/~uffe/clustered_shading_preprint.pdf) | Görünürlük bölgelerini gruplayıp bölge başına ışık listesi oluşturma | Çok ışıklı sahneler için aday; bu değişiklikte uygulanmadı. Mevcut 2D aydınlatma forward. |
| [Apple CPU/GPU synchronization örneği](https://developer.apple.com/documentation/metal/synchronizing-cpu-and-gpu-work) | Birden fazla tampon sürümüyle eşzamanlı CPU/GPU çalışması; vertex tamponlarında immutable işaretleme | Üç karelik arena, tamamlanma seri numarasıyla sürüm seçimi ve salt okunur Metal vertex tamponu bildirimi. |
| [Khronos specialization constants örneği](https://docs.vulkan.org/samples/latest/samples/performance/specialization_constants/README.html) | Pipeline derlemesinde kullanılmayan shader işini kaldırma | Fragment ve artık vertex aşamasında ışıksız/tek-doku uzmanlaştırması; özel shader'ın tam yolu korunuyor. |
| [Khronos pipeline barriers örneği](https://docs.vulkan.org/samples/latest/samples/performance/pipeline_barriers/README.html) | Bağımlılığı veriyi gerçekten tüketen shader aşamasına sınırlama | Render hedefleri için color-output → fragment; özel vertex/native tüketici öncesi ek görünürlük. Kaynaktaki hız oranı bu motorun sonucu sayılmaz. |
| [Arm, Bandwidth-efficient graphics, SIGGRAPH 2015](https://community.arm.com/cfs-file/__key/communityserver-blogs-components-weblogfiles/00-00-00-20-66/siggraph2015_2D00_mmg_2D00_marius_2D00_notes.pdf) | Dual filtering ve donanımın bilinear örneklemesini kullanma | Mevcut filtre korunur; motorun tam 2:1 hizalı özel durumunda eşdeğer okuma birleştirmesi uygulanır. |

Bunlar uygulanabilirlik incelemesidir; kaynaklardaki başka donanım/oyun hızları bu motora taşınmaz. Bundan sonraki ışık ağırlıklı iş yüklerinde tiled/clustered forward ayrıca ölçülebilir. Şeffaf 2D için G-buffer, meshlet veya Hi-Z occlusion eklemek mevcut hareketli sahne kazancı olarak sunulmaz.

Yeni `lightgrid` / `lightoverlap` sahneleri 32 hareketli yerel ışık ve tümü örtüşen karşı durumu denetler; coverage toplam 28 koşuldur. Altı ana sahne değiştirilmedi. Aynı binary içinde özelliği ayıran kontrollü ölçüm:

```bash
python3 tools/render_suite.py --profile coverage --scenarios lightgrid lightoverlap \
  --baseline build/mac-release/MyEngineRenderBench --baseline-env MYENGINE_TILED_LIGHTS=0 \
  --out build/light-grid-ablation --frames 180 --seconds .7 --warmup 45 \
  --warmup-seconds .15 --reps 3 --max-seconds 90
```

`--baseline-env` yalnız izinli tanı değişkenlerini baseline süreçlerine uygular ve protokole kaydeder; aynı binary A/B deneyi eski binary ile sürüm gerileme ölçümü değildir. Önceki sürüm karşılaştırması ayrıca dondurulmuş binary ile yapılır.

## 25 Ekim: 256 girişli indeksli sprite dokuları

Metal Tier 2 argument buffer ve Vulkan non-uniform descriptor indexing ile uygun çok dokulu kök sprite paketleri 256 giriş kullanır. Bu sınırlı tablonun 0. girişi beyaz, 255. girişi gölgedir; 254 doku/sampler çifti kalır. Blend/alpha/Y sırası ve 10k quad sınırı korunur. Düşük doku çeşitliliği, özel shader, normal map, hiyerarşi ve desteklenmeyen cihazlar mevcut yolu kullanır. `MYENGINE_BINDLESS=0` tanı karşılaştırması içindir. Native modüller güncel ABI 14 ile yeniden derlenmelidir.

GPU kullanımındaki tablolar değiştirilmez; kaynaklar kare tamamlanana kadar yaşatılır. Debug validation ve ASAN/UBSAN testleri 270 doku, değişken sampler, hareket, gölge, normal fallback, tablo/pool taşması, replace/destroy ve eski pipeline'a dönüşü kapsar. [Kısa önce/sonra ölçümü ve sınırlar](../bench/results/2026-10-25-indexed-sprites/RESULTS.md).
