# MİMARİ — MyEngine 2D v4

Bu belge motorun katmanlarını, bir frame'in yaşam döngüsünü ve önemli tasarım
kararlarını (neden böyle?) özetler.

---

## 1. Katman Diyagramı

```mermaid
flowchart TB
    subgraph UYGULAMA["UYGULAMA KATMANI"]
        MAIN["main.cpp<br/>EDITOR_BUILD anahtarı"]
        EDITOR["EditorApp<br/>7 panel · gizmo · undo/redo"]
        GAME["GameRuntime<br/>başlangıç sahnesinden oynatır"]
    end

    subgraph SAHNE["SAHNE KATMANI"]
        SCENE["Scene<br/>entity yaşam döngüsü + onUpdate"]
        SER["SceneSerializer<br/>JSON ↔ sahne · prefab · snapshot"]
        SM["SceneManager<br/>sahne dosyaları · yığın · kararma geçişi"]
    end

    subgraph SISTEM["SİSTEMLER"]
        ECS["EnTT Registry<br/>12 bileşen türü"]
        PHYS["PhysicsWorld<br/>Box2D v3 · 32px = 1m"]
        PART["ParticleSystem<br/>havuzlu CPU parçacıkları"]
        SCRIPT["ScriptRegistry<br/>isimle C++ script bağlama"]
    end

    subgraph CIZIM["ÇİZİM KATMANI"]
        SR["SceneRenderer<br/>culling · katman kovaları · çizim sırası"]
        R2D["Renderer2D<br/>batch: 10k quad / draw call · quad = 64 B instance"]
        TILE["TilemapRenderer<br/>görünür hücre + greedy collider"]
        DBG["DebugDraw<br/>çizgi/çember/gizmo overlay"]
        FBO["Framebuffer<br/>viewport dokusu"]
    end

    subgraph TEMEL["TEMEL / PLATFORM"]
        CORE["Core: Window · Input · Log(sink)"]
        ASSET["AssetManager · TiledImporter"]
        AUDIO["AudioEngine (miniaudio)"]
        GL["SDL2 + OpenGL 3.3 + GLEW"]
    end

    MAIN --> EDITOR & GAME
    EDITOR --> SER & SCENE & FBO
    GAME --> SM --> SCENE
    SCENE --> ECS & PHYS & PART & SCRIPT
    SER --> ECS
    SCENE --> SR --> R2D
    SR --> TILE & PART & DBG
    R2D --> GL
    TILE --> R2D
    PART --> R2D
    DBG --> R2D
    EDITOR --> DBG & TILE
    ASSET --> GL
    CORE --> GL
```

## 2. Bir Frame'in Yaşam Döngüsü

```mermaid
sequenceDiagram
    participant App as Application::run
    participant Sc as Scene::onUpdate
    participant R as SceneRenderer::render

    App->>App: Input::beginFrame · event'ler · resetStats · s_lastCulled=0
    App->>Sc: dt ile güncelle
    Note over Sc: 1 Fizik (Box2D step)<br/>2 NativeScript onUpdate<br/>3 SpriteAnimation UV<br/>4 ParticleSystem (yay/entegre/autoDestroy)
    App->>R: viewProj + registry
    Note over R: kamera AABB (ters VP)<br/>sprite culling → katman kovaları
    loop katman 0..15
        R->>R: TilemapRenderer (görünür hücreler)
        R->>R: sprite'lar (batch)
        R->>R: ParticleSystem::renderLayer
    end
    R->>R: metinler · DebugDraw flush
    App->>App: Editörde: FBO → ImGui viewport · paneller · history yakalama
```

## 3. Editörün İki Modu

- **EDIT** — fizik ve script'ler ÇALIŞMAZ (nesneler düşmez); yalnız parçacık
  önizlemesi (istenirse) canlıdır. Tüm düzenlemeler `m_editScene` üzerinde.
- **PLAY (F5)** — sahne gizli `.editor_play/` klasörüne aynı adla yazılır ve
  dışa aktarılan oyundakiyle AYNI sınıfla (`RuntimeScene`) **taze bir kopya**
  kurulur: tilemap collider'ları üretilir → fizik sahnenin yerçekimiyle açılır →
  sahnenin müziği çalar → script'ler bağlanır. Script'lerin sahne geçişleri
  (`loadScene`, `pushScene`) Oynat'ta da çalışır. Stop'ta yığın ve geçici klasör
  atılır; **editör sahnesi tek bayt değişmez.**

## 4. Önemli Tasarım Kararları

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
kayıt dosyalarında diff gürültüsü yok. (test: 45/45)

**Tilemap collider'ları = greedy meshing.**
Hücre başına bir Box2D kutusu hem yavaştır hem karakter kutu dikişlerine takılır
(ghost collision). Dolu hücreler önce satırda sonra dikeyde birleştirilir; örnek
haritada 68 hücre → 14 kutu. Üretim yalnız Play kopyasında yapılır — edit sahnesi
collider çöpüyle kirlenmez.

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

**Script'ler projenin modülünde (script host).**
Motor bir "script host"tur: macOS'ta çalıştırılabilir dosyanın içinde,
sembolleri dışa açık; Windows'ta `MyEngineCore.dll`. Projenin `Scripts/`
klasörü `Editor/ScriptBuilder` ile derleyici doğrudan çağrılarak bir modüle
(`GameScripts.dylib/.dll`) derlenir; başlıklar ve bayraklar script SDK'sından
gelir (`script_sdk.txt`). `Gameplay/ScriptModule` modülü benzersiz bir kopyadan
yükler; statik kayıt nesneleri (`MYENGINE_REGISTER_SCRIPT`) script'leri
`ScriptRegistry`'ye ekler. Yeniden yüklemede önce bütün sahnelerdeki örnekler
bırakılır (`releaseBindings`), modül kapanır ve yenisi açılır; sahneler
script'leri adıyla yeniden bağlar. Windows'ta başlıktaki satır içi kodun
okuduğu statik veri `MYENGINE_API` (dllimport) ister.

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
İkisi tek sayaçta (`s_lastCulled`) birleşir ve panellerde canlı gösterilir —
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
