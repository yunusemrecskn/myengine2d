# MyEngine 2D Render Motoru — Gelecek Teknikler ve Geliştirme Yol Haritası (Roadmap)

Bu doküman; MyEngine 2D motorunun render boru hattı, sahne çizim mimarisi ve arka uçlarında (Metal, Vulkan, OpenGL) performansı daha da üst seviyeye çıkarmak, bilinen uç durumları çözmek ve ileri seviye GPU tekniklerini entegre etmek üzere planlanan teknik adımları ve mimari önerileri listeler.

**24–25 Ekim kod değerlendirmesi:** %10 yalnız kabul alt sınırıdır; tasarım hedefi her ana sahnede 1,25× ve genel grupta 2× olarak korunur. OpenGL'in mutlak performansı da artırılır. Aşağıdaki tahminler ölçülmüş motor kazanımları değildir. Son kodda küçük Y-key/index sıralaması, packed doku/sampler anahtarı, görünüm dışı ışık eleme ve gölge mesafe testinde karekökün kaldırılması vardır; bunlar son doğrulama grubuna dahil edilmiştir. Kararlı CPU radix sort iki Y-sort yoluna da uygulandı ve kısa ölçümleri tamamlandı. Bölgesel 2D ışık maskeleri artık Metal/Vulkan’da uygulanmış ve ölçülmüştür. Metal/Vulkan için 256 girişli indeksli doku tablosu da uygulandı; aşağıdaki kapsam ve kanıt kaydı esas alınır. Paralel komut kodlama henüz uygulanmadı.

Bu tur ayrıca Metal/Vulkan'da ilk 2–4 bloom seviyesini paylaşımlı bellekte tek compute çağrısında üreten yol, tamamlanma seri numarasıyla HDR hedef sürümleme ve CPU sprite kayıtlarından GPU quad verisini ayırma uygulandı. Birleşik bloom Metal’de varsayılan açık, Vulkan’da p95/p99 gerilemesi nedeniyle isteğe bağlıdır. HDR hedef sürümleme iki backend’de de isteğe bağlıdır: Metal’de de son eşleşmiş p95 denetimi ve dört seçenekli ayrıştırma testi tek zinciri destekledi. Bunlar async compute veya tam render graph değildir. Ayrıntılar ve kısa ölçüm protokolü: [RENDER.md](RENDER.md).

**25 Ekim Vulkan takip araştırması — duraklatıldı:** Strip, flat packed renk, subgroup bloom ve lazy layout adayları sınandı; kazanç/doğruluk gerekçeleriyle varsayılana alınmadı. Beyaz doku özelleştirmesi ile 16-bit renk stage I/O yalnız opt-in olarak duruyor. GPU timestamp sıklığının varsayılanı her kare; tanı ölçümü render algoritması kazancı sayılmaz. [Deney kararları ve devam noktası](../bench/results/2026-10-25-vulkan-next/RESULTS.md). Vulkan'ın bütün ana sahnelerde üstünlüğü tamamlanmadı.

---

## 1. Kısa Vadeli Düzeltmeler ve Parite İyileştirmeleri

### 1.1. Hareketli Kamera (`pan`) Alt Piksel Parite Farkının Giderilmesi
* **Mevcut Durum:** 100 bin sprite içeren hareketli kamera (`pan`) testinde, OpenGL ile Metal/Vulkan arasında alt piksel seviyesinde (~%2.8) piksel farkı oluşmaktadır.
* **Kök neden henüz kanıtlanmadı.** NDC derinlik dönüşümü native vertex shader'larda zaten uygulanır; bu fark tek başına XY uyuşmazlığını açıklamaz. OpenGL varsayılan olarak zaten yarım-tamsayı piksel merkezleri kullanır: [Khronos koordinat sözleşmesi](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_fragment_coord_conventions.txt). Otomatik bir half-pixel düzeltmesi varsayılmamalıdır.
* **İzlenecek çözüm:** Vertex konumları, UV interpolasyonu, en yakın komşu örnekleme sınırları ve derleyicinin kayan nokta işlemleri ayrı denemelerle karşılaştırılacak. Aynı backend'in eski binary, yeni binary ve referans yolu görüntüleri bit düzeyinde eşittir; sorun bu turdaki optimizasyonlardan önce de vardır.
* Pixel-snapping ayrı bir görsel tercih olabilir; kamera hareketini değiştirerek parite hatasını kapatmak için kullanılmayacak. `centroid` değişikliği de delil olmadan genel çözüm sayılmayacak. Tolerans gevşetilmez.

### 1.2. Vulkan Glow / Bloom Pass İnce Ayarı
* **Mevcut Durum:** Son üç tekrarlı ana grupta Vulkan glow/OpenGL eşleşmiş oranı **0,993×**; Vulkan yaklaşık %0,7 geridedir. Önceki kapanışta açık yaklaşık %4 idi; farklı turlar doğrudan FPS artışı diye birleştirilmez. Birleşik küçültme ortalamayı iyileştirdi, ancak p95/p99 gerileme kapısını geçemedi. Bu nedenle Vulkan varsayılanına alınmadı; ham başarısız sonuçlar korunur.
* **Uygulanacak Çözüm:**
  * Raster örnekleme için `SHADER_READ_ONLY_OPTIMAL`, compute storage yazımı süresince `GENERAL` kullanılır. `GENERAL` bütün kullanım yerlerinden kaldırılacak bir hata değildir; kaynak/hedef aşama ve erişim bağımlılıkları doğrulanır.
  * Tam hedef yazımında `DONT_CARE` zaten uygulanmıştır; additive upsample mevcut içeriği korur. Yeni hedef, geçiş sayısını ve kareler arası kaynak beklemesini azaltmaktır.

---

## 2. Orta Vadeli Mimari İnovasyonlar (Performans Çarpanı)

### 2.1. GPU'da Quad Açılımı ve Ayrık Instance Akışları — Uygulanmış
* Normal quad yolu zaten **64 bayt instance** kullanır; dört köşe vertex shader'da üretilir. Sprite yolu **32 bayt transform + 32 bayt appearance** akışlarına ayrılmıştır.
* Yalnız transform değiştiğinde 100 bin sprite için yeni veri **3,2 MB/kare**, appearance aktarımı sıfırdır. Güvenli eski GPU sürümüne dönüldüğünde kaçırılmış aralıkların yüklenmesi ek maliyet yaratabilir. Hiçbir şey değişmiyorsa geometri aktarımı sıfırdır.
* Bu mevcut koda yeniden uygulanacak 128→32 bayt dönüşümü değildir; %75 ek kazanım veya bant genişliği darboğazının tamamen ortadan kalkması iddia edilmez. Sonraki sıkıştırma/vertex-fetch değişiklikleri tam hassasiyet ve piksel paritesiyle ayrı ölçülmelidir.

### 2.2. Kararlı CPU Radix Sort — Uygulanmış ve Ölçülmüş
* Kök sprite ve genel/hiyerarşik sahne yolları, 8 baytlık Y-key/index dizileri üzerinde **4 × 8-bit LSD radix** kullanır. Histogramlar tek taramada hazırlanır; aynı byte değerine sahip geçişler ve zaten sıralı girdinin yeniden dağıtımı atlanır. 4096 altındaki listelerde karşılaştırmalı kararlı sıralama korunur; bu eşik muhafazakâr bir seçimdir, bütün cihazlar için optimum olduğu iddia edilmez.
* Eşit Y değerleri ve ±0 için orijinal sıra korunur; ±sonsuz doğru sıralanır, NaN değerleri sondaki kendi kararlı sırasını korur. Kalıcı scratch dizisi 8 bayt/öğe ek bellek tutar (50k için yaklaşık 0,4 MB); histogram yaklaşık 8 KiB stack kullanır.
* Dokuz tekrarlı izole CPU ölçümünde hareketli ızgara verisinin sıralaması 10k/50k/100k için **3,14× / 3,81× / 4,49×** hızlandı. Bunlar toplam FPS oranı değildir.
* Üç tekrarlı 50k hareketli Y-sort sahnesinde önceki binary → yeni sürüm: **OpenGL 273→661, Metal 286→712, Vulkan 282→696 FPS**. Bu toplam kazanca küçük key/index dizileri, CPU kayıt/veri ayrımı ve radix birlikte dahildir; tamamı radix'e atfedilmez. Görüntü kapısı geçti, ortalama/p95/p99 gerileme eşiği aşılmadı. Bu kısa tanı bütün sahnelerin kabulü değildir.
* [Ham sonuç ve sınırlar](../bench/results/2026-10-24-render-fused/RESULTS.md), [50k sahne raporu](../bench/results/2026-10-24-render-fused/ysort-50k/report.md). `MYENGINE_Y_SORT=compare|radix|auto` ile karşılaştırma yolu seçilebilir. AMD'nin [GPU radix tekniği](https://gpuopen.com/fidelityfx-parallel-sort/) algoritmanın ayrı bir GPU uygulamasıdır; burada AMD GPU kodu entegre edilmedi.

### 2.3. Bölgesel 2D Forward Işık Eleme — Uygulanmış ve Ölçülmüş
* **Yöntem:** Metal/Vulkan’da 16×16 dünya hücresi, hücre başına 32-bit ışık maskesi. CPU ışık merkezli binning yapar; native fragment shader `ctz` / `findLSB` ile yalnız set bitlerini artan ışık sırasıyla işler. Bu, GPU'nun fiziksel tile belleği veya compute ile hazırlanmış 3D clustered renderer değildir. Mevcut 32 ışık sözleşmesinde küçük CPU işi ek GPU dispatch/barrier gerektirmez.
* **Doğruluk:** Işık AABB'leri hücrelere muhafazakâr atanır; bir hücre güvenlik payı, kenarlarda clamp ve son kesin yarıçap testi kullanılır. Kamera, viewport ve dönüşten bağımsız dünya koordinatları kullanılır. Normal map, gölge, alpha, katman maskesi ve orijinal toplama sırası korunur. 8'den az ışık, geçersiz koordinat veya ortalama hücre doluluğu %75 ve üzerindeyse eski ışık döngüsü kullanılır.
* **Maliyet:** Native uniform bloğuna 1040 bayt eklenir; public/custom shader prefix'i değişmez, ABI 6 korunur. Global 32 ışık sınırı **artırılmadı**. 100+ ışık için ayrı sınırsız liste/taşma/gölge sözleşmesi gereklidir.
* **İzole sonuç:** 32 hareketli yerel ışık, 10k sprite ve dört şeffaf arka plan katmanında açık/kapalı A/B: Metal **937→2511 FPS**, Vulkan **862→2083 FPS**. OpenGL yaklaşık **849 FPS**: native oranları yaklaşık **2,96× / 2,45×**. Tüm ışıkların örtüştüğü karşı örnekte geri dönüş yaklaşık aynı performansı korudu; bu yükte hızlanma iddiası yok.
* **Önceki renderer ile ayrıca doğrulama:** Aynı yeni sahne, kaynak kimliği doğrulanmış eski runtime ile de çalıştırıldı: Metal **915→2503 FPS**, Vulkan **870→2092 FPS**. Eşleşmiş önce/sonra oranı 2,725× / 2,406×; aynı koşudaki native/OpenGL oranı 2,930× / 2,458×. Bu ayrı kontrolün amacı yalnız A/B anahtarına dayanmayan kazanım kanıtıdır; güncel uygulama kodu korunur.
* **Kanıt:** [Ölçüm ve sınırlamalar](../bench/results/2026-10-24-light-grid/RESULTS.md), [aynı binary A/B](../bench/results/2026-10-24-light-grid/ablation/report.md). `MYENGINE_TILED_LIGHTS=0` eski tam listeye döner. Kısa koşular üç tekrarlıdır; bütün olası sahnelerin kabulü değildir.
* **Kaynak:** [Godot clustered/Forward ve mobil render ayrımı](https://docs.godotengine.org/en/4.5/engine_details/architecture/internal_rendering_architecture.html). 3D clustering kavramının 2D için sınırlı, kamera bağımsız uyarlamasıdır; Godot kodu taşınmadı.

---

## 3. Uzun Vadeli ve Arka Uç İleri Düzey Özellikler

### 3.1. Çok İş Parçacıklı Komut Kodlama (Multi-threaded Command Encoding)
* **Öneri:**
  * Motorun yerleşik `JobSystem`'i kullanılarak farklı sahne katmanlarının veya viewport'ların komut listeleri paralel iş parçacıklarında kodlanacak:
    * **Metal:** `MTLParallelRenderCommandEncoder`
    * **Vulkan:** `VkCommandBuffer` (Secondary Command Buffers)
* **Kazanım:**
  * Yalnız encode süresi anlamlı darboğazsa değerlidir; iş bölme, encoder/command pool ve birleştirme maliyeti vardır. 100k moving ölçümünde encode Metal 0,017 ms, Vulkan 0,004 ms iken toplam kare 1,21/1,27 ms: bu sahnede çok thread doğrudan ana darboğazı çözmez. 715 draw içeren multitex yükü ayrı değerlendirilir. Önce çizim sayısını azaltan bindless, ardından kalan iş için immutable komut paketleri, worker başına encoder/pool ve sıralı birleştirme ölçülür.

### 3.2. Bindless Textures / Descriptor Indexing — Uygulanmış, Sınırlı 256 Giriş
* **Yöntem:** Metal Tier 2 argument buffer; Vulkan non-uniform sampled-image descriptor indexing. Vulkan’ın normal sampler limiti yerine desteklenen update-after-bind layout/pool limitleri sorgulanır. Her tablo eksiksiz doldurulur; kullanımdayken değiştirilmez. Bu, sınırsız/global bindless veya indirect multi-draw değildir.
* **Kapsam:** Uygun kök sprite katmanları, aynı blend sırasında 14 normal malzemeyi aşınca 256 girişli tabloya geçer. 0 beyaz doku, 255 gölge için ayrılır; kalan 254 giriş doku/sampler çiftidir. 10k quad ve tablo kapasitesi, blend, katman, görünürlük ve alpha/Y sırası sınırları korunur. Az dokulu sahneler, normal map, özel shader, hiyerarşi ve desteklenmeyen cihazlar mevcut yolu kullanır. `MYENGINE_BINDLESS=0` ile kapatılabilir.
* **Kaynak ömrü:** Metal tablosu fiziksel doku/sampler nesnelerini tutar ve fragment residency bildirir. Vulkan descriptor anahtarı fiziksel bağlama revizyonunu içerir; eski kaynaklar tamamlanma seri numarasıyla emekli edilir. Kare yuvası tamamlanınca önbellek geçersizliği/128 tablo eşiği temizlenir; aynı karedeki tabloların üstüne yazılmaz.
* **Doğrulama:** 270 doku, sampler çiftleri, hareket, Y sırası, saydamlık, blend/katman değişimleri, tiled ışık/gölge ve normal-map fallback için aynı backend açık/kapalı görüntüleri bit eşit. 130 tabloyla pool taşması, kullanımdayken replace/destroy, stale handle, stream sürümleme ve eski pipeline'a dönüş sınandı. Debug validation ve ASAN/UBSAN üç backend’de geçti. RHI sanal arayüzü nedeniyle native modül ABI revizyonu 7; script modülleri yeniden derlenmelidir.
* **Ölçüm:** 10k sprite / 24 doku sahnesinde çizim sayısı 715→1. FPS ve diğer ana sahnelerin gerileme denetimi [bu turun kanıt kaydında](../bench/results/2026-10-25-indexed-sprites/RESULTS.md) tutulur; çizim sayısı oranı FPS oranı değildir.
* **Kaynaklar:** [Khronos descriptor indexing örneği](https://docs.vulkan.org/samples/latest/samples/extensions/descriptor_indexing/README.html), [Apple argument buffer residency](https://developer.apple.com/documentation/metal/tracking-the-resource-residency-of-argument-buffers).

### 3.3. Asenkron Hesaplama (Async Compute) ile Post-Process
* **Öneri:**
  * Post-process (Dual-Kawase Bloom, tonemapping) ve GPU Culling işlemlerini grafik kuyruğu yerine eşzamanlı bir Compute kuyruğunda (`VK_QUEUE_COMPUTE_BIT` / `MTLDispatchTypeConcurrent`) koşturmak.
* **Kazanım:**
  * Compute ve grafik kaynakları paylaşılır; bloom kendi sahne girdisine bağımlıdır. Yalnız bağımsız iş ile gerçek örtüşme varsa kazanç beklenir. Ayrı kuyruk, semaphore ve bellek bağımlılıklarının maliyeti ölçülür. `MTLDispatchTypeConcurrent`, tek başına bağımsız bir compute kuyruğu veya %100 GPU kullanımı garantisi değildir. Mevcut fused bloom aynı kuyruktadır. HDR hedef sürümleme denemesinin başarısız p95 sonucu ayrı kuyruk hızlanmasının kanıtı değildir; bağımsız iş ve GPU trace olmadan varsayılan değiştirilmez.

### 3.4. Deferred / Hibrit Aydınlatma ve Metal Tile Belleği
* Mevcut yol forward + bölgesel 2D ışık elemedir. 2D'de üst üste alpha katmanları için tek G-buffer son görünür yüzeyi saklamakla yetinemez; transparan aydınlatma ve sırası ayrıca korunmalıdır.
* G-buffer hedeflerinin bant genişliği, ışık pass'i ve transparan fallback birlikte ölçülmeden genel deferred geçişi FPS kazanımı sayılmaz. Tam örtüşen 32 ışık karşı örneği bu araştırma için tutulur; bölgesel eleme orada kazanç yaratmaz.
* Metal imageblock/tile shader ile aynı render pass içinde ara veriyi tutmak ayrı bir donanım yoludur. Vulkan subpass/input attachment karşılığı ve taşınabilir fallback gerekir. [Apple TBDR/tile bellek açıklaması](https://developer.apple.com/documentation/metal/tailor-your-apps-for-apple-gpus-and-tile-based-deferred-rendering), [deferred örneği](https://developer.apple.com/documentation/metal/rendering-a-scene-with-deferred-lighting-in-swift). **Henüz uygulanmadı.**

### 3.5. GPU'da Kalıcı Çizim Sırası / Vertex Pulling — Araştırma Adayı
* CPU radix sonrası 50k Y-sort'ta order hazırlığı yaklaşık 0,54 ms, Metal toplam CPU render hazırlığı 0,96 ms; encode yalnız 0,015 ms. Burada GPU'da sıra üretmek, paralel encode'dan farklı bir darboğazı hedefler.
* Stable GPU radix/prefix-scan çıktısı index indirection üzerinden doğrudan çizilirse CPU'ya sonuç okuması ve instance yeniden paketlemesi azaltılabilir. Doku/blend/clip sınırları, eşit Y sırası, GPU buffer sürümleme ve CPU referans yolu korunmalı; compute dispatch + ek vertex fetch maliyeti ölçülmelidir. Mevcut CPU radix bunun yerine silinmez. **Henüz uygulanmadı.**

---

## 4. Takip ve Uygulama Matrisi

| Teknik / Düzeltme | Öncelik | Zorluk Seviyesi | Tahmini Etki Alanı | Hedef Arka Uçlar |
| :--- | :--- | :--- | :--- | :--- |
| **Sub-Pixel Pan Parite Düzeltmesi** | Yüksek | Kök neden araştırılıyor | Mevcut piksel kapısını geçirmek | OpenGL, Metal, Vulkan |
| **GPU Instanced Quad Expansion** | Uygulanmış | — | 64 B instance; hareket için 32 B güncelleme | Metal, Vulkan, OpenGL |
| **Fused Bloom** | Metal açık; Vulkan deneysel | Orta | GPU geçişleri; p95/p99 ayrıca denetlenir | Metal, Vulkan |
| **HDR Hedef Sürümleme** | İsteğe bağlı | Orta | Ek bellek/örtüşme; son ölçüm varsayılanı desteklemedi | Metal, Vulkan |
| **LSD Radix Sort (Y-Sort)** | Uygulanmış | — | Hareketli 50k sahnede toplam 2,42–2,49×; tüm CPU değişiklikleri birlikte | CPU Ortak |
| **Bölgesel 2D Işık Maskeleri** | Uygulanmış | — | Yerel 32 ışıkta A/B 2,68× Metal / 2,42× Vulkan | Metal, Vulkan |
| **İndeksli Doku Tablosu** | Uygulandı, 256 giriş | Yüksek | Çok dokulu kök sprite paketleri; 715→1 draw | Metal, Vulkan |
| **Multi-threaded Encoding** | Koşullu | Yüksek | Bindless sonrası kalan encode süresi | Metal, Vulkan |
| **GPU Kalıcı Sıra / Vertex Pulling** | Araştırma | Yüksek | Y-sort CPU order/paketleme | Metal, Vulkan |
| **Deferred/Tile Belleği** | Araştırma | Yüksek | Yoğun ışık örtüşmesi, G-buffer bant genişliği | Metal, Vulkan |
| **Async Compute** | Bağımsız iş kanıtına bağlı | Yüksek | Gerçek GPU örtüşmesi; gecikme de ölçülür | Metal, Vulkan |
