# MyEngine 2D — Büyük Plan

> Bu belge onaylanan planın TAMAMI + ilerleme durumu + sıradaki işin ayrıntılı
> tasarım notlarıdır. Yeni bir oturum buradan devam eder. (Son güncelleme: 2026-10-18)

## İLERLEME DURUMU

| Adım | Durum | Commit |
|---|---|---|
| A1 Fizik ↔ Transform eşitlemesi (A1.1–A1.10) | ✅ Bitti, 19 test | 4643e1d |
| A2 Script yaşam döngüsü ve olaylar (A2.1–A2.8) | ✅ Bitti, 15 test | 7e09e4b |
| A3 Oynat oturumu yalıtımı | ✅ Bitti, 14 test | 6c3c744 |
| A4 Yol bulma | ✅ Bitti, 8 test | 2e8ac68 |
| A5 Serializer / prefab / hiyerarşi | ✅ Bitti, 6 test | 8abb9e3 |
| A6 Çizim / RHI | ✅ Bitti (rhi_parity 3×5 + doku yaşam döngüsü denetimi) | 70c4a23 |
| A7 Editör (14 hata) | ✅ Bitti, 6 test + ekran görüntüsü | 3611fb1 |
| A8 Kod tamamlama bağlantısı, v4.1 belgeleri/sürümü | ✅ Bitti (ekran görüntüsüyle doğrulandı), sürüm 4.1.0 | 2515309 |
| **Faz A tam kontrol** (2026-10-17) | ✅ ctest 6/6, rhi_parity 3×5, editör ekran görüntüleri (Metal/Vulkan), `--export templates/platformer` → oyun açıldı. Windows test işi push gerektirdiği için çalıştırılmadı. | — |
| B0 Güvenlik ağı | ✅ Bitti (render ölçümü prize takılıyken alınacak) | 7b1d7f6 |
| B1 ThirdParty + kök temizliği | ✅ Bitti | 3675ff5 |
| B3 ImGui RHI'den çıkar (B2'den ÖNCE yapıldı: Windows'ta DLL+editörde iki ImGui kopyası olmasın) | ✅ Bitti | bdaaac6 |
| B2 Editör kütüphanesi ayrılır | ✅ Bitti (player'da 0 ImGui sembolü; Windows test işi push bekliyor) | 3994b78 |
| B4 ImGui'siz oyun (denetimler + boyut ölçümü + belgeler) | ✅ Bitti (ctest `game_purity`) | (bu commit) |
| (ara iş) Son Fener örnek oyunu — kullanıcı isteği, `docs/SON_FENER.md` | ✅ G0–G6 (eski platform örneği kaldırıldı, motor kodu oyun adı bilmiyor) | 0321453…(son) |
| A9 Son Fener'den çıkan hatalar (B5'ten önce; plan sırası "önce hatalar") | ✅ Bitti, 7 test | (bu commit) |
| B5 Tek taşıma commit'i (Engine/ altına, klasör = katman) | ✅ Bitti | (bu commit) |
| B5b Components.h alanlara bölünür | ✅ Bitti | (bu commit) |
| B6 SystemPipeline (+ ScriptSystem, serializer bağlama kancası, profiler) | ✅ Bitti, 5 test | (bu commit) |
| B7 Döngüleri kır (B7a–e) | ✅ Bitti: 0 ihlal, `check_layers --strict` zorunlu | 3badf4e…(bu commit) |
| B8a ComponentRegistry; bileşen blokları kanca olarak (çıktı bayt bayt aynı) | ✅ Bitti | (bu commit) |
| B8b Genel alan tanımları | ✅ Bitti: 35 bileşen `describe<T>` ile (alanlar + gerekirse afterRead/afterWrite: UI stilleri, shader parametreleri, animasyon izleri, tilemap karoları). Yalnız Script özel kanca (ad zorunlu, özellik türü dosyadan). Eski ad işlevleri silindi. Golden üreticisi "varsayılan değilse yazılır" alanlarını ve UI/GPU yükleme sınırlarını da kapsıyor (önce eski kodla üretildi, yeni kod aynı çıktıyı verdi). | (bu commit) |
| B8c Editör bilgisi kayıtta: Bileşen ekle menüsü, kart başlıkları, nesne simgeleri | ✅ Bitti: ComponentInfo name/category/icon/keywords/iconPriority (+ type/has/remove); kayıt `Scene/Reflection/BuiltinComponents.cpp`, JSON yardımcıları `Reflection/JsonFields`. Editörde yalnız simge adı → çizim eşlemesi (`Editor/ComponentIcons`) ve anahtara bağlı ilk-ayar tablosu kaldı. B8d ayrı satırda. | (bu commit) |
| B8d Animasyon özellikleri alan tanımlarından | ✅ Bitti: `FieldInfo::animatable(ad, min)` + `ComponentInfo::animation(önek, grup)`; 15 alan izi kayıttan, özel izler (dönüşüm, sprite karesi, arayüz, shader) elle. Kimlikler ve sınırlar aynı (test). Yeni bileşenin alanı tek satırla canlandırılabilir. | (bu commit) |
| B9a Başlıklardaki statik veri .cpp'ye (Renderer2D, Input, AssetManager, SceneManager, Application, PhysicsWorld) | ✅ Bitti: başlıklarda `static s_*` kalmadı; satır içi erişimciler (Renderer2D::setSampler/setNormalMap…) satır dışı. Render bench ölçümü pilde geçersiz: Faz B sonundaki prizde karşılaştırmaya kaldı. | (bu commit) |
| B9b GameSession (Runtime) — Editor/PlaySession yerine | ✅ Bitti: modüller `beginSession()` → `SessionScope` verir (Random, GameData+kayıt klasörü, Localization, InputMap, Input fare/eylem, AudioEngine, SceneManager yığını); GameSession sırayla kurar, ters sırayla bitirir (sahneler oturum etkinken kapanır). Sapma: tek `GameSession*` yerine modül durumları yerinde kalır, oturum takası saklama/geri yüklemedir (sık çağrılan kodda dolaylılık yok, katman kuralı bozulmaz). Sahne/script fabrikaları süreç düzeyinde (modül kaydı oturuma yazılmasın). 10 yeni denetim. | (bu commit) |
| B9c EngineContext (Runtime) | ✅ Bitti: pencere+cihaz → Renderer2D → AssetManager → AudioEngine → JobSystem açılışı ve ters kapanışı tek yerde; Application bir EngineContext'e sahip (`m_engine`). | (bu commit) |
| B9d Script modülü ABI denetimi + satır içi statik yasağı | ✅ Bitti: ScriptBuilder her modüle `myengine_module_abi()` ekler (üretilmiş kaynak); ScriptModule yükledikten sonra tür boyutu özetini ve motor işlevi adresini karşılaştırır, uyuşmazsa kayıtları silip modülü kapatır (eski modül "yeniden derleyin" iletisiyle reddedildi, yeniden derlenen yüklendi). `check_layers` motor başlıklarında değiştirilebilir statiği (static/inline değişken, yerel statik) reddeder; 0 ihlal. | (bu commit) |
| B10a EditorActions — tek eylem kaydı | ✅ Bitti: `Editor/App/EditorActions` (kimlik, ad, menü adı, arama, simge, kısayollar, koşul, çalıştır) + `EditorAppActions.cpp` (36 eylem). Başlık menüleri, dişli menüsü, sağ tık menüsü, sahne listesi, Hızlı Komut, kısayollar ve Hakkında tablosu kayıttan; 4 ayrı "başlangıç sahnesi yap" kodu tek `makeStartScene`. | (bu commit) |
| B10b Editör klasörleri | ✅ Bitti: Editor/{App, Panels, Tools, UI, Content, ImGuiBackend}; 50 dosya `git mv`, include'lar betikle (scratchpad b10b_move.py). | (bu commit) |
| B10c EditorApp.cpp alanlarına bölündü | ✅ Bitti: 5300 → 1560 satır kabuk (yaşam döngüsü, güncelleme, çizim) + Viewport/ (Viewport, Picking), Shell/ (Shell, TitleBar), Play/, Project/, Document/SceneDocument, Dialogs/ (Export, CommandPalette, About), App/EditorPreferences. Ortak yardımcılar `App/EditorAppInternal.h`. Seçim saf işlev: `Picking::pick` (+5 test). Sapma: EditorApp tek sınıf kalır (üyeler alan dosyalarında); SceneDocument/PlayController ayrı sınıf olarak çıkarılmadı — davranış riski yüksek, kazanç dosya bölmeyle büyük ölçüde alındı. | (bu commit) |
| B10d main.cpp ikiye: Apps/Editor, Apps/Player + Runtime/GameLauncher | ✅ Bitti: `EDITOR_BUILD` makrosu kalktı; oyun yolu (--project, game.pak, game_boot.json, çalışma dizini) GameLauncher'da, editör girişi yalnız komut satırı + EditorApp. check_layers Apps/'ı tarar. Oyun çalıştırıcısı, editörün oyun modu ve dışa aktarılan .app denendi. | (bu commit) |
| B11 Belgeler ve sürüm 5.0.0 | ✅ Bitti: docs/MIMARI.md yeniden yazıldı (katmanlar, süreç/oturum, kare döngüsü, bileşen kaydı + "yeni bileşen/sistem nasıl eklenir", script modülü/ABI, editör yapısı, giriş noktaları, tasarım kararları); README (mimari özeti, Oynat oturumu, depo yapısı), CHANGELOG v5.0; sürüm 5.0.0. Kalan: faz sonu tam kontrol (performans karşılaştırması prizde), Windows (push gerekir; kullanıcı kararı). | (bu commit) |
| Faz B sonu tam kontrol (2026-10-18) | ✅ ctest 9/9; rhi_parity 3 arka uç × 5 sahne eşit; editör Metal/Vulkan/OpenGL'de açılıp oynatıyor (hot reload + GameSession yeniden kurulumu dahil); oyun çalıştırıcısı, editörün oyun modu ve dışa aktarılan .app (paket + ABI'li modül, 21 script) çalışıyor. Bekleyen: performans karşılaştırması (makine pilde; prizde yapılacak). | — |
| Faz B Windows test işi (2026-10-19) | ✅ Yeşil (run 39172183354, 8/8). Yol boyunca üç düzeltme: AudioEngine'de NOMINMAX (miniaudio windows.h'si `std::max`'ı bozuyordu); sahne yüklemede iç içe derinlik özyinelemeden önce ölçülür, sınır 128 (Windows Debug'da 1 MB yığın 400 seviyeli bozuk dosyada taşıyordu; Mac'te 512 KB yığınla yeniden üretildi); önbellek klasörü testi Windows yolunu tanır. | 0b9e2cb, a2495b4, d3f67d5 |
| C0-1 Otomatik karo (terrain) | ✅ Bitti: `Scene/Autotile` (Kenar 16 / Blob 47, çeşitler, `extraFull` elle konan dolu karolar, .tileset.json); Tile Paleti'nde Fırça/Çizgi/Dikdörtgen/Dolgu araçları (terrain ile de), sahnede hücre önizlemesi (silerken kırmızı), sürükleme = tek geri alma; `TilemapComponent::cellAt`, `TilemapRenderer::rebuildColliders` (oyun sırasında kazılan zemin); README "Karo haritaları ve otomatik karo" + script örneği (derlendi), KitchenSink'te API. Editörde Son Fener Level1'de terrain dikdörtgeni benzetilmiş fareyle boyandı (`MYENGINE_EDITOR_FOCUS=tiles-paint`): ilk denemede tavan satırında çim çıktı → derin dolgu karoları (33–48) `extraFull` olarak terrain'e eklendi, dikişsiz. | (bu commit) |
| C0-2 Adlı sprite kareleri | ✅ Bitti: `SpriteClip` (ad, kare listesi, fps, döngü) + `SpriteAnimationComponent::clips/clip/play/finished/displayFrame`; sistem klipli yolu (ortak `advance`); sahne dosyasında `clip` + `clips` (klipsizde yazılmaz, altın dosyalar aynı); script `playFrames(ad[, restart])`, `playFrames(nesne, ad)`, `currentFrames()`, `framesFinished()`; Inspector'da başlangıç klibi, klip çipleri, Inspector önizlemesi ve sıra numaralı kare ızgarası (tık ekle/çıkar, Shift aralık); edit modu başlangıç klibinin ilk karesini gösterir; 12 test, KitchenSink, README. Hook `_FOCUS=inspector-end`. | (bu commit) |
| C0-3 Prefab örneğinde geçersiz kılma | ✅ Bitti: örnek kökünün bileşenleri düzenlenebilir; sahneye prefab'ın taze kurulmuş kökünden fark yazılır (`Prefab.overrides`: bileşen içinde JSON merge patch, `Prefab.removed`); taban prefab önbelleğinde, dosya değişince düşer; yüklemede fark köke uygulanır, uygulanamayan (prefab'dan bileşen silinmiş) uyarıyla atlanır; kaynağı kayıp örnek farkı olduğu gibi saklar (`keptOverrides`). Animasyonlu sprite'ın UV'si fark sayılmaz. API `SceneSerializer::prefabOverrides/revertPrefabOverride`; Inspector'da değişen bileşen çipleri + "Tümünü prefab'a döndür". Son Fener'in ~146 örneği altın dosyalarda bayt bayt aynı. 15 test. İç nesnelerin geçersiz kılınması kapsam dışı (plan: kök). | (bu commit) |
| C0-4 Başka nesnenin script'i | ✅ Bitti: `Script::scriptOf<T>(Entity)` ve `scriptOf<T>("ad")`; başlamamış script'i `ScriptSystem::start` ile o anda başlatır (sahnenin ilk karesinde onCreate sırası sorun olmaz), `dynamic_cast` ile tür denetimi (yanlış tür/yok/silinmiş: nullptr). Hot reload bütün bağları bırakıp yeniden kurduğundan eski modülün örneği verilemez; README işaretçiyi saklamamayı söyler. `Entity::script<T>()` eklenmedi: Scene katmanı script başlatamaz, iki farklı davranış olurdu. 3 test + KitchenSink (modülde dynamic_cast). | (bu commit) |
| C0-5 Tween hedefleri | ✅ Bitti: `TweenManager::Builder::propertyTo(ad, değer, süre)` (float/vec2/vec3/vec4): AnimationPlayer'ın özellik adları (`light.energy/color/radius`, `ui.color/position/size/value`, `camera.zoom`, yeni `camera.followOffset`, `audio.volume`, `shader:*`...). Scene katmanı özellikleri bilmez: Runtime `TweenManager::setPropertyAccess(Animation::getProperty, Animation::setProperty)` kurar. Özelliği olmayan nesnede tween uyarıyla biter. 5 test, KitchenSink, README. | (bu commit) |
| C0-6 Üst katman sahne | ✅ Bitti: `SceneSettings::overlay` ("Görüntü > Üst katman"; yalnız true ise yazılır); `SceneManager::visibleScenes()` (alttan üste, ilk opak sahneye kadar; yığın `std::vector` oldu); `Application::renderVisibleScenes` oyunda ve editörün Oynat görünümünde; üst katmanda `SceneRenderer::Options::overlay` ekran efektlerini/ara hedefi atlar, ekranı en alttaki sahne temizler. Son Fener `Pause.json` üst katman (sahte dekor kalktı; altın dosya bilerek güncellendi); editörde bölüm arkada donuk görünürken duraklatma menüsü doğrulandı. 5 test. Sapma: işleme modu ve etkin/görünür bayrakları (C1.1) ayrı iş olarak C1'in başına kaldı; #15'in ihtiyacı üst katmanla karşılandı. | (bu commit) |
| C0-7 Eklem zinciri | ✅ Bitti: `JointChainComponent` ("JointChain"; bitiş, halka sayısı, gevşeklik, kalınlık, yoğunluk, uç bağları, serbest uç, halka görseli/prefab'ı, çizgi, katman); `Systems/ChainSystem`: "chains.build" fizikten önce halkaları (dinamik, zincirin çocukları, `Ad.1..n`) ve uç tutturucularını (statik, bağlı nesnenin çocuğu) kurar, pin eklemlerini önceden çözülmüş bağla verir; "chains.line" Line2D'yi halkalara uydurur. Planlı noktalar sığ parabol (gevşeklikten yay yüksekliği). Inspector kartı + görüntü alanında edit önizlemesi. Editörde köprü + sandık + serbest ip oynatılarak doğrulandı. 7 test; sistem sırası testleri güncellendi. Son Fener'in betikli köprüsü henüz bu bileşene çevrilmedi. | (bu commit) |
| C0-8 Kamera öne bakma ve ölü bölge | ✅ Bitti: `CameraComponent::lookAhead` (x/y), `lookAheadSpeed`, `lookAheadSmoothing`, `deadZone`; hız hedefin konum farkından (hangi yoldan hareket ederse etsin); ölü bölge eksen başına, odak bölgeyi aşınca kamera aşan kadar çekilir; sonra mevcut yumuşatma ve sınırlar. Yeni alanlar yalnız varsayılan dışıysa yazılır (altın dosyalar aynı). Inspector kamera kartında alanlar; editörde kamera çerçevesinin içinde ölü bölge kutusu. 4 test. | (bu commit) |
| C0-9 Ayar deposu | ✅ Bitti: `Settings::set/get` (Int/Float/Bool/String, has, erase, keys, flush, file): kayıt klasöründe `player.settings.json` (adındaki nokta yuva adında olamaz: `GameData::save` üstüne yazamaz, `saveSlots` saymaz); değişiklik kirli işareti, Application kare sonunda ve kapanışta yazar; klasör değişince (oturum, proje) önce eskiye yazar, yeniyi okur; bozuk dosya varsayılanlarla. GameData ile ortak `Scene/ValueStore` (davranış aynı). Son Fener ses/müzik/sarsıntı/dil ayarları Settings'e taşındı. Editörün "kayıtları sil"i ayarları da sildiğini söyler. 6 test. | (bu commit) |
| C0-10 Patlama görünümü | ✅ Bitti: `BurstStyle` (hız, ömür, boy, son boy, yerçekimi, her yöne, karışım, ışıksız, katman, görsel) ile `ParticleSystem::spawnBurst` aşırı yüklemesi (eski imza aynı görünür); `spawnBurstPrefab` editörde tasarlanmış yayıcı prefab'ını bir kez patlatır; Script'te `spawnBurst(konum, sayı, renk, stil)` ve `spawnBurst("prefab", konum)`. Son Fener `sf::burst` sonradan bileşen değiştirmek yerine stil kullanıyor. 4 test, KitchenSink (C++17: belirlenmiş ilklendirici kullanılmaz). | (bu commit) |
| C0-11 Harici IDE | ✅ Bitti: ScriptBuilder (Debug) her derlemede `.myengine/compile_commands.json` yazar (gerçek komutlar, bağımlılık bayrakları atılır, yalnız değişince); kökte `.clangd` yoksa veritabanını gösteren bir tane oluşturur, varsa dokunmaz. Depo `.gitignore`'u şablonlardaki `.clangd`'yi yok sayar. Son Fener kopyasında `xcrun clangd --check=Scripts/PlayerScript.cpp`: 0 hata. 3 test. | (bu commit) |
| C0-12 Girdi haritası | ✅ Bitti: düzenleyici zaten vardı (Ayarlar > Girdi: eylemler, tuş/kol/fare/çubuk bağlama, `input.json`); varsayılan haritada W `jump`'tan çıkarıldı (yalnız `move_up`), zıplama Boşluk + kol A. README ve 1 test. | (bu commit) |
| C0-13 Yazı tipleri ve önizleme | ✅ Bitti: boş şablona OFL lisanslı Pixelify Sans (piksel), PT Serif (serif), Patrick Hand (el yazısı) eklendi (Inter'in yanında; lisans metinleriyle; Türkçe harf kapsamı cmap ile doğrulandı; Google Fonts deposundan statik TTF). Editör: `EditorUI::PreviewFont` (istek → kare başında `loadCachedFont` ile atlasa), yazı tipi alanının küçük resmi seçili yazı tipiyle "Aa", seçici listesinde dosya adları kendi biçimleriyle. Editörde Patrick Hand'li metinle doğrulandı. | (bu commit) |
| C0-14 Parallax kökü ve önizleme | ✅ Bitti: `ParallaxComponent::relative` (kayma `(kamera − konum) × (1 − oran)`; yalnız true ise yazılır, eski sahneler aynı); editörün eklediği yeni Parallax'ta açık; Inspector'da "Kayma kökü"; Görünüm ▾ > "Parallax önizlemesi" (`Application::renderSceneTo(..., applyParallax)`). 4 test. | (bu commit) |
| C0-15 Nesne başına tek script | ✅ Bitti: "Bileşen ekle" script'li nesnede Script'i gizlemek yerine "Script (çocuk nesneye)" gösterir (ipucu kuralı anlatır); tıklayınca benzersiz adlı çocuk kurulur, Script eklenir, çocuk seçilir. README'de kalıp (parent/findChild, scriptOf, olaylar). Görsel kanca `MYENGINE_EDITOR_ADD_FILTER`. | (bu commit) |
| **C0 bitti (2026-10-19)** | ✅ Son Fener sürtünme günlüğünün 15 önceliği: C0-1…C0-15 (her biri ayrı commit; ctest 9/9). Bekleyen: Windows test işi (son itilen d3f67d5; sonraki commit'ler yerel), C1.1 etkin/görünür bayrakları + işleme modu (C0-6'dan kaldı), performans karşılaştırması (prizde). | — |
| Kapsam kararı (2026-10-19) | Kullanıcı: D (bitirme belgesi) Faz C'nin geri kalanından **sonra**, biçim Markdown + Word. **C4:** yalnız oyun simgesi; dışa aktarmada macOS `.icns` ve Windows `.exe` simgesi zaten var → kalan: çalışan oyun penceresinin simgesi (`SDL_SetWindowIcon`). Linux, Web, imzalama, mobil plandan çıktı ("ileride"). **C5:** ASan/UBSan, fuzz, çökme işleyici, API başvuru belgesi, test düzeni; clang-tidy ve macOS CI çıktı. | — |
| C1.1 Etkin/görünür + işleme modu | ✅ Bitti: motor (4c14134) — `EntityStateComponent` ("State"), `Disabled/Hidden/FrozenTag`, `Scene::setPaused`, script `onEnable/onDisable`, sistemler ve fizik etiketlere uyar, ModuleAbi arayüz sürümü. Editör: Inspector başlığında etkin kutusu ve göz, "İşleme" seçimi; hiyerarşide göz düğmesi (gizli/kapalı satır soluk); gizli nesne sahnede seçilmez. Windows: C0 + C1.1 motor yeşil (run 39178898278; script_builder süre sınırı 180 sn). 11 test. | (bu commit) |
| C1.2 Sabit adım, interpolasyon, kancalar | ✅ Bitti: `onFixedUpdate` (PhysicsWorld adım kancası → ScriptSystem::fixedUpdate; adım içinde `applyForce/applyTorque` o adıma uygulanır), `onReady` (aynı karede başlayanların onCreate'inden sonra), `onLateUpdate` ("scripts.late", animasyondan sonra kameradan önce); fizik interpolasyonu yalnız dinamik gövdelerde (son iki poz, çizim öncesi yaz/sonra geri al, ışınlanan gövde atlanır), kamera takibi çizilen pozu izler (`Scene::setRenderPoseProvider`); proje ayarı Ayarlar > Fizik (`physics.interpolation`, boot dosyası, oyun ve editör). ModuleAbi arayüz sürümü 3. 8 test, KitchenSink. | (bu commit) |
| C1.3a/d Yan dosya, içe aktarma, canlı yenileme | ✅ `Assets/AssetMeta` (`<dosya>.meta`: UUID v4 + doku içe aktarma Varsayılan/Piksel/Yumuşak; yalnız varsayılan dışıysa yazılır, UUID kalıcı); `Renderer2D::loadTexture/reloadTexture` filtre+mipmap alır, `AssetManager` yan dosyaya göre yükler, `reimport`, yan dosya değişince de yeniler; `.meta` pakete girer, Proje panelinde gizli; sağ tık > İçe aktarma; editör düzenleme modunda saniyede bir değişen dokuları yeniler. 7 test. Kalan: C1.3b (boşaltma), C1.3c (asenkron yükleme). | (bu commit) |
| C1.3b/c Boşaltma ve asenkron yükleme | ✅ `AssetPrefetch` (ayrı yükleme iş parçacığı çözer, ana iş parçacığı karede en çok 8 doku yükler; Box2D'nin iş havuzuna girmez), `Renderer2D::decodeImageFile/createTextureFromImage`; `SceneManager::loadSceneAsync/loadingProgress/isLoading` (görseller `SceneSerializer::referencedImages`, prefab içleri dahil), oturum ve `clear` iptal eder; yığın tamamen değişince `AssetManager::unloadUnused` (yaşayan sahnelerin yolları + bileşenlerdeki tanıtıcılar korunur), editörde kapalı. Script `loadSceneAsync`, `loadingProgress`. 5 test. Sapma: `AssetRef<T>` tipli tanıtıcılar eklenmedi (bileşenler yol + tanıtıcı tutmaya devam ediyor; tür güvenliği kazancı bu aşamada değişikliğin maliyetine değmedi). | (bu commit) |
| C1.4 Ses veri yolları, efektler, konumsal ses | ✅ `Audio/AudioMix` (aygıtsız: `AudioBus` Master/Music/SFX/UI/Ambient, `AudioBusSettings`, sessiz/solo kuralı, aralık temizliği; `Audio2D::attenuation/pan`). AudioEngine: her yol bir `ma_sound_group` (alt yollar → Ana → aygıt); efekt düğümleri (`ma_lpf_node` 2. derece, `ma_delay_node` geri beslemeli, kuru ses dahil) yalnız açıkken kurulup zincire girer; ayarlar aygıt olmadan da saklanır; müzik Müzik, `playSound` Efekt, düğme Arayüz yolunda; `playSoundAt` (menzil dışıysa başlamaz); dinleyici = birincil kamera + yarım görüş genişliği; oturum yolları ve dinleyiciyi geri yükler. `AudioSourceComponent::bus/positional/minDistance/maxDistance` (yalnız varsayılan dışıysa yazılır; ModuleAbi düzen özetine girdi). `project.json` `"audio"` (yalnız farklılar) → editör, "Ayrı pencerede oyna", boot dosyası. Editör: Ayarlar > Ses (karıştırıcı + efektler), Inspector yol/konumsal alanları, sahnede duyulma çemberleri, `EditorUI::SliderFloat` logaritmik bayrak. Sapma: gerçek reverb yok (tek başlıklı miniaudio'da düğüm yok). 18 test, KitchenSink. | (bu commit) |
| C1.5 Prefab v2 | ✅ Karşılandı (yeni kod yok): kök bileşen ve script özelliği geçersiz kılma, bileşen ekleme/kaldırma, "Prefab'a döndür" C0-3'te; hızlı spawn (ayrıştırılmış prefab önbelleği) A5.2'de; testleri `[C0-3]`. Plan "örnek kökü" diyordu; iç nesnelerin geçersiz kılınması kapsam dışı. | — |
| C1.6 Ekran ölçekleme | ✅ `Core/ScreenFit` (saf: `ScreenScaling` + `fit(ayar, çıkışW, çıkışH, pikselOranı)` → oyun dikdörtgeni, mantıksal çözünürlük, ara hedef, piksel birimi). Kipler Kapalı (eski davranış) / Tuval (Koru: ara hedefle bantlı, tam dolunca doğrudan; Genişlet, Ger: doğrudan) / Görüntü alanı (taban çözünürlükte ara hedef, en yakın komşu). Tam sayı ölçek piksel biriminde; piksele oturtma `SceneRenderer::cameraViewProjection(..., pixelSnap)`. `Application::renderGameScaled/renderSceneScaled` (ara hedef `currentRenderTarget`'a döner, bantlar siyah); `Input::setGameView(sol üst, boyut, mantıksal)` + `setWindowGameView` (editörsüz oyun): fare dikdörtgenle, `getGameViewSize` mantıksal boyutla. project.json `game.stretch/aspect/integerScale/pixelSnap/windowWidth/windowHeight` (yalnız varsayılan dışıysa), boot dosyası, GameLauncher (arayüz referansı = taban, pencere = açılış boyutu); taban alt sınırı 64 (`kMinGameSize`). Editör: Ayarlar > Görüntü kartı (1440×900 önizlemesi), Oynat ve Oyun önizlemesi ölçekli, kamera çerçevesi taban çözünürlükle. Oyunda ve editörde Metal'de görsel doğrulandı. 12 test. | (bu commit) |
| C1.7 Yazı | ✅ Dinamik glif atlası: `Font::getGlyph` atlasta olmayan ama fontta bulunan harfi SDF olarak raf paketleyicinin kaldığı yerden ekler (`SdfAtlas::add`); atlas önce yükseklikte, sonra genişlikte büyür (en çok 4096², `version` artınca her punto UV'lerini yeniler); fontta olmayan harf bir kez aranır (`missing`); GPU'ya yükleme `Font::prepare` ile metin başına en çok bir kez (`updateTexture`, boyut değiştiyse önce `Renderer2D::flush` + `replaceTexture`). `Renderer/RichText` (parse/layout/draw): `[color=…]` (#rgb/#rgba/#rrggbb/#rrggbbaa, adlar), `[b]` (SDF ikinci çizim), `[img]` (çağıranın geri çağrısıyla doku), `[[`; kelime sınırından kaydırma, uzun kelime harften. Arayüz etiketi (`rich`, `fit`), metin bileşeni (`rich`, `wrapWidth`) ve kapsayıcı ölçümü buna geçti; düz yazının çıktısı aynı. Sapma: MSDF yapılmadı — atlas zaten SDF (büyütmede keskin); MSDF yalnız sivri köşeleri iyileştirirdi, yeni bağımlılığa değmedi. Kiril/Yunan, zengin metin, kaydırma ve sığdırma oyunda görsel doğrulandı. 11 test. | (bu commit) |
| C1.8a UI: kaydırma kutusu, ipucu, makas | ✅ RHI makası: `GraphicsDevice::setScissor/clearScissor` (hedef pikseli, sol alt köken; GL doğrudan, Metal/Vulkan pencere hedefinde y'yi çevirir, ekran dışı hedefte çevirmez; `bindRenderTarget` kaldırır). `UIScrollComponent` (dikey/yatay, tekerlek adımı, çubuk, odak takibi; çalışma zamanı `scroll/contentSize/viewSize`): yerleşim çocukları içerik alanına dizer, kırpma alanını ağaç boyunca taşır (`UIRectComponent::clipped/clipMin/clipMax`, `visibleAt`); kutunun en küçük boyutu içerikten gelmez; seçim kırpılan yeri atlar. Etkileşim: tekerlek (Shift yatay), tutamaç sürükleme, yola tıklayınca sayfa, klavye odağı `scrollIntoView`. `UIRectComponent::tooltip` (0,5 sn; yazı tipi nesneden/içinden/sahnedeki ilk etiketten). Çizim: kırpılan nesneler makasla, çubuklar ve ipucu en üstte. Script `scrollUI/uiScroll/scrollUIToEnd`; Ekle → Arayüz → Kaydırma kutusu şablonu; Inspector kartı. Metal/Vulkan/OpenGL × pencere/ara hedef görsel doğrulandı. 9 test. | (bu commit) |
| C1.8b UI: metin kutusu | ✅ Input: `isKeyTyped` (tekrar dahil), `textEntered` (SDL_TEXTINPUT), `textComposition` (SDL_TEXTEDITING), `setTextInput` (IME imleç kutusu), `setKeyboardCaptured` (tuş bağlamalı eylemler susar; bırakılınca basılı tuşlar bırakılana kadar sayılmaz), `getGameViewRect`. `UILineEditComponent` (yazı, boşken yazısı, font, renkler, köşe, harf sınırı, parola, devre dışı; çalışma zamanı imleç/kayma/yanıp sönme): tıklayınca imleç tıklanan harf sınırına, odakta Enter/Boşluk başlatır; yazma, Backspace/Delete, ok/Home/End, ⌘/Ctrl+V/C; Enter gönderir, Esc bırakır, ikisi odağı da bırakır (Boşluk ile zıplamak kutuyu yeniden açmasın); kutu silinir/gizlenir ya da sahne kapanırsa (`State::~State`) klavye oyuna döner. Olaylar `UITextChanged/UITextSubmitted`; script `onTextSubmitted/onTextChanged/uiText/isTypingText`, `setUIText` metin kutusunu da yazar. Çizim: kutu, kırpılmış yazı (kayma), IME bileşimi altı çizili, imleç. Inspector kartı, Ekle → Arayüz → Metin kutusu. Görsel doğrulandı. 10 test. | (bu commit) |
| C1.8c UI: açılır liste, sekmeler | ✅ `UIDropdownComponent` (satır başına seçenek, seçili, font, renkler; çalışma zamanı açık/vurgu): kutuya tıklayınca ya da odakta Enter ile açılır, liste kutunun altında (sığmazsa üstünde, `UI::dropdownList`), her şeyin üstünde çizilir ve tıklamayı o alır (alttaki düğme basılmaz); fare satırı seçer, vurgu yalnız fare oynayınca fareye geçer (duran fare klavyeyi ezmesin); ok tuşları + Enter seçer, Esc kapatır. `UITabsComponent` (seçili, font, renkler, çubuk yüksekliği; çalışma zamanı başlıklar/sekme dikdörtgenleri): arayüz çocukları sayfa, başlık çocuğun adı (çeviri), yalnız seçili sayfa görünür ve çubuğun altına tutunur; tıklama ya da odakta sol/sağ. Olaylar `UIItemSelected/UITabChanged`; script `onItemSelected/onTabChanged/uiSelected/setUISelected`. Inspector kartları, Ekle → Arayüz şablonları (sekmeler iki örnek sayfayla). Görsel doğrulandı. 8 test. | (bu commit) |
| C1.8d UI: tema | ✅ `Systems/UITheme` (`.theme.json`: font, punto, yazı rengi, vurgu, panel, düğme durumları + yazı rengi, kutu renkleri; her bölüm isteğe bağlı) ve `UIThemeComponent` (kendisine ve alt arayüz nesnelerine; en yakın atanınki geçerli). Kural: kontrolün alanı kendi varsayılanındaysa temadaki değer, değiştirilmişse kontrolünki (`UIThemes::apply`, `themed` kopya; bileşenin kendisi değişmez). Çizim, kapsayıcı ölçümü, sekme başlıkları, metin kutusu imleci ve ipucu yazı tipi temayı kullanır; dosya yarım saniyede bir denetlenip değişince yeniden okunur. `UIStyle::operator==`; editörde `AssetKind::Theme`, Inspector tema kartı (yeni dosya, temel alanları yerinde düzenleyip yazma). Sapma: proje geneli varsayılan tema yok (kök arayüz nesnesine tema vermek aynı işi görür). Görsel doğrulandı. 6 test. | (bu commit) |
| **C1.8 bitti** | Kaydırma kutusu, ipucu, metin kutusu (IME), açılır liste, sekmeler, tema; ızgara kapsayıcı zaten vardı. | — |
| C1.9 Yol bulma v2 | ✅ `Navigation::Grid` taşınabilir engel sayacı (`addDynamicBlock`; statik engellerden ayrı, `walkable` ikisine bakar). `NavigationObstacleComponent` (dikdörtgen ya da daire, ölçekle; etkin): `updateObstacles` yalnız şekli değişen engellerin eski hücrelerini bırakıp yenilerini kapatır, ızgara yeniden kurulunca (`NavigationState::serial`) hepsi yeniden işlenir; değişiklik olunca yolu kapalı hücreden geçen ajan yeniden yol arar, ulaşamayan ajan yeniden dener. Yerel kaçınma `avoidVelocity` (örneklemeli RVO: istenen hız + 16 yön × 2 hız + dur; ceza = sapma + ağırlık/çarpışma zamanı, karşılıklı bağıl hız, sağdan geçme eğilimi) → ajanda `avoidance/radius`, son hız `velocity`; yerçekimli karakterde kapalı. Inspector kartları, seçili engelin alanı sahnede. Sapma: navmesh çokgenleri yapılmadı (plan "ileride" diyordu). 11 test (kaçınmasız 0 px, kaçınmalı 24,2 px). | (bu commit) |
| C1.10a Y-sıra, ışık maskesi, 32 ışık | ✅ `SceneSettings::ySortLayers` (bit maskesi) + `SpriteComponent::sortOffset`: işaretli katmanın kovası dünya y'sine göre (büyük y önce) kararlı sıralanır. `Light2DComponent::layerMask` → `Lighting2D::Light/Frame::masks`; `uniformsForLayer` katmanı her ışık aydınlatıyorsa karenin uniform'larını, değilse süzülmüş kopyayı verir (gölge satırları aynı); SceneRenderer katman başında ayarlar. `RHI::kMaxLights` 16 → 32 (batch.frag/SPIR-V yeniden üretildi, GL `u_Lighting[98]`, Metal ve kullanıcı shader şablonu `lights[96]`); `tools/rhi_parity.sh` 3 arka uç × 5 sahne eşit. Inspector: katman maskesi düzenleyicisi (16 düğme), sıralama noktası, sahne "Y sıralı katmanlar". Görsel doğrulandı. 5 yeni test + eski 16 ışık testleri güncellendi. | (bu commit) |
| C1.10b Tuval katmanı | ✅ `CanvasLayerComponent` (sıra, kamerayla kay): dünya geçişi tuval kökünü ve altını atlar (kök öğeler, ağaç gezintisi, metinler), efektlerden sonra arayüzden önce katman sırasıyla kendi geçişinde çizilir: kök dönüşümünden DFS ile dünya dönüşümleri, öğe katmanı + ağaç sırası, ekran piksel uzayı (`ortho(0,w,0,h)`) ya da kamera VP'si; editörde harici VP (içerik dünya kökeninde). Sprite (malzeme, örnekleme, aynalama, döşeme), çokgen, çizgi, metin; ışıksız. Sapma: tuval altındaki tilemap ve parçacıklar dünya geçişinde kalır; arka plan (negatif sıra) katmanı yok (ekrana sabit arka plan Parallax 0 ile). Görsel doğrulandı. 1 test. | (bu commit) |
| C1.10c Path2D | ✅ `Scene/Components/PathComponents.h` (`Path2DComponent`: noktalar, kapalı, yumuşak; `PathFollow2DComponent`: ilerleme, hız, Loop/PingPong/Stop, yöne dön, kayma, path adı), `Scene/PathMath` (bake: Catmull-Rom 16 parça, uzunluk tablosu, değişiklik özeti; sample). `Systems/PathFollow`: "paths" sistemi fizikten önce (kinematik platform taşır; sistem sayısı 19), ebeveynin yolu yerel uzayda, adla seçilen yol dünya uzayında (önbellekli), hız 0 iken script/animasyon (`path.progress`) sürer. Yansıma kaydı, Inspector kartları, sahnede yol + yön oku + takipçi baklavası, "Hareketli platform" şablonu (golden güncellendi). Eğri editörü C3.3'te. Görsel doğrulandı (düzenleme + oynatma). 10 test. | e0efd1c + (bu commit) |
| C1.10d Alt görüntü | ✅ `SubViewportComponent` (RenderComponents.h; genişlik/yükseklik, kamera adı ya da konum + zoom, Always/Once/Disabled, arka plan sahne/saydam/renk, efektler, arayüz; kopyalanmayan çalışma zamanı yuvası) + yansıma. `SceneRender/SubViewports`: SceneRenderer başında `renderAll` (hedef bağla, temizle, `SceneRenderer::render` iç içe değil, önceki hedef geri), `bindDisplays` (sprite/çokgen/arayüz resmi). `AssetManager` sanal dokuları (`isVirtualPath`, "şema:ad"; Windows sürücü yolu değil): materyal dokuları da çözer, sahibi kaldırır. Geri besleme koruması tek noktada: `Renderer2D::setFeedbackGuard` → `getTextureSlot` hedefin dokusu yerine 1×1 saydam (sprite, çokgen, tilemap, materyal, normal map). `Options::drawUI/subViewports`. Editör: kart + canlı önizleme, bakış çerçevesi, "Mini harita" şablonu, `_FOCUS=add-menu`. `wip/subviewport` dalından yeniden yazıldı (dal silinmedi). rhi_parity "viewport" sahnesi 3 arka uçta eşit. Ayrıca "Ekle" menüsü sayıları `std::size` (C1.8 şablonları ve Hareketli platform görünmüyordu). 5 test. | (bu commit) |
| C1.11 Girdi | ✅ `InputMap`: `Device`, `sameBinding`, `bindingsFor`, `rebind` (aynı aygıttaki yuvayı değiştirir, tuşu diğer eylemlerden kaldırır), `setDefaults/resetToDefaults/resetAction/isDefault`, `revision`, `overridesToJson/applyOverrides`; oturum varsayılanları da geri yükler. `Scene/PlayerInput`: kayıt klasöründe `player.input.json` (yalnız farklı eylemler; fark yoksa silinir), `Application` açılışta begin + her kare flush, `GameSession` oturum kapsamı. `Input`: dokunma (`Touch`, `touchCount/touch/getGameTouch`; trackpad sayılmaz, bilinmeyen cihaz kimliğinde SDL'ye sorulmaz), `pressedBinding` (tuş, kol düğmesi, eksen kenarı, isteğe bağlı fare), `setVirtualAction` (kenarlar dahil). `UIButtonComponent::action` (ekran düğmesi, çoklu parmak; UI State bıraktığı eylemleri temizler) + yansıma + Inspector. 9 test. | (bu commit) |
| C1.12 Kayıt v2 | ✅ `GameData`: `setVersion/version/loadedVersion/saveVersion(yuva)` (kayda "version"; biçim 1 kaldı), `addBeforeSave` kancası, `generation()` (load/clear/oturumda artar). `PersistComponent` (Scene/Components/SaveComponents.h: id ya da ağaç yolu, konum, virgüllü bileşen listesi, removal) + yansıma + Inspector (bileşen onay kutuları). `Systems/Persist`: "persist" sistemi "states"ten hemen sonra (script'lerden önce; sistem sayısı 20), `PersistService` (SceneService): oyunda yok edileni `{"removed":true}` yazar, `onSceneClosing`'de (yeni SceneService kancası; script'ler kapanmadan) kalanları yazar, `captureAll` GameData::save öncesi; generation değiştiyse eski durum yazılmaz. Değerler GameData'da `persist:<sahne>/<kimlik>` dizgeleri (oturum/kayıt/temizleme kendiliğinden). Script: canlı değerler ScriptProperties::reader ile okunur, geri yüklemede bileşen değiştirilmez (applier). Genel bileşenler `SceneJson::writeFields/readFields` (readFields artık var olan bileşenin üstüne okur). Sınır: spawn edilen nesneler. 6 test. | (bu commit) |
| C2.1 Çoklu seçim | ✅ `Editor/App/Selection` (birincil = `m_selected`; `sync` listede olmayan birincilde tekli seçime iner, elle boşaltmada temizler, silinen birincilde kalana geçer, sahne/kayıt defteri değişince sıfırlanır; `toggle/add/set/clear/roots`). Hiyerarşi: Ctrl/⌘ tık, Shift aralık (geçen karenin satır sırası), çoklu çoğalt/sil. Sahne: Shift/⌘ tık, boş alandan kutu seçimi (`Picking::pickBox`), seçili nesneye tık + sürükle toplu taşır (sürüklenmeyen tık tekli yapar), gizmo değişimi diğer köklere birincil pivotu etrafında; bütün seçililer çerçeveli. Inspector `drawMulti`: etkin/görünür (karışık onay kutusu), dönüşüm eksen başına, hepsinde olan bileşenlerin yansıma alanları (`reflectedField`, `SceneJson::fieldEquals/copyField`, Türkçe etiket tablosu), "yalnız bazılarında" listesi. `EditorApp::duplicateSelected/deleteSelected` çoklu. Kanca: `_SELECT="A|B"`. 5 test. | (bu commit) |
| C2.2 Pano | ✅ `SceneSerializer::copyEntities/isClipboardText/pasteEntities` (`{"myengine":"clipboard","version":1,"entities":[...]}`; kökler dünya dönüşümüyle, alt ağaç ve prefab örnekleri dahil; yapıştırmada adlar benzersiz, ikinci ana kamera kapatılır, `addEntityTransactional` ile). Eylemler `edit.copy/cut/paste` (Ctrl/⌘+C/X/V, yazı yazarken çalışmaz), Düzen menüsü ve sağ tık; seçilinin kardeşi olarak yapıştırır, boş alanda "Buraya yapıştır". 2 test. | (bu commit) |
| C2.3 Sahne sekmeleri | ✅ `Editor/Document/SceneTabs.cpp`: etkin sekmenin durumu EditorApp üyelerinde (m_editScene/m_scenePath/m_history/m_dirty/m_selected/m_selection/m_camPos/m_zoom), diğerleri `m_tabs`'ta (`SceneTab`); `stashActiveTab/restoreSceneTab` takas. `requestOpenScene` → `openSceneTab` (açıksa geçer; değişmemiş ve diske yazılmamış ilk sahne sekme açtırmaz; açılamazsa yeni sekme geri alınır), yeni sahne ve prefab da sekmede. Kapatma: kirliyse "Kaydet ve kapat / Kaydetmeden kapat / İptal", son sekme boş sahneye döner. `anySceneDirty/saveAllScenes/clearAllAutosaves`: çıkış, pencere kapatma ve proje değişimi bütün sekmeleri denetler; proje değişince `resetSceneTabs`. Sekme çubuğu görünümün üstünde (2+ sekmede; oynarken kapalı), `scene.closeTab` (Ctrl/⌘+W). Kancalar: `_SCENE="A.json|B.json"`, `_FOCUS=tab-N`. Görsel doğrulandı. | (bu commit) |
| C2.4 Arama ve gezinme | ✅ `Editor/Tools/TextSearch` (ImGui'siz: `findAll/nearest/replaceAll`, `fuzzyScore` önce dosya adında + boşluk cezası, `listProjectFiles` gizli/.myengine/build/export atlar, `searchFiles` metin uzantıları). `Editor/Dialogs/QuickOpen.cpp`: Hızlı Aç (Ctrl/⌘+P; sahne/prefab sekmede, metin kod editöründe, diğerleri `AssetPanel::reveal`; `@` sahnedeki nesneyi seçip odaklar), Dosyalarda Ara penceresi (Ctrl/⌘+Shift+F, tıklayınca `openFileAt`). Kod editörü: bul çubuğu (Ctrl/⌘+F; Aa, Sözcük, n/m, Değiştir/Tümünü değiştir), eşleşme vurgusu katmanda, atlamada seçim (`Doc::jumpSelect`) ve arama kutusuna geri odak; satıra git (Ctrl/⌘+G). "Proje dosyalarını göster" kısayolsuz kaldı. Komut paleti zaten eylem kaydından (B10a). Kancalar `_FOCUS=quick-open|find-files|code-find` + `_ADD_FILTER`. 5 test. | d99da2f |
| C2.5 Varlık işlemleri | ✅ `Editor/Tools/AssetRefactor` (ImGui'siz): tırnaklı köke göreli yollar `rewrite` (dosyada tam yol, klasörde yalnız `"klasor/` öneki; çıplak ad eşleşmez), `remap`, `findReferences` (TextSearch metin dosyaları), `move` (hedef var / kendi içine / kök dışı / eksik klasör reddedilir, yalnız harf değişen ad serbest; `.meta` ve `.tileset.json` yan dosyaları taşınır; başvurular taşımadan önce bulunur, sonra yeni yerlerinde atomik yazılır). `NativeFileDialog::moveToTrash` (mac NSFileManager, Win SHFileOperation+FOF_ALLOWUNDO, başka platformda silmez). AssetPanel: yeniden adlandır penceresi (başvuru listesi + "Başvuruları güncelle"), Çöp Sepeti penceresi (yan dosyalar + kırmızı kullanım uyarısı), klasör satırına ve konum çubuğuna sürükle-taşı (`ASSET_DIR` yükü), bilgi şeridi (küçük resim, px, KB, içe aktarma). `Editor/Document/AssetOps.cpp`: oyun sırasında ve açık sahne/kirli belge silinirken ret; etkin ve bekleyen sekmeler serialize→rewrite→deserialize, `EditorHistory::rewriteAll` (kirli/temiz korunur), eski otomatik kayıt silinir, kod editörü `applyAssetMove`/`closeWhere`. Eylemler `asset.rename` (F2), `asset.delete` (Delete; Proje paneli odaktayken `edit.delete` devre dışı). Disk küçük resim önbelleği yapılmadı: küçük resim oyunun yüklediği dokuyu kullanıyor, ayrı önbellek kazanç getirmiyor. Kancalar `_FOCUS=asset-rename|asset-delete` + `_ADD_FILTER`, `_ASSET_MOVE="eski|yeni"`. 12 test. | 6ad47c0 |
| C2.6 Geçmiş paneli | ✅ `Editor/App/HistoryLabel` (ImGui'siz): iki anlık görüntü ad yollarıyla eşlenir ("Bekci/Gorsel", aynı adlı kardeş "#2"); eklenen/silinen alt ağaç tek nesne, aynı ebeveynde tek ekle+sil = yeniden adlandırma, farklı ebeveyn = taşıma, tek nesne = "Ad · Bileşen" (ComponentRegistry adı; Tag "Ad", Groups "Gruplar", Transform "Dönüşüm"), çok nesne aynı bileşen = "N nesne · Bileşen", yoksa sahne ayarları / sıra. `EditorHistory` adımları `Step {snap, label, time, id}`; `jump(index)` hedefi önce kurar sonra yığınları döndürür (undo/redo artık jump ±1), `stepCount/step/currentStep/isSavedStep`; 4 MB üstü sahnede fark çıkarılmaz. `Editor/Panels/HistoryPanel` (Görünüm menüsü, `view.history`, tercihlerde `showHistory`, varsayılan yerleşimde ve eski ini'de ilk açılışta Inspector dock'u), `EditorApp::jumpHistory`. Genel doğrulama kancası `_ACTIONS="id,id,..."` (50. kareden onar kare arayla) ve `_FOCUS=history`. 9 test. | ac5d1f9 |
| C2.7 Izgara ve hizalama | ✅ `Editor/Viewport/Snapping` (ImGui'siz): `align` (taşınan kutunun sol/orta/sağ ve alt/orta/üst çizgileri hedef kutuların aynı çizgilerine ve kendi eksenindeki kılavuzlara eşik içinde; eksen başına en yakını, eşitlikte ilki), `bounds` (döndürülmüş dikdörtgenin AABB'si), `rulerStep` (1-2-5 × 10^n), `rulerLabel`. `Editor/Viewport/Guides.cpp`: üst/sol 18 px cetvel (çentikler, sol cetvelde alt alta yazı, imleç ve kılavuz işaretleri), cetvelden sürükle → kılavuz (kenetleme açıksa adıma), kılavuzu taşı, cetvele/dışarı bırak → sil, `.myengine/guides.json` (sahne yolu → dikey/yatay; kaydedilmemiş sahnede oturumluk), `guideInput` sahne seçiminden önce çalışır. Serbest sürüklemede `selectionBox` + `alignDrag` (görünür alandaki gizli/ekran-uzayı olmayan, seçimin alt ağacı dışındaki nesneler; eşik 7 px) → pembe hiza çizgileri. Araç kutusu cetvel kadar içeri. Tercihler: `snap/snapMove/snapAngle/showGrid/showRulers/snapObjects` (değişince yazılır). Görünüm listesinde "Cetvel ve kılavuzlar", "Kılavuzları temizle"; kenetleme listesinde "Nesnelere ve kılavuzlara hizala". Gizmo ile taşımada hizalama yok (yalnız serbest sürükleme). Kanca `_GUIDES="v:0,h:-64"`. 5 test. | 48a3841 |
| C2.8 Canlı hata ayıklayıcı | ✅ `Platform/Socket` (`LocalSocket`: yalnız 127.0.0.1, engellemesiz; BSD/Winsock, SO_NOSIGPIPE, TCP_NODELAY; Windows `ws2_32`), `Runtime/DebugLink` (satır başına JSON, 4 MB kuyruk sınırı aşılınca atar, kopan bağlantıda gelmiş satırlar yine okunur), `Runtime/DebugServer` (oyun ucu: `--debug-port` ile `GameRuntime` bağlanır; ağaç değiştikçe 2 Hz `[id,ebeveyn,ad,bayrak]`, izlenen nesne 5 Hz `SceneSerializer::entityComponents`, performans 2 Hz (FPS, ms, önceki karenin çizimi, nesne, sistem süreleri), günlük `Log::setSink` kuyruğu; `watch/set/pause/tree` komutları, `set` = `SceneSerializer::applyComponent` (Tag adı, Transform, özel kancasız yansımalı bileşenler; diğerleri nedeniyle reddedilir)). `Editor/Play/DebugClient` (dinler, yeni bağlantıda durumu sıfırlar, bozuk mesajı atlar), `Editor/Panels/RemoteGamePanel` "Canlı Oyun" (ağaç + JSON'dan genel alan düzenleyici, Duraklat, sistem süreleri, "Hata ayıklayıcıyı iliştir": mac osascript→Terminal `lldb -p`, Win `vsjitdebugger -p`, komut panoya). "Ayrı pencerede oyna" oyunu `--debug-port` ile ve editörün otomasyon değişkenleri süzülmüş ortamla (`Process::currentEnvironment`) başlatır; günlük Konsol'a `[oyun]`. `Process::currentId`. Dock: Konsol'un yanı. Kanca `_REMOTE_SELECT`. Uçtan uca 11 test (aynı süreçte gerçek soket). Windows'ta henüz denenmedi (CI işi push onayı bekliyor). | 01e302a |
| C2.9 Profiler v2 | ✅ Sistem başına süre B6'dan beri vardı. `GraphicsDevice::resourceStats` (taban sınıfta `trackTexture/untrackTexture/moveTextureTracking/trackTarget/untrackTarget`; GL `specifyTexture`, Metal/Vulkan `createTexture` + `replaceTexture` taşıma, hedeflerin renk dokusu ayrıca sayılmaz; RGBA8 ×4/3 mipmap, RGBA16F 8 B/px). GPU süresi: GL 4 yuvalı `GL_TIME_ELAPSED` halkası (hazır olan okunur, beklenmez), Vulkan yuva başına 2 zaman damgası (fence sonrası `vkGetQueryPoolResults`, `timestampValidBits` maskesi, `timestampPeriod`), Metal'de zaten vardı. `AssetManager::textureList` (büyükten küçüğe). Profiler'da GPU grafiği ve Bellek bölümü (yarım saniyede bir). Doğrulama: üç arka uçta GPU 3.5/4.2/6.4 ms, doku 15–16 · 12 MB, hedef 30 · 121 MB ve 600 karede sabit (sızıntı yok); `rhi_parity` 3 arka uç eşit. | a29f3a2 |
| C2.10 Düzenleyiciler | ✅ a) Kısayol düzenleyici (de8b537): `EditorActions::captureDefaults/editable/setShortcut` (çakışan birleşim öbür eylemden alınır, davranış bayrağı varsayılandan), `clearShortcuts/resetShortcuts/isDefault`, `overridesToJson/applyOverrides` (tuş adıyla), `setCapturing`; Ayarlar > Kısayollar sayfası (gruplu, ara, Değiştir/Kaldır/Sıfırla, Esc vazgeç ve pencereyi kapatmaz), `shortcuts.json`, `view.shortcuts`. b) Çeviri tablosu (c78a630): `Localization::parseCsv` herkese açık + `writeCsv`; `Editor/Panels/TranslationTablePanel` (CSV'ye çift tık / sağ tık "Tablo olarak düzenle"; düzenlenebilir başlık, boş hücre vurgusu, dil başına eksik, + Anahtar/+ Dil/×, kapatırken ve çıkışta soru). c) Özel tema: `EditorTheme::Id::Custom`, `basePalette`/`derive`/`palette`, `g_customBase`; `Editor/Panels/ThemeEditorPanel` (hazır temadan başla, 12 renk + degrade + açık tema, canlı), `custom_theme.json`, `view.themeEditor`, tema menüsü. Kancalar `_FOCUS=settings-shortcuts|table|theme-editor`. 6 test. | 09eac73 |
| C2.11 Shader galerisi | ✅ `Editor/Content/ShaderGallery` (13 efekt editöre gömülü, Son Fener'in genel efektlerinden; kategori, açıklama, `noise` bayrağı), `install` (aynı içerik → aynı dosya, düzenlenmiş dosyaya dokunmaz → `_2`; gürültü isteyene `shaders/gurultu.png`), `noiseTexture` (4 oktav döşenebilir değer gürültüsü, `ScreenCapture::writePNG`). Inspector Shader Materyali kartı: "Hazır efekt..." (boş materyalde vurgulu) → kategorili kart galerisi; uniform satır sonu `//` yorumu ipucunda (`uniformNotes`, derleme sürümüyle önbellek); "Tümünü varsayılana döndür". Kanca `_FOCUS=shader-gallery`. 3 test (13 efekt derlenir). | 9f89caa |
| C2.12 Proje güven sorusu | ✅ `Editor/Project/ProjectTrust` (ImGui'siz): ayar klasöründe `trusted_projects.json`, kanonik yol anahtarı (Windows küçük harf), dosya ilk kez oluşurken son projeler güvenilir (taşıma), bozuk liste hiçbir şeye güvenmez, `hasCode` (Scripts/ kaynağı ya da `.myengine/build`). Proje kökü değişiminde (`onRootChangeRequested`) güvenilmeyen kodlu proje → "Bu projeye güveniyor musun?" (Güven ve aç / Kısıtlı modda aç / Vazgeç; Proje Yöneticisi'nin üstünde de çizilir). Şablondan oluşturulan (`ProjectManagerPanel::onCreated`), `MYENGINE_PROJECT` ile verilen ve kodsuz proje sorulmaz. Kısıtlı mod: `switchScriptProject` projeyi izlemez/derlemez/hazır modülü yüklemez, sözdizimi denetimi kapalı; Oynat, ayrı pencere, dışa aktarma ve yeniden derleme kapalı (`refuseRestricted`), başlık altında şerit + "Bu projeye güven"; `project.trust`/`project.untrust` eylemleri (Dosya menüsü). Düzeltme: proje değişiminde süren derleme modül bırakılmadan önce beklenir (eskiden eski projenin modülü yeni projede kalabiliyordu). Windows `/bigobj` (C1128). Kancalar `_OPEN_PROJECT`, `_TRUST_ANSWER`, `_UNTRUSTED`. 7 test. | bd18e36 |
| C3.1 Tileset v2 (karo ayarları) | ✅ Terrain/autotile ile çizgi/dikdörtgen/dolgu araçları C0-1'den hazırdı; çoklu katman = birden çok Tilemap nesnesi (Godot 4.3 TileMapLayer gibi). Yeni: `Autotile::TileInfo` (`shape`: Full/None/OneWay/HalfTop/HalfBottom/SlopeRight/SlopeLeft, `shadow`, `frames`+`fps`, `props`) `.tileset.json` "tiles" bölümünde (format 1 kalır, yalnız farklılar yazılır, `prune`). `buildColliders`: dolu karolar greedy, tek yönlü (üst ¼, `oneWay`) ve yarımlar satır boyunca, rampalar hücre başına `PolygonCollider` üçgeni. Animasyon: `FrameMap` ile karo → kare (shader TIME saati), parça özeti çizilen kareden → yalnız animasyonlu parçalar yeniden kurulur. `LightGather`: gölgesiz karolar dış hatta girmez. `Navigation` (fizik kapalı): `blocks()`. Script: `Autotile::tileInfo/tileProperty/tileNumber`. Tile Paleti: "Karo ayarları" bölümü (şekil önizlemeli liste, gölge, kare sayısı/hız, özellik satırları), palette işaretler, palet yüksekliği sınırlı. TiledImporter: karo animasyonları (ortalama hız), özellikler, `shape`/`shadow`. 5 test. | a30db0c |
| C3.2 Animasyon durum makinesi | ✅ `AnimationTreeComponent` (params Bool/Float/Trigger, states: animasyon ya da 1D karışım noktaları, hız, grafik konumu; transitions: from (-1 = herhangi), to, koşullar, `atEnd`, `fade`), sahnede geçişler durum adıyla ("*"). `Systems/AnimationTree`: `update` script'lerden sonra (geçiş, tetik tüketimi, kullanılmayan tetik kare sonunda kapanır, karışımda asıl nokta aynı orandan sürer, durum hızı → `AnimationPlayer::speed` / `SpriteAnimation::speedScale`), `blend` Animation'dan sonra (çapraz geçişte çıkılan klip + 1D karışımın üst noktası `mixClip` ile ağırlıklı; bool/int yarıda atlar). `AnimationStateChanged` olayı. Pipeline: `animation_tree`, `animation_tree.blend` (sıra testi güncellendi). Script: `setAnimParam/setAnimFlag/fireAnimTrigger/animParam/animState/travelAnimState/onAnimationState`. Editör: `AnimationTreePanel` ("Durum Makinesi", merkez dock): parametre listesi (oynarken canlı), durum/geçiş ayarları, grafik (sürükle, tutamaçtan geçiş, Herhangi durum kutusu, çift yönlü çift kaydırma, tekerlek yakınlaştırma, sığdırarak ortalama, oynarken vurgu); Inspector kartı; eklerken animasyonlardan durumlar. Kanca `_FOCUS=animtree[:sN|:tN]`. Windows düzeltmeleri: CRLF arama parçası, galeri testi platform arka ucu. 9 test. | 7d119f7 |
| C3.3 Path2D eğri editörü | ✅ `Path2DComponent::handles` (nokta başına giriş xy + çıkış zw; doluysa kübik Bezier, `smooth`'a bakılmaz; tutamaçsız segment düz), sahnede "handles" yalnız varsa. `PathMath`: `segmentCount/segmentPoint/nearestOnPath/insertPoint` (Bezier'de de Casteljau: eğri aynı kalır)/`removePoint/ensureHandles` (yumuşak yolda Catmull-Rom teğeti /6 → birebir aynı şekil)/`smoothPoint/cornerPoint`. Editör: `Editor/Viewport/PointEditing.cpp` — Path2D, Polygon2D, PolygonCollider, LightOccluder2D, ChainCollider, Line2D noktaları sahnede: sürükle (kenetleme), çift tık ekle, sağ tık menüsü (sil, yumuşat, köşe), Delete seçili noktayı siler (`edit.delete` önce noktaya bakar), Alt+sürükle tutamaç çeker, tutamaç sürükleme karşısını hizalar (Alt bağımsız). Gizmo'dan önce girdi alır. Inspector Yol kartında tutamaç düğmeleri. Kanca `_POINT=N`. 7 test. | 5da8ec0 |
| C3.4a Sprite sayfası dilimleyici | ✅ `SpriteAnimationComponent::margin/spacing` (px, ifNotDefault) + çalışma zamanı `sheetSize`; `frameUV` boşluklu sayfada piksel dikdörtgeninden (boşluksuzda eski formül birebir); `SpriteAnimationSystem::syncSheetSize` (sistem, `sprite.frame` izi, editör önizlemesi, Inspector ızgarası). `Editor/Content/SpriteSheet` (ImGui'siz): `load` (global stbi çevirmesini değiştirmeden), `cellSize/cellRect/fromCellSize`, `detect` (saydam şeritler: eşit şerit → kare+aralık+boşluk, değilse merkez adımı), `cellEmpty`, `rowClips`. `SpriteSlicerPanel` (yüzer pencere): damalı zeminde sayfa + ızgara, boş kareler koyu, seçim sırası numaralı, Shift aralık; Izgara (sütun×satır / kare boyu, boşluk, aralık, Otomatik bul), Klipler (seçimden klip, her satır klip, listeden düzenle/sil), önizleme, Uygula (seçili nesne ya da yeni nesne). Girişler: Proje paneli sağ tık, Inspector "Dilimleyici...". `portableProjectPath` ortak yardımcıya taşındı. Kanca `_SLICE=<görsel>`. 5 test. | effb99f |
| C3.4b Dışa aktarmada sprite atlası | ✅ `Renderer2D::createTextureView/textureView/remapToRegion`: görünüm 1×1 yer tutucu tanıtıcıdır, 4 sprite çiziminde atlas dokusu + bölge UV'sine çözülür (mesh/kalıcı tamponda bir kez uyarı). `AssetManager::loadAtlas/inAtlas/clearAtlas` (manifest `pages[{path,width,height,import}]`, `sprites{yol:{page,rect}}`; sayfa ilk kullanımda yüklenir; `getTextureSize` görünümde bölge boyu; ön yükleme atlas yollarını atlar). `GameLauncher` dışa aktarılan oyunda `atlas/atlas.json` okur. `Editor/Tools/AtlasBuilder`: `pack` (raf, 2048 sayfa, 4 px pay), `eligible` (sahne/prefab JSON ağacında yalnız düz `Sprite.texturePath`; başka JSON anahtarında, metin dosyalarında ya da `Scripts/` altında adı geçen, ≤512 px olmayan elenir), `build` (içe aktarma ayarına göre gruplar, kenar uzatma, PNG + manifest). `ExportOptions::atlas` (varsayılan açık) + `ExportReport::atlasSprites/atlasPages`, pencerede kutucuk, `--no-atlas`. Düzeltme: `SceneRenderer::textureSizeOf` görünüm boyunu okur (9 dilim). Son Fener: 17 görsel tek sayfa; Level2 ekran görüntüsü atlassız sürümle %0,14 fark. 15 test. | 465ade0 |
| C4 Oyun penceresinin simgesi | ✅ `AppConfig::icon` (paketten ya da diskten PNG) → `EngineContext::applyIcon` (`Renderer2D::decodeImageFile`, üst satır önce RGBA) → `Window::setIcon` (`SDL_SetWindowIcon`; macOS'ta Dock simgesi de). Dışa aktarma ikon PNG'sini pakete ayrı `game_icon.png` girdisi olarak koyar (atlas onu etkilemez), `game_boot.json` `"icon"`; `--project` ile açılan oyun (Ayrı pencerede oyna) `game.icon`'u kullanır. Son Fener: `tools/sonfener/gen_art.py` `app_icon()` → `art/icon.png` (256 px), `project.json` `game.icon`. 2 test. | aaf6863 |
| C5 Kalite ve altyapı | ✅ **C5.5 çökme işleyicisi** `Platform/CrashHandler` (sinyal güvenli sabit tamponlar; macOS: SIGSEGV/BUS/ILL/FPE/ABRT, `sigaltstack` ile yığın taşması, `backtrace_symbols_fd`, `_exit(128+sig)`; Windows: `SetUnhandledExceptionFilter` + StackWalk64/dbghelp satır bilgisi, SIGABRT, `SetThreadStackGuarantee`; `set_terminate` istisna metnini yazar; sanitizer'lı derlemede kurulmaz). Editör `crash.log`, dışa aktarılan oyun `<günlük>/crash.log`, `--project` oyunu `play_crash.log`; editör ve oyun pencereyle haber verir. Test: alt süreç segv/abort/throw ile çöker, rapor denetlenir. **C5.3 test düzeni** `tests/TestHarness.h` (CHECK, section, finish, Init = tamponsuz çıktı + çökme raporu), 8 test programı geçti; editör testleri `test_scene_correctness`'tan `tests/test_editor.cpp`'ye (`editor_tools`, 106). **C5.1 sanitizer** `mac-asan` ön ayarı (configure/build/test; ASAN_OPTIONS/UBSAN_OPTIONS halt_on_error) + `tools/sanitize.sh`; bütün ctest temiz. **C5.2 fuzz** `tests/fuzz/` sahne JSON'u (okunur, bir kare çalışır, yazılır, yeniden okunur), game.pak (her girdi okunur), project.json; libFuzzer giriş noktası + `FuzzDriver.cpp` (bayt mutasyonları + JSON ağacında bozma, deterministik tohum, `--keep-last/--repro`), `MYENGINE_LIBFUZZER`; ctest `fuzz_scene|pak|project` 3000'er girdi. Bulgular (UBSan): `Navigation::buildGrid` ve `Grid::cellAt/lineOfSight`'ta sınır dışı float→int → doyuran çeviri; `AssetManager::loadFont` dev font boyu (`(int)size` anahtarı, dev atlas) → 1..512 px; `ParticleSystem::update` dev yayma hızı (birikim int'e çevrilmeden havuzla sınırlanır); `SpriteAnimationSystem` sütun × satır int taşması (64 bit). Çöken girdiler `tests/fuzz/corpus/scene/` (ctest her koşuda dener). `Log::setConsole`. **C5.4 API belgesi** `tools/make_api_doc.py` → `docs/API.md` (Script, Input, InputMap, Entity, SceneManager, GameData, Settings, olay/zamanlayıcı/tween, fizik sorguları, ses, Random, Math, Localization; ~500 bildirim yorumlarıyla) + sürüm/kararlılık politikası; ctest `api_doc` (--check). | e27d739 |
| Faz C sonu: sürüm 5.1.0 | ✅ CMake 5.1.0, README/MİMARİ başlıkları, CHANGELOG v5.1 başlığı, Son Fener `engineVersion`. Tam kontrol: ctest 14/14, ASan/UBSan altında bütün testler ve 3 tur fuzz (son tur 42 bin girdi temiz). | 6017953 |
| D Bitirme belgesi | ✅ `docs/BITIRME.md` (19 bölüm + 3 ek, ~13 bin kelime: her özelliğin mekanizması; kaynak bu tablodaki yapılanlar, MIMARI, SON_FENER, CHANGELOG; belirsiz mekanizmalar koddan doğrulandı: karakter gövdesi düzlem çözücüsü, efekt zinciri sınırı 4, malzeme sürüm sayacı). `docs/BITIRME.docx`: `tools/md_to_docx.py` (stdlib OOXML; kapak + Son Fener görseli `docs/img/sonfener_mabet.jpg`, Word içindekiler alanı, ana bölüm yeni sayfada, sayfa numarası, Times New Roman 12 / 1,5 satır / 2,5 cm; `--no-cover` önizleme), Quick Look ile görsel denetlendi. `docs/SUNUM_VE_DEMO.md`: 10 dk'lık 11 slayt (ne söylenir), 3:30'luk video çekim listesi (adımlar editörde ve oyunda denendi: sıfırdan sahne + oyuncu prefab'ı, beetle.png dilimleme, hot reload satırı derlendi), jüri soruları. Kalan: Windows paketi (push + `windows.yml paket=true`, kullanıcı onayı). | (bu commit) |

**Test temposu (kullanıcı kararı, 2026-10-17):** adım içinde yalnız ana hatalar için az sayıda
test yazılır ve yalnız ilgili test ikilisi derlenip çalıştırılır. TAM KONTROL her faz sonunda:
bütün ctest grupları (`ctest --test-dir build/mac-debug`, 6 grup), çizim değiştiyse
`tools/rhi_parity.sh`, editör ekran görüntüleri, dışa aktarma uçtan uca.

### A1/A2'de yapılanların özeti (kodda nerede)
- `Physics/PhysicsWorld.cpp`: `syncBodiesBeforeStep` (Transform↔gövde iki yönlü:
  `RigidBodyComponent::runtimeSyncedPose`; kinematik `b2Body_SetTargetTransform` ile
  adımlara bölünerek sürülür, `drivenByTransform`), `refreshShapes` (çarpıştırıcı
  `runtimeShapeKey/runtimeMaterialKey`), `applyBodyConfig` (`runtimeConfig`),
  `refreshJoints` (`runtimeRebuildKey/MotorKey/RestLength/Connected`), kuvvet
  biriktirme (`pendingForce/forceWritten/forceStale`, `Physics::applyForce`),
  `buildShapes(onlyMissing)` (canlı gövdeye şekil ekleme), NaN koruması,
  işaretli ölçekle ofset (`ShapeSpace`). `PhysicsQuery.cpp`: `b2World_OverlapShape`.
- `Scene/Scene.cpp`: `startPendingScripts()` fizikten önce, `startScript` +
  `NativeScriptComponent::startFailed`, `listenCollisions/unlistenCollisions/
  dispatchCollision` (nesne başı), `m_destroySet`, ctor'da Tag/Transform havuzu önce
  (EnTT havuzları TERS sırayla siler!), `destroyEntity` script onDestroy'u önce çalıştırır.
- `Core/Signal.h` kopyasız emit; `Scene/Timers.cpp` every() telafisi (≤8);
  `SceneManager` `TeardownScope/rejectDuringTeardown/popAndDestroy/activateTop`;
  `RuntimeScene::activate()` (müzik); `Script::spawn` script'i hemen başlatır;
  `Hierarchy::onRelationshipDestroyed` çocuğu yerinde bırakır; parçacık `hasEmitted`.

### A3'te yapılanlar (kodda nerede)
- `Core/InputMap`: `Snapshot`, `snapshot()`, `restore()`.
- `Core/Random.cpp`: üreteç satır dışı (`detail::engine()`), `Random::reseed()`.
- `Audio/AudioEngine`: bütün tek seferlik sesler `s_oneShots`'ta (`OneShot::pausedBySystem`);
  `stopAllSounds()`, `setPaused()/isPaused()` (yalnız çalanları dondurur);
  `AudioSource::pause/resume/isPaused`; donmuş kaynak `isPlaying` için çalıyor sayılır.
- `Scene::setCovered/isCovered` (`m_coverPaused`); `SceneManager::pushOnTop`,
  `popAndDestroy(reveal)` (Clear/LoadFile/Replace örtüyü kaldırmaz).
- `SceneManager` fabrikaları modül kimliğiyle (`FactoryEntry`), `unregisterModule`,
  `hasScene`; `ScriptRegistry::addModuleUnloadHook` (modül kodu kapanmadan önce çağrılır).
- `Editor/PlaySession.{h,cpp}`: `EditorApp::m_playSession` Oynat'ta kurulur, Durdur'da
  sahnelerden SONRA yıkılır; duraklatma `m_playSession->setPaused(m_scenePaused)`.

### B2'de yapılanlar
- CMake: `Editor/**/*.cpp` (+ Apple'da `NativeFileDialogMac.mm`, Metal'de `ImGuiBackendMetal.mm`)
  → `myengine_editor` STATIC. `MyEngineRuntime` artık `myengine_imgui`'ye bağlı değil.
- macOS script host'ta editör runtime'ı `$<COMPILE_ONLY:MyEngineRuntime>` ile alır (son hedefler
  runtime'ı WHOLE_ARCHIVE bağlar; CMake aynı kütüphanenin iki biçimde bağlanmasını reddeder).
  Bu yüzden macOS script host koşulu CMake ≥3.27 oldu. Diğer platformlarda düz PUBLIC bağ.
- Editör kendi `MYENGINE_VERSION`, uyarı bayrakları ve Release IPO'sunu alır.
- `MyEngine` (MYENGINE_BUILD_EDITOR açıksa) ve Editor başlığı kullanan testler (engine_core,
  game_exporter, script_builder, baseline, scene_correctness) `myengine_editor`'a bağlanır.
- Sonuç (Debug): player'da 0 ImGui sembolü (önce 1311), 0 editör sembolü; script SDK'sının
  `system` yollarında artık imgui yok. Dışa aktarılan oyun açılıp 11 script'i yükledi.
  Release: player 8,557,792 → 6,309,728 B (−%26), editör 8,582,904 B (1303 ImGui sembolü).
- Ek düzeltme: macOS "Yeniden Aç / Yeniden Açma" sorusu (kullanıcı bildirdi). AppKit'in pencere
  geri yüklemesi `Core/Window.cpp`'de SDL_Init'ten önce `ApplePersistenceIgnoreState` ile kapatılır
  (SDL aynı ayarı ancak açılıştan sonra kaydediyordu).
- Windows: editör artık MyEngineCore.dll'i dışarıdan kullanır; statik verili sınıflar MYENGINE_API'li,
  başlıklarda dışa açık global yok (denetlendi). Doğrulama Windows test işinde (push gerektirir).

### B4'te yapılanlar
- `tools/check_player.py` → ctest `game_purity` (macOS/Linux script host): player'da `nm` ile
  imgui/EditorApp/InspectorPanel/ScriptBuilder/GameExporter sembolü yok; `make_script_sdk.py`
  geliştirme SDK'sını `build/<ağaç>/sdk_check`'e paketler ve Editor/ ya da imgui klasörü olmamalı.
- `tools/make_script_sdk.py`: Windows yedek yolunda (clang yok) `ThirdParty/imgui` artık kopyalanmıyor;
  editör/ImGui başlığı kopyalanacak olursa betik hata verir.
- Ölçüm (`docs/TABAN_CIZGILERI.md`, mac-release): player 6,309,728 B, dışa aktarılan platformer
  10 MB / zip 5,4 MB (B0: 12 MB / 6,1 MB). README "Oyunu dışa aktarma" ve CHANGELOG v5.0 notu.
- Proje klasörü temizliği (kullanıcı isteği): eski ASan ağaçları, build/tmp, B2 sonrası bayat editör
  nesneleri ve .DS_Store silindi (3,2 GB → 1,6 GB).

### A9'da yapılanlar
- A9.1 `SpriteAnimationComponent::frameUV` (Components.h): satır üstten; Scene.cpp, AnimationSystem.cpp
  (`sprite.frame` izi) ve EditorApp önizlemesi bunu kullanır.
- A9.2 SceneSerializer `sameName` (44 karşılaştırma + eğri adı), `SceneSerializer::lastError()`;
  editör "Açılamadı / yüklenemedi / okunamadı" mesajlarına nedeni ekler.
- A9.3 `Script::boundsOf`: daire/kapsül/çokgen sınır kutusu.
- A9.4 `SceneManager::requestQuit/consumeQuitRequest`, `Application::onQuitRequested` (varsayılan quit;
  EditorApp oynatmayı durdurur), `Script::quitGame()`. Son Fener menüsündeki Çıkış artık editörde de görünür.
- A9.5 SceneRenderer `drawLayer`: aralık dışı katman değeri başına bir uyarı.
- A9.6 Ölçüldü: kinematik↔kinematik katı temas 0, tetik 1 → Script.h ve README'ye not, test.

### B5'te yapılanlar
- 135 dosya `git mv` ile `Engine/<Katman>/` altına (eşleme betiği: yalnız taşıma + include yolu düzeltme,
  mantık değişmedi). Include kökü `Engine/`: `"Core/Log.h"` gibi yollar aynı; değişenler
  `Platform/` (Window, Input, InputMap, Process, PlatformPaths, AppConfig), `RHI/`, `SceneRender/`
  (SceneRenderer, TilemapRenderer, UIRenderer, Parallax, DebugDraw), `Gameplay/` (Script*), `Runtime/`
  (Application, SceneManager, RuntimeScene), `Scene/Components/` (ECS bileşen başlıkları),
  `Scene/Import/TiledImporter`. Kökte yalnız `Engine/ Editor/ main.cpp Assets/fonts templates/ …` kaldı.
- Yönlendiriciler (5.x boyunca, kullanıcı script'leri için): `ECS/Script.h`, `ECS/Components.h`,
  `Core/Input.h`, `Scene/SceneManager.h`. KitchenSink (SDK testi) bunları da include eder.
- CMake: motor = `Engine/**/*.cpp` (eski dışlama listesi kalktı), runtime include kökü `Engine/`, editör
  kendi kökünü (`Editor/…`) ekler; script SDK `include <kök>/Engine`.
- `check_layers.py`: klasör = katman; yönlendiriciyi motor/editör kodu include ederse ihlal. Taban çizgisi
  23 → 20 (DebugDraw doğru katmanda). `make_script_sdk.py` Engine/'ın tamamını tarar.
  `CodeCompletion` yeni yollar, `compile_shaders.sh`, editörün proje panelindeki gizli kök listesi, README.
- Doğrulama: ctest 9/9, paketlenmiş SDK motor başlıklarıyla KitchenSink derlendi, editörde kod tamamlama
  (`Input::`) ekran görüntüsü.
- Not: geliştirme makinesinde Homebrew başlıkları sembolik bağ olduğundan `sdk_check` bağımlılık başlıklarını
  (glm) kopyalamıyor; dağıtım derlemesi (build/deps-mac) gerçek dosya kullanır. B5'ten önce de böyleydi.

### B5b'de yapılanlar
- `Engine/Scene/Components/Components.h` toplayıcı oldu; alan başlıkları: `CoreComponents.h` (Tag, Group,
  Transform, Relationship, Prefab), `RenderComponents.h` (Sprite, ShaderMaterial, Light2D, Polygon2D, Line2D,
  Parallax, LightOccluder2D, Text, Camera), `PhysicsComponents.h` (RigidBody, CollisionLayer, çarpıştırıcılar,
  CharacterBody, Joint), `NavigationComponents.h`, `AudioComponents.h`, `SpriteAnimationComponent.h`,
  `ScriptComponents.h`, `TilemapComponents.h`, `ParticleComponents.h` (+ var olan UI, Animation, GPUParticles).
  Satırlar aynen taşındı (betikle; tanım listesi önce/sonra aynı), her başlık tek başına derlenir.
- Kod tamamlama `Scene/Components/*.h`'yi tarar (yeni bileşen başlığı kendiliğinden görünür); 2 test.

### B6'da yapılanlar
- `Scene/SystemPipeline` (ad + işlev + son süre; add/insertBefore/insertAfter/remove; çalışırken liste
  değişse de güvenli). `Scene::onUpdate` = boru hattı. Sahne sistemleri tanımaz:
  `Runtime/DefaultSystems.cpp` bugünkü sırayı birebir kurar (B0 sıra testi değişmeden geçti);
  `Runtime::useDefaultSystems()` → `Scene::setDefaultSystems` (Application kurucusu ve test ana
  işlevleri çağırır; kurulmamışsa ilk karede bir kez uyarı).
- `Gameplay/ScriptSystem`: script başlatma/güncelleme Scene'den taşındı; `spawn` bunu kullanır.
  Script örneğini sahne `Scene::setScriptInstanceDestroyer` kancasıyla yıkar (Gameplay ilk kurulumdan
  önce takar). Serializer script'i yalnız adıyla yükler, bağlama ilk başlatmada (B6 planındaki
  "yükleme kancası" gerekmedi: geç bağlama zaten vardı).
- `Systems/SpriteAnimationSystem`, `Systems/ParallaxScroll` (Scene.cpp'deki lambdalar).
- Profiler panelinde oynarken "Sistemler" tablosu (yumuşatılmış ms). Otomasyon: `_FOCUS=play-profiler`.
- Katman ihlali 20 → 15 (Scene → Systems/Gameplay kalktı).
- Ara düzeltmeler (ekran görüntüsünde görüldü): hiyerarşide sağdaki grup/prefab rozeti dar panelde
  ada binmez; oynarken (geçici sahne) "aynı ad" uyarısı çıkmaz (üretilen TilemapCollider'lar).

### B7'de yapılanlar (5 commit; ihlal 15 → 0)
- **B7a** Cephe katmanı `Api` = `Engine/Engine.h` + `Engine/Gameplay/Script.h` (her katmanı görür, motor
  kodu include etmez; Script.h'ın SceneManager'a erişimi böylece meşru). `ScriptProperties.h` → `Scene/`.
  Core SDL'siz: sistem dili `Localization::setSystemLanguage` ile Platform/Window'dan.
  `EnvironmentSettings` → `Renderer/RenderSettings.h`.
- **B7b** `Core/Geometry` (üçgenleme; fizik + çizim). `Geometry2D` nokta listesi + `PolygonStyle`/`LineStyle`
  alır, bileşenlerin `style()` yardımcısı verir (Line2D enum'ları Geometry2D'de, eski adlar takma ad).
  `Lighting2D` çekirdeği ışık listesi alır (`selectLights`, `build`); sahneden toplama `SceneRender/LightGather`.
- **B7c** `Renderer/ShaderMaterial` (materyal verisi + önbellek); `ShaderMaterialComponent : ShaderMaterial`.
  Dokular `ShaderLibrary::setTextureLoader` ile (AssetManager::init verir).
- **B7d** `AudioVoice` (bileşensiz ses kanalı); `Systems/AudioSources` = `AudioSource::` işlevleri.
  Örtülen sahnenin sesleri `Scene::setCoverHandler` kancası + bileşende `coverPaused`.
- **B7e** **Plandan sapma:** RHI, Platform'un ALTINA alındı (Core < RHI < Platform). Gerekçe: cihazlar
  SDL penceresini doğrudan alır, Platform'u hiç bilmez; pencere bayrağı arka uca göre seçilir ve arka uç
  kurulamazsa pencere yeniden açılır, yani pencere + cihaz tek kurulum birimidir. Cihazı Runtime'a taşımak
  bu döngüyü yalnız başka yere iterdi. SDL yalnız Core'da yasak.
  `Scene/SceneService`: sahne tür bilmeden servislerin sahibi (kayıt defterinden önce, ters sırayla kapanır;
  `onEntityDestroying` kancası). `PhysicsWorld : SceneService`; Scene'in fizik üyeleri
  (`enablePhysics`, `getPhysicsWorld`, `bindCollisionDispatch`) `Physics/PhysicsWorld.cpp`'de, yol bulma
  (`navigation`, `builtNavigation`) `Systems/Navigation.cpp`'de tanımlı (var olan 59 çağrı ve script'ler
  bozulmasın diye bildirimler Scene.h'da). Sahne saati `Scene::time()`.
- Her çizim değişikliğinde (B7b, B7c) önceki commit ayrı çalışma ağacında derlenip rhi_parity'nin 5 sahnesi
  piksel piksel karşılaştırıldı: aynı. ctest 9/9; editörde oynatma ekran görüntüsü.

### B8 — SIRADAKİ İŞ
- Plan metnindeki B8 (bileşen yansıması): `Scene/Reflection/ComponentRegistry`, B8a (bugünkü blokları
  kanca olarak sar, çıktı bayt bayt aynı) → B8b (basit bileşenler genel alan tanımına, her commit'te altın
  dosyalar) → B8c (Bileşen ekle menüsü, simgeler, şablonlar kayıttan) → B8d (animasyon özellik listesi).

### B3'te yapılanlar (sıra değişti: B3, B2'den önce)
- `GraphicsDevice`: imgui* sanal fonksiyonları kalktı. Yerine `nativeInfo()` (`NativeDeviceInfo`:
  pencere, GL bağlamı, MTLDevice/VkDevice, instance, kuyruk, biçim, görüntü sayısı),
  `beginNativePass(NativePass&)`, `nativeStateChanged()`, `nativeTexture(TextureHandle, NativeTexture&)`,
  `setTextureReleasedCallback` (destroy ve replaceTexture'da `notifyTextureReleased`),
  `recordingFrame()/completedFrame()` (Vulkan: kare serisi; GL/Metal: eşit).
- `Editor/ImGuiBackend/{ImGuiBackend.h,.cpp, ImGuiBackendMetal.h,.mm}`: SDL2 + GL/Metal/Vulkan
  imgui_impl kurulumu; Vulkan doku set'leri (LRU, havuz 1024, silinen dokunun set'i kareler
  bitince), `SetMinImageCount` görüntü sayısı değişince. Metal biçim yoklama dokusu editörde.
- `Framebuffer::getImGuiTextureID` kalktı → `ImGuiBackend::textureId(fbo.getColorTexture())`.
- RHI'de ImGui include'u kalmadı (katman ihlali 32 → 23). Editör üç arka uçta ekran görüntüsüyle,
  rhi_parity 3×5 ile doğrulandı.

### B1'de yapılanlar
- `ThirdParty/`: entt, imgui, nlohmann (tek sürüm 3.12.0; atıl `vendor/nlohmann` 3.11.3 silindi),
  stb (image, image_write, truetype, vorbis), miniaudio. Include'lar `"stb/stb_image.h"`,
  `"miniaudio/miniaudio.h"`; CMake SYSTEM include kökü `ThirdParty`.
- Silindi: `2D Game Engine.vcxproj(.filters)` (git), izlenmeyen `x64/` (eski VS çıktısı),
  `imgui.ini`, `.vcxproj.user`, boş `2D Game Engine/`. `README_v2.md`, `CHANGELOG_v2.md` → `docs/gecmis/`.
- Editörün gizli kök listesi, tools/README, package_mac.sh, araç derleme yorumları güncellendi.

### B0'da yapılanlar
- `tests/test_baseline.cpp` (ctest `baseline`): `tests/golden/` altın dosyaları — şablon sahneleri,
  editör sahne/nesne şablonları, `generated/all_defaults` ve `all_fields` (yazılan her sayı/bool
  değiştirilerek), `legacy/*.in.json → *.out.json` (NaN=null, eski prefab `"entity"`, ayarsız,
  eksik anahtar, uyuşmayan tilemap, aralık dışı). Her çıktı ayrıca yeniden yüklemede kararlı.
  Dosyalar girintili saklanır, karşılaştırma sıkışık metinle bayt bayt. `MYENGINE_UPDATE_GOLDEN=1`.
- Sistem sırası: `Scene::setSystemTrace`; beklenen sıra testte (B6 pipeline aynı adları kullanmalı):
  ui, scripts.start, physics, parallax, scripts.update, navigation, sprite_animation, particles,
  audio_sources, timers, tweens, animation, cameras, destroy_queue.
- `tools/check_layers.py` (ctest `architecture_layers`): katman tablosu + `FORBIDDEN`
  (Physics→Renderer/RHI), ImGui yalnız Editor/Apps, SDL Platform altında yok. Rapor kipi:
  `tools/layers_baseline.txt`'e (32 ihlal) YENİ ihlal eklenemez; `--update`, `--strict`, `--list`.
- `tests/sdk/KitchenSink.cpp`: script_builder testi bunu üretilen SDK'ya karşı derler, oyun gibi
  `RTLD_NOW` ile yükler (test ikilisi macOS'ta WHOLE_ARCHIVE + export_dynamic script host) ve
  sahnede çalıştırır. İlk koşuda `listen<E>`'nin özel olduğunu yakaladı (genel API `on<E>`).
- `docs/TABAN_CIZGILERI.md`: ikili boyutları (player'da 1311 ImGui sembolü), render ölçümü bekliyor.

### A8'de yapılanlar
- `CodeEditorPanel`: `CallbackAlways` ile kabul edilen öneri yazılır (`pendingInsert`), liste
  açıkken ↑↓ imleci geri koyar (`restoreCursor`; çok satırlı InputText ↑↓'yi her kare
  sahiplendiği için kilit işe yaramaz), Tab/Enter/Esc `SetKeyOwner(..., LockThisFrame)`.
  `refreshCompletion`, `drawCompletionPopup` (`BeginTooltipEx`, fare girdisi almaz).
- `EditorApp`: `CodeCompletion::setProviders` (eylemler, ses/prefab/sahne dosyaları
  `projectFiles`, nesne/grup/animasyon adları). Şablon ipucu geri geldi.
- Görsel doğrulama kancaları: `MYENGINE_EDITOR_TYPE`, `_TYPE_LINE`, `_TYPE_ACCEPT`.
- Sürüm 4.1.0 (CMakeLists, vcpkg.json), CHANGELOG v4.1, README "Kod tamamlama".
- Bilinen: `Input::` önerilerinde motorun iç fonksiyonları da var (beginFrame, clearGameView).

### A7'de yapılanlar (EditorApp.cpp)
1. Tek tuş kısayolları (Q/W/E/R/F/Delete) yalnız ⌘/Ctrl/Alt basılı değilken; 12. macOS'ta
   Backspace siler. 2. Komut paleti: Esc + başlıkta kapatma. 3. `checkProjectRoot` kirli sahneyi
   reddetmez (soru akışı çalışır; kod sekmeleri hâlâ kaydedilmeli). 4. >5000 nesnede
   `markDirty(true)`. 5. Açık sahnenin JSON'u kod editöründe kaydedilince: kirliyse
   `drawSceneChangedPopup` sorar, değilse `reloadSceneFromDisk` (geçmiş/önizleme sıfırlanır).
6. Kurtarma ve proje sahnesi yüklemede `m_animation.reset()`. 7. Hiç kaydedilmemiş sahnenin
   otomatik kaydı silinmez. 8. Farklı Kaydet eski adın otomatik kaydını siler. 9. Bırakılan
   .json yalnız `AssetPanel::isSceneFile` ise açılır. 10. Serbest taşıma mutlak konumla ve
   kenetlemeyle (`m_dragGrab`); ızgara kenetleme adımında. 11. Sahnede başlayan sürükleme
   görüntü dışında sürer (`dragFromView`). 13. `EditorHistory::markSaved/atSaved` (+`reset(s, saved)`).
14. Geçmiş itme yalnız sahneyi değiştirebilen panellerde (`m_uiTouchesScene`; Kod Editörü,
   Konsol, Proje, Profiler, Oyun hariç).

### A6'da yapılanlar
- Vulkan: `destroyTexture` kaynakları `m_retiredTextures`'a koyar (`lastFrame` = kare serisi,
  kare dışındaysa +1); `beginFrame` fence sonrası `collectRetiredTextures`. `replaceTexture`
  (tanıtıcı aynı). Ekran görüntüsü present'ten ÖNCE komut tamponunda kopyalanır
  (`convertReadback`). ImGui havuzu 1024 + LRU (`evictImGuiSet`, `imguiLastUse`),
  `CheckVkResultFn`; swapchain yenilenince `ImGui_ImplVulkan_SetMinImageCount`.
- Metal/Vulkan tanıtıcıları nesilli (`RHI::packHandle/handleIndex/handleGeneration`,
  `m_textureGen`); Metal `findTexture`; Metal kare ortasında kapanış kilidi giderildi.
- GL `specifyTexture` + `replaceTexture`. `GraphicsDevice::replaceTexture` (saf sanal).
- `Renderer2D::destroyTexture` dokuyu kullanan batch'i önce çizer; `reloadTexture`;
  65536'dan büyük mesh bir kez uyarır. `AssetManager::reloadChanged()` (mtime; Oynat'ta ve
  editör odağı geri gelince).
- PostProcess en çok 4 zincir (LRU). Editör görüntü alanları drawable ölçeğinde (Retina).
- Tilemap katmanı sıkıştırılır; `SDL_WINDOWEVENT_DISPLAY_CHANGED` boyutu tazeler.
- ShaderMaterial önbelleği params/textures içerik özetine de bakar.
- `tests/rhi_parity.cpp` `lifetimeChecks` (ısınma karesinde).
- Not: GL tanıtıcıları sürücünün adları olduğu için nesil denetimi yalnız Metal/Vulkan'da.

### A5'te yapılanlar
- `SceneSerializer.cpp`: `prefabSource(source, checkStamp)` (ayrıştırılmış prefab önbelleği),
  `prefabRootHasGroups` → örnekte gruplar silindiyse `"Groups": []`; `CreationLog`
  (EnTT `on_construct<entt::entity>` ile yalnız eklenenleri geri alır; `captureEntities` kalktı);
  `instantiatePrefab` doğrudan `instantiateSource` (geçici sahnede ikinci kurulum yok);
  `projectRelative` önbellekli. 10 bin nesneli sahnede spawn ≈0.02 ms (debug).
- `Hierarchy`: `World::invertible()`; sıfır ölçekli ebeveynde `setParent(keepWorld)` ve
  `setWorld*` yerel değerleri korur.

### A4'te yapılanlar
- `PhysicsWorld::staticGeometryVersion()` (`m_staticVersion`, `noteStaticChange`): statik
  gövde kurulunca/silinince/taşınınca/türü ya da şekli değişince artar.
- `Scene::navigation()`: önce `createPendingBodies()`; sürüm değiştiyse ızgara yenilenir
  (sürekli değişimde en çok 0.25 sn'de bir; `m_navigationAge`, `m_navigationVersion`).
- `Navigation::buildGrid` sınırları: kamera sınırları (`useLimits`) + etkin ajan hedefleri;
  hedef ızgara dışındaysa `updateAgents` ızgarayı yeniden kurdurur (kMaxCells'e dek).
- Dinamik gövdeli ajan varınca durur; yerçekimi altındaysa yalnız yatay hız yazılır.
- Açık kalan: `stopNavigation()` dinamik gövdeyi durdurmuyor; fiziksiz sahnede tilemap
  düzenlemesi ızgarayı kendiliğinden yenilemiyor (`refreshNavigation()` gerekir).

### A3 — İLK TASARIM (uygulandı; kayıt için)
1. **`Core/InputMap`**: `struct Snapshot { vector<pair<string, vector<Binding>>> actions; };`
   `Snapshot snapshot(); void restore(const Snapshot&);` (g_actions + g_order kopyası).
2. **`Core/Random`**: `detail::engine()` satır içi yerel statik → yeni `Core/Random.cpp`'de
   tanımlı (Windows'ta DLL başına ayrı kopya sorunu). `void reseed();` (random_device).
3. **`Audio/AudioEngine`**:
   - `playSound` HER ZAMAN izlenen `s_oneShots`'a gitsin (ses ≈1 iken kullanılan
     izlenemeyen `ma_engine_play_sound` yolu kalksın).
   - `static void stopAllSounds();` (tek seferlikleri durdur + uninit).
   - `static void setPaused(bool);` müzik + tek seferlikler + `s_sources` duraklar;
     yalnız çalmakta olanları hatırlayıp sürdürür (`AudioSourceRuntime::pausedBySystem`).
   - `AudioSource::pause/resume(AudioSourceComponent&)`.
4. **Üstüne sahne itilince** alttaki sahnenin AudioSource'ları duraklar: `Scene::setCovered(bool)`
   (AudioSourceComponent'leri pause/resume); `SceneManager` push'ta alttakine `true`,
   pop'ta ortaya çıkana `false` çağırır. Müzik global, dokunulmaz.
5. **`Editor/PlaySession.{h,cpp}`** (RAII; `EditorApp` `std::unique_ptr<PlaySession>`):
   startPlay'de kur: ana ses düzeyi, `InputMap::snapshot()`, `Random::reseed()`.
   stopPlay'de: `AudioEngine::stopAllSounds()`, `setPaused(false)`, ana ses düzeyini geri
   koy, `InputMap::restore`, `Input::captureMouse(false)`, `Random::reseed()`.
   Editör duraklatması (`EditorApp.cpp` ~1074 F6 ve ~4275 araç çubuğu): `AudioEngine::setPaused(m_paused)`.
6. **`SceneManager::registerScene`** kaydı modül kimliğiyle (`ScriptRegistry::currentModule()`)
   tutsun; `ScriptModule` modülü kapatırken `SceneManager::unregisterModule(id)` (sarkık fabrika).
7. **Değişen PNG/WAV'ın yeniden yüklenmesi A6'ya taşındı**: `AssetManager::reloadChanged()`
   (mtime); aynı boyut → `updateTexture`; farklı boyut → yeni RHI çağrısı
   `replaceTexture(handle, desc)` (tanıtıcı aynı kalır; Vulkan'da A6.1 ertelenmiş silme gerekir).
8. Testler (`tests/test_scene_correctness.cpp` [A3] bölümü): InputMap snapshot/restore,
   Random seed'in oturumdan sızmaması, `stopAllSounds` sonrası `activeOneShots()==0`
   (ses aygıtı yoksa atlanır), setCovered sonrası kaynak durumu.

---

# (Onaylanan plan) hatalar → saf mimari → yeni özellikler

## Context

Motor ~60 bin satır, özellik bakımından Godot 2D'ye yaklaştı (fizik, ışık, shader, UI, animasyon, hot reload, dışa aktarma). Ama:

- **Gerçek hatalar var.** Üç alanda tarama yapıldı (çekirdek, çizim/RHI, editör). Ağır olanların hepsi kodda tek tek doğrulandı. Örnekler:
  - Kök kinematik platform tween'le hareket ettirilince çarpıştırıcısı yerinde kalıyor.
  - Vulkan, o an kaydedilen karenin kullandığı dokuyu siliyor. SubViewport dalındaki çökmenin olası nedeni bu.
  - Pencere boyutlandırılırken HDR hedefleri GB'larca birikiyor.
  - Komut paleti Esc ile kapanmıyor.
- **Mimari düz değil.**
  - Motor, editör ve ImGui tek kütüphanede (`CMakeLists.txt:219` her `.cpp`'yi topluyor). Bu yüzden dışa aktarılan oyun editörü ve ImGui'yi de taşıyor.
  - Modüller arasında döngüler var: Scene↔Systems↔Renderer↔Physics. Ayrıca Core→Renderer (`Core/Window.h`), Renderer→Scene/Systems (`SceneRenderer.cpp`, `UIRenderer.cpp`) ve RHI→ImGui (`GraphicsDevice.h:137-143`).
  - Her yerde statik singleton var: Input, Renderer2D, SceneManager, AssetManager, AudioEngine.
  - Yeni bir bileşen eklemek 5–12 dosyaya elle dokunmak demek.
  - `EditorApp.cpp` 5085 satır; aynı eylem listesi menü, palet, kısayol, sağ tık menüsü ve Hakkında'da olmak üzere 5 kez yazılmış.
- **Eksikler var**: entity etkin/görünür bayrağı, fizik interpolasyonu ve `onFixedUpdate`, UUID'li varlık sistemi, çoklu seçim, sahne sekmeleri, ses veri yolları vb.

Amaç: önce hataları mevcut yapıda düzeltip testlemek, sonra adım adım katmanlı ve saf bir mimariye geçmek, ardından yeni özellikleri bu yapının üstüne kurmak.

**Kullanıcı kararları (2026-10-16):**
- Mimari: katmanlı kütüphaneler + EngineContext. Script API'si (`<Engine.h>`, `Input::…`, `spawn…`) aynı kalır.
- Klasörler: yeni düzen (`Engine/`, `Editor/`, `Apps/`, `ThirdParty/`).
- Sıra: hatalar → mimari → özellik.
- Özellik önceliği: oyun çalışma zamanı ve editör üretkenliği.

Sürüm hedefleri: Faz A → **v4.1**, Faz B → **v5.0**, Faz C → **5.x**. Her alt adım ayrı commit olur; mesajlar Türkçe ve mevcut üslupta.

---

## Faz A — Hata düzeltmeleri (mevcut yapıda, her grup test ile)

### A1. Fizik ↔ Transform senkronu (en ağır grup)
- **A1.1 Kök gövde senkronu.** Script'in `setPosition/translate/setRotation/setGlobalPosition` çağrıları (`ECS/Script.h:94-115`) ile tween/animasyon yazmaları kök gövdeyi hiç taşımıyor. Tek senkron kodu `PhysicsWorld.cpp:713-733` ve yalnız ebeveynli nesnelere bakıyor.
  - Her adımda statik/kinematik gövdelerin Transform'u son senkron pozla karşılaştırılır. Son poz `RigidBodyComponent`'te çalışma zamanı alanı olarak tutulur.
  - Kinematik gövdeye **`b2Body_SetTargetTransform`** uygulanır (Box2D 3.1.1'de var). Böylece gövde hız kazanır ve platform üstündekini taşır; A1.2'yi de çözer.
  - Dinamik gövdeye script yazması = ışınlama: `b2Body_SetTransform` + uyandırma.
- **A1.2 Ebeveyni izleyen kinematik çocuk.** `SetTransform` yerine `SetTargetTransform` kullanılır. `CharacterBody.cpp:257-261` platform hızını artık doğru okur.
- **A1.3 Ebeveyni hareket eden dinamik çocuk.** Ebeveyn hareket ettiğinde çocuğun yerel pozu, gövdenin dünya pozundan yeniden hesaplanır. Uyuyan gövdelerde de yapılır.
- **A1.4 Çalışma zamanında alan değişikliği.** `gravityScale`, `isSensor`, maske, boyut, sürtünme gibi alanlar `registry.patch` ile ya da `on_update` kancalarıyla Box2D'ye yazılır (`b2Body_Set*` / `b2Shape_Set*`). `JointComponent` için `on_construct` eklenir.
- **A1.5 Canlı gövdeye çarpıştırıcı ekleme.** Gövde baştan kurulmaz; şekil var olan gövdeye eklenir (`PhysicsWorld.cpp:268-316`). Eksik noktalı Polygon/Chain sürekli yeniden kurmayı tetiklemez.
- **A1.6 Kuvvetler kare hızına bağlı** (`PhysicsHelpers.h:54-68`). Kuvvet ve tork çalışma zamanı alanında birikir ve her sabit adımdan önce uygulanır. En az bir adım çalıştıysa kare sonunda sıfırlanır.
- **A1.7 Ayna ölçek.** Box/Circle ofsetleri ayna ölçeği yok sayıyor (`PhysicsWorld.cpp:381-432`). İşaretli ölçek, Capsule/Polygon'daki `toLocal` gibi kullanılır.
- **A1.8 NaN koruması.** Box2D'ye NaN/Inf gitmez (`PhysicsWorld.cpp:363-373, 724-731`); değer reddedilir ve günlüğe yazılır.
- **A1.9 Eklem bağlantısı.** Eklem, bağlı gövde silindikten sonra etiket üzerinden başka nesneye sessizce bağlanmaz (`PhysicsWorld.cpp:555-590`).
- **A1.10 Tam örtüşme testi.** `overlapCircle/overlapBox` AABB yerine `b2World_OverlapShape` ile kesin test yapar (`PhysicsQuery.cpp:50-75`).
- **Test.** `tests/test_gameplay.cpp`'ye şu senaryolar eklenir:
  - tween'lenen kök kinematik platform oyuncuyu taşır;
  - aynalı ofset;
  - kuvvetin 30/60/144 Hz'de aynı sonucu vermesi;
  - çalışma zamanında `isSensor` değişikliği;
  - NaN'ın reddedilmesi.

### A2. Script yaşam döngüsü ve olaylar
- **A2.1 İlk kare ve spawn çarpışmaları kayboluyor** (`Scene.cpp:179-194`, `PhysicsWorld.cpp:794`, `Script.h:587`).
  - Yeni script'lerin `onCreate` geçişi fizik adımından **önce** yapılır.
  - `spawn` script'leri anında kurar (Godot'taki `add_child` → `_ready` gibi).
  - Çarpışma olayları, `onCollision` kullanan bir script kaydolduğu anda toplanmaya başlar.
- **A2.2 Hata veren `onCreate`.** `onCreate` istisna atan script her kare yeniden kuruluyor (`Scene.cpp:283-321`). Bileşene `failed` bayrağı eklenir ve bir daha denenmez. Factory'nin null döndüğü durum da böyle ele alınır.
- **A2.3 Çarpışma yayını herkese gidiyor ve karesel maliyetli** (`Script.h:585-594`, `Core/Signal.h:58-75`). Dağıtım entity anahtarlı bir haritaya taşınır. `Signal::emit` her yayında `std::function` vektörünü kopyalamaz; indeksle dolaşır ve silinenleri işaretler.
- **A2.4 `every()` karede en fazla bir kez çalışıyor** (`Timers.cpp:91-99`). Birikmiş süre tüketilir; tek karede en fazla N tetikleme yapılır.
- **A2.5 Durdur'dan sonra sahne açılabiliyor** (`SceneManager.cpp:39-46`). Temizlik süresince, kapanan sahnelerin `onDestroy` istekleri yok sayılır.
- **A2.6 Sahne geçiş sırası** (`SceneManager.cpp:178-186`). Önce eski sahne kapanır, sonra yenisi kurulur. Müzik ve `onDestroy` çakışmaz, bellekte iki sahne birden durmaz.
- **A2.7 Çalışan işleyicinin değiştirilmesi.** Çarpışma işleyicisi çağrı ortasında değiştirilebiliyor (`PhysicsWorld.cpp:842`). Çağrıdan önce kopyası alınır.
- **A2.8 Küçük düzeltmeler.**
  - `isQueuedForDestroy` doğrusal arama yerine `unordered_set` kullanır.
  - `emitting=false` olan autoDestroy yayıcısı ilk karede silinmez (`ParticleSystem.cpp:84`).
  - Ham `reg().destroy` çocukları sıçratmaz: `RelationshipComponent` `on_destroy` kancası çocukları da yok eder.
- **Test.** `tests/test_scene_correctness.cpp`'ye şunlar eklenir: başlangıçta tetik alanı içinde duran oyuncu, temasta spawn edilen mermi, istisna atan `onCreate`, `every(0.01)` sayımı, `onDestroy` içinden `reloadScene` + Durdur.

### A3. Oynat oturumu yalıtımı (global durum sızıntıları)
Oyunun bıraktığı durum editöre ve sonraki Oynat'a taşınıyor. Faz A'da `Editor/PlaySession` adında bir RAII yardımcısı yazılır; Faz B8'de EngineContext'e dönüşür. Oynat'ta anlık görüntü alır, Durdur'da geri yükler:
- tek seferlik sesler ve ana ses düzeyi (`AudioEngine.cpp:141, 206-236, 352`);
- `InputMap` bağlamaları;
- `captureMouse` / göreli fare modu;
- `Random` tohumu;
- `SceneManager::s_factories` (hot reload modülünden gelenler).

Ayrıca:
- Oyun duraklatılınca ya da üstüne sahne itilince müzik ve döngülü AudioSource'lar da duraklar.
- `AssetManager` değişen PNG/WAV dosyalarını değişiklik zamanına bakarak Oynat'ta yeniden yükler (`AssetManager.cpp:30-62`).
- **`Random` statiği.** `Random::detail::engine()` satır içi bir fonksiyonun yerel statiği (`Core/Random.h:22`). Windows'ta her DLL kendi kopyasını alıyor; script'ten `Random::seed` çağrılınca motorun kullandığı üreteç etkilenmiyor. Üreteç satır dışı bir fonksiyona (`.cpp`) taşınır.

### A4. Yol bulma
- **A4.1 Dinamik gövdeli ajan.** Varınca hız sıfırlanır (`Navigation.cpp:480-499`, `Components.h:559`). Yerçekimi ölçeği 0 değilse yalnız yatay hız yazılır (platform oyunu).
- **A4.2 Izgara ilk kuruluşta donuyor.** Statik çarpıştırıcı eklenince ya da silinince ızgara kirli işaretlenir. Sınırlar tilemap ve kamera sınırlarını da kapsar (`Navigation.cpp:325-383`).

### A5. Serializer, prefab, hiyerarşi
- **A5.1 Grupların temizlenmesi.** Prefab örneğinde bütün gruplar silinince bu kalıcı olmuyor (`SceneSerializer.cpp:459-460`). Prefab'dan farklıysa `"Groups": []` yazılır.
- **A5.2 `spawn` yavaş.** Her çağrı O(sahne boyutu) maliyetinde ve prefab'ı iki kez kuruyor (`SceneSerializer.cpp:1847-1856, 2107-2134, 2221`).
  - Prefab yol başına önbelleğe alınır (ayrıştırılmış JSON).
  - `captureEntities` tüm sahneyi taramaz; kuruluş sırasında `on_construct` ile yeni nesneleri izler.
- **A5.3 Sıfır ölçekli ebeveyn** çocuğu çökertiyor (`Hierarchy.cpp:23-31, 175-212`). Tekil matriste yerel konum korunur. `keepWorld` ile sıfır ölçekli ebeveyne taşınırken çocuğa 0 ölçek yazılmaz.
- **Test.** Spawn başına süre ölçümü (10 bin nesneli sahnede, 100 spawn), boş grup round-trip, sıfır ölçek senaryosu.

### A6. Çizim / RHI
- **A6.1 Vulkan erken silme.** Vulkan, kaydedilen karenin kullandığı doku ve render target'ı siliyor (`VulkanDevice.cpp:1856-1871, 1973`). Silme kare yuvasına ertelenir (`FrameResources::deferredTextures`); tamponlar ve pipeline'lar zaten böyle siliniyor. **SubViewport'un önünü açar.**
- **A6.2 HDR hedefi birikmesi.** Canlı boyutlandırmada post-process zincirleri birikiyor (`PostProcess.cpp:16, 35-64`). En fazla 2 zincir tutulur (en eskisi atılır).
- **A6.3 Vulkan ImGui küçük resimleri.** 128 tanımlayıcı sonrası küçük resimler boş kalıyor (`VulkanDevice.cpp:2577`).
  - Havuz büyütülebilir yapılır.
  - `EditorWidgets.cpp:1518` küçük resim önbelleği en eski kullanılandan boşaltılır (LRU) ve tanımlayıcısını bırakır.
  - `CheckVkResultFn` bağlanır.
- **A6.4 Vulkan ekran görüntüsü.** Görüntü present'ten **önce** kopyalanır (`VulkanDevice.cpp:1425-1430`).
- **A6.5 HiDPI'da yarım çözünürlük.** Editör görüntü alanları Retina'da yarım çözünürlükte (`EditorApp.cpp:1755, 1369, 1501`). FBO boyutu framebuffer ölçeğiyle çarpılır.
- **A6.6 Doku tanıtıcı yeniden kullanımı.**
  - Tanıtıcılara nesil sayacı eklenir; bayat tanıtıcı geçersiz döner ve başka bir resim çizilmez.
  - `Renderer2D::destroyTexture` bekleyen batch yuvalarını temizler (`Renderer2D.cpp:693`).
- **A6.7 Shader malzeme önbelleği.** `params/textures` doğrudan yazılınca önbellek bayatlıyor (`Components.h:154-156`). Alanlar setter arkasına alınır ya da içerik özeti karşılaştırılır.
- **A6.8 Küçük düzeltmeler.**
  - Metal kare ortasında kapatılınca kilitlenmez (`MetalDevice.mm:717`).
  - 0..15 dışındaki tilemap katmanları sprite'lar gibi sıkıştırılır (`SceneRenderer.cpp:489`).
  - 65536'dan çok köşeli mesh günlüğe yazılır.
  - `SDL_WINDOWEVENT_DISPLAY_CHANGED` işlenir.
  - Vulkan swapchain yeniden kurulunca ImGui `MinImageCount` güncellenir.
- **Test.** `tests/rhi_parity.cpp`'ye "aynı karede çizilip silinen render target" durumu eklenir ve üç arka uçta `tools/rhi_parity.sh` çalıştırılır. Post-process'te 100 farklı boyutta bellek sınırı test edilir.

### A7. Editör
1. Ctrl/⌘+R kodu yeniden derlerken gizmo'yu da Ölçek moduna alıyor; Q/W/E/F aynı sorunu yaşıyor (`EditorApp.cpp:1124-1133`). Değiştirici tuşa basılıyken tek harf kısayolları çalışmaz.
2. Komut paleti kapanmıyor (`EditorApp.cpp:4895-4958`). Esc ve kapatma düğmesi eklenir.
3. Proje değişiminde "kaydedilmemiş değişiklik" sorusu hiç çıkmıyor (`checkProjectRoot` 3428 erken reddediyor). Kontrol, soru akışından sonraya alınır.
4. 5000'den fazla nesnede `markDirty` atlanıyor; kapanışta soru ve otomatik kayıt kayboluyor (`EditorApp.cpp:2967-2971`). Geçmiş askıya alınsa da kirli bayrağı konur.
5. Açık sahnenin JSON'u kod editöründe kaydedilince düzenlemeler sessizce atılıyor (`EditorApp.cpp:808-813`). Dış değişiklik olarak sorulur; geçmiş, kirli bayrağı ve animasyon önizlemesi sıfırlanır.
6. Kurtarma ve sahne değişiminde `m_animation.reset()` eksik (`EditorApp.cpp:3599`).
7. Hiç kaydedilmemiş sahnenin otomatik kaydı yeniden başlatmada siliniyor (`EditorApp.cpp:3090, 3552-3557`).
8. Farklı Kaydet'te eski otomatik kayıt dosyası temizlenmiyor (`EditorApp.cpp:3367`).
9. Görüntü alanına bırakılan her `.json` sahne sanılıyor (`EditorApp.cpp:3903`). `AssetTypes`/`AssetPanel`'in sahne algılaması kullanılır.
10. Serbest sürükleme snap'i yok sayıyor ve ızgara 64 px, snap 16 px (`EditorApp.cpp:1875, 1424`). Izgara snap adımına bağlanır.
11. İmleç görüntü alanından çıkınca sürükleme kopuyor (`EditorApp.cpp:1781, 1826`). Sürükleme sırasında fare yakalanır.
12. macOS'ta nesne silme tuşu (Backspace) çalışmıyor (`EditorApp.cpp:1125`).
13. Geri al/yinele, kaydedilmiş duruma dönülse bile sahneyi kirli işaretliyor. Kaydedilmiş anlık görüntüyle karşılaştırılır.
14. Herhangi bir widget bırakılınca, kod editöründe yazarken bile, bütün sahne yeniden serileştiriliyor (`EditorApp.cpp:1705-1709`). Yalnız sahneyi değiştiren paneller tetikler.

### A8. Yarım kalanlar
- **Kod tamamlama.** `Editor/CodeCompletion` (motor + testler hazır) `CodeEditorPanel`'e bağlanır:
  - `CallbackAlways` + `InsertChars` ile imleç izlenir ve öneri eklenir.
  - Gezinme tuşları `InputTextMultiline` çağrılmadan önce `SetKeyOwner(..., LockThisFrame)` ile InputText'ten alınır.
  - Ctrl+Boşluk/Tab/Enter/Esc bağlanır; şablondaki ipucu geri getirilir.
- **`wip/subviewport` dalı.** Birleştirilmez. Dal eski bir tabana dayanıyor (e61e5f3) ve Faz B'nin yeniden düzenleyeceği 6 dosyaya dokunuyor. A6.1'den sonra kaynak olarak saklanır ve B9'dan sonra "yeni bileşen = 1 dosya" sınaması olarak yeniden yazılır (C1.10).
- **Sürüm.** Faz A sonunda README/CHANGELOG v4.1 güncellenir; sürüm 4.1.0 olur.

### A9. Son Fener'den çıkan hatalar (2026-10-18 eklendi)
Örnek oyun yazılırken bulunan, kullanıcının kendi başına aşamayacağı ya da nedenini göremeyeceği
hatalar (numaralar `docs/SON_FENER.md` sürtünme günlüğündeki maddeler). B5'teki dosya taşımasından
önce yapılır: küçük, mevcut yapıda düzeltilebilir.
- **A9.1 Çok satırlı sprite sayfası ters oynuyor (#1).** Dokular dikey çevrilerek yüklendiği hâlde
  `SpriteAnimation` satırı görselin altından sayıyor; tilemap (`TilemapRenderer.cpp:125`) doğru sayıyor.
  Kare → UV hesabı üç yerde kopya (`Scene.cpp:363`, `AnimationSystem.cpp:200` `sprite.frame` izi,
  `EditorApp.cpp:1509` önizleme). Tek yardımcıya (`SpriteAnimationComponent::frameUV`) toplanır,
  satır üstten sayılır. Test: 2×2 sayfada kare 0 = sol üst.
- **A9.2 Sahne dosyasındaki adlar büyük/küçük harfe duyarlı (#17).** `"In"` yazılmış bir geçiş eğrisi
  bütün sahneyi açılmaz yapıyor ve editör yalnız "yüklenemedi" diyor. Bütün ad okuyucular (eğri, karışım,
  filtre, eklem, hizalama, gövde türü…) harf duyarsız karşılaştırır. Bilinmeyen değer yine hata olarak
  kalır (yeniden kayıtta veri kaybolmasın), ama nedeni (`SceneSerializer::lastError()`) editörün durum
  çubuğunda gösterilir.
- **A9.3 `overlaps()` çarpıştırıcı şeklini bilmiyor (#6).** Kutu çarpıştırıcı yoksa sprite boyutuna
  düşüyor; kapsüllü karakterde temas kutusu sprite kadar büyük. Daire/kapsül/çokgen çarpıştırıcıların
  sınır kutusu (ofset ve ölçek dahil) kullanılır.
- **A9.4 Güvenli "oyundan çık" yok (#5).** `Application::get()->quit()` editörde oynarken editörü
  kapatıyor. Script API'sine `quitGame()`: dışa aktarılan oyunda uygulamayı kapatır, editörde
  oynatmayı durdurur.
- **A9.5 Aralık dışı katman sessizce sıkıştırılıyor (#21).** Çizim 0–15; koddan/dosyadan gelen
  `layer = -1` uyarısız 0 oluyor. Nesne başına bir kez uyarı günlüğe yazılır.
- **A9.6 Kinematik ↔ kinematik temas (#13).** Box2D v3 iki kinematik gövde arasında temas üretmez;
  CharacterBody'li oyuncu ile kinematik düşmanda `onCollision` gelmez. Doğrulanır; `onCollision`
  açıklamasına ve README'ye not, gerekirse sensörle çözüm.

---

## Faz B — Saf, katmanlı mimari (v5.0)

### Hedef katmanlar (yalnız aşağı doğru bağımlılık)

```
Apps/            Editor/main.cpp · Player/main.cpp        (yalnız giriş noktası; EDITOR_BUILD makrosu kalkar)
Editor/          ImGui editörü + ImGuiBackend + ScriptBuilder/Exporter → oyuna GİRMEZ
─────────────────────────────── MyEngineRuntime (Windows: MyEngineCore.dll) ───
Engine/Runtime     Application · EngineContext · SceneManager · GameLauncher (oyun/pak/game_boot)
Engine/Gameplay    Script.h · ScriptRegistry · ScriptModule · ScriptProperties · ScriptSystem  (script API cephesi)
Engine/SceneRender SceneRenderer · TilemapRenderer · UIRenderer · ParticleRenderer · LightGather · DebugOverlay
Engine/Systems     Navigation · Animation · Particles · UI · AudioSources · Camera · SpriteAnim · Parallax
Engine/Physics     PhysicsWorld · CharacterBody · Query · TilemapColliders
Engine/Scene       Scene · Entity · Hierarchy · Components/* · Reflection · Serialization · Prefab
                   SystemPipeline · Services · Events/Timers/Tweens · GameData · ProjectSettings · Import(Tiled)
Engine/Assets      AssetManager · yükleyiciler
Engine/Renderer    Renderer2D · Font · Shader* · PostProcess · Lighting2D(çekirdek) · Geometry2D · Framebuffer
Engine/Audio       AudioEngine (bileşen bilmez)
Engine/RHI         GraphicsDevice · GL/Metal/Vulkan  (ImGui YOK)
Engine/Platform    Window · Input · InputMap · Process · PlatformPaths  (SDL yalnız Platform + RHI)
Engine/Core        Log · Math · Signal · JobSystem · VirtualFS · Utf8 · Random · Localization · FileUtil (SDL'siz)
ThirdParty/        entt · imgui · nlohmann (tek sürüm) · stb · miniaudio
```

- **Modül = klasör.** Derleme hedefleri yalnız üç tane: `MyEngineRuntime`, `myengine_editor`, uygulamalar. Modül başına CMake OBJECT kütüphanesi kurulmaz: tek include kökünde CMake katmanı zaten denetleyemez, bağımlılık grafiği de iki yerde tutulmuş olurdu.
- **Katman kuralı.** `tools/check_layers.py` include'ları ayrıştırır ve izin tablosuna uymayan her include'da hata verir. CTest'te `architecture_layers` testi olarak koşar.
- **Include kökü `Engine/` olur.** `"Core/Log.h"`, `"Scene/Scene.h"` gibi yollar değişmez. `<Engine.h>` → `Engine/Engine.h`.
- **Kullanıcı projeleri bozulmaz.** Şablon ve script'ler yalnız `<Engine.h>` içeriyor. README'nin bahsettiği `ECS/Script.h`, `ECS/Components.h` ve `Core/Input.h` için 5.x boyunca yönlendirici başlıklar bırakılır.

### Adımlar (her biri ayrı commit; her adımda bütün testler yeşil)

Sıra, en görünür kazancı (editörsüz, ImGui'siz oyun) küçük diff'lerle öne alır. Her dosya yalnız bir kez taşınır. Sahne servisleri boru hattından sonra ayrılır.

**B0. Güvenlik ağı.**
- **Serializer altın dosyaları.** Biçim bayt-kararlı kalmalı: undo karşılaştırması buna dayanıyor. Yalnız iki şablon var ve çoğu "varsayılan değilse yaz" dalını hiç çalıştırmıyor. Bu yüzden altın dosyalar şunları kapsar:
  - (a) iki şablonun bütün sahneleri;
  - (b) üretilmiş bir sahne: her bileşen, her alan varsayılan dışı değerde;
  - (c) tamamen varsayılan değerli bir sahne;
  - (d) eski biçimli girdiler ve beklenen yeniden kayıt çıktıları:
    - NaN yerine null;
    - eski prefab `"entity"` biçimi (`SceneSerializer.cpp:1960`);
    - ayarsız sahne;
    - eksik isteğe bağlı anahtarlar;
    - karo sayısı uyuşmayan tilemap;
    - aralık dışı değerler.
- **Sistem sırası testi.** Her karedeki sistem çağrı sırası kaydedilir; B6 bu sırayı değiştirmemeli.
- **`check_layers.py`** "rapor" modunda eklenir; mevcut ihlal listesi taban çizgisi olur.
- **SDK derleme testi.** `Engine.h`/`Script.h`'taki her genel fonksiyonu çağıran bir "her şey" script'i üretilen SDK'ya karşı derlenir.
- **Taban çizgileri.** İkili dosya boyutları ve render bench sonuçları kaydedilir.

**B1. ThirdParty ve kök temizliği.**
- `stb_*.h`, `miniaudio.h`, `nlohmann/` ve `vendor/*` → `ThirdParty/`.
- İki farklı json sürümü var (kök 3.12.0, `vendor` 3.11.3); 3.12.0'da birleşilir.
- Silinecekler: `2D Game Engine.vcxproj*` (bayat, 9 dosya eksik), `x64/`, `imgui.ini`, boş `2D Game Engine/` klasörü.
- `README_v2.md` ve `CHANGELOG_v2.md` → `docs/gecmis/`.
- Güncellenecekler: CMake, `tools/make_script_sdk.py`, `EditorApp.cpp:655`'teki lisans listesi.

**B2. Editör kütüphanesi ayrılır (klasörler yerinde).**
- `Editor/*.cpp` → `myengine_editor` (STATIC); `myengine_imgui` yalnız buna bağlanır.
- `MyEngine` ve `MyEnginePlayer` kendi hedeflerini alır.
- `MyEngineRuntime` olduğu gibi kalır: Windows'ta SHARED `MyEngineCore.dll`, macOS'ta STATIC + WHOLE_ARCHIVE script host.
- Editör artık DLL'i dışarıdan kullanır. Statik verili 6 sınıf zaten `MYENGINE_API` taşıyor; eksik dışa aktarım bağlamada hata verir.

**B3. ImGui RHI'den çıkar.**
- `imgui*` sanal fonksiyonları `GraphicsDevice`'ten kalkar; `GLDevice`, `MetalDevice` ve `VulkanDevice` içindeki `imgui.h` include'ları da.
- RHI'ye dar bir uzantı eklenir:
  - yerel tanıtıcı sorgusu (doku, MTLDevice ve aktif encoder, Vk instance/queue/aktif komut tamponu, swapchain biçimi);
  - "geçerli pass'e dış kod kaydet" çağrısı (bağlama önbelleğini sıfırlar);
  - doku-silindi geri çağrısı.
- `Editor/ImGuiBackend/{GL,Metal,Vulkan,SDL}` bunları kullanır. `Framebuffer::getImGuiTextureID` editöre taşınır.

**B4. ImGui'siz oyun.**
- `MyEnginePlayer` yalnız runtime'a bağlanır; ImGui ve editör kodu oyuna girmez.
- Kontroller: player'da ImGui sembolü olmadığı `nm` ile, SDK başlıklarında `Editor/` ya da imgui olmadığı betikle denetlenir.
- Dışa aktarılan oyunun boyutu ölçülür ve README'ye yazılır.
- CHANGELOG notu: `<imgui.h>` include eden bir script artık editörde derlenmez. Eskiden derleniyor ama dışa aktarılan oyunda yüklenmiyordu.

**B5. Tek taşıma commit'i (yalnız `git mv` + betikle include düzeltme; mantık değişmez).**
- Taşımalar:
  - `Renderer/RHI` → `Engine/RHI`
  - `Core/{Window,Input,InputMap,Process,PlatformPaths}` → `Engine/Platform`
  - `ECS/Components*.h` → `Engine/Scene/Components/`, mekanik olarak alanlara bölünür: `Core, Render, Physics, Audio, Animation, Tilemap, Particles, UI, Navigation, Script`. `Components.h` toplayıcı başlık olarak kalır.
  - `ECS/Script*` → `Engine/Gameplay/`
  - `Application.*` → `Engine/Runtime/`
  - Sahne çizimi (`SceneRenderer`, `TilemapRenderer`, `UIRenderer`, parçacık çizimi, Parallax) → `Engine/SceneRender/`
  - `TiledImporter` → `Engine/Scene/Import/` (`Engine.h` onu içerdiği için motorda kalır)
- Yönlendirici başlıklar eklenir; `.git-blame-ignore-revs` eklenir.
- Güncellenecekler:
  - `script_sdk.txt` üretimi, `make_script_sdk.py`'deki `ENGINE_DIRS`, `ScriptBuilder` SDK yolları;
  - **`Editor/Tools/CodeCompletion.cpp:277-307`'deki sabit başlık yolları ve `"class MYENGINE_API Input"` deseni**;
  - README "Depo yapısı".
- Include'ları yeniden yazan betik scratchpad'de tutulur. Taşıma tek commit'tir, sonraki adımlar yalnız kod değiştirir; `git log --follow` çalışmaya devam eder.

**B6. SystemPipeline (bugünkü sıra birebir korunur).**
- `Scene::onUpdate`'in sabit kodlu sırası (`Scene.cpp:174-260`) kayıtlı sistemlerden oluşan bir boru hattına dönüşür. Sıra aynen kalır: UI → fizik → parallax → script'ler → yol bulma → sprite animasyonu → parçacık → ses → zamanlayıcı → tween → Animation → kamera → silme kuyruğu.
- B0'daki sıra testi bunu doğrular. Sabit adımlı script aşaması ve `onFixedUpdate` davranış değiştirdiği için C1.2'ye kalır.
- Script güncellemesi Gameplay'in kaydettiği bir `ScriptSystem` olur; serializer'ın `ScriptRegistry::bindTo` çağrısı da Gameplay'in kaydettiği bir yükleme kancasına geçer. Böylece gözden kaçan **Scene → Gameplay** bağımlılığı da kalkar.
- Her sistemin süresi profiler'a gider.
- `Runtime::installDefaultSystems(Scene&)` aynı kurulumu RuntimeScene'e, editör önizlemesine ve testlere verir.

**B7. Döngüleri kır (yalnız kod; dosyalar B5'te taşındı).**
- **Core** SDL'siz olur:
  - `Window` ve `AppConfig` Platform'dadır.
  - `RenderBackend` enum'u bağımlılıksız bir başlığa taşınır.
  - Sistem dili sorgusu `Localization`'dan Platform'a geçer.
  - Cihazı `Window` değil Runtime oluşturur: `RHI::createDevice(backend, window)`.
- **Renderer** Scene/ECS/Systems bilmez:
  - `PostProcess`, `Renderer/RenderSettings.h`'taki `PostProcessSettings`'i alır; `EnvironmentSettings` bunu içerir.
  - `Geometry2D` nokta listesi alır.
  - `ShaderLibrary` malzeme tanımı alır.
  - Bileşenlerdeki opak önbellek yuvaları (`shared_ptr<…Runtime>`, `void*`) **yerinde kalır**: include bağımlılığı yaratmıyorlar. Entity anahtarlı harita her sprite'a bir hash araması ve bayat kayıt hataları eklerdi.
- **Physics** Renderer bilmez:
  - Çokgen ayrıştırma `Core/Geometry`'ye taşınır.
  - Greedy tilemap çarpıştırıcısı `TilemapRenderer.cpp:225-296`'dan `Physics/TilemapColliders`'a taşınır.
- **Scene** Physics/Systems/Audio bilmez:
  - `m_physicsWorld` ve `m_navigation` kalkar. Yerlerine Scene'in sahip olduğu, `m_registry`'den **sonra** tanımlanan, sırayla kapatılan tür-silinmiş bir servis listesi gelir.
  - `registry.ctx()` kullanılmaz: EnTT 3.13'te bağlam değişkenleri bileşen havuzlarından sonra yok edilir (`entt.hpp:38859`). `~PhysicsWorld` ise view gezip sinyal kopardığı için bu tanımsız davranış olurdu.
  - `destroyEntity` için "silmeden önce" kancası eklenir.
  - `Scene::getPhysicsWorld()` 5.x boyunca satır dışı, kullanımdan kalkmış bir yönlendirici olarak Physics `.cpp`'sinde kalır: `Script.h:321, 636`'daki satır içi kod onu çağırıyor.
- **Audio** bileşen bilmez: `AudioSource` güncellemesi `Systems/AudioSources`'a taşınır.
- `check_layers` **zorunlu** hale gelir.

**B8. Bileşen yansıması (reflection), adım adım.** Hedef: yeni bileşen = 1 dosya.
- **Kayıt:** `Scene/Reflection/ComponentRegistry`.
  - `ComponentInfo`: JSON anahtarı, ad, simge, kategori, emplace/has/remove, `afterRead` kancası, isteğe bağlı özel serileştirme.
  - `FieldInfo`: üye adından farklı olabilen JSON anahtarı (`nearPlane` → `"near"`), tür, erişim, Inspector min/max/adım, ipucu, Enum ad tablosu.
  - Alan başına yazma politikası (Always / IfNotDefault / IfTrue). Örnek: Sprite `blend` alanını yalnız Mix değilse yazıyor, Polygon2D her zaman.
  - Sayı türü korunur: int `3`, float `3.0` yazılır. Bileşik alanlar desteklenir (`nineSlice` + `sliceMargins` → tek anahtar).
  - Yükleme sınırlamaları Inspector aralığından ayrı tutulur (`afterRead`).
  - Bileşen ekleme sırası bugünküyle aynı kalır: PhysicsWorld `on_construct` dinliyor.
  - Yan etkiler kanca olarak çalışır (`AssetManager::loadTexture`, Gameplay'in kaydettiği `bindTo`).
- **B8a.** Kayıt girdileri bugünkü bileşen bloklarını özel kanca olarak aynen sarar. Çıktı bayt bayt aynıdır.
- **B8b.** Basit bileşenler (Light2D, Parallax, Camera, Joint, SpriteAnimation, çarpıştırıcılar…) commit başına bir bileşen olarak genel alan tanımlarına çevrilir; her seferinde altın dosyalar karşılaştırılır.
  - Kalıcı özel kancalar: Tilemap, ShaderMaterial parametreleri, script özellikleri, AnimationPlayer izleri, UI stili.
  - Prefab örneğinin kısa yolu (yalnız Tag/Groups/Transform/Prefab/Children) döngü dışında elle kalır.
- **B8c.** "Bileşen ekle" menüsü (`InspectorPanel.cpp:1706-1869`), simgeler (`InspectorPanel.cpp:119`, `SceneHierarchyPanel.cpp:87`, `EntityTemplates.cpp:111`) ve şablonlar kayıttan üretilir.
- **B8d.** Animasyon özellik listesi (`AnimationSystem.cpp:30-175`) Animatable alanlardan üretilir.
- Genel Inspector alan çizicisi asıl gerektiği yere, çoklu düzenlemeye (C2.1) bırakılır.

**B9. EngineContext + GameSession.** Statikler tek bağlamda toplanır, ama iki sınıfa ayrılır:
- **Süreç düzeyi** (tek GPU, tek ses aygıtı, tek script modülü): cihaz, Renderer2D durumu, AssetManager önbelleği, AudioEngine aygıtı, JobSystem, ScriptRegistry/ScriptModule.
  - Tek bir `EngineContext` nesnesi bunların sahibidir; açılış ve kapanış sırası `Application`'da açıkça yazılır.
  - `s_*` üyeleri `.cpp`'ye taşınır ve satır içi erişim kalmaz. `MYENGINE_API` gereksinimi kendiliğinden azalır.
- **Oturum düzeyi** (`GameSession`; editörün kendi oturumu + her Oynat için taze bir oturum): SceneManager yığını/bekleyenler/geçiş/fabrikalar, GameData, Random, InputMap bağlamaları + eylem kenar durumu + fare yakalama + oyun görünümü, oturuma etiketli ses ve müzik (yıkıcı susturur), geçerli dil.
  - Tek bir satır dışı `GameSession*` ile geçiş yapılır; `thread_local` **değildir** (JobSystem işçileri ve asenkron yükleme görebilsin).
  - A3'teki PlaySession bunun kalıcı halidir.
- **Neden her modüle "geçerli örnek" değil:** script'ler modül yüklenirken kaydolur ve o an hangi bağlam geçerliyse ona yazılırdı. Ayrıca her giriş noktasının (SDL olayları, canlı Inspector düzenlemesi, zamanlayıcı geri çağrıları, hot reload) bağlam kapsamı açması gerekirdi; biri unutulsa sessizce editör durumu okunurdu.
- **Script modülü ABI denetimi (macOS).** Modül, SDK sürümünü ve bir motor sembolünün adresini döndüren `myengine_module_abi()` dışa aktarır. Uyuşmazsa `ScriptModule` modülü reddeder. Gerekçe: `-undefined dynamic_lookup` ile bağlanan bir dylib motor kodunu kendine gömerse statiklerin ikinci kopyasına bağlanır.
- **Satır içi statik yasağı.** `check_layers`, script'lerin gördüğü satır içi kodda statik veri ya da yerel statik bulunmasını reddeder. A3'teki `Random` sorununun genel önlemi.
- **Ölçüm.** Renderer2D'nin satır içi erişimcileri normal çağrıya dönüşür; Windows DLL IPO'suz derlendiği için `render_bench` ile ölçülür.

**B10. Editörü böl.** `EditorApp.cpp` 5085 satırdan ince bir kabuğa iner.
- `Editor/App/`: `EditorContext` (sahne belgesi, seçim, geçmiş, proje, durum) ve **`EditorActions`**.
  - EditorActions tek eylem kaydıdır: kimlik, ad, kısayol, simge, etkinlik koşulu, çalıştır.
  - Menü, palet, kısayollar, sağ tık menüsü ve Hakkında tablosu buradan üretilir. 5 kopya ve 3 ayrı "başlangıç sahnesi yap" kodu biter.
- `Document/SceneDocument`: aç, kaydet, farklı kaydet, otomatik kayıt, kurtarma, oturum kilidi.
- `Project/ProjectController`.
- `Play/PlayController`: Oynat/Durdur/duraklat/adım, ayrı pencere.
- `Viewport/`: `ViewportPanel`, saf ve test edilebilir `Picking` fonksiyonları (`EditorApp.cpp:1139-1336`), araçlar/snap/bırakma/tile boyama.
- `Shell/`: başlık çubuğu, durum çubuğu, etkinlik çubuğu, dock düzeni, tema galerisi.
- `Dialogs/`: dışa aktarma, yeni sahne, farklı kaydet, kurtarma, çıkış, derleyici kurulumu, komut paleti, hakkında.
- `Panels/` (mevcut paneller), `Tools/` (ScriptBuilder, ScriptHotReload, GameExporter, UpdateChecker, CodeCompletion).
- Panel geri çağrıları her kare değil bir kez bağlanır (`EditorApp.cpp:1592-1614`).
- `main.cpp` ikiye ayrılır: `Apps/Player/main.cpp` → `Runtime::GameLauncher`; `Apps/Editor/main.cpp` → komut satırı + `EditorApp`.

**B11. Belgeler ve sürüm.**
- `docs/MIMARI.md` yeniden yazılır: katman diyagramı, kurallar, "yeni bileşen/sistem nasıl eklenir".
- README "Depo yapısı" ve CHANGELOG v5.0 güncellenir; sürüm 5.0.0 olur.
- Windows paketi en sonda bir kez üretilir (`gh workflow run windows.yml`).

---

## Faz C — Yeni özellikler (öncelik sırasıyla)

### C0. Son Fener gereklilikleri — Faz C buradan başlar (2026-10-18 eklendi)
Örnek oyunu yazarken çıkan "kullanıcı bunu editörde kolayca yapamazdı" maddeleri (`docs/SON_FENER.md`,
sürtünme günlüğü). Faz C'nin geri kalanından önce, aşağıdaki sırayla yapılır. Var olan maddeye denk
gelenler orada genişletilir, yeniler ilgili bölüme eklenir:

| Sıra | Gereklilik (günlük #) | Plan maddesi |
|---:|---|---|
| 1 | Otomatik karo / terrain: kenar karoları kendiliğinden seçilir (#11) | C3.1 (öne alındı) |
| 2 | Adlı sprite kare aralıkları: `playFrames("kos")`, editörde kare seçici (#2) | **C3.6 yeni** |
| 3 | Prefab örneğinde script ayarı ve bileşen geçersiz kılma (#10) | C1.5 (öne alındı) |
| 4 | Başka nesnenin script'ine erişim: `scriptOf<T>(entity)` (#3) | **C1.14 yeni** |
| 5 | Tween hedefleri: arayüz rengi/konumu, ışık enerjisi/yarıçapı, kamera yakınlığı, ses düzeyi (#4) | **C1.15 yeni** |
| 6 | Üst katman sahne: altındaki sahne de çizilir (yarı saydam duraklatma) (#15) | C1.1 (işleme modu ile) |
| 7 | Eklem zinciri yardımcısı: ip köprü/zincir tek nesneden (#24) | **C3.7 yeni** |
| 8 | Kamera: öne bakma (lookahead) ve ölü bölge (#12) | **C1.16 yeni** |
| 9 | Ayarlar deposu kayıttan ayrı, otomatik kalıcı (`Settings::set/get`) (#8) | C1.12 (kayıt v2 ile) |
| 10 | `spawnBurst` görünüm seçenekleri (karışım, ışıksız, yerçekimi, katman) (#9) | **C1.17 yeni** |
| 11 | Harici IDE: derlerken `compile_commands.json`, kökte `.clangd` (#14) | **C2.13 yeni** |
| 12 | Girdi haritası düzenleyicisi; varsayılanda W hem zıplama hem yukarı (#7) | C1.11 (genişletildi) |
| 13 | Şablonlarla birkaç OFL yazı tipi + editörde yazı tipi önizlemesi (#19) | C1.7 (genişletildi) |
| 14 | Parallax kaymasını katmanın kendi konumuna göre seçeneği + editörde oyun görünümü önizlemesi (#16) | C1.10 (genişletildi) |
| 15 | Nesne başına tek script: Inspector'da "çocuk nesneye ekle" önerisi, belgede kalıp (#23) | C2.1 ile |

### C1. Oyun çalışma zamanı (öncelik 1)
1. **Etkin/görünür bayrakları, işleme modu ve üst katman sahne (C0-6).** Sahne ayarında "üst katman": altındaki sahneler de çizilir. Nesneye `enabled` ve `visible` bayrakları eklenir; hiyerarşide miras alınır. İşleme modu `Pausable/Always/WhenPaused` olur (Godot `process_mode`). Duraklatma menüsü `pushScene` hilesine gerek kalmadan yapılabilir. Bugün entity düzeyinde böyle bir bayrak yok.
2. **`onFixedUpdate` ve fizik interpolasyonu.** Boru hattına sabit adımlı bir script aşaması eklenir. Çizim pozu = önceki ve güncel adım arasında oranlı ara değer; 144 Hz'deki takılma biter. Yeni yaşam döngüsü kancaları: `onReady`, `onEnable/onDisable`, `onLateUpdate`.
3. **Varlık sistemi v2.**
   - UUID + `.meta` yan dosyası; içe aktarma ayarları: filtre/pixel-art, mipmap.
   - Tipli tanıtıcılar: `AssetRef<Texture|Font|Audio|Scene|Shader>`.
   - Referans sayımı ve sahne değişiminde boşaltma.
   - Düzenlenen varlığın sıcak yeniden yüklenmesi.
   - Asenkron yükleme ve `loadSceneAsync` / yükleme ekranı.
4. **Ses veri yolları ve efektler.** Master/Müzik/SFX/UI yolları; ses düzeyi, sessiz, solo. Alçak geçiren filtre, yankı ve gecikme (miniaudio node grafiği). 2D konumsal ses (kaydırma ve uzaklık zayıflaması).
5. **Prefab v2 (C0-3, öne alındı).** Örnek kökünde bileşen ve script özelliği geçersiz kılma, "prefab'a geri dön", hızlı spawn yolu. Son Fener'de plaka→kapı bağlantısı yüzünden plaka prefab olamadı.
6. **Ekran ölçekleme.** Germe modları (canvas/viewport), en-boy oranı (keep/expand/letterbox), pixel-art için tam sayı ölçek ve pixel snap. Proje ayarı olur; bugün kamera pencereyi doğrudan izliyor.
7. **Yazı.** Dinamik glif atlası: bugün sabit karakter kümesi dışındaki her şey (Kiril, CJK) "?" görünüyor. MSDF, zengin metin (renk, kalın, simge), otomatik kaydırma ve sığdırma. Şablonlarla birkaç OFL yazı tipi (piksel, serif, el yazısı) ve editörde yazı tipi önizlemesi (C0-13).
8. **UI v2.** ScrollContainer, metin girişi (LineEdit + IME), Dropdown, TabContainer, GridContainer, tema kaynağı, ipucu.
9. **Yol bulma v2.** Dinamik engeller (artımlı ızgara), yerel kaçınma (RVO), ileride navmesh çokgenleri.
10. **Çizim.**
    - Katman içi y-sort.
    - CanvasLayer: kendi dönüşümü olan kullanıcı katmanları.
    - Işık cull maskeleri ve 16'dan fazla ışık.
    - **SubViewport**: `wip/subviewport` dalını kaynak alıp B8'in "yeni bileşen = 1 dosya" sınaması olarak yeniden yazılır. Kendi hedefini örnekleme koruması eklenir: tilemap, çokgen, malzeme ve parçacık çizimleri, o an çizilen hedefin dokusunu örneklemez.
    - Path2D/PathFollow2D.
    - Parallax: kayma kökü seçeneği (katmanın kendi konumu) ve editörde oyun görünümüyle aynı önizleme (C0-14).
11. **Girdi.** Dokunmatik giriş, oyun içi tuş atama yardımcı API'si ve kalıcılığı. Editörde proje girdi haritası düzenleyicisi (`input.json`); varsayılan haritada W hem `jump` hem `move_up` (C0-12).
12. **Kayıt v2.** Sürümlü kayıtlar; seçilen nesneleri ve alanları otomatik kaydeden `Persist` bileşeni (yansımayı kullanır). Kayıttan ayrı, otomatik kalıcı ayar deposu `Settings::set/get` (C0-9).
13. *(İleride)* Ağ temeli: UDP taşıma + yansıma tabanlı çoğaltma.
14. **Script'ler arası erişim (C0-4).** `scriptOf<T>(Entity)` / `Entity::script<T>()`; hot reload'da tür denetimi (modül değişince eski işaretçi verilmez).
15. **Tween hedefleri (C0-5).** UI rengi/konumu/boyutu, Light2D enerji/yarıçap/renk, kamera yakınlığı/ofseti, ses düzeyi; AnimationPlayer izleri de aynı listeyi kullanır (B8d).
16. **Kamera takibi (C0-8).** Öne bakma (hıza göre), yatay/dikey ölü bölge, yumuşatma; Inspector'da kamera kartı.
17. **Patlama görünümü (C0-10).** `spawnBurst(..., BurstStyle)` ya da prefab'lı patlama: karışım, ışıksız, yerçekimi, katman.

### C2. Editör üretkenliği (öncelik 1)
1. **Çoklu seçim ve çoklu düzenleme.** Yansımaya dayalı genel Inspector alan çizicisi burada yazılır ve ortak alanları gösterir. Görüntü alanında kutu seçimi, toplu dönüşüm.
2. **Pano.** Sahneler arası kes/kopyala/yapıştır (JSON; `duplicateEntity` altyapısı hazır).
3. **Sahne sekmeleri.** Birden çok `SceneDocument`, her biri kendi geçmişiyle. Prefab düzenleme sekmede açılır.
4. **Arama ve gezinme.** Hızlı Aç (Ctrl+P: dosya/sahne/script); `EditorActions` ile beslenen komut paleti; dosyalarda ara; kod editöründe bul/değiştir ve satıra git.
5. **Varlık işlemleri.** Yeniden adlandır/taşı/sil, referanslar UUID ile güncellenir. Disk küçük resim önbelleği (`.myengine/thumbs`). İçe aktarma ayarları Inspector'ı.
6. **Geri alma geçmişi paneli.** Etiketli anlık görüntülerle.
7. **Izgara ve hizalama.** Kalıcı ızgara/snap ayarları, cetvel ve kılavuz çizgileri, diğer nesnelerin kenarına hizalama.
8. **Canlı hata ayıklayıcı.** Ayrı pencerede oynatırken yerel TCP kanalı: sahne ağacı, Inspector'dan okuma/yazma, günlük, performans. Kesme noktaları için "lldb/Visual Studio ile iliştir" düğmesi.
9. **Profiler v2.** Sistem bazında süre (B7'den), doku/VRAM istatistiği, Vulkan/GL GPU zaman damgaları.
10. **Düzenleyiciler.** Kısayol düzenleyici (`EditorActions`'tan), çeviri tablosu düzenleyici (CSV ızgarası), tema renk düzenleyici.
11. **Shader.** Hazır efekt galerisi (açık iş) ve daha dostça shader kartı.
12. **Proje güven sorusu.** Güvenilmeyen projenin script'leri kullanıcı yetkisiyle çalışıyor; açmadan önce sorulur.
13. **Harici IDE desteği (C0-11).** ScriptBuilder derlerken `.myengine/compile_commands.json` yazar, proje köküne `.clangd` önerir; VS Code/CLion'da tamamlama ve hata işaretleri gerçek derlemeyle aynı olur.

### C3. İçerik araçları
1. **Tileset v2 (C0-1, Faz C'nin ilk işi).** Terrain/autotile (Godot terrain sets), dolgu/dikdörtgen/çizgi araçları, çoklu katman, karo başına çarpışma ve gölge şekli, animasyonlu karolar, karo özellikleri.
2. **Animasyon durum makinesi (AnimationTree).** Durumlar, koşullu geçişler, çapraz geçiş, 1D blend space ve grafik editörü.
3. **Path2D eğri editörü.** Hareketli platformlar ve düşman rotaları için.
4. **Sprite araçları.** Sprite sheet dilimleyici, dışa aktarmada atlas paketleyici.
5. *(İleride)* Skeleton2D: kemikler, IK, mesh deformasyonu.
6. **Adlı sprite kareleri (C0-2).** Godot SpriteFrames gibi: sayfa üstünde kare aralıklarına ad verilir (`bekle`, `kos`, `zipla`), hız ve döngü klip başına; script'ten `playFrames("kos")`, editörde ızgara üstünden kare seçici. AnimationTree (C3.2) bu klipleri kullanır.
7. **Eklem zinciri (C0-7).** Tek bileşen: iki uç nokta, halka sayısı, halka prefab'ı/görseli, eklem türü; halkalar ve eklemler çalışma zamanında kurulur, Line2D ile çizilir.

### C4. Platformlar ve dağıtım
1. **Linux.** Script host + AppImage paketi + Linux CI.
2. **Web.** Emscripten + WebGL2 (GLDevice'in GLES3 yolu), script'ler SDK ile wasm'a derlenir, html/zip olarak dışa aktarılır.
3. **İmzalama.** macOS notarization (Developer ID gerekir), Windows Authenticode, dışa aktarılan oyuna özel .exe simgesi (açık iş).
4. *(İleride)* iOS/Android.

### C5. Kalite ve altyapı
1. **CI.** macOS iş akışı (elle tetiklenir, Windows'taki gibi); ASan/UBSan işi; clang-tidy taban çizgisi.
2. **Fuzz.** Sahne JSON'u, `game.pak` ve `project.json` okuyucuları libFuzzer ile denenir; güvenilmeyen içerik için.
3. **Testler.** Ortak `tests/TestHarness.h` (tekrarlanan `CHECK` makrosu birleşir); dev test dosyaları modül bazında bölünür.
4. **Belgeler.** `Script.h`/`Engine.h` yorumlarından API başvuru belgesi üretilir. Script SDK için semver kararlılık politikası.
5. **Çökme işleyici.** Dışa aktarılan oyunda çökmede günlük + mesaj.

---

## D — Bitirme belgesi (planların sonunda; kullanıcı isteği 2026-10-18)

Motor ve Son Fener bitirme projesidir. Planlar bitince **bütün özellikleri listeleyen ve her birinin
altındaki mekanizmanın nasıl çalıştığını anlatan** bir belge hazırlanır.
- **İçerik iskeleti:**
  1. Genel mimari: katmanlar, bağımlılık kuralı, derleme hedefleri.
  2. Kare döngüsü ve sistem boru hattı.
  3. Sahne ve ECS: bileşenler, yansıma, serileştirme, prefab.
  4. Script'ler: C++ hot reload, script host, SDK.
  5. Fizik: Box2D köprüsü, CharacterBody.
  6. Çizim: RHI ve üç arka uç, batch, 2D ışık ve gölge haritası, shader derleyicisi, post-process.
  7. Yol bulma.
  8. Ses.
  9. Arayüz.
  10. Animasyon.
  11. Editör: paneller, geri alma, Oynat oturumu yalıtımı.
  12. Dışa aktarma ve paketleme.
  13. Testler ve doğrulama yöntemleri (altın dosyalar, rhi_parity, uçtan uca oyun testi).
  14. Örnek oyun Son Fener: tasarım, ve motorda bulunan hatalar ve sürtünme günlüğü.
  15. Ölçümler (Godot karşılaştırması, boyutlar).
- **Kaynaklar:** `docs/BUYUK_PLAN.md`'deki adım adım "yapılanlar" notları, `docs/MIMARI.md` (B11'de yeniden
  yazılır), `docs/SON_FENER.md`, `docs/TABAN_CIZGILERI.md`, CHANGELOG'lar.
- **Biçim:** o adıma gelince kullanıcıyla kararlaştırılır (depoda Markdown + teslim için Word/PDF).

## Kritik dosyalar

- **Faz A:**
  - Fizik: `Physics/PhysicsWorld.cpp`, `Physics/PhysicsHelpers.h`, `Physics/PhysicsQuery.cpp`.
  - Script ve sahne: `ECS/Script.h`, `Scene/Scene.cpp`, `Scene/SceneManager.cpp`, `Scene/Timers.cpp`, `Core/Signal.h`, `Scene/SceneSerializer.cpp`, `Scene/Hierarchy.cpp`.
  - Yol bulma ve ses: `Systems/Navigation.cpp`, `Audio/AudioEngine.cpp`.
  - Çizim: `Renderer/RHI/VulkanDevice.cpp`, `Renderer/PostProcess.cpp`, `Renderer/Renderer2D.cpp`.
  - Editör: `Editor/App/EditorApp.cpp`, `Editor/UI/EditorWidgets.cpp`, `Editor/Panels/CodeEditorPanel.cpp`.
- **Faz B:**
  - Derleme ve araçlar: `CMakeLists.txt` (runtime / editör / uygulamalar), `tools/make_script_sdk.py`, `Editor/Tools/ScriptBuilder.cpp` (SDK yolları), `Editor/Tools/CodeCompletion.cpp` (sabit yollar), yeni `tools/check_layers.py`.
  - DLL ve hot reload: `Core/Random.h`, `ECS/ScriptRegistry.h`, `ECS/ScriptModule.cpp`.
  - Çekirdek arayüzler: `Renderer/RHI/GraphicsDevice.h`, `Core/Window.*`, `Scene/Scene.*`, `ECS/Components.h`.
  - Bölünecek büyük dosyalar: `Scene/SceneSerializer.cpp`, `Editor/Panels/InspectorPanel.cpp`, `Editor/EditorApp.*`, `main.cpp`.
  - Belgeler: `docs/MIMARI.md`.
- **Yeniden kullanılacaklar:**
  - `SceneSerializer::duplicateEntity` (pano için).
  - `ECS/ScriptProperties.h` alan türleri (yansıma için).
  - `Editor/Content/AssetTypes.h` (sahne algılama).
  - `Core/SafeCall.h` (geri çağrı koruması).
  - Vulkan'daki kare yuvası erteleme deseni (`VulkanDevice.cpp:2403`, doku silme için).
  - `Hierarchy::world/setWorldPose`.

## Doğrulama

- **Her commit:**
  - `cmake --preset mac-debug && cmake --build build/mac-debug && ctest --test-dir build/mac-debug` (engine_core, gameplay_layer, scene_correctness, demo_game, script_builder, game_exporter).
  - Faz B'den itibaren `architecture_layers` da koşar.
- **Çizim değişiklikleri:** `tools/rhi_parity.sh` ile GL, Metal ve Vulkan'da piksel eşliği.
- **Editör ve arayüz:** `MYENGINE_EDITOR_NO_PERSIST=1 MYENGINE_SCREENSHOT=… MYENGINE_SCREENSHOT_FRAME=40 MYENGINE_SCREENSHOT_EXIT=1` ile ekran görüntüleri (palet, Inspector, çoklu seçim); kullanıcının tercihlerine dokunulmaz.
- **Uçtan uca:**
  - `MyEngine --export templates/platformer --out <scratchpad>` → dışa aktarılan oyun açılır ve `demo_game` testi geçer.
  - B4 sonrası player'da ImGui sembolü olmadığı `nm` ile kontrol edilir.
  - B5 ve B9 sonrası, B0'daki "her şey" script'i üretilen SDK'ya karşı derlenip yüklenir.
- **Serializer:** Faz B boyunca çıktı B0'daki altın dosyalarla birebir aynı kalır; özellikle B8'in her commit'inde karşılaştırılır.
- **Performans:** Faz B sonunda `tools/compare_godot.sh` ile önce/sonra karşılaştırması; prizde, makine boşta, eşzamanlı çalıştırma yok. Gerileme olmamalı.
- **Windows:**
  - DLL sınırı değiştiği için yalnız test işi Faz A sonunda ve B2, B4, B9 sonrasında çalıştırılır.
  - Paket (Setup.exe) kullanıcının tercihiyle en sonda bir kez üretilir (`gh workflow run windows.yml`).
  - Ara test koşuları istenmezse yalnız sonda çalıştırılır; DLL hataları o zaman toplu çıkar.
