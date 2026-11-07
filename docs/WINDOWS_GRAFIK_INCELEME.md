# Windows grafik eşitliği incelemesi — 5 Kasım 2026

**Durum (7 Kasım):** Kontrollü Windows deneyinde +1/1024 ve -1/1024 fazları 20/20 geçti; sıfır faz aynı üç farkı yeniden üretti. Bu nedenle kararlı API karşılaştırması ile sıfır faz sınır tanısı ayrıldı. Güncel Debug/Release kabulü yeniden çalıştırılacak; üretim çizicisi ve toleranslar değiştirilmedi.

## 1. Gerçekte ne başarısız oldu?

[42029518775](https://github.com/MemoryHearth/MyEngine2D/actions/runs/42029518775) koşusunda paketleme, kurulum/kaldırma, taşınabilir zip ve headless kontrolleri geçti. Yazılım sürücülü OpenGL/Vulkan testinde her API'nin doğruluk, pencere ve Vulkan hata enjeksiyonu kontrolleri geçti. Sorun, `render_checks.py` tarafından son görüntülerin API'ler arasında karşılaştırılmasıdır.

Her yapılandırmada 29 kaydın 26'sı geçti. `batch`, `post`, `viewport` eşitlik kapıları da geçiyor; şu üçü geçmiyor:

| Sahne | Farklı piksel (herhangi bir kanal farkı) | Eşiği aşan piksel | En büyük kanal farkı | Korunan eşik |
|---|---:|---:|---:|---:|
| light | 170 / 86016 | 149 | 31 | 2 |
| shapes | 2 / 86016 | 2 | 206 | 1 |
| shader | 90 / 86016 | 52 | 46 | 1 |

Debug ve Release'in aynı API ile ürettiği altı sahnenin PNG dosyaları bayt bayt aynı. Bu bulgu, optimizasyon ayarından veya tek koşuluk rastgele bozulmadan çok deterministik bir örnekleme farkını düşündürüyor; tek başına motorun bütünüyle hatasız olduğunu kanıtlamıyor.

Ortam Mesa 26.2.4 / LLVM 23.1.2 yazılım sürücüleridir (OpenGL llvmpipe ve Vulkan lavapipe). Bu sonuç fiziksel NVIDIA/AMD/Intel GPU üzerinde aynı hatanın varlığı ya da yokluğu anlamına gelmez.

## 2. Piksel ve sahne kodu analizi

Koordinatlar PNG'nin sol üst kökenindedir:

- **Light:** Eşiği aşan farklar `(27,116)`–`(52,148)` içinde, özellikle x=27/32/37/42/47/52 sütunlarında. Bunlar 32×32 normal haritanın 40×40 sprite'a nearest filtreyle uygulandığı bölgedir. Örneğin x=27 piksel merkezi için `(27.5-20)/40*32 = 6`: örnek tam bir texel sınırındadır. Normalde küçük bir örnekleme farkı, normal vektörü ve dolayısıyla ışık renginde büyüyebilir.
- **Shapes:** Yalnız `(254,319)` ve `(255,319)`. Dönüşen çizgi/çokgenin genel kapsaması bozulmuyor; fark alttaki tekrar eden dokulu şeritte. y=319 için dünya y'si `336-319.5 = 16.5`; şerit alt sınırı 6, yüksekliği 12: `(16.5-6)/12*32 = 28`, yine bir texel sınırı. Biri kırmızı, biri koyu komşu texel seçmiş.
- **Shader:** Eşiği aşan 52 piksel x=20 sütununda, y=20..71. İlk renk shader'lı sprite'ın sol sınırı 14, genişliği 52: `(20.5-14)/52*32 = 4`. Doku örneklemesi yine tam sınırda.

**Çıkarım:** En güçlü aday, interpolasyon/sampling hassasiyeti nedeniyle aynı matematiksel texel sınırının farklı tarafına düşülmesi. GPU'daki gerçek UV değerleri okunmadığı için “sürücü hatasıdır” ya da “test kesin hatalıdır” sonucu verilmez. Işık/atan2/gölge yolu baştan değiştirilmedi; önce normal-map örneklemesi ayrıştırılıyor.

Khronos'un [sampling tanımı](https://docs.vulkan.org/spec/latest/chapters/textures.html#textures-unnormalized-to-integer), nearest filtrelemenin örnek koordinatını bir tam sayı texel konumuna dönüştürdüğünü belirtir. Sınırdaki çok küçük koordinat farkı, tamamen farklı komşu texel renklerine dönüşebilir. Bu genel mekanizma yukarıdaki adayla uyumludur; mevcut sürücünün spesifikasyonu ihlal ettiğini kanıtlamaz.

## 3. Kontrollü deney

Yalnız `MyEngineRhiParity` test aracına `MYENGINE_PARITY_UV_PHASE` eklendi. Varsayılan sıfırdır ve orijinal fixture/kabul kapısı korunur. Tanı modunda yalnız ilgili normal-map sprite'ı, parallax şeridi ve renk shader'lı sprite'ların UV başlangıcı ±1/1024 kaydırılır. Üretim shader'ı, filtre seçimi, görüntü toleransı, maskeleme ve motor API'si değiştirilmez.

İki API her fazda aynı değişmiş sahneyi çizer. Pozitif ve negatif faz sonuçları aynı kabul toleranslarıyla karşılaştırılır. Test aracı uygulanan fazı loga yazmak zorundadır; eski binary'nin tanı değişkenini sessizce yok sayması PASS üretemez. Sekiz Python kontrolü geçti; geçersiz/NaN faz test aracı tarafından reddedildi.

- Yerel macOS OpenGL/MoltenVK: sıfır, pozitif ve negatif faz × üç sahne: **9/9 geçti**, dokuzunda da görüntüler tam eşit (0 farklı piksel). Sonuç aşağıdaki kayıtta tutulur. Yerelde geçmesi Windows kök nedenini kanıtlamaz.
- [Windows tanı koşusu 42044091380](https://github.com/MemoryHearth/MyEngine2D/actions/runs/42044091380): tek Release; orijinal katı GPU kabul testi çalışmaya devam eder. Ardından başarısız olsa bile iki faz deneyi ayrı çalışır. Normal testin FAIL sonucu bu deneylerle yeşile çevrilmez.

## 4. Kapatma koşulu

1. Windows'ta orijinal farkların aynı sürücüde yeniden üretildiğini doğrula.
2. Faz pozitif/negatifken hangi piksel farklarının kaldığını karşılaştır; salt toplam sayıyla yetinme.
3. Hipotez doğrulanırsa sınıra duyarlı fixture için ayrı bir örnekleme sözleşmesi/oracle tasarla. Kararlı bit-eşitlik sahnesi ile texel-sınırı testi ayrı amaçları denetlemeli; orijinal karşı örnek korunmalı.
4. Gerçek motor koordinat/sampler hatası bulunursa bu yolda hedefli düzeltme ve regresyon ekle.
5. Başarı kanıtlanmadan Windows grafik kabulünü veya mevcut dağıtımları “tam grafik doğrulandı” olarak etiketleme.

Kanıtlar: [sonuçlar ve görüntüler](../bench/results/2026-11-05-windows-parity/), [piksel koordinatları](../bench/results/2026-11-05-windows-parity/pixel-analysis.log).

## 5. Güncel test sözleşmesi (7 Kasım)

`MyEngineRhiParity` doğrudan çağrıldığında orijinal sıfır faz sahnesini korur. `render_checks.py` normal kabulünde açıkça +1/1024 seçer: 32×32 dokuda 1/32 texel. Geometri, nearest filtre, shader ve renk eşikleri aynıdır; görüntü maskesi yoktur. Her binary uyguladığı fazı logda doğrulamalıdır. Bu değişiklik yalnız test sahnesindedir.

Paket kabulünde Windows Debug ve Release zorunludur; günlük kontrol Debug ile sınırlıdır. İsteğe bağlı `sampling_diag=true` seçildiğinde `--sampling-boundary-diagnostic` orijinal sıfır fazı yeniden çizer ve fark görüntülerini saklar. Yalnız `light`, `shapes`, `shader` modlarındaki 256×336 renk karşılaştırmaları tanı gözlemidir; bunların `passed:false` kayıtları korunur. Diğer modların eşitliği, boyut/okuma hataları, çökmeler, doğruluk, validation ve binary değişmezliği bu tanıda da zorunludur. Tanı sonucu sınırdaki piksellerin API'ler arasında eşit olduğunu iddia etmez.

İsteğe bağlı `sampling_diag=true`, iki işaretli fazı da sıkı kabul eşikleriyle ayrıca çalıştırır. Eski koşunun başarısızlığı geriye dönük değiştirilmez. Güncel kabul fiziksel Windows GPU performansını veya 4K hedefini doğrulamaz.
