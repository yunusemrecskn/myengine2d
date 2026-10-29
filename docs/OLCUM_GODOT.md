# MyEngine 2D ↔ Godot 4: render ve fizik ölçümü (2026-10-20)

> Ham veri ve otomatik raporlar: `bench/results/2026-10-20-godot/` (10 bin sprite + fizik) ve
> `bench/results/2026-10-20-godot-100k/` (100 bin sprite). Her dizinde `raw.csv` (her koşu bir satır),
> `env.txt` (ortam), `images.txt` (son kare karşılaştırması) ve `report.md` vardır. Ölçümü yeniden
> üretmek için §8.

## 1. Özet

| Yük | Sonuç | Güven |
|---|---|---|
| **10 bin sprite** (normal oyun ölçeği) | İki motor da macOS'un pencere sunum tabanında (~2,1 ms ≈ 470 FPS). 11 çizim senaryosunun 8'inde fark **ölçülemiyor** (başa baş). | Ölçüm tabanı iki motoru da sınırlıyor |
| 10 bin sprite, 24 dokulu | MyEngine **1,55×** hızlı | 5/5 koşu ayrışık, görüntü aynı |
| **100 bin sprite** (çizici yükü) | MyEngine **5,7–6,1×** hızlı (statik, ölçekli, döndürülen, ışıklı, efektli), 24 dokuluda **8,4×** | 5/5 koşu ayrışık, Godot'nun süresi sayıyla doğru orantılı |
| Fizik, 1000 gövde (iki çözücü de yığını tutuyor) | Kutularda MyEngine **1,32×**, dairelerde **Godot 1,12×** hızlı | 5/5 koşu ayrışık |
| Fizik, 3000 gövde | MyEngine ~6× hızlı, **ama eşit şartlı değil**: Godot'nun çözücüsü yığını sızdırıyor | Yalnız zorlama testi |

**Farkın kaynağı:** Godot'da her sprite sahne ağacında bir düğümdür (`Sprite2D`), her karede düğüm başına iş yapılır (ölçülen: sprite başına ~160 ns CPU). MyEngine'de sprite bir ECS bileşenidir ve çizici bir kareyi tek bir 64 baytlık instance olarak toplu yazar (sprite başına ~19 ns). Normal oyun ölçeğinde (≤10 bin) bu fark sunum tabanının altında kaldığı için görünmez; yük büyüdükçe açılır.

## 2. Yöntem

### 2.1 Eşit tutulanlar

- **Makine ve koşullar:** MacBook Air (Mac16,12), Apple M4 (4 performans + 6 verim çekirdeği), 24 GB, macOS 27.0.1. **Prizde**, düşük güç modu kapalı, ekran uyanık (`caffeinate -d -i -m`). Ölçüm öncesi Safari'deki video kapatıldı ve oynatma kilidinin kalktığı `pmset -g assertions` ile denetlendi; ölçüm sırasında bilgisayar kullanılmadı. Her koşudan sonra `pmset -g therm` okundu: 210 zamanlama koşusunun (150 + 60) hiçbirinde termal ya da performans uyarısı yok; hiçbir koşu sonuçsuz kalmadı.
- **Sürümler:** MyEngine `df789cf` (5.1.0, Release, `build/mac-release`), Godot **4.7.2.stable.official** (resmi derleme). Arka uç: ikisinde de **Metal** (`--rendering-driver metal`).
- **Pencere:** iki motor da tam **1280×720 piksel** pencereye çizer (Retina'da pencere noktası buna göre ayarlanır; son karelerin boyutu 1280×720 olarak doğrulandı). VSync kapalı, kare sınırı yok (Godot: `--disable-vsync`, `run/max_fps=0`).
- **Sahneler:** `bench/godot/bench.gd`, `tests/render_bench.cpp`'nin satır satır karşılığıdır: aynı sprite sayısı, aynı ızgara konumları, aynı formülle üretilen dokular (24 dama dokusu, karo seti), aynı kamera (sahne sınırı pencereye sığdırılır), aynı çizim sırası, aynı 30 karelik ısınma ve ölçülen kare sayısı.
- **Fizik:** aynı kap (2400 px genişlik, 2000 px duvarlar), aynı gövde boyutları ve başlangıç konumları, aynı sürtünme (0,6), aynı yerçekimi (980 px/s²), **uyku kapalı** (iki tarafta), her karede tam bir 1/60 sn adım (Godot: `--fixed-fps 60`). Çözücü ayarları iki motorun **kendi varsayılanlarıdır** (Box2D v3 ↔ Godot Physics 2D).

### 2.2 Tekrar ve sıra

Her senaryo her motorda **5 kez** çalıştırıldı. Sıra her turda değişir (1. tur MyEngine → Godot, 2. tur Godot → MyEngine, ...) ve koşular arasında 2 sn beklenir; ısınma ve termal etki iki tarafa eşit dağılır. Her koşu ayrı bir süreçtir. Ölçülen değer **kare başına ortalama duvar saati süresidir** (N karenin toplam süresi / N; MyEngine'de ölçüm GPU'nun bütün kareleri bitirmesini bekleyerek kapanır, yani GPU işi dahildir). Bu, kullanıcının gördüğü hızdır ve iki motorda aynı tanımla ölçülür.

### 2.3 Karar kuralı

Raporda her senaryo için bütün koşular (en iyi / medyan / en kötü) ve koşular arası oynama (CV) verilir. **Bir motorun en kötü koşusu öbürünün en iyi koşusundan iyiyse** o motor "hızlı" sayılır; değilse sonuç **"başa baş"** yazılır. Gürültü içindeki bir fark üstünlük olarak sunulmaz.

### 2.4 Aynı görüntü kanıtı

Her çizim senaryosunda iki motorun son karesi kaydedilir ve piksel piksel karşılaştırılır (`MyEngineRenderBench compare`, tolerans 0). MyEngine'in son karesi aynı sahne, aynı hedef boyutu ve aynı kare sayısıyla ekran dışı hedefe çizilerek alınır (pencere kipinde yüzey okunamaz; çizim yolu aynıdır).

## 3. Sonuçlar: 10 bin sprite ve sabit boyutlu senaryolar

| Senaryo | MyEngine ms (en iyi / medyan / en kötü) | Godot ms (en iyi / medyan / en kötü) | Kat | Karar | Görüntü |
|---|---|---|---:|---|---|
| empty (boş sahne) | 2,330 / 2,585 / 2,951 | 2,617 / 3,008 / 3,368 | 1,16× | başa baş | **aynı** (0 piksel) |
| static (10k sprite) | 2,461 / 2,609 / 3,116 | 2,401 / 2,576 / 2,830 | 0,99× | başa baş | aynı (≤1/255) |
| glow (static + efektler) | 2,900 / 3,011 / 3,235 | 2,682 / 2,808 / 2,998 | 0,93× | başa baş | farklı (parlama algoritması) |
| lights (8 gölgeli ışık) | 2,529 / 2,607 / 3,978 | 2,453 / 2,511 / 2,673 | 0,96× | başa baş | farklı (ışık modeli) |
| scaled (ölçekli, dokulu) | 2,515 / 2,651 / 2,840 | 2,411 / 2,570 / 4,256 | 0,97× | başa baş | aynı (≤1/255) |
| rotated (dönen + aynalı) | 2,557 / 2,589 / 2,939 | 2,408 / 2,554 / 2,803 | 0,99× | başa baş | aynı geometri, eğik kenar pikselleri |
| **multitex** (24 doku) | 2,510 / **2,532** / 2,775 | 3,833 / **3,921** / 4,246 | **1,55×** | **MyEngine hızlı** | aynı (≤1/255) |
| tilemap (200×200) | 2,458 / 2,538 / 2,589 | 2,506 / 2,707 / 2,826 | 1,07× | başa baş | **aynı** (0 piksel) |
| text (dünya yazısı) | 2,552 / 2,567 / 2,620 | 3,149 / 3,351 / 3,704 | 1,31× | MyEngine hızlı | farklı (font çizimi) |
| hierarchy (100 × 100 ağaç) | 2,479 / 2,517 / 2,656 | 2,465 / 2,515 / 2,694 | 1,00× | başa baş | aynı geometri, eğik kenar pikselleri |
| overdraw (300 × 512² yarı saydam) | 2,479 / 2,506 / 2,547 | 2,512 / 2,544 / 2,596 | 1,02× | başa baş | aynı (≤1/255) |

Kat = Godot süresi / MyEngine süresi (medyanlar; 1'den büyük: MyEngine hızlı).

**Sunum tabanı:** iki motorun **medyan** kare süresi neredeyse bütün senaryolarda 2,09–2,18 ms'dir: bu, macOS'un 1280×720 pencereyi ekrana verebildiği en yüksek hızdır. İki motor da kare işini bundan kısa sürede bitirdiği için bu senaryolarda motorun maliyeti değil işletim sisteminin sınırı ölçülür; "başa baş" sonuçların anlamı budur. Tabanın üstüne çıkan senaryolar (24 dokulu, yazı) ayrışır.

**Yazı senaryosu** iki motorda farklı font çizimiyle (MyEngine: SDF atlası; Godot: kendi font önbelleği) çizildiği için birebir iş değildir; sonuç "aynı metni gösterme maliyeti" olarak okunmalıdır.

## 4. Sonuçlar: 100 bin sprite (çizici yükü)

Sprite sayısıyla büyüyen altı senaryo 100 bin sprite ve 600 ölçülen kareyle yeniden ölçüldü:

| Senaryo | MyEngine ms (en iyi / medyan / en kötü) | Godot ms (en iyi / medyan / en kötü) | Kat | Karar |
|---|---|---|---:|---|
| static | 2,739 / 2,851 / 2,987 | 16,307 / 16,382 / 16,668 | **5,75×** | MyEngine hızlı |
| glow | 2,674 / 2,876 / 2,997 | 16,657 / 16,661 / 16,920 | **5,79×** | MyEngine hızlı |
| lights | 2,765 / 2,856 / 3,248 | 17,347 / 17,373 / 17,777 | **6,08×** | MyEngine hızlı |
| scaled | 2,708 / 2,715 / 2,865 | 16,296 / 16,359 / 16,639 | **6,03×** | MyEngine hızlı |
| rotated | 2,810 / 2,894 / 3,014 | 16,326 / 16,366 / 16,413 | **5,65×** | MyEngine hızlı |
| multitex | 5,355 / 5,421 / 5,552 | 44,902 / 45,290 / 45,752 | **8,35×** | MyEngine hızlı |

Bütün senaryolarda 5 koşunun hepsi ayrışıktır; koşular arası oynama MyEngine'de %1–6, Godot'da %0,2–0,9.

**Denetimler (sonucun ölçüm hatası olmadığının kanıtı):**

- **MyEngine 100 binin hepsini çiziyor:** ekran dışı ölçüm 100 000 quad, 10 çizim çağrısı raporladı.
- **Godot 60 Hz'e kilitli değil:** Godot'nun süresi 60 Hz'in 16,67 ms'sine yakın göründüğü için ek bir ölçekleme denetimi yapıldı (tek koşu, doğrulama amaçlı):

  | Sprite | Godot medyan kare | Godot render CPU | MyEngine medyan kare | MyEngine çizim CPU |
  |---:|---:|---:|---:|---:|
  | 50 000 | 7,75 ms | 7,33 ms | 2,13 ms (taban) | 1,57 ms |
  | 100 000 | 16,36 ms | 16,24 ms | 2,10 ms (taban) | 1,88 ms |
  | 200 000 | 32,84 ms | 32,69 ms | 3,82 ms | 3,75 ms |

  Godot'nun süresi sprite sayısıyla doğru orantılıdır ve kendi CPU sayacıyla örtüşür: kilit değil, gerçek iş. Sprite başına maliyet Godot'da ~160 ns, MyEngine'de ~19 ns.
- **Aynı geometri:** 100 bin sprite'ta her sprite ~2 piksel olduğundan son karelerde piksel altı kenarların yuvarlanmasından gelen düzenli bir fark deseni vardır (statik: %9,5 piksel); ızgaranın sınırları, son satırın uzunluğu ve sprite sayısı iki görüntüde aynıdır.

## 5. Fizik

| Senaryo | MyEngine ms (en iyi / medyan / en kötü) | Godot ms (en iyi / medyan / en kötü) | Kat | Karar | Yığın kapta mı? |
|---|---|---|---:|---|---|
| 1000 kutu | 2,496 / 2,502 / 2,566 | 3,094 / 3,306 / 3,356 | **1,32×** | MyEngine hızlı | ikisinde de evet |
| 1000 daire | 2,566 / 2,644 / 2,736 | 2,339 / 2,357 / 2,555 | **0,89×** | **Godot hızlı** | ikisinde de evet |
| 3000 kutu | 2,371 / 2,394 / 2,488 | 14,134 / 14,280 / 14,308 | 5,97× | *eşit şartlı değil* | MyEngine evet; **Godot sızdırıyor** |
| 3000 daire | 2,508 / 2,514 / 2,579 | 14,612 / 14,836 / 15,175 | 5,90× | *eşit şartlı değil* | MyEngine evet; Godot köşelerden kaçırıyor |

**3000 gövdede Godot'nun çözücüsü yığını tutamıyor:** kutular birbirinin içine geçiyor (yığın MyEngine'dekinin yaklaşık yarı yüksekliğine sıkışıyor) ve zeminden aşağı sızıyor. Son kareler (soldaki MyEngine, sağdaki Godot):

| MyEngine, 3000 kutu | Godot, 3000 kutu |
|---|---|
| ![](img/olcum_a_physics_boxes_3000.jpg) | ![](img/olcum_b_physics_boxes_3000.jpg) |

Bu yüzden 3000 gövde sonucu yalnız **zorlama testi** olarak verilir: Godot o testte aynı simülasyonu yapmamaktadır. Eşit şartlı kıyas 1000 gövdededir (iki taraf da yığını kapta tutar; görüntüler `bench/results/2026-10-20-godot/` altında) ve sonuç karışıktır: kutularda MyEngine, dairelerde Godot hızlıdır.

İki motorun kendi raporladığı fizik adım süreleri (MyEngine 0,84 ms ↔ Godot 3,37 ms 1000 kutuda; 0,78 ↔ 2,68 ms 1000 dairede) farklı tanımlarla ölçüldüğü için karar bu sütuna değil kare süresine dayanır.

## 6. Adalet notları ve sınırlar

- **Godot'nun olağan yolu kıyaslandı:** test, Godot'da her sprite için bir `Sprite2D` düğümü kullanır; bu, çoğu oyunun yazıldığı biçimdir. Godot on binlerce benzer nesne için `MultiMeshInstance2D` önerir; o yol çok daha hızlıdır ve bu kıyasın kapsamında değildir. 100 bin sprite sonucu "on binlerce ayrı oyun nesnesinin maliyeti" olarak okunmalıdır, "Godot'nun en hızlı çizim yolu" olarak değil.
- **Varsayılan fizik ayarları:** iki çözücü de kendi varsayılanlarındadır; Godot'nun çözücü yinelemeleri artırılırsa 3000 gövdede yığını tutabilir ama daha yavaşlar.
- **Tek makine, tek arka uç:** sonuçlar Apple M4 ve Metal içindir; başka donanımda ve OpenGL/Vulkan'da oranlar değişebilir.
- **Sunum tabanı:** 10 bin sprite'ta çoğu senaryoda fark ölçülemiyor; motorlar arasındaki fark bu tabanın altında kalıyor.
- **İş parçacığı modeli:** Godot bazı işleri başka iş parçacıklarında yapabilir; kare süresi kullanıcının gördüğü süre olduğu için kıyas buna dayanır.
- **Çalışma ağacı:** ölçüm sırasında `env.txt`'de görünen değişmiş dosyalar ölçüm betikleridir (`tools/bench_suite.sh`, `tools/bench_report.py`); motor kodu `df789cf` ile aynıdır.

## 7. Geri çekilen eski iddialar

Daha önceki (v3.12, makine pildeyken, en iyi koşu) ölçümden gelen şu ifadeler bu ölçümle **geçersizdir** ve belgelerden kaldırıldı:

- "Hiyerarşi 1,5×, ekran efektli 1,1× hızlı": 10 bin nesnede iki motor da sunum tabanında; fark ölçülemiyor.
- "Fizikte 3000 gövdede ~19× hızlı adım": Godot'nun bu sayıda yığını sızdırdığı, eşit şartlı olmayan bir testten geliyordu; ayrıca motorların kendi adım sayaçlarına dayanıyordu.

## 8. Yeniden üretme

```bash
cmake --preset mac-release && cmake --build --preset mac-release
# Prizde, düşük güç modu kapalı, video/oynatma yok, ölçüm boyunca bilgisayara dokunmadan:
caffeinate -d -i -m ./tools/bench_suite.sh --out bench/results/<tarih>-godot --reps 5 --frames 1200
caffeinate -d -i -m ./tools/bench_suite.sh --out bench/results/<tarih>-godot-100k \
    --scenarios "static glow lights scaled rotated multitex" --physics "" --reps 5 --frames 600 --count 100000
python3 tools/bench_report.py bench/results/<tarih>-godot
```

`tools/bench_suite.sh` koşulları denetler (pilde ya da düşük güç modunda ölçmeyi reddeder), ortamı yazar, son kareleri karşılaştırır ve her koşunun ham sonucunu saklar; `tools/bench_report.py` bütün koşuların dağılımını ve karar kuralını uygular.
