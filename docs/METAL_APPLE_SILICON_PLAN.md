# Apple Silicon / Metal uygulama planı

Tarih: 28 Ekim 2026. Durum: uygulamada; işaretlenmemiş kapılar tamamlanmış değildir.
Kullanıcı tercihleri: Metal 4 + eski Metal uyumluluğu; geniş sahnede Vulkan'a
en az %20 üstünlük hedefi. Commitler yerel, GitHub'a push yok. Vulkan'ın kirli
çalışma ağacı ve son hata-matrisi WIP'i korunur.

## Hedef, referans ve kabul

Ana sonuç gerçek Scene/ECS/legacy renderer içindir; Frontier statik sprite
kernel sonucu bütün renderer başarısı sayılmaz. Aynı görüntü, çözünürlük,
görünür nesne, hareket dizisi ve ortak instrumentation politikası kullanılır.
Güçlü Vulkan yapılandırması bağımsız ön taramada seçilip kabul öncesi sabitlenir;
yavaş varsayılan Vulkan karşılaştırmasıyla hedef kazanılmış sayılmaz.

Referanslar `bench/results/2026-10-28-metal-apple-silicon/before.json` içindedir.
Kaynak yedeği `before-source.tar.gz`; dört frozen benchmark/test binary'si,
SHA'lar ve önceki Vulkan WIP'in sınırı korunur. Test baseline'ı WSI doğrulanmış
pakettir; son Vulkan WIP'in yalnız derlendiği unutulmaz.

## 1. Ölçüm ve profil

- [ ] Metal/Vulkan frozen kaynak ve binary SHA; gerçek GPU, OS, SDK ve etkin
  Metal API'si, frame depth, shader/binding/storage yolları kaydedilir.
- [ ] CPU hazırlığı/encode/submit, slot/drawable wait, GPU, render/compute/blit
  encoder sayısı, pipeline/tahsis/upload baytları gerçek işlemlerden sayılır.
- [ ] Instruments/Metal GPU profili, shader süresi/register baskısı, bellek
  bant genişliği ve GPU boşluklarını zamanlama kabulünden ayrı inceler.
- [ ] Scene benchmark'ın native termal ve wall_end_ms kayıtları performans
  runner'ına bağlanır; Frontier ve Scene CSV şemaları birbirine karıştırılmaz.

## 2. Güvenlik ve sahiplik

- [ ] Texture/target/buffer/sampler/shader/pipeline oluşturma transactional;
  native ve CPU metadata hatalarında eski kaynak/bütçe korunur.
- [ ] nil command/encoder/native nesneye iş kaydedilmez. Başarısız draw/upload
  sessiz başarı sayılmaz. Init geri dönüşü ile submit sonrası cihaz hatası
  ayrılır; gönderim sonrasında API değiştirilmez.
- [ ] Her gönderim fiziksel kaynak sürümlerini GPU bitene kadar tutar. Frame
  yuvası tam bir kez bırakılır. Callback yok edilmiş MetalDevice'e erişmez.
- [ ] waitIdle/shutdown frame, upload, readback ve native UI segmentlerini
  boşaltır. Aktif karede kapanış da deadlock veya erken kaynak bırakmaz.
- [ ] Enjeksiyon: texture/sampler/staging/command/encoder/metadata/handle,
  shader/pipeline/buffer, frame submit/compute/readback hata sınırları.

## 3. Shader ve CPU maliyeti

- [ ] Tek `.metal` built-in kaynak; CMake metallib ve aynı kaynaktan gömülü MSL
  üretir. Offline araç yoksa gömülü kaynak, custom shader'da runtime MSL korunur.
- [ ] Unlit/single/solid/lit/SDF/custom için gerekli arayüzler; kullanılmayan
  lighting, normal yönü ve varying kaldırılır. Function constants/PSO cache.
- [x] Tek renkli sprite packed/flat yolu; doğrulanmış beyaz 1x1 doku için
  örneklemesiz solid yol. Gradient/SDF/custom/uyumsuz içerik genel yol.
- [ ] Kamera/uniform frame arenasından paylaşılır; içerik/revizyonla lighting
  ve texture tablosu cache. Revision0 bilinmeyendir, yeniden hazırlanır.
- [x] Mevcut Metal renk hesabı ve FP32 geometri/UV/hassas ışık hesabı korunur.
  Tolerans büyüterek veya genel fast-math/FP16 ile kabul verilmez.

## 4. Metal 4 yürütücüsü ve uyumluluk

- [ ] Ortak kaynak/shader yönetimi, legacy ve Metal4 yürütücüsü. Dış backend
  kimliği Metal, public handle/NativePass sözleşmesi ve ABI15 korunur.
- [ ] `MYENGINE_METAL_API=auto|legacy|metal4`; geçersiz değer hata. Metal4
  macOS26+ ve gerçek destekle etkinleşir. Zorlanan desteklenmeyen yol hata;
  auto yalnız kabul edilmiş cihaz profilini seçer. Minimum macOS yükselmez.
- [ ] Frame başına reusable allocator/command buffer/arena/retained-resource
  listesi. Allocator yalnız GPU tamamlanınca reset. SDK yoksa legacy derlenir.
- [ ] Argument table + immutable/versioned argument buffers; persistent
  residency queue'da, transient residency submission'da. Residency hazard
  senkronizasyonu değildir. Kaynak erişimleri açık bariyerlerle sıralanır.
- [x] Üç culling fazı tek compute encoder + bariyerler. Draw alpha/Y sırası
  korunur. Culling/indirect sırf mevcut diye otomatik etkinleştirilmez.
- [x] ImGui mevcut native Metal encoder'ını kullanır. Metal4→legacy→Metal4
  geçişleri MTLEvent ile GPU'da sıralanır; CPU wait eklenmez. Frame completion
  ancak bütün segmentler bitince. Native UI bind cache'i invalid eder.
- [ ] API'ye uygun pipeline binary archive; cihaz/OS/shader/options/format/
  feature anahtarı; bozuk/miss cache güvenli yeniden derleme. PSO warmup dışında
  çizim sırasındaki derleme ayrıca sayaç ve hitch olarak raporlanır.

## 5. Unified memory / upload / tile belleği

- [ ] Sık CPU yazılan shared sürümler; GPU ağırlıklı kaynaklarda private.
  Bütün kaynakları shared yapma. Upload-only alanlarda write-combined adayını
  ayrı ölç; CPU okunan readback alanında kullanma.
- [x] Upload çağrıda sahiplenilir; kopyalar gruplanıp ilk tüketiciyle GPU'da
  sıralanır. Normal upload CPU wait'leri kalkar. Açık sync readback korunur.
- [x] Kare içi update öncesi draw eski, sonrası yeni içerik; mip zinciri aynı
  sırada güncellenir. Replace/destroy fiziksel sürümleri uçuştaki işte tutar.
- [ ] Pass'ler yalnız bağımlılık/alpha/update/readback sınırları elveriyorsa
  birleşir. LOAD/STORE gerçek içerik ömründen; bilinmeyen kullanımda korumacı.
- [x] Capture sunumdan önce staging'e kopyalanır. Sampled/exported hedefler
  okunabilir kalır; memoryless yalnız pass-local attachment için.
- [ ] Tampon/hedef havuzları güvenli tamamlanma sınırında tekrar kullanılır;
  sabit işte warmup sonrası native tahsis büyümesi olmamalı. Aliasing yalnız
  çakışmayan ve dışarı kaçmayan transient ömürler için.

## Doğrulama matrisi ve üretim seçimi

1. Aynı Metal referansına exact0; backendler arası mevcut toleranslar. Renk/
   alfa65536 kombinasyon, gradient/projective, sampler/mip, SDF, lights/normal/
   shadow, HDR/bloom, retained/indexed/ordered/custom ve native UI sınanır.
2. Ömür/hata testleri, active shutdown, resize/minimize/offscreen, depth1/2/3;
   Metal API+Shader Validation; ayrı ASAN/UBSAN; Editor/Player/native modül.
3. Mevcut12 WIDE senaryosu+Level1/3,720p/1080p/4K:42 zorunlu vaka. Ayrı
   Frontier static/moving/ysort4K. Senaryo adıyla backend yolu seçilmez.
4. Nominal6 eşleşmiş tur, en az10s+2s warmup; AC, boşalmayan pil, low-power0,
   başlangıç/bitiş termal0. Dinamikte backendler eşit frame/trajectory.
5. Sustained static/moving/ysort/multitex/lights/glow+Level1/3;6 çift en az120s,
   nominal başlangıç; state1/2 ve yavaş kareler kalır;3'te partial kanıt+stop.
6. FPS bütün wall-time+GPU drain. Her case eşit ağırlık; eşleşmiş tur bootstrap.
   Geniş matris ve sıcak grubunda Metal/Vulkan oranı CI95 alt sınır>=1.20.
   Eski Metal veya Vulkan'a karşı ortalama/p95/p99 CI ile doğrulanmış >%5
   kayıp engelleyici. Ortalama kazanç tek sahne kaybını gizleyemez.
7. Belirsiz sonuçta6 ek çift; hâlâ belirsiz yol deneysel. Metal4 auto seçimi
   optimize legacy'ye karşı da doğrulanmış kazanç gerektirir. %20 tutmazsa
   gerçek kazanç raporlanır; hedef tamamlandı sayılmaz.
8. Kaynak/binary manifest, raw sonuç/termal/PNG/log ve kalan işler kaydedilir.
   Kanıtlar korunur; yeniden üretilebilir build çıktıları SHA sonrası temizlenir.

## Kaynaklar

- [Metal4 core API](https://developer.apple.com/documentation/metal/understanding-the-metal-4-core-api)
- [Metal4 game engine optimizasyonları](https://developer.apple.com/videos/play/wwdc2025/254/)
- [Argument buffers](https://developer.apple.com/documentation/metal/improving-cpu-performance-by-using-argument-buffers)
- [Apple GPU render-pass optimizasyonları](https://developer.apple.com/videos/play/wwdc2023/10125/)
- [Command buffer gönderim sayısı](https://developer.apple.com/library/archive/documentation/3DDrawing/Conceptual/MTLBestPracticesGuide/CommandBuffers.html)
- [Komutların kaynakları tutması](https://developer.apple.com/documentation/metal/mtlcommandbufferdescriptor/retainedreferences)
- [Compute dispatch bellek bariyerleri](https://developer.apple.com/documentation/metal/mtlcomputecommandencoder/memorybarrier%28scope%3A%29)

## 29 Ekim uygulama kaydı

Devam noktası ve kanıtların kapsamı:
`bench/results/2026-10-28-metal-apple-silicon/RESUME.md`.
Metal4 ve optimize sprite yolu hâlâ opt-in; `auto` legacy/reference kullanır.
%20 hedefi veya bütün planın bittiği iddia edilmez.

Yeni paketler: 64 kopya/8 MiB sınırında dış-frame upload gruplama, tamamlanan
upload komutlarını yeni yüklemelerde emekli etme; Metal4 native compute ve tek
encoder'da üç culling fazı; ImGui'nin ham doku sürümünü GPU ömrünce tutma;
native feedback kontrolü; UI sonrası viewport/scissor ve Metal4'e dönüş.
8 MiB bir gönderim sınırıdır, toplam uçuş belleği bütçesi değildir.

Release Editor/Player/benchmark build'i geçti. İki API × depth1/2/3:18/18
native kontrol, API+Shader Validation açık. ASAN/UBSAN:2/2; eski dar harici
CoreGraphics suppression'ı korundu, engine suppression eklenmedi, leak testi
kapalı. Gerçek ImGui testi düzeltmeden önce viewport/scissor kaybını yeniden
üretti; başarılı sonuçlar `verification-ui-*`, hata kanıtı
`verification-ui-before-state-fix` altında korunur.

42 nominal +8 uzun termal vaka, güçlü Vulkan ön seçimi, ayrıntılı GPU profili,
pipeline archive, upload havuzu/toplam bütçe ve genişletilmiş hata matrisi
henüz tamamlanmadı. Batch raster MSL offline; culling/bloom hâlâ gömülü runtime
MSL kullanır. İşaretli maddeler uygulanan ve hedefli sınanan davranışlardır;
bütün platformların veya geniş performans kapısının kabulü anlamına gelmez.

## 29 Ekim — büyük adayların uygulanması ve hızlı FPS

Kaynak/binary checkpoint,90 koşuluk4K tanı, doğruluk ve sanitizer kanıtları:
[uygulama raporu](../bench/results/2026-10-29-metal-implementation/RESULTS.md).
Moving eski Metal’e göre yaklaşık%19, glow%32 hızlandı; multitex güçlü iki Vulkan
ayarı arasındaki hızlısına göre%27 önde. Static ve lights gerilemeleri var;
%20 genel üstünlük kabul edilmedi. Bütün yeni hızlandırmalar opt-in kalır.
Kullanıcının toparlama isteğiyle duruldu; son static epoch kısa devresi derlendi,
yeni GPU/perf kabulü bekliyor.42 nominal+8 sustained kapısı tamamlanmadı.
