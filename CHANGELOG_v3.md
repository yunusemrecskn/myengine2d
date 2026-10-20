# DEĞİŞİKLİK GÜNLÜĞÜ — 2D Game Engine v3 / v3.5 (Bitirme II — Final)

---

# v5.1 — YENİ ÖZELLİKLER (Faz C: Son Fener gereklilikleri, oyun çalışma zamanı, editör, içerik araçları, kalite)

## Karo haritaları
- Otomatik karo (terrain): boyanan zeminin kenar, köşe ve iç karoları kendiliğinden
  seçilir (Kenar 16 / Blob 47, çeşitler). Terrain'ler karo görselinin yanındaki
  `.tileset.json` dosyasında; Tile Paleti'nden oluşturulur ve düzenlenir.
- Tile Paleti araçları: Fırça, Çizgi, Dikdörtgen, Dolgu (terrain ile de). Sahnede
  etkilenecek hücreler önizlenir; bir sürükleme tek geri alma adımıdır.
- Script'ten: `Autotile::paint/erase/paintRect/paintCells/floodRegion...`,
  `TilemapComponent::cellAt` (dünya → hücre) ve `TilemapRenderer::rebuildColliders`
  (oyun sırasında değişen haritanın çarpışması).

## Sprite kareleri
- Animasyon bileşenine adlı klipler (Godot SpriteFrames gibi): "bekle", "kos", "zipla";
  her klibin kendi kareleri, hızı ve döngüsü. Kareler Inspector'da sayfanın ızgarasından
  seçilir, klip Inspector'da önizlenir. Script'ten `playFrames("kos")`, `framesFinished()`.

## Prefab'lar
- Örnek kökünün bileşenleri yalnız o örnek için değiştirilebilir, eklenip kaldırılabilir
  (ör. her plakanın açtığı kapı). Sahneye yalnız fark yazılır; prefab düzenlenince
  değiştirilmemiş alanlar örneklere yine gelir. Inspector'da değişen bileşenler ve
  "Prefab'a döndür".

## Script'ler
- `scriptOf<T>(nesne)` / `scriptOf<T>("ad")`: başka nesnenin script'ine doğrudan erişim
  (henüz başlamadıysa o anda başlatılır; tür uymazsa nullptr).

- Tween her canlandırılabilir özelliğe uygulanır: `tween(fener).propertyTo("light.energy", 0.f, 1.f)`
  (arayüz rengi/konumu/boyutu, ışık, kamera yakınlığı ve kayması, ses düzeyi, shader parametreleri).

## Varlıklar
- Doku içe aktarma ayarı (Proje paneli > sağ tık > İçe aktarma: Varsayılan, Piksel sanatı,
  Yumuşak) `resim.png.meta` yan dosyasında; dosya kalıcı bir UUID taşır.
- Editör, başka programda kaydedilen resimleri bir saniye içinde yeniler.
- `loadSceneAsync` + `loadingProgress`: görseller arka planda yüklenir (yükleme ekranı).
- Oyunda sahne yığını değişince kullanılmayan dokular bırakılır.

## Script yaşam döngüsü ve fizik
- `onFixedUpdate` (sabit fizik adımında; kuvvetler o adıma), `onReady`, `onLateUpdate`.
- Fizik interpolasyonu: yüksek tazelemeli ekranda dinamik gövdeler akıcı (Ayarlar > Fizik);
  kamera takibi çizilen konumu izler.

## Nesne durumu
- Etkin / görünür bayrakları (alt ağaca miras), oyun duraklatması (`pauseGame`) ve işleme modu
  (Duraklatılabilir, Her zaman, Yalnız duraklatılınca, Kapalı). Inspector'da etkin kutusu ve
  göz, hiyerarşide göz düğmesi; script'te `setEnabled`, `setVisible`, `onEnable/onDisable`.

## Sahneler
- Üst katman sahne (Görüntü > Üst katman): üstüne açıldığı sahne donuk olarak görünmeye
  devam eder; yarı saydam duraklatma menüsü, envanter. Son Fener'in duraklatması böyle.

## Çizim
- Y sıralı katmanlar (sahne ayarı) ve sprite sıralama noktası; ışığın aydınlattığı katmanlar
  (katman maskesi); aynı anda etkili ışık sınırı 16'dan 32'ye.
- Tuval katmanı (Godot CanvasLayer): ekrana sabit sprite, çokgen, çizgi ve metinler.
- Yol ve Yol Takipçisi (Godot Path2D/PathFollow2D): düz ya da yumuşak, açık ya da kapalı
  rotalar; hız, başa dön / gidip gel / dur, yöne dönme, kayma; editörde sahnede çizilir.
  "Hareketli platform" şablonu üstündekini taşır.
- Alt görüntü (Godot SubViewport): sahneyi bir dokuya çizer; sprite, çokgen, arayüz resmi ve
  materyaller `viewport:<ad>` ile gösterir (mini harita, ayna, güvenlik kamerası ekranı).
  Kendini örnekleme koruması; "Mini harita" şablonu.
- Düzeltme: sahnedeki "Ekle" listesi bazı şablonları göstermiyordu (Kaydırma kutusu, Metin
  kutusu, Açılır liste, Sekmeler).

## Girdi
- Oyun içi tuş atama: `Input::pressedBinding` + `InputMap::rebind` (çakışan tuş diğer
  eylemden kalkar), `resetToDefaults` / `resetAction`; oyuncunun tuşları kayıt klasöründe
  `player.input.json` olarak kendiliğinden saklanır.
- Dokunmatik ekran: parmak listesi, oyun görünümü koordinatı.
- Ekran düğmeleri: Düğme'nin "Girdi eylemi" alanı (çoklu dokunma), `Input::setVirtualAction`.

## Editör
- Çoklu seçim: hiyerarşide Ctrl/⌘ ve Shift, sahnede Shift/⌘ ve kutu seçimi; toplu taşıma,
  döndürme, ölçekleme; Inspector'da ortak alanların birlikte düzenlenmesi (yansımadan);
  çoğalt/sil bütün seçime.
- Sahne sekmeleri: birden çok sahne/prefab açık, her birinin kendi geçmişi, seçimi ve
  görünümü; kaydedilmemiş sekmede kapatırken soru, çıkışta bütün sekmeler.
- Hızlı Aç (Ctrl/⌘+P; bulanık dosya adı, @ ile nesne), Dosyalarda ara (Ctrl/⌘+Shift+F),
  kod editöründe bul/değiştir (eşleşmeler vurgulu) ve satıra git (Ctrl/⌘+G).
- Pano: kes/kopyala/yapıştır (sistem panosunda JSON; sahneler ve editör pencereleri
  arasında, dünya konumu ve alt ağaçla); sağ tıkta "Buraya yapıştır".
- Varlık işlemleri (Proje paneli): yeniden adlandır (F2), klasöre sürükleyerek taşı, Çöp
  Sepeti'ne taşı (Delete). Taşımada sahne, prefab, script ve project.json'daki başvurular
  güncellenir (önce kaç dosyada kaç yer olduğu gösterilir); .meta ve .tileset.json yan
  dosyaları birlikte gider; açık sahneler, geri alma geçmişi ve kod editörü yeni yolları alır.
  Silmeden önce kullanım uyarısı. Seçili dosyanın bilgi şeridi: küçük resim, boyut, içe
  aktarma ayarı.
- Geçmiş paneli (Görünüm > Geçmiş, Inspector'ın yanında): sahnenin geri alma adımları
  etiket ve saatiyle ("Eklendi: Coin 2", "Kutu · Sprite", "Yeniden adlandırıldı: A → B",
  "3 nesne · Dönüşüm"); tıklanan adıma tek seferde dönülür, geri alınanlar soluk,
  kaydedilmiş adımda "kayıtlı". Etiketler anlık görüntülerin farkından kendiliğinden çıkar.
- Cetvel ve kılavuz çizgileri: sahnenin kenarında dünya koordinatlı cetvel; cetvelden
  sürükleyerek kılavuz, cetvele bırakınca silinir (sahne başına saklanır). Sürüklenen nesne
  diğer nesnelerin kenar ve merkezlerine ve kılavuzlara oturur (pembe hiza çizgisi). Izgara
  ve kenetleme ayarları artık kalıcı.
- Canlı hata ayıklayıcı: "Ayrı pencerede oyna" ile açılan oyun editörün Canlı Oyun paneline
  bağlanır (yalnız 127.0.0.1): sahne ağacı, seçilen nesnenin bileşenleri (canlı düzenlenir),
  FPS/çizim/sistem süreleri, duraklat, oyunun günlüğü Konsol'da "[oyun]" önekiyle ve
  "Hata ayıklayıcıyı iliştir" (macOS'ta lldb, Windows'ta Visual Studio). Dışa aktarılan oyun
  bayrak verilmedikçe hiçbir port açmaz.
- Profiler: GPU kare süresi artık OpenGL (zaman sorgusu) ve Vulkan'da (zaman damgası) da
  ölçülür; tahmini GPU belleği (doku ve render hedefi sayısı/MB) ve en büyük dokular.
- Kısayol düzenleyici (Ayarlar > Kısayollar): her eylemin tuşu değiştirilir, kaldırılır ya da
  varsayılana döner; çakışan kısayol öbür eylemden alınır. Menüler, palet ve Hakkında
  tablosu yeni tuşları gösterir; seçimler shortcuts.json'da kalıcı.
- Çeviri tablosu düzenleyicisi: Proje panelinde bir CSV'ye çift tıklayınca ızgara olarak açılır
  (anahtar + dil sütunları); eksik çeviriler vurgulanır ve dil başına sayılır, anahtar ve dil
  eklenir, satır silinir. Kaydedince sahnedeki yazılar hemen yenilenir.
- Özel tema: Görünüm > Tema > Özel temayı düzenle; bir hazır temadan başlayıp zemin, yazı,
  vurgu ve degrade renkleri canlı seçilir, custom_theme.json'da kalıcı.
- Hazır shader efektleri: Shader Materyali kartında "Hazır efekt..." galerisi (13 efekt: renk,
  hareket, geçiş, yüzey, ekran); seçilen efekt projeye kopyalanır, gürültü isteyenler için
  döşenebilir doku üretilir. Uniform yorumları alanın ipucu olur; "Tümünü varsayılana döndür".
- Proje güven sorusu: bu bilgisayarda ilk kez açılan, script'i olan proje açılmadan önce
  sorulur (Güven ve aç / Kısıtlı modda aç / Vazgeç). Kısıtlı modda hiçbir proje kodu
  derlenmez ya da yüklenmez; Oynat, ayrı pencerede oynatma ve dışa aktarma kapalıdır, üstteki
  şeritten güvenilir. Oluşturulan, script'siz ve daha önce açılmış projeler sorulmaz; liste
  ayar klasöründe (trusted_projects.json).
- Düzeltme: proje değişirken eski projenin derlemesi sürüyorsa onun modülü yeni projede
  yüklü kalabiliyordu; derleme artık modül bırakılmadan önce bekleniyor.
- Windows: büyük test dosyası MSVC'nin bölüm sınırını aşıyordu (C1128); `/bigobj` eklendi.
- Karo ayarları (Tile Paleti > Karo ayarları): karo başına çarpışma şekli (dolu, yok, tek
  yönlü platform, üst/alt yarı, rampa), gölge, animasyon (karo ve sağındakiler, hız) ve
  script'lerin okuduğu özellikler (`Autotile::tileProperty` / `tileNumber`). Karo setinin
  .tileset.json dosyasında; palette küçük işaretlerle görünür. Çarpıştırıcı üretimi, gölge ve
  yol bulma bunlara uyar; animasyonlu karolar yalnız kare değişince parçayı yeniden kurar.
  Tiled karo setlerindeki animasyon ve özellikler de aktarılır.
- Animasyon durum makinesi (Animasyon Ağacı bileşeni + Durum Makinesi paneli): durumlar
  Animasyon Oynatıcı animasyonlarını ya da sprite kliplerini oynatır; geçişlerde koşullar
  (sayı karşılaştırma, bayrak, tetik), "bitince geç", çapraz geçiş süresi ve "herhangi
  durum"dan geçişler; 1D karışım (hıza göre yürü/koş). Script yalnız parametre yazar
  (`setAnimParam`, `setAnimFlag`, `fireAnimTrigger`, `animState`, `onAnimationState`).
  Grafik editörü: sürükle-bırak durumlar ve geçişler, yakınlaştırma, oynarken canlı durum.
- Windows: arama sonuçlarında CRLF dosyaların satır sonundaki `\r` kırpılır.
- Yol eğri editörü: Path2D'ye Bezier tutamaçları (nokta başına giriş/çıkış; yumuşak yola
  eklenince şekil korunur; eklenen nokta eğriyi bozmaz). Sahnede nokta düzenleme: yol, çokgen,
  çarpıştırıcı, çizgi ve ışık engelleyici noktaları sürüklenir, çift tık ekler, sağ tık/Delete
  siler; yolda Alt+sürükle tutamaç çeker, sağ tık Yumuşat/Köşe yap.
- Sprite sayfası dilimleyici: ızgara (sütun × satır ya da kare boyu), kenar boşluğu ve kareler
  arası aralık (Sprite Animasyonu'nda yeni `margin`/`spacing`), saydam şeritlerden otomatik
  ızgara, karelere tıklayarak klip, her satırı klip yapma (boş kareler atlanır), önizleme.
  Inspector'daki Sprite Animasyonu kartından ya da Proje panelinde görsele sağ tıkla açılır.
- Dışa aktarmada sprite atlası: yalnız Sprite dokusu olarak kullanılan küçük PNG'ler atlas
  sayfalarına paketlenir (kenar pikselleri paya uzatılır, içe aktarma ayarı aynı olanlar aynı
  sayfada), orijinaller pakete konmaz. Oyun `atlas/atlas.json`'u okur ve o yollara atlasın
  bölgesini gösteren bir doku görünümü verir (`Renderer2D::createTextureView`; sprite karesi,
  9 dilim ve script UV'si bölgeye çevrilir). Dışa aktarma penceresinde kutucuk, komut satırında
  `--no-atlas`.
- Oyun penceresinin simgesi: projenin ikonu (`game.icon`) çalışan pencereye de verilir
  (`AppConfig::icon`, `Window::setIcon`); dışa aktarma simgeyi pakete `game_icon.png` olarak
  koyar. Son Fener'e piksel sanatı bir simge eklendi.
- Kalite (C5): çökme işleyicisi (`Platform/CrashHandler`: macOS'ta sinyaller + ayrı sinyal
  yığını, Windows'ta yakalanmamış istisna süzgeci + StackWalk64; editör, oyun ve testler çökünce
  yığın izini `crash.log`'a ve stderr'e yazar, editör ve oyun pencereyle haber verir).
  `tools/sanitize.sh` + `mac-asan` ön ayarı (ASan + UBSan ile bütün testler ve fuzz). Fuzz
  hedefleri (sahne JSON'u, game.pak, project.json; libFuzzer biçimi + her derleyicide çalışan
  mutasyon sürücüsü, JSON ağacında bozma; ctest'te 3000'er girdilik duman koşusu). İlk koşular
  dört tanımsız davranış buldu (düzeltildi): `Navigation`'da sınır dışı float→int çevirisi,
  `AssetManager::loadFont`'ta dev font boyu (font boyu artık en çok 512 px'te hazırlanır),
  `ParticleSystem`'de dev yayma hızı, `SpriteAnimationSystem`'de sütun × satır taşması;
  çöken girdiler `tests/fuzz/corpus/` altında gerileme çekirdeğidir. Ortak `tests/TestHarness.h`;
  editör testleri ayrı `editor_tools` programında. Script API başvurusu `docs/API.md`
  (`tools/make_api_doc.py`, ctest `api_doc`) ve SDK sürüm/kararlılık politikası.
- Bitirme belgesi: `docs/BITIRME.md` (19 bölüm: mimari, kare döngüsü, sahne modeli, script'ler,
  fizik, çizim, yol bulma, ses, arayüz, animasyon, editör, dışa aktarma, kalite güvencesi, örnek
  oyun, ölçümler) ve Word sürümü `docs/BITIRME.docx` (`tools/md_to_docx.py`: kapak, içindekiler,
  sayfa numarası; yalnız standart Python). Sunum ve demo videosu planı `docs/SUNUM_VE_DEMO.md`.
- `tools/install_mac.sh`: kaynağın son halini Release derleyip /Applications/MyEngine.app
  olarak kurar (Launchpad/Spotlight hep güncel motoru açar; önceki yabancı kurulum Çöp
  Sepeti'ne taşınır).

## Kayıt
- Kayıt sürümü: `GameData::setVersion`, `loadedVersion`, `saveVersion(yuva)`.
- Kalıcı nesneler (Persist bileşeni): konum, seçilen bileşenler ve script ayarları kayda
  kendiliğinden girer; oyunda yok edilen nesne kayıtta da yok kalır. Yükledikten sonra
  kapanan sahne yüklenen kaydın üstüne yazmaz.

## Yol bulma
- Taşınabilir yol bulma engeli (yalnız değişen hücreler yenilenir; yolu kesilen ajan
  yeniden yol arar) ve ajanlar arası yerel kaçınma (RVO).

## Arayüz
- Kaydırma kutusu (tekerlek, çubuk, odak takibi; içi kırpılır) ve ipucu. Script'te
  `scrollUI`, `uiScroll`, `scrollUIToEnd`.
- Metin kutusu: yazma, silme, ok tuşları, yapıştırma, parola, harf sınırı, IME. Yazarken
  klavye eylemleri susar. Script'te `onTextSubmitted`, `onTextChanged`, `uiText`,
  `isTypingText`.
- Açılır liste ve sekmeler (fare ve klavye). Script'te `onItemSelected`, `onTabChanged`,
  `uiSelected`, `setUISelected`.
- Arayüz teması (`.theme.json`): alt nesnelere geçer; kontrolde değiştirilmemiş alanlar
  temadan gelir. Inspector'da oluşturma ve düzenleme.

## Yazı
- Yazı tipindeki her harf çizilir: atlasta olmayan harfler (Kiril, Yunan, CJK…) ilk
  kullanıldıklarında eklenir, atlas gerekirse büyür. Eskiden sabit kümenin dışı "?" idi.
- Zengin metin: `[color=…]`, `[b]`, `[img]` (etikette ve metin bileşeninde *Zengin metin*).
- Metin bileşenine satır genişliği (kaydırma), etikete *Kutuya sığdır*.

## Ekran ölçekleme
- Ayarlar > Görüntü > Ekran ölçekleme: Kapalı / Tuval / Görüntü alanı; en-boy oranı Koru /
  Genişlet / Ger; tam sayı ölçek, piksele oturtma, açılış penceresi. Pixel-art tabanı
  (320×180 gibi) artık seçilebilir. Oyun, editörün Oynat görüntüsü ve Oyun önizlemesi aynı
  kuralla çizilir; fare ve `mouseWorldPosition()` bantları hesaba katar.

## Ses
- Veri yolları (Ayarlar > Ses): Ana, Müzik, Efekt, Arayüz, Ortam; ses düzeyi, sessiz, solo.
  Yol başına alçak geçiren süzgeç ve yankı. Ses Kaynağı yolunu seçer; müzik, `playSound` ve
  düğme tıklamaları kendi yollarından geçer. Script'ten `AudioEngine::setBusVolume`,
  `setBusMuted`, `setBusSolo`, `setBusLowPass`, `setBusEcho`.
- 2D konumsal ses: Ses Kaynağı'nda *Konumsal* (iç yarıçap, duyulma uzaklığı; sahnede
  çemberleri), script'te `playSoundAt(dosya, konum)`. Dinleyici sahnenin kamerasıdır.

## Kayıt ve ayarlar
- `Settings::set/get`: oyuncu ayarları kayıttan ayrı ve kendiliğinden kalıcı (kayıt yüklemek
  ses düzeyini sıfırlamaz). Son Fener'in ayarları buraya taşındı.

## Parçacıklar
- `spawnBurst` görünüm alır (`BurstStyle`: karışım, ışıksız, yerçekimi, katman, her yöne,
  görsel) ve editörde tasarlanmış yayıcı prefab'ından patlama kurulabilir.

## Script'ler (IDE)
- Editör derlerken `.myengine/compile_commands.json` yazar ve kökte `.clangd` önerir:
  VS Code (clangd) ve CLion'da tamamlama ve hata işaretleri gerçek derlemeyle aynı.

## Girdi
- Varsayılan girdi haritasında W artık yalnız `move_up`: zıplama Boşluk ve kol A
  (yukarı nişan alan oyunlarda W zıplatmaz; istenirse Ayarlar > Girdi'den eklenir).

## Yazı tipleri
- Boş proje şablonu dört OFL yazı tipiyle gelir (Inter, Pixelify Sans, PT Serif, Patrick Hand);
  editörde yazı tipi seçici her dosyayı kendi biçimiyle gösterir.

## Parallax
- Kayma kökü seçeneği: *Kendi konumu* katmanı editörde konduğu yerde gösterir (yeni
  katmanlarda varsayılan); düzenleme görünümünde isteğe bağlı parallax önizlemesi.

## Editör
- Script'i olan nesneye ikinci script eklenmek istenince "Bileşen ekle" onu bir çocuk nesneye kurar.

## Kamera
- Takipte öne bakma (hedefin hızına göre) ve ölü bölge (küçük hareketlerde kamera durur);
  editörde ölü bölge kamera çerçevesinin içinde görünür.

## Fizik
- Zincir / ip köprü bileşeni: tek nesneden halkalar ve eklemler oyun başlarken kurulur;
  gevşeklik, uçların bir nesneye bağlanması, serbest uç, halka görseli ya da prefab'ı, ip çizgisi.

## Düzeltmeler
- Windows: derleme (`std::max` ile `windows.h` makrosu) ve 400 seviye iç içe bozuk
  sahne dosyasında yığın taşması (derinlik artık inmeden ölçülür; sınır 128).

---

# v5.0 — KATMANLI MİMARİ (Faz B)

Motorun iç yapısı katmanlara ayrıldı; script API'si (`<Engine.h>`) aynı kalır.
Mimari: `docs/MIMARI.md`; plan ve ilerleme: `docs/BUYUK_PLAN.md`.

## Katmanlar ve sahne sistemleri
- Motor kaynakları `Engine/<Katman>/` altında (klasör = katman; `tools/check_layers.py`).
  Script'ler yine yalnız `<Engine.h>` include eder; eski `ECS/Script.h`, `ECS/Components.h`,
  `Core/Input.h`, `Scene/SceneManager.h` yolları 5.x boyunca yönlendirici olarak çalışır.
- Sahnenin kare sırası bir sistem boru hattıdır (`scene.systems()`): oyun kendi sistemini
  bir sistemin önüne/arkasına ekleyebilir, her sistemin süresi Profiler'da görünür.
- Projelerin script modülleri yeni sürümle yeniden derlenir (editör bunu kendiliğinden yapar).
- Motor durumu ikiye ayrıldı: süreç düzeyi (`EngineContext`: pencere, cihaz, doku
  önbelleği, ses aygıtı) ve oyun oturumu (`GameSession`: sahne yığını, GameData,
  rastgele tohum, girdi bağlamaları, dil, çalan sesler). Editör her Oynat'ta taze
  bir oturum kurar; Durdur'da oyunun değiştirdiği hiçbir şey editöre ya da sonraki
  Oynat'a taşınmaz (önceden GameData değerleri ve oyunun seçtiği dil kalıyordu).
- Motorun statik verisi başlıklardan çıktı: script modülleri ve DLL motor durumunun
  ikinci bir kopyasını göremez. Başlıklarda değiştirilebilir statik ctest'te yasak.

## Bileşen kaydı
- Her yerleşik bileşen tek yerde tanımlı (`Scene/Reflection/BuiltinComponents.cpp`):
  alanlar, sahne dosyasındaki anahtarlar, yükleme sınırları, editör menü adı ve
  simgesi, canlandırılabilir alanlar. Sahne dosyası kaydı/yüklemesi, "Bileşen ekle"
  menüsü, Inspector kart başlıkları, hiyerarşi simgeleri ve animasyon izleri bu
  kayıttan üretilir. Sahne dosyası biçimi bayt bayt aynı kaldı (altın dosyalar).
- "Bileşen ekle" menüsü kategorilere göre gruplu (önceden kategoriler karışıktı).

## Script modülü güvenliği
- Modül yüklenirken ABI kimliği denetlenir: eski başlıklarla derlenmiş modül
  (motor güncellendi, script'ler derlenmedi) ya da motor kodunun kopyasını
  içeren modül "script'leri yeniden derleyin" iletisiyle reddedilir
  (önceden çökebilir ya da sessizce yanlış çalışabilirdi).

## Editör
- Bütün eylemler tek kayıtta (`EditorActions`): menüler, Hızlı Komut, kısayollar,
  sağ tık menüsü ve Hakkında'daki kısayol tablosu aynı listeden. Hakkında artık
  bütün kısayolları gösterir; Hızlı Komut'a sahne açma, araçlar, Tiled içe aktarma,
  ayrı pencerede oynatma ve Proje Yöneticisi eklendi.
- Editör kodu alan klasörlerinde (`Editor/App, Viewport, Shell, Document, Play,
  Project, Dialogs, Panels, Tools, UI, Content`); 5300 satırlık EditorApp.cpp bölündü.
- Giriş noktaları ikiye ayrıldı: `Apps/Editor/main.cpp` ve `Apps/Player/main.cpp`
  (ortak oyun başlatıcısı `Runtime/GameLauncher`).

## Oyun ve editör ayrıldı
- Dışa aktarılan oyun artık editörü ve Dear ImGui'yi taşımıyor: çalıştırıcı
  8,6 MB'tan 6,3 MB'a indi, örnek oyunun zip'i 6,1 MB'tan 5,4 MB'a.
- ImGui çizim arka uçları (OpenGL, Metal, Vulkan) RHI'den editöre taşındı.
- **Uyumluluk notu:** `<imgui.h>` include eden bir script artık derlenmez.
  Bu tür script'ler önceden editörde çalışıyordu ama arayüzü oyunda
  bulunmayan bir kütüphaneye dayanıyordu; oyun içi arayüz için UI
  bileşenleri (`UIButtonComponent`, `UILabelComponent`…) kullanılır.

## Örnek oyun: Son Fener
- Eski platform örneğinin yerine üç bölümlük aksiyon-platform oyunu
  (`templates/sonfener`): fener hem ışık hem can, ışıktan kaçan Gölgeler,
  sandık-plaka-kapı bulmacası, hareketli platformlar, ip köprü, yükselen lav,
  menü, ayarlar (ses, sarsıntı, dil), duraklatma ve son ekranı. Örnek
  shader'lar, shader vitrini ve Tiled örneği bu şablondadır.
- Proje yöneticisi şablonları `template.json` sırasıyla listeler; motor kodu
  hiçbir örnek oyunun adını bilmez.

## Yeni
- `quitGame()`: dışa aktarılan oyunda uygulamayı kapatır, editörde yalnız
  oynatmayı durdurur (`Application::get()->quit()` editörü de kapatıyordu).
- Dünya yazısına "Işıktan etkilenmez" seçeneği (`TextComponent::unshaded`).
- Sahne açılamazsa nedeni editörün durum çubuğunda görünür.

## Düzeltmeler
- macOS: uygulama her açılışta "pencereleri yeniden aç" diye sormaz.
- Tilemap 2D ışıktan etkilenir (harita (0,0) dışındayken ışık kaymış yere düşüyordu).
- Kinematik gövde script'ten ışınlanabilir (büyük konum değişikliği sessizce kesiliyordu).
- Çok satırlı sprite sayfası doğru sırayla oynar: kare 0 görselin sol üstü
  (satırlar alttan sayılıyordu). **Uyumluluk notu:** çok satırlı sayfayı bu
  hataya göre ters dizmiş bir proje satır sırasını düzeltmelidir.
- Sahne dosyasındaki adlar (geçiş eğrisi, karışım, gövde türü…) büyük/küçük
  harfe duyarsız okunur; `"In"` bütün sahneyi açılmaz yapmaz.
- `overlaps()` daire, kapsül ve çokgen çarpıştırıcının sınır kutusunu kullanır
  (kutu çarpıştırıcı yoksa sprite boyutuna düşüyordu).
- 0–15 dışındaki çizim katmanı için uyarı (sessizce sıkıştırılıyordu).
- Belge: iki kinematik gövde temas üretmez; tetik çarpıştırıcı ya da `overlaps()`.

---

# v4.1 — HATA DÜZELTMELERİ (Faz A), KOD TAMAMLAMA

Bu sürüm yeni mimariye (v5.0) geçmeden önce motorun mevcut yapısındaki
hataları kapatır. Plan ve ayrıntılar: `docs/BUYUK_PLAN.md`.

## Fizik
- Script, tween ya da Inspector'ın taşıdığı nesnenin çarpıştırıcısı da taşınır
  (Transform ile gövde iki yönlü eşitlenir). Kinematik platform taşınınca hız
  kazanır, üstündeki karakteri götürür.
- Kuvvet (`applyForce`) 30, 60 ve 144 FPS'te aynı etkiyi verir.
- Oyun sırasında değiştirilen gövde/çarpıştırıcı/eklem ayarları uygulanır;
  canlı gövdeye eklenen çarpıştırıcı gövdeyi baştan kurmaz.
- Aynalı ölçekte ofsetler, NaN koruması, eklemin silinen hedefin adaşına
  bağlanmaması, kesin örtüşme sorguları (`overlapCircle/Box`).

## Script yaşam döngüsü ve sahneler
- İlk karedeki ve spawn anındaki çarpışmalar kaybolmaz (`onCreate` fizikten
  önce çalışır; `spawn` script'i hemen başlatır).
- `onCreate`'i hata veren script her kare yeniden kurulmaz; script `onDestroy`
  çalışırken nesnenin bileşenleri yerindedir.
- `every()` doğru sıklıkta çalışır; Durdur'dan sonra oyun sahnesi kendiliğinden
  açılmaz; sahne geçişinde önce eski sahne kapanır.

## Oynat oturumu
- Durdur'da oyunun başlattığı bütün sesler susar; ana ses düzeyi, girdi
  eylemleri, fare yakalama ve rastgele tohum Oynat'tan önceki haline döner.
- Editörün Duraklat düğmesi müziği ve sesleri de dondurur; üstüne sahne
  itilince alttaki sahnenin sesleri bekler.
- Değişen PNG dosyaları Oynat'ta ve editöre dönünce yeniden yüklenir.

## Yol bulma
- Izgara statik engeller değişince kendiliğinden yenilenir, ilk karede de
  engelleri görür; kamera sınırlarını ve ajan hedeflerini kapsar.
- Dinamik gövdeli ajan varınca durur; yerçekimi altında yalnız yatay hız yazar.

## Prefab ve hiyerarşi
- `spawn` prefab'ı bir kez kurar; 10 bin nesneli sahnede bile hızlıdır.
- Prefab örneğinin bütün grupları silinince bu kayda geçer.
- Sıfır ölçekli ebeveyn çocuğu bozmaz.

## Çizim
- Vulkan, o an çizilen karenin kullandığı dokuyu silmez; ekran görüntüsü
  sunumdan önce alınır; editör küçük resimleri 128'den sonra boş kalmaz.
- Silinen dokunun tanıtıcısı başka bir resmi çizmez (Metal/Vulkan).
- Pencere boyutlandırılırken HDR hedefleri birikmez.
- Editör görüntü alanları Retina'da tam çözünürlükte çizilir.

## Editör
- Kod tamamlama (README > Kod tamamlama).
- ⌘/Ctrl+R gizmo'yu Ölçek'e almaz; macOS'ta Backspace nesneyi siler; komut
  paleti Esc ile kapanır.
- Geri al kaydedilmiş hale dönünce sahne temiz sayılır; proje değişiminde
  kaydedilmemiş sahne sorulur; açık sahnenin JSON'u kod editöründe
  kaydedilince düzenlemeler sessizce atılmaz.
- Serbest taşıma kenetlemeye uyar, ızgara kenetleme adımını gösterir;
  sürükleme imleç görüntüden çıkınca kopmaz.
- Hiç kaydedilmemiş sahnenin kurtarma kopyası silinmez.

---

# v4.1 öncesi tarama — MANTIK HATALARI, KULLANILABİLİRLİK, ARAYÜZ

## Mantık hataları
- Kamera sarsıntısı konuma kalıcı yazılıyordu (takipsiz kamera kayardı).
- Script güncellemesi EnTT görünümünde dönüyordu; bir script başka script'li
  nesneyi silince tanımsız davranış. destroy() çalışan script'i siliyordu.
- Script dinleyicileri ve zamanlayıcıları script silinince kalıyordu (çökme).
- Signal: yayın sırasında sökülen dinleyici yine çağrılıyordu.
- Tween: gecikmesi biten tween karenin dt'sini bozuyordu.
- Oyun sırasında eklenen fizik gövdeleri hiç kurulmuyordu.
- Yol bulma ajanı fizik gövdesini 32 kat hızlı sürüyordu.
- Script hızı fizik gövdesinde m/sn, belgede ve karakterde px/sn idi.
- Kare sayısı küçülünce sprite animasyonu taşıyordu; adsız Script bileşeni
  kaydedilmiyordu.

## Yeni
- Ayarlar penceresi (Genel, Görüntü, Girdi, Fizik katmanları, Editör > Çizim).
- Çizim arka ucu seçimi (editör ve oyun); Windows paketi Vulkan, macOS paketi
  OpenGL de içerir; açılamayan arka uçta diğerine geçilir.
- Script ayarları (properties), onCollision, spawn, mouseWorldPosition.
- Inspector Script kartı: Yeni script, Kodu aç, canlı ayarlar.
- Kardeş nesnelerde benzersiz ad; hiyerarşide aynı ad uyarısı.

## Arayüz
- Derinlik katmanlı tema: gömük alanlar, kabarık düğmeler, kenarlı paneller.
- Lucide simgeleri (ISC).
- Kenetleme aracı durumunu yazar; menüler gruplu, yerinde olmayan öğeler taşındı.

---

# v4.0.1 — GÜVENLİK SIKILAŞTIRMASI (Windows)

- Editörün çalışma klasörü açık projedir. Windows'ta yalın adla çağrılan
  sistem araçları (`curl.exe`, `cmd.exe`, `explorer.exe`, `winget`) artık
  yalnız sistem klasörlerinde ve PATH'in mutlak klasörlerinde aranır; projeye
  konmuş sahte bir program çalışmaz. DLL'ler çalışma klasöründe aranmaz
  (`SetDllDirectoryW("")`), cmd'nin başlattığı komutlar da
  (`NoDefaultCurrentDirectoryInExePath`). Derleyici aranırken PATH'teki göreli
  girdiler atlanır. Windows testi sahte programları gerçekten projeye koyup
  çalışmadıklarını doğrular.
- Kurulumsuz zip'in girdileri `/` ayırıcıyla yazılır (Windows PowerShell 5.1
  `\` yazıyordu; zip başka sistemlerde bozuk açılırdı). CI bunu ve zip'in
  bütün dosyalarla açıldığını denetler.
- README: indirilen dosyanın SHA-256 ile doğrulanması, editörün ağ kullanımı,
  başkasından gelen projeler.
- Windows CI hızlandı: testler (Debug) ve paket (Release) iki ayrı makinede
  aynı anda; derleme Ninja ve sccache ile (GitHub Actions önbelleği), değişmeyen
  dosyalar yeniden derlenmez. `MyEngine.ps1` bunu `MYENGINE_SCCACHE` verilince
  yapar (Visual Studio ortamını alır, `build\windows-ninja`, hata ayıklama
  bilgisi `/Z7`); `/MP` yalnız Visual Studio üretecinde. Paket denetimi Visual
  C++ çalışma zamanı DLL'lerini de arar.

---

# v4.0 — SON KULLANICI SÜRÜMÜ: KURULUM, PROJELER, SCRIPT'LER, TEK DOSYA OYUN

MyEngine artık kaynak kodu olmadan indirilip kullanılabilir: proje oluşturma,
C++ script yazma, oyunu tek dosya olarak dışa aktarma ve güncelleme son
kullanıcı için hazır.

## 📦 Dağıtım

- **macOS:** `tools/package_mac.sh` → `MyEngine2D-<sürüm>-macOS.dmg`: açılan
  pencerede uygulama, Uygulamalar kısayolu, ok ve yönerge (arka plan
  `tools/make_dmg_background.cpp`, düzen `tools/dmg_settings.py`, dmgbuild).
  Evrensel (Apple Silicon + Intel), macOS 12+, yalnız sistem framework'leri:
  SDL2, Box2D, GLM, glslang, SPIRV-Cross statik ve kaynaktan
  (`tools/build_deps_mac.sh`). Uygulama ikonu. Ad-hoc imza; Developer ID ve
  notarizasyon isteğe bağlı (`MYENGINE_SIGN_ID`, `MYENGINE_NOTARY_PROFILE`).
  Paketleme kendini dener: editör açılır, şablondan proje (derleyiciyle ve
  derleyicisiz) dışa aktarılır, oyun çalışır, script modülünün beklediği her
  sembolün çalıştırıcıda olduğu doğrulanır.
- **Windows:** kurulum programı `MyEngine2D-<sürüm>-Windows-x64-Setup.exe`
  (Inno Setup, `tools/windows/MyEngine2D.iss`): yönetici izni istemez, Başlat
  menüsü ve isteğe bağlı masaüstü kısayolu, Ayarlar > Uygulamalar'dan kaldırma,
  aynı kimlikle yerinde güncelleme (açık editörü kapatmayı önerir, eski motor
  verilerini temizler). Kurulumsuz kullanım için aynı içerikte zip. Motor
  `MyEngineCore.dll`; paket `MyEngine.exe` + DLL'ler (Visual C++ çalışma zamanı
  dahil) + `engine\` (şablonlar, fontlar, oyun çalıştırıcısı, script SDK'sı,
  lisanslar). UTF-8 kod sayfası manifesti (Türkçe karakterli yollar), uygulama
  ikonu, editörde sürüm bilgisi; dışa aktarılan oyunun .exe'sine oyunun adı ve
  sürümü yazılır. İsteğe bağlı Authenticode imzası (`MYENGINE_SIGN_PFX`).
  GitHub Actions Setup.exe'yi sessizce kurar, kurulan editörle örnek projeyi
  dışa aktarır ve kaldırır.
- **Sürüm yayınlama:** `tools/release.sh` macOS ve Windows dosyalarını bir
  GitHub sürümüne (önce taslak) yükler; editörlerin güncelleme denetimi bu
  sürümü bulur.
- Motor verileri uygulamanın içinde (`Resources/engine`, `engine\`); kullanıcı
  verisi dışarıda: ayarlar, önbellek, günlükler kendi klasörlerinde.

## 🗂️ Projeler

- **Proje Yöneticisi** (açılış ekranı): şablondan yeni proje (Platform oyunu
  örneği, Boş proje), son projeler, klasörden aç. Projeler varsayılan olarak
  Belgeler/MyEngine Projeleri altında; şablonlar salt okunur.
- Örnek oyun motordan ayrıldı: `templates/platformer` (sahneler, varlıklar,
  script'ler, shader örnekleri).
- `project.json`: ad, `formatVersion`, `engineVersion`, başlangıç sahnesi,
  oyun ayarları (başlık, çözünürlük, sürüm, kimlik, ikon). Bilinmeyen alanlar
  korunur; eski biçim yedeklenip taşınır; daha yeni motorun projesi uyarılır.

## 🧩 C++ script'leri

- **Kod editöründe hata işaretleri:** C++ dosyası yazılırken (kaydetmeden)
  arka planda derleyiciyle denetlenir (`ScriptBuilder::checkSyntax`: kaydedilmemiş
  metin `#line` ile asıl dosyanın adı ve satırlarıyla raporlanır, yalnız
  sözdizimi/anlam denetimi). Hatalı satır boyanır, hatalı yer dalgalı çizgiyle
  işaretlenir, ileti satır sonunda ve ipucunda; olukta işaret, alt şeritte
  sayaç (tıkla / F8: sonraki hata) ve imleç konumu. Başlıktaki hata `#include`
  satırına, şablon hatası "requested here" satırına bağlanır. Kaydetme
  derlemesinin sonuçları da işaretlere yansır; Konsol'daki hata satırına
  tıklamak dosyayı o satırda açar.
- Derleyici yokken editör onu arka planda arar; kurulum bitince script'ler
  kendiliğinden derlenir. Windows'ta "Script derleyicisini kur" Build Tools'u
  winget ile kurar.

- **ScriptBuilder:** projenin `Scripts/**/*.cpp` dosyaları derleyiciyle
  doğrudan derlenir (macOS clang++, Windows MSVC cl/link — Build Tools vswhere
  ile bulunur); CMake ve motorun kaynak kodu gerekmez. Artımlı, paralel; hata
  satırları proje köküne göre. Başlıklar ve bayraklar uygulamayla gelen script
  SDK'sından (`tools/make_script_sdk.py`).
- Anında yeniden yükleme her projede; derleyici yoksa DERLEYİCİ YOK rozeti ve
  kurulum yönlendirmesi. Örnek proje hazır derlenmiş script'lerle gelir:
  derleyicisiz de açılır, oynanır, dışa aktarılır.

## 🎮 Dışa aktarma

- Editörsüz **oyun çalıştırıcısı** (MyEnginePlayer). macOS: tek `Oyun.app`
  (`game.pak`, Release script modülü, Info.plist, PNG'den ikon, imza) +
  `Oyun-macOS.zip`. Windows: `Oyun\Oyun.exe` (paket .exe'nin sonunda) +
  DLL'ler + `Oyun-Windows.zip`.
- **game.pak / VirtualFS:** sahne, prefab, doku, font, shader, girdi haritası
  ve ses (akan müzik dahil) paketten okunur.
- Dışa aktarma penceresi ayarları projeye kaydeder, arka planda ilerleme
  gösterir; sonunda Klasörde göster / Oyunu aç. Oynat ▾ > Ayrı pencerede oyna.
- Komut satırı: `--export`, `--build-scripts`.
- Oyun açılamazsa oynayana pencereyle söyler; günlük dosyası.

## 🌐 Çeviri

- `Core/Localization`: `translations.csv` ve `translations/*.csv` tabloları
  (RFC 4180: tırnak, hücre içi satır sonu, BOM). Metin bileşenindeki anahtar
  seçili dilde çizilir; yedek sırası bölgesel kod → ana dil → ilk dil.
- Dil `project.json` → `game.language` ("auto" = oyuncunun sistem dili);
  Oynat ▾ > Oyun dili ve dışa aktarma penceresinde seçilir, `game_boot.json`'a
  yazılır. Editör tabloları değişince yeniden yükler; Inspector çeviriyi gösterir.
- Script: `tr(anahtar)`, `tr(anahtar, {değerler})`, `setLanguage`, `language`.

## ✨ GPU parçacıkları

- `GPUParticlesComponent`: adet (≤200 000), ömür, patlama, tek tur, ön ısıtma,
  çıkış şekli (nokta/daire/kutu), yön ± yayılım, hız, yerçekimi, sönüm
  (analitik), dönüş, hıza hizalama, en-boy, boyut/renk geçişi, doku, karışım.
- `Systems/GPUParticles`: kalıcı instance tamponu (parçacık sırası köşe
  renklerinde), yerleşik `builtin:gpu_particles.shader` (vertex() ile zamandan
  konum/renk/boyut/açı; tur başına karışım fonksiyonuyla rastgele), görünürlük
  sınırı, varsayılan yumuşak daire. `ShaderLibrary::registerSource` (dosyasız shader).
- Editör: Inspector kartı (Baştan düğmesi), Ekle → GPU ateş / yağmur / patlama,
  düzenlerken canlı önizleme. Script: `setEmitting`, `restartParticles`.
- Testler: shader üç backend'de derlenir, saat (ön ısıtma, durdurma, yeniden
  başlatma, hız çarpanı), menzil, kayıt; `rhi_parity` "shader" sahnesinde GPU yayıcısı.

## 🔤 Keskin yazı (mesafe alanı / SDF)

- Font atlası her dosya için bir kez, 40 piksellik taban boyutta mesafe alanı
  olarak kurulur (stb_truetype SDF, raf paketleme) ve bütün puntolar paylaşır.
  Yazı büyütülse, kamera yaklaşsa ya da arayüz ölçeklense de keskin kalır.
- Doku kodunda yeni bit (1024): GL, Metal, Vulkan ve kullanıcı shader'larında
  kenar, UV türevinden hesaplanan bir piksel genişliğinde yumuşatılır (Metal'in
  yarım hassasiyetli örneklemesi pariteyi bozmasın diye). `rhi_parity` "batch"
  sahnesinde küçük ve büyütülmüş yazı.

## 🎞️ Animasyon (AnimationPlayer)

- `ECS/AnimationComponents.h`: animasyonlar (süre, döngü/ileri-geri), iz'ler
  (hedef yolu + özellik ya da olay), anahtarlar (değer, geçiş eğrisi).
- `Systems/AnimationSystem`: 23 özellik + `shader:<uniform>`, ikili aramayla
  örnekleme, eğriler (Core/Tween), olay iz'i (AnimationEvent, `ses:` önekli
  olay sesi çalar), AnimationFinished, açılışta çal, hız (eksi = geri).
- Editör: Animasyon paneli (zaman çizelgesi): animasyon ekle/adlandır/sil, iz
  ekleme (hedef ağacı + nesnedeki özellikler + shader parametreleri), anahtar
  ekle/sürükle/sil, sağ tık eğri, cetvel ve önizleme. Önizleme değerleri geçmişe
  ve kayda girmez (Suspend), bitince geri döner. Inspector kartı.
- Script: `playAnimation`, `stopAnimation`, `isAnimationPlaying`,
  `currentAnimation`, `onAnimationEvent`, `onAnimationFinished`.
- Testler: `gameplay_layer` +20.

## 🖱️ Arayüz (UI)

- `ECS/UIComponents.h`: UIRect (çapa + kayma, en küçük boyut, genişle,
  görünür, fare filtresi, açılınca odaklan), Panel, Etiket (hizalama, satır
  kaydırma), Resim, Düğme (dört durum stili, aç/kapa, tıklama sesi), İlerleme
  çubuğu, Kaydırıcı, Onay kutusu, Kapsayıcı (dikey/yatay kutu, ızgara, ortala,
  kenar boşluğu).
- `Systems/UISystem`: referans çözünürlüğe göre ölçek, ağaç sırasıyla yerleşim,
  en küçük boyut hesabı; fare (Input::getGameMouse, editörün Oynat görüntüsü
  dahil), klavye/gamepad odağı (ui_* eylemleri), olaylar (UIButtonPressed,
  UIValueChanged, UIToggled) tarama sonunda yayılır.
- `Renderer/UIRenderer`: yuvarlak köşeli, kenarı yumuşatılmış kutular, 9 dilimli
  resim, odak çerçevesi; yazı ölçeğe uygun piksel boyutunda keskin.
- Editör: Ekle → Arayüz (hazır Menü dahil), Inspector kartları ve hazır konumlar,
  sahnede seçme/taşıma, Yeni Sahne → Menü ekranı arayüzle.
- Script: `buttonPressed`, `onClick`, `uiValue`/`setUIValue`, `setUIText`,
  `showUI`/`hideUI`, `focusUI`, `pointerOverUI`.
- Testler: `gameplay_layer` +29 (yerleşim, kapsayıcılar, tıklama, panel engeli,
  kaydırıcı, onay kutusu, odak gezinmesi, kayıt gidiş-dönüşü).

## 🎨 Shader köşe aşaması

- `.shader` dosyalarında `vertex()`: `VERTEX` (quad'da yerel, çokgende dünya
  konumu), `UV`, `COLOR`, `WORLD_POSITION`, `TIME`, uniform'lar. GLSL 450 →
  SPIR-V → GLSL 330 / MSL; quad ve mesh için ayrı köşe aşaması. GL, Metal ve
  Vulkan'da kullanıcı köşe aşaması; ışık bloğu ve dokular köşe aşamasına da
  bağlanır. `tools/rhi_parity.sh` "shader" sahnesi üç backend'i karşılaştırır.
- Örnek: `shaders/salinim.shader` (çimen/bayrak sallanması).
- `MyEngineShaderc ... --vertex` / `--vertex-mesh`.

## 🛟 Dayanıklılık ve güncelleme

- Otomatik kayıt (dakikada bir) ve çökme sonrası Geri yükle önerisi; oturum
  kilidiyle çökme tespiti.
- Günlük dosyaları (editör, oyun; önceki oturum `.1`).
- Yeni sürüm bildirimi (GitHub releases/latest, günde en çok bir kez, sessiz).
- Konsol paneli diğer iş parçacıklarından gelen satırları güvenle alır.

## 🧪 Testler

Yeni `script_builder` hedefi (17): SDK okuma, kaynaklar, gerçek derleme,
artımlılık, başlık bağımlılığı, hata satırları, Release yapısı.
`scene_correctness` 100 → 114 (şablonlar, sürüm/göç, son projeler, güncelleme
yanıtı), `game_exporter` 21 → 26 (paket içeriği, Info.plist, zip). Toplam 425.

---

# v3.13 — ÖZEL SHADER'LAR (Godot canvas_item)

## 🎨 .shader dosyaları

- **Dil:** Godot `canvas_item` söz dizimi: `shader_type`, `render_mode`,
  `uniform ... : ipucu = varsayılan`, `void fragment()`. Yerleşikler: `UV`,
  `COLOR`, `VERTEX_COLOR`, `TEXTURE`, `TEXTURE_PIXEL_SIZE`, `TIME`,
  `WORLD_POSITION`, `SCREEN_UV`, `SCREEN_PIXEL_SIZE`, `PI`/`TAU`/`E`.
- **İpuçları:** `source_color`, `hint_range`, `filter_*`, `repeat_*`,
  `hint_default_white/black/transparent`, `hint_normal`, `hint_screen_texture`.
  **render_mode:** `unshaded`, `blend_mix/add/sub/mul/premul_alpha`.
- **Derleme hattı (`Renderer/ShaderCompiler`, `ShaderSpirv`):** .shader → GLSL 450
  (batch fragment shader'ı + kullanıcı kodu) → glslang → SPIR-V (Vulkan) →
  SPIRV-Cross → GLSL 330 (OpenGL) / MSL 2.1 (Metal). Üç backend aynı derlenmiş
  kodu çalıştırır. Hatalar kullanıcının dosyasındaki satırla verilir.
- **RHI:** `createShader`/`destroyShader`, draw tanımlarında `shader` alanı; GL
  program önbelleği, Metal'de karışım modu × hedef biçimi başına pipeline,
  Vulkan'da shader modülü + ertelenmiş pipeline'lar. Aydınlatma bloğunda 16 kullanıcı
  değeri ve ekran boyutu.
- **Materyal (`ShaderMaterialComponent`):** sprite, çokgen, çizgi ve tilemap'te.
  Değerler ve dokular sahne dosyasına yazılır. Aynı shader'ı ve aynı değerleri
  kullanan çizimler tek batch'te birleşir. Doku parametreleri en çok 4.
- **Ekran okuma:** `hint_screen_texture` kullanan bir shader varsa sahne RGBA16F
  ara hedefe çizilir; ekran kopyası karede ilk kullanımda bir kez alınır.
- **Sıcak yükleme (`ShaderLibrary`):** dosya değişince yeniden derlenir; hatada
  eski sürüm çizilmeye devam eder.

## 🛠️ Editör

- Inspector'da **Shader Materyali** kartı: uniform'lar kaydırıcı, renk seçici,
  onay kutusu ve doku alanı olarak görünür; her değerin sıfırlama düğmesi var.
  **Yeni shader** ve **Düzenle** düğmeleri.
- Kod editörü `.shader` dosyalarını GLSL olarak renklendirir (anahtar sözcükler,
  yerleşikler). Kaydedince derleme sonucu durum çubuğunda görünür.
- Proje panelinde shader ikonu ve **+ → Shader dosyası** şablonu; dışa
  aktarma `.shader` dosyalarını pakete katar.
- `shaders/`: 10 örnek (dalga, su, çözülme, kontur, vuruş parlaması, gri ton,
  hologram, buzlu cam, ısı titremesi, şok dalgası) ve `ornekler/shader_vitrini.json`.
- `MyEngineShaderc`: komut satırı derleyicisi (`--glsl450`, `--glsl330`, `--msl`).

## 📊 Ölçüm düzeltmeleri

- Editörün 900×600 en küçük pencere sınırı artık yalnız editörde geçerli. Oyun ve
  ölçüm pencereleri istenen boyutta açılır; Godot kıyasında önceden 2,3 kat fazla
  piksel çiziliyordu.
- Ölçüm penceresi öne alınır. macOS arkadaki pencereyi 60 Hz'e kısıyordu;
  overdraw senaryosu 84 FPS'ten 306 FPS'e çıktı.

## 🧪 Testler

`engine_core` 144 → 173 kontrol: çözümleme, ipuçları ve varsayılanlar, satır
numaralı hatalar, üç backend'e derleme, ekran dokusu, materyal serileştirmesi,
değer sıfırlama, materyal kopyalama. `rhi_parity` "shader" sahnesi: quad, mesh,
kalıcı tampon, ışıklı, dokulu ve ekran okuyan shader'lar GL ve Vulkan'da birebir,
Metal'de ±1. Toplam 389.

---

# v3.12 — RENDER GÜCÜ, ÇOK ÇEKİRDEKLİ FİZİK VE GODOT KIYASI

## 📊 Godot 4 ile kıyas paketi

- `bench/godot`: ölçüm senaryolarının Godot 4 karşılığı. Aynı sayılar, dokular
  (aynı formülle üretilir), konumlar, kamera ve çizim sırası; `--shot` ile son kare.
- `tools/compare_godot.sh`: iki motoru dönüşümlü çalıştırır, en iyi koşuları
  yan yana basar (FPS, medyan kare, CPU, fizik adımı).
- `MyEngineRenderBench --window --count N`: doğrudan 1280×720 pencereye;
  yeni senaryolar `empty`, `glow`, `hierarchy`, `overdraw`, `physics_*`.
- Görüntü eşitliği: sprite, tilemap ve overdraw sahnelerinde iki motorun son
  kareleri aynı ya da kanal başına en fazla 1 farklı. Tilemap birebir aynı.
- Apple M4, pilde ölçüm: render senaryolarında başa baş ya da önde
  (hiyerarşi 1,5×, çok dokulu 1,4×, ekran efektli 1,1×); fizikte 3000 gövdede
  kare hızı ~5×, fizik adımı ~19× hızlı (0,8 ms'ye karşı 16 ms). Overdraw'da
  GPU fragment süresi Metal izinde Godot'tan %7 uzun.

## 🎨 Render

- **Godot ile aynı çizim sırası:** aynı katmanda hiyerarşi sırası (sonra gelen
  üstte), her kök kendi alt ağacıyla. Eskiden ters oluşturma sırasıydı.
  Ağaç tek geçişte çizilir; dünya dönüşümü ebeveynden bir kez türetilir.
- **Karışım modları:** Normal, Toplama, Çıkarma, Çarpma (Sprite ve Parçacık).
  Batch shader'ları ön-çarpılmış renk üretir; mod değişince batch bölünür.
- **Çizim başına örnekleme:** filtre (Doku/Keskin/Yumuşak) ve kenar
  (Kapalı/Tekrarla/Aynala); Sprite'ta Döşeme, Tilemap'te filtre.
- **Ekran efektleri** (Sahne ayarları → Görüntü): arka plan rengi; HDR ara
  hedef; parlama (eşik + 6 kademe dual-Kawase); parlaklık, kontrast, doygunluk
  ve renk tonu; vinyet. HUD efektlerden sonra çizilir.
- **Tilemap parçaları GPU'da kalıcı:** 32×32 hücrelik parçalar bir kez yüklenir,
  yalnız değişen parça yeniden yüklenir. 200×200 haritada sahne CPU süresi
  ~0,5 ms'den ~0,1 ms'ye indi.
- **Metal:** yalnız-çizim yüzeyi (framebufferOnly), yarım hassasiyetli fragment
  shader (dolgu ağırlıklı sahnede ~%10), GPU kare süresi ölçümü.
- **Metal ve Vulkan:** pencere yüzeyi ilk ekran çiziminde alınır (geç alma).
  Efektler açıkken gereksiz ekran temizliği iptal edilir.
- **RHI:** RGBA16F hedefler, tam ekran geçişler (GLSL 330 / MSL / SPIR-V),
  kalıcı instance tamponları, karışım modlu pipeline'lar, sampler önbellekleri.
- `rhi_parity`: karışım, örnekleme, kalıcı tampon ve ekran efektleri üç
  backend'de karşılaştırılır (Metal'in yarım hassasiyeti nedeniyle ±1 tolerans).

## 💡 2D ışıklar ve gölgeler (Godot PointLight2D / LightOccluder2D / CanvasModulate)

- **Işık 2D**: renk, enerji, yarıçap, zayıflama, yükseklik, gölge ve gölge yumuşaklığı.
  **Ortam ışığı** (Sahne ayarları → Görüntü). Işık yoksa ve ortam beyazsa aydınlatma
  tamamen kapalı (ek maliyet yok).
- **Işık Engelleyici**: çokgen; *Önü aydınlık* (Godot cull_mode) ile nesnenin ışığa
  bakan yüzü aydınlık, gölge arkasından. Tilemap'te *Gölge düşürür* (dış hat, birleşik
  kenarlar, karo dizisi değişmedikçe önbellekte).
- **Normal map** ve **Işıktan etkilenmez** (Sprite, Parçacık); ateş şablonu ışıksız.
- İleri (forward) aydınlatma: batch shader'ı görünür ışıkları (en çok 16) dolaşır;
  kutupsal gölge haritası (1024 açı, 16 bit uzaklık) CPU'da ışık başına paralel kurulur,
  shader 5 örnekle yumuşatır. Doku yuvası 15 gölge haritasına ayrıldı (kullanıcı
  dokuları 15 yuva).
- RHI: aydınlatma bloğu (GL uniform dizisi, Metal fragment bytes, Vulkan dinamik
  uniform tamponu + 2. descriptor set), kare içi `updateTexture`.
- Editör: Işık/Işık engelleyici şablonları ve bileşenleri, güneş ikonu, sahnede
  engelleyici çokgenleri ve seçili ışığın çemberi.
- `rhi_parity` "light" sahnesi (Metal'in yarım hassasiyeti nedeniyle ±2 tolerans);
  bench `lights` senaryosu (Godot: PointLight2D + LightOccluder2D + CanvasModulate):
  başa baş, CPU süresi daha düşük.

## 📐 Çokgen, çizgi, 9 dilim, parallax

- **Genel üçgen (mesh) yolu:** `MeshVertex` + `submitMesh` (GL, Metal, Vulkan);
  fragment aşaması batch ile ortak (ışık, karışım, örnekleme). Renderer2D'de
  mesh batch'i quad'larla aynı doku yuvalarını paylaşır, çizim sırası korunur.
- **Çokgen** (Polygon2D): kulak kırpma üçgenleme (içbükey, saat yönü fark etmez),
  dokulu döşeme. **Çizgi** (Line2D): sivri/kesik/yuvarlak birleşim, kare/yuvarlak
  uç, renk geçişi, kapalı çizgi, germe/döşeme. Yerel üçgenler içerik değişmedikçe
  önbellekte.
- **9 dilim** (Sprite) ve **Parallax** (kaydırma oranı, tekrar, kendiliğinden kayma;
  alt ağaç ve tilemap dahil).
- Editör: kartlar, şablonlar, ikonlar, sahnede seçim; rhi_parity "shapes" sahnesi.

## ⚙️ Fizik

- **Core/JobSystem:** motorun ortak iş parçacığı havuzu (paralel-for). Apple
  Silicon'da performans çekirdeği sayısı kadar işçi; `MYENGINE_WORKERS=1`
  çok iş parçacığını kapatır.
- **Box2D v3 çok çekirdekte:** uyanık gövde sayısı 128'in altındayken adım
  seri kalır (küçük oyunlarda ek yük yok). Seri ve paralel sonuç bit bit aynı
  (test edildi). 10.000 gövdede adım süresi 5,7 ms'den 2,5 ms'ye indi.
- **Hareket olaylarıyla eşitleme:** yalnız bu adımda hareket eden gövdelerin
  dönüşümü ECS'e yazılır (eskiden her kare bütün gövdeler sorgulanıyordu).
- **Uyuyabilir** (`canSleep`, Godot `can_sleep`): Inspector'da ve sahne dosyasında.

## 🧪 Testler

`engine_core` 71 → 120 kontrol: malzeme ve ortam serileştirme, örnekleme
kodları, JobSystem (tam bir kez işleme, işçi numaraları, eşzamanlı görevler),
seri/paralel fizik determinizmi, hareket olaylarıyla eşitleme, kutupsal gölge
haritası (uzaklık, açı aralığı, dikiş, önü aydınlık), tilemap dış hattı, ışık
seçimi ve serileştirme, çokgen üçgenleme ve çizgi geometrisi (alan, uçlar,
birleşimler), parallax kopyaları ve 9 dilim kaydı. Toplam 360.

---

# v3.11 — SAHNE AĞACI, PREFAB'LAR, C++ HOT RELOAD VE UNICODE METİN (Faz 1)

## 🌳 Sahne ağacı

Godot'un düğüm ağacının karşılığı: bir nesne başka bir nesnenin çocuğu olabilir;
çocuğun dönüşümü ebeveynine görelidir.

- **Çekirdek (`Scene/Hierarchy.h`):** `RelationshipComponent` (ebeveyn + sıralı
  çocuklar), 2D afin dünya dönüşümü (dönüş, ölçek, eğilme dahil), ebeveyn
  değiştirirken dünyada yerinde kalma, döngü engeli (kendi torununa bağlanamaz).
- **Silme alt ağaçla birlikte.** `registry.destroy` ile doğrudan silinse bile
  ağaçta sarkık bağ kalmaz (çocuklar köke geçer).
- **Kaydet/yükle:** Çocuklar ebeveynin içinde `"Children"` olarak, sıralarıyla;
  bayt-kararlı. Eski sahneler değişmeden açılır. Çoğaltma ve prefab alt ağacı
  kapsar; kopya kaynağın hemen arkasına kardeş olarak yerleşir.
- **Çizim:** Çocuk sprite'lar dünya eksenleriyle çizilir; kök nesnelerin yolu
  değişmedi (10.000 sprite'ta ek maliyet ölçülemeyecek kadar küçük, üç
  backend'de görüntü eşitliği korunuyor). Metin, tilemap ve kamera da ağaçta
  doğru yerde (kamera ebeveynin konumunu alır, açısını almaz — Godot Camera2D).
- **Fizik:** Gövdeler dünya dönüşümüyle kurulur. Dinamik gövdeler ebeveyni
  izlemez; sabit/kinematik çocuk gövdeler her adımda ebeveynle taşınır.
  Tilemap çarpıştırıcıları haritanın çocuğu. Kamera takibi, parçacık yayıcılar,
  collider çizimi ve `isOnFloor/isOnWall` dünya konumuyla çalışır.
- **Script API:** `parent()`, `children()`, `findChild("Ad")`,
  `createChild("Ad")`, `setParent(...)`, `globalPosition()`,
  `setGlobalPosition()`, `globalRotation()`. `distanceTo`, `moveToward`,
  `raycast`, `overlapCircle`, `overlaps` dünya konumu kullanır.
- **Editör:** Hiyerarşi bir ağaç: girinti, aç/kapa okları, sürükle-bırakla
  bağlama/sıralama/köke taşıma, "Alt nesne ekle", "Ebeveynden ayır". Seçilen
  çocuğun ataları kendiliğinden açılır. Sahnede seçim, çerçeve, gizmo ve
  sürükleme dünya uzayında; Inspector'da değerlerin hangi ebeveyne göre olduğu
  yazar.

## 🧩 Prefab'lar: iç içe sahneler

- Prefab örnekleri kaynağa **bağlıdır**: sahneye yalnız kaynak yolu, ad,
  dönüşüm, gruplar ve örneğe sonradan eklenen çocuklar yazılır. Prefab
  düzenlenince bütün örnekler bir sonraki yüklemede güncellenir.
- Prefab dosyası tek köklü bir sahnedir; editörde çift tıklayıp sahne gibi
  düzenlenir. Eski `{"entity": ...}` biçimi de okunur.
- "Prefab olarak kaydet" nesneyi alt ağacıyla kaydeder ve nesneyi o prefab'ın
  örneğine çevirir; ad çakışırsa başka prefab'ın üstüne yazılmaz, dosya adında
  Türkçe harfler korunur.
- Hiyerarşide örnek tek düğüm (iç nesneler gizli); sahnede parçaya tıklamak
  kökü seçer. Inspector'da kaynak kartı, **Prefab'ı aç**, **Bağlantıyı kopar**;
  prefab'dan gelen bileşenler salt okunur.
- İç içe prefab'lar, kendini içeren prefab'a karşı döngü koruması, kaynağı
  silinmiş örnek için referansı koruyan yer tutucu.
- Devre dışı alanlarda editörün kendi çizdiği bileşenler de soluklaşır.
- `scene_correctness` 77 → 95 kontrol; toplam 282.

## 🔥 C++ script'lerde anında yeniden yükleme (Live Coding)

Script'ler C++ olarak kalır (Lua gibi ikinci bir dil yok); editör kapanmadan
yeni kod yüklenir.

- Debug editör derlemesinde (macOS/Linux) `Scripts/` ayrı bir modüle derlenir
  (`GameScripts`); motor çalıştırılabilir dosyada kalır ve sembollerini modüle
  açar, motor durumunun tek kopyası olur.
- Editör `Scripts/` klasörünü izler: dosya kaydedilince (içeride ya da harici
  editörde) yalnız modül arka planda derlenir (~1 sn), bütün sahnelerdeki script
  örnekleri ve fabrika kopyaları bırakılır, eski modül kapanır, yenisi açılır;
  script'ler adlarıyla yeniden bağlanır. Oynanıyorsa oyun yeni kodla baştan
  başlar. Eklenen/silinen script'ler Inspector listesine anında yansır.
- Derleme hatasında eski kod çalışır; hatalar Konsol'da, durum çubuğunda
  **SCRIPT HATASI** rozeti. Elle derleme: Dosya menüsü, komut paleti, `Ctrl/⌘+R`.
- Modül her yüklemede benzersiz bir geçici kopyadan açılır (derleme asıl
  dosyanın üstüne yazabilir, işletim sistemi eski kodu önbellekten vermez).
- Düzeltme: Durdur sahneleri bir sonraki karede sildiği için eski oyun sahnesi
  kapatılmış modülün koduna dokunup çöküyordu; yeniden yüklemeden önce bekleyen
  sahne işlemleri uygulanır.
- Release, dışa aktarılan oyunlar ve Windows: script'ler motora gömülü (değişmedi).
- Durum çubuğu: rozet, mesaj ve metrikler aynı orta çizgide, alt kenara yapışmıyor.
- `scene_correctness` 95 → 100 kontrol (modül kayıtları). Toplam 287.

## 🔤 Unicode metin

- Oyun içi yazılarda Türkçe (ş, ğ, ı, İ ...) ve Latin harfleri, yaygın
  noktalama (– — “ ” … € ₺) görünür. Metin UTF-8 çözülür, fontta olmayan harf
  "?" ile çizilir, harf aralıkları kerning tablosundan gelir (GPOS okunamazsa
  eski `kern` tablosuna düşülür). Atlas fonta göre büyür.

## 🎛 Arayüz düzeltmeleri

- Sahne ayarlarındaki "Platform · Ay · Yok" yazıları kırpılıp sola kayıyordu;
  parçalı düğme alanı yazı uzunluğuna göre paylaştırır.
- Açılır listelerde editörün ince oku, kaydırıcılarda dolan çubuk, sekmelerde
  düzgün aralık (görünmez çarpı boşluğu kalktı; sağ tık "Paneli kapat").
- Konsol araç çubuğu tek hizada, Tile Paleti ve Dışa Aktar penceresi yeni
  düzende, Hakkında'da tutarlı kısayol yazımı.

## ✅ Testler

- `engine_core` 61 → 71 (UTF-8, Türkçe glyph'ler, kerning, tilemap
  çarpıştırıcılarının haritayla taşınması), `scene_correctness` 58 → 77 (sahne
  ağacı). Toplam 264 kontrol.

---

# v3.10 — YENİ EDİTÖR GÖRÜNÜMÜ, CANLI TEMALAR, SEZGİSEL SAHNE DÜZENLEME

## 🎨 Görünüm

- **Tek satırlık başlık:** Logo · Dosya Düzen Görünüm Yardım · sahne çipi (▾
  projedeki sahneler) | ortada Oynat ▾ · Duraklat · Tek kare | sağda Geri al ·
  Yinele · Kaydet ▾. Ayrı menü çubuğu ve araç çubuğu tek satırda birleşti.
  Menüler tıklayınca açılır, biri açıkken diğerinin üstüne gelmek geçiş yapar.
- **Kart düzeni:** Başlık, sol etkinlik çubuğu ve durum çubuğu uygulamanın
  zemin rengindedir; paneller bunun içinde yuvarlak köşeli kartlar olarak durur.
- **Dolgulu eylem düğmeleri:** Oynat yeşil, Durdur kırmızı. Kaydet,
  kaydedilmemiş değişiklik varken temanın aksan rengiyle dolar.
- **Canlı ve ayırt edilebilir temalar:** Her temanın zemin tonları da kendi
  renginde (Grafit, Gece Yarısı, Okyanus, Orman, Neon, Aydınlık, Gün Batımı).
  Her temanın ikinci bir canlı rengi var (logo, kaydedilmemiş işareti, galeri).
- **Tema galerisi:** ⚙ ve Görünüm ▸ Tema, her temayı kendi renkleriyle çizilmiş
  küçük bir editör önizlemesi olarak gösterir. Tıklamak listeyi kapatmaz,
  temalar yan yana denenebilir.
- **Açık tema düzeltmesi:** Açık temada giriş alanları ve düğmeler zeminle aynı
  renkteydi, özellikle pencerelerde görünmüyordu. Artık bir ton koyu çiziliyor.
- **Sahne ızgarası ve kamera çerçevesi** temaya uyuyor (açık temada koyu
  ızgara, kamera çerçevesi aksan renginde).

## 🧩 Sahne düzenleme

- **Sahnede araç kutusu (sol üst):** Seç, Taşı, Döndür, Ölçekle, Mıknatıs ▾ ve
  **+ Ekle**. Araçlar başlıktan sahnenin üstüne taşındı; oynarken gizlenir.
- **Sağ tık menüsü:** Sahnede sağ tıklamak (sürüklemeden) o noktaya hazır nesne
  ekler: sprite, metin, ekran metni, kamera, fizik kutusu, zemin, tetik alanı,
  parçacık, tilemap. Bir nesnenin üstünde sağ tıklayınca Çoğalt, Odaklan,
  Prefab olarak kaydet ve Sil çıkar. Sağ ya da orta tuşla sürüklemek kaydırır.
- **Üzerine gelince çerçeve:** İmlecin altındaki nesnenin çerçevesi belirir.
  Seçili nesnenin çerçevesi temanın aksan renginde çizilir.
- **Daha doğru seçim:** Döndürülmüş sprite'lar, metinler, ekran metinleri (HUD),
  çarpıştırıcılar ve tilemap'ler kapladıkları alandan seçilir. Eşit katmanda
  küçük nesne öne geçer (büyük zeminin üstündeki para seçilebilir).
- **Görünmeyen nesnelere ikon:** Kamera, boş nesne, ses, parçacık yayıcı
  sahnede küçük bir ikonla görünür ve ikonundan seçilir.
- **Boş sahne kartı:** Kamera dışında nesne yoksa sahnenin ortasında ne
  yapılacağını söyleyen bir kart ve **Nesne ekle** düğmesi çıkar.
- **Görünüm ▾ sağ altta:** Yakınlaştırma ve görünüm seçenekleri üst köşelerdeki
  oyun yazılarını (skor, can) örtmesin diye sağ alt köşeye taşındı.
- **Oynarken çerçeve:** Oynat modunda sahnenin çevresinde kırmızı (duraklatınca
  kehribar) ince bir çerçeve, değişikliklerin kalıcı olmadığını hatırlatır.

## 🎬 Sahne oluşturma

- **Yeni Sahne penceresi (`Ctrl/⌘+N`):** Ad ve dört şablon: Boş sahne,
  Platform (yerçekimi, zemin, fizik kutusu), Kuşbakışı (yerçekimi yok, oyuncu),
  Menü ekranı (başlık ve bilgi yazısı). Sahne hemen projeye kaydedilir ve açılır.
  Projenin ilk sahnesi otomatik olarak başlangıç sahnesi olur.
- **Sahnesiz proje:** Sahne dosyası olmayan bir proje açılınca Yeni Sahne
  penceresi kendiliğinden gelir.
- **Sahne ayarları Inspector'da:** Hiçbir nesne seçili değilken Inspector
  sahnenin kendisini gösterir: ad, başlangıç sahnesi, yerçekimi (Platform · Ay ·
  Yok hazır değerleri), müzik ve kamera uyarısı. Ayrı "Sahne Ayarları" penceresi
  kalktı.
- `Ctrl/⌘+O` başlıktaki sahne listesini açar (README'de vardı, kodda yoktu).

## 🧾 Inspector

- **Renk alanı:** Dört sayı kutusu yerine alanı kaplayan bir renk çubuğu ve
  onaltılık değer. Tıklayınca renk seçici açılır, saydamlık damalı zeminde görünür.
- **Aynala:** Onay kutuları yerine iki aç/kapa düğmesi (Yatay · Dikey).
- Inspector sütunu daha geniş (yerleşim sürümü 3: eski kayıtlı düzen bir kez
  yenisiyle değişir).

## 🧹 Kaldırılanlar / sadeleşenler

- Ayrı menü çubuğu, "Araçlar" menüsü, "Yol ile aç" ve Sahne Ayarları penceresi
  kalktı. Tiled içe aktarma **Dosya** menüsüne taşındı; **Çık** eklendi.
- Komut paletindeki stres testi komutları kalktı. Stres testi Profiler panelinde.
- Durum çubuğu rozeti "EDIT" yerine "DÜZENLEME".

## 🛠️ Düzeltmeler

- Oynarken editör kapanırsa (ya da otomasyon çıkışında) gizli `.editor_play/`
  klasörü proje kökünde kalıyordu. Artık kapanışta da siliniyor.
- Proje dosyası listesinin önbelleği ImGui saatine bağlıydı. Arayüzsüz
  kullanımda çöküyordu, proje değişince de birkaç saniye eski listeyi
  gösteriyordu.

## 🪟 Windows: çift tıklamayla aç, tek zip ile paylaş

- **`MyEngine.bat`:** macOS'taki `MyEngine.command`'ın karşılığı. Visual Studio
  C++ araçlarını bulur (yoksa `winget` ile Build Tools kurmayı önerir),
  bağımlılıkları sürümü sabit vcpkg ile kurar, editörü derleyip bağımsız başlatır
  ve günlüğü `build\windows\MyEngine.log`'a yazar.
- **`Paketle-Windows.bat`:** Release derler ve `dist\MyEngine2D-Windows-x64.zip`
  üretir: exe, bütün DLL'ler, Visual C++ çalışma zamanı, proje içeriği ve
  `BENIOKU.txt`. Açan kişinin hiçbir şey kurması gerekmez.
- **`vcpkg.json`:** SDL2, GLEW, GLM, Box2D. vcpkg `2026.07.29` etiketine
  sabitlendi; sürümler macOS'takilerle aynı (Box2D 3.1.1, GLEW 2.3.1, GLM 1.0.3).
- **CMake:** Araç zinciri verilmezse vcpkg'yi kendisi bulur. Windows için
  kurulum kuralları (`cmake --install` taşınabilir klasör üretir) eklendi.
  Visual Studio'da F5 editörü proje kökünde açar. Release'te konsol penceresi
  açılmaz.
- **Düzeltme (MSVC):** Kaynaklar `/utf-8` olmadan sistem kod sayfasıyla
  okunuyordu; Türkçe arayüz metinleri (Ş, Ğ, İ...) Windows derlemesinde
  bozuluyordu.
- **GitHub Actions (`.github/workflows/windows.yml`):** Her gönderimde Windows'ta
  derler, testleri çalıştırır ve paketi indirilebilir yapar. Mac'ten Windows
  paketi almanın yolu budur.
- Proje paneli ve dışa aktarma, geliştirme dosyalarını (`vcpkg.json`,
  `CMakePresets.json`, `dist\`, `.exe`) göstermez ve oyuna kopyalamaz.

## 🔬 Görsel doğrulama kancaları

Ekran görüntüsü otomasyonu için (`MYENGINE_EDITOR_NO_PERSIST=1` ile):
`MYENGINE_EDITOR_THEME` (grafit, midnight, ocean, forest, neon, light, sunset),
`MYENGINE_EDITOR_SELECT` (nesne adı), `MYENGINE_EDITOR_SCENE` (sahne dosyası) ve
`MYENGINE_EDITOR_FOCUS` için yeni değerler: newscene, play, settings,
menu-file, menu-edit, menu-view, menu-help.

## ✅ Testler

- `scene_correctness` 50 → 58 kontrol. Her sahne şablonu kaydedilip aynı
  nesnelerle geri yükleniyor ve birincil kamerası var. Nesne şablonları
  istenen noktada ve doğru bileşenlerle oluşuyor. Toplam 235 kontrol.

---

# v3.9 — RENDER PERFORMANSI VE SADE EDİTÖR

## ⚡ Render performansı

Batch'leme ve culling zaten vardı; kalan maliyet sprite başına CPU işinde,
batch başına sürücü çağrılarında ve vertex bant genişliğindeydi. Üçü de
ölçülerek azaltıldı. Görsel sonuç ve üç backend arasındaki bayt eşitliği korundu.

- **Quad başına tek instance:** 4 × 40 B vertex yerine 64 B'lık `QuadInstance`
  (merkez, 2×2 eksen matrisi, UV dikdörtgeni, dört RGBA8 köşe rengi). Köşeleri
  vertex shader üretir. Yazılan veri %60 azaldı; tek yol ve tek pipeline
  gradient, çizgi, aynalama ve X/Y eğimini de kapsıyor.
- **Matrissiz 2D yol:** Dönüşsüz sprite matris kurmaz, dönüşlü sprite tek
  sin/cos ile çizilir (`Renderer/QuadMath.h`). Eskiden yalnız ölçekli bir
  sprite bile tam mat4 zincirinden geçiyordu. Debug çizgileri de bu yolu kullanır.
- **Çizim döngüsü:** Katman kovaları bileşen işaretçisi tutar (sprite başına
  iki sparse-set araması kalktı). Tilemap'ler karede bir kez kovalanır, görüş
  kutusu bir kez hesaplanır, doku yuvası önbelleklenir.
- **OpenGL:** Halka vertex buffer'ı (400 KB'lık tamponu her batch'te yeniden
  ayırmak yerine), doku/program/VAO/uniform durum önbelleği.
- **Metal:** Kare başına büyüyebilen instance arenası (batch başına ayrı buffer
  yerine), toplu doku bağlama, PSO takibi.
- **Vulkan:** Aynı doku kümesi için ortak descriptor set, instance arenası,
  yalnız değişen durumun bağlanması.
- **Düzeltme (Vulkan):** Karede 512'den fazla batch olunca fazlası sessizce
  çizilmiyordu (24 dokulu 10.000 sprite'lık sahnenin ~%11'i eksikti). Descriptor
  havuzları artık gerektikçe büyüyor.
- **Ölçüm (Apple M4, Release, orijinal renderer'a karşı, 3 tur medyanı):**

  | Senaryo | OpenGL kare süresi | Sahne CPU (GL / Metal / Vulkan) |
  |---|---|---|
  | 10.000 sprite | 0,42 → 0,32 ms | −44% / −21% / −32% |
  | 10.000 ölçekli | 0,50 → 0,28 ms | −70% / −54% / −55% |
  | 10.000 dönen | 0,55 → 0,27 ms | −70% / −57% / −43% |
  | 24 dokulu 10.000 | 8,47 → 2,85 ms | −72% / −33% / −49% |
  | 200×200 tilemap | 0,71 → 0,41 ms | −49% / −28% / −19% |
  | 10.000 parçacık | 0,34 → 0,26 ms | −58% / −43% / −42% |
  | collider çizgileri | 0,71 → 0,37 ms | −57% / −40% / −37% |

  Metal ve Vulkan'da (VSync kapalı, pencereli) kare süresi büyük ölçüde
  drawable/present beklemesiyle sınırlıdır; kazanç CPU sütunundadır.
- **Görsel eşdeğerlik:** Renkler RGBA8'e paketlendiği için pikseller en fazla
  1/255 değişebilir; `rhi_parity` üç backend'de bayt bayt aynı kalır.
- **`SceneRenderer`:** Sahne çizimi `Application`'dan ayrı bir birime taşındı;
  `Application::renderSceneTo` ince bir sarmalayıcıdır.
- **`MyEngineRenderBench`:** Aynı yolu 8 deterministik senaryoyla üç backend'de
  ölçer, son kareleri PNG yazar ve `compare` ile piksel farkını raporlar.
- **Profiler:** Sahne CPU süresi grafiği ve batch'in neden bölündüğü
  (quad kapasitesi / 16 doku yuvası).

## 🧭 Sade editör

- **Yeni yerleşim:** Solda Hiyerarşi, ortada Sahne · Oyun · Kod, altta
  Proje · Konsol, sağda Inspector. Eski kayıtlı düzen bir kez yenisiyle
  değiştirilir (`layoutVersion`).
- **Sol etkinlik çubuğu:** Sahne, Oyun, Kod, Dosyalar, Konsol, Performans ve
  Tile Paleti tek tıkla öne gelir; görünür olan panel aksan şeridiyle
  işaretlenir. En altta Ayarlar (tema, yerleşim, kısayollar).
- **Açılır listeli düğmeler:** Oynat ▾ (oyun kuralları, müzik, yerçekimi),
  Kaydet ▾ (prefab, dışa aktarma), Mıknatıs ▾ (kenetleme adımları). Sahne
  görünümünün sağ üstünde yakınlaştırma ve **Görünüm ▾** (ızgara, collider,
  kamera çerçevesi, yakınlaştırma ön ayarları).
- **Daha az kalabalık:** Ana paneller kapatılamaz (kaybolan Hiyerarşi derdi
  bitti). Sekme çubuklarında menü üçgeni ve fazladan çarpı yok, çarpı yalnız
  aktif ya da üzerine gelinen sekmede. Araç çubuğundaki Proje, ayrı Durdur ve
  FPS düğmeleri kalktı; menüler 7'den 5'e indi ("Pencere" ve "Oyun" dağıtıldı).
  Durum çubuğunda FPS'e tıklamak Profiler'ı açar.
- **Proje paneli:** Gezinme, konum, arama ve eylemler tek satırda.
- **Düzeltme:** Retro kod fontlarında (ör. PxPlus IBM VGA) olmayan ş, ı, ğ, İ,
  "—" glifleri konsolda "?" görünüyordu. Arayüz fontu artık yedek olarak
  birleştiriliyor.
- **Düzeltme:** `MYENGINE_EDITOR_NO_PERSIST` açıkken ImGui çalışma dizinindeki
  `imgui.ini`'yi okuyup yazıyordu; artık hiçbir yerleşim dosyasına dokunulmuyor.

## 🎮 Motor oyundan bağımsız: her oyunu taşıyabilir

Coin/platform demosunun kuralları, HUD'u, sahneleri ve müziği motora, editöre ve
oyun çalıştırıcısına gömülüydü; dışa aktarılan her oyun aslında o demoydu. Artık
motor hiçbir oyunu tanımıyor: bir oyun = sahne dosyaları + `Scripts/` + `project.json`.

- **Genel oyun çalıştırıcısı (`GameRuntime`):** Projenin başlangıç sahnesini
  (`project.json` → `"startScene"`, yoksa projedeki ilk sahne) ya da dışa
  aktarılan paketin `game_boot.json` sahnesini açar. Menü atlama gibi oyuna özgü
  seçenekler kalktı.
- **Sahne geçişleri (oyunda ve editörün Oynat modunda aynı):** `loadScene`,
  `pushScene` / `popScene` (üst üste sahneler: duraklatma, envanter),
  `reloadScene`; isteğe bağlı kararma efekti. Açılamayan bir sahne dosyası
  mevcut sahneyi bozmaz; Durdur süren geçişleri iptal eder.
- **`GameData`:** Sahneler arası anahtar-değer deposu (skor, can, bölüm).
  Editörde her Oynat'ta sıfırlanır.
- **Sahne ayarları:** Yerçekimi ve müzik editörün değil sahnenin ayarıdır ve
  sahne dosyasına yazılır (`"settings"`); eski sahneler varsayılanlarla açılır.
- **Ekrana sabit metin (HUD):** Metin bileşeninde "Ekrana sabit" + ekran köşesi.
- **Script yardımcıları:** `overlaps(...)` ile basit tetik alanları ve sahne
  geçişi kısayolları.
- **Örnek oyun script'lere taşındı:** `Menu.json` → `level1.json` →
  `GameOver.json`, üstüne `Pause.json`; kurallar `CoinScript`, `DeathZoneScript`,
  `LevelScript`, `HudScript`, `MenuScript`, `GameOverScript`, `PauseScript`,
  `BoxScript`'te. Eski `Game/`, `Scenes/`, `JsonLevelScene` ve `EditorPlayScene`
  kaldırıldı.
- **Editörde ESC oyuna ait:** Oynat modundan ESC ile çıkılmıyordu; artık oyunun
  duraklatma menüsü çalışır, çıkış `F5` / Durdur ile.

## 🗂️ Editörde sahne yönetimi

- Araç çubuğunda **sahne adı ▾**: projedeki tüm sahneler, yeni sahne (kamerasıyla
  birlikte), farklı kaydet, başlangıç sahnesi yap, sahne ayarları.
- Kaydedilmemiş değişiklik varken sahne değiştirmek "Kaydet ve geç / Kaydetmeden
  geç / İptal" diye sorar (eskiden yalnız durum çubuğunda uyarı çıkıyordu).
- Dosya menüsündeki "yol ile aç" artık açık sahnenin kayıt yolunu değiştirmiyor.

## 🖥️ Konsol

- Konsol, kod editöründe seçilen fonttan bağımsız, okunaklı bir eşit genişlikli
  fontla (JetBrains Mono, 14 pt) çizilir; zaman damgası soluk, mesaj öne çıkar.

## ✅ Testler

- `scene_correctness` 22 → 50 kontrol (sahne ayarları, HUD metni, GameData,
  sahne geçişleri, proje ayarları).
- Yeni `demo_game` hedefi: örnek oyun gerçek script'leriyle pencere açmadan
  baştan sona oynanır (20 kontrol). Toplam 227 kontrol.

---

# v3.8 — SCRIPT AKIŞI, macOS BAŞLATICI VE KOD FONTU

Bu sürümün tek amacı motoru kullanan kişinin arka planla uğraşmasını
bitirmekti: script eklemek için kayıt listesine dokunmak, motoru açmak için
terminal komutu ezberlemek ve kodu oransal bir arayüz fontuyla okumak
gerekmiyor.

## Script yazma — kayıt işi kalktı

- **Otomatik kayıt:** `Scripts/` klasöründeki her `.cpp` derlemeye kendiliğinden
  girer ve dosyanın sonundaki `MYENGINE_REGISTER_SCRIPT(Sinif, "Ad")` satırı
  scripti motora tanıtır. `main.cpp`'deki elle `registerScript` çağrıları
  kaldırıldı; yeni script eklemek için motor kaynağına dokunmak gerekmiyor.
- Örnek scriptler (`Player`, `Coin`, `FollowCamera`, `MenuLogo`) `.h`'ten
  `.cpp`'ye taşındı ve kendi kayıtlarını yapıyor.
- **Şablon:** proje panelinde **Yeni ▸ Oyun scripti...** dosyayı `Scripts/`
  altında `onCreate`/`onUpdate`/`onDestroy` iskeleti ve hazır kayıt satırıyla
  oluşturur. Ad Türkçe harf içerse bile geçerli bir sınıf adı üretilir; iletişim
  kutusu dosyanın nereye gideceğini ve listede hangi adla görüneceğini önceden
  gösterir.
- `ScriptRegistry` fabrika haritası fonksiyon içi static'e alındı (statik
  başlatma sırası güvenliği) ve `getNames()` artık alfabetik sıralı döner.
- **Düzeltme:** `bindTo`, fabrika iterator'ünü `destroyInstance`'tan önce
  alıyordu; `onDestroy` içinden yeni bir script kaydedilirse harita rehash olup
  iterator geçersizleşebiliyordu. Arama artık sonlandırmadan sonra yapılır.

## macOS başlatıcı

- `MyEngine.command` Finder'dan çift tıklanır: projeyi yapılandırır, derler ve
  editörü açar.
- Motor artık Terminal'den **bağımsız** başlar (`nohup` + `disown`); açılış
  penceresini kapatmak editörü kapatmaz. Günlükler
  `build/<ön ayar>/MyEngine.log` dosyasına yazılır.
- Motor açılır açılmaz kapanırsa betik günlüğün son satırlarını gösterip bekler.
- Günlük çıktısı satır tamponlu hale getirildi; dosyaya yazarken de
  `tail -f` ile canlı izlenebilir.

## Kod editörü ve proje paneli

- Kod artık **eşit genişlikli** bir yüzle çizilir (`Assets/fonts/Mono.ttf`,
  yoksa macOS'ta Menlo / Windows'ta Consolas / Linux'ta DejaVu Sans Mono).
  Anahtar sözcükler ve önişlemci satırları **kalın** gösterilir. Renkli katman
  ilerlemeyi her zaman normal yüzden ölçer; imleç ve seçim metinden kaymaz.
- **Düzeltme:** eksik bir font dosyasında ImGui `nullptr` döndürmeyip assert
  attığı için yedek font listesi çalışmıyordu; adaylar artık önce diskte
  aranıyor.
- Proje panelinde C++ dosyaları `script` / `başlık` etiketi ve kendi `< >`
  ikonuyla görünür; shader dosyaları `shader` etiketi alır. Bu motorda
  karşılığı olmayan `.lua` etiketi kaldırıldı.
- Derleme araçları (`compile_shaders.sh`, `rhi_parity.sh`) `Scripts/`
  klasöründen `tools/` klasörüne alındı — `Scripts/` yalnız oyun kodu içerir.
  `tools/` ve `MyEngine.command` içerik panelinde gizlenir.

## Arayüz metinleri ve okunabilirlik

- **Kalın harfler artık bulanık değil:** kod fontu `PixelSnapH` ile yüklenir,
  her glifin ilerlemesi tam piksele oturur ve metnin başlangıcı tam piksele
  yuvarlanır. Alt-piksel konumlandırma kapandığı için oversampling de 1'e
  çekildi. Kalın gövdeler bu kaymayı en çok belli eden yerdi.
- **Konsol zaman damgası** `[%7.2f]` biçimindeydi; ilk saniyelerde parantezin
  içi boşlukla doluyordu. Yerine sabit genişlikli `[dk:sn.salise]` geldi ve
  günlük listesi eşit genişlikli yüzle çizilerek sütunlar hizalandı.
- **"Yapıştır / Snap"** düğmesi yeniden adlandırıldı: *yapıştırmak* panoyla
  ilgili bir eylemdir, buradaki iş ızgaraya kenetlemedir. Düğme, menü öğesi,
  ayar alanları ve kısayol listesi **"Izgaraya kenetle"** terimiyle birleştirildi.
## Kod editörü görünümü

- **Renk şemaları:** One Dark, Dracula, Monokai, Solarized Dark, Nord, Gruvbox
  Dark, GitHub Light ve Solarized Light. Sözdizimi renkleri artık kaynakta
  sabit değil, `Editor/CodeTheme.h` içinde veri; metin alanının zemini, seçim
  rengi, imleç ve satır numarası oluğu da şemadan gelir. Seçim listesinde her
  adın yanında o şemanın kendi renklerinden bir örnek görünür.
- **Font seçimi:** Kod Editörü ▸ **Görünüm** menüsünden font ve punto seçilir.
  Katalog diskten taranır; yalnız gerçekten VAR olan fontlar listelenir.
  `Assets/fonts/` klasörüne atılan her `.ttf`/`.otf` listeye kendiliğinden
  girer (`X-Regular` / `X-Bold` çifti eşlenir).
- **Gömülü fontlar:** JetBrains Mono, Fira Code, Source Code Pro ve Cascadia
  Code normal + kalın yüzleriyle `Assets/fonts/` altına eklendi (SIL OFL 1.1
  lisans dosyalarıyla, Inter'de olduğu gibi).
- Şema, font ve punto kullanıcı ayarlarında saklanır. Punto kaydırıcısı
  sürüklenirken her karede dosya yazılmaz; kayıt etkileşim bitince yapılır.
  Font değişimi atlasa yeni bir yüz eklediği için kare ortasında değil, bir
  sonraki karenin başında uygulanır.

## Retro görünüm

- **Üç monokrom şema:** CRT Yeşil Fosfor (#33FF33), CRT Kehribar (#FFB000) ve
  Monokrom. Tek hüzme rengi, üç parlaklık kademesi — dönemin monitörlerinin
  yapabildiği tek ayrım buydu; kalın yüz desteği bunu okunur kılıyor. İmleç de
  şemanın hüzme rengini alır, beyaz imleç tek renkli görüntüyü bozmaz.
- **Üç retro font:** VT323 (DEC terminal), PxPlus IBM VGA 8×16 (MS-DOS metin
  modu) ve Fixedsys Excelsior. Ayrıca IBM Plex Mono eklendi. Retro fontların
  kalın yüzü yoktur; katalog bunu listede belirtir.

## İkonlar

Araç çubuğu ikonları ortak bir çizim sistemine taşındı. Eskiden her ikon kendi
ölçü ve kalınlığıyla çiziliyordu, yan yana dizilince eğri büğrü duruyorlardı:

- **Ortak ızgara:** koordinatlar ±10 birimlik kutuda (24×24 tasarım ızgarası).
  Önceden biri `s*0.62`, öbürü `s*1.05` ile çiziliyor, optik boyutlar tutmuyordu.
- **Tek kalınlık:** hepsi `th`. Önceden `th*0.8` ile `th*2.6` arası değişiyordu.
- **Yuvarlak uç ve köşe:** her düğüme `th/2` yarıçaplı dolu daire konur.
  ImDrawList'in gönye birleşimi keskin açılarda sivri çıkıntı yapıyor, düz
  uçlar köşelerde boşluk bırakıyordu.
- **Daireler otomatik segment sayısıyla** çizilir; elle verilen 14/16/20 köşeli
  daireler yakından çokgen gibi görünüyordu.
- **Düzeltme:** imleç (Cursor) ikonu içbükey bir çokgeni `AddConvexPolyFilled`
  ile dolduruyordu — bu fonksiyon içbükey girdide bozuk üçgenler üretir.
  `AddConcavePolyFilled`'e geçildi.
- **Ok uçları dolu üçgen yerine gövdeyle aynı kalınlıkta çizgi** oldu. Dolu
  üçgen, çizgi kalınlığının yanında cılız kalıyor ve Move/Rotate/Refresh/
  Undo/Redo ikonlarında ok yönü hiç okunmuyordu. Kol uzunluğu da kritik çıktı:
  çizgi kalınlığı bu ızgarada ~2.2 birime denk geliyor, kollar 4-5 birimken ok
  ucu tıknaz bir kütleye dönüşüyordu. 6.5-8 birim (çizgiyle ~3:1) oranı ok
  ucunu gerçekten ok gibi gösteriyor.
- **Yay ucundaki oklar** (Rotate, Refresh) yayın tam bittiği noktaya
  konuyordu; kolların yarısı yayın altında kalıp tanınmaz bir çıkıntı
  oluşturuyordu. Uç artık teğet yönünde biraz ileri taşınıyor ve yayın o
  ucuna yuvarlak kapak konmuyor.
- **İçe/dışa aktarma ikonları** birbirinin aynası değildi: dışa aktarmada ok
  gövdesi tepsinin İÇİNE sarkıyor, tepsiler farklı yükseklikteydi. İkisi de
  Lucide oranlarına göre yeniden çizildi.
- **Taşı** ikonunda gövdeler kısa, ok uçları büyüktü; dört ok birbirine değip
  kapalı bir baklava şekli oluşturuyordu. Gövdeler artık uçlara kadar gider.
- **Geri Al ve Yinele birbirinden ayırt edilemiyordu** — ikisi de yalnız bir
  yaydı. Artık düz gövde + yarım tur dönüş + ok ucu ile çizilir ve birbirinin
  aynası olur.
- **Ölçek** ikonu çift yönlü köşegen ok oldu (evrensel "yeniden boyutlandır").
- Grid, Folder, File, Home, Trash, Save, Camera gibi ikonlar Lucide/Feather
  çizgisine yakın, daha okunur geometrilerle yeniden çizildi.
- **Devre dışı düğmelerin ikonları lekeli görünüyordu.** Yeni ikonlar yuvarlak
  uç ve köşe için çizgi + düğüm dairelerinin üst üste binmesiyle oluşuyor;
  devre dışı durumda renk alfa 0.45 ile veriliyordu ve her örtüşme iki kez
  harmanlanıp koyu topaklar bırakıyordu (en çok Geri düğmesinde, proje
  kökündeyken). Soluk görünüm artık alfayla değil, rengi panel zeminine
  harmanlayarak elde ediliyor; ikon tam opak ve tekdüze çiziliyor.
  `DrawIcon` başlığına da bu koşul yazıldı.
- Doğrulama için `tools/icons_preview.cpp` eklendi: ikonları pencere açmadan
  PNG'ye basar, böylece geometri gözle denetlenebilir.

## Düzeltmeler

- **Kalın harfler Retina'da bulanıktı.** Asıl neden PixelSnapH değil, ImGui'nin
  rasterizasyon yoğunluğunu YALNIZ push edilmiş font için güncellemesiydi
  (`imgui.cpp`: `g.Font->CurrentRasterizerDensity = g.FontRasterizerDensity`).
  Kalın yüz hiç push edilmiyor, doğrudan `AddText`'e veriliyordu; bu yüzden
  1.0 yoğunlukta pişip 2× büyütülüyordu. Yoğunluk artık her karede geçerli
  değere eşitleniyor — pencere farklı ölçekli bir ekrana taşınsa bile doğru.
- **Panel sekmelerinde kapatma çarpısı yoktu.** Proje, Hiyerarşi, Inspector,
  Viewport ve Kod Editörü pencereleri `ImGui::Begin` çağrısına bir `p_open`
  işaretçisi vermiyordu; Konsol/Profiler/Tile Paleti veriyordu. Artık **her**
  panelin sekmesinde çarpı var. Kapatılan panel **Pencere** menüsünden geri
  getirilir; görünürlükler kullanıcı ayarlarında saklanır.
- **Paneller gerektiğinde kendiliğinden geri gelir.** Bir nesne seçmek
  Inspector'ı, bir dosya açmak Kod Editörü'nü, Ctrl+P Proje panelini, Play
  Viewport'u açar. Odaklanma istekleri panelin görünürlük bayrağını çizimden
  ÖNCE açar — aksi halde `SetWindowFocus` o kare hiç çizilmemiş bir pencereye
  gider ve sessizce hiçbir şey yapmazdı.
- **Kod Editörü panelinin sekmesinde kapatma çarpısı yoktu.** Pencere
  `ImGui::Begin("Kod Editörü")` ile açılıyordu; Konsol, Profiler ve Tile
  Paleti'nin aksine bir `p_open` işaretçisi verilmiyordu, bu yüzden dock
  sekmesinde çarpı hiç çizilmiyordu. Panel artık diğerleriyle aynı davranır:
  çarpıyla kapanır, **Görünüm ▸ Ana paneller ▸ Kod Editörü** ile geri gelir.
- **Belge sekmelerinde kapatma çarpısı gizleniyordu.** ImGui'de
  "kaydedilmemiş belge" noktası çarpıyla aynı yeri kullanır ve ona önceliklidir;
  kirli sekmelerde çarpı ancak hover'da beliriyordu. İşaret başlığın içine
  (`dosya.cpp •`) alındı, çarpı her sekmede kalıcı görünür yapıldı
  (`TabCloseButtonMinWidthSelected/Unselected = -1`).
- Konsol günlüğü kod fontunu hizalama için kullanır ama puntosunu miras almaz;
  kod editörü 26 puntoya çıkarıldığında günlük okunaklı boyutta kalır.

- **Türkçe karakterler:** motorda ve editörde kullanıcıya görünen 114 metin
  ASCII'ye düşürülmüş halde yazılmıştı (`Oto-kaydir`, `Pencere acildi`,
  `Uyari`, `Baslangic sahnesi bos`, dışa aktarılan oyunun `BENIOKU.txt`
  dosyası dahil). Tümü düzeltildi. Komut paletinin arama anahtarları, kasıtlı
  olarak ASCII bırakıldı: kullanıcı Türkçe karakter yazmadan da arayabilsin.

---

# v3.5 — EDİTÖR ARAYÜZ YENİLEMESİ + OYUN DIŞA AKTARMA

Kullanıcı geri bildirimiyle editör baştan ele alındı: metin butonların yerini
**vektör-ikonlu profesyonel araç çubuğu** aldı, temalar gerçekten hissedilir
hale getirildi ve motora endüstri standardı iki yetenek eklendi: **tek tıkla
.exe dışa aktarma** ve **Oyun Önizleme** paneli.

## 🎨 Editör Arayüzü — baştan

- **Araç çubuğu (vektör ikonlu):** Play/Pause/Step/Stop, gizmo modları
  (imleç/taşı/döndür/ölçek), snap mıknatısı, ızgara/collider/kamera-çerçevesi
  toggle'ları, geri al/yinele, kaydet (kirli-nokta göstergeli), dışa aktar.
  20 ikonun TAMAMI `ImDrawList` primitifleriyle anlık çizilir
  (`Editor/EditorWidgets`): ikon fontu/atlası yok, her DPI'da keskin, tema
  aksan rengini otomatik alır. Oynatma grubu gerçekten ortalanır; aktif
  durumlar renk kodludur (Play=yeşil, Pause=amber, Stop=kırmızı).
- **Durum çubuğu (alt şerit):** solda mod rozeti (EDIT / OYNANIYOR /
  DURAKLATILDI) + durum mesajı; sağda canlı metrikler: FPS, çizim/quad,
  culled, entity, zoom. Editörün "nabzı" artık hep görünür.
- **Tema sistemi güçlendirildi:** yeni nötr **Grafit (turkuaz)** teması
  eklendi (6 tema). Tema değişimi artık ANINDA hissedilir: odaklı panel
  başlığı, hiyerarşi/menü seçimi, aktif sekmenin üst çizgisi ve tüm araç
  çubuğu ikon vurguları AKSAN rengine bağlandı — sadece arka plan tonu değil.
- **Viewport rozeti:** oynatma sırasında sol-üstte OYNANIYOR/DURAKLATILDI
  kapsülü — hangi modda olduğun asla belirsiz değil.
- Play/Stop **menü çubuğundan kaldırıldı** ("`> Play`" metin butonları tarih
  oldu); menüde artık yalnız menü var. Yardım > **Hakkında/Kısayollar**
  penceresi eklendi.

## ⏸️ Duraklat + Kare-Kare Çalıştırma (F6 / F7)

- **Pause (F6):** simülasyon donar, çizim sürer — Box2D dünyasını "dondurup"
  inceleyebilirsin. Motor tarafında tek bayrak: `Application::m_scenePaused`
  aktif sahnenin `onUpdate`'ini keser.
- **Step (F7):** duraklatılmışken sahneyi SABİT 1/60 sn ilerletir —
  "şu çarpışma tam hangi karede oluyor?" sorusunun deterministik cevabı.

## 📦 OYUN DIŞA AKTARMA (.exe) — `Dosya > Oyunu Dışa Aktar`

Godot/GameMaker'ın kullandığı **runtime-kopyalama** yaklaşımı: yeni exe
derlenmez, çünkü çalışan motor exe'sinin kendisi zaten oyunun runtime'ıdır.

- Diyalog: hedef klasör, exe adı, pencere başlığı, başlangıç sahnesi,
  çözünürlük, **tam ekran**, **menüyü atla (direkt oyna)**.
- `GameExporter` şunları üretir: `<Oyun>.exe` (çalışan exe'nin kopyası,
  Linux'ta +x izni) · yanındaki `.dll`'ler (SDL2, glew) · TÜM oyun varlıkları
  klasör yapısı korunarak (json/tmj/png/wav/ttf... — build/, vendor/, docs/
  gibi geliştirme klasörleri atlanır, kendi çıktısına özyinelemez) ·
  `game_boot.json` · oynayana `BENIOKU.txt`.
- **`game_boot.json` = kimlik dosyası:** exe açılışta yanında bu dosyayı
  görürse EDİTÖRÜ DEĞİL OYUNU başlatır (başlık/çözünürlük/tam ekran/sahne
  oradan gelir). Klasörü zip'le, paylaş; oynayan çift tıklar — editör asla
  açılmaz.
- Motor desteği: `AppConfig.fullscreen` + `SDL_WINDOW_FULLSCREEN_DESKTOP`,
  `registerContent(levelPath)` parametreli sahne kaydı, `GameApp` boot ayarlı
  başlatma (menülü/menüsüz).
- **15 dosya-sistemi testi** (`tests/test_exporter.cpp`): yapı, izinler,
  atlama kuralları, boot içeriği, üzerine-yazma — tamamı geçiyor.

## 🎮 Oyun Önizleme Paneli (Unity 'Game view')

- Düzenlerken **primary kameranın canlı görüntüsü** ayrı panelde: editör
  kamerası nerede olursa olsun, oyuncunun TAM OLARAK ne göreceğini yan
  sekmede izlersin. Panel boyutu = oyuncunun çözünürlüğü (köşede etiketli).
- İkinci framebuffer'a `renderSceneTo(..., nullptr)` ile çizilir — mevcut
  render yoluna sıfır özel durum eklendi.

## 📁 v3.5 yeni dosyaları
- `Editor/EditorWidgets.h / .cpp` — vektör ikon kütüphanesi + ToolButton/Badge
- `Editor/GameExporter.h / .cpp` — dışa aktarma motoru
- `tests/test_exporter.cpp` — 15 exporter testi

---


Bu sürüm, v2'deki editör iskeletini **tam teşekküllü bir oyun editörüne** dönüştürür:
tilemap sistemi + Tiled içe aktarma, parçacık sistemi, sınırsıza yakın undo/redo,
transform gizmo'su, sürükle-bırak iş akışı, prefab desteği, konsol ve profiler
panelleri, frustum culling. Panel sayısı 4 → **7**, headless test sayısı 0 → **45**.

---

## 🆕 YENİ: Tilemap Sistemi + Tiled İçe Aktarma

Plandaki "Tiled ile harita düzenleme, motorun bu haritaları import etmesi" maddesinin
tam karşılığı — üstüne motor İÇİNDE boyama da eklendi:

- **`TilemapComponent`** — ızgara tabanlı harita: tileset dokusu, sütun/satır sayısı,
  hücre boyutu, `width×height` gid dizisi (satır 0 = üst), katman, tint, collider bayrağı.
  `transform.position` haritanın SOL-ÜST köşesidir (Tiled ile aynı köken).
- **`TilemapRenderer`** — kameranın gördüğü hücre aralığını hesaplar ve **yalnız
  görünür hücreleri** batch'e yazar. 200×200'lük haritada (40.000 hücre) ekranda
  ~600 hücre varsa 600 quad çizilir; kalan 39.400 hücre CPU/GPU'ya hiç dokunmaz.
- **Greedy collider üretimi** — Play başlarken dolu hücreler önce satırda, sonra
  dikeyde birleştirilerek EN AZ SAYIDA dikdörtgene indirgenir; her dikdörtgen tek
  statik Box2D gövdesi olur. Örnek haritada 68 dolu hücre → **14 collider** (~5×
  azalma). Hem fizik hızlanır hem hücre dikişlerine takılma (ghost collision) biter.
- **`TiledImporter`** — Tiled Map Editor'ün `.tmj` (JSON) dosyalarını okur:
  - CSV kodlu tile katmanları; gömülü tileset **veya** harici `.tsj`.
  - Her görünür katman ayrı Tilemap entity'si olur (sıra korunur, opaklık → tint.a).
  - Tiled flip bayrakları (üst 3 bit) temizlenir; `firstgid` → yerel gid çevrimi.
  - Katman özel özelliği **`colliders` (bool)**: `false` ise o katman için collider
    üretilmez → çalı/bayrak gibi dekor katmanları oyuncuyu engellemez.
  - base64 veri ve `.tsx` (XML) tileset **anlaşılır Türkçe hata mesajıyla** reddedilir
    ("Tiled'da Tile Layer Format: CSV seçin" gibi).
- **Tile Paleti paneli** — tileset'i kare kare gösterir; kareye tıkla → viewport'ta
  **sol tıkla boya**, Shift/silgi ile sil, fırça 1-4 hücre. Harita boyutu içerik
  korunarak yeniden boyutlandırılır. Her fırça darbesi TEK undo adımıdır.
- **Örnekler:** `ornekler/tileset_ornek.png` (8 kare: çim, toprak, taş, tuğla, altın,
  çalı, diken, bayrak) + `ornekler/ornek_harita.tmj` (26×12, 2 katmanlı mini
  platformer — Araçlar menüsünden tek tıkla içe aktarılır).

## 🆕 YENİ: Parçacık Sistemi

- **`ParticleEmitterComponent`** — havuzlanmış CPU parçacıkları: yayma hızı, ömür
  aralığı, hız aralığı, yerçekimi, boyut/renk geçişi (doğum → ölüm lineer), doku,
  katman, EDIT önizleme bayrağı, `autoDestroy` (tek seferlik FX'ler kendini siler).
- **`ParticleSystem`** — parçacık başına heap/sanal çağrı yok; ölüm swap-pop O(1);
  parçacıklar Renderer2D batch'ine yazılır → **10.000 parçacık 1-2 draw call**.
- **`spawnBurst()`** — tek satırlık patlama FX'i. Demo oyunda **coin toplanınca
  altın parçacık patlaması** artık bununla yapılıyor.
- Inspector'da tüm alanlar + **"Patlat (40 parçacık)"** test düğmesi + canlı sayaç.
- EDIT modunda sahnenin geri kalanı donuk kalırken parçacıklar **önizlenir**
  (Görünüm menüsünden kapatılabilir). Hiyerarşi > sağ tık > "Parçacık Yayıcı"
  hazır alev preset'iyle gelir.

## 🆕 YENİ: Undo / Redo (Ctrl+Z / Ctrl+Y)

- **`EditorHistory`** — her düzenlemeden sonra sahnenin JSON anlık görüntüsü alınır;
  64 adım, içerik karşılaştırmalı (aynı içerik ikinci kez kaydedilmez).
- Otomatik yakalama noktaları: Inspector alan düzenlemesi bittiğinde, gizmo
  sürüklemesi bırakıldığında, serbest taşıma bırakıldığında, tile fırça darbesi
  bittiğinde, hiyerarşide oluştur/sil/çoğalt, sürükle-bırak işlemleri, Tiled içe
  aktarma. **Kullanıcının tek bir "işlem" olarak algıladığı şey tek undo adımıdır.**
- Snapshot yaklaşımı bilinçli tercih: serializer zaten var → geri alma ~80 satır ve
  HER editör özelliğini otomatik kapsıyor (komut deseninin "her işleme ayrı undo
  kodu yaz" maliyeti yok). Sahneler küçük (10-100 KB) → 64 adım birkaç MB.
- Stres modunda (>5000 entity) otomatik kayıt askıya alınır — MB'larca JSON
  dump'ının takılma yaratması engellenir (durum çubuğunda bildirilir).

## 🆕 YENİI: Transform Gizmo'su (Q/W/E/R)

- **Taşı (W)** — kırmızı X oku, yeşil Y oku, turuncu merkez (serbest);
  **Döndür (E)** — halka + açı ibresi; **Ölçek (R)** — eksen uçlarında kareler
  (tek eksen) + merkez (uniform); **Q** — gizmo kapalı.
- Tutamaçlar `1/zoom` ile ölçeklenir → **ekranda hep aynı boyutta** görünürler.
- **Snap:** Düzen menüsünden aç/kapa + adım (px) ve açı (°) ayarı; **Ctrl basılı
  tutmak snap'i geçici tersine çevirir** (Unity/Blender alışkanlığı).
- Gizmo'ya tıklamak asla altındaki nesneyi seçmez (öncelik sıralı girdi yönetimi).

## 🆕 YENİ: Konsol + Profiler Panelleri

- **Konsol** — `Log` sistemine sink kancası eklendi; TÜM `LOG_INFO/WARN/ERROR`
  çağrıları (doku yükleme, sahne kaydetme, importer uyarıları...) editör içinde
  canlı görünür. Seviye filtreleri (sayaçlı), metin arama, otomatik kaydırma,
  2000 satır halka tamponu.
- **Profiler** — son 240 frame'in **frame süresi** ve **draw call** grafikleri
  (min/ort/maks). Anlık FPS yanıltır; takılmalar ancak grafikte görünür — "10.000
  sprite'ta çizgi düz" iddiasının kanıtı bu paneldir. Culled sayacı da burada.

## 🆕 YENİ: Sürükle-Bırak İş Akışı

Proje panelindeki **her dosya sürükle-bırak kaynağıdır**:

| Sürüklenen | Viewport'a bırakınca |
|---|---|
| `.png / .jpg` | **Gerçek boyutunda** sprite entity (yeni `AssetManager::getTextureSize`) |
| `.prefab.json` | Prefab örneği, bırakılan noktada |
| `.tmj` | Tiled haritası içe aktarılır |
| `.json` | Sahne açılır |
| `.wav / .mp3 / .ogg` | `playOnStart` açık AudioSource entity'si |

Ayrıca görseller Inspector'daki **doku yolu alanlarına** da bırakılabilir
(Sprite, Tilemap tileset'i, ParticleEmitter dokusu).

## 🆕 YENİ: Prefab Sistemi

- **Dosya > Seçiliyi Prefab Olarak Kaydet** → `<isim>.prefab.json` (tek entity,
  tüm bileşenleriyle).
- Proje panelinde `[prefab]` etiketi; **çift tık** veya **viewport'a sürükle** →
  sahneye yeni örnek. Bir kez kur, her sahnede yeniden kullan.

## 🆕 YENİ: Editör Yaşam Kalitesi

- **Ctrl+D** çoğalt (tüm bileşenler kopyalanır, isim "(kopya)", konum kaydırılır,
  kopyanın kamerası primary yapılmaz) · **Del** sil · **F** seçiliye odaklan.
- Hiyerarşide **arama kutusu** + sağ tık **Çoğalt** + yeni preset'ler
  (Parçacık Yayıcı, Tilemap 16×8).
- **Kirli sahne takibi:** kaydedilmemiş değişiklik varken pencere başlığında **●**;
  çıkışta sahne de "Kaydet ve Çık" listesine girer (v2'de yalnız kod dosyalarıydı).
- **Kamera çerçevesi** — primary oyun kamerasının Play'de göreceği alan viewport'ta
  ince beyaz çerçeveyle gösterilir (Görünüm menüsünden kapatılabilir).
- **Araçlar > Stres Testi** — tek tıkla 2.500 / 10.000 renkli sprite üretir;
  Profiler + Culled sayacıyla performans CANLI gösterilir; tek tıkla temizlenir.
- Tilemap seçiliyken turuncu çerçeve TÜM haritayı sarar; tilemap gövdesine
  tıklamak haritayı seçer (boyamaya hızlı geçiş).
- İstatistik paneline **Culled / Parçacık / Geçmiş derinliği** satırları eklendi.
- Yeni paneller dock yerleşimine sekmeli eklenir: Tile Paleti ↔ Inspector,
  Profiler ↔ İstatistik, Konsol ↔ Kod Editörü.

## ⚡ PERFORMANS: Frustum Culling

- `Application::renderSceneTo` artık kameranın dünya-AABB'sini hesaplar (ters VP
  ile NDC köşeleri) ve **görüş dışındaki sprite'lar batch'e hiç girmez**
  (konservatif yarıçap: en büyük yarı-kenar × √2, her rotasyonu kapsar).
- Tilemap zaten hücre aralığı bazlı cull ediyor; ikisinin toplamı
  `Application::s_lastCulled` sayacında (İstatistik + Profiler panelleri okur).
- Katman içi çizim sırası netleşti: **tilemap (zemin) → sprite'lar → parçacıklar**.

## 🔧 DÜZELTMELER ve İYİLEŞTİRMELER

- **Serializer artık BAYT-KARARLI:** `serialize(deserialize(s)) == s` garanti.
  Üç kök neden giderildi: (1) entt view'ları ters oluşturma sırasında dolaştığı
  için her kaydet→yükle→kaydet döngüsü entity dizisini TERS ÇEVİRİYORDU — artık
  handle'a göre deterministik sıralanıyor; (2) geçici entt handle'ı olan `id`
  alanı dosyadan kaldırıldı (geri okunmuyordu, diff gürültüsüydü); (3) sahne adı
  yüklemede geri yükleniyor (`Scene::setName` eklendi). Somut faydası: Ctrl+Z
  sonrası "hayalet değişiklik" kaydı kalmadı, kayıt dosyalarında diff gürültüsü yok.
- **Serializer yeniden yapılandırıldı:** `entityToJson`/`entityFromJson` tek çift
  fonksiyonda toplandı — kaydet/yükle/çoğalt/prefab/undo BEŞİ de aynı kodu
  paylaşır; yeni bileşen desteği tek yere eklenir. Yeni API:
  `serializeToString / deserializeFromString / duplicateEntity /
  saveEntityAsPrefab / instantiatePrefab`.
- **UV dikey ekseni (stbi flip) düzeltmesi:** motor dokuları
  `stbi_set_flip_vertically_on_load(true)` ile yükler → GL'de v=0 görselin
  ALTIDIR. Tilemap çizimi ve Tile Paleti bu konvansiyona göre yazıldı (tileset'in
  görsel üst satırı hem haritada hem palette doğru görünür). Not: çok satırlı
  `SpriteAnimation` sheet'lerinde satırlar aynı nedenle ALTTAN sayılır; mevcut
  demo tek satırlı sheet'ler kullandığından davranış değişmedi, konvansiyon
  README'de belgelendi.
- **`Log` sistemine sink kancası** — davranış birebir eski (stdout/stderr), artı
  editör konsolu dinleyebiliyor (`Log::setSink`).
- **`AssetManager::getTextureSize`** — GL'den doku boyutu sorgusu (sürükle-bırak
  sprite'ları gerçek boyutunda açılsın diye).
- Sahne dosyaları girintili (`dump(2)`), undo anlık görüntüleri kompakt (`dump()`).

## 📁 Yeni dosyalar

- `Systems/ParticleSystem.h / .cpp` — parçacık simülasyonu + burst FX
- `Renderer/TilemapRenderer.h / .cpp` — tilemap çizimi + greedy collider üretimi
- `Assets/TiledImporter.h / .cpp` — Tiled `.tmj` içe aktarıcı
- `Core/Log.cpp` — sink'li log deposu (Log.h yeniden yazıldı)
- `Editor/EditorHistory.h` — snapshot tabanlı undo/redo
- `Editor/Gizmo.h / .cpp` — taşı/döndür/ölçek tutamaçları
- `Editor/ConsolePanel.h / .cpp` — log konsolu
- `Editor/ProfilerPanel.h` — frame/draw-call grafikleri (header-only)
- `Editor/TilePalettePanel.h / .cpp` — tileset paleti + harita araçları
- `ornekler/tileset_ornek.png`, `ornekler/ornek_harita.tmj` — hazır örnekler
- `docs/MIMARI.md` — katman diyagramı + tasarım kararları
- Visual Studio proje dosyaları güncellendi (yeni "Systems" filtresiyle).

## ✅ Testler

`tests/test_v3.cpp` — GL bağlamı gerektirmeyen **45 mantık testi**, tamamı geçiyor:
serializer round-trip (bayt-eşitlik dahil), duplicate, EditorHistory
(undo/redo/dedupe/redo-temizleme), Tilemap resize, greedy meshing (12 hücre → 3
collider, 64×96 birleşik kutu doğrulaması), TiledImporter (flip bayrağı, opaklık,
gizli katman, `colliders` özelliği), ParticleSystem yaşam döngüsü
(yayma hızı, havuz sınırı, autoDestroy).

---

# v3.7 — Çok Backend'li Render (OpenGL · Metal · Vulkan)

Motor artık tek bir grafik API'sine bağlı değil. Çizim işi **RHI** (Render
Hardware Interface) adı verilen ince bir soyutlamanın arkasına alındı; oyun,
sahne, editör ve script kodunun tek satırı bile hangi API'nin çalıştığını
bilmiyor.

## Yeni

- **`Renderer/RHI/` — GraphicsDevice arayüzü ve üç somut backend**
  - `GLDevice` — OpenGL 3.3 Core (macOS'ta 4.1 Core)
  - `MetalDevice` — Apple Metal (Objective-C++; MSL shader'ları çalışma anında
    derlenir, çevrimdışı `metal` araç zinciri gerekmez)
  - `VulkanDevice` — Vulkan 1.3 (`VK_KHR_dynamic_rendering`; macOS'ta MoltenVK).
    SPIR-V shader'ları kaynak ağacında gömülü tutulur, derleme için `glslc`
    gerekmez.
- **Çalışma anında backend seçimi** — `MYENGINE_RHI=opengl|metal|vulkan`
  ortam değişkeni, `AppConfig::backend` ya da platform varsayılanı
  (macOS: Metal). Seçilen backend kurulamazsa otomatik olarak OpenGL'e düşer
  (`AppConfig::allowBackendFallback` ile kapatılabilir).
- **Görsel eşitlik güvencesi** — `MyEngineRhiParity` aracı aynı deterministik
  sahneyi her backend'de offscreen bir hedefe çizer; `scripts/rhi_parity.sh`
  çıktıları karşılaştırır. Üç backend **byte-byte aynı** PNG üretir.
- **Ekran görüntüsü (F12)** — pencere içeriği RHI üzerinden doğrudan GPU'dan
  okunup PNG'ye yazılır; işletim sistemi ekran kaydı izni gerekmez.
  `ScreenCapture::saveRenderTarget()` ile offscreen hedefler de yazılabilir.
- Editör **İstatistik** panelinde aktif backend ve GPU adı gösteriliyor.

## Düzeltmeler

- **Proje paneli motorun kaynak ağacını listeliyordu.** Panel bir oyun
  penceresi olduğu halde `Core/`, `Renderer/`, `main.cpp`, `CMakeLists.txt`
  gibi motor dosyalarını gösteriyordu. Artık kök seviyede yalnızca projenin
  kendi klasör, sahne, varlık ve scriptleri listeleniyor; motor dosyaları
  "Motor dosyaları" anahtarıyla istendiğinde açılabiliyor.
- **Undo/redo bozuk bir snapshot'ta geçmişi kaybediyordu.** `apply()`
  başarısız olduğunda adım zaten yığından çıkarılmış oluyor ve redo yığınında
  mevcut durumun kopyası kalıyordu. Yığınlar artık ancak uygulama başarılı
  olduktan sonra güncelleniyor.
- **Editör ImGui geçişinde mantıksal pencere boyutunu kullanıyordu**;
  Retina/HiDPI ekranlarda viewport gerçek drawable boyutuna göre ayarlanıyor.
- Hedef hazır değilken (swapchain yeniden kuruluyor, sıfır boyutlu pencere)
  ana döngü CPU'yu boşa tüketiyordu; kare atlandığında kısa bekleme eklendi.
- Windows proje dosyası (`.vcxproj` / `.filters`) yeni kaynakları içermiyordu.
- Motor kaynaklarındaki derleyici uyarıları sıfırlandı (30 → 0).

## Notlar

- Vertex düzeni üç backend'in shader'ında elle tekrarlandığı için
  `RHITypes.h` içindeki `static_assert`'ler düzeni derleme zamanında kilitler.
- Metal ve Vulkan'da derinlik aralığı ve Y ekseni yönü OpenGL'den farklıdır;
  dönüşüm shader'da (`flipY` + z yeniden eşleme) yapılır, böylece motor
  matematiği ve editör viewport'unun UV'leri her backend'de aynı kalır.
