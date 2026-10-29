# MyEngine 2D — Bitirme Projesi

## Özellikler ve Mekanizmalar

| | |
|---|---|
| **Proje** | MyEngine 2D: C++17 ile yazılmış 2D oyun motoru, editörü ve örnek oyun (*Son Fener*) |
| **Sürüm** | 5.1.0 |
| **Platformlar** | macOS 12+ (Apple Silicon ve Intel), Windows 10/11 (x64) |
| **Grafik arka uçları** | OpenGL 3.3/4.1, Apple Metal, Vulkan 1.3 (ortak RHI katmanı üzerinden) |
| **Kod tabanı** | ~76 000 satır C++ (motor ~43 500, editör ~32 400) + ~11 300 satır test + ~5 300 satır araç betiği |
| **Doğrulama** | 14 CTest hedefi: 1226 kontrol, 3 fuzz hedefi, 3 mimari/belge denetimi; üç arka uçta piksel eşliği aracı |
| **Belgeler** | `README.md` (kullanım), `docs/MIMARI.md` (mimari), `docs/API.md` (script API başvurusu), `docs/BUYUK_PLAN.md` (plan ve adım adım yapılanlar), `docs/SON_FENER.md` (örnek oyun) |

---

## Özet

MyEngine 2D, masaüstü için 2D oyun geliştirmeye yönelik, editörüyle birlikte gelen bir oyun motorudur. Motor; varlık-bileşen (ECS) tabanlı bir sahne modeli, Box2D v3 üzerine kurulu fizik, üç grafik arka ucunu (OpenGL, Metal, Vulkan) tek bir soyutlamanın arkasında toplayan bir çizim katmanı, 2D ışık ve gölge, Godot'nun `canvas_item` diline benzeyen özel shader'lar, yol bulma, ses veri yolları, arayüz sistemi, animasyon (zaman çizelgesi ve durum makinesi), C++ script'ler için anında yeniden yükleme (hot reload) ve tek dosyalık oyun dışa aktarma sunar.

Projenin hedefi, Godot gibi genel amaçlı bir motorun 2D tarafındaki temel yetenekleri sağlayan; ama bunu **ölçülebilir, test edilebilir ve katmanlı** bir mimariyle yapan bir motor ortaya koymaktır. Bu nedenle her özellik üç şeyle birlikte geliştirildi: (1) başlıksız (pencere açmayan) otomatik testler, (2) editörde ekran görüntüsüyle görsel doğrulama, (3) mimari kuralları denetleyen araçlar. Motorun bütün özelliklerini oynanış içinde kullanan üç bölümlük bir aksiyon-platform oyunu (*Son Fener*) da yalnız motorun genel API'si ile yazıldı ve pencere açmadan baştan sona oynatılan bir uçtan uca teste dönüştürüldü.

Bu belge motorun her özelliğini listeler ve her birinin **altındaki mekanizmanın nasıl çalıştığını** anlatır. Kullanım ayrıntıları README'de, kararların gerekçeleri ve adım adım yapılanlar `docs/BUYUK_PLAN.md`'dedir.

---

## İçindekiler

1. [Giriş ve geliştirme süreci](#1-giriş-ve-geliştirme-süreci)
2. [Genel mimari](#2-genel-mimari)
3. [Kare döngüsü ve sistem boru hattı](#3-kare-döngüsü-ve-sistem-boru-hattı)
4. [Sahne modeli: ECS, sahne ağacı, yansıma, serileştirme, prefab](#4-sahne-modeli)
5. [Script'ler: C++ API, derleme, hot reload, ABI denetimi](#5-scriptler)
6. [Fizik](#6-fizik)
7. [Çizim](#7-çizim)
8. [Yol bulma](#8-yol-bulma)
9. [Ses](#9-ses)
10. [Arayüz (UI)](#10-arayüz-ui)
11. [Animasyon](#11-animasyon)
12. [Girdi, çeviri ve varlık yönetimi](#12-girdi-çeviri-ve-varlık-yönetimi)
13. [Editör](#13-editör)
14. [Dışa aktarma ve dağıtım](#14-dışa-aktarma-ve-dağıtım)
15. [Kalite güvencesi ve doğrulama](#15-kalite-güvencesi-ve-doğrulama)
16. [Örnek oyun: Son Fener](#16-örnek-oyun-son-fener)
17. [Ölçümler](#17-ölçümler)
18. [Sınırlamalar ve gelecek çalışmalar](#18-sınırlamalar-ve-gelecek-çalışmalar)
19. [Sonuç](#19-sonuç)
- [Ek A — Depo yapısı](#ek-a--depo-yapısı)
- [Ek B — Sık kullanılan komutlar](#ek-b--sık-kullanılan-komutlar)
- [Ek C — Terimler](#ek-c--terimler)

---

## 1. Giriş ve geliştirme süreci

### 1.1 Amaç ve kapsam

Motorun hedef kitlesi, kaynak kodla uğraşmadan oyun yapmak isteyen kullanıcıdır: motor indirilip kurulur, açılış ekranından şablonla proje oluşturulur, oyunun davranışı projenin `Scripts/` klasöründeki C++ dosyalarına yazılır ve oyun tek dosya olarak dışa aktarılır. Oynayan kişinin hiçbir şey kurması gerekmez.

Kapsam bilinçli olarak 2D ve masaüstü ile sınırlandı. Karşılaştırma ölçütü olarak Godot 4 alındı: bileşen adları ve davranışları çoğu yerde Godot'nun düğümlerine karşılık gelecek şekilde tasarlandı (Sprite2D, CharacterBody2D, Light2D, AnimationTree, Path2D, SubViewport, CanvasLayer...). Performans da aynı makinede, aynı görüntüyü üreten senaryolarla Godot'ya karşı ölçüldü (§17).

### 1.2 Geliştirme süreci

Depo geçmişi v3.10 sürümüyle başlar; v3.x sürümleri editörün temelini, çok arka uçlu çizimi, ışıkları, shader'ları, sahne ağacını, prefab'ları ve hot reload'u getirdi; v4.0 son kullanıcı dağıtımını (kurulum, projeler, tek dosya oyun) tamamladı. Ardından motorun bütününü kapsayan bir plan (`docs/BUYUK_PLAN.md`) üç fazda uygulandı:

| Faz | Sürüm | İçerik |
|---|---|---|
| **A — Hata düzeltmeleri** | 4.1 | Üç ayrı taramada (çekirdek, çizim/RHI, editör) bulunan ve kodda tek tek doğrulanan hatalar: fizik ↔ dönüşüm eşitlemesi, script yaşam döngüsü, Oynat oturumu yalıtımı, yol bulma, serileştirici, Vulkan kaynak yaşam döngüsü, editör hataları. |
| **B — Katmanlı mimari** | 5.0 | Motor, editör ve ImGui'nin tek kütüphanede olduğu yapıdan katmanlı yapıya geçiş: katman kuralı ve denetimi, ImGui'siz oyun çalıştırıcısı, sistem boru hattı, bileşen yansıması, süreç/oturum ayrımı, script modülü ABI denetimi, editörün bölünmesi. |
| **C — Yeni özellikler** | 5.1 | Örnek oyunun ortaya çıkardığı 15 öncelikli eksik (C0), oyun çalışma zamanı (C1), editör üretkenliği (C2), içerik araçları (C3), pencere simgesi (C4), kalite altyapısı (C5). |

Her alt adım ayrı bir commit oldu ve şu kurallarla ilerledi:

- **Önce test:** davranış değiştiren her adım başlıksız testlerle geldi; faz sonlarında bütün testler, üç arka uçta piksel eşliği ve Windows CI çalıştırıldı.
- **Görsel doğrulama:** editörü etkileyen her değişiklik, editörün otomasyon kancalarıyla (§13.12) belirli bir paneli açıp ekran görüntüsü alınarak denetlendi.
- **Davranış koruma:** mimari değişikliklerde (Faz B) sahne dosyası çıktısının bayt bayt aynı kaldığı altın dosyalarla, sistem çağrı sırasının aynı kaldığı bir sıra testiyle doğrulandı.
- **Belge eşliği:** her adımda README, değişiklik günlüğü ve plan belgesindeki "yapılanlar" satırı güncellendi. Bu belge o satırlardan derlenmiştir.

---

## 2. Genel mimari

### 2.1 Katmanlar ve bağımlılık kuralı

Motor `Engine/` altında katmanlara ayrılır; **klasör = katman**. Bir dosya yalnız kendi katmanını ve altındakileri `#include` edebilir:

```
Core → RHI → Platform → Renderer · Audio → Assets → Scene → Physics → Systems → SceneRender → Gameplay → Runtime → Api
                                                                                                         ↓
                                                                                  Editor/ (oyuna girmez) → Apps/
```

| Katman | Sorumluluk |
|---|---|
| **Core** | Günlük, matematik, sinyal, iş parçacığı havuzu (JobSystem), sanal dosya sistemi (paket okuma), UTF-8, rastgele üreteç, çeviri, geometri (üçgenleme), ekran ölçekleme hesabı. SDL'siz derlenir. |
| **RHI** | Grafik cihaz soyutlaması (`GraphicsDevice`) ve üç somut arka uç: `GLDevice`, `MetalDevice`, `VulkanDevice`. |
| **Platform** | Pencere, girdi, girdi haritası, süreç başlatma, platform klasörleri, yerel soket, çökme işleyicisi. SDL yalnız burada ve RHI'de. |
| **Renderer** | `Renderer2D` (batch'leyici), font ve SDF atlası, zengin metin, shader derleyicisi ve kütüphanesi, ekran efektleri, ışık çekirdeği, geometri (çokgen/çizgi üçgenleme). Sahne bilmez. |
| **Audio** | miniaudio üzerine ses motoru, ses veri yolları ve efektler. Bileşen bilmez. |
| **Assets** | Doku/font önbelleği, `.meta` yan dosyaları, asenkron ön yükleme, atlas. |
| **Scene** | Sahne, varlık, bileşenler, sahne ağacı, yansıma kaydı, serileştirici, prefab, sistem boru hattı, olay/zamanlayıcı/tween, GameData/Settings, Tiled içe aktarma, otomatik karo. |
| **Physics** | Box2D v3 köprüsü, karakter gövdesi, sorgular, tilemap çarpıştırıcıları. |
| **Systems** | Yol bulma, animasyon, durum makinesi, sprite animasyonu, parçacıklar, arayüz, ses kaynakları, yol takipçisi, zincir, kalıcılık. |
| **SceneRender** | Sahneyi çizer: tilemap, sprite, şekil, metin, parçacık, ışık toplama, alt görüntü, tuval katmanı, hata ayıklama çizimi. |
| **Gameplay** | Script kaydı, script sistemi, script modülü yükleyici, modül ABI kimliği. |
| **Runtime** | `Application`, `EngineContext`, `GameSession`, `SceneManager`, oyun başlatıcısı, canlı hata ayıklayıcının oyun ucu. |
| **Api** | Script'lerin cephesi: `<Engine.h>` ve `Gameplay/Script.h`. Motor kodu bunları include etmez. |

Kural `tools/check_layers.py` ile denetlenir: betik bütün `#include` satırlarını ayrıştırır ve izin tablosuna uymayan her include'da hata verir. CTest'te `architecture_layers` adıyla **zorunlu** testtir; ihlal kırmızı testtir. Faz B başında 32 ihlal vardı; döngüler (Scene↔Systems↔Renderer↔Physics, Core→Renderer, Renderer→Scene, RHI→ImGui) tek tek kırılarak sıfıra indirildi. Başlıca kırma teknikleri:

- **Servis listesi:** Sahne fizik dünyasını ve yol bulma durumunu tanımaz; bunlar sahnenin sahip olduğu, tür bilgisi silinmiş bir servis listesindedir (`Scene/SceneService`). Liste kayıt defterinden **sonra** tanımlandığı için ondan önce yok edilir. EnTT'nin bağlam değişkenleri (`registry.ctx()`) bilinçli olarak kullanılmadı: EnTT 3.13 bağlamı bileşen havuzlarından sonra yok eder; fizik dünyasının yıkıcısı havuzları gezdiği için bu tanımsız davranış olurdu.
- **Kanca ile tersine çevirme:** Üst katmanın bilgisi gereken yerde alt katman bir kanca sunar. Örnek: tween sistemi (Scene) "ışık enerjisi" gibi özellikleri bilmez; Runtime açılışta animasyon sisteminin özellik okuyucu/yazıcısını tween'e bağlar (`TweenManager::setPropertyAccess`).
- **Saf veri aktarımı:** Çizim katmanı bileşen değil düz veri alır (`Geometry2D` nokta listesi, `PostProcess` ayar yapısı, `ShaderLibrary` malzeme tanımı).

Ayrıca **değiştirilebilir statik yasağı** vardır: motor başlıkları script SDK'sına girdiği için başlıkta `static`/`inline` değişken ya da satır içi işlevin yerel statiği bulunamaz. Aksi halde script modülü (ya da Windows'ta DLL sınırının öbür yanı) o verinin kendi kopyasını alırdı. Bu hata gerçekten yaşandı: `Random` üretecinin satır içi işlevdeki yerel statiği yüzünden script'ten `Random::seed` çağrısı motorun üretecini etkilemiyordu. `check_layers` bu kalıbı da reddeder.

### 2.2 Derleme hedefleri

Yalnız üç tür hedef vardır:

| Hedef | Tür | İçerik |
|---|---|---|
| `MyEngineRuntime` | Windows'ta paylaşımlı (`MyEngineCore.dll`), macOS'ta statik | Bütün `Engine/` katmanları |
| `myengine_editor` | statik | `Editor/` + Dear ImGui; yalnız editöre bağlanır |
| `MyEngine`, `MyEnginePlayer` | uygulama | Editör ve editörsüz oyun çalıştırıcısı |

Modül başına ayrı kütüphane kurulmadı: tek include kökünde CMake katmanları zaten denetleyemez ve bağımlılık grafiği iki yerde tutulmuş olurdu; denetim `check_layers` ile yapılır. Oyun çalıştırıcısında ImGui ya da editör sembolü bulunmadığını `game_purity` testi `nm` ile doğrular (Faz B4 öncesi çalıştırıcıda 1311 ImGui sembolü vardı; sonra 0).

### 2.3 Süreç düzeyi ve oyun oturumu

Eski yapıda her modül statik tekil nesnelerle çalışıyordu ve oyunun bıraktığı durum (çalan sesler, girdi bağlamaları, rastgele tohum, GameData) editöre ve bir sonraki Oynat'a sızıyordu. Durum iki sınıfa ayrıldı:

| Süreç düzeyi — `Runtime/EngineContext` | Oturum düzeyi — `Runtime/GameSession` |
|---|---|
| pencere ve GPU cihazı | sahne yığını, bekleyen geçişler, kararma |
| Renderer2D batch durumu | GameData değerleri ve kayıt klasörü |
| doku/font önbelleği | rastgele üreteç |
| ses aygıtı | girdi bağlamaları, fare modu, eylem kenarları |
| iş parçacığı havuzu | dil seçimi |
| script modülü, script/sahne fabrikaları | çalan sesler, ses veri yolları, dinleyici, duraklatma |

**EngineContext** açılış sırasını tek yerde yazar (pencere + cihaz → Renderer2D → AssetManager → AudioEngine → JobSystem) ve kapanışı tam tersi sırayla yapar.

**GameSession** editörün her Oynat'ında taze kurulur. Oturuma ait durumu olan her modül bir `beginSession()` sunar: güncel durumunu saklar, oturumun başlangıç durumunu kurar ve bir `SessionScope` nesnesi döndürür. Oturum bitince bu nesneler ters sırayla yok edilir ve durumlar geri yüklenir: önce oyunun sahneleri kapanır (oturum hâlâ etkinken; script `onDestroy`'larının yeni sahne açma istekleri reddedilir), sonra sesler, girdi, dil, GameData ve en son rastgele üreteç. Tasarımda "her modül için geçerli örnek işaretçisi" yaklaşımı reddedildi: script'ler modül yüklenirken kaydolur ve o an hangi bağlam etkinse ona yazılırdı; ayrıca her giriş noktasının (SDL olayları, Inspector düzenlemesi, zamanlayıcı geri çağrıları) bağlam açması gerekir, biri unutulursa sessizce editör durumu okunurdu. Saklama/geri yükleme modeli sık çağrılan koda (`Random::range`, `Input::isActionPressed`) hiç dolaylılık eklemez.

---

## 3. Kare döngüsü ve sistem boru hattı

### 3.1 Bir kare

`Application::run` her karede sırayla: SDL olaylarını işler ve girdi durumunu günceller → `SceneManager::update` ile kararma geçişini ilerletir → görünür sahnelerin `onUpdate(dt)`'sini çağırır → `SceneRenderer` ile çizer → kare sonunda bekleyen sahne geçişlerini uygular (`processPending`) ve oyuncu ayarlarını/tuş atamalarını gerekiyorsa diske yazar.

### 3.2 Sistem boru hattı

Eskiden `Scene::onUpdate` içinde sabit kodlu olan sıra, kayıtlı sistemlerden oluşan bir boru hattına dönüştürüldü (`Scene/SystemPipeline`). Sıra tek yerde, `Runtime/DefaultSystems.cpp`'de yazılıdır; uygulama, editör önizlemesi ve bütün testler aynı kurulumu kullanır. Güncel sıra (22 aşama):

| # | Aşama | Görevi |
|---|---|---|
| 1 | `states` | Etkin/görünür bayraklarını ve işleme modunu ağaç boyunca çözer, etiketleri (`DisabledTag`, `HiddenTag`, `FrozenTag`) günceller, `onEnable/onDisable` çağırır |
| 2 | `persist` | Kalıcı nesnelerin kayıttaki durumunu sahne açılışının ilk karesinde geri koyar |
| 3 | `ui` | Arayüz yerleşimi, fare/klavye/kol etkileşimi, arayüz olayları |
| 4 | `scripts.start` | Yeni script'lerin `onCreate`'i — **fizikten önce**, böylece ilk karedeki temaslar da duyulur |
| 5 | `chains.build` | Eklem zinciri bileşenlerinin halkalarını ve eklemlerini kurar |
| 6 | `paths` | Yol takipçilerini yerleştirir (kinematik platform hız kazansın diye fizikten önce) |
| 7 | `physics` | Sabit adımlı Box2D adımları; her adımdan önce `onFixedUpdate` |
| 8 | `chains.line` | Zincir çizgisini halkalara uydurur |
| 9 | `parallax` | Parallax katmanlarının kayması |
| 10 | `scripts.update` | `onReady` (aynı karede başlayanlar kurulduktan sonra bir kez) ve `onUpdate` |
| 11 | `navigation` | Yol bulma ajanları, dinamik engeller, yerel kaçınma |
| 12 | `animation_tree` | Durum makinesi geçişleri ve parametreler |
| 13 | `sprite_animation` | Sprite karelerinin ilerletilmesi |
| 14 | `particles` | CPU parçacık simülasyonu ve GPU parçacık saatleri |
| 15 | `audio_sources` | Ses kaynaklarının düzeyi, konumu, dinleyici |
| 16 | `timers` | `after`/`every` zamanlayıcıları |
| 17 | `tweens` | Tween'ler |
| 18 | `animation` | AnimationPlayer izleri (script'lerden sonra: aynı özellikte animasyon kazanır) |
| 19 | `animation_tree.blend` | Çapraz geçiş ve 1D karışım ağırlıkları |
| 20 | `scripts.late` | `onLateUpdate` (animasyondan sonra, kameradan önce) |
| 21 | `cameras` | Kamera takibi, öne bakma, ölü bölge, sınırlar, sarsıntı |
| 22 | `destroy_queue` | `destroy()` ile işaretlenen nesnelerin kare sonunda silinmesi |

Oyun kendi sistemini bir sistemin önüne ya da arkasına ekleyebilir (`scene.systems().insertAfter("physics", "ruzgar", fn)`); boru hattı çalışırken eklenen ya da kendini kaldıran sistem güvenlidir. Her aşamanın son süresi ölçülür ve Profiler panelinde sistem başına gösterilir. Faz B'de bu dönüşüm yapılırken her karedeki sistem çağrı sırası bir izleme ile kaydedildi ve öncesiyle karşılaştırıldı (`baseline` testi).

### 3.3 Sabit adım ve fizik interpolasyonu

Fizik saniyede 60 sabit adım atar (`FIXED_TIMESTEP = 1/60`); karede biriken süre kadar adım atılır. `onFixedUpdate` her adımdan önce çağrılır ve içinde uygulanan kuvvetler yalnız o adıma uygulanır. Eskiden kuvvetler kare başına uygulandığı için 30, 60 ve 144 FPS'te farklı sonuç veriyordu; artık kuvvet ve tork bir birikime yazılır ve her sabit adımdan önce uygulanır (test: üç kare hızında aynı sonuç).

120/144 Hz ekranlarda adım sayısı kareye göre 0 ya da 1 olduğundan hareket takılır görünür. **Interpolasyon** yalnız dinamik gövdeler için son iki adımın pozunu saklar; çizimden hemen önce Transform'a aradeğer yazılır, çizimden sonra gerçek değer geri konur. Oyun kodu her zaman gerçek fizik konumunu görür; kamera takibi çizilen pozu izler (`Scene::setRenderPoseProvider`); ışınlanan gövde aradeğerlenmez.

### 3.4 Olaylar, zamanlayıcılar, tween'ler

- **Olay kanalı (`EventBus`):** tür güvenli yayın/dinleme (`emit<HurtPlayer>(...)`, `on<HurtPlayer>(...)`). Sinyal yayını dinleyici listesini kopyalamaz; indeksle gezer, yayın sırasında sökülenleri işaretler (eskiden her yayın `std::function` vektörünü kopyalıyordu ve sökülen dinleyici yine çağrılıyordu).
- **Çarpışma olayları** varlık anahtarlı bir haritada dağıtılır (eskiden her çarpışma bütün dinleyicilere gidiyor, maliyet karesel büyüyordu); toplama, `onCollision` kullanan bir script kaydolduğu anda başlar.
- **Zamanlayıcılar:** `every(0.01)` gibi kare süresinden kısa aralıklarda birikmiş süre tüketilir; tek karede sınırlı sayıda tetikleme yapılır.
- Script'in kurduğu bütün dinleyiciler ve zamanlayıcılar script silinince kendiliğinden kaldırılır.

---

## 4. Sahne modeli

### 4.1 Varlıklar ve bileşenler

Sahne, EnTT kayıt defteri üzerine kurulu bir ECS'tir. `Entity` bir tanıtıcı + sahne işaretçisidir; davranış bileşenlerde ve onları işleyen sistemlerdedir. 49 yerleşik bileşen 16 başlıkta alanlarına göre gruplanmıştır (çekirdek, çizim, fizik, ses, animasyon, durum makinesi, tilemap, parçacık, GPU parçacık, arayüz, yol bulma, yollar, kayıt, script). Ad, dönüşüm, gruplar, prefab bağlantısı ve çocuklar serileştiricinin özel olarak ele aldığı temel parçalardır.

Bir önemli ayrıntı: EnTT havuzları oluşturulma sırasının tersiyle yok eder. Yıkıcısı başka bileşenlere bakan sistemler (ör. script'in `onDestroy`'u nesnenin adına bakar) çökmesin diye sahne kurucusu ad ve dönüşüm havuzlarını ilk oluşturur. Benzer şekilde `destroyEntity` önce script'in `onDestroy`'unu çalıştırır, sonra bileşenleri siler: `onDestroy` çalışırken nesnenin bileşenleri yerindedir.

### 4.2 Sahne ağacı

Godot'nun düğüm ağacının karşılığıdır. `RelationshipComponent` ebeveyni ve sıralı çocuk listesini tutar; `Scene/Hierarchy` 2D afin dünya dönüşümünü (konum, dönüş, ölçek ve eğilme) ebeveynden türetir.

- Ebeveyn değiştirmede `keepWorld` ile nesne dünyada yerinde kalır (yeni yerel dönüşüm, yeni ebeveynin tersi ile hesaplanır). Sıfır ölçekli ebeveynde matris tekildir; bu durumda yerel konum korunur ve çocuğa 0 ölçek yazılmaz.
- Döngü engeli: bir nesne kendi alt ağacına bağlanamaz.
- Silme alt ağaçla birlikte yapılır; `registry.destroy` ile doğrudan silinse bile bir `on_destroy` kancası çocukları da yok eder, ağaçta sarkık bağ kalmaz.
- Çizim sırası Godot ile aynıdır: aynı katmanda ağaç sırası (sonra gelen üstte), her kök kendi alt ağacıyla; dünya dönüşümü ebeveynden bir kez türetilir.
- Kardeş nesneler aynı adı taşımaz (oluşturma, çoğaltma ve taşımada numaralanır).

### 4.3 Etkin, görünür ve işleme modu

`EntityStateComponent` nesnenin etkin/görünür bayraklarını ve işleme modunu (Godot `process_mode`: Duraklatılabilir, Her zaman, Yalnız duraklatılınca, Kapalı, Miras) tutar. `states` sistemi bunları ağaç boyunca çözerek üç etikete indirger: `DisabledTag` (çizilmez, script güncellenmez, fizik gövdesi devre dışı), `HiddenTag` (yalnız çizilmez), `FrozenTag` (oyun duraklatılmışken bu nesne işlenmez). Bütün sistemler ve fizik bu etiketlere uyar; EnTT görünümlerinde `entt::exclude<DisabledTag, FrozenTag>` ile ucuzca dışlanırlar. Böylece duraklatma menüsü ayrı bir sahneye gerek kalmadan, "Her zaman" modundaki bir arayüz nesnesiyle yapılır.

### 4.4 Bileşen yansıması

Eskiden yeni bir bileşen eklemek 5–12 dosyaya elle dokunmak demekti: serileştirici, Inspector menüsü, simgeler, şablonlar, animasyon özellik listesi... Faz B8'de her yerleşik bileşen **tek yerde**, `Scene/Reflection/BuiltinComponents.cpp`'de tanımlandı:

```cpp
out.push_back(describe<Light2DComponent>("Light2D", order += 10, {
    MYENGINE_FIELD(Light2DComponent, color,  "color").animatable("Işık rengi"),
    MYENGINE_FIELD(Light2DComponent, energy, "energy").clampOnLoad(0.f).animatable("Işık gücü"),
    ...
}).menu("Işık", "Işık 2D", "light", "light ışık lamba").entityIcon(60)
  .animation("light", "Işık"));
```

- **`ComponentInfo`**: JSON anahtarı, sıra (yükleme sırası: fizik gövdesi çarpıştırıcılardan önce eklenmeli, çünkü fizik dünyası `on_construct` dinliyor), ekleme/sorgu/silme işlevleri, `afterRead`/`afterWrite` kancaları, editör bilgisi (ad, kategori, simge, arama sözcükleri, hiyerarşi simgesi önceliği).
- **`FieldInfo`**: üye adından farklı olabilen JSON anahtarı, tür, erişim, yazma politikası (her zaman / yalnız varsayılan dışıysa / yalnız true ise), yükleme sınırları, canlandırılabilirlik.
- **Sayı türü korunur:** int `3`, float `3.0` olarak yazılır; nlohmann/json bu ayrımı okuma/yazmada korur.

Bu tek tanımdan üretilenler: sahne dosyası kaydı ve yüklemesi, "Bileşen ekle" menüsü, Inspector kart başlıkları ve simgeleri, hiyerarşi simgeleri, AnimationPlayer'ın "İz ekle" listesi ve özellik okuma/yazma kodu, çoklu düzenlemede ortak alan çizicisi, canlı hata ayıklayıcının uzaktan alan yazması ve kalıcı nesnelerin seçilen bileşenlerinin kaydı. Alanlara sığmayan kısımlar (arayüz kutu stilleri, shader parametreleri, animasyon izleri, tilemap karoları) kancadır; yalnız Script bileşeni tamamen özel kancadır. Dönüşüm sırasında 35 bileşen tek tek çevrildi ve her commit'te altın dosyalar karşılaştırıldı: çıktı bayt bayt aynı kaldı.

### 4.5 Serileştirme

Sahne dosyası girintili JSON'dur; geri alma anlık görüntüleri aynı serileştiricinin sıkışık çıktısıdır.

- **Bayt-kararlılık:** `serialize(deserialize(s)) == s`. EnTT görünümleri ters oluşturma sırasıyla gezdiği için çıktı her kaydet-yükle döngüsünde ters dönüyordu; varlıklar tanıtıcıya göre sıralanır, geçici `id` alanı yazılmaz, sahne adı yüklemede geri gelir. Geri alma (snapshot karşılaştırması) ve dosya farkları buna dayanır.
- **İşlemsel yükleme:** sahne önce geçici bir sahneye okunur; hata olursa mevcut sahne bozulmaz ve neden (`SceneSerializer::lastError`) editörün durum çubuğunda gösterilir.
- **Dayanıklılık:** NaN `null` olarak yazılır; enum adları büyük/küçük harf duyarsız okunur (tek harf yüzünden açılmayan sahne hatası); iç içe derinlik özyinelemeden **önce** ölçülür ve 128 ile sınırlıdır (Windows Debug'da 1 MB yığın, 400 seviyeli bozuk bir dosyada taşıyordu); karo sayısı uyuşmayan tilemap, eksik isteğe bağlı anahtarlar ve aralık dışı değerler düzeltilerek okunur.
- **Fuzz ile sertleştirme:** sahne okuyucusu bozuk girdilerle sürekli denenir (§15.4).

### 4.6 Prefab'lar

Prefab, tek köklü bir sahne dosyasıdır (`.prefab.json`); sahneye **bağlı örnek** olarak konur. Sahne dosyasında örnek yalnız bir referanstır:

```json
{ "Tag": { "name": "Plaka2" }, "Transform": { ... },
  "Prefab": { "source": "plaka.prefab.json",
              "overrides": { "Script": { "properties": { "kapi": "Kapi2" } } },
              "removed": [ "AudioSource" ] } }
```

- **Geçersiz kılma:** örnek kökünün bileşenleri düzenlenebilir. Kaydederken prefab'ın **taze kurulmuş kökünden** fark çıkarılır ve bileşen içinde JSON merge patch olarak yazılır; silinen bileşenler `removed` listesindedir. Prefab düzenlenince örnekte değiştirilmemiş alanlar yine güncellenir. Taban prefab ayrıştırılmış haliyle önbellekte tutulur, dosya değişince düşer. Prefab'dan bir bileşen sonradan silinmişse ilgili fark uyarıyla atlanır; kaynağı kayıp örnek farkını olduğu gibi saklar.
- **Hızlı spawn:** eskiden her `spawn` çağrısı sahne boyutunda maliyetliydi ve prefab'ı iki kez kuruyordu; prefab ayrıştırılmış JSON olarak önbelleğe alınır, yeni nesneler `on_construct` ile izlenir (10 bin nesneli sahnede 100 spawn testi).
- İç içe prefab'lar, kendini içeren prefab'a karşı döngü koruması ve kaynağı silinmiş örnek için referansı koruyan yer tutucu vardır.

### 4.7 Sahneler arası veri ve kayıt

- **SceneManager:** dosya tabanlı geçişler (`loadScene`, `pushSceneFile`, `pop`, `reloadScene`), isteğe bağlı kararma; geçişler kare sonunda uygulanır, önce eski sahne kapanır. Sahne yığını bir vektördür; **üst katman** işaretli sahne alttakini örtmez: `visibleScenes()` alttan üste ilk opak sahneye kadar olanları verir ve hepsi çizilir (yarı saydam duraklatma menüsü).
- **Asenkron yükleme:** `loadSceneAsync` sahnenin ve prefab'larının görsellerini ayrı bir iş parçacığında çözer, ana iş parçacığı karede en çok 8 dokuyu GPU'ya yükler; hepsi hazır olunca sahne açılır. Yığın tamamen değişince yeni sahnelerin kullanmadığı dokular bırakılır.
- **GameData:** sahneler arası anahtar-değer deposu; diske birden çok yuva olarak atomik yazılır (yarım kayıt kalmaz), kayıt sürümü (`setVersion`/`loadedVersion`) eski kayıtların çevrilmesini sağlar.
- **Settings:** oyuncu ayarları ayrı ve kendiliğinden kalıcı bir depodur (`player.settings.json`); kayıt yüklemek ayarlara dokunmaz. Değişiklikler kare sonunda toplu yazılır.
- **Kalıcı nesneler (`PersistComponent`):** nesnenin konumu ve seçilen bileşenleri (yansımayla) kayda kendiliğinden girer; oyunda yok edilen nesne kayıtta `{"removed":true}` olarak kalır (toplanan altın, kırılan kutu). Sahne kapanırken (script'ler kapanmadan önce çalışan bir servis kancasıyla) ve `saveGame()` anında yazılır, sahne açılınca ilk karede script'ler başlamadan geri konur.

---

## 5. Script'ler

### 5.1 Neden C++ ve nasıl bir API

Oyun davranışı için ikinci bir dil (Lua, C#) eklenmedi: script'ler C++17'dir ve motorla aynı derleyiciyle derlenir. Böylece hata ayıklayıcı, profil araçları ve motorun bütün türleri doğrudan kullanılır; bunun karşılığında derleme süresi ve ABI uyumu çözülmesi gereken iki sorun olarak ortaya çıkar (§5.3, §5.5).

Bir script `Script` tabanından türer ve yalnız `<Engine.h>` include eder:

```cpp
#include <Engine.h>

struct DusmanScript : Script {
    float hiz = 120.f;
    void properties(ScriptProperties& p) override { p.add("hiz", hiz, 0.f, 600.f, "Yürüme hızı (px/sn)"); }
    void onCreate() override {
        addToGroup("dusman");
        onCollision([this](Entity diger) { if (inGroup(diger, "mermi")) destroy(); });
    }
    void onUpdate(float dt) override {
        if (Entity oyuncu = find("Player"); oyuncu && isNear(oyuncu, 300.f)) moveToward(oyuncu, hiz * dt);
    }
};
MYENGINE_REGISTER_SCRIPT(DusmanScript, "Dusman");
```

- **Kayıt:** `MYENGINE_REGISTER_SCRIPT` statik bir kayıt nesnesi tanımlar; modül yüklenince script fabrikası `ScriptRegistry`'ye eklenir. Sahne dosyası script'in yalnız **adını** ve nesneye özel özelliklerini saklar; script ilk başlatılışında adıyla bağlanır (geç bağlama), bu yüzden modül değişse de sahneler bozulmaz.
- **Yaşam döngüsü:** `onCreate`, `onReady`, `onUpdate`, `onFixedUpdate`, `onLateUpdate`, `onEnable/onDisable`, `onDestroy` (§3.2'deki aşamalarda çağrılır). `onCreate`'i istisna atan script bir kez başarısız işaretlenir ve her kare yeniden kurulmaz. `spawn` ile oluşturulan nesnenin script'i hemen başlatılır (Godot'daki `add_child` → `_ready` gibi): fizik gövdesi ve dinleyicileri aynı karede hazırdır.
- **Özellikler (`properties`):** bildirilen değişkenler Inspector'da kaydırıcı, onay kutusu, renk ya da yazı olarak görünür; değer nesneye özel kaydedilir ve `onCreate`'ten önce konur. Oynarken kart canlı değeri gösterir ve değişiklik anında uygulanır.
- **Script tabanı** 160'tan fazla kısayol sunar: dönüşüm ve sahne ağacı, bileşenler, arama ve gruplar, girdi eylemleri, fizik (hız, itme, ışın, örtüşme, `moveAndSlide`), zamanlayıcılar, tween'ler, olaylar, sahne geçişleri, kayıt, ses, kamera, arayüz, animasyon ve durum makinesi, yol bulma, başka nesnenin script'ine erişim (`scriptOf<T>`, gerekirse o nesnenin script'ini o anda başlatır ve `dynamic_cast` ile tür denetler). Tam liste `docs/API.md`'dedir; bu belge başlık yorumlarından üretilir (§15.6).

### 5.2 Script derleyicisi (ScriptBuilder)

Kullanıcının makinesinde CMake ya da motorun kaynak kodu yoktur. `Editor/Tools/ScriptBuilder` derleyiciyi **doğrudan** çağırır: macOS'ta Xcode Komut Satırı Araçları'nın `clang++`'ı, Windows'ta Visual Studio Build Tools'un `cl.exe`'si (vswhere ile bulunur). Başlıklar ve derleme bayrakları uygulamayla gelen **script SDK'sından** okunur (`tools/make_script_sdk.py` paketlemede üretir).

- **Artımlı ve paralel:** her kaynak için derleyicinin bağımlılık çıktısı saklanır; yalnız kendisi ya da include ettiği bir başlık değişen dosyalar yeniden derlenir, dosyalar paralel derlenir.
- **Hata satırları** proje köküne göre yazılır ve Konsol'da tıklanınca dosya o satırda açılır.
- **Yazarken denetim:** kod editöründe kaydedilmemiş metin arka planda yalnız sözdizimi/anlam denetiminden geçer; metin `#line` yönergesiyle asıl dosyanın adı ve satırlarıyla derleyiciye verilir, böylece hatalar doğru satırda işaretlenir. Başlıktaki hata `#include` satırına bağlanır.
- **Harici IDE:** her derlemede `.myengine/compile_commands.json` yazılır ve kökte yoksa bir `.clangd` oluşturulur; VS Code/CLion'daki tamamlama editördeki derlemeyle aynı olur.
- **Kod tamamlama:** öneriler motorun kendi başlıklarından okunur (Script yöntemleri imza ve açıklamalarıyla, `Input::`/`GameData::`/`Math::` kapsamları, enum değerleri); tırnak içinde bağlama göre öneri gelir (`playSound("…")` ses dosyalarını, `spawn("…")` prefab'ları, `find("…")` sahnedeki nesne adlarını önerir).

### 5.3 Modül yükleme ve platform farkı

Script'ler `GameScripts.dylib/.dll` modülüne derlenir. İki platformda motor sembollerinin modüle açılma biçimi farklıdır:

- **macOS:** editör ve oyun çalıştırıcısı bir "script host"tur: motor çalıştırılabilir dosyanın içindedir, sembolleri dışa açıktır ve modül `-undefined dynamic_lookup` ile bağlanır. Böylece motor durumunun tek kopyası vardır.
- **Windows:** motor `MyEngineCore.dll`'dir; modül ona bağlanır. DLL sınırından görünen statik verili sınıflar `MYENGINE_API` ile dışa aktarılır.

`Gameplay/ScriptModule` modülü her yüklemede **benzersiz bir geçici kopyadan** açar: derleme asıl dosyanın üstüne yazabilir ve işletim sistemi eski kodu önbellekten vermez.

### 5.4 Anında yeniden yükleme (hot reload)

Editör `Scripts/` klasörünü izler. Bir dosya kaydedilince (editörün kendi kod editöründe ya da harici bir editörde):

1. Değişen dosyalar arka planda derlenir; durum çubuğunda **SCRIPT DERLENİYOR** görünür.
2. Derleme başarılıysa: oyun oynanıyorsa durdurulur; bütün sahnelerdeki script örnekleri bırakılır (`ScriptRegistry::releaseBindings`), bekleyen sahne işlemleri uygulanır (kapatılmış modülün koduna dokunan sahne kalmasın diye), eski modül kapanır, yenisi açılır.
3. Script'ler sahnelerde **adlarıyla** yeniden bağlanır; özellik değerleri sahne verisinde durduğu için korunur. Oynanıyorsa oyun yeni kodla baştan başlar.
4. Derleme hatasında eski kod çalışmaya devam eder; hata Konsol'a ve **SCRIPT HATASI** rozetine düşer.

Proje değişiminde, süren bir derleme varsa modül bırakılmadan **önce** onun bitmesi beklenir (aksi halde eski projenin modülü yeni projede yüklenebiliyordu; C2.12'de bulunan bir yarış).

### 5.5 Modül ABI denetimi

C++ script'lerin en tehlikeli hata biçimi sessiz ABI uyuşmazlığıdır: motor güncellenmiş ama modül eski başlıklarla derlenmişse modül bileşenleri yanlış ofsetlerden okur; ya da bir modül motor kodunu kendine gömmüşse statik verinin ikinci bir kopyasına yazar. Bunu önlemek için ScriptBuilder her modüle üretilmiş bir `myengine_module_abi()` işlevi ekler (`Gameplay/ModuleAbi.h`). İşlev iki şey döndürür:

- **layout:** script'lerin doğrudan kullandığı türlerin (`ScriptBase`, `Entity`, `Scene`, dönüşüm, sprite, gövde, kamera, ses kaynağı...) boyutlarının ve elle artırılan bir **arayüz sürümünün** FNV-1a özeti. Sanal tabloya işlev eklemek boyutu değiştirmediği için arayüz sürümü elle artırılır (2: `onEnable/onDisable`, 3: `onReady/onFixedUpdate/onLateUpdate`).
- **probe:** bir motor işlevinin modülden görülen adresi (macOS'ta motorunkiyle aynı olmalı).

Yükleyici bunları motorun kendi değerleriyle karşılaştırır; uyuşmazsa modülün kayıtlarını siler, modülü kapatır ve "script'leri yeniden derleyin" iletisi verir. Editör kaynakları kendiliğinden yeniden derler.

### 5.6 Proje güveni

Bir projenin script'leri editörün içinde kullanıcının yetkisiyle çalışır; internetten indirilen bir proje, programını çalıştırmak kadar risklidir. Bu yüzden bu bilgisayarda ilk kez açılan ve kodu olan (`Scripts/` kaynağı ya da derlenmiş modülü bulunan) bir proje açılmadan önce sorulur: **Güven ve aç**, **Kısıtlı modda aç** (sahneler incelenip düzenlenebilir ama hiçbir proje kodu derlenmez ya da yüklenmez; Oynat, ayrı pencere ve dışa aktarma kapalıdır) ya da **Vazgeç**. Güvenilen projeler, proje klasörünün değil kullanıcının ayar klasöründeki `trusted_projects.json`'da kanonik yolla tutulur; proje kendini güvenilir ilan edemez. Kullanıcının kendi oluşturduğu ve kodsuz projeler sorulmaz.

---

## 6. Fizik

### 6.1 Box2D köprüsü

Fizik Box2D v3 ile çalışır. Ölçek 1 metre = 32 pikseldir; editörde ve script'lerde her şey piksel cinsindendir. `Physics/PhysicsWorld` bir sahne servisidir; gövde ve çarpıştırıcı bileşenlerinin `on_construct/on_destroy/on_update` sinyallerini dinleyerek Box2D gövdelerini ve şekillerini kurar, değiştirir ve kaldırır.

- **Çarpıştırıcılar:** kutu, daire, kapsül, çokgen (içbükey çokgen kulak kırpma ile üçgenlere ayrılır), kenar zinciri (açık ya da kapalı). Kutu/daire ofsetleri aynalı ölçekte doğru tarafa düşer.
- **Tek yönlü platform:** kutu, çokgen ve kenar çarpıştırıcıları yalnız üstten çarpışabilir; platform döndürülmüşse "üst" onun yukarı yönüdür.
- **Çarpışma katmanları:** 16 adlandırılabilir katman; her şeklin kategori ve maske bitleri vardır.
- **Canlı değişiklik:** oyun sırasında değiştirilen yerçekimi çarpanı, sensörlük, maske, boyut, sürtünme gibi ayarlar bir özet anahtarla karşılaştırılır ve Box2D'ye `b2Body_Set*`/`b2Shape_Set*` ile yazılır. Canlı gövdeye eklenen çarpıştırıcı gövdeyi baştan kurmaz, var olan gövdeye eklenir.
- **NaN koruması:** Box2D'ye NaN/sonsuz değer gitmez; değer reddedilir ve günlüğe yazılır.

### 6.2 Dönüşüm ↔ gövde eşitlemesi (iki yönlü)

Faz A'nın en ağır hata grubu buydu: script'in `setPosition`'ı, tween ya da animasyon kök gövdeyi hiç taşımıyordu; tween'le hareket ettirilen bir platformun çarpıştırıcısı yerinde kalıyordu. Çözüm, her gövdede **son eşitlenen dönüşümü** (`runtimeSyncedPose`) bir çalışma zamanı alanında saklamaktır. Her adımdan önce:

- Dönüşüm bu değerden **farklıysa**, onu oyun kodu (script, tween, animasyon, Inspector) değiştirmiştir ve gövde dönüşüme taşınır:
  - statik gövde ışınlanır;
  - dinamik gövde ışınlanır ve uyanır (hızı korunur);
  - **kinematik gövde bu karenin adımları boyunca hızla hedefe sürülür** (`b2Body_SetTargetTransform`). Gövde gerçek bir hız kazandığı için üstündeki karakteri ve kutuları taşır, önündekileri iter. Adım başına 4 metreden (128 px) uzun yol ise ışınlama sayılır (platformu yerine sıfırlamak, yeniden doğurmak); aksi halde Box2D'nin hız sınırına takılıp kesiliyordu.
- Dönüşüm aynıysa ama gövde başka yerdeyse, gövdeyi bir Box2D çağrısı oynatmıştır; dönüşüm gövdeye uyar.

Adımdan sonra yalnız **bu adımda hareket eden** gövdelerin dönüşümü ECS'e yazılır (Box2D hareket olayları; eskiden her kare bütün gövdeler sorgulanıyordu). Ağaçtaki statik/kinematik çocuk gövdeler ebeveynlerini izler; dinamik çocuk gövde izlemez (Godot RigidBody2D gibi), ebeveyni hareket ederse yerel dönüşümü gövdenin dünya pozundan yeniden hesaplanır.

### 6.3 Karakter gövdesi

`CharacterBodyComponent` Godot'daki CharacterBody2D'nin karşılığıdır: kinematik bir gövdeyi script'in verdiği hızla `moveAndSlide(dt)` ile yürütür. Algoritma kapsülü hareket yönünde süpürür (`b2World_CastShape`), ilk değdiği yere kadar ilerler, çevresindeki temas düzlemlerini toplar ve kalan hareketi Box2D'nin düzlem çözücüsüyle (`b2SolvePlanes`) en çok 5 yinelemede yüzeylere kaydırır; Box2D'nin kendi "mover" yaklaşımıyla aynıdır. Başta değen şekil süpürmeyi durdurmaz, onu düzlem çözücü ele alır; tek yönlü platform, karakter yukarı giderken ya da yüzey normali yukarı bakmıyorken yok sayılır. Böylece karakter duvarda durur, yokuş çıkar, inerken zeminden kopmaz (zemine yapışma), eğimde dururken kaymaz, tavana çarpınca zıplaması kesilir, tek yönlü platformlara alttan geçip üstüne konar, hareketli platformun hızını devralır ve dinamik nesneleri iter. `isOnFloor`, `isOnWall(yön)`, `isOnCeiling` son hareketten okunur.

### 6.4 Eklemler ve zincir

`JointComponent` menteşe, yay, ip, ray, kaynak ve tekerlek eklemlerini (sınırlar ve motorlarla) kurar. Bağlı nesne adı ya da grupla verilir; bağlı gövde silindikten sonra eklem aynı adı taşıyan başka bir nesneye sessizce bağlanmaz.

`JointChainComponent` tek nesneden ip köprü, zincir ya da sarkan ip kurar: oyun başlarken `chains.build` aşaması halkaları dinamik gövdeler olarak zincir nesnesinin çocukları biçiminde oluşturur ve menteşe eklemleriyle bağlar; uçlar dünyaya, bir nesneye ya da serbest bırakılır. Halkaların planlanan yerleri gevşeklikten hesaplanan sığ bir paraboldür; `chains.line` aşaması çizgiyi her kare halkalara uydurur.

### 6.5 Sorgular

`raycast` (en yakın engel), `overlapCircle/overlapBox` ve `overlaps(diger)` dünya konumlarıyla çalışır. Örtüşme sorguları eskiden yalnız sınır kutusu (AABB) denetliyordu; artık `b2World_OverlapShape` ile kesin şekil testi yapılır.

### 6.6 Çok çekirdekli adım

`Core/JobSystem` motorun ortak iş parçacığı havuzudur (paralel-for; Apple Silicon'da performans çekirdeği sayısı kadar işçi). Box2D v3'ün görev arayüzü bu havuza bağlanır. Uyanık gövde sayısı 128'in altındayken adım seri kalır (küçük oyunlarda eşgüdüm maliyeti olmasın diye). Seri ve paralel sonuçlar **bit bit aynıdır** (test edildi). 10 000 gövdede adım süresi 5,7 ms'den 2,5 ms'ye indi.

### 6.7 Tilemap çarpıştırıcıları

Hücre başına bir kutu hem yavaştır hem de karakterin kutu dikişlerine takılmasına (ghost collision) yol açar. `Physics/TilemapColliders` dolu hücreleri **greedy meshing** ile birleştirir: önce satır boyunca en uzun koşular, sonra aynı genişlikteki koşular dikeyde birleştirilir (örnek haritada 68 hücre → 14 kutu). Karo ayarlarıyla (§7.5) şekiller çeşitlenir: dolu karolar greedy birleşir; tek yönlü ve yarım karolar satır boyunca birleşir (tek yönlü karo, üst çeyrek yüksekliğinde tek yönlü bir kutudur); rampalar hücre başına bir üçgen çokgen olur. Üretim yalnız Oynat kopyasında yapılır, düzenlenen sahne kirlenmez; script kazdığında `TilemapRenderer::rebuildColliders` yeniden üretir.

---

## 7. Çizim

### 7.1 RHI: üç arka uç, tek arayüz

Çizim işi **RHI** (Render Hardware Interface) adlı ince bir soyutlamanın arkasındadır. `GraphicsDevice` arayüzü doku, render hedefi, instance/köşe tamponu, shader ve çizim komutlarını tanımlar; üç somut arka uç vardır:

| Arka uç | Ayrıntı |
|---|---|
| `GLDevice` | OpenGL 3.3 Core (macOS'ta 4.1 Core); doku/program/VAO/uniform durum önbelleği, halka köşe tamponu |
| `MetalDevice` | Objective-C++; MSL çalışma anında derlenir; kare başına büyüyen instance arenası, karışım modu × hedef biçimi başına pipeline önbelleği, yarım hassasiyetli fragment shader'ı |
| `VulkanDevice` | Vulkan 1.3, `VK_KHR_dynamic_rendering` (macOS'ta MoltenVK); gömülü SPIR-V; büyüyebilen descriptor havuzları, aynı doku kümesi için ortak descriptor set |

Arka uç çalışma anında seçilir (proje ayarı, `MYENGINE_RHI` değişkeni ya da platform varsayılanı); kurulamazsa diğerine düşülür. Metal ve Vulkan'ın Y ekseni ve derinlik aralığı farkı shader'da giderilir; motor matematiği her arka uçta aynıdır. Köşe/instance düzeni üç arka ucun shader'ında elle tekrarlandığı için `static_assert`'lerle derleme zamanında kilitlenir.

Kaynak yaşam döngüsünde iki önemli mekanizma vardır:

- **Ertelenmiş silme:** Vulkan'da bir doku ya da render hedefi, o an kaydedilen karenin komutları tarafından kullanılıyor olabilir. Silme istekleri kare yuvasına ertelenir ve yuvanın çiti (fence) geçilince yapılır (A6.1; alt görüntü dalındaki çökmenin nedeni buydu).
- **Nesil sayaçlı tanıtıcılar:** doku tanıtıcısı silindikten sonra yeniden kullanılırsa eski tanıtıcı başka bir resmi çizmesin diye tanıtıcılarda nesil sayacı vardır; bayat tanıtıcı geçersiz döner. `Renderer2D::destroyTexture` dokuyu kullanan, henüz çizilmemiş batch'i önce çizer.

ImGui RHI'nin parçası değildir (Faz B3): RHI yalnız dar bir **yerel erişim** API'si sunar (yerel doku tanıtıcısı, Metal cihazı ve etkin encoder, Vulkan kuyruğu ve etkin komut tamponu, "geçerli geçişe dış kod kaydet" çağrısı, doku-silindi geri çağrısı); ImGui'nin üç arka ucu editör tarafında bunu kullanır.

### 7.2 Renderer2D: batch'leme

- **Quad başına tek instance:** her sprite 4 köşe (4 × 40 B) yerine tek bir 64 baytlık `QuadInstance` yazar: dünya merkezi, 2×2 eksen matrisi (genişlik/yükseklik, dönüş, ölçek, aynalama ve eğilme tek biçimde), UV dikdörtgeni (negatif = çevirme) ve dört RGBA8 köşe rengi. Köşeleri vertex shader üretir. Yazılan veri %60 azaldı; gradient, çizgi ve eğik çizim aynı tek yoldan geçer.
- **Matrissiz 2D yol:** dönüşsüz sprite matris kurmaz; dönüşlü sprite tek sin/cos ile eksenleri hesaplar.
- **Doku yuvaları:** bir batch en çok 16 doku taşır; 15. yuva gölge haritasına ayrılmıştır. Batch'in bölünme nedeni (quad kapasitesi, doku yuvası, karışım modu, shader) Profiler'da gösterilir.
- **Karışım modları:** Normal, Toplama, Çıkarma, Çarpma; shader'lar ön-çarpılmış renk üretir. **Örnekleme** çizim başınadır (filtre: doku/keskin/yumuşak; kenar: kapalı/tekrarla/aynala).
- **Genel üçgen yolu:** çokgen ve çizgiler `MeshVertex` ile aynı batch'e girer; quad'larla aynı doku yuvalarını paylaşır, çizim sırası korunur, ışık ve karışım aynıdır.
- **Kalıcı instance tamponları:** tilemap parçaları gibi her kare yeniden üretilmeyen geometri GPU'da kalır.
- **Doku görünümleri (atlas):** bir doku tanıtıcısı başka bir dokunun bir bölgesini gösterebilir. Sprite çizim işlevleri görünümü çözüp atlas dokusunu ve bölgeye çevrilmiş UV'yi kullanır (sprite karesi, 9 dilim, çevirme dahil). Dışa aktarılan oyunda küçük sprite görselleri böyle tek atlasa toplanır (§14.4).

### 7.3 Sahne çizimi (SceneRenderer)

`SceneRender/SceneRenderer` oyunun, editörün ve ölçüm aracının ortak çizim yoludur:

1. **Kamera ve culling:** kameranın dünya AABB'si ters VP ile hesaplanır; sprite'lar konservatif yarıçapla (en büyük yarı kenar × √2, her dönüşü kapsar) elenir, tilemap yalnız görünür hücre aralığını çizer. Elenen sayı Profiler'da görünür.
2. **Katman kovaları:** 16 çizim katmanı; aynı katmanda ağaç sırası. **Y-sıralı katmanlar** (sahne ayarında bit maskesi) kovayı dünya y'sine göre kararlı sıralar; sprite'ın sıralama noktası bunu kaydırır (kuşbakışı oyunda karakter ağacın önünden/arkasından geçer).
3. Tilemap'ler, sprite'lar, çokgen/çizgiler, metinler ve parçacıklar aynı sırada batch'lenir.
4. **Işık** (§7.6) ve **ekran efektleri** (§7.8) uygulanır.
5. **Tuval katmanları** (`CanvasLayerComponent`): kök nesnenin altındaki çizimler dünya geçişinden çıkarılır ve efektlerden sonra, arayüzden önce kendi geçişinde ekran piksel uzayında (ya da isteğe bağlı kamerayla kayarak) çizilir (HUD'da canlı sprite'lar, sinematik bantlar).
6. **Arayüz** en son çizilir.

**Alt görüntüler** (`SubViewportComponent`, Godot SubViewport) ana çizimden önce sahneyi kendi render hedeflerine çizer (kamera adı ya da konum + yakınlık; her kare / bir kez / kapalı). Dokuları `viewport:<ad>` sanal yoluyla sprite, çokgen, arayüz resmi ya da malzeme dokusu olarak kullanılır (mini harita, ayna, oyun içi ekran). **Geri besleme koruması** tek noktadadır: o an çizilen hedefin dokusu bir batch yuvasına istenirse yerine 1×1 saydam doku verilir (`Renderer2D::setFeedbackGuard`); bir hedef kendi dokusunu örneklemez.

### 7.4 Tilemap

`TilemapComponent` ızgara tabanlı haritadır (satır 0 üstte; nesnenin konumu sol üst köşe, Tiled ile aynı köken). `TilemapRenderer` haritayı 32×32 hücrelik **parçalara** böler; her parça bir kez GPU'daki kalıcı tampona yüklenir ve yalnız içeriği değişen parça yeniden yüklenir (200×200 haritada sahne CPU süresi ~0,5 ms → ~0,1 ms; Godot'nun quadrant'larına benzer). Parçalar dünya uzayında üretilir: haritanın (0,0) dışındayken ışığı kaymış yerde görmesi hatası (Son Fener'de bulundu) böyle giderildi.

**Animasyonlu karolar:** karo ayarındaki kare listesi bir "karo → kare" eşleme tablosuna çevrilir; kare, shader saatinden seçilir ve parça özeti çizilen kareden hesaplanır; yalnız animasyonlu parçalar yeniden kurulur.

**Otomatik karo (terrain):** `Scene/Autotile` Godot terrain set'lerinin karşılığıdır. *Kenar 16* modu dört komşuya bakar (maske bitleri K=1, D=2, G=4, B=8); *Blob 47* köşeleri de sayar, ama bir köşe ancak iki yanındaki kenar da doluysa sayılır (256 olası maske 47 karoya iner). Bir maskeye birden çok karo verilirse çeşit olarak kullanılır ve hücrenin konumundan özetle seçilir (yeniden boyamada değişmez). Eksik maske en yakın tanımlı karoya düşer. Boyama, silme, çizgi, dikdörtgen ve dolgu araçları terrain ile de çalışır; silinen hücrenin komşuları yeniden seçilir.

### 7.5 Karo ayarları

Karo setinin yanındaki `.tileset.json` dosyası terrain'lerle birlikte karo başına ayarları da tutar: çarpışma şekli (dolu, yok, tek yönlü, üst yarı, alt yarı, sağa/sola rampa), gölge düşürüp düşürmediği, animasyon kareleri ve hızı, serbest özellikler (`tur = lav`, `hasar = 2`). Bu ayarlar çarpıştırıcı üretimine (§6.7), gölge dış hattına (gölgesiz karolar girmez), yol bulmaya (çarpışmasız ve tek yönlü karolar engel değildir) ve script'lere (`Autotile::tileProperty`) yansır. Tiled'dan aktarılan haritaların karo animasyonları ve özellikleri de bu ayarlara çevrilir.

### 7.6 2D ışık ve gölge

Aydınlatma **ileri (forward)** yöntemle batch'in fragment shader'ında yapılır: her piksel karedeki görünür ışıkları dolaşır. Ekranda aynı anda en çok 32 ışık etkilidir (daha fazlası varsa görüş merkezine en yakın 32'si seçilir). Işık başına renk, enerji, yarıçap, zayıflama ve yükseklik vardır; ışıksız yerlerin rengi ortam ışığıdır (Godot CanvasModulate). Sahnede ışık yoksa ve ortam beyazsa aydınlatma tamamen kapalıdır, maliyeti sıfırdır.

**Gölgeler kutupsal gölge haritasıyla** yapılır:

1. Işık engelleyicilerin (çokgenler) ve gölge düşüren tilemap'lerin dış hatları dünya uzayında toplanır (`SceneRender/LightGather`). Tilemap dış hattı birleşik kenarlardan oluşur ve karo dizisi değişmedikçe önbellekte kalır.
2. Her ışık için 1024 açı dilimlik bir harita kurulur: her dilime o yönde ışığa en yakın engelin uzaklığı (16 bit) yazılır. Harita CPU'da, ışık başına **paralel** kurulur (JobSystem) ve üç arka uçta aynıdır.
3. Haritalar tek bir dokunun satırlarıdır (batch'in 15. yuvası). Fragment shader pikselin ışığa göre açısını ve uzaklığını hesaplar, haritadaki uzaklıkla karşılaştırır ve 5 örnekle yumuşatır.
4. *Önü aydınlık* seçeneği (Godot cull_mode) nesnenin ışığa bakan yüzünü aydınlık bırakır; gölge nesnenin arkasından başlar.

**Normal map**'li sprite'larda ışık yüzeydeki kabartmayı gösterir; normal, sprite'ın eksen matrisiyle döndürüldüğü için dönen ya da aynalanan sprite'ta da doğru yöndedir. **Işık katman maskesi** ile bir ışık yalnız seçili çizim katmanlarını aydınlatır; katman başında aydınlatma bloğu süzülmüş kopyayla değiştirilir. **Işıktan etkilenmez** seçeneği arayüz, ateş ve parlayan nesneler içindir.

### 7.7 Özel shader'lar

Kullanıcı Godot'nun `canvas_item` diline benzeyen `.shader` dosyaları yazar (`shader_type`, `render_mode`, ipuçlu `uniform`'lar, `fragment()` ve isteğe bağlı `vertex()`). Derleme hattı (`Renderer/ShaderCompiler`):

```
.shader ──ayrıştır──▶ GLSL 450 (motorun batch fragment/vertex shader'ı + kullanıcı kodu)
        ──glslang──▶ SPIR-V (Vulkan)
        ──SPIRV-Cross──▶ GLSL 330 (OpenGL) ve MSL 2.1 (Metal)
```

Böylece üç arka uç **aynı derlenmiş kodu** çalıştırır. Uniform'lar ipuçlarına göre (`hint_range`, `source_color`, doku filtre/tekrar ipuçları) Inspector'da kaydırıcı, renk seçici, onay kutusu ve doku alanı olarak görünür; bir nesnede en çok 16 değer ve 4 doku vardır. `hint_screen_texture` ekran okumayı açar: sahne RGBA16F bir ara hedefe çizilir ve karede ilk kullanımda bir kez kopya alınır. Dosya kaydedilince shader yeniden derlenir (sıcak yükleme); hatada eski sürüm çizilmeye devam eder ve hata kullanıcının dosyasındaki satır numarasıyla gösterilir. Aynı shader'ı ve aynı değerleri kullanan çizimler tek batch'te birleşir. Malzeme parametreleri setter'larla değiştirilir ve her değişiklik bir sürüm sayacını artırır; çizim tarafındaki önbellek bu sayaçla karşılaştırıldığı için alan doğrudan değiştirilip önbelleğin bayatlaması önlenir (A6.7). Editör 13 hazır efekti (gri ton, hologram, kontur, dalga, çözülme, su, lav, buzlu cam, ısı titremesi, şok dalgası...) galeriden projeye kopyalar.

### 7.8 Ekran efektleri

Bir efekt açıkken sahne HDR (RGBA16F) bir ara hedefe çizilir; üst üste binen toplamalı çizimler 1'in üstüne çıkar ve parlama en çok onlarda görülür. **Parlama (bloom)**: eşiği aşan pikseller yarım çözünürlükten başlayan 6 kademeli bir dual-Kawase zincirinde küçültülüp büyütülerek yayılır. Ardından parlaklık/kontrast/doygunluk/renk tonu ve vinyet uygulanır; HUD efektlerden sonra çizilir. Canlı pencere boyutlandırmada her kare yeni boyutta bir HDR zinciri kuruluyor ve zincirler birikip GB'larca bellek tutuyordu (A6.2). Artık aynı anda en çok 4 zincir tutulur (editörde sahne ve oyun görüntüsü kendi zincirini kullanır); sınır aşılınca en uzun süredir kullanılmayan atılır, 240 çağrı boyunca kullanılmayan boyut da bırakılır (100 farklı boyutta bellek sınırı testi).

### 7.9 Yazı

- **SDF atlası:** font her dosya için bir kez, 40 piksellik taban boyutta **işaretli uzaklık alanı (SDF)** olarak hazırlanır (stb_truetype); bütün puntolar aynı atlası paylaşır. Fragment shader kenarı UV türevinden hesaplanan bir piksel genişliğinde yumuşatır; yazı büyütülse, döndürülse ya da kamera yaklaşsa da keskin kalır.
- **Dinamik glifler:** atlasta olmayan ama fontta bulunan harf (Kiril, Yunan, CJK) ilk kullanıldığında raf paketleyicinin kaldığı yerden eklenir; atlas önce yükseklikte sonra genişlikte büyür (en çok 4096²); fontta olmayan harf bir kez aranıp `?` olarak çizilir. GPU'ya yükleme metin başına en çok bir kez yapılır.
- **Zengin metin:** `[color=…]`, `[b]` (SDF'de ikinci çizim), `[img]` (satır yüksekliğinde simge); kelime sınırından satır kaydırma, kutuya sığdırma. Harf aralıkları GPOS kerning tablosundan, okunamazsa eski `kern` tablosundan gelir.

### 7.10 Parçacıklar

- **CPU parçacıkları** (`ParticleEmitterComponent`): parçacık başına varlık oluşturmak ECS'i boğardı; yayıcı kendi havuzunu taşır, ölüm swap-pop ile O(1)'dir, parçacıklar batch'e yazılır (10 000 parçacık 1–2 çizim çağrısı). `autoDestroy` tek seferlik efektleri havuz boşalınca sahibiyle birlikte siler. `spawnBurst` görünüm stiliyle (karışım, ışıksızlık, yerçekimi, katman) ya da editörde tasarlanmış bir yayıcı prefab'ıyla patlama kurar.
- **GPU parçacıkları** (`GPUParticlesComponent`): parçacıklar kalıcı bir instance tamponundadır ve konum, renk, boyut, açı köşe shader'ında **zamandan analitik olarak** hesaplanır (yerçekimi ve sönüm kapalı biçimli); kare başına CPU işi yoktur. Rastgelelik tur başına bir karışım işleviyle üretilir. 200 000'e kadar parçacık tek çizim çağrısıdır.

### 7.11 Ekran ölçekleme

`Core/ScreenFit` saf bir işlevdir: ayar, çıkış boyutu ve piksel oranından oyun dikdörtgenini, mantıksal çözünürlüğü, ara hedefin gerekip gerekmediğini ve piksel birimini hesaplar. Kipler: *Kapalı* (kamera pencereyi izler), *Tuval* (dünya ve arayüz pencereye ölçeklenir, pencerenin çözünürlüğünde keskin çizilir), *Görüntü alanı* (taban çözünürlükte ara hedefe çizilir ve en yakın komşuyla büyütülür; pixel-art için). En-boy oranı Koru/Genişlet/Ger; tam sayı ölçek ve piksele oturtma (kamera ekran pikseline yuvarlanır). Fare ve dokunma koordinatları bantları hesaba katar. Oyun, editörün Oynat görüntüsü ve oyun önizlemesi aynı kuralla çizilir.

### 7.12 Görsel eşlik

`MyEngineRhiParity` aynı deterministik sahneleri (batch, post, light, shapes, shader, viewport) her arka uçta ekran dışı bir hedefe çizer; `tools/rhi_parity.sh` çıktıları karşılaştırır. OpenGL ve Vulkan bayt bayt aynıdır; Metal yarım hassasiyetli fragment shader yüzünden ±1–2 toleransla eşittir. Çizimi etkileyen her değişiklik bu araçla doğrulandı.

---

## 8. Yol bulma

`Systems/Navigation` Godot'daki AStarGrid2D ve NavigationAgent2D'nin karşılığıdır.

- **Izgara kurulumu:** statik fizik şekilleri (tetikler ve tek yönlü platformlar hariç) ve dolu tilemap hücreleri engeldir. Sınırlar bütün nesneleri, tilemap'leri, kamera sınırlarını ve ajan hedeflerini kapsar; eksen başına en çok 1024 hücreye kırpılır. Bir hücre, merkezine konan ajan dairesi (yarıçap; en az yarım hücre) bir engele değiyorsa kapalıdır; fizik açıkken bu Box2D şekil örtüşme sorgusuyla, kapalıyken tilemap dikdörtgenleriyle denetlenir. Statik çarpıştırıcı eklenince ya da silinince ızgara kirli işaretlenir ve yeniden kurulur.
- **Arama:** A* (çapraz adımlar isteğe bağlı, köşe kesmeden). Bulunan yol, görüş hattı açık ara noktalar atlanarak düzleştirilir (ızgara üzerinde DDA ile görüş hattı testi).
- **Ajan:** hedefe yol aralıklarla tazelenir; karakter gövdesi varsa `moveAndSlide` ile yürütülür (yerçekimli platform karakterinde yalnız yatay), dinamik gövdede varınca hız sıfırlanır.
- **Dinamik engeller:** `NavigationObstacleComponent` (dikdörtgen ya da daire) ızgarada statik engellerden ayrı bir **sayaçla** hücre kapatır; engel hareket edince yalnız eski hücreler bırakılır ve yenileri kapatılır. Yolu kapalı hücreden geçen ajan yeniden yol arar (itilen sandık, açılıp kapanan kapı).
- **Yerel kaçınma:** örneklemeli RVO. Ajan, istenen hızın yanında 16 yön × 2 hız ve durma adaylarını puanlar: ceza = istenen hızdan sapma + ağırlık / çarpışmaya kalan süre (karşılıklı bağıl hızla), artı sağdan geçme eğilimi. Kalabalık ve kuşbakışı düşmanlar birbirine çarpmadan dolanır.
- **Nokta ağı:** elle kurulan yol ağları için `Navigation::Graph` (nokta, bağlantı, devre dışı bırakma, arama).
- **Sertleştirme:** fuzz, dev nesne konumlarında ızgara boyunun ve hücre koordinatının int'e taşmasını (tanımsız davranış) buldu; dönüşümler artık doyurmalıdır (§15.4).

---

## 9. Ses

`Audio/AudioEngine` miniaudio üzerine kuruludur ve WAV, MP3, FLAC ve OGG Vorbis çalar. Ses dosyaları miniaudio'nun sanal dosya sistemi arayüzüne bağlanan bir köprüyle okunur: dosya önce oyun paketinde (`game.pak`), yoksa diskte aranır; akan müzik de paketten okunur. Ses katmanı bileşen bilmez: ses kaynağı bileşenlerini `Systems/AudioSources` günceller ve motora yalnız ses tanıtıcıları (`AudioVoice`) üzerinden konuşur.

- **Veri yolları:** Ana, Müzik, Efekt, Arayüz ve Ortam. Her yol bir `ma_sound_group`'tur; alt yollar Ana yola, Ana yol aygıta akar. Müzik Müzik yolundan, `playSound` Efekt yolundan, düğme tıklamaları Arayüz yolundan geçer; ses kaynağı yolunu Inspector'da seçer. Her yolun ses düzeyi, sessiz ve solo durumu vardır; sessiz/solo kuralı aygıttan bağımsız saf bir modülde (`Audio/AudioMix`) hesaplanır ve test edilir.
- **Efektler:** yol başına ikinci dereceden alçak geçiren süzgeç (`ma_lpf_node`; su altı, duvar arkası) ve geri beslemeli gecikme (`ma_delay_node`; mağara yankısı). Düğümler yalnız açıkken kurulup yolun zincirine girer, kapalıyken maliyet yoktur. Gerçek oda yankısı (reverb) yoktur: kullanılan tek başlıklı miniaudio sürümünde böyle bir düğüm bulunmuyor.
- **Konumsal ses:** konumsal ses kaynağı dinleyiciye uzaklığına göre kısılır (iç yarıçap içinde tam, duyulma uzaklığında sessiz, arada doğrusal) ve ekrandaki yerine göre sağa/sola kaydırılır. Dinleyici sahnenin birincil kamerasıdır; kaydırma, kameranın yarım görüş genişliğine göre normalize edilir. `playSoundAt` menzil dışındaysa sesi hiç başlatmaz.
- **Oturum yalıtımı:** oyunun başlattığı bütün sesler oturuma etiketlidir; Durdur'da susar ve yol ayarları ile dinleyici Oynat öncesine döner. Editörde duraklatma ya da üstüne sahne itilmesi müziği ve döngülü kaynakları da bekletir.
- Ses ayarları `project.json`'un `"audio"` bölümüne (yalnız varsayılandan farklı olanlar) yazılır; dışa aktarılan oyun da aynı ayarlarla açılır.

---

## 10. Arayüz (UI)

Arayüz, Godot'nun Control düğümlerine karşılık gelen bileşenlerle kurulur ve oyun içindir (editörün ImGui arayüzü oyuna girmez).

- **Yerleşim:** her arayüz nesnesi (`UIRectComponent`) ebeveyninin kutusuna (en üstte ekrana) **çapa + kayma** ile tutunur; en küçük boyut ve "genişle" bayrağı vardır. Arayüz projenin taban çözünürlüğünde tasarlanır ve ekrana en-boy oranı korunarak ölçeklenir; yazılar o ölçekteki piksel boyutunda çizildiği için keskin kalır. Yerleşim ağaç sırasıyla tek geçiştir; kapsayıcılar (dikey/yatay kutu, ızgara, ortala, kenar boşluğu) önce çocukların en küçük boyutlarını içeriklerinden (yazı ölçüsü, en küçük boyut) toplar, sonra artan yeri "genişle" işaretlilere paylaştırır.
- **Kontroller:** panel, etiket (hizalama, satır kaydırma, kutuya sığdırma, zengin metin), resim (9 dilim), düğme (dört durum stili), ilerleme çubuğu, kaydırıcı, onay kutusu, kaydırma kutusu, metin kutusu, açılır liste, sekmeler.
- **Çizim:** yuvarlak köşeli, kenarı yumuşatılmış kutular, 9 dilimli resimler ve odak çerçevesi; kaydırma kutusunun dışı RHI makasıyla (scissor) kırpılır. Makas her arka uçta hedef pikseli ve sol alt köken ile verilir; Metal/Vulkan pencere hedefinde Y'yi çevirir, ekran dışı hedefte çevirmez.
- **Etkileşim:** fare (editörün Oynat görüntüsünde de, ekran ölçeklemesi hesaba katılarak), klavye ve oyun kolu odağı. Odak gezinmesi ok tuşları/kol yönleriyle en yakın kontrole geçer; üstteki panel (fare: yakala) altındakilere ve oyuna tıklama geçirmez. Odak oyun eylemlerine kendiliğinden geçmez: HUD'daki bir düğme zıplama tuşuyla basılmaz.
- **Metin kutusu:** SDL metin girişi ve IME bileşimi (Çince/Japonca/Korece giriş pencereleri) desteklenir; yazarken **klavye yakalanır**, tuş bağlamalı oyun eylemleri susar ve kutu bırakıldığında basılı kalan tuşlar (ör. Enter) bırakılana kadar eyleme sızmaz. Kutu silinir, gizlenir ya da sahne kapanırsa klavye oyuna döner.
- **Açılır liste** her şeyin üstünde çizilir ve tıklamayı o alır; sığmazsa kutunun üstünde açılır. **Sekmeler** nesnenin arayüz çocuklarını sayfa yapar.
- **Tema:** `.theme.json` dosyası (yazı tipi, punto, renkler, panel ve düğme durumları); eklendiği nesneye ve alt ağacına uygulanır. Kural: kontrolün alanı kendi varsayılanındaysa temadaki değer, değiştirilmişse kontrolünki geçerlidir. Tema dosyası değişince yeniden okunur.
- **Olaylar:** düğme basılması, değer değişimi, onay, metin değişimi/gönderimi, liste seçimi, sekme değişimi; tarama sonunda yayılır ve script'te `onClick`, `onTextSubmitted`, `onItemSelected` gibi kısayollarla dinlenir. İpucu (tooltip) fare yarım saniye beklediğinde çıkar.
- **Ekran düğmeleri:** düğmenin "girdi eylemi" alanı seçilirse fare ya da herhangi bir parmak üstündeyken o eylem basılı sayılır; birden çok parmak aynı anda birden çok düğmeye basar.

---

## 11. Animasyon

### 11.1 Sprite kareleri

`SpriteAnimationComponent` bir kare sayfasını sütun × satır ızgarasına böler; kare 0 görselin sol üstüdür. Dokular dikey çevrilerek yüklendiği için (GL'de v=0 görselin altıdır) satır UV'si `(satırlar − 1 − satır) / satırlar` ile hesaplanır; bu çevirme eskiden yapılmıyordu ve çok satırlı sayfalar ters oynuyordu (Son Fener'de bulundu). Hazır sprite paketlerindeki **kenar boşluğu ve kareler arası aralık** desteklenir: bu durumda UV'ler sayfanın piksel boyutundan, piksel dikdörtgeni olarak hesaplanır. **Adlı klipler** (ad, kare listesi, fps, döngü) Godot'nun SpriteFrames'i gibidir: `playFrames("kos")`.

Editörün **sprite dilimleyicisi** sayfayı ızgaraya böler; *Otomatik bul* kareler arasındaki saydam şeritleri tarar: eşit aralıklı şeritler bulunursa kare boyu, aralık ve kenar boşluğu bunlardan çıkar, bulunmazsa saydam olmayan bölgelerin merkez adımı kullanılır. Boş kareler atlanarak her satır bir klip yapılabilir.

### 11.2 Zaman çizelgesi (AnimationPlayer)

Bir animasyon, süre ve döngü kipiyle (yok / döngü / ileri-geri) izlerden oluşur; her iz bir hedef yolunu (`Kol/El` gibi alt ağaç yolu) ve bir özelliği ya da olayı, anahtarlar da değer ve bir sonraki anahtara geçiş eğrisini (doğrusal, yavaş başla/bitir, yumuşak, atlama, aşıp dön, sekme) tutar.

- **Örnekleme:** zamandaki anahtar ikili aramayla bulunur (`upper_bound`), iki anahtar arasında eğri uygulanır. Bool ve tam sayı değerler aradeğerlenmez.
- **Özellik erişimi:** canlandırılabilir özellikler yansıma kaydındaki `animatable` alanlardan üretilir (ışık, sprite rengi, metin, çokgen, çizgi, ses düzeyi, kamera yakınlığı, yol ilerlemesi...); dönüşüm, sprite karesi, arayüz ve `shader:<uniform>` izleri elle tanımlıdır. Aynı okuyucu/yazıcı tween'lere de bağlıdır (`propertyTo`).
- **Olay izi:** zamanı gelince script'e haber verir; `ses:dosya.wav` adlı olay sesi kendiliğinden çalar.
- Animasyon script'lerden sonra uygulanır; aynı özelliği ikisi de değiştirirse animasyon kazanır.
- **Editör önizlemesi** değerleri geçmişe ve kayda sokmaz; önizleme bitince değerler eski hallerine döner.

### 11.3 Durum makinesi (AnimationTree)

`AnimationTreeComponent` hangi animasyonun oynayacağına kurallarla karar verir (Godot AnimationTree).

- **Parametreler:** Sayı, Bayrak, Tetik. Tetik bir geçiş tarafından kullanılınca, kullanılmazsa o karenin sonunda kendiliğinden kapanır (saldırı gibi tek seferlik istekler).
- **Durumlar:** bir animasyon oynatır; önce AnimationPlayer'da o adda animasyon, yoksa sprite animasyonunda o adda klip aranır. Durum hızı oynatıcının hızına ya da sprite'ın hız çarpanına yazılır.
- **Geçişler:** kaynak (ya da "herhangi durum"), hedef, koşullar (hepsi sağlanmalı: `hiz > 10`, `yerde değil`), "bitince geç" ve geçiş süresi. Geçişler listedeki sırayla denenir.
- **Çapraz geçiş ve 1D karışım:** `animation_tree` aşaması (script'lerden sonra) geçişleri ve tetikleri işler; `animation_tree.blend` aşaması (AnimationPlayer'dan sonra) çıkılan klibi geçiş süresi boyunca, 1D karışım durumunda da iki komşu noktanın üst klibini ağırlıkla karıştırır. Böylece AnimationPlayer'ın kendisi değişmeden ağırlıklı karışım elde edilir; bool/int özellikler yarıda atlar, sprite klipleri hemen geçer.
- Durum değişince `AnimationStateChanged` olayı yayılır; editörün **Durum Makinesi** paneli grafiği düzenler ve oynarken çalışan durumu vurgular.

### 11.4 Tween ve yollar

- **Tween'ler:** `tween().moveBy(...)`, `scaleTo`, `colorTo`, `fadeTo`, `shake` ve her canlandırılabilir özellik için `propertyTo("light.energy", 0.f, 1.5f)`; gecikme, eğri ve zincirleme desteklenir. Nesnede özellik yoksa tween uyarıyla biter.
- **Path2D / PathFollow2D:** yol, nesneye göre noktalardan geçen bir rotadır; *yumuşak* yollar Catmull-Rom eğrisiyle (segment başına 16 parça) örneklenir, noktalara **Bezier tutamaçları** verilirse kübik Bezier olur. Örnekleme bir uzunluk tablosuyla yay uzunluğuna göre yapılır, değişiklik özetiyle önbelleğe alınır. Yol takipçisi ilerleme, hız, uç davranışı (başa dön, gidip gel, dur), yöne dönme ve kayma alır. `paths` aşaması fizikten önce çalıştığı için yol üstündeki kinematik platform gerçek hız kazanır ve oyuncuyu taşır (§6.2). Yumuşak bir yola tutamaç eklenince şekil değişmez: tutamaçlar Catmull-Rom teğetinin altıda biri olarak hesaplanır; eğriye nokta eklemek de de Casteljau bölmesiyle eğriyi korur.

---

## 12. Girdi, çeviri ve varlık yönetimi

### 12.1 Girdi

- **Eylem haritası (`InputMap`):** oyun ham tuşlar yerine eylemlerle (`jump`, `move_left`) çalışır; bir eyleme tuş, kol düğmesi, fare düğmesi ve çubuk yönleri bağlanır. Proje haritası `input.json`'dadır ve editörün ayarlar penceresinden düzenlenir.
- **Oyun içi tuş atama:** `Input::pressedBinding` oyuncunun bu karede bastığı tuşu/düğmeyi/çubuk yönünü verir; `InputMap::rebind` aynı aygıttaki yuvayı değiştirir ve tuşu diğer eylemlerden kaldırır (bir tuş iki işi yapmaz). Oyuncunun değiştirdiği bağlamalar kayıt klasöründeki `player.input.json`'a yalnız farklı eylemler olarak yazılır ve açılışta uygulanır.
- **Dokunma:** parmak kimliği, pencere ve oyun görünümü koordinatları; ilk parmak fare olarak da gelir; dizüstü dokunmatik yüzeyi parmak sayılmaz. `setVirtualAction` script'ten eylem basar.
- **Editör kısayolları ile çakışma:** değiştirici tuşa basılıyken tek harf kısayolları çalışmaz (⌘/Ctrl+R'nin aynı zamanda ölçek aracını seçmesi gibi bir hata giderildi).

### 12.2 Çeviri

`Core/Localization` proje kökündeki `translations.csv` ve `translations/*.csv` tablolarını okur (RFC 4180: tırnak, hücre içi satır sonu, BOM). İlk satır dil kodları, ilk sütun anahtardır. Metin bileşenine anahtar yazılırsa seçili dildeki karşılığı çizilir; `{0}` yer tutucuları desteklenir. Eksik çeviri önce ana dile (`pt_BR` → `pt`), sonra tablonun ilk diline düşer. Dil "Otomatik" ise oyuncunun sistem dili (Platform katmanından) kullanılır. Editörde CSV, eksik hücreleri işaretleyen bir tablo düzenleyiciyle açılır.

### 12.3 Varlık yönetimi

- **Önbellek:** `AssetManager` doku ve fontları yolla önbelleğe alır; okuma `VirtualFS` üzerinden önce paketten, yoksa diskten yapılır.
- **Yan dosya (`.meta`):** her varlığın yanında kalıcı bir UUID ve içe aktarma ayarı (Varsayılan / Piksel sanatı / Yumuşak: filtre ve mipmap) tutulur; yalnız varsayılandan farklıysa yazılır, oyunla birlikte paketlenir.
- **Canlı yenileme:** editör düzenleme modunda saniyede bir değişen dokuları yeniden yükler; Oynat'a girerken ve çıkarken de değişiklik zamanına bakılır.
- **Asenkron ön yükleme:** ayrı bir yükleme iş parçacığı görselleri çözer (fizik iş havuzuna girmez); ana iş parçacığı karede en çok 8 dokuyu GPU'ya yükler (§4.7).
- **Boşaltma:** sahne yığını tamamen değişince yaşayan sahnelerin kullanmadığı dokular bırakılır; bileşenlerde tanıtıcısı duran dokular korunur.
- **Sanal dokular:** `viewport:<ad>` gibi şemalı yollar alt görüntü hedeflerini çözer.
- **Atlas:** dışa aktarılan oyunda atlas manifesti yüklüyse paketlenmiş görseller atlasın bölgesini gösteren doku görünümleri olarak verilir (§14.4).

---

## 13. Editör

Editör Dear ImGui ile yazılmıştır ve `myengine_editor` kütüphanesindedir; oyuna girmez. Kod alan klasörlerine ayrılmıştır (`App`, `Viewport`, `Shell`, `Document`, `Play`, `Project`, `Dialogs`, `Panels`, `Tools`, `UI`, `Content`, `ImGuiBackend`). Eskiden 5300 satır olan `EditorApp.cpp` yaşam döngüsü, güncelleme ve çizimden oluşan ince bir kabuğa indirildi.

### 13.1 Paneller

Hiyerarşi, Inspector, Sahne ve Oyun görünümleri, Proje (dosyalar), Kod editörü, Konsol, Profiler, Tile Paleti, Animasyon (zaman çizelgesi), Durum Makinesi, Geçmiş, Canlı Oyun (uzak hata ayıklayıcı), Ayarlar, Proje Yöneticisi, Sprite Dilimleyici, Çeviri Tablosu ve Tema Düzenleyici. Tek satırlık başlık (menüler, sahne listesi, Oynat/Duraklat/Tek kare, Geri al/Yinele, Kaydet), sol etkinlik çubuğu, durum çubuğu ve yedi canlı tema (artı özel tema) vardır.

### 13.2 Eylem kaydı

Her editör eylemi `EditorActions`'ta **bir kez** tanımlanır: kimlik, ad, menüdeki kısa ad, arama sözcükleri, simge, kısayollar, ne zaman kullanılabileceği ve ne yaptığı. Başlık menüleri, sağ tık menüsü, sahne listesi, komut paleti (Ctrl/⌘+K), klavye kısayolları ve Hakkında'daki kısayol tablosu bu kayıttan üretilir. Eskiden aynı liste beş yerde ayrı ayrı yazılmıştı. Kısayol düzenleyici aynı kayıt üzerinde çalışır: çakışan birleşim öbür eylemden alınır ve bildirilir; seçimler `shortcuts.json`'a yazılır.

### 13.3 Geri alma: anlık görüntü

Geri alma komut deseniyle değil **anlık görüntüyle** yapılır: her düzenlemeden sonra sahnenin sıkışık JSON'u alınır; 64 adım tutulur. Serileştirici zaten vardı ve sahneler küçüktür (10–100 KB), 64 adım birkaç MB tutar. Karşılığında bugünkü ve gelecekteki her editör işlemi kendiliğinden geri alınabilir; komut deseninde her işleme ayrı geri alma kodu yazmak gerekirdi. Bunun koşulu serileştiricinin bayt-kararlı olmasıdır (§4.5); `push` içerik karşılaştırır, değişmeyen sahne kayıt üretmez.

- **Kullanıcı işlemi = tek adım:** gizmo sürüklemesi, fırça darbesi, Inspector alanı düzenlemesi bırakışta tek adım üretir.
- **Kaydedilmiş duruma dönüş:** geri alma kaydedilmiş anlık görüntüye dönünce sahne temiz sayılır.
- **Otomatik etiketler:** Geçmiş paneli her adımı adlandırır. İki anlık görüntü ad yollarıyla ("Bekci/Gorsel") eşlenir; eklenen/silinen alt ağaç tek nesne sayılır, aynı ebeveynde tek ekle+sil yeniden adlandırma, farklı ebeveyn taşıma, tek nesnede değişen bileşen "Ad · Bileşen" olarak yazılır. Panelde herhangi bir adıma atlanabilir.

### 13.4 Sahne belgeleri

- **Sahne sekmeleri:** birden çok sahne ve prefab sekmede açılır; etkin sekmenin durumu editörün üyelerinde, diğerleri bir listede saklanır ve sekme değişiminde takas edilir. Her sekmenin kendi geçmişi, seçimi ve görünümü vardır; çıkışta ve proje değişiminde bütün sekmeler denetlenir.
- **Otomatik kayıt ve kurtarma:** kaydedilmemiş değişiklikler dakikada bir `.myengine/autosave/` altına yazılır; oturum kilidiyle çökme tespit edilir ve sahne yeniden açılınca **Geri yükle** önerilir. Dosyalar önce geçici dosyaya yazılıp atomik olarak değiştirilir.
- **Dış değişiklik:** açık sahnenin JSON'u kod editöründe kaydedilirse düzenlemeler sessizce atılmaz, kullanıcıya sorulur.

### 13.5 Seçim ve düzenleme

- **Çoklu seçim:** Ctrl/⌘ ve Shift ile hiyerarşide, sahnede Shift/⌘ tık ve boş alandan **kutu seçimi** (saf `Picking::pickBox`). Gizmo çoklu seçimi birincil nesnenin pivotu etrafında döndürür ve ölçekler. Inspector ortak alanları yansımayla gösterir: farklı değerler "—" görünür, değiştirilen alan hepsine yazılır.
- **Seçim (picking)** saf ve test edilebilir işlevlerdir: döndürülmüş sprite, metin, HUD metni, çarpıştırıcı ve tilemap kapladıkları alandan seçilir; eşit katmanda küçük nesne öne geçer.
- **Pano:** seçili nesneler kökleri dünya dönüşümüyle, alt ağaçları ve prefab örnekleriyle birlikte JSON olarak panoya kopyalanır; başka sahneye ve başka editör penceresine yapıştırılabilir, adlar benzersizleştirilir.
- **Gizmo ve kenetleme:** taşı/döndür/ölçekle tutamaçları ekranda sabit boyuttadır; ızgara adımı kenetleme adımına bağlıdır, sürükleme sırasında fare yakalanır (imleç görüntüden çıkınca kopmaz).
- **Cetvel, kılavuz ve hizalama:** cetvelden sürüklenen kılavuzlar sahne başına saklanır; serbest sürüklemede taşınan kutunun kenar ve merkez çizgileri yakındaki nesnelerin aynı çizgilerine ve kılavuzlara eşik içinde oturur (`Viewport/Snapping`, saf ve testli).
- **Nokta düzenleme:** Yol, Çokgen, Çokgen/Kenar çarpıştırıcı, Çizgi ve Işık engelleyici noktaları sahnede sürüklenir, çift tıkla eklenir, silinir; yolda Bezier tutamaçları çekilir.

### 13.6 İçerik araçları

- **Tile Paleti:** fırça, çizgi, dikdörtgen ve dolgu araçları (terrain ile de), sahnede hücre önizlemesi (silerken kırmızı), karo ayarları ve palette işaretler.
- **Animasyon paneli:** zaman çizelgesi, iz ekleme (hedef ağacı + nesnedeki özellikler + shader parametreleri), anahtar ekleme/sürükleme, sağ tıkla eğri, önizleme.
- **Durum Makinesi paneli:** grafik (sürükle, tutamaçtan geçiş, "herhangi durum" kutusu, yakınlaştırma ve sığdırma), parametre listesi (oynarken canlı).
- **Sprite dilimleyici**, **shader galerisi**, **çeviri tablosu**, **tema düzenleyici**.
- **Varlık işlemleri:** yeniden adlandırma ve taşıma, dosyanın hangi dosyalarda kaç kez kullanıldığını listeler ve sahnelerdeki, prefab'lardaki, script'lerdeki ve `project.json`'daki tırnaklı yolları günceller (`Tools/AssetRefactor`); `.meta` ve `.tileset.json` yan dosyaları dosyayla birlikte gider. Açık sekmeler, geri alma geçmişi ve kod editöründeki dosyalar yeni yolları alır. Silme kalıcı değildir, sistemin Çöp Sepeti'ne taşır.
- **Arama:** Hızlı Aç (Ctrl/⌘+P; bulanık eşleşme, önce dosya adında; `@` ile sahnedeki nesne), Dosyalarda Ara (Ctrl/⌘+Shift+F), kod editöründe bul/değiştir ve satıra git.

### 13.7 Oynat oturumu

`F5` açık sahneyi (kaydedilmemiş değişiklikler dahil) gizli `.editor_play/` klasörüne aynı adla yazar, taze bir `GameSession` kurar ve sahneyi dışa aktarılan oyundakiyle **aynı sınıfla** (`RuntimeScene`) açar; "editörde çalışıp oyunda çalışmama" farkı doğmaz. Durdur'da oturum biter: oyunun sahneleri kapanır ve oyunun değiştirdiği bütün oturum durumu geri gelir; düzenlenen sahne tek bayt değişmez. Oynarken sahnenin çevresinde kırmızı bir çerçeve değişikliklerin kalıcı olmadığını hatırlatır. `F6` duraklatır, `F7` sabit 1/60 sn ilerletir. Oyunun `quitGame()` çağrısı editörde yalnız oynatmayı durdurur.

### 13.8 Ayrı pencerede oynatma ve canlı hata ayıklayıcı

*Ayrı pencerede oyna* oyunu dışa aktarmadan, editörsüz oyun çalıştırıcısıyla (`--project <klasör>`) açar. Bu oyun editörün **Canlı Oyun** paneline yerel bir TCP kanalıyla bağlanır:

- `Platform/Socket` yalnız 127.0.0.1'e bağlanan, engellemesiz bir sokettir; `Runtime/DebugLink` satır başına bir JSON mesajı taşır ve 4 MB kuyruk sınırını aşan mesajları atar.
- Oyun ucu (`Runtime/DebugServer`) sahne ağacını değiştikçe saniyede iki kez, izlenen nesnenin bileşenlerini saniyede beş kez, performans bilgisini ve günlük satırlarını gönderir; `watch`, `set`, `pause`, `tree` komutlarını alır. `set` yansıma kaydını kullanarak alanı canlı oyuna yazar.
- Panelden "Hata ayıklayıcıyı iliştir" macOS'ta Terminal'de `lldb -p <pid>`, Windows'ta Visual Studio'nun hata ayıklayıcısını açar.
- Dışa aktarılan oyun hiçbir port açmaz; oyun ancak editör onu `--debug-port` ile başlattığında bağlanır.

### 13.9 Profiler

Anlık FPS, kare süresi, 1% low, P95, çizim çağrısı, gönderilen/elenen quad, sistem başına süre ve batch bölünme nedenleri. **GPU süresi** üç arka uçta zaman damgalarıyla ölçülür: OpenGL'de 4 yuvalı `GL_TIME_ELAPSED` sorgu halkası (hazır olan okunur, beklenmez), Vulkan'da kare yuvası başına iki zaman damgası (çit sonrası okunur, `timestampPeriod` ile çevrilir), Metal'de komut tamponunun GPU süreleri. **Bellek** bölümü dokuların ve render hedeflerinin sayısını ve tahmini GPU belleğini (RHI taban sınıfındaki izleme sayaçlarından) ve en büyük dokuları gösterir.

### 13.10 Kod editörü

Sözdizimi renklendirme (C/C++, GLSL, Metal, JSON, `.shader`), yazarken derleyiciyle hata işaretleri, kod tamamlama (§5.2), bul/değiştir, on bir renk şeması (üçü retro monokrom CRT şemaları), eşit genişlikli gömülü fontlar ve atomik kaydetme.

### 13.11 Proje yönetimi

Proje Yöneticisi şablondan proje oluşturur (şablonlar `templates/` altında `template.json` sırasıyla listelenir; motor kodu hiçbir şablonun adını bilmez), son projeleri ve klasörden açmayı sunar. `project.json` projenin kimliğidir (ad, biçim sürümü, motor sürümü, başlangıç sahnesi, oyun ayarları); bilinmeyen alanlar korunur. Biçim değişince proje açılırken eski dosya `.myengine/yedek/` altına kopyalanıp taşınır; daha yeni bir motorla kaydedilmiş proje uyarı verir.

### 13.12 Görsel doğrulama kancaları

Editör, ortam değişkenleriyle sürülebilen otomasyon kancaları içerir: `MYENGINE_EDITOR_NO_PERSIST` (kullanıcı tercihlerine dokunma), `MYENGINE_PROJECT`, `MYENGINE_EDITOR_SCENE`, `MYENGINE_EDITOR_SELECT` (nesne seç; `"A|B"` çoklu), `MYENGINE_EDITOR_FOCUS` (bir paneli/menüyü aç: `export`, `animtree`, `quick-open`, `shader-gallery`...), `MYENGINE_EDITOR_ACTIONS` (eylem kimliklerini sırayla çalıştır), `MYENGINE_SCREENSHOT` + `_FRAME` + `_EXIT` (belirli karede ekran görüntüsü al ve çık). Her editör özelliği bu kancalarla ilgili paneli açıp ekran görüntüsü alınarak doğrulandı; bu belgede anlatılan arayüzlerin hepsi böyle denetlenmiştir.

---

## 14. Dışa aktarma ve dağıtım

### 14.1 Yaklaşım: çalıştırıcı + paket

Oyun için motor yeniden derlenmez. Editörsüz oyun çalıştırıcısı (`MyEnginePlayer`) kopyalanır, projenin varlıkları tek bir pakete konur ve script'ler Release olarak derlenip yanına eklenir. Oyun çalıştırıcısı ImGui ve editör kodu taşımaz (§2.2); dışa aktarılan örnek oyunun macOS zip'i 6,1 MB'tan 5,4 MB'a indi.

`Editor/Tools/GameExporter` sırasıyla:

1. Projenin script'lerini Release derler (macOS'ta evrensel: arm64 + x86_64). Derleyici yoksa ve şablonla gelen hazır modül kaynaklardan yeniyse o kullanılır.
2. Varlıkları toplar: sahneler, prefab'lar, görseller, sesler, fontlar, shader'lar, çeviri tabloları, `.meta` dosyaları. Derleme klasörleri, `.myengine/`, kaynak kod ve dışa aktarma çıktısının kendisi atlanır; başlangıç sahnesi proje dışındaysa reddedilir.
3. İsteğe bağlı olarak küçük sprite görsellerini **atlasa** paketler (§14.4).
4. `game_boot.json` açılış dosyasını yazar: başlangıç sahnesi (proje köküne göreli; geliştiricinin mutlak yolu sızmaz), başlık, çözünürlük, tam ekran, sürüm, dil, çizim arka ucu, ekran ölçekleme, ses ayarları, fizik ayarları, pencere simgesi.
5. Platforma göre uygulamayı kurar (§14.3) ve paylaşım için bir `.zip` üretir. Zip yazıcısı motorun kendi kodudur (zlib akışından ham deflate, CRC32); Türkçe karakterli dosya adları desteklenir ve sistemin zip aracıyla doğrulanır.

İş arka planda yapılır ve ilerleme gösterilir. Aynı işlem komut satırından da yapılır: `MyEngine --export <proje> --out <hedef> [--no-zip] [--no-atlas]`.

### 14.2 Paket biçimi (`game.pak`)

`Core/VirtualFS` paketi okur. Biçim:

```
"MEPAK001"                                   8 bayt başlık imzası
<dosya verileri ardışık>
dizin: u32 sayı, her girdi: u16 ad uzunluğu, ad (UTF-8), u64 konum, u64 boyut
u64 dizin konumu (mutlak) + "MEPAKEND"       16 bayt kuyruk
```

Dizin paketin **sonunda** olduğu için paket başka bir dosyanın sonuna eklenebilir: Windows'ta paket oyunun `.exe`'sinin sonundadır; çalıştırıcı kendi dosyasının son 16 baytına bakarak paketi bulur. Okuyucu taşmaya dayanıklıdır: bozuk bir dizinin dev bir ayırmaya yol açmaması için girdi sayısı dizin boyutuyla, her girdinin konumu ve boyutu dizin konumuyla sınırlanır; başlık imzası en düşük girdi konumunun hemen önünde aranır. Sahne, doku, font, shader, girdi haritası ve ses okuyan her yer önce paketten, yoksa diskten okur. Okuyucu fuzz ile sürekli denenir (§15.4).

### 14.3 Platform ayrıntıları

- **macOS:** oyun çalıştırıcısı `.app`'i kopyalanır ve oyunun adıyla yeniden adlandırılır; `Info.plist` (ad, sürüm, paket kimliği, en düşük sistem sürümü) yazılır, simge PNG'si macOS'un `sips` ve `iconutil` araçlarıyla `.icns`'e çevrilir, paket `Contents/Resources/game.pak`'e, script modülü `Contents/Frameworks/`'e konur ve uygulama ad-hoc imzalanır (`codesign`). Sonuç tek dosya gibi taşınan bir `.app`'tir.
- **Windows:** çalıştırıcı ve motor DLL'leri bir klasöre kopyalanır, paket `.exe`'nin sonuna eklenir, `.exe`'ye oyunun simgesi (`RT_ICON`/`RT_GROUP_ICON`) ve sürüm bilgisi (`VS_VERSIONINFO`: Gezgin > Özellikler > Ayrıntılar'da oyunun adı ve sürümü) Windows kaynak API'siyle yazılır.
- **Pencere simgesi:** simge pakete ayrı bir girdi olarak da konur; oyun açılırken PNG çözülüp `SDL_SetWindowIcon` ile çalışan pencereye (macOS'ta Dock'a) verilir. *Ayrı pencerede oyna* da projenin simgesini kullanır.
- Oyun bir hatayla açılamazsa nedeni bir pencerede söyler; günlük ve çökme raporu oyuncunun kullanıcı klasöründe tutulur (§15.5).

### 14.4 Sprite atlası

Renderer2D'nin bir batch'i en çok 16 doku taşır; aynı katmanda çok sayıda farklı küçük görsel karışınca batch bölünür. Ölçüm aracının "24 dokulu 10 000 sprite" senaryosunda kare başına 715 çizim çağrısı ve 714 doku yuvası boşaltması görüldü. Dışa aktarma bu yüzden küçük sprite görsellerini atlas sayfalarına paketler (`Editor/Tools/AtlasBuilder`):

- **Uygunluk (güvenli taşıma):** yalnız sahne ve prefab JSON ağacında **düz** `Sprite.texturePath` olarak kullanılan (shader malzemesi, normal haritası ya da tekrar eden sarma olmadan), başka hiçbir JSON anahtarında, metin dosyasında ya da `Scripts/` kaynaklarında adı geçmeyen, kenarı en çok 512 piksel PNG'ler atlasa girer. Böylece çalışma anında yolu koddan yüklenebilecek bir görsel yanlışlıkla paketten çıkarılmaz.
- **Paketleme:** görseller içe aktarma ayarına göre gruplanır (sayfanın filtre/mipmap ayarı ortak); her grup raf (shelf) algoritmasıyla büyükten küçüğe 2048 piksellik sayfalara dizilir. Her görselin çevresinde 4 piksellik pay bırakılır ve kenar pikselleri bu paya **uzatılır** (süzme ve mipmap'te komşu görselin rengi sızmasın diye).
- **Manifest:** `atlas/atlas.json` her sayfayı (yol, boyut, içe aktarma ayarı) ve her görselin sayfa + piksel dikdörtgenini yazar; atlasa giren orijinaller pakete ayrıca konmaz. Sahne dosyaları ve script'ler değişmez.
- **Çalışma anı:** oyun açılırken manifest okunur; `AssetManager::loadTexture` atlastaki bir yol için sayfayı (ilk kullanımda) yükler ve bölgeyi gösteren bir **doku görünümü** döndürür (§7.2). Doku boyutu sorguları görünümde bölgenin boyunu verir (9 dilim payları ve sprite sayfası kareleri doğru kalır).
- **Doğrulama:** Son Fener'de 17 görsel tek sayfaya girdi; atlaslı ve atlassız dışa aktarılan oyunların aynı karedeki ekran görüntüleri arasındaki fark %0,14'tür (çalıştırmadan çalıştırmaya oynamanın altında).

### 14.5 Motorun kendi dağıtımı

- **macOS:** `tools/package_mac.sh` bağımlılıkları (SDL2, Box2D, GLM, glslang, SPIRV-Cross) bir kez kaynaktan statik ve evrensel derler, macOS 12+ için evrensel Release derler, uygulamaya şablonları, fontları, oyun çalıştırıcısını, script SDK'sını ve örnek projenin hazır derlenmiş script modülünü koyar, imzalar ve **kendini dener**: paketlenmiş editör açılır, şablondan proje (derleyiciyle ve derleyicisiz) dışa aktarılır, çıkan oyun çalıştırılır, script modülünün beklediği her sembolün çalıştırıcıda bulunduğu doğrulanır. Sonuç arka planlı bir `.dmg`'dir.
- **Windows:** Inno Setup kurulum programı (yönetici izni istemez, yerinde güncelleme, Ayarlar > Uygulamalar'dan kaldırma) ve kurulumsuz zip. GitHub Actions iş akışı Windows'ta derler, testleri çalıştırır, paketi üretir; Setup.exe'yi sessizce kurar, kurulan editörle örnek projeyi dışa aktarır ve kaldırır.
- **Güvenlik sertleştirmesi (Windows):** editörün çalışma klasörü açık projedir; yalın adla çağrılan sistem araçları (`curl.exe`, `cmd.exe`, `winget`) yalnız sistem klasörlerinde ve PATH'in mutlak girdilerinde aranır, DLL'ler çalışma klasöründe aranmaz. Test, sahte programları gerçekten projeye koyup çalışmadıklarını doğrular.
- **Güncelleme bildirimi:** editör günde en çok bir kez, arka planda GitHub'daki son sürümün numarasını okur; hiçbir şey indirip çalıştırmaz.

---

## 15. Kalite güvencesi ve doğrulama

### 15.1 Test hedefleri

| CTest hedefi | Kontrol | Kapsam |
|---|---:|---|
| `engine_core` | 227 | Serileştirme, geçmiş, tilemap ve karo ayarları, parçacık, girdi, fizik sensörleri, quad/instance düzeni, UTF-8 ve fontlar, malzeme/ışık, JobSystem, fizik determinizmi, gölge haritası, geometri, shader derleyicisi, çökme işleyicisi |
| `gameplay_layer` | 221 | Fizik ↔ dönüşüm senkronu, kuvvetler, matematik, girdi haritası, sinyal, zamanlayıcı, tween, gruplar, fizik sorguları, kamera, karakter gövdesi |
| `scene_correctness` | 454 | Script yaşam döngüsü, sahne geçişleri, kayıt, prefab ve geçersiz kılma, sahne ağacı, etkin/görünür, sabit adım ve interpolasyon, varlıklar, ses yolları, ekran ölçekleme, arayüz, yol bulma ve kaçınma, y-sıra, tuval katmanı, yollar, alt görüntü, girdi, boru hattı |
| `editor_tools` | 106 | Editörün pencere açmadan denenebilen parçaları: seçim, pano, arama, varlık işlemleri, geçmiş etiketleri, hizalama, canlı hata ayıklayıcı kanalı, kısayollar, çeviri tablosu, tema, shader galerisi, dilimleme, yol düzenleme, durum makinesi, karo ayarları, proje güveni, eylem kaydı |
| `baseline` | 82 | Serileştirici altın dosyaları ve sistem çağrı sırası |
| `game_exporter` | 45 | Varlık toplama kuralları, paket içeriği, açılış dosyası, Info.plist ve zip, atlas, pencere simgesi |
| `script_builder` | 39 | Script SDK'sı, gerçek derleme (clang/MSVC): artımlılık, başlık bağımlılığı, hata satırları, Release, ABI denetimi, SDK'daki her genel işlevi çağıran "her şey" script'i |
| `sonfener` | 52 | Örnek oyunun pencere açmadan uçtan uca oynatılması |
| `fuzz_scene/pak/project` | 3 × 3000 girdi | Güvenilmeyen içerik okuyucuları |
| `architecture_layers` | — | Katman kuralı ve başlıklarda değiştirilebilir statik yasağı |
| `game_purity` | — | Oyun çalıştırıcısında editör/ImGui sembolü, SDK'da editör başlığı yok |
| `api_doc` | — | `docs/API.md`'nin başlık yorumlarıyla aynı olması |

Testler başlıksızdır: pencere ve GPU olmadan çalışır. Bütün test programları ortak `tests/TestHarness.h`'ı kullanır (sayaçlar, `CHECK`, sonuç satırı, tamponsuz çıktı, çökme raporu).

### 15.2 Davranış koruma araçları

- **Altın dosyalar** (`tests/golden`): şablonların bütün sahneleri ve prefab'ları, her alanı varsayılan dışı değerde üretilmiş bir sahne, tamamen varsayılan bir sahne ve eski/bozuk biçimli girdilerle beklenen yeniden kayıt çıktıları. Serileştiricinin her değişikliğinde çıktı bayt bayt karşılaştırılır.
- **Sistem sırası testi:** her karede çağrılan sistemlerin sırası kaydedilir ve beklenenle karşılaştırılır.
- **"Her şey" script'i** (`tests/sdk/KitchenSink.cpp`): script API'sinin her genel işlevini çağırır ve üretilen SDK'ya karşı gerçekten derlenip yüklenir; API'nin SDK'da bir başlığı eksik kalırsa test kırılır.
- **Uçtan uca oyun testi:** Son Fener gerçek script'leriyle derlenir ve klavye olaylarıyla oynatılır: menü → üç bölüm → son; zıplama/koşu/atılma mesafeleri, kontrol noktası, ölüm ve dönüş, düşmanlar, sandık-kapı bulmacası, hareketli platform, ip köprü, yay, düşen platform, yükselen lav, duraklatma (52 kontrol).

### 15.3 Çizim doğrulaması

- **`rhi_parity`:** üç arka uçta piksel eşliği (§7.12).
- **`MyEngineRenderBench`:** oyunun ve editörün kullandığı çizim yolunu deterministik senaryolarla ölçer (10 000 sprite: dönüşsüz/ölçekli/dönen/24 dokulu; 200×200 tilemap; 10 000 parçacık; metin; çarpıştırıcı çizgileri; ekran efektleri; hiyerarşi; overdraw; fizik), son kareleri PNG yazar ve iki kareyi piksel toleransıyla karşılaştırır. Optimizasyonlar hem hız hem görsel eşdeğerlik açısından sayıyla doğrulandı.
- **Godot karşılaştırması** (`bench/godot` + `tools/bench_suite.sh`): aynı senaryoların Godot 4 karşılığı; koşullar denetlenir (prizde değilse ölçmez), her koşunun ham sonucu ve ortam kaydedilir, sıra her turda değişir, iki motorun son kareleri piksel piksel karşılaştırılır ve `tools/bench_report.py` bütün koşuların dağılımını gösterir (§17.3, `docs/OLCUM_GODOT.md`).

### 15.4 Sanitizer ve fuzz

- **ASan + UBSan:** `mac-asan` ön ayarı ve `tools/sanitize.sh` bütün motoru AddressSanitizer ve UndefinedBehaviorSanitizer ile derler, bütün testleri ve fuzz hedeflerini çalıştırır; hata o satırda yığın iziyle durdurur.
- **Fuzz hedefleri** (`tests/fuzz/`): sahne/prefab JSON'u (okunur, bir kare çalıştırılır, yeniden yazılır ve yazılan metin tekrar okunabilmelidir), oyun paketi (bağlanabilen paketin her girdisi okunur) ve `project.json`. Hedefler libFuzzer'ın standart giriş noktasını tanımlar; libFuzzer'ı olmayan derleyiciler (Apple clang) için motorun kendi **mutasyon sürücüsü** vardır: bayt düzeyinde bozmalar (bit çevirme, ilginç baytlar, silme/ekleme, parça çoğaltma, JSON belirteçleri, sayı değiştirme, birleştirme, kesme) ve **yapıyı bilen bozma** (JSON ağacından rastgele bir değeri uç değere, yanlış türe ya da boşa çevirme, alan silme, dizi elemanı çoğaltma). Tohum aynıysa dizi aynıdır; çöken girdi dosyaya yazılıp tek başına yeniden çalıştırılabilir.
- **Bulgular:** ilk koşular dört tanımsız davranış buldu, hepsi düzeltildi:
  1. `Navigation`: dev nesne konumunda ızgara boyu ve hücre koordinatının float→int çevirisi taşıyordu → doyurmalı çeviri.
  2. `AssetManager::loadFont`: 2³¹ piksellik font boyu hem anahtar çevirisinde taştı hem dev bir atlas isteyecekti → font en çok 512 px'te hazırlanır (büyük yazı SDF ile ölçeklenir).
  3. `ParticleSystem`: dev yayma hızında biriken parçacık sayısının int'e çevrilmesi → havuz boyuyla sınırlanır.
  4. `SpriteAnimationSystem`: sütun × satır çarpımı int'te taşıyordu → 64 bit.

  Çöken girdiler `tests/fuzz/corpus/` altında gerileme çekirdeği olarak durur ve her ctest koşusunda yeniden denenir. Sonraki koşu sanitizer altında 42 000 bozuk sahnede temiz geçti.

### 15.5 Çökme işleyicisi

`Platform/CrashHandler` editörde, oyunda ve testlerde kuruludur. macOS'ta bellek hatası, abort, geçersiz komut ve aritmetik hata sinyalleri **ayrı bir sinyal yığınında** (yığın taşması da raporlansın diye) yakalanır ve yığın izi `backtrace` ile yazılır; Windows'ta yakalanmamış istisna süzgeci `StackWalk64` ve dbghelp sembolleriyle dosya:satır bilgili iz yazar. Çökme anında bellek ayırmamak için bütün yazım önceden ayrılmış sabit tamponlar ve sinyal güvenli sistem çağrılarıyla yapılır. İz hem stderr'e hem `crash.log`'a yazılır; editör ve dışa aktarılan oyun kullanıcıya "beklenmedik şekilde kapandı" penceresi gösterir. Yakalanmamış C++ istisnasının metni de yazılır. Test, kendini alt süreç olarak çalıştırıp bilerek çöker (geçersiz bellek, abort, istisna) ve raporu denetler.

### 15.6 Belge doğrulaması

`docs/API.md` script'lerin gördüğü başlıklardan (Script, Input, InputMap, Entity, SceneManager, GameData, Settings, olaylar, zamanlayıcılar, tween'ler, fizik sorguları, ses, Random, Math, Localization) `tools/make_api_doc.py` ile **üretilir**: genel bölümdeki işlev bildirimleri hemen üstlerindeki yorumlarla alınır, satır içi gövdeler atlanır. Belgenin başında SDK'nın sürüm ve kararlılık politikası vardır (PATCH: API değişmez; MINOR: yalnız ekleme, gerekirse modül yeniden derlenir; MAJOR: kaldırma, önce en az bir MINOR boyunca `[[deprecated]]` yönlendirici). `api_doc` testi belgenin başlıklarla uyuşmadığı her durumda kırmızıdır.

### 15.7 Windows sürekli tümleştirme

GitHub Actions Windows iş akışı (MSVC, Ninja, sccache) faz sonlarında çalıştırıldı ve platforma özgü hataları yakaladı: miniaudio'nun `windows.h`'sinin `std::max`'ı bozması (NOMINMAX), Windows Debug'ın 1 MB yığınında derin sahne dosyasının taşması (derinlik sınırı), CRLF satır sonlu arama parçası, MSVC'nin büyük test nesnesini reddetmesi (`/bigobj`), Windows'ta Metal'in olmaması (galeri testi platform arka ucuyla).

---

## 16. Örnek oyun: Son Fener

### 16.1 Tasarım

*Son Fener* üç bölümlük atmosferik bir aksiyon-platform oyunudur. Yeraltındaki eski bir krallıkta küçük fener bekçisi, üç işaret ateşini yeniden yakmak için derinlere iner. Elindeki fener hem yolunu aydınlatır hem de canıdır: hasar aldıkça söner; karanlık yaratıklar ışıktan kaçar. Akış: Menü → Fısıldayan Mağara → Batık Mabet → Kor Derinlikleri → Son; duraklatma ekranı üst katman olarak açılır.

| Oyun öğesi | Kullandığı motor özelliği |
|---|---|
| İvmeli koşu, değişken zıplama, coyote süresi, zıplama tamponu, duvar kayması, 8 yönlü atılma | Karakter gövdesi, `moveAndSlide`, tween, parçacık, kamera sarsıntısı |
| Fener = can (3 alev), hasarla küçülen ve titreyen ışık | Çocuk nesnede Light2D, HUD |
| Kıvılcımlar, meşaleler (kontrol noktası + kayıt) | Prefab, GPU parçacık, gölgeli ışık, GameData |
| Gölge: engellerin etrafından kovalayan, ışıktan kaçan düşman | Yol bulma ajanı (yerçekimsiz) |
| Taş böcek: devriye, kenarda dönme, üstüne zıplanınca ezilme | Işın sorgusu, karakter gövdesi |
| Sandık + basınç plakası + kapı | Dinamik gövde, tetik, AnimationPlayer, prefab geçersiz kılma |
| Hareketli platform, ip köprü, sarkaç, yay, düşen platform | Kinematik gövde sürüşü, eklemler, tween, zamanlayıcı |
| Kara su, lav, ısı titremesi, çözülme efekti | Özel shader'lar (köşe aşaması, ekran okuma) |
| Işık Taşı: ışık patlaması, parlama, yakınlaşma, sonuç ekranı | AnimationPlayer, GPU parçacık, bloom, arayüz |
| Menü, ayarlar (ses, sarsıntı, dil), duraklatma | Arayüz, Settings, çeviri tablosu, üst katman sahne |

Oyun yalnız motorun genel API'si ile yazıldı: kurallar `Scripts/` klasöründeki script'lerdedir, script'ler birbirine sahne olaylarıyla haber verir. Motor ya da editör kodu oyunun adını bilmez; şablon proje yöneticisinde `template.json` ile listelenir.

### 16.2 Üretim araçları

Oyunun içeriği betiklerle üretildi (`tools/sonfener/`): `gen_art.py` numpy ile piksel sanatı çizer (karakter ve düşman sayfaları, karo setleri ve normal haritaları, arka planlar, arayüz simgeleri, uygulama simgesi), `gen_audio.py` 20 ses efektini ve 5 müzik döngüsünü sentezler, `gen_levels.py` ASCII bölüm haritalarını sahne JSON'una çevirir. Çıktılar depoya girer.

### 16.3 Sürtünme günlüğü: oyunun motora etkisi

Oyun yazılırken "bir kullanıcı bunu editörle yapabilir miydi?" sorusuyla karşılaşılan her engel bir günlüğe yazıldı (24 madde, `docs/SON_FENER.md`). Bunların bir kısmı **kullanıcının aşamayacağı motor hatalarıydı** ve hemen düzeltildi:

- Tilemap (0,0) dışındayken 2D ışık kaymış yere düşüyordu (parçalar yerel uzayda saklanıyordu).
- Kinematik gövde script'ten ışınlanamıyordu (büyük sıçrama hız sınırına takılıp kesiliyordu).
- Çok satırlı sprite sayfası ters oynuyordu.
- Geçiş eğrisi adları büyük/küçük harf duyarlıydı; tek harf bütün sahneyi açılmaz yapıyordu.
- `overlaps()` kapsül çarpıştırıcıyı bilmiyordu; güvenli "oyundan çık" yoktu (editörde oynarken editörü kapatıyordu).

Kalan maddeler öncelik sırasına konup Faz C'nin başına (C0) **15 iş** olarak alındı: otomatik karo, adlı sprite kareleri, prefab örneğinde geçersiz kılma, başka nesnenin script'ine erişim, tween hedefleri (ışık, arayüz, kamera, ses), üst katman sahne, eklem zinciri, kamera öne bakma ve ölü bölge, ayrı ayar deposu, patlama görünümü, harici IDE desteği, girdi çakışması, yazı tipleri, parallax kökü, nesne başına tek script kalıbı. Örnek oyun böylece motorun yalnız vitrini değil, **gereksinim kaynağı** oldu.

---

## 17. Ölçümler

### 17.1 İkili boyutlar (macOS arm64, Release)

| Dosya | Faz B öncesi | Faz B sonrası |
|---|---:|---:|
| Editör çalıştırılabiliri | 8 579 064 B | 8 582 904 B |
| Oyun çalıştırıcısı | 8 557 792 B | **6 309 728 B** (−%26) |
| Oyun çalıştırıcısındaki ImGui sembolü | 1311 | **0** |
| Dışa aktarılan örnek oyun `.app` / zip | 12 MB / 6,1 MB | 10 MB / 5,4 MB |

### 17.2 Çizim iyileştirmeleri (v3.9; Apple M4, Release, eski çiziciye karşı, 3 tur medyanı)

| Senaryo | OpenGL kare süresi | Sahne CPU süresi değişimi (GL / Metal / Vulkan) |
|---|---|---|
| 10 000 sprite | 0,42 → 0,32 ms | −%44 / −%21 / −%32 |
| 10 000 ölçekli | 0,50 → 0,28 ms | −%70 / −%54 / −%55 |
| 10 000 dönen | 0,55 → 0,27 ms | −%70 / −%57 / −%43 |
| 24 dokulu 10 000 | 8,47 → 2,85 ms | −%72 / −%33 / −%49 |
| 200×200 tilemap | 0,71 → 0,41 ms | −%49 / −%28 / −%19 |
| 10 000 parçacık | 0,34 → 0,26 ms | −%58 / −%43 / −%42 |

Ayrıca tilemap parçalarının GPU'da kalıcı tutulmasıyla 200×200 haritada sahne CPU süresi ~0,5 ms'den ~0,1 ms'ye indi; Box2D'nin çok çekirdekte çalışmasıyla 10 000 gövdede fizik adımı 5,7 ms'den 2,5 ms'ye indi.

### 17.3 Godot 4 ile karşılaştırma (2026-10-20; Apple M4, prizde)

Ayrıntılı yöntem, bütün koşular ve görüntü kanıtları: [`docs/OLCUM_GODOT.md`](OLCUM_GODOT.md); ham veri `bench/results/2026-10-20-godot*/`.

**Koşullar:** MyEngine 5.1.0 (Release) ↔ Godot 4.7.2 (resmi), ikisi de Metal, 1280×720 piksel pencere, VSync kapalı; prizde, düşük güç modu kapalı, ekran uyanık, başka yük yok. Her senaryo her motorda 5 kez, sıra her turda değişerek; 210 koşunun hiçbirinde termal uyarı yok. Sahneler iki motorda satır satır aynıdır ve son kareler piksel piksel karşılaştırıldı (boş sahne ve tilemap birebir aynı; sprite, ölçek, çok dokulu ve overdraw sahnelerinde fark en çok 1/255; parlama, ışık ve yazıda iki motorun algoritması farklı olduğu için görüntüler de farklı). Bir motor ancak **en kötü koşusu öbürünün en iyi koşusundan iyiyse** "hızlı" sayıldı.

| Yük | Sonuç |
|---|---|
| 10 bin sprite (normal oyun ölçeği) | İki motor da macOS'un pencere sunum tabanında (~2,1 ms ≈ 470 FPS); 11 çizim senaryosunun 8'inde fark ölçülemiyor (**başa baş**). 24 dokulu sahnede MyEngine **1,55×**, yazıda 1,31× hızlı. |
| 100 bin sprite (çizici yükü) | MyEngine **5,7–6,1×** hızlı (statik, ölçekli, döndürülen, ışıklı, efektli), 24 dokulu sahnede **8,4×**. Godot'nun süresi sprite sayısıyla doğru orantılı (sprite başına ~160 ns CPU; MyEngine ~19 ns). |
| Fizik, 1000 gövde (iki çözücü de yığını tutuyor) | Kutularda MyEngine **1,32×**, dairelerde **Godot 1,12×** hızlı. |
| Fizik, 3000 gövde | MyEngine ~6× hızlı, ancak eşit şartlı değil: Godot'nun çözücüsü bu sayıda yığını sızdırıyor (yalnız zorlama testi). |

**Adalet notu:** test Godot'nun olağan yolunu (her sprite bir `Sprite2D` düğümü) kullanır; Godot'nun on binlerce nesne için önerdiği `MultiMeshInstance2D` yolu bu kıyasın kapsamında değildir. Farkın kaynağı mimaridir: Godot düğüm başına iş yapar, MyEngine sprite'ları ECS bileşeni olarak tutar ve tek instance ile toplu çizer.

**Geri çekilen eski iddialar:** daha önce pildeyken ölçülen "hiyerarşi 1,5×, ekran efektli 1,1×" (10 bin nesnede fark ölçülemiyor) ve "fizikte ~19× hızlı adım" (Godot'nun yığını sızdırdığı, eşit şartlı olmayan bir testten ve motorların kendi adım sayaçlarından geliyordu).

Faz B'nin mimari değişikliklerinden önceki sürümle (v4.1) aynı yöntemle önce/sonra karşılaştırması henüz yapılmadı (§18).

---

## 18. Sınırlamalar ve gelecek çalışmalar

- **Platformlar:** Linux derlenir ama paketlenmez ve script'ler orada motora gömülüdür; Web (Emscripten/WebGL2) ve mobil platformlar yoktur. macOS notarizasyonu ve Windows Authenticode imzası betiklerde hazırdır ama sertifika gerektirir; bu yüzden kullanıcı ilk açılışta işletim sisteminin uyarısını görür.
- **Prefab:** geçersiz kılma yalnız örneğin kök nesnesinde yapılır; prefab'ın iç nesneleri prefab açılarak düzenlenir.
- **Varlıklar:** tipli varlık tanıtıcıları (`AssetRef<T>`) yerine bileşenler yol + tanıtıcı tutar; disk küçük resim önbelleği yoktur.
- **Yol bulma:** ızgara tabanlıdır; navmesh çokgenleri yoktur.
- **Yazı:** tek kanallı SDF kullanılır; MSDF (sivri köşelerin keskinliği) ve sağdan sola/harf birleştirmeli yazılar (Arapça, Hintçe) yoktur.
- **Ses:** gerçek oda yankısı (reverb) yoktur.
- **Ağ** ve **iskelet animasyonu (Skeleton2D, IK)** plan dışı bırakıldı.
- **Ölçüm:** Godot karşılaştırması prizde ve kanıtlı yöntemle yeniden yapıldı (§17.3); Faz B öncesi sürümle (v4.1) önce/sonra karşılaştırması henüz yapılmadı.
- **Windows'ta bir kez görülen aralıklı çökme:** Windows CI'da bir koşuda ses testinin hemen ardından çökme görüldü, aynı commit'in yeniden koşusu temiz geçti; çökme işleyicisi bundan sonra böyle bir durumda yığın izini verecektir.

---

## 19. Sonuç

MyEngine 2D; çizim, fizik, ses, arayüz, animasyon, yol bulma, script ve editör katmanlarıyla Godot'nun 2D tarafındaki temel yetenekleri karşılayan, son kullanıcının kaynak kod olmadan kurup oyun yapabildiği ve oyununu tek dosya olarak dağıtabildiği bir motordur. Projenin ayırt edici yanı özelliklerin sayısından çok **nasıl doğrulandığıdır**:

- Mimari kurallar (katman bağımlılığı, başlıklarda statik yasağı, oyunda editör kodu bulunmaması) testtir; ihlal derlemeyi kırmızıya çevirir.
- Davranış değişikliği altın dosyalar, sistem sırası izi ve üç arka uçta piksel eşliğiyle yakalanır.
- Güvenilmeyen içerik okuyucuları sanitizer altında sürekli bozuk girdiyle denenir; bulunan her hata gerileme çekirdeği olarak kalır.
- Script API'sinin belgesi koddan üretilir ve kodla uyuşmazsa test kırılır.
- Motorun bütün özelliklerini kullanan bir oyun pencere açmadan baştan sona oynatılır; o oyunu yazarken ortaya çıkan engeller motorun yol haritasını belirledi.

Üç fazlık plan (hata düzeltmeleri → katmanlı mimari → yeni özellikler) bu ilkelerle uygulandı ve her adım ayrı, testli bir commit olarak depoda izlenebilir durumdadır.

---

## Ek A — Depo yapısı

```
Engine/            Motor (klasör = katman): Core, RHI, Platform, Renderer, Audio, Assets, Scene,
                   Physics, Systems, SceneRender, Gameplay, Runtime; Engine.h (script cephesi)
Editor/            Editör (oyuna girmez): App, Viewport, Shell, Document, Play, Project, Dialogs,
                   Panels, Tools, UI, Content, ImGuiBackend
Apps/              Giriş noktaları: Editor/main.cpp, Player/main.cpp
ThirdParty/        EnTT, Dear ImGui, nlohmann/json, stb, miniaudio
templates/         Proje şablonları: sonfener (örnek oyun), empty (boş proje)
tests/             Başlıksız testler, altın dosyalar, fuzz hedefleri ve gerileme çekirdekleri,
                   SDK "her şey" script'i, RHI eşlik aracı, çizim ölçüm aracı
bench/godot/       Ölçüm senaryolarının Godot 4 karşılığı
tools/             Paketleme (package_mac.sh, windows/), denetimler (check_layers.py, check_player.py),
                   üreticiler (make_script_sdk.py, make_api_doc.py), sanitize.sh, compare_godot.sh,
                   rhi_parity.sh, sonfener/ (örnek oyunun içerik üreticileri)
docs/              MIMARI.md, API.md, BUYUK_PLAN.md, SON_FENER.md, TABAN_CIZGILERI.md, BITIRME.md
```

## Ek B — Sık kullanılan komutlar

```bash
# Derleme ve testler (macOS)
cmake --preset mac-debug && cmake --build --preset mac-debug && ctest --preset mac-debug

# Bellek ve tanımsız davranış denetimi + fuzz
tools/sanitize.sh

# Üç arka uçta piksel eşliği
tools/rhi_parity.sh

# Çizim ölçümü ve Godot karşılaştırması
./build/mac-release/MyEngineRenderBench metal
./tools/compare_godot.sh

# Komut satırından dışa aktarma ve script derleme
MyEngine --export "<proje>" --out "<hedef>" [--no-zip] [--no-atlas]
MyEngine --build-scripts "<proje>" [--release]

# API belgesini yeniden üretme
python3 tools/make_api_doc.py
```

## Ek C — Terimler

| Terim | Anlamı |
|---|---|
| **ECS** | Varlık-bileşen-sistem: nesneler kimliktir, veri bileşenlerde, davranış sistemlerdedir |
| **RHI** | Render Hardware Interface: grafik API'lerini (OpenGL, Metal, Vulkan) ortak arayüzün arkasına alan katman |
| **Batch** | Aynı durumu paylaşan çizimlerin tek çizim çağrısında birleştirilmesi |
| **Instance** | Bir quad'ın tek kayıtla (64 B) temsil edilip köşelerinin GPU'da üretilmesi |
| **SDF** | İşaretli uzaklık alanı: glifin kenarına uzaklığı saklayan, her ölçekte keskin çizilebilen doku |
| **Hot reload** | Çalışan editöre yeni derlenmiş kodun kapatmadan yüklenmesi |
| **ABI** | İkili arayüz: derlenmiş kodun türlerin düzenine ve sembollere bağımlılığı |
| **Altın dosya** | Bir işlemin beklenen çıktısının saklandığı, sonraki çıktıların bayt bayt karşılaştırıldığı dosya |
| **Fuzz** | Okuyucuyu rastgele bozulmuş girdilerle çökme ve tanımsız davranış için deneme |
| **Sanitizer** | Derleyicinin eklediği çalışma anı denetimleri (bellek hataları: ASan; tanımsız davranış: UBSan) |
| **Greedy meshing** | Dolu ızgara hücrelerini az sayıda dikdörtgende birleştirme |
| **RVO** | Karşılıklı hız engelleri: ajanların birbirine çarpmadan yol almasını sağlayan yerel kaçınma yöntemi |
| **Oturum (GameSession)** | Bir Oynat'ın değiştirdiği bütün durumun kapsamı; Durdur'da geri alınır |
