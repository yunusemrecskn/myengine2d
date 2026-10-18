# Son Fener — örnek oyun tasarımı

> Eski platform örneğinin yerine geçecek, motorun bütün özelliklerini
> oynanışa hizmet edecek biçimde kullanan örnek oyun. Kullanıcı isteği:
> 2026-10-18 ("motorun tüm özelliklerini mükemmel kullanan kaliteli bir oyun,
> oynanış deneyimi açısından"; "eski platform oyununu silersin").
> Bu belge tasarım + ilerleme durumudur; yeni oturum buradan devam eder.

## Fikir

Yeraltındaki eski bir krallıkta karanlık yükseliyor. Küçük fener bekçisi
**Fener**, köyün üstündeki üç büyük işaret ateşini (Işık Taşı) yeniden
yakmak için derinlere iner. Elindeki fener hem yolunu aydınlatır hem de
canıdır: hasar aldıkça söner, karanlık yaratıklar ışıktan kaçar.

Tür: atmosferik aksiyon-platform. Hedef his: sıkı kontroller (Celeste
çizgisi), karanlıkta ışığın verdiği güven, her bölümün sonunda büyük bir
"ışık yandı" anı.

## Oynanış

| Öğe | Davranış | Motor özelliği |
|---|---|---|
| Koşu / zıplama | ivmeli koşu, değişken zıplama, coyote 0,1 sn, zıplama tamponu 0,12 sn, düşerken ağır yerçekimi | CharacterBody, moveAndSlide |
| Duvar | duvarda kayma, duvardan zıplama | isOnWall |
| Atılma (dash) | 8 yön, havada 1 hak (yere/duvara değince dolar), kısa donma + sarsıntı + iz | tween, ParticleEmitter, shakeCamera |
| Fener = can | 3 alev; hasar alınca fener ışığı küçülür ve titrer; Kor alevi geri verir | Light2D (çocuk nesne), HUD |
| Atılma saldırısı | atılırken fener parlar, değdiği Gölge'yi dağıtır | Light2D enerjisi, cozulme.shader |
| Kıvılcım | toplanan ışık parçası (skor), bölüm sonu istatistiği | prefab, GPU parçacık, tween |
| Meşale | dokununca yanar: kontrol noktası + kayıt; Gölgeler ışığından kaçar | Light2D gölgeli, GameData kayıt |
| Gölge (düşman) | uçan karanlık; oyuncuyu engellerin etrafından kovalar, ışıktan kaçar | NavigationAgent (yerçekimsiz karakter) |
| Taş böcek (düşman) | devriye; kenarda/duvarda döner; üstüne zıplanınca ezilir | raycast, CharacterBody |
| Sandık + basınç plakası + kapı | sandık itilir, plakaya konunca kapı açılır | dinamik gövde, tetik, AnimationPlayer |
| Hareketli platform | anahtar kareli rota; üstündekini taşır | AnimationPlayer + kinematik gövde |
| İp köprü / sarkaç | eklemli fizik | Joint (pin/rope), Line2D |
| Yay mantarı | zıplatır | tween (ezilme) |
| Düşen platform | basınca titrer, düşer, sonra geri gelir | kinematik → dinamik, zamanlayıcı |
| Diken / kara su / lav | hasar + son güvenli yere dönüş | tetik, su.shader, isi_titremesi.shader |
| Işık Taşı | bölüm sonu: ışık patlaması, parlama, kamera yakınlaşması, sonuç ekranı | AnimationPlayer, GPU parçacık, glow |

## Bölümler

1. **Fısıldayan Mağara** — öğretici: koşu, zıplama, duvar, atılma; ilk meşale, ilk böcekler, Gölgelerle tanışma. Yosunlu taş.
2. **Batık Mabet** — sandık/plaka/kapı bulmacası, kara su üstünde hareketli platformlar, ip köprü, sarkaç, labirent koridorlarda Gölgeler. Tuğla ve su.
3. **Kor Derinlikleri** — lav ışığı, ısı titremesi, yaylar, düşen platformlar, finalde yükselen lavdan kaçış. Bazalt ve kor.

Akış: `Menu` → `Level1` → `Level2` → `Level3` → `Ending`; `Pause` üstte açılır,
bölüm sonucu bölümün içinde (arayüz paneli). Devam et: son bölüm + son meşale.

## Ekranlar

- **Menü:** parallax mağara, salınan fener ışığı, Yeni oyun / Devam et / Ayarlar / Çıkış.
- **Ayarlar:** ana ses, müzik, ekran sarsıntısı (aç/kapa), dil (TR/EN). GameData'da saklanır.
- **HUD:** 3 alev simgesi, kıvılcım sayacı, bölüm adı (açılışta belirip kaybolur).
- **Duraklatma:** Devam / Bölümü baştan başlat / Ana menü.
- **Bölüm sonu:** süre, kıvılcım, ölüm sayısı; Devam.

## Teknik

- Proje: `templates/sonfener/` (şablon). Script'ler `Scripts/`, prefab'lar `prefabs/`,
  görseller `art/`, sesler `sfx/`, müzik `music/`, shader'lar `shaders/`.
- Üretim araçları (yalnız geliştirme): `tools/sonfener/` — `gen_art.py` (numpy ile
  piksel sanatı, tileset + normal map), `gen_audio.py` (sentez, müzik MP3 için ffmpeg),
  `gen_levels.py` (ASCII bölüm haritası → sahne JSON). Çıktılar depoya girer.
- Birim: karo 32 px, oyuncu ~1,5 karo. Yerçekimi -1800 px/sn², zıplama 700 px/sn
  (~136 px ≈ 4 karo), koşu 270 px/sn. Bölüm tasarımı: en çok 3 karo yükselti ve 5 karo boşluk
  temel zıplamayla; daha fazlası duvar/atılma ister.
- Test: `tests/test_sonfener.cpp` (demo_game'in yerini alır) — menü → bölüm akışı,
  oyuncu fiziği (zıplama yüksekliği/menzil), meşale kaydı, ölüm/dönüş, sonuç ekranı.

## Kullanıcı gözüyle sürtünme günlüğü

Kullanıcı isteği (2026-10-18): "bu oyunu bir kullanıcı geliştirse nerelerde sorun
yaşardı, bu özellikleri senin yaptığın şekilde kolayca yapabilir miydi?" Oyun
yazılırken karşılaşılan her engel buraya yazılır: ✔ doğrulandı, ? doğrulanacak.
Sonra öncelik sırasına konup motora (Faz C) iş olarak aktarılır.

| # | Engel | Kullanıcıya etkisi | Ben nasıl aştım | Önerilen çözüm |
|---|---|---|---|---|
| 1 ✔ **düzeltildi (A9.1)** | **Çok satırlı sprite sayfası ters**: `SpriteAnimation` (ve AnimationPlayer'ın `sprite.frame` izi) satırı görselin ALTINDAN sayıyor (dokular dikey çevrilerek yükleniyor, `Scene.cpp` uv hesabı çevirmiyor; tilemap çeviriyor) | Çok satırlı karakter sayfası karışık oynar, nedeni anlaşılmaz | Bütün sayfalar tek satır | Hata düzeltmesi: `(rows-1-row)/rows` + test |
| 2 ✔ **çözüldü (C0-2)** | **Adlı animasyon yok**: `SpriteAnimation` tek klip (0'dan frameCount'a). Bekleme/koşu/zıplama için ya her kare ayrı anahtarlı AnimationPlayer klipleri ya da kodda uv hesabı | Karakter animasyonu en sık iş; bugün zahmetli | Kodda `setFrame()` | Godot SpriteFrames gibi adlı kare aralıkları (`playFrames("kos")`) |
| 3 ✔ **çözüldü (C0-4)** | **Başka nesnenin script'ine erişim yok** (`getScript<T>(entity)` yok) | Düşman oyuncuya "hasar al" diyemez; yeni başlayan takılır | Olay kanalı + ortak durum yapısı (`sf::player()`) | `Entity::script<T>()` / `Script::scriptOf<T>(e)` |
| 4 ✔ **çözüldü (C0-5)** | **Tween yalnız dönüşüm ve sprite rengi**: arayüz saydamlığı/konumu, ışık enerjisi/yarıçapı, kamera yakınlığı tween'lenemez | Menü geçişi, ışık yanması gibi her efekt elle kare kare kod | Kodda üstel yumuşatma (`sf::damp`) | Tween hedefleri: UI rengi/konumu, ışık, kamera, ses düzeyi |
| 5 ✔ **düzeltildi (A9.4, `quitGame()`)** | **Güvenli "oyundan çık" yok**: `Application::get()->quit()` editörde oynarken editörü kapatır | Menüde Çıkış düğmesi yapan kullanıcı editörünü kapatır | Çıkış düğmesi yalnız dışa aktarılan oyunda | `Game::quit()`: editörde oynatmayı durdurur |
| 6 ✔ **düzeltildi (A9.3)** | **`overlaps()` kapsülü bilmiyor**: kutu çarpıştırıcı yoksa sprite boyutuna düşüyor | Kapsüllü karakterde temas kutusu sprite kadar büyük, haksız hasar | Elle oyuncu vuruş kutusu (`sf::playerBox`) | Çarpıştırıcı şekline göre örtüşme (`touching(other)`) |
| 7 ✔ **çözüldü (C0-12)** | **Varsayılan girdi çakışması**: `jump` W'ye de bağlı, `move_up` da W | Yukarı atılma/tırmanma yapan oyunda W hem zıplar hem nişan alır | Projeye `input.json` | Varsayılanda W'yi zıplamadan çıkar ya da editörde girdi haritası düzenleyicisi |
| 8 ✔ **çözüldü (C0-9)** | **Ayarlar ve kayıt aynı depoda**: `GameData::load` bütün depoyu değiştirir | Ayar menüsündeki ses düzeyi kayıt yüklenince kaybolur | Ayarlar da kayıt yuvasında | Ayrı kalıcı ayar deposu (`Settings::set/get`, otomatik kayıt) |
| 9 ✔ **çözüldü (C0-10)** | **`spawnBurst` görünüm parametresi almıyor** (karışım, ışıktan etkilenmeme, yerçekimi, katman) | Kıvılcım patlaması karanlıkta görünmez | Dönen yayıcının bileşenini sonradan değiştirme | `spawnBurst(..., BurstStyle)` ya da prefab'lı patlama |
| 10 ✔ **çözüldü (C0-3)** | **Prefab örneğinde script ayarı değiştirilemez** | Her plakanın bağlı olduğu kapı farklı → plaka prefab olamaz | Plaka/kapı satır içi nesne | Plan C1.5 (örnek geçersiz kılma) |
| 11 ✔ **çözüldü (C0-1)** | **Otomatik karo (autotile) yok**: kenar karoları elle seçilir | Büyük bölüm boyamak çok uzun sürer | Bölümler ASCII'den betikle üretildi | Plan C3.1 (terrain) |
| 12 ✔ **çözüldü (C0-8)** | **Kamera öne bakma / ölü bölge yok**: yalnız sabit `followOffset` | Hızlı platform oyununda kamera geç kalır | Kamera script'i ofseti kaydırır | Kamera: lookahead + dikey ölü bölge seçenekleri |
| 14 ✔ **çözüldü (C0-11)** | **Harici IDE desteği yok**: ScriptBuilder proje için `compile_commands.json` / `.clangd` üretmiyor | VS Code/CLion'da her satırda sahte hata, tamamlama yok (editörün kendi kod editörü dışında) | — (gerçek derleme `--build-scripts`) | Derlerken `.myengine/compile_commands.json` yaz, kökte `.clangd` öner |
| 15 ✔ **çözüldü (C0-6)** | **Üste açılan sahnenin altı çizilmez**: `pushScene` yalnız en üstteki sahneyi çizer (`Application::renderScene` → `getCurrent`) | Yarı saydam duraklatma menüsü yapılamaz; oyun arkada görünmez | Duraklatma sahnesine kendi koyu zemini | Sahne ayarında "üst katman" (altındaki sahneler de çizilir) ya da Godot gibi işleme modu (C1.1) |
| 16 ✔ **çözüldü (C0-14)** | **Parallax kayması dünya kökenine göre** (`SceneRender/Parallax.cpp`: `kamera × (1 − oran)`); düzenleme görünümünde parallax uygulanmaz | Editörde kameranın başladığı yere konan arka plan oyunda yarım ekran kayar (1280×720'de 360 px); kullanıcı nedenini göremez | Arka planı (0,0)'a koydum | Kaymayı katmanın kendi konumuna göre hesapla (`(kamera − konum) × (1 − oran)`) ya da editörde oyun görünümüyle aynı önizleme |
| 17 ✔ **düzeltildi (A9.2)** | **Animasyon geçiş eğrisi adları büyük/küçük harf duyarlı** (`"in"` geçerli, `"In"` sahneyi açılmaz yapar: "unknown ease") | Elle düzenlenen ya da araçla üretilen sahne tek harf yüzünden hiç açılmaz | Küçük harf | Okurken büyük/küçük harf duyarsız karşılaştır; bilinmeyen eğride uyarı verip doğrusal kullan (sahneyi düşürme) |
| 18 ✔ **HATA, düzeltildi** | **Tilemap 2D ışıktan etkilenmiyordu** (harita (0,0)'da değilse): parçalar yerel uzayda saklanıp model matrisiyle çiziliyordu, batch shader'ı ışığı ve `WORLD_POSITION`'ı instance konumundan hesaplıyor → ışık harita konumu kadar kaymış yerde | Işıklı her oyunda zemin feneri görmüyor; "ışık çalışmıyor" sanılır. Kullanıcı aşamaz | `TilemapRenderer`: parçalar dünya uzayında üretilir, harita taşınınca yeniden kurulur | rhi_parity'ye (0,0) dışında tilemap + ışık sahnesi eklenmeli |
| 19 ✔ **çözüldü (C0-13)** | **Yazı tipi seçeneği yok**: motor ve şablonlar yalnız Inter ile geliyor; oyuna uygun yazı tipi bulmak kullanıcıya kalıyor | Piksel sanatlı oyunda modern arayüz yazısı "alakasız" duruyor (kullanıcı geri bildirimi) | OFL lisanslı piksel yazı tipi projeye eklendi | Şablonlarla birkaç OFL yazı tipi (piksel, serif, el yazısı) + editörde yazı tipi önizlemesi |
| 20 ✔ | **Dünya yazısı ışıkla kararıyordu**, "ışıktan etkilenmez" seçeneği yoktu | Karanlık sahnede başlık/tabela/ipucu görünmez | **Motora eklendi**: `TextComponent::unshaded` (sahne dosyası, Inspector "Işıktan etkilenmez", çizim) | — |
| 21 ✔ **uyarı eklendi (A9.5)** | **Negatif katman sessizce 0'a sıkıştırılır** (çizim 0–15; Inspector zaten sınırlıyor, kod/dosya sınırlamıyor) | Koddan `layer = -1` verilen arka plan öndekilerle karışır, neden anlaşılmaz | Katmanlar 0–15 | Okurken/atarken uyarı ya da katman aralığını genişlet |
| 22 ✔ **HATA, düzeltildi** | **Kinematik gövde script'ten ışınlanamıyordu**: Transform'a yazılan konuma gövde hızla sürülür (A1); büyük sıçrama Box2D hız sınırına takılıp kesiliyor, gövdenin konumu Transform'a geri yazılınca hedef kayboluyordu (kare başına ~200 px'ten fazlası sessizce kesilir) | Platformu yerine sıfırlamak, yeniden doğurmak çalışmaz | `PhysicsWorld`: adım başına 4 m'den uzun yol ışınlamadır | — |
| 23 ✔ **çözüldü (C0-15)** | **Nesne başına tek script** (Godot gibi) | İki davranışı (yükselme + öldürücü temas) bir nesneye takamaz; nedenini sahne açılınca değil, oyun çalışmayınca anlar | Çocuk nesneye ikinci script | Belgede "çocuk nesne" kalıbı; Inspector ikinci script eklenmek istenince öneri |
| 24 ✔ **çözüldü (C0-7)** | **Eklem zinciri elle kurulur**: köprü = 20+ nesne, her eklemin bağlandığı nesne adla yazılır | İp köprü/zincir yapmak çok uzun sürer | Betikle üretim | "Zincir" yardımcı bileşeni ya da çoğaltınca eklemi otomatik bağlama |
| 13 ✔ **doğrulandı, belgelendi (A9.6)** | Kinematik karakter ↔ kinematik düşman temasında `onCollision` gelmez (Box2D kinematik-kinematik temas üretmez; tetik çarpıştırıcıyla gelir) | "Düşman bana değince" kodu sessizce çalışmaz | Kutu örtüşmesi | Doğrula; gerekirse Area (tetik bölgesi) API'si |

## İlerleme

| Adım | Durum |
|---|---|
| G0 Tasarım belgesi | ✅ |
| G1 Görsel üretimi (karakter, düşmanlar, tileset + derin karolar, arka planlar, arayüz) | ✅ |
| G2 Script'ler + prefab'lar | ✅ |
| G3 Üç bölüm + menü/ayarlar/HUD/duraklatma/sonuç/son | ✅ |
| G4 Ses (20 efekt) ve müzik (5 döngü) | ✅ |
| G5 Uçtan uca test (`ctest sonfener`, 52 denetim), ekran görüntüleri, editörde erişim taraması | ✅ |
| G6 Eski platform örneğinin kaldırılması | ✅ |

### G6'da yapılanlar
- `templates/platformer` ve altın dosyaları silindi. Örnek shader'lar, `ornekler/shader_vitrini.json`
  (Son Fener görselleriyle) ve Tiled örneği `templates/sonfener/` altına taşındı.
- Motor kodu hiçbir oyunun adını bilmiyor: proje yöneticisi `templates/` klasörünü `template.json`
  "order" sırasıyla listeler, varsayılan seçim ilk şablondur; `main.cpp`'deki örnek oyun yolu yalnız
  script'leri gömülü (script host'suz) derlemede CMake'in verdiği `MYENGINE_EMBEDDED_GAME` ile.
- `demo_game` testi kalktı, rolünü `sonfener` aldı (`MYENGINE_DEMO_PROJECT_DIR` → sonfener).
  Altın dosya testi Son Fener sahnelerini ve prefab'larını denetler (gizli klasörler atlanır).
- Paketleme: `package_mac.sh`, `MyEngine.ps1`, `windows.yml` Son Fener'i önceden derler ve dışa aktarır.
  Fontu eski şablondan okuyan testler `Assets/fonts/Inter.ttf`'e geçti. `THIRD_PARTY.txt`'e Pixelify Sans.
- Proje yöneticisi kartı uzun açıklamada büyür (Son Fener açıklaması taşıyordu).
- Paketleme betikleri (`package_mac.sh`, `MyEngine.ps1`, `windows.yml`) şablon adı bilmez: `Scripts/` klasörü
  olan her şablonu hazır derler ve deneme dışa aktarmasından geçirir; beklenen script sayısı şablonun
  kaynağından sayılır (eski betik platform örneğinin "11 script"ini arıyordu). Script host'suz derlemede
  gömülecek oyun CMake seçeneği: `MYENGINE_EMBEDDED_GAME_DIR`.
- Doğrulama: ctest 9/9, proje yöneticisi + shader vitrini ekran görüntüsü, `--export` → oyun açıldı.

## Değerlendirme özeti (kullanıcı sorusu: "bir kullanıcı bu oyunu yapabilir miydi, editör özellikleri rahat sunuyor mu?")

**Motor hataları (oyun yazılırken bulundu, düzeltildi):** tilemap ışık görmüyordu (#18), kinematik
gövde script'ten ışınlanamıyordu (#22). İkisi de kullanıcının aşamayacağı türdendi.
**Motora eklenenler:** dünya yazısına "ışıktan etkilenmez" (#20); otomasyon kancaları
`MYENGINE_START_SCENE`, `MYENGINE_MUTE`.

**Editör iyi sunuyor:** sahne ayarları (fizik, yol bulma, müzik, ışık/parlama/vinyet), tilemap'in bütün
ayarları (gölge, çarpışma, filtre), sprite/ışık/parçacık/shader kartları, Animasyon Oynatıcı zaman
çizelgesi (izler, olay izi), arayüz yerleşimi ve kontrolleri, script ayarları (properties), prefab örnekleri.

**Kullanıcının takılacağı yerler (öncelik sırasıyla):**
1. Karo boyamada otomatik kenar yok (#11) — büyük bölümü elle boyamak saatler sürer.
2. Adlı sprite animasyonu yok (#2) ve çok satırlı sayfa ters (#1, hata) — karakter animasyonu zor.
3. Script'ler arası erişim yok (#3), tween UI/ışık/kamerayı canlandıramıyor (#4) — oyun mantığı ve
   efektler için ileri seviye kod gerekiyor.
4. Prefab örneğinde script ayarı değiştirilemiyor (#10); eklem zincirleri (köprü) elle 20+ nesne (#24).
5. Üste açılan sahne altını çizmiyor (#15) — yarı saydam duraklatma menüsü yapılamıyor.
6. Parallax kökene göre kayıyor (#16), negatif katman sessizce 0 (#21), geçiş eğrisi adı büyük/küçük
   harf duyarlı (#17) — "neden böyle görünüyor" sorunları.
7. Ayar deposu ayrı değil (#8), güvenli çıkış yok (#5), harici IDE desteği yok (#14), yalnız Inter yazı tipi (#19).

Bu oyunun üretim yolu (betikle görsel/bölüm/ses) bir kullanıcının izleyeceği yol değil; aynı içerik
editörde ancak #11 (autotile), #2 (sprite kareleri) ve #10 (prefab geçersiz kılma) çözülünce makul sürede yapılır.
Öneri: bunlar Faz C'nin başına (C2/C3) alınsın.
