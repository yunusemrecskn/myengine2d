# MİMARİ — MyEngine 2D v5.1

Bu belge motorun katmanlarını, süreç ve oyun oturumu ayrımını, bir karenin
yaşam döngüsünü, bileşen kaydını, script modülünü ve editörün yapısını
özetler; sonda önemli tasarım kararları (neden böyle?) vardır.

---

## 1. Katmanlar

Motor `Engine/` altında katmanlara ayrılır; **klasör = katman**. Bir dosya
yalnız kendi katmanını ve altındakileri include edebilir. Kural
`tools/check_layers.py` ile denetlenir ve ctest'te (`architecture_layers`)
zorunludur: ihlal = kırmızı test.

```mermaid
flowchart BT
    Core["Core<br/>Log · Math · Signal · JobSystem · VirtualFS · Utf8 · Random · Localization · Geometry"]
    RHI["RHI<br/>GraphicsDevice · OpenGL · Metal · Vulkan"]
    Platform["Platform<br/>Window · Input · InputMap · Process · PlatformPaths · Socket · CrashHandler"]
    Renderer["Renderer<br/>Renderer2D · Font · Shader · PostProcess · Lighting2D çekirdeği"]
    Audio["Audio<br/>AudioEngine (miniaudio) · AudioVoice · AudioMix (veri yolları)"]
    Assets["Assets<br/>AssetManager"]
    Scene["Scene<br/>Scene · Components · Reflection · Serializer · Prefab · SystemPipeline · GameData"]
    Physics["Physics<br/>Box2D v3 · CharacterBody · sorgular · TilemapColliders"]
    Systems["Systems<br/>yol bulma · animasyon · parçacık · arayüz · ses kaynakları"]
    SceneRender["SceneRender<br/>sahne/tilemap/arayüz çizimi · ışık toplama · DebugDraw"]
    Gameplay["Gameplay<br/>ScriptRegistry · ScriptSystem · ScriptModule · ModuleAbi"]
    Runtime["Runtime<br/>Application · EngineContext · GameSession · GameLauncher · SceneManager"]
    Api["Api<br/>Engine.h · Gameplay/Script.h"]
    Editor["Editor/ (oyuna girmez)"]
    Apps["Apps/Editor · Apps/Player"]
    Core --> RHI --> Platform --> Renderer & Audio
    Renderer & Audio --> Assets --> Scene --> Physics --> Systems --> SceneRender --> Gameplay --> Runtime --> Api --> Editor --> Apps
```

- **Api** script'lerin cephesidir: `<Engine.h>` ve `Gameplay/Script.h` her
  katmanı görür, motor kodu onları include etmez.
- **Renderer ile Audio** aynı seviyededir ama birbirini bilmez. Fizik çizimi
  bilmez (Physics → Renderer/RHI yasak). ImGui yalnız Editor/Apps'te, SDL
  Core'da kullanılmaz (Core SDL'siz derlenir).
- **Değiştirilebilir statik yasağı:** motor başlıkları script SDK'sına girer;
  `static`/`inline` değişken ya da satır içi işlevin yerel statiği taşımaz
  (script modülü ya da DLL o verinin kendi kopyasını alırdı). `const` ve
  `constexpr` serbesttir. Statik durum `.cpp`'lerde dosyaya özeldir.
- **Yönlendirici başlıklar** (`ECS/Script.h`, `ECS/Components.h`,
  `Core/Input.h`, `Scene/SceneManager.h`) yalnız eski kullanıcı script'leri
  içindir; motor ve editör kodu onları include edemez.

Derleme hedefleri üç tanedir: `MyEngineRuntime` (Windows'ta `MyEngineCore.dll`),
`myengine_editor` (statik; yalnız editöre bağlanır) ve uygulamalar
(`MyEngine` = editör, `MyEnginePlayer` = oyun çalıştırıcısı). Oyun
çalıştırıcısında ImGui ya da editör kodu bulunmadığını ctest `game_purity`
denetler (`nm`).

## 2. Süreç ve oyun oturumu

Motor durumu iki sınıfa ayrılır:

| Süreç düzeyi (`Runtime/EngineContext`) | Oturum düzeyi (`Runtime/GameSession`) |
|---|---|
| pencere + GPU cihazı | sahne yığını, bekleyen geçişler, kararma |
| Renderer2D batch durumu | GameData değerleri + kayıt klasörü |
| doku/font önbelleği (AssetManager) | rastgele üreteç |
| ses aygıtı (AudioEngine) | girdi bağlamaları, fare modu, eylem kenarları |
| iş parçacığı havuzu (JobSystem) | dil seçimi |
| script modülü ve kayıtlı script/sahne fabrikaları | çalan sesler, ses veri yolları ve dinleyici, duraklatma |

**EngineContext** açılış sırasını tek yerde yazar (pencere + cihaz →
Renderer2D → AssetManager → AudioEngine → JobSystem) ve tersini kapatır;
`Application` bir EngineContext'e sahiptir.

**GameSession** editörün her Oynat'ında taze kurulur. Oturuma ait durumu olan
her modül `beginSession()` verir: güncel durumu saklar, oturumun başlangıç
durumunu kurar ve bir `SessionScope` (Core) döndürür. Oturum bitince bunlar
ters sırayla geri yüklenir — önce oyunun sahneleri (oturum hâlâ etkinken;
script `onDestroy`'larının istekleri reddedilir), sonra sesler, girdi, dil,
GameData ve en son rastgele üreteç. Böylece oyundan editöre ya da sonraki
Oynat'a hiçbir şey sızmaz. Modüller durumlarını kendi `.cpp`'lerinde tutar:
oturum takası sık çağrılan koda (`Random::range`, `Input::isActionPressed`)
dolaylılık eklemez. Script/sahne fabrikaları süreç düzeyindedir (modül
yüklenirken hangi oturum etkinse ona yazılmasın diye).

## 3. Bir karenin yaşam döngüsü

```mermaid
sequenceDiagram
    participant App as Application::run
    participant SM as SceneManager
    participant Sc as Scene (SystemPipeline)
    participant R as SceneRenderer

    App->>App: olaylar · Input · istatistikler sıfırlanır
    App->>SM: update(dt) — kararma geçişi
    App->>Sc: onUpdate(dt)
    Note over Sc: states → persist → ui → scripts.start → chains.build → paths →<br/>physics (onFixedUpdate) → chains.line → parallax →<br/>scripts.update → navigation → animation_tree → sprite_animation →<br/>particles → audio_sources → timers → tweens → animation →<br/>animation_tree.blend → scripts.late → cameras → destroy_queue
    App->>R: render(scene, hedef)
    Note over R: kamera AABB · culling · katman kovaları<br/>tilemap · sprite · şekil · parçacık · ışık · ekran efektleri · arayüz
    App->>SM: processPending() — sahne geçişleri kare sonunda
```

Sahne güncellemesi kayıtlı sistemlerden oluşan bir boru hattıdır
(`Scene/SystemPipeline`); sıra tek yerde, `Runtime/DefaultSystems.cpp`'de
yazılıdır ve uygulama, editör önizlemesi ve testler aynı kurulumu kullanır.
Her sistemin süresi ölçülür (Profiler paneli). `addPrepared` ile kaydedilen
komşu sistemler okuma/yazma erişimleri çakışmıyorsa aynı dalgada çalışır.
Hazırlık ve commit ana iş parçacığında, bağımsız hesaplar `JobSystem`
havuzunda yürütülür. Sprite animasyonu ve CPU parçacıkları bu yolu kullanır;
diğer sistemler sıra bariyeridir. [Sözleşme ve testler](SISTEM_ZAMANLAYICI.md). Yeni bir script'in `onCreate`'i
fizikten **önce** çalışır: çarpışma dinleyicisi ilk temasları da duyar.

**Yeni sistem eklemek:** `installDefaultSystems`'e bir satır
(`systems.add("ad", &Sistem::update)`) ya da çalışma zamanında
`scene.systems().insertAfter("physics", "ad", fn)`.

## 4. Bileşen kaydı (yansıma)

Her yerleşik bileşen `Scene/Reflection/BuiltinComponents.cpp`'de **bir kez**
tanımlanır (`ComponentRegistry`):

```cpp
out.push_back(describe<Light2DComponent>("Light2D", order += 10, {
    MYENGINE_FIELD(Light2DComponent, color,  "color").animatable("Işık rengi"),
    MYENGINE_FIELD(Light2DComponent, energy, "energy").clampOnLoad(0.f).animatable("Işık gücü"),
    ...
}).menu("Işık", "Işık 2D", "light", "light ışık lamba").entityIcon(60)
  .animation("light", "Işık"));
```

Bu tek tanımdan üretilenler:

- **Sahne dosyası kaydı/yüklemesi** (`SceneSerializer`, `Reflection/JsonFields`):
  her alan türüne göre yazılır, okunurken türü denetlenir, yükleme sınırına
  çekilir. `ifNotDefault()` alanları yalnız varsayılandan farklıysa yazılır
  (eski sahne dosyaları kaydedilince değişmez). Alanlara sığmayan kısımlar
  `afterWrite`/`afterRead` kancalarıdır (UI kutu stilleri, shader
  parametreleri, animasyon izleri, tilemap karoları); script özellikleri tam
  özel kancadır. Sıra yükleme sırasıdır (fizik gövdesi çarpıştırıcılardan önce).
- **Editör:** "Bileşen ekle" menüsü, Inspector kart başlıkları ve simgeleri,
  hiyerarşideki nesne simgesi (en yüksek `entityIcon` önceliği).
- **Animasyon izleri:** `animatable` alanlar AnimationPlayer'ın "İz ekle"
  menüsünde görünür ve genel kodla okunup yazılır.

Çıktının bayt bayt aynı kaldığını altın dosyalar (`tests/golden`) denetler:
bütün şablon sahneleri, her alanı varsayılan dışı üretilmiş bir sahne,
tamamen varsayılan bir sahne ve eski/bozuk biçimli girdiler.

**Yeni bileşen eklemek:**
1. Bileşen yapısını ilgili `Scene/Components/*.h` başlığına yaz.
2. `BuiltinComponents.cpp`'ye bir `describe<T>` girdisi: alanlar, menü adı,
   simge, gerekiyorsa `animatable` ve `afterRead` (doku yükleme gibi yan etkiler).
3. Davranış bir sistemse `DefaultSystems.cpp`'ye bir satır.
Kayıt, kayıt/yükleme, Bileşen ekle menüsü ve animasyon kendiliğinden gelir;
özel bir Inspector kartı isteniyorsa `InspectorPanel`'e eklenir.

## 5. Script'ler

Oyunun davranışı C++ script'leridir (`struct Oyuncu : Script`); script'ler
yalnız `<Engine.h>` içerir ve `MYENGINE_REGISTER_SCRIPT(Oyuncu)` ile kaydolur.
Sahne dosyası script'in yalnız **adını** ve nesneye özel özelliklerini saklar;
script ilk başlatılışında adıyla bağlanır (`Gameplay/ScriptSystem`).

## 6. Script modülü ve ABI denetimi

Projenin `Scripts/` klasörü `Editor/Tools/ScriptBuilder` ile derleyici
doğrudan çağrılarak bir modüle (`GameScripts.dylib/.dll`) derlenir; başlıklar
ve bayraklar script SDK'sından gelir (`script_sdk.txt`). macOS'ta motor bir
"script host"tur (çalıştırılabilir dosya, semboller dışa açık; modül
`-undefined dynamic_lookup` ile bağlanır), Windows'ta `MyEngineCore.dll`.

`Gameplay/ScriptModule` modülü benzersiz bir kopyadan yükler; statik kayıt
nesneleri script'leri `ScriptRegistry`'ye ekler. ScriptBuilder her modüle
üretilmiş bir `myengine_module_abi()` ekler (`Gameplay/ModuleAbi.h`): script'lerin
doğrudan kullandığı türlerin boyut özeti ve bir motor işlevinin modülden
görülen adresi. Yükleyici bunları motorun kendi değerleriyle karşılaştırır;
uyuşmazsa (eski başlıklarla derlenmiş modül ya da motor kodunun ikinci
kopyasını içeren modül) kayıtları siler ve modülü kapatır.

**Hot reload:** derleme arka planda; bitince oyun durdurulur, bütün
sahnelerdeki örnekler bırakılır (`releaseBindings`), modül kapanır ve yenisi
açılır, script'ler adıyla yeniden bağlanır, oynanıyorsa oyun yeniden başlar.

## 7. Editör

```
Editor/
├── App/          EditorApp kabuğu (yaşam döngüsü, güncelleme, çizim), EditorActions,
│                 EditorAppActions (eylemlerin tanımı), tercihler, geri alma geçmişi
├── Viewport/     sahne görünümü, araç kutusu, sağ tık, sürükle-bırak; Picking (saf, testli)
├── Shell/        başlık çubuğu, durum ve etkinlik çubukları, dock yerleşimi, tema
├── Document/     düzenleme eylemleri, sahne aç/kaydet/farklı kaydet, otomatik kayıt, kurtarma
├── Play/         Oynat/Durdur, hot reload, ayrı pencerede oyna
├── Project/      proje açma, proje yöneticisi, çeviri tabloları
├── Dialogs/      dışa aktarma, Hızlı Komut, Hakkında
├── Panels/       Hiyerarşi, Inspector, Proje, Kod, Konsol, Animasyon, Profiler, Ayarlar...
├── Tools/        ScriptBuilder, ScriptHotReload, GameExporter, CodeCompletion, UpdateChecker
├── UI/           widget'lar, tema, gizmo, bileşen simgeleri
├── Content/      hazır nesne/sahne şablonları, script şablonları, dosya türleri
└── ImGuiBackend/ Dear ImGui'nin OpenGL/Metal/Vulkan arka uçları (RHI'nin yerel erişim API'siyle)
```

**Eylem kaydı (`EditorActions`).** Her editör eylemi bir kez tanımlanır:
kimlik, ad, menüdeki kısa ad, arama sözcükleri, simge, kısayollar, ne zaman
kullanılabileceği ve ne yaptığı. Başlık menüleri, sağ tık menüsü, sahne
listesi, Hızlı Komut paleti, klavye kısayolları ve Hakkında'daki kısayol
tablosu bu kayıttan üretilir.

**İki mod.**
- **Düzenleme** — fizik ve script'ler çalışmaz; düzenlemeler `m_editScene`
  üzerindedir (SceneManager dışında).
- **Oynat (F5)** — sahne gizli `.editor_play/` klasörüne aynı adla yazılır,
  taze bir `GameSession` kurulur ve sahne dışa aktarılan oyundakiyle aynı
  sınıfla (`RuntimeScene`) açılır. Durdur'da oturum biter: oyunun sahneleri
  kapanır, oyunun değiştirdiği bütün oturum durumu geri gelir; editör sahnesi
  tek bayt değişmez.

## 8. Giriş noktaları ve dışa aktarma

- `Apps/Player/main.cpp` — oyun çalıştırıcısı; yalnız `Runtime/GameLauncher`.
- `Apps/Editor/main.cpp` — komut satırı araçları (`--export`, `--build-scripts`);
  oyun olarak açılma durumları GameLauncher'a, değilse `EditorApp`.

`GameLauncher` oyunu şu durumlarda başlatır: `--project <klasör>` (editörün
"Ayrı pencerede oyna"sı), `game.pak` (dışa aktarılan oyunun paketi) ve
`game_boot.json` (dışa aktarılan oyunun kimliği: sahne, pencere, dil).

Dışa aktarma çalıştırıcı + paketten oluşur (bkz. §9).

## 9. Önemli tasarım kararları

**Undo/Redo = snapshot, komut deseni değil.**
Serializer zaten vardı; sahne başına 10-100 KB JSON ile 64 adım birkaç MB tutar.
Karşılığında HER editör işlemi (bugünkü ve gelecekteki) otomatik geri alınabilir —
komut deseninde her işleme ayrı undo kodu yazılırdı. `push()` içerik karşılaştırır:
değişmeyen sahne kayıt üretmez. Bunun çalışması için serializer **bayt-kararlı**
yapıldı (aşağıda).

**Serializer bayt-kararlılığı.**
entt view'ları ters oluşturma sırasında gezer → çıktı her yüklemede ters dönüyordu.
Entity'ler handle'a göre sıralanır, geçici `id` alanı yazılmaz, sahne adı yüklemede
geri gelir. Sonuç: `serialize(deserialize(s)) == s` — undo karşılaştırması güvenilir,
kayıt dosyalarında diff gürültüsü yok (altın dosyalar: tests/golden).

**Tilemap collider'ları = greedy meshing.**
Hücre başına bir Box2D kutusu hem yavaştır hem karakter kutu dikişlerine takılır
(ghost collision). Dolu hücreler önce satırda sonra dikeyde birleştirilir; örnek
haritada 68 hücre → 14 kutu (`Physics/TilemapColliders`). Üretim yalnız Play
kopyasında yapılır — edit sahnesi collider çöpüyle kirlenmez.

**Parçacıklar = component içinde havuz.**
Parçacık başına entity üretmek ECS'i boğar; bunun yerine emitter bileşeni kendi
`vector<Particle>` havuzunu taşır, ölüm swap-pop O(1), çizim mevcut batch'e yazar.
10.000 parçacık ≈ 1-2 draw call. `autoDestroy` tek seferlik FX'leri (ör. para toplama patlaması)
sahibi entity'yle birlikte kendiliğinden toplar.

**Motor oyunu tanımaz; proje motorun dışındadır.**
Oyun = proje klasörü: sahne dosyaları + script'ler (`Scripts/`) +
`project.json` (ad, biçim sürümü, başlangıç sahnesi, oyun ayarları). Projeler
kullanıcının klasörlerindedir; motor verileri (şablonlar, fontlar, oyun
çalıştırıcısı, script SDK'sı) uygulamanın içinde salt okunurdur
(`PlatformPaths::engineDataDirectory`). Örnek oyun `templates/sonfener`
şablonudur (Son Fener). Motor, editör ve oyun çalıştırıcısı (`GameRuntime`) hiçbir etiket,
kural, skor ya da sahne adı varsaymaz. Sahneler arası geçiş `SceneManager`'ın
dosya tabanlı API'sidir (`loadScene` / `pushSceneFile` / `pop` / `reloadScene`,
isteğe bağlı kararma efekti); sahneler arası veri `GameData` anahtar-değer
deposudur; yerçekimi ve müzik sahnenin kendi ayarıdır (`SceneSettings`).
Dışa aktarılan oyun da, editörün Oynat modu da sahneyi `RuntimeScene` ile
açar — "editörde çalışıp oyunda çalışmama" farkı doğmaz. Örnek oyun (Son Fener)
bu API'nin üstünde yalnız script'lerle yazılmıştır ve `sonfener` testi onu
pencere açmadan baştan sona oynatır.

**Dışa aktarma = çalıştırıcı + paket.**
Oyun için motor derlenmez: editörsüz `MyEnginePlayer` kopyalanır, projenin
varlıkları tek bir pakete (`game.pak`, `Core/VirtualFS`) ve Release derlenmiş
script modülü yanına konur. Paket macOS'ta `.app`'in içinde, Windows'ta
`.exe`'nin sonundadır; dizini paketin sonunda olduğu için başka bir dosyanın
sonuna eklenebilir. Sahne, doku, font, ses (miniaudio VFS) ve shader okuyan
her yer önce paketten, yoksa diskten okur.

**Quad başına tek instance.**
Renderer2D her quad için 4 köşe (4 × 40 B) yerine tek bir `QuadInstance` (64 B:
merkez, 2×2 eksen matrisi, UV dikdörtgeni, dört RGBA8 köşe rengi) yazar; köşeleri
vertex shader üretir. Eksen matrisi ölçek, Z dönüşü, aynalama, çizgi ve X/Y
eğimini tek biçimde ifade eder, dört köşe rengi gradient'i karşılar — tek yol,
tek pipeline. Dönüşsüz sprite matris kurmaz; dönüşlü sprite tek sin/cos ile
eksenleri hesaplar (`Renderer/QuadMath.h`).

**Ölçülebilir render yolu.**
Sahne çizimi `SceneRenderer`'da ayrı bir birimdir (Application ve editör ince
sarmalayıcıdır). `MyEngineRenderBench` aynı yolu deterministik sahnelerle üç
backend'de ölçer ve son kareleri PNG olarak yazıp karşılaştırır — optimizasyonlar
hem hız hem görsel eşdeğerlik açısından sayıyla doğrulanır.

**Culling iki seviyede.**
Sprite'lar konservatif yarıçapla (maks yarı-kenar × √2 — her rotasyonu kapsar)
kamera AABB'sine karşı elenir; tilemap zaten yalnız görünür hücre aralığını çizer.
İkisi tek sayaçta (`Application::lastCulled()`) birleşir ve panellerde canlı gösterilir —
optimizasyon "iddia" değil, ölçüm.

**Girdi önceliği viewport'ta.**
Gizmo > tile boyama > seçim/serbest taşıma. Gizmo tutamaca tıklanışı yakalar,
altındaki nesne asla yanlışlıkla seçilmez; boyama modunda sürükleme haritayı
kaydırmaz. Her "kullanıcı işlemi" (fırça darbesi, sürükleme) bırakışta TEK undo
adımı üretir.

**UV konvansiyonu (stbi flip).**
Dokular dikey çevrilerek yüklenir → GL'de v=0 görselin ALTIdır. Tilemap satır r
için `uvOffset.y=(rows-1-r)/rows`; palet ImGui'de V'yi ters verir. Böylece
kullanıcının Tiled'da/palette gördüğü üst satır, sahnede de üst satırdır.
