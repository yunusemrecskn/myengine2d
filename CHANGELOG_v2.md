# DEĞİŞİKLİK GÜNLÜĞÜ — 2D Game Engine v2 (Bitirme II)

Bu sürüm, Bitirme I'de teslim edilen motor çekirdeğinin üzerine **Dear ImGui tabanlı
görsel editör katmanı** ekler ve Bitirme I'de tespit edilen hataları/eksikleri giderir.

---

## 🆕 YENİ: Dear ImGui Görsel Editör

Dört panelli, docking destekli, iki modlu (EDIT / PLAY) tam bir editör:

- **Hiyerarşi paneli** — sahnedeki tüm entity'ler listelenir. Sağ tıkla yeni entity
  oluştur (Boş / Sprite / Kamera / Fizik Kutusu), entity'ye sağ tıkla sil.
- **Inspector paneli** — seçili entity'nin tüm bileşenlerini alan alan düzenle:
  Transform, Sprite (renk/boyut/katman/UV/flip/doku yolu), Camera, RigidBody,
  Box/CircleCollider, Text, AudioSource, SpriteAnimation, Script (kayıtlı script'lerden
  seç-bağla). Her bileşeni "X" ile kaldır, "+ Bileşen Ekle" ile yenisini ekle.
- **Viewport paneli** — sahne bir framebuffer'a çizilir ve panelde gösterilir.
  Serbest editör kamerası: tekerlek=zoom (imleç altı sabit), orta/sağ tuş=pan,
  sol tık=seç, sol sürükle=taşı. Edit modunda grid + seçim çerçevesi overlay'i.
- **İstatistik paneli** — FPS, frame süresi, draw call, quad sayısı, entity sayısı,
  kamera konumu, zoom; Play modunda coin sayacı.

**EDIT / PLAY modu:** "Play" (F5) düğmesine basınca düzenlenen sahne geçici bir JSON'a
yazılır ve bu kopyadan TAZE bir oyun çalıştırılır (fizik + script + oyun kuralları aktif).
"Stop" (F5) ile play kopyası atılır; **editördeki sahne hiç değişmez** (Unity'nin
"play mode'da yaptıkların kaybolur" tuzağının tam tersi — editör kopyası dokunulmaz kalır).

Menü çubuğu: Dosya (Yeni / Aç / Kaydet — yol girilebilir), Görünüm (grid, collider F1,
kamera sıfırla), Oyun (oyun kuralları aç/kapa, müzik, yerçekimi ayarı).

**Editör/oyun ikili modu:** `main.cpp` içinde `EDITOR_BUILD` makrosu `1` ise editör,
`0` ise doğrudan Mini Platformer demosu açılır. İçerik kaydı (font + script + sahne)
`registerContent()` ile tek yerde toplanmıştır; hem editör hem oyun aynı fonksiyonu
çağırır (kod tekrarı yok).

### Yeni dosyalar
- `Editor/EditorApp.h / .cpp` — editör uygulaması (Application alt sınıfı)
- `Editor/SceneHierarchyPanel.h / .cpp` — hiyerarşi paneli
- `Editor/InspectorPanel.h / .cpp` — bileşen düzenleme paneli
- `Editor/EditorPlayScene.h` — Play modunda çalışan taze sahne kopyası
- `Renderer/Framebuffer.h / .cpp` — render-to-texture (viewport'un temeli)

---

## 🐛 DÜZELTİLEN HATALAR

### 1. "Hayalet collider" — toplanan coin'in çarpışma kutusu kalıyordu
**Bitirme I'de jüriye gösterilebilir haldeydi:** F1 ile collider görünümü açıkken bir coin
toplandığında, coin görünmez oluyor ama sarı sensör kutusu (ve gövde merkez noktası)
ekranda kalıyordu.

**Kök sebep:** `GameRules::updateTriggers`, coin'i gerçekten silmiyor, sadece
`scale = {0,0,0}` ile görselden gizliyordu (çünkü silmek güvenli değildi — aşağıdaki
2. maddeye bakın). `DebugDraw::drawPhysics` ise collider'ı transform scale'ine
bakmadan doğrudan `bc.size`'dan çizdiği için kutu tam boyutta kalıyordu.

**Çözüm (iki katmanlı):**
- `Game/Gameplay.h`: Coin artık `scene.destroyEntity(...)` ile **gerçekten yok edilir**
  (iterasyon bittikten sonra — entt view üzerinde dönerken silmek tanımsız davranıştır).
- `Renderer/DebugDraw.cpp`: Üç çizim döngüsüne de `if (t.scale.x <= 0.001f) continue;`
  eklendi — gizlenen (scale=0) entity'lerin collider'ı artık çizilmez (savunma amaçlı).

### 2. Entity silindiğinde Box2D gövdesi sızıyordu
**Kök sebep:** `Scene::destroyEntity` yalnızca `registry.destroy(...)` yapıyordu;
Box2D dünyasındaki rijit gövde ve heap'te `new` ile ayrılan `b2BodyId*` / `b2ShapeId*`
handle'ları temizlenmiyordu. Bu yüzden entity silmek hem fizik dünyasında "hayalet gövde"
bırakıyor hem de bellek sızdırıyordu — coin'lerin silinmek yerine gizlenmesinin asıl sebebi.

**Çözüm:**
- `Physics/PhysicsWorld` içine `destroyBody(entt::entity)` eklendi: `b2DestroyBody` ile
  gövdeyi yıkar, heap handle'larını `delete` eder, component işaretçilerini sıfırlar.
- `Scene::destroyEntity` artık önce `m_physicsWorld->destroyBody(h)` çağırıp sonra
  registry'den siler. Böylece entity silmek fizik-bilinçli ve sızıntısızdır.

---

## 🔧 MOTOR İYİLEŞTİRMELERİ (geriye dönük uyumlu)

- **`Application` editör kancaları:**
  - `virtual bool onEvent(const SDL_Event&)` — SDL olayını motor işlemeden önce görür
    (editör ImGui'ye iletir; UI odaklıyken girdinin oyuna sızmasını engeller).
  - `protected renderSceneTo(Scene*, w, h, overrideViewProj)` — sahneyi istenen hedefe
    (örn. framebuffer) ve istenen kamera matrisiyle çizer. Eski `renderScene()` artık
    bunun bir sarmalayıcısı (varsayılan oyun davranışı bire bir korundu).
  - `m_useDefaultSceneRender` — editör varsayılan sahne çizimini kapatıp FBO'ya kendi çizer.
  - `g_showColliders` (dosya-yerel) → `Application::s_showColliders` (public static) oldu;
    editör menüsünden de değiştirilebiliyor.
- **`SceneManager::pushScene(std::shared_ptr<Scene>)`** — fabrikadan değil, hazır kurulmuş
  bir sahne nesnesini yığına iter (editör Play modu bunu kullanır). Mevcut ertelenmiş
  (pending) güvenli geçiş mekanizmasıyla uyumludur.
- **`Renderer2D::getWhiteTextureID()`** — editörün dokusuz renkli quad çizebilmesi için
  slot-0 beyaz dokuya erişim.

---

## 📦 BAĞIMLILIKLAR

- **Dear ImGui** (docking dalı) eklendi: `vendor/imgui/` (çekirdek + sdl2 & opengl3
  backend'leri). Türkçe karakterler için arial.ttf genişletilmiş glyph aralığıyla yüklenir.
- Mevcut bağımlılıklar (SDL2, GLEW, GLM, Box2D v3, EnTT, nlohmann/json, stb, miniaudio)
  değişmedi.

---

## ⚠️ HÂLÂ AÇIK / GELECEK ÇALIŞMALAR
- Fizik tek iş parçacıklı (Box2D v3 task sistemi bağlanmadı).
- Editörde henüz: çoklu seçim, geri al/yinele (undo/redo), prefab, sürükle-bırak doku ataması yok.
- `findByTag` doğrusal arama; çok büyük sahnelerde indekslenebilir.
- Editör layout'u diske kaydedilmiyor (her açılışta varsayılan yerleşim).

---

## v2.1 — Arayüz modernizasyonu + yeni paneller

### 🎨 Modern koyu tema
- `Editor/EditorTheme.h` — yumuşak lacivert-gri zemin + turuncu vurgu, cömert iç
  boşluklar (padding/spacing) ve yuvarlatılmış köşeler. Eski "sıkışık" his giderildi.
  `EditorApp::onInit` içinde `EditorTheme::ApplyModernTheme()` ile uygulanır.

### 📁 Proje (Asset) paneli — `Editor/AssetPanel.h/.cpp`
- Proje klasörünü açılır-kapanır ağaç olarak gösterir (std::filesystem; harici bağımlılık yok).
- Dosyaya çift tık: `.json` → sahne olarak açılır; `.h/.cpp/.json/.md/.glsl` → kod editörüne yüklenir.
- Sağ tık menüsü + tür etiketleri ([sahne]/[başlık]/[kaynak]/[doku]/[ses]/[font]).
- `build/`, `x64/`, `vendor/`, gizli dosyalar listede gizlenir (gürültü azaltma).

### 📝 Kod Editörü paneli — `Editor/CodeEditorPanel.h/.cpp`
- `Scripts/*.h`, `.json`, `.glsl` gibi metin dosyalarını açar, sekmelerde düzenler.
- **Ctrl+S** (panel odaktayken) → dosyayı diske GERÇEKTEN yazar; kaydedilmemiş değişiklik
  göstergesi (●). Tab girişi destekli.
- **Önemli (jüri notu):** Panel script'i derleyip ÇALIŞTIRMAZ — C++ derlemesi gerekir.
  Akış: editörde yaz → kaydet → Visual Studio'da derle. (Gerçek motorların script yazma
  akışı da budur; derleme ayrı/arka plan adımıdır.)

### Kısayol/dock güncellemeleri
- Sol panel ikiye bölündü: üst **Hiyerarşi**, alt **Proje**. **Kod Editörü** orta bölgede
  Viewport ile sekmeli açılır.
- **Ctrl+S** artık bağlama duyarlı: Kod Editörü odaktaysa kodu, değilse sahneyi kaydeder.

### Düzeltme
- AssetPanel'de `BeginPopupContextItem()` çağrısına açık ID verilerek ImGui assert'i
  (`id != 0`) giderildi.

> Bu sürüm de Linux'ta CMake ile derlenip çalıştırılarak doğrulandı (tema + Proje paneli +
> Kod Editörü görünüyor ve çökme yok).

### "Sahne aç" hangi dosyaları açar?
- **Sadece `.json`** sahne dosyaları. `.cpp` sahne sınıfları (MenuScene, GameScene...)
  koda gömülüdür ve derleme gerektirdiği için editörden "açılamaz" — bu, Unity dahil tüm
  editörlerin çalışma şeklidir (sahne = veri dosyası, kod ayrı). `.cpp` dosyalarını Proje
  panelinden açıp Kod Editörü'nde düzenleyebilirsin ama çalıştırmak için VS'de derlersin.

---

## v2.2 — İki hata düzeltmesi (kullanıcı geri bildirimi)

### 🐛 Proje panelinden dosya açılmıyordu
**Kök sebep:** AssetPanel'de dosya satırı çizildikten sonra `SameLine()` + tür etiketi
(`[başlık]` vb.) araya giriyordu; ardından çağrılan `IsItemHovered()/IsMouseDoubleClicked()`
artık TreeNode'u değil o metni yokluyordu, dolayısıyla çift tık hiçbir zaman algılanmıyordu.
**Çözüm:** Hover/tıklama kontrolleri TreeNode'un hemen ardına (etiket çiziminden ÖNCE) alındı.
Artık çift tıkla `.json` sahne açılır, `.h/.cpp/...` kod editörüne yüklenir.

### 🐛 Viewport'ta coin ve karakter "çizgi çizgi" çiziliyordu
**Kök sebep:** Coin ve karakter `SpriteAnimationComponent` (spritesheet) kullanıyor; UV
alt-bölgesi `Scene::onUpdate`'teki animasyon sisteminde hesaplanıyor. Editörün EDIT modunda
düzenlenen sahne `SceneManager` dışında yaşadığı ve `onUpdate` çağrılmadığı için (fizik/script
bilinçli olarak durdurulmuş), UV'ler JSON'daki ham `{1,1}` değerinde kalıyor → tüm spritesheet
tek quad'a sıkışıyor ("çizgi çizgi"). Tek-doku sprite'lar (kutular) etkilenmiyordu.
**Çözüm:** EDIT modunda her kare, animasyonlu sprite'ların `currentFrame` karesinin UV'si
hesaplanıp statik önizleme veriliyor. Artık coin/karakter editörde doğru görünür.

### Yerleşim iyileştirmesi
- Kod Editörü artık Viewport ile sekmeli değil, **sağ-alt ayrı bölmede** — Viewport ve Kod
  Editörü aynı anda görünür.

---

## v2.3 — Kod editörü düzeltmeleri + çoklu tema + gradient + çıkış onayı

### 🐛 Yazarken ilk harfte duraksama
**Kök sebep:** Kod editörü tamponu sabit 64 KB tek blok (`char[65536]`) idi; ImGui
`InputTextMultiline` her tuş vuruşunda bu büyük tamponu yeniden işliyordu.
**Çözüm:** Tampon `std::string`'e çevrildi ve `ImGuiInputTextFlags_CallbackResize` ile
yalnızca gerektiğinde büyüyor. Artık yazarken takılma yok.

### 🐛 Ctrl+S kaydetmiyordu
**Kök sebep:** Kod kutusu odaktayken SDL klavye olayları `onEvent`'te yutuluyordu
(metin oyuna sızmasın diye), bu yüzden `Input::isKeyPressed(SDLK_s)` hiç tetiklenmiyordu.
**Çözüm:** Ctrl+S artık ImGui'nin kendi klavye durumundan okunuyor
(`io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S)`) — metin kutusu odakta olsa bile çalışır.
Bağlam duyarlı: Kod Editörü odaktaysa kodu, değilse sahneyi kaydeder.

### 💾 Kaydedince sahneye yansıma
- Kod editöründe kaydedilen dosya **şu an açık sahnenin JSON'u** ise, sahne diskten
  otomatik yeniden yüklenir (görsel tazelik).
- **Dürüst sınır (jüri notu):** `.h/.cpp` script kaydı **çalışan koda yansımaz** — C++
  yeniden derleme gerektirir. Akış: editörde yaz → kaydet → Visual Studio'da derle.
  Bu, editör içinde derleyici/hot-reload barındırmadığımız için böyle; gerçek motorların
  çoğunda da script derlemesi ayrı/arka plan adımıdır.

### 🚪 Çıkışta kaydetme onayı
- Pencere kapatılırken (X / Alt+F4) kaydedilmemiş dosya varsa onay penceresi açılır:
  **Kaydet ve Çık** / **Kaydetmeden Çık** / **İptal**. Kaydedilmemiş dosyalar listelenir.
- `onEvent` SDL_QUIT'i yakalayıp gerekirse kapatmayı erteler.

### 🎨 Çoklu tema + gradient arka plan
- 5 hazır tema: **Gece (turuncu)**, **Okyanus (mavi)**, **Orman (yeşil)**, **Erik (mor)**,
  **Aydınlık**. Görünüm → Tema menüsünden anında değişir.
- Her temanın kendi **viewport gradient arka planı** var (yumuşak dikey degrade);
  Görünüm → Gradient arka plan ile aç/kapatılır.
- Renderer2D'ye `drawQuadGradient` (köşe-renkli quad) eklendi — gradient bunu kullanır;
  motorda ileride parçacık/ışık efektleri için de kullanılabilir genel bir ekleme.

> Bu sürüm Linux'ta CMake ile derlenip çalıştırılarak doğrulandı (tema değişimi, gradient,
> kod editörü kaydetme ve çökmesiz kapanış test edildi).
