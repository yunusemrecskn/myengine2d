# Acil Vulkan planı — M4/macOS

Tarih: 28 Ekim 2026. Durum: uygulamada; sonuçları aşağıdaki kayıt belirler.
Ana plan: [Frontier Renderer V2](FRONTIER_RENDERER_V2_PLAN.md).

## Kapsam ve kabul

Öncelik Apple M4/macOS/MoltenVK. Yerel Windows/Linux Vulkan uyumluluğu
korunur; bu bilgisayarda test edilmiş sayılmaz. OpenGL ve Metal geriletilmez.
Vulkan'ın GL'yi geçmesi ve Metal'e yaklaşması/geçmesi ayrı ölçüm hedefleridir;
donanımdan bağımsız sıralama garantisi değildir. FP32 ve mevcut görüntü
anlamı korunur. Hatalı FP16 sonuçlarını kabul etmek için tolerans artırılmaz.
Commitler yereldir, GitHub'a push yapılmaz. Kirli çalışma ağacı korunur.

Başlangıç: ABI14 asenkron readback kontrol noktası. Kaynak manifesti ve
Release benchmark SHA'ları `bench/results/2026-10-28-vulkan-urgent/before.json`.
Asıl kaynak arşivi `bench/results/2026-10-26-frontier/async-readback-nominal-source.tar.gz`.
Eski arşivler, referans binary'ler ve ham ölçümler üzerine yazılmaz.

Nominal statik tanı (4K, 1m kayıt/100k görünür, depth3, 3 kısa tur):

| Backend | FPS | CPU draw ms | Submit ms | Slot wait ms |
|---|---:|---:|---:|---:|
| OpenGL | 1438 | 0,04192 | 0,03188 | 0 |
| Metal | 2509 | 0,00742 | 0,00188 | 0,37725 |
| Vulkan | 1262 | 0,00767 | 0,07117 | 0,68442 |

Her backendde upload0 ve 10 draw. Bu tablo optimizasyon kazancı değil,
profil odağıdır; submit ve slot beklemesi tek başına GPU darboğazını kanıtlamaz.

Güncel compact kaydı: [Üç ana paket, test kapsamları ve kalan işler](../bench/results/2026-10-28-vulkan-urgent/RESUME-all-packages.md).
Bu kayıttan önceki ABI15 kapanışı tarihsel kanıttır. Kullanıcının güncel
hedefi Metal'i görüntü kalitesini koruyarak geçmek ve sürdürülen termal yük
altında sonucu doğrulamaktır. Statik nominal kernel'da6 çift10s+2s testi
geçti: Vulkan adayı2624,82 / Metal2531,97FPS,+%3,67,95%CI[+%3,54;+%3,79],
exact görüntü ve doğrulanmış p95/p99 gerilemesi yok.166 native termal örnek0.
Bu yalnız4K/100k görünür, unlit/beyaz-dokulu statik iş içindir. Sıcak statik
kabulü aşağıda tamamlandı; geniş gerçek-sahne hedefi açık. Üretim varsayılanları değiştirilmedi.

Son devam: `solid-metal-sustained`6 çift120s+2s serisi geçti. Aynı statik
kernel'da Vulkan2099,18 / Metal1847,46FPS,+%13,63,95%CI[+%10,39;+%18,43].
Son çeyrek FPS+%14,73; p95/p99 doğrulanmış kayıp yok.1482 native örnekte0/1
durumları ve bütün yavaş kareler korundu. Bu frozen`*-solid` kaynak/binary
paketinin kanıtıdır; sonradan gelen WSI kodu henüz bu FPS serisine dahil değildir.
Gerçek Scene/ECS, hareket/Y-sort, textured/lit/SDF performans kabulü açık.
WSI paketi42/42, alternatif config3/3 ve ASAN5/5 geçti. Scene termal altyapısı
14/14 CLI/görüntü kontrolünden geçti. En son hata-matrisi WIP kodu yalnız
derlendi; native testleri henüz eklenip çalıştırılmadı. Geniş gerçek-sahne
performansı, son hata matrisi ve üretim seçimi/kapanışı üç açık ana pakettir.
Kullanıcı compact için toparlama istedi; çalışma durduruldu, commit/push yok.

## 1. Ölçüm ve yapılandırma

- [ ] Gerçek loader, ICD, MoltenVK sürümü, GPU limits/features, effective
  descriptor modu ve frame depth kaydedilecek. Kurulu MoltenVK başlangıçta
  1.4.1; otomatik sistem paketi yükseltilmeyecek.
- [ ] Her FPS koşusunun önce/sonrasında AC, pil boşalmıyor, low-power0 ve
  thermal0 zorunlu. State1 veya bilinmeyen durum kabul dışı. Profil/validation
  koşuları zamanlamadan ayrı tutulacak. Kaynak ve binary SHA sabitlenecek.
- [ ] Ayrı `sustained-thermal-v1` protokolü: her backend aynı nominal başlangıç
  kuralını geçer; sonra en az120s kesintisiz yükte state1/2 ve yavaş kareler
  sonuçta kalır. State3 kısmi kanıt korunarak durdurulur. Nominal kapı gevşetilmez.
  Altı eşleşmiş turda toplam FPS, son çeyrek FPS, p95/p99 ve tüm termal geçmiş
  raporlanır. Hareket/Y-sort aynı kare sayısı ve hareket dizisini kullanır.
  Aynı binary, aynı4K/100k görünür iş, aynı kalite; Metal/GL'yi yavaşlatan ayar yok.
  Statik kernel6×120s tamamlandı; geniş sahne ve hareketli iş kapsamı açık.
- [ ] FrameCounters: barrier/layout/pass/submit/pipeline/staging ve retired
  bytes. GPU timestamp kapatılabilir; sayaç maliyeti aynı-binary kontrolüyle
  ayrılacak. CPU encode/submit, GPU ve scheduler beklemesi ayrı değerlendirilecek.
- [ ] Xcode Metal System Trace/Metal araçlarıyla encoder sayısı, command
  buffer örtüşmesi, boşluk ve SPIR-V→MSL maliyeti incelenecek. SDK loader
  üzerinden private `vkGetPerformanceStatisticsMVK(VkDevice)` çağrılmayacak.
  Loader VkDevice ile ICD private handle'ı birbirinin yerine kullanılamaz.
- [ ] MoltenVK settings/env deneyleri gerçek etkinlikle raporlanacak.
  `vkGetMoltenVKConfigurationMVK` global sorgusunda boyut anlaşması yapılacak;
  yalnız dönen tanımlı alanlar okunacak. Bulunamazsa unknown yazılacak.

## 2. P0: hata ve kaynak sahipliği

- [ ] BindImageMemory, command allocate/begin/end, pool/fence reset,
  submit ve wait sonuçları denetlenecek. Null komuta kayıt yapılmayacak.
  Başarısız end/reset/submit sonrasında present veya unsignaled fence wait yok.
- [ ] Texture/RT/buffer oluşturma transactional RAII sahipliğiyle çalışacak.
  Image/memory/staging/view/sampler/metadata/handle publish hatalarında eski
  kaynak korunacak; kısmi nesneler ve byte bütçeleri geri alınacak. Sürücü
  hatasından sonra yürütümü belirsiz submit kaynakları erken bırakılmayacak.
- [ ] BufferRanges allocate, metadata büyütmesini mutasyondan önce yapacak.
  Başarılı allocation'ın release'i allocation gerektirmeyecek. Yeni buffer
  page metadata hataları native memory veya reserved-byte kaçağı yapmayacak.
- [ ] UpdateTexture, create ile aynı mip zincirini yenileyecek. Vulkan, GL ve
  Metal için eski mipi bağımsız fresh-texture referansıyla karşılaştıran test.
- [ ] Lighting revision0 bilinmeyen içeriktir; farklı uniformları aynı cache
  kaydıyla eşleştirmeyecek. Null unlit block kendi cache kimliğine sahip.
- [ ] Sync readback/capture transfer-write→host-read görünürlüğünü sağlayacak.
  Sunulmuş swapchain görüntüsü okunmayacak; capture sunumdan önce alınacak.

## 3. Görüntü durumları ve pass geçişleri

- [ ] Image/mip başına layout, son okuma/yazma stage/access ve completion
  bilgisi. Layout aynı olsa da RAW/WAR/WAW bağımlılığı korunacak.
- [ ] Offscreen endRendering koşulsuz CA→shader geçişi yapmayacak. Gerçek
  fragment/vertex/compute/transfer tüketicisi okuma isteyecek; bariyerler
  render scope dışında ve mümkün olduğunda toplu yazılacak.
- [ ] Tekrar CA kullanımı, LOAD/clear/discard, scissor ve içerik koruması
  doğru olacak. Discard yalnız tüm hedefi örten kullanımda uygulanacak.
- [ ] synchronization2 queried+enabled ise kullanılabilecek; aynı hazard
  modelinden legacy vkCmdPipelineBarrier fallback üretilecek.
- [ ] Native pass sampled-texture/stage bildirimini kabul edecek; eski entry
  konservatif adaptör olarak kalacak. ImGui kullanılan texture setini
  bildirecek. Aktif attachment feedback açıkça reddedilecek.

## 4. Komut havuzları ve MoltenVK

- [ ] Kare başına tek ana graphics submit. Her frame slot kendi command
  pool'una sahip; yalnız fence tamamlanınca pool reset. Upload ve readback
  pool'ları bağımsız. Ortak havuzda uçuşta komut varken reset yok.
- [ ] Auto depth3; manuel1/2/3 korunur. Throughput ve kuyruk gecikmesi ayrı.
- [ ] Synchronous submits0/1 × prefill0/1, yalnız gerçekten etkili
  kombinasyonlarla denenir. UAB özelliği MoltenVK1.4.1'de prefill'i kapatır.
  Immutable non-UAB256 yol yalnız normal descriptor limits256'yı desteklerse
  açılacak. Destek yoksa mevcut indexed/UAB yolu korunur, prefill ineffective
  diye raporlanır. Yanlış native limits aşılmaz.
- [ ] Prefill2/3 otomatik varsayılan değil.3 için uygulama autorelease pool
  sözleşmesi gerekir. Max active Metal command buffers64 ilk deneyde korunur.
  Private Metal API veya sahte device-lost recovery ayarı eklenmez.

## 5. Upload, completion ve descriptor ömrü

- [ ] Genel upload/shader reload yollarındaki queue/device idle kaldırılır;
  owned staging ve tamamlanma ile retirement kullanılır. Explicit sync
  readback ve shutdown drain ayrı sözleşmedir; normal upload kuyruğu boşaltmaz.
- [ ] Başarılı gerçek submit `{deviceEpoch, queue, serial}` token'ı alır.
  Henüz submit edilmemiş kaydın kaynak pin'i ayrı tutulur; serial gerçek
  submit sırasında atanır. Kayıt sırasında one-shot submit olması frame'in
  henüz gönderilmemiş kullanımını tamamlandı gibi gösteremez.
- [ ] Staging, image, buffer ve pipeline son kullanım bitmeden bırakılmaz.
  Shader/pipeline destroy/reload toplu completion retirement kullanır.
- [ ] Descriptor anahtarı fiziksel allocation sürümünü içerir. Aynı texture
  ve UBO yeniden yazılmaz; sınırlandırılmış cache tamamlanmış slot'ta yenilenir.
- [ ] UMA host-visible+device-local zero-copy korunur; gereksiz staging
  zorlanmaz. Discrete GPU için mevcut device-local stream yolu test edilir.
- [ ] Swapchain image-indexed render-finished semaphores korunur. Frame fence
  presentation completion değildir. Resize/minimize güvenliği önce gelir;
  swapchain maintenance desteği doğrulanmadan waitIdle kaldırılmaz.
  M4'te KHR maintenance1 query+enable ve present fence ömrü uygulandı;
  resize/shutdown artık gerçek present fence'lerini de bekler. Legacy device-idle
  fallback korunur ve raporlanır; uzantısız yolun standarttaki present-lifetime
  sınırlaması devam eder. Genel GPU idle kaldırılmadı.

## 6. Shader, pipeline ve draw deneyleri

- [ ] Pipeline cache bütün shader modülleri, varyantlar, cihaz/driver UUID ve
  ilgili MoltenVK config kimliğini içerir. Bilinen format/blend/varyantlar
  ısınma sırasında oluşturulur; ölçümde pipeline yaratılması raporlanır.
- [ ] Mevcut unlit/single/solid-white uzmanlaşması tekrar eklenmez. SPIR-V→MSL
  profilinde IO/storage erişimi ve gereksiz iş aranır; FP32 referansı korunur.
- [ ] Ordinary sprite için `interpolated|flat|packed` renk IO deneyi; packed
  RGBA8 veri fragment'te FP32'ye açılır. Gradyan/mesh/custom/indexed yollarının
  arayüzü değiştirilmez.65.536 renk/alfa kombinasyonu exact karşılaştırılır.
- [ ] UV/türev/texture/lighting IO içermeyen minimal solid sprite programı
  yalnız unlit + beyaz1x1 + non-SDF kanıtıyla seçilir. Kısmi appearance güncelleme
  ve resize bu kanıtı yeniler; bilinmeyen/NaN texCode normal yola düşer.
  SDF var bilgisi full güncellemeye kadar konservatif kalabilir. Blend, projeksiyon,
  renk hassasiyeti ve kare içi doku değişimi immediate referansıyla aynı olmalı.
- [ ] Retained sprite packet cap10k/25k/50k/100k ayrı backend yeteneğidir.
  Immediate/mesh10k sınırı, alpha sırası ve komşuluk kuralı korunur. Daha büyük
  paket CPU draw maliyetini azaltırken GPU performansını düşürebilir; ölçülür.
- [ ] Pulling/indexed/GPU cull/CPU sort/bloom yolları karşılaştırılır.
  Secondary command buffers, worker kayıt, MDI, ek kuyruklar ve frame-local
  hedefler ayrı deneylerdir.10 draw'lık işte varsayılan yapılmaz. Kazanç,
  bellek artışı ve gecikme birlikte değerlendirilir.

## 7. Genel API/ABI

- [ ] FrameCounters alanları, native read declaration ve retained sprite cap
  için tek public ABI kesimi14→15. SDK/native script modülleri yeniden
  derlenir; eski modül açık hatayla reddedilir.
- [ ] Deney anahtarları ve desteklenmeyen/etkisiz ayarlar loglanır. Yalnız
  görüntü ve regresyon kapılarını geçen paket varsayılan olur.

## 8. Test ve performans kabul sırası

1. Headless allocator/hazard/completion testleri. Allocation/map/bind/view/
   sampler/descriptor/command/submit hatalarında rollback, sızıntı, yanlış
   publish ve kilitlenme testi; in-flight update/replace/reload senaryoları.
2. GPU render→sample→render, custom vertex+fragment sampling, ImGui/native,
   LOAD/clear/discard/scissor ve compute bloom. Mip update, farklı revision0
   uniforms ve güvenli pre-present capture bağımsız referans görüntüleri.
3. Async readback enqueue/poll/cancel/shutdown/device epoch/failure,13×7
   padded görüntü ve kaynak hedef reuse. Depth1/2/3, indexed on/off,
   device-local streams, alpha, shader, ışık ve postprocess.
4. Validation+sync validation ve ilgili ASAN/UBSAN. Üç backend mevcut parite
   testleri ve yeni exact fixtures; tolerans büyütmek yok. Windows/Linux
   runtime test edilmediyse bunu açık yaz.
5. Kısa taramayla aday paket seç; ardından eski/yeni ve aynı-binary kontrolü
   ile nominal koşullarda6 eşleşmiş tur/10s +2s ısınma. Statik/hareketli/
   Y-sort ve gerçek Scene/ECS ayrı raporlanır. avg,p95,p99,memory/counters ve
   source/binary SHA; profil/validation açık koşular performans kabulü değil.
6. Toplu ilerleme CI sıfırdan ayrılmalı. Doğrulanmış >%5 avg veya p95/p99
   gerileme varsayılanı engeller. Daha küçük anlamlı düşüşün nedeni araştırılır
   ve raporlanır. Kazancı olmayan deneme kapatılır; güvenlik düzeltmesi FPS
   artışı diye sayılmaz. Vulkan>GL, Vulkan>Metal ayrıca raporlanır.

## 9. İş sırası, disk ve devam kaydı

İlk paket: transactional hatalar + etkili config/sayaçlar + hedef geçişleri.
Sonra command pools/MoltenVK deneyleri, upload/completion, shader/draw ve
son kabul matrisi. Her grubun değişen kaynakları ve test kanıtı ayrı tutulur.
Yalnız gerekli Debug/ASAN hedefleri derlenir. Kaynak, Release referansı ve
kanıtlar korunur; yeniden üretilebilir çıktılar aşama sonunda temizlenir.
Kayıt: `bench/results/2026-10-28-vulkan-urgent/`. Checkboxes ancak ilgili
kapsam ve doğrulama tamamlanınca kapanır; kısmi teslim bütün plan değildir.

## Birincil kaynaklar

- [Khronos pipeline barriers](https://docs.vulkan.org/samples/latest/samples/performance/pipeline_barriers/README.html)
- [Khronos synchronization examples](https://docs.vulkan.org/guide/latest/synchronization_examples.html)
- [Command pools / buffers](https://docs.vulkan.org/samples/latest/samples/performance/command_buffer_usage/README.html)
- [Descriptor management](https://docs.vulkan.org/samples/latest/samples/performance/descriptor_management/README.html)
- [Wait idle / fences](https://docs.vulkan.org/samples/latest/samples/performance/wait_idle/README.html)
- [Pipeline cache](https://docs.vulkan.org/samples/latest/samples/performance/pipeline_cache/README.html)
- [Memory allocation / UMA](https://docs.vulkan.org/guide/latest/memory_allocation.html)
- [Layouts (Mali sonuçları Apple kanıtı değildir)](https://docs.vulkan.org/samples/latest/samples/performance/layout_transitions/README.html)
- [Constant data](https://docs.vulkan.org/samples/latest/samples/performance/constant_data/README.html)
- [Swapchain semaphore reuse](https://docs.vulkan.org/guide/latest/swapchain_semaphore_reuse.html)
- [Swapchain recreation](https://docs.vulkan.org/samples/latest/samples/api/swapchain_recreation/README.html)
- [MoltenVK1.4.1 config](https://github.com/KhronosGroup/MoltenVK/blob/v1.4.1/Docs/MoltenVK_Configuration_Parameters.md)
- [Vulkan flat/integer varying sözleşmesi](https://docs.vulkan.org/spec/latest/chapters/vertexpostproc.html#vertexpostproc-flatshading)
- [Apple termal durum API'si](https://developer.apple.com/documentation/foundation/processinfo/thermalstate-swift.enum)
- [MoltenVK1.4.1 queue](https://github.com/KhronosGroup/MoltenVK/blob/v1.4.1/MoltenVK/MoltenVK/GPUObjects/MVKQueue.mm)
- [MoltenVK config members](https://github.com/KhronosGroup/MoltenVK/blob/v1.4.1/MoltenVK/MoltenVK/Utility/MVKConfigMembers.def)
- [Apple Metal performance](https://developer.apple.com/documentation/xcode/analyzing-the-performance-of-your-metal-app/)
- [Metal tools](https://developer.apple.com/metal/tools/)

## Uygulama kaydı

28 Ekim: başlangıç510 kaynak SHA'sı arşivle eşleşti. Önceki sonuçlar ve
frozen Release binary'leri korundu. Uygulama ve kabul çalışmaları başladı.

### 28 Ekim kapanışı — ABI15 uygulama adayı

Kullanıcının “limit bitiyor toparla” isteğiyle yeni deneyler başlatılmadı.
Planın tamamı bitmiş değildir; performans kabul kapısı açıktır. Yerel
checkpoint ve sonuçlar `bench/results/2026-10-28-vulkan-urgent/` altında.
Commit/push yapılmadı; önceki kullanıcı değişiklikleri korunuyor.

Uygulananlar:

- Texture/RT/buffer/shader oluşturma ve metadata publication için rollback;
  image bind ve one-shot command/fence/submit sonuçlarının denetimi.
  Pool metadata büyümesi native allocation'dan önce. BufferRanges split
  başarısızlığında güçlü rollback ve başarılı allocation'lar için allocation
  yapmayan release. Pipeline/descriptor/arena metadata rezervleri.
- Başarısız frame end/reset/submit sonrasında present yok; cihaz/kare
  kapanır, sonraki begin unsignaled fence beklemeye girmez.
- Frame slot başına command pool, bağımsız upload pool, fence sonrası pool
  reset. Uploadlar queueWaitIdle kullanmaz; staging/command/fence owned
  transfer işi olarak tutulur.64 iş sınırında yalnız ilgili fence beklenir.
- Gerçek submit sonrasında verilen epoch/queue/serial token ve ayrı recorded
  frame pin'i. Texture, buffer ve pipeline retirement bunları birlikte bekler.
  Shader destroy'da pipeline başına deviceWaitIdle kaldırıldı. Native ImGui
  referansı, cached descriptor kullanırken de gelecek kareyi pinler.
- Mip başına writer/read-stage/layout takibi; RAW/WAR/WAW. Offscreen pass
  bitişi artık koşulsuz sampling geçişi yapmaz. Gerçek fragment/vertex/
  compute okuyucusu hazırlık ister. synchronization2 etkin; legacy fallback
  aynı durum modelinden üretilir. Bloom çıktıları gerçek tüketiciye dek GENERAL.
- Native pass explicit read/stage/physical-view bildirimi ve konservatif
  eski adaptör. ImGui yalnız draw data'nın kullandığı descriptor'ları bildirir;
  silinmiş/değişmiş fiziksel texture sürümü de korunur. Feedback reddedilir.
- Üç backendde mip update zinciri ve revision0 lighting cache düzeltmesi.
  Vulkan sync readback/capture host visibility; sunulmuş swapchain görüntüsü
  yerine yalnız pre-present capture okuması.
- Barrier/layout/pass/submit/pipeline/staging/retirement sayaçları ve kernel
  JSON alanları. Retained draw cap API ve10k/25k/50k/100k Vulkan deney anahtarı;
  varsayılan10k korunuyor. Immediate/mesh limitleri korunuyor.
- Pipeline cache bütün built-in modülleri, feature ve sorgulanabilen gerçek
  driver/MoltenVK config kimliğini içerir. FP32 korunuyor.
- ABI interface revision14→15; Debug SDK/script derleme kontrolleri ve Release
  Editor/Player/benchmark derlemeleri. Eski script ABI açık hatayla reddedilir.
- Eşleşmiş ölçüm aracı candidate-only env override ve p95 regresyon kapısı.

Doğrulama:

- `ctest-abi15-session.log`: **27/27** güncel Debug CTest, normal oturumda.
  Sandbox koşusundaki export/yerel-soket hataları normal oturumda tekrarlanmadı;
  başarısız koşunun `ctest-abi15.log` ham kaydı korunuyor.
- `ctest-asan.log`: **8/8** ilgili başsız ASAN/UBSAN.
- `verification-final/results.json`: **39/39** üç-backend doğruluk/parite ve
  altı Vulkan terminal failure senaryosu. Sonrasında eklenen physical pin/cache
  kimliği için `verification-closeout/results.json`: **7/7** güncel Vulkan
  correctness + altı hata senaryosu, validation+sync validation açık.
- `verification-asan/results.json`: güncel kaynakta **3/3** native backend
  ASAN/UBSAN doğruluk. Metal validation açık. Bu koşudaki Vulkan env anahtarı
  yanlış yazıldığı için Vulkan validation kapalıydı; sync validation kanıtı
  ayrı `verification-closeout` koşusudur. Bu ayrım run-configuration.json'da var.
- Bağımsız fresh-texture mip referansı, farklı revision0 uniformları, native
  read/feedback ve35 recoverable allocation/metadata failure işlemi GPU testine
  eklendi. Headless hazard/token testi20 kontrol; allocator OOM/rollback ve
  allocation yapmadan dağınık release testleri eklendi. Whitespace kontrolü geçti.

Başlangıç tanısında eklenen private config getter ilk açılışta çöktü:
loader bilinmeyen extension adına generic physical-device trampoline döndürdü.
Sorgu artık loader proc-address yolundan yapılmaz; yalnız zaten yüklenmiş
MoltenVK ICD içindeki gerçek GLOBAL sembol dlsym ile bulunur ve null instance
ile çağrılır. Dönen struct boyutu denetlenir; private device API çağrısı yok.
Düzeltilmiş smoke ve sonraki GPU testleri başarılıdır.

Doğrulanan cihaz bilgisi: Apple M4, Vulkan1.3.334 / MoltenVK1.4.1,
synchronization2 destekli. Ordinary sampler limiti16, sampled-image limiti256;
bu nedenle immutable combined-sampler256 yolu bu cihazda desteklenmiyor.
Mevcut indexed/UAB256 yolu korunuyor. Global config synchronousSubmits1,
prefill0, argumentBuffers1 gösterdi. UAB açıkken prefill1'in cihazda etkisiz
kalacağı açık loglanıyor. Sistem kütüphanesi yükseltilmedi.

Kalanlar, devam sırası:

1. Release kaynak/binary checkpoint'ini kullanarak nominal AC/state0 altında
   kısa statik eski/yeni + aynı-binary kontrolü. Bu dilimde yalnız256×256 /
   1000-sprite açılış smoke'u var; **FPS kazancı ölçülmedi**. Tarihsel4K
   1438/2509/1262 tablosu yeni adayın sonucu değildir.
2. MoltenVK sync0/1 × prefill0/1 deneyleri. UAB nedeniyle etkisiz
   kombinasyonlar kazanç diye etiketlenmeyecek. Prefill deneyi için indexed-off
   kontrolü ve bu seçimin çok-dokulu sahne maliyeti ayrıca ölçülecek.
3. Retained cap10k/25k/50k/100k; sync2 legacy fallback, depth1/2/3,
   indexed-off/device-local yollarının **yeni kaynakta** ek config doğrulamaları.
4. Metal System Trace; SPIR-V→MSL/encoder/submit/GPU örtüşmesi. xctrace'de
   Metal System Trace şablonu bulundu, henüz capture alınmadı.
5.6 tur10s +2s eşleşmiş kernel ve gerçek Scene/ECS/legacy kabul matrisi;
   avg/p95/p99/bellek/görüntü, anlamlı küçük düşüş ve >%5 regresyon araştırması.
   Performans onayı verilmeyen bu çalışma ağacı henüz adaydır.
6. Swapchain yeniden oluşturmanın allocation failure transaction'ı ve
   presentation-completion extension araştırması açık. Minimize/resize için
   koruyucu extent denetimi eklendi; resize/shutdown/explicit waitIdle drain'i
   korunuyor. Bütün native fault noktaları kapsandı iddiası yok; descriptor/
   pipeline/readback için daha ayrıntılı fault matrisi açık.
7. Secondary/worker/MDI/ek queue/frame-local target deneyleri ancak profil
   gerekçelendirirse. FP16 counterexample'ları nedeniyle otomatik FP16 yok.

Yeni anahtarlar:
`MYENGINE_VK_INDEXED_MODE=off|immutable|uab`,
`MYENGINE_VK_RETAINED_PACKET_CAP=10000|25000|50000|100000`,
`MYENGINE_VK_NO_SYNC2=1`, diagnostic-only `MYENGINE_VK_FAIL=<operation>`.
MoltenVK anahtarları önceki kaynak listesinde. Ölçümde
`tools/frontier_measure.py --current-option KEY=VALUE` yalnız adaya uygulanır.
Debug/ASAN çıktıları disk büyümesini önlemek için kapanışta temizlenir;
kanıtlar, kaynak arşivi ve Release binary'leri korunur.
