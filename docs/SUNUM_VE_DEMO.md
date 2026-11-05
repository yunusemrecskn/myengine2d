# Sunum ve demo videosu planı

> Ayrıntılı teknik içerik `docs/BITIRME.md`'dedir. Bu belge onu **kısa bir sunuma** ve **3–4 dakikalık bir videoya** nasıl indireceğinizi anlatır. Süreler 10 dakikalık sunuma göredir; 15–20 dakika verilirse §3'teki ek mekanizma slaytları eklenir.

## 1. Ana fikir: özellik sayma, hikâye anlat

Motorda yüzlerce özellik var; hepsini saymak jüriyi yorar ve hiçbiri akılda kalmaz. Sunum üç soruya cevap verir:

1. **Ne yaptım?** 2D oyun geliştirmeyi destekleyen, editörlü ve kurulup kullanılabilen bir oyun motoru + onunla yapılmış bir oyun. → *Video gösterir.*
2. **Nasıl çalışıyor?** Bütün özellikleri değil, en ilginç **iki üç mekanizmayı** derinlemesine. → *Gerisi tek "özellik duvarı" slaytında; ayrıntı sorulursa belgede.*
3. **Doğru çalıştığını nereden biliyorum?** Testler, üç arka uçta piksel eşliği, fuzz, oyunun otomatik oynatılması. → *Bu kısım jüriyi en çok etkileyen kısımdır; çoğu öğrenci projesinde yoktur.*

Akılda kalması istenen tek cümle: **"Motoru yazdım, motorla bir oyun yazdım, oyun motorun eksiklerini gösterdi; her şeyi otomatik testlerle doğruladım."**

## 2. Slaytlar (10 dakika, 11 slayt)

| # | Slayt | Ekranda | Ne söylenir | Süre |
|---|---|---|---|---|
| 1 | **Başlık** | Ad, proje adı, Son Fener'den bir ekran görüntüsü (ışıklı Level2) | "MyEngine 2D: C++ ile sıfırdan yazdığım 2D oyun motoru ve editörü." | 0:20 |
| 2 | **Hedef** | 3 madde: Editörden bağımsız oyun üretimi · son kullanıcı kaynak kod olmadan kullanabilsin · ölçülebilir ve test edilebilir olsun | "Amacım yalnız çalışan bir motor değil, ölçülen ve test edilen bir motordu." | 0:40 |
| 3 | **Demo videosu** | Video (§4) | Video kendi anlatımıyla oynar; sessizse üstüne konuşun. | 3:30 |
| 4 | **Özellik duvarı** | 4 sütunlu ızgara: *Çizim* (OpenGL/Metal/Vulkan, ışık-gölge, shader, efektler) · *Oyun* (fizik, yol bulma, ses, arayüz, animasyon) · *Editör* (sahne, tile boyama, durum makinesi, geri alma, canlı hata ayıklayıcı) · *Dağıtım* (hot reload, tek dosya dışa aktarma, kurulum) | "Videoda gördükleriniz bunların bir kısmı; hepsi belgede mekanizmasıyla anlatılıyor." Tek tek okumayın. | 0:40 |
| 5 | **Mimari** | Katman diyagramı (`BITIRME.md` §2.1) + "kural testle denetlenir" | "Motor 12 katman; bir katman yalnız altındakini kullanabilir. Bunu bir test denetliyor: ihlal derlemeyi kırar. Oyun çalıştırıcısında editör kodu yok, bu da test." | 1:00 |
| 6 | **Mekanizma 1: C++ hot reload** | Akış şeması: kaydet → derle → örnekleri bırak → modülü değiştir → adla yeniden bağla; yanında ABI denetimi kutusu | "Script'ler C++; editörü kapatmadan yeni kod yükleniyor. Tehlikesi, eski başlıklarla derlenmiş modülün belleği yanlış okuması; bunu her modüle eklenen bir ABI parmak iziyle yakalıyorum." | 1:00 |
| 7 | **Mekanizma 2: 2D gölgeler** | Kutupsal gölge haritası çizimi: ışık merkezli 1024 açı dilimi, her dilimde en yakın engelin uzaklığı | "Her ışık için 1024 yönde en yakın engel uzaklığı CPU'da paralel hesaplanıp dokuya yazılıyor; piksel shader'ı kendi uzaklığını bununla karşılaştırıyor. Üç grafik arka ucunda aynı sonuç." | 1:00 |
| 8 | **Doğrulama** | Büyük rakamlar: **Güncel QA raporundaki** testler ve kontroller · **3** arka uçta piksel eşliği · fuzz **4** gerçek hata buldu · oyun pencere açmadan baştan sona oynatılıyor | "Bu motorda her özellik bir testle geldi. Fuzz testi, bozuk bir sahne dosyasının motoru tanımsız davranışa soktuğu dört yeri buldu; hepsini düzelttim ve o dosyalar artık her test koşusunda yeniden deneniyor." | 1:00 |
| 9 | **Son Fener: oyun motoru nasıl değiştirdi** | Sol: oyundan kare; sağ: "24 engel → 5 motor hatası düzeltildi → 15 yeni özellik" | "Oyunu yazarken bir kullanıcının takılacağı her yeri not ettim. Bunlardan beşi motor hatasıydı; geri kalanları motorun sonraki aşamasının yol haritası oldu: otomatik karo boyama, adlı animasyonlar, prefab geçersiz kılma..." | 0:50 |
| 10 | **Rakamlar** | ~76 bin satır C++, 3 grafik API, 2 işletim sistemi, Godot ile karşılaştırma: normal ölçekte (10 bin sprite) başa baş, 100 bin sprite'ta 5,7–8,4× hızlı (ölçüm: `docs/OLCUM_GODOT.md`), oyun çalıştırıcısı 6,3 MB | "10 bin sprite'ta iki motor da işletim sisteminin sınırında, fark yok; yük büyüyünce benim motorum 6 kat hızlı, çünkü Godot her sprite için ayrı düğüm işliyor." Adalet notunu siz söyleyin (MultiMesh kapsam dışı) — jüri sormadan söylemek güven verir. | 0:40 |
| 11 | **Sonuç ve gelecek** | 3 madde: yapılanlar · sınırlamalar (Linux/Web paketleme yok, navmesh yok) · teşekkür | "Sorularınızı alayım." | 0:20 |

**İpuçları:**
- Slaytlarda cümle değil anahtar sözcük ve görsel olsun; konuşma notları bu tablodaki "Ne söylenir" sütunu.
- Mekanizma slaytlarında kod göstermeyin; şema gösterin. Jüri kod isterse editörde açarsınız.
- Video slayt içine gömülü olsun ve ayrıca dosya olarak yanınızda bulunsun (internet ya da ses sorununa karşı).

## 3. Ek mekanizma slaytları (sunum 15–20 dakikaysa)

Biri ya da ikisi eklenir; hepsinin ayrıntısı belgede:

| Konu | Neden ilginç | Belge |
|---|---|---|
| Fizik ↔ dönüşüm eşitlemesi | Tween'le taşınan kinematik platform hızla hedefe sürülüyor, üstündeki oyuncuyu gerçekten taşıyor | §6.2 |
| Geri alma = anlık görüntü | Komut deseni yerine sahnenin JSON'u; serileştiricinin bayt-kararlı olması şart | §13.3, §4.5 |
| Shader derleme hattı | Godot benzeri dil → GLSL 450 → SPIR-V → GLSL 330 / MSL; üç arka uç aynı kodu çalıştırır | §7.7 |
| Oynat oturumu yalıtımı | Oyunun değiştirdiği her şey Durdur'da geri gelir; editör sahnesi tek bayt değişmez | §2.3, §13.7 |
| Sprite atlası | Dışa aktarmada küçük görseller tek dokuda; güvenli olanları seçme kuralı | §14.4 |

## 4. Demo videosu (3:30)

### 4.1 Hazırlık

- **Temiz proje:** Proje Yöneticisi → *Yeni proje* → **Son Fener** şablonu, adı "Demo". (Şablonun kendisini değil, oluşturulan projeyi kullanın.)
- **Ekran:** 1920×1080 kayıt; editör tam ekran; tema *Grafit* ya da *Gece Yarısı*. Masaüstündeki kişisel dosyaları ve bildirimleri kapatın (Odak modu).
- **Kayıt aracı:** macOS'ta ⌘⇧5 → *Tüm ekranı kaydet* (sistem sesi için QuickTime yetmez; oyunun sesi isteniyorsa OBS + BlackHole). Anlatımı sonradan ayrı kaydetmek daha kolaydır.
- **Prova:** her sahneyi bir kez deneyin; çekimde hata olursa o sahneyi yeniden çekip kurguda birleştirin. Tek seferde kusursuz çekim gerekmez.
- Oyunu bir kez dışa aktarıp (sahne 9) `.app`'i hazır tutun; çekimde dışa aktarmanın sonunu göstermek yeter.

### 4.2 Sahneler

| # | Süre | Ekranda yapılan | Anlatım (isteğe bağlı) |
|---|---|---|---|
| 1 | 0:00–0:15 | **Açılış:** dışa aktarılmış Son Fener'den oynanış: Batık Mabet, fener ışığı, gölgeler, bir zıplama ve atılma | "Bu oyun, bitirme projem olan motorla yapıldı." |
| 2 | 0:15–0:30 | **Editör turu:** editörü açın; Hiyerarşi, Sahne, Inspector, Proje panelleri. Tema galerisinden (⚙) bir temaya geçip geri dönün | "Motorun kendi editörü var." |
| 3 | 0:30–1:00 | **Bölüm çizmek:** *Ctrl/⌘+N* → *Boş sahne* → ad "Deneme". Hiçbir şey seçili değilken Inspector sahne ayarlarını gösterir: **Yerçekimi Y = −1800** (oyuncu bu değere göre ayarlı). *+ Ekle → Tilemap*; Inspector'da karo seti `art/tiles_cave.png`, **sütun 8 × satır 6**, *Gölge düşürür* açık. Tile Paleti'nde (sol çubuktaki ızgara simgesi) **Terrain → Kaya**, *Dikdörtgen* aracıyla zemin çizin, *Fırça* ile birkaç basamak ekleyin: kenar ve köşe karoları kendiliğinden seçilir | "Otomatik karo: kenar ve köşe karolarını motor kendisi seçiyor." |
| 4 | 1:00–1:20 | **Oyuncu, kamera, ışık:** Proje panelinden `prefabs/player.prefab.json`'u zeminin üstüne sürükleyin (nesnenin adı *Player*). Kamerayı seçip Inspector'da **Takip et = Player**. Sahne ayarlarında **Ortam ışığı**nı koyu laciverte çekin: oyuncunun feneri ve zeminin gölgesi görünür | "Fizik, ışık ve gölgeler hazır geliyor; kamera kodsuz takip ediyor." |
| 5 | 1:20–1:45 | **Oynat (F5):** oyuncuyu koşturun, zıplatın. Oynarken Inspector'da oyuncunun Script kartındaki `jumpSpeed`'i 700 → 1100 yapın: hemen daha yükseğe zıplar. **Durdur (F5)**: değer eski haline döner | "Oynarken değerler canlı değişiyor; durdurunca hiçbir şey kalmıyor." |
| 6 | 1:45–2:20 | **C++ hot reload:** Inspector'da *Kodu aç* → `PlayerScript.cpp`. 162. satırdaki `playSound("sfx/jump.wav", 0.55f);` satırının altına yazın: `BurstStyle parilti; parilti.blend = BlendMode::Add; parilti.unshaded = true;` ve `spawnBurst(globalPosition(), 24, { 0.3f, 0.8f, 1.f, 1.f }, parilti);` → ⌘S. Durum çubuğunda **SCRIPT DERLENİYOR** → birkaç saniye → F5: her zıplamada mavi kıvılcım | "Script'ler C++; kaydedince editör kapanmadan yeni kod yükleniyor." |
| 7 | 2:20–2:45 | **Animasyon araçları:** Proje panelinde `art/beetle.png`'e sağ tık → *Sprite sayfası olarak dilimle...* → *Otomatik bul* (ızgara ve kareler bulunur) → *Her satırı klip yap* → *Uygula* (görselden yeni nesne kurulur, sahnede oynar). Sonra bu nesneye *Bileşen ekle → Görünüm → Animasyon Ağacı*; **Durum Makinesi** panelinde çift tıkla bir durum daha ekleyip kutunun sağındaki noktadan öbürüne geçiş sürükleyin | "Sprite sayfası dilimleyici ve animasyon durum makinesi." |
| 8 | 2:45–3:05 | **Hızlı montaj** (her biri 3–4 sn): `ornekler/shader_vitrini.json` (shader efektleri) · Hazır efekt galerisi · *Ekle → Fizik → Hareketli platform* ve yol noktalarını sürükleme · Profiler (GPU süresi, sistem başına süre) · *Oynat ▾ → Ayrı pencerede oyna* ve **Canlı Oyun** paneli | Müzik üstüne, anlatımsız. |
| 9 | 3:05–3:20 | **Dışa aktarma:** *Kaydet ▾ → Oyunu dışa aktar* penceresi (sprite atlası kutucuğu görünsün) → *Dışa aktar* → bitti ekranı → *Oyunu aç*: oyun kendi simgesiyle açılır | "Tek tıkla dağıtılabilir oyun; oynayan kişi hiçbir şey kurmuyor." |
| 10 | 3:20–3:30 | **Kapanış:** siyah ekranda rakamlar: "1226 otomatik kontrol · 3 grafik API · Godot ile karşılaştırmalı ölçüm" + proje adı | — |

### 4.3 Kurgu notları

- Bekleme anlarını (derleme, dışa aktarma) kurguda hızlandırın (2–4×) ve köşeye "hızlandırıldı" yazın.
- Tıklanan menüleri büyütmek için kayıt aracının "tıklamaları göster" seçeneğini açın.
- Son Fener'in müziği (`music/` klasörü) videonun arka planında kullanılabilir; motorla birlikte üretildi, lisans sorunu yok.

## 5. Jürinin sorabileceği sorular

| Soru | Kısa cevap | Belge |
|---|---|---|
| Neden Lua/C# değil de C++ script? | Tek dil, motorun bütün türleri doğrudan kullanılıyor, hata ayıklayıcı ortak; derleme süresini artımlı derleme ve hot reload ile, ABI riskini modül parmak iziyle çözdüm. | §5 |
| Godot'dan farkı ne, gerçekten daha mı hızlı? | Amaç Godot'yu geçmek değil, aynı 2D yetenekleri katmanlı ve test edilebilir bir mimariyle kurmaktı. Ölçüm (prizde, 5 tekrar, aynı görüntü kanıtıyla): normal ölçekte başa baş; 100 bin sprite'ta 6×; fizikte 1000 gövdede biri kutuda biri dairede önde. 3000 gövdede Godot yığını sızdırdığı için o testi kıyas saymıyorum. | §17.3, OLCUM_GODOT.md |
| Hangi kütüphaneleri kullandın, ne kadarı senin? | SDL2 (pencere/girdi), Box2D (fizik çözücüsü), EnTT (ECS kabı), Dear ImGui (editör arayüzü), miniaudio (ses aygıtı), glslang/SPIRV-Cross (shader çevirisi), stb (görsel/font okuma). Çizim katmanı, üç grafik arka ucu, sahne modeli, serileştirme, editör, script sistemi, yol bulma, arayüz, animasyon, ışık/gölge, dışa aktarma ve testler proje kapsamında geliştirildi. | §2 |
| Üç grafik API'sini nasıl aynı tutuyorsun? | Ortak RHI arayüzü; shader'lar tek kaynaktan üç hedefe derleniyor; `rhi_parity` aynı sahneyi üç arka uçta çizip pikselleri karşılaştırıyor. | §7.1, §7.12 |
| Test kapsamın ne? | Hedef/kontrol sayıları son QA raporundan alınır; mimari kurallar da test; oyun otomatik oynatılıyor; sanitizer ve fuzz. | §15 |
| En zor hata neydi? | Örnekler: Vulkan'da çizilmekte olan karenin dokusunun silinmesi (ertelenmiş silme), Windows'ta 1 MB yığının derin sahne dosyasında taşması, kinematik platformun üstündeki oyuncuyu taşımaması. | §7.1, §4.5, §6.2 |
| Performansı nasıl ölçtün? | Deterministik senaryolarla ölçüm aracı ve aynı senaryoların Godot sürümü; son kareler piksel düzeyinde karşılaştırılıyor. | §15.3, §17 |
| Ne eksik? | Linux/Web paketleme, navmesh, MSDF yazı, gerçek reverb, ağ. | §18 |

## 6. Canlı demo yapılacaksa

Canlı demo etkileyicidir ama risklidir. Önerilen: videoyu esas alın, canlı olarak yalnız **sahne 5–6'yı** (oynarken değer değiştirme ve hot reload) yapın; ikisi de 30 saniyedir ve en çok etki bırakan kısımlardır. Bir şey ters giderse videoya dönün.

## Güncel teslim kapsamı (5 Kasım 2026)

Önce [Bitirme II gereksinimleri ve kabul listesi](BITIRME2_TAMAMLAMA.md)
kapatılır. Renderer V2 / 4K ayrı sonraki hedeftir. Açık kaynak yayın kararı
kesinleşmedi; sunumda yayın veya lisans taahhüdü verilmez. Test sayıları ve
başarı iddiaları teslim edilecek sürümün QA raporuyla eşleştirilir.
