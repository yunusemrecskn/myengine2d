# Script API başvurusu

> Bu dosya `tools/make_api_doc.py` ile başlık yorumlarından üretilir; elle düzenlemeyin.
> Script'ler yalnız `#include <Engine.h>` yazar; buradaki her şey oradan gelir.
> Kullanım örnekleri ve kavramlar: [README](../README.md), mimari: [MIMARI.md](MIMARI.md).

## Sürüm ve kararlılık politikası

Script SDK'sı motorla aynı sürüm numarasını taşır (`MAJOR.MINOR.PATCH`, bkz.
`ProjectSettings::engineVersion()`). Kural, bu belgede listelenen ve
`<Engine.h>` ile gelen her şey içindir:

- **PATCH** (5.1.0 → 5.1.1): yalnız hata düzeltmesi. API değişmez; derlenmiş
  script modülü yeniden derlenmeden çalışmaya devam eder.
- **MINOR** (5.1 → 5.2): yalnız ekleme (yeni işlev, bileşen, alan, olay).
  Mevcut script'ler kaynak olarak değişmeden derlenir. Bileşen ya da `Script`
  düzeni değiştiyse modülün yeniden derlenmesi gerekir: motor eski modülü
  `myengine_module_abi` denetimiyle reddeder ve editör kaynakları kendiliğinden
  yeniden derler (`ModuleAbi::kInterfaceRevision`).
- **MAJOR** (5 → 6): bir şey kaldırılabilir ya da adı değişebilir. Önce en az
  bir MINOR sürüm boyunca eski ad yönlendirici olarak kalır ve
  `[[deprecated("yerine ...")]]` ile işaretlenir; CHANGELOG'da taşıma notu
  verilir. Eski include yolları (`ECS/Script.h`, `ECS/Components.h`,
  `Core/Input.h`) 5.x boyunca çalışır.
- **Dosya biçimleri:** sahne, prefab ve `project.json` okuyucuları eski
  biçimleri her zaman okur ve yeni biçimde yazar; daha yeni bir motorla
  kaydedilmiş proje açılınca uyarılır.
- Bu belgede olmayan başlıklar (editör, `Renderer/RHI`, sistemlerin iç işleri)
  iç ayrıntıdır; MINOR sürümde de değişebilir.

## İçindekiler

- [Script](#script) — `Gameplay/Script.h` (170)
- [ScriptProperties](#scriptproperties) — `Scene/ScriptProperties.h` (11)
- [Input](#input) — `Platform/Input.h` (50)
- [InputMap](#inputmap) — `Platform/InputMap.h` (30)
- [Entity](#entity) — `Scene/Scene.h` (10)
- [SceneManager](#scenemanager) — `Runtime/SceneManager.h` (25)
- [GameData](#gamedata) — `Scene/GameData.h` (28)
- [Settings](#settings) — `Scene/Settings.h` (13)
- [EventBus](#eventbus) — `Scene/EventBus.h` (6)
- [TimerManager](#timermanager) — `Scene/Timers.h` (9)
- [TweenManager](#tweenmanager) — `Scene/TweenManager.h` (8)
- [TweenManager::Builder](#tweenmanagerbuilder) — `Scene/TweenManager.h` (18)
- [RayHit](#rayhit) — `Physics/PhysicsQuery.h` (1)
- [Physics](#physics) — `Physics/PhysicsQuery.h`, `Physics/PhysicsHelpers.h` (22)
- [AudioEngine](#audioengine) — `Audio/AudioEngine.h` (31)
- [Random](#random) — `Core/Random.h` (16)
- [Math](#math) — `Core/MathUtils.h` (25)
- [Localization](#localization) — `Core/Localization.h` (16)
- [BackgroundTasks](#backgroundtasks) — `Core/BackgroundTasks.h` (6)

## Script

`#include "Gameplay/Script.h"` (Engine.h içerir)

```cpp
~Script();
```

### Kimlik ve erişim

```cpp
Entity self() const;
Scene& world() const;
entt::registry& reg() const;
bool valid() const;
```

### Bileşenler

```cpp
template <typename T> T& get();
template <typename T> T* tryGet();
template <typename T> bool has() const;
template <typename T, typename... Args> T& add(Args&&... args);
template <typename T> void remove();
TransformComponent& transform();
SpriteComponent* sprite();
const std::string& name() const;
```

### Konum

```cpp
// position/rotation EBEVEYNE GÖREDİR (Godot'taki position). Dünyadaki yer
// için globalPosition/setGlobalPosition. Ebeveyni olmayan nesnede aynıdır.
glm::vec2 position() const;
void setPosition(const glm::vec2& p);
void translate(const glm::vec2& delta);
float rotation() const;
void setRotation(float degrees);
// Bildirimli çizim isteğe bağlıdır; ham alan yazımından sonra markRenderDirty çağrılır.
void setRenderUpdateMode(RenderUpdateMode mode);
void markRenderDirty(RenderDirty flags=RenderDirty::All);
auto editTransform();
auto editSprite();
glm::vec2 globalPosition() const;
void setGlobalPosition(const glm::vec2& p);
float globalRotation() const;
```

### Sahne ağacı

```cpp
// Entity silah = createChild("Silah");      // oyuncuyla birlikte gider
// findChild("Kalkan");  parent();  children();
// mermi.setParent...  → setParent(Entity{}) ile köke taşınır
Entity parent() const;
std::vector<Entity> children() const;
// Doğrudan çocuklar arasında adıyla arar (Godot: get_node("Ad")).
Entity findChild(const std::string& childName) const;
Entity createChild(const std::string& childName);
// Bu nesneyi other'ın çocuğu yapar (Entity{} → köke taşır). keepWorld:
// dünyada yerinde kalır. Kendi alt ağacına bağlanamaz (false döner).
bool setParent(Entity other, bool keepWorld = true);
```

### Yaşam döngüsü

```cpp
// Nesneyi (çocuklarıyla) kare sonunda yok eder (Godot queue_free). Bu
// karenin geri kalanında nesne ve script geçerlidir; destroy()'dan sonra
// ses çalmak, puan eklemek güvenlidir.
void destroy();
// Başka bir nesneyi kare sonunda yok eder.
void destroy(Entity other);
bool isQueuedForDestroy() const;
// `seconds` sonra yok eder (mermi ömrü, geçici efekt).
TimerHandle destroyAfter(float seconds);
```

### Arama

```cpp
Entity find(const std::string& tag) const;
std::vector<Entity> findAll(const std::string& tag) const;
Entity findInGroup(const std::string& group) const;
std::vector<Entity> findAllInGroup(const std::string& group) const;
```

### Etkinlik, görünürlük, duraklatma (C1.1)

```cpp
// Kapalı nesne çizilmez, script'i güncellenmez (onDisable/onEnable
// çağrılır), fizik gövdesi devre dışı; çocukları da kapalıdır. Gizli
// nesne yalnız çizilmez. Değişiklik aynı karede geçerlidir.
void setEnabled(bool on);
void setEnabled(Entity other, bool on);
bool isEnabled() const;
bool isEnabled(Entity other) const;
void setVisible(bool on);
void setVisible(Entity other, bool on);
bool isVisible() const;
// Oyunu duraklatır: fizik durur, "Duraklatılabilir" nesneler donar;
// işleme modu "Her zaman" ya da "Yalnız duraklatılınca" olanlar çalışır.
void pauseGame(bool paused = true);
bool isGamePaused() const;
void setProcessMode(ProcessMode mode);
void setProcessMode(Entity other, ProcessMode mode);
```

### Başka nesnenin script'i

```cpp
// Nesnenin script'i T türündeyse ona erişilir; değişkenleri ve işlevleri
// doğrudan kullanılır:  if (auto* o = scriptOf<OyuncuScript>(diger)) o->hasarAl(1);
// Script henüz başlamadıysa (sahnenin ilk karesi) burada başlatılır. Yoksa,
// türü başkaysa ya da nesne silinmişse nullptr. İşaretçiyi saklamayın, her
// seferinde sorun: nesne silinince ve hot reload'da geçersiz olur.
template <typename T> T* scriptOf(Entity other) const;
// Adıyla bulunan ilk nesnenin script'i:  scriptOf<KapiScript>("Kapi2")
template <typename T> T* scriptOf(const std::string& tag) const;
```

### Gruplar

```cpp
void addToGroup(const std::string& group);
void removeFromGroup(const std::string& group);
bool inGroup(const std::string& group) const;
// Başka nesne bu grupta mı? (çarpışmada "düşmana mı değdim?")
bool inGroup(Entity other, const std::string& group) const;
// Başka nesnenin adı.
std::string nameOf(Entity other) const;
```

### Mesafe / yön

```cpp
float distanceTo(const glm::vec2& point) const;
float distanceTo(Entity other) const;
bool isNear(Entity other, float range) const;
glm::vec2 directionTo(const glm::vec2& point) const;
glm::vec2 directionTo(Entity other) const;
// Hedefe (dünya noktası) doğru `step` piksel ilerler (fizik kullanmayan basit takip).
void moveToward(const glm::vec2& target, float step);
void moveToward(Entity other, float step);
```

### Fizik

```cpp
RigidBodyComponent* body();
CharacterBodyComponent* character();
// Karakter gövdesinde karakterin hızı, değilse fizik gövdesinin hızı.
// Birim px/sn (projenin Script hız birimi metre ise fizik gövdesinde m/sn:
// Ayarlar > Fizik katmanları).
glm::vec2 velocity();
void setVelocity(const glm::vec2& v);
// Başka nesnenin hızı (ör. az önce üretilen mermi).
void setVelocityOf(Entity other, const glm::vec2& v);
// Karakteri hızıyla bir kare yürütür: duvarda durur, zeminde ve
// yokuşta kayar, yerçekimini uygular (Godot move_and_slide). Bir şeye
// çarptıysa true. Nesnede Karakter Gövdesi olmalı.
bool moveAndSlide(float dt);
bool isOnCeiling() const;
void setVelocityX(float x);
void setVelocityY(float y);
// Anlık itme (kütle × hız; hız biriminde): zıplama, patlama itişi.
void applyImpulse(const glm::vec2& impulse);
// Sürekli itiş (roket motoru, rüzgâr, mıknatıs): her karede çağrılır,
// etkisi kare hızından bağımsızdır. Kuvvet = kütle × ivme (hız birimi/sn).
void applyForce(const glm::vec2& force);
// Sürekli döndürme kuvveti (N·m); applyForce gibi her karede çağrılır.
void applyTorque(float torque);
// Ayakların altında zemin var mı? (Box2D uzamsal sorgusu — tüm entity'leri
// elle dolaşmaz.) Yükselirken false döner: zıplama tepesinde çift zıplama yok.
// Karakter gövdesinde son moveAndSlide'ın sonucu.
bool isOnFloor(float probe = 4.f) const;
// direction: -1 sol, +1 sağ (karakterde 0 = herhangi bir yan).
bool isOnWall(float direction, float probe = 3.f) const;
Physics::RayHit raycast(const glm::vec2& direction, float length, std::uint16_t mask = CollisionLayer::All) const;
std::vector<entt::entity> overlapCircle(float radius, std::uint16_t mask = CollisionLayer::All) const;
```

### Çarpışma

```cpp
// Bu nesnenin Fizik Gövdesi bir şeye çarpınca ya da bir Tetik alanına
// girince (ya da tetikse içine bir şey girince) çağrılır:
// onCollision([this](Entity diger) {
// if (inGroup(diger, "dusman")) { hasarAl(1); destroy(diger); }
// });
// Nesnede Fizik Gövdesi ve bir çarpıştırıcı olmalı. İki KİNEMATİK gövde
// (CharacterBody'li oyuncu ↔ kinematik düşman) temas üretmez (Box2D kuralı):
// birinde tetik (isSensor) çarpıştırıcı kullanın ya da overlaps() ile sınayın.
void onCollision(std::function<void(Entity)> fn);
// Temas bittiğinde (tetik alanından çıkınca).
void onCollisionEnd(std::function<void(Entity)> fn);
```

### Nesne üretme

```cpp
// Prefab dosyasından yeni nesne kurar ve dünyada `at` noktasına koyar
// (mermi, düşman, efekt). Fizik gövdesi hemen kurulur, aynı karede hız
// verilebilir; script'lerinin onCreate'i hemen çalışır (onCollision
// dinleyicisi ilk temasını kaçırmaz), ilk onUpdate sonraki karededir:
// Entity mermi = spawn("prefabs/mermi.prefab.json", globalPosition());
// setVelocityOf(mermi, {600.f, 0.f});
Entity spawn(const std::string& prefabPath, const glm::vec2& at);
// Bu nesnenin yerinde üretir.
Entity spawn(const std::string& prefabPath);
```

### Fare

```cpp
// Farenin oyun dünyasındaki yeri (nişan alma, tıklanan yere yürüme).
// Kamera yoksa (0, 0).
glm::vec2 mouseWorldPosition() const;
```

### Ekran

```cpp
// Dünya noktasının oyun görüntüsündeki yeri: 0..1, sol alt köken (arayüzün
// tutunma noktasıyla aynı). Düşmanın üstünde can çubuğu, ekran dışındaki
// hedefe kenarda ok. Kamera yoksa (-1, -1).
glm::vec2 worldToScreen(const glm::vec2& point) const;
// Bu nesne kameranın gördüğü alanda mı? Sprite'ı varsa boyutu (ölçek ve
// her açı dahil) hesaba katılır. margin > 0 görüş alanını her yönde o kadar
// (dünya birimi) genişletir. Ekrandan çıkan mermiyi silmek, görünmeyen
// düşmanı bekletmek için:
// if (!isOnScreen(64.f)) destroy();
bool isOnScreen(float margin = 0.f) const;
bool isOnScreen(Entity other, float margin = 0.f) const;
```

### Yol bulma

```cpp
// Bu nesneden hedefe engellerin etrafından geçen yol (dünya noktaları;
// ilki bu nesnenin konumu). Ulaşılamazsa boş.
std::vector<glm::vec2> findPath(const glm::vec2& target) const;
// Yol Bulma Ajanı varsa hedefe yürütür (ajan yoksa eklenir).
void navigateTo(const glm::vec2& target);
void navigateTo(Entity other);
// Yolu ve otomatik takibi iptal eder. autoMove açıksa yürüyüş hızını
// durdurur; platform karakterinin/gövdesinin düşüş hızını korur.
void stopNavigation();
bool navigationFinished() const;
// Izgarayı hemen yeniden kurdurur. Statik fizik engelleri değişince
// (kapı silindi, duvar taşındı) bu kendiliğinden olur; fiziksiz sahnede
// tilemap hücreleri değişince çağrılır.
void refreshNavigation();
```

### Parçacıklar

```cpp
// Bu nesnenin yayıcısını (CPU ya da GPU) açar/kapatır. Kapanınca yeni
// parçacık doğmaz, yaşayanlar ömrünü tamamlar.
void setEmitting(bool on);
// GPU yayıcısını baştan başlatır (tek seferlik patlamayı yeniden oynatır).
void restartParticles();
// Tek seferlik patlama (bitince kendini siler). Renk sonunda saydamlaşır;
// görünüm BurstStyle ile:
// BurstStyle kivilcim; kivilcim.blend = BlendMode::Add; kivilcim.unshaded = true;
// spawnBurst(konum, 24, { 1.f, 0.7f, 0.3f, 1.f }, kivilcim);
Entity spawnBurst(const glm::vec2& at, int count, const glm::vec4& color, const BurstStyle& style =;
// Editörde tasarlanmış yayıcı prefab'ından patlama (count < 0: yayıcının en çoğu).
Entity spawnBurst(const std::string& prefab, const glm::vec2& at, int count = -1);
```

### Sprite kareleri (SpriteAnimation klipleri)

```cpp
// Sprite sayfasının adlı klibini oynatır ("bekle", "kos"...; Godot'taki
// AnimatedSprite2D.play). Aynı klip oynuyorsa baştan almaz (restart = true
// ile alır). Klip ya da SpriteAnimation yoksa false.
bool playFrames(const std::string& clip, bool restart = false);
bool playFrames(Entity other, const std::string& clip, bool restart = false);
// Oynayan klibin adı (klipsiz: boş).
std::string currentFrames() const;
// Döngüsüz klip (ör. "vurus") son karesine varıp durdu mu.
bool framesFinished() const;
```

### Animasyon (AnimationPlayer)

```cpp
// Bu nesnenin oynatıcısında animasyon başlatır; zaten çalıyorsa baştan
// almaz (restart = true ile alır). Yoksa false.
bool playAnimation(const std::string& name, bool restart = false);
bool playAnimation(Entity other, const std::string& name, bool restart = false);
void stopAnimation(bool resetToStart = false);
bool isAnimationPlaying(const std::string& name =;
std::string currentAnimation() const;
// Olay iz'indeki anahtar (ör. "adim", "vurus") bu nesnenin animasyonunda gelince.
void onAnimationEvent(const std::string& name, std::function<void()> fn);
// Döngüsüz animasyon bitince (adıyla).
void onAnimationFinished(std::function<void(const std::string&)> fn);
```

### Animasyon durum makinesi (AnimationTree)

```cpp
// Script yalnız parametreleri yazar; hangi animasyonun çalacağına
// Animasyon Ağacı'ndaki geçişler karar verir:
// setAnimParam("hiz", std::abs(velocity().x));
// setAnimFlag("yerde", isOnFloor());
// if (Input::isActionPressed("saldir")) fireAnimTrigger("saldir");
void setAnimParam(const std::string& name, float value);
void setAnimFlag(const std::string& name, bool value);
// Tetik: bir geçiş kullanınca (ya da bu karenin sonunda) kendiliğinden kapanır.
void fireAnimTrigger(const std::string& name);
float animParam(const std::string& name) const;
// Durum makinesinin güncel durumu ("Kos"); ağaç yoksa boş.
std::string animState() const;
// Kurallara bakmadan duruma geç (ör. ölünce "Olum").
void travelAnimState(const std::string& state);
// Bu nesnenin durumu değişince (önceki, yeni).
void onAnimationState(std::function<void(const std::string& from, const std::string& to)> fn);
```

### Arayüz (UI)

```cpp
// Düğme bu karede basıldı mı (fareyle ya da odaktayken Enter/gamepad A)?
// if (buttonPressed("Basla")) loadScene("level1.json");
bool buttonPressed(const std::string& name) const;
// Her basışta çağrılır: onClick("Ayarlar", [this] { showUI("AyarPaneli"); });
void onClick(const std::string& name, std::function<void()> fn);
// Kaydırıcı ve ilerleme çubuğunun değeri; onay kutusu ve açılır düğmede 0/1.
float uiValue(const std::string& name) const;
void setUIValue(const std::string& name, float value);
// Etiketin, düğmenin ya da onay kutusunun yazısı (çeviri anahtarı olabilir).
void setUIText(const std::string& name, const std::string& text);
// Metin kutusunun (ya da etiketin, düğmenin) yazısı.
std::string uiText(const std::string& name) const;
// Metin kutusunda Enter'a basılınca (sohbet, isim girişi, şifre).
void onTextSubmitted(const std::string& name, std::function<void(const std::string&)> fn);
// Metin kutusunun yazısı her değiştiğinde.
void onTextChanged(const std::string& name, std::function<void(const std::string&)> fn);
// Açılır listenin seçili öğesi ya da sekmelerin seçili sayfası (yoksa -1).
int uiSelected(const std::string& name) const;
void setUISelected(const std::string& name, int index);
// Açılır listede seçim değişince (sıra ve yazı).
void onItemSelected(const std::string& name, std::function<void(int, const std::string&)> fn);
// Sekme değişince.
void onTabChanged(const std::string& name, std::function<void(int)> fn);
// Bir metin kutusuna yazılıyor mu: yazarken klavyeyle oynanan şeyleri (ham
// Input::isKeyHeld) atlamak için. Eylemler (Input::action) zaten susar.
bool isTypingText() const;
// Arayüz nesnesini (ve çocuklarını) gösterir / gizler: menü, duraklatma paneli.
void showUI(const std::string& name, bool visible = true);
void hideUI(const std::string& name);
// Kaydırma kutusunun kayması (UI birimi; y aşağı, x sağa). scrollUIToEnd: en alta (sohbet, günlük).
glm::vec2 uiScroll(const std::string& name) const;
void scrollUI(const std::string& name, glm::vec2 scroll);
void scrollUIToEnd(const std::string& name);
// Klavye/gamepad odağını verir (ok tuşları ve Enter o kontrolden başlar).
void focusUI(const std::string& name);
// Fare bir arayüz panelinin/düğmesinin üstünde mi? (Tıklama oyuna gitmesin.)
bool pointerOverUI() const;
```

### Çeviri (translations.csv)

```cpp
// Anahtarın etkin dildeki metni; anahtar yoksa kendisi döner.
// Metin bileşenine anahtarın kendisi yazılırsa çevirisi kendiliğinden görünür;
// sayı gibi değişen parçalar için:  yazi.text = tr("GOLD", { std::to_string(altin) });
std::string tr(const std::string& key) const;
std::string tr(const std::string& key, const std::vector<std::string>& args) const;
// "tr", "en"... ya da "auto" (sistem dili). Metin bileşenleri hemen değişir;
// oyuncunun seçimini saklamak için GameData::save kullanın.
void setLanguage(const std::string& code);
std::string language() const;
std::vector<std::string> languages() const;
```

### Zaman

```cpp
// Zamanlayıcılar bu entity'ye bağlıdır: entity yok edilirse iptal olur.
// Script silinirse (nesne silinmese de: script değiştirildi) iptal olur.
TimerHandle after(float seconds, std::function<void()> fn);
TimerHandle every(float seconds, std::function<void()> fn);
void cancelTimer(TimerHandle handle);
```

### Arka plan işi (çoklu iş parçacığı)

```cpp
// Ağır bir hesap (prosedürel harita, uzun yol arama, büyük kayıt dosyası)
// oyunu dondurmasın: work arka plandaki bir iş parçacığında çalışır, done
// sonucu bir sonraki karenin başında ANA iş parçacığında alır — sahneye ve
// bileşenlere orada dokunun. work içinde sahneye, bileşenlere ve bu
// script'in üyelerine DOKUNMAYIN; girdileri değer olarak yakalayın.
// Script silinirse done çağrılmaz (Core/BackgroundTasks.h).
// runInBackground([w = genislik, h = yukseklik] { return labirentUret(w, h); },
// [this](std::vector<int> harita) { haritayiKur(harita); });
template <typename Work, typename Done> void runInBackground(Work work, Done done);
// Sonucu beklenmeyen iş (ör. kayıt dosyasını sıkıştırıp yazmak).
template <typename Work> void runInBackground(Work work);
```

### Tween

```cpp
// onComplete script silinmişse çağrılmaz (başka nesnenin tween'i, bu
// nesne öldükten sonra bitse bile).
TweenManager::Builder tween();
TweenManager::Builder tween(Entity other);
```

### Olaylar

```cpp
template <typename E> void emit(const E& event);
// Script silinince dinleyici kendiliğinden kaldırılır.
template <typename E> void on(std::function<void(const E&)> handler);
```

### Tetik alanı

```cpp
// İki entity'nin kutuları örtüşüyor mu? (Eksen hizalı; dönüş yok sayılır.)
// Kutu çarpıştırıcının sınır kutusudur (kutu, daire, kapsül ya da çokgen;
// ofset ve ölçek dahil); çarpıştırıcı yoksa Sprite boyutu.
// "Oyuncu paraya/ölüm bölgesine/kapıya değdi mi?" gibi tetiklerin en
// basit ve her Box2D sürümünde güvenilir yolu.
bool overlaps(Entity other) const;
bool overlaps(const std::string& tag) const;
// Oyundan çık: dışa aktarılan oyunda uygulama kapanır, editörde yalnız
// oynatma durur. (Application::get()->quit() editörü de kapatır; kullanmayın.)
void quitGame();
```

### Sahneler

```cpp
// Yollar proje köküne göredir ("level2.json"). Geçiş kare sonunda olur;
// çağıran script o karenin geri kalanını güvenle bitirir.
// loadScene   : her şeyi kapat, bu sahneyi aç (fade > 0 → kararıp açılır)
// pushScene   : üstüne aç (duraklatma menüsü); alttaki sahne donar
// popScene    : üstteki sahneyi kapat, alttaki kaldığı yerden sürer
// reloadScene : bu sahneyi baştan başlat
// Sahneler arası veri (skor, can...) için GameData::setInt/getInt vb.
void loadScene(const std::string& path, float fade = 0.35f);
// Görselleri arka planda yükleyip açar; bu arada oyun akar (yükleme ekranı):
// loadSceneAsync("Bolum2.json");  ...  bar->value = loadingProgress();
void loadSceneAsync(const std::string& path, float fade = 0.35f);
float loadingProgress() const;
void pushScene(const std::string& path);
void popScene();
void reloadScene(float fade = 0.35f);
```

### Kayıt / yükleme

```cpp
// GameData deposunu (skor, açılan bölümler, ayarlar...) diske yazar/okur.
// if (hasSave()) loadGame();   ...   saveGame();
static bool saveGame(const std::string& slot = "");
static bool loadGame(const std::string& slot = "");
static bool hasSave(const std::string& slot = "");
static bool deleteSave(const std::string& slot = "");
```

### Ses & kamera

```cpp
// Tek seferlik ses (volume 0..1), Efekt yolundan. Başka yol için:
// AudioEngine::playSound(path, volume, AudioBus::UI).
void playSound(const std::string& path, float volume = 1.f);
// Dünyadaki bir noktadan çalan tek seferlik ses: kameraya uzaklığına göre
// kısılır (maxDistance px'te sessiz) ve sağa/sola kayar.
// playSoundAt("patlama.wav", globalPosition());
void playSoundAt(const std::string& path, glm::vec2 position, float volume = 1.f, float maxDistance = 1000.f);
// Bu nesnenin Ses Kaynağı bileşenini baştan çalar / durdurur.
bool playAudio();
void stopAudio();
bool isAudioPlaying() const;
void shakeCamera(float strength, float duration);
```

### Girdi kısayolu

```cpp
// Sabit tuş yerine isimli eylem kullan: Platform/InputMap.h'a bak.
static Input::ActionRef action(const std::string& name);
static float axis(const std::string& negative, const std::string& positive);
```

## ScriptProperties

`#include "Scene/ScriptProperties.h"` (Engine.h içerir)

### Script'in kullandığı arayüz

```cpp
void add(const char* name, float& v, float min = 0.f, float max = 0.f, const char* tip = nullptr);
void add(const char* name, int& v, int min = 0, int max = 0, const char* tip = nullptr);
void add(const char* name, bool& v, const char* tip = nullptr);
void add(const char* name, std::string& v, const char* tip = nullptr);
void add(const char* name, glm::vec2& v, const char* tip = nullptr);
// RGBA renk (0..1): Inspector renk seçici gösterir.
void color(const char* name, glm::vec4& v, const char* tip = nullptr);
```

### Motorun kullandığı kipler

```cpp
// Describe: ayarların listesi (değer = script'teki varsayılan).
static ScriptProperties describer(std::vector<Info>& out);
// Read: çalışan script'in o anki değerleri.
static ScriptProperties reader(std::vector<Info>& out);
// Apply: kayıtlı değerleri değişkenlere yazar (bilinmeyen ad yok sayılır).
static ScriptProperties applier(const ScriptValueMap& values);
static ScriptValue toValue(Type type, const void* field);
// Kayıtlı değeri bildirilen türe çevirir (tür uyuşmazsa dokunmaz).
static bool fromValue(Type type, const ScriptValue& v, void* field, float min, float max);
```

## Input

`#include "Platform/Input.h"` (Engine.h içerir)

```cpp
// Her frame başında çağrılır
static void beginFrame();
// SDL event'ini işle (Application::processEvents çağırır)
static void processEvent(const SDL_Event& e);
// Motor kapanırken açık oyun kollarını serbest bırakır.
static void shutdown();
```

### Klavye

```cpp
static bool isKeyHeld(SDL_Keycode key);
static bool isKeyPressed(SDL_Keycode key);
static bool isKeyReleased(SDL_Keycode key);
// Bu karede basılan herhangi bir tuş (tuş atama ekranı için). Yoksa SDLK_UNKNOWN.
static SDL_Keycode anyKeyPressed();
```

### Yazı girişi (C1.8b; arayüzün metin kutusu kullanır)

```cpp
// Basılan ya da basılı tutulup tekrarlanan tuş (silme, ok tuşları).
static bool isKeyTyped(SDL_Keycode key);
// Bu karede yazılan metin (UTF-8; klavye düzeni ve IME onayı dahil).
static const std::string& textEntered();
// IME'nin henüz onaylanmamış yazısı (Çince/Japonca giriş penceresi) ve imleci.
static const std::string& textComposition();
// Yazı girişini açar/kapatır; rect: IME penceresinin konacağı imleç kutusu
// (pencere noktası, sol üst köken).
static void setTextInput(bool active, const glm::vec4& rect = glm::vec4(0.f));
// Klavye arayüzde (metin kutusuna yazılıyor): tuş bağlamalı eylemler basılı
// sayılmaz. Bırakılınca hâlâ basılı olan tuşlar, bırakılana kadar sayılmaz
// (Enter ile gönderip zıplamasın).
static void setKeyboardCaptured(bool captured);
static bool isKeyboardCaptured();
// Bu karede basılan herhangi bir oyun kolu düğmesi. Yoksa -1.
static int anyPadButtonPressed();
```

### Mouse

```cpp
static bool isMouseButtonHeld(int button);
static bool isMouseButtonPressed(int button);
static bool isMouseButtonReleased(int button);
static glm::vec2 getMousePosition();
static glm::vec2 getMouseDelta();
static float getMouseScrollY();
```

### Mouse modu

```cpp
static void captureMouse(bool capture);
// Oyun oturumu (Runtime/GameSession): fare serbest ve eylem kenar durumu
// boş başlar; oturum bitince önceki fare modu ve eylem durumu geri gelir.
static SessionScope beginSession();
```

### Oyun görüntüsü

```cpp
// Oyunun çizildiği alan (pencere noktası, sol üst köken). Varsayılan
// pencerenin tamamıdır (Application her kare bildirir); editör Oynat'ta
// görüntü panelini verir, durunca clearGameView ile bırakır.
static void setWindowSize(const glm::vec2& size);
static void setGameView(const glm::vec2& topLeft, const glm::vec2& size);
// Ekran ölçeklemeyle (C1.6): fare yine dikdörtgene göre çevrilir, ama
// kameranın gördüğü boyut oyunun mantıksal çözünürlüğüdür (logicalSize).
static void setGameView(const glm::vec2& topLeft, const glm::vec2& size, const glm::vec2& logicalSize);
// Pencerenin tamamına çizen oyun (editörsüz) ölçeklenince: fare dikdörtgeni
// ve mantıksal boyut; size 0 ise ölçekleme yok (pencerenin tamamı).
static void setWindowGameView(const glm::vec2& topLeft, const glm::vec2& size, const glm::vec2& logicalSize);
static void clearGameView();
// Farenin oyun görüntüsündeki yeri: 0..1, sol ALT köken (dışarıdaysa
// aralığın dışında). Arayüz ve dünya tıklamaları buradan hesaplanır.
static glm::vec2 getGameMouse();
static bool isMouseInGameView();
// Oyunun mantıksal boyutu (kamera 1× yakınlıkta bu kadar dünya görür):
// ölçekleme yoksa oyun görüntüsünün boyutu (pencere noktası).
static glm::vec2 getGameViewSize();
// Farenin çevrildiği oyun dikdörtgeni (pencere noktası): x, y (sol üst), genişlik, yükseklik.
static glm::vec4 getGameViewRect();
```

### Oyun kolu (gamepad)

```cpp
static bool isPadConnected();
static int padCount();
static bool isPadButtonHeld(int button);
static bool isPadButtonPressed(int button);
static bool isPadButtonReleased(int button);
// Ham eksen değeri, -1..1 (ölü bölge uygulanmış).
static float padAxis(int axis, float deadZone = 0.15f);
// Titreşim (destekleyen kollarda). güç 0..1, süre saniye.
static void padRumble(float strength, float seconds);
```

```cpp
static int touchCount();
static Touch touch(int index);
// Parmağın oyun görünümündeki yeri, getGameMouse gibi (0..1, y yukarı).
static glm::vec2 getGameTouch(int index);
```

### Oyun içi tuş atama (C1.11)

```cpp
// Bu karede basılan ilk tuş, kol düğmesi ya da ekseni (yarıdan fazla
// itilen) bağlama olarak verir; includeMouse ise fare düğmeleri de.
// Tuş ayarı ekranında "bir tuşa bas" beklemesi için (InputMap::rebind).
static bool pressedBinding(InputMap::Binding& out, bool includeMouse = false);
```

### Ekran düğmeleri

```cpp
// Bir eylemi bağlamalardan bağımsız "basılı" yapar (0..1). Eylem kenarları
// (pressed/released) bunu da görür. Arayüz düğmesinin "Girdi eylemi"
// alanı (dokunmatik kontroller) bunu her kare yazar.
static void setVirtualAction(const std::string& action, float strength);
```

### İsimli eylemler

```cpp
static bool isActionHeld(const std::string& action);
static bool isActionPressed(const std::string& action);
static bool isActionReleased(const std::string& action);
// Analog güç: dijital bağlamada 0/1, çubuk/tetikte 0..1.
static float actionStrength(const std::string& action);
```

```cpp
static ActionRef action(const std::string& name);
// İki eylemden tek eksen: (+pozitif) - (-negatif), sonuç -1..1.
static float axis(const std::string& negative, const std::string& positive);
// Dört eylemden yön vektörü. Varsayılanlar move_* eylemleridir.
// normalize=true ise çapraz hareket hızlı olmaz (uzunluk <= 1).
static glm::vec2 vector(const std::string& left = "", const std::string& right = "", const std::string& down = "", const std::string& up = "", bool normalize = true);
```

## InputMap

`#include "Platform/InputMap.h"` (Engine.h içerir)

### Bağlama kurulumu

```cpp
void addAction(const std::string& action);
void bindKey(const std::string& action, SDL_Keycode key);
void bindMouseButton(const std::string& action, int button);
void bindPadButton(const std::string& action, int button);
void bindPadAxis(const std::string& action, int axis, float direction, float deadZone = 0.35f);
void clearAction(const std::string& action);
void eraseAction(const std::string& action);
void clearAll();
bool hasAction(const std::string& action);
std::vector<std::string> actionNames();
const std::vector<Binding>* bindingsOf(const std::string& action);
// Bağlamanın insan-okur adı ("Space", "Sol Ok", "Pad A") — tuş ayarı ekranı için.
std::string describe(const Binding& binding);
std::string describeAction(const std::string& action);
```

```cpp
Snapshot snapshot();
void restore(const Snapshot& snapshot);
// Oyun oturumu (Runtime/GameSession): oturum güncel bağlamalarla (projenin
// input.json'u) başlar; bitince oturumdan önceki bağlamalar geri gelir.
SessionScope beginSession();
```

### Oyun içi tuş atama (C1.11)

```cpp
Device deviceOf(const Binding& binding);
bool sameBinding(const Binding& a, const Binding& b);
std::vector<Binding> bindingsFor(const std::string& action, Device device);
// Eylemin o aygıttaki index. bağlamasını binding yapar (yoksa ekler). Aynı
// bağlama başka eylemlerdeyse oradan kaldırılır (bir tuş iki işi yapmasın);
// kaldırıldığı eylemlerin adları döner.
std::vector<std::string> rebind(const std::string& action, const Binding& binding, int index = 0);
// Varsayılanlar: oyunun açılışındaki bağlamalar (projenin input.json'u +
// setupDefaults). Motor oyun başlarken kurar.
void setDefaults();
void resetToDefaults();
void resetAction(const std::string& action);
bool isDefault(const std::string& action);
// Bağlamalar her değiştiğinde artar (kalıcılık bunu izler).
std::uint64_t revision();
// Varsayılandan farklı eylemler (oyuncunun ayarı): JSON metni (fark yoksa boş) / geri uygula.
std::string overridesToJson();
bool applyOverrides(const std::string& jsonText);
```

### Varsayılanlar

```cpp
// ui_left/right/up/down, ui_accept, ui_cancel, move_left/right/up/down,
// jump, fire, pause — klavye + gamepad. Zaten tanımlı eylemleri EZMEZ.
void setupDefaults();
```

### Kalıcılık (oyuncunun tuş ayarları)

```cpp
bool save(const std::string& path);
bool load(const std::string& path);
```

## Entity

`#include "Scene/Scene.h"` (Engine.h içerir)

```cpp
Entity() = default;
Entity(entt::entity handle, Scene* scene);
template<typename T, typename... Args> T& addComponent(Args&&... args);
template<typename T> T& getComponent();
template<typename T> bool hasComponent() const;
template<typename T> void removeComponent();
bool isValid() const;
entt::entity getHandle() const;
operator bool() const;
bool operator==(const Entity& other) const;
```

## SceneManager

`#include "Runtime/SceneManager.h"` (Engine.h içerir)

```cpp
// Sahne türü kaydı — ismi ve nasıl oluşturulacağı. Hot reload modülünden
// yapılan kayıtlar modül kapanırken kendiliğinden silinir (fabrikanın
// kodu modüldedir); modül yeniden yüklenince yeniden kaydolur.
static void registerScene(const std::string& name, SceneFactory factory);
// Modülün kaydettiği sahne fabrikalarını siler (ScriptRegistry çağırır).
static void unregisterModule(int moduleId);
static bool hasScene(const std::string& name);
```

### Sahne stack operasyonları

```cpp
static void push(const std::string& name);
// Hazır (zaten kurulmuş) bir sahne nesnesini doğrudan yığına it.
// Editörün Oynat modu, dosyadan kurduğu RuntimeScene'i bununla push eder.
static void pushScene(std::shared_ptr<Scene> scene);
static void pop();
static void replace(const std::string& name);
// Tüm stack'i temizler. Kuyruktaki bekleyen geçişleri ve süren kararma
// efektini de iptal eder (editör Durdur'da oyundan hiçbir şey sızmasın).
static void clear();
// Oyun oturumu (Runtime/GameSession): yığın, bekleyen geçişler ve kararma
// boş başlar. Oturum bitince oturumun sahneleri HEMEN (oturum hâlâ
// etkinken) kapanır — onDestroy'daki istekler reddedilir — ve önceki
// yığın geri gelir. Kayıtlı sahne fabrikaları süreç düzeyindedir.
static SessionScope beginSession();
// Oyun "çık" dedi (script'ten quitGame()). Kararı uygulama verir
// (Application::onQuitRequested): oyun çalıştırıcısı kapanır, editör
// yalnız oynatmayı durdurur. İstek kare sonunda bir kez tüketilir.
static void requestQuit();
static bool consumeQuitRequest();
```

### Sahne dosyaları

```cpp
// Yığındaki her şeyi kapatıp dosyadaki sahneyi açar. fadeSeconds > 0 ise
// ekran kararır, sahne değişir, ekran açılır (toplam süre). Dosya
// açılamazsa mevcut sahne olduğu gibi kalır.
static void loadScene(const std::string& path, float fadeSeconds = 0.f);
// Asenkron yükleme (C1.3): sahnenin görselleri arka planda çözülür, oyun
// akmaya devam eder; hepsi yüklenince sahne loadScene gibi açılır. Bu
// arada loadingProgress() ilerlemeyi verir (yükleme ekranı). Süren bir
// asenkron yükleme varken gelen ikinci istek yok sayılır.
static void loadSceneAsync(const std::string& path, float fadeSeconds = 0.f);
static float loadingProgress();
static bool isLoading();
// Dosyadaki sahneyi mevcut sahnenin ÜSTÜNE açar (duraklatma menüsü,
// envanter...). Alttaki sahne donar; pop() ile kaldığı yerden sürer.
static void pushSceneFile(const std::string& path);
// En üstteki sahneyi kendi dosyasından yeniden açar (bölümü baştan başlat).
static void reloadScene(float fadeSeconds = 0.f);
// En üstteki sahnenin dosya yolu; dosyadan açılmadıysa boş.
static std::string currentScenePath();
```

### Geçiş efekti

```cpp
// Application her kare çağırır (oyun duraklatıldıysa çağrılmaz).
static void update(float dt);
// Ekranı örten geçiş perdesinin opaklığı (0 = yok, 1 = tam siyah).
static float transitionAlpha();
static bool isTransitioning();
```

### Güncel sahne erişimi

```cpp
static Scene* getCurrent();
static size_t getStackSize();
// Ekranda görünen sahneler, alttan üste: en üstteki ve "üst katman"
// (SceneSettings::overlay) olduğu sürece altındakiler. Yalnız en üstteki
// güncellenir; alttakiler donuk çizilir (yarı saydam duraklatma menüsü).
static std::vector<Scene*> visibleScenes();
// Application tarafından çağrılır, pending işlemleri uygular
static void processPending();
```

## GameData

`#include "Scene/GameData.h"` (Engine.h içerir)

```cpp
static void setInt(const std::string& key, int value);
static int getInt(const std::string& key, int fallback = 0);
// Tamsayıya delta ekler ve YENİ değeri döndürür (yoksa 0'dan başlar).
// Sonuç int aralığını aşarsa en yakın sınıra sabitlenir.
static int addInt(const std::string& key, int delta);
static void setFloat(const std::string& key, float value);
static float getFloat(const std::string& key, float fallback = 0.f);
static void setBool(const std::string& key, bool value);
static bool getBool(const std::string& key, bool fallback = false);
static void setString(const std::string& key, const std::string& value);
static std::string getString(const std::string& key, const std::string& fallback =;
static bool has(const std::string& key);
static void erase(const std::string& key);
static void clear();
// Depodaki bütün anahtarlar (sıralı).
static std::vector<std::string> keys();
```

### Kayıt / yükleme

```cpp
// Yuva adı dosya adıdır: harf, rakam, '-' ve '_' dışındakiler '_' olur.
static bool save(const std::string& slot = "");
// Depoyu kayıttakiyle DEĞİŞTİRİR (önceki değerler silinir). Kayıt yoksa
// ya da bozuksa false döner ve depo değişmez.
static bool load(const std::string& slot = "");
static bool saveExists(const std::string& slot = "");
static bool deleteSave(const std::string& slot = "");
static std::vector<std::string> saveSlots();
// Kaydın yazıldığı an (Unix saniyesi; yoksa 0): "Devam et — 2 saat önce".
static long long saveTime(const std::string& slot = "");
```

### Kayıt sürümü (C1.12)

```cpp
// Oyun kayıt düzenini değiştirince sürümü artırır; kayda yazılır. Eski
// kayıt yüklenince loadedVersion küçüktür ve oyun değerleri çevirir:
// GameData::setVersion(2);
// if (GameData::load() && GameData::loadedVersion() < 2)
// GameData::setInt("can", GameData::getInt("hp") * 10);
static void setVersion(int version);
static int version();
static int loadedVersion();
static int saveVersion(const std::string& slot = "");
```

### Motor kancaları

```cpp
// Kayıttan hemen önce çağrılır (Persist canlı sahnelerin nesnelerini yazar).
static void addBeforeSave(void (*hook)());
// Depo baştan değişince (load, clear, oturum) artar: kapanan sahne eski
// oyunun durumunu yeni depoya yazmasın.
static std::uint64_t generation();
// Kayıt klasörü (motor ayarlar: oyunda kullanıcı klasörü, editörde proje).
static void setSaveDirectory(const std::filesystem::path& dir);
static const std::filesystem::path& saveDirectory();
// Oyun oturumu (Runtime/GameSession): depo boş başlar, kayıtlar verilen
// klasöre yazılır (boşsa klasör değişmez). Oturum bitince önceki depo ve
// klasör geri gelir: oyunun değerleri editöre ve sonraki Oynat'a taşınmaz.
static SessionScope beginSession(const std::filesystem::path& saveDirectory =;
```

## Settings

`#include "Scene/Settings.h"` (Engine.h içerir)

```cpp
static void setInt(const std::string& key, int value);
static int getInt(const std::string& key, int fallback = 0);
static void setFloat(const std::string& key, float value);
static float getFloat(const std::string& key, float fallback = 0.f);
static void setBool(const std::string& key, bool value);
static bool getBool(const std::string& key, bool fallback = false);
static void setString(const std::string& key, const std::string& value);
static std::string getString(const std::string& key, const std::string& fallback =;
static bool has(const std::string& key);
static void erase(const std::string& key);
static std::vector<std::string> keys();
// Bekleyen değişiklikleri hemen yazar (uygulama her kare sonunda çağırır).
static void flush();
// Ayar dosyası (kayıt klasörü ayarlı değilse boş: değerler yalnız bellekte).
static std::filesystem::path file();
```

## EventBus

`#include "Scene/EventBus.h"` (Engine.h içerir)

```cpp
template <typename Event> SignalConnection on(std::function<void(const Event&)> handler);
template <typename Event> SignalConnection once(std::function<void(const Event&)> handler);
template <typename Event> void off(SignalConnection connection);
template <typename Event> void emit(const Event& event);
template <typename Event> size_t listenerCount() const;
void clear();
```

## TimerManager

`#include "Scene/Timers.h"` (Engine.h içerir)

```cpp
// `seconds` sonra bir kez çalıştırır.
TimerHandle after(float seconds, std::function<void()> callback, entt::entity owner = entt::null);
// Her `seconds` saniyede bir çalıştırır (ilk tetikleme de `seconds` sonra).
TimerHandle every(float seconds, std::function<void()> callback, entt::entity owner = entt::null);
// Sayacı iptal eder. Zaten bitmiş/geçersiz handle güvenle yok sayılır.
void cancel(TimerHandle handle);
void cancelAllOwnedBy(entt::entity owner);
void clear();
bool isActive(TimerHandle handle) const;
// Kalan süre (saniye); handle geçersizse 0.
float timeLeft(TimerHandle handle) const;
size_t activeCount() const;
// Scene::onUpdate her karede çağırır. `registry` verilirse sahibi yok
// edilmiş zamanlayıcılar sessizce iptal edilir.
void update(float dt, const entt::registry* registry = nullptr);
```

## TweenManager

`#include "Scene/TweenManager.h"` (Engine.h içerir)

```cpp
static void setPropertyAccess(PropertyGetter get, PropertySetter set);
Builder on(entt::entity entity);
void cancel(TweenHandle handle);
void cancelAllOn(entt::entity entity);
void clear();
bool isActive(TweenHandle handle) const;
size_t activeCount() const;
// Scene::onUpdate her karede çağırır.
void update(float dt, entt::registry& registry);
```

## TweenManager::Builder

`#include "Scene/TweenManager.h"` (Engine.h içerir)

```cpp
Builder(TweenManager* owner, entt::entity entity);
Builder& ease(Tween::Ease e);
Builder& delay(float seconds);
// times: tekrar sayısı, -1 = sonsuz.
Builder& loop(int times = -1);
// Her tekrarda ileri-geri oynatır (nefes alma, yüzme efektleri).
Builder& pingPong(bool on = true);
Builder& onComplete(std::function<void()> cb);
Builder& wrapCallbacks(CallbackWrap wrap);
```

### Bitirici komutlar: tween'i oluşturur ve handle döndürür

```cpp
TweenHandle moveTo(const glm::vec2& target, float duration);
TweenHandle moveBy(const glm::vec2& delta, float duration);
TweenHandle scaleTo(const glm::vec2& target, float duration);
TweenHandle rotateTo(float degrees, float duration);
TweenHandle colorTo(const glm::vec4& color, float duration);
TweenHandle fadeTo(float alpha, float duration);
// Sarsıntı: `strength` piksel genlik, süre sonunda tam olarak eski
// konuma döner (kalıcı kayma bırakmaz).
TweenHandle shake(float strength, float duration);
// Herhangi bir canlandırılabilir özellik; adlar AnimationPlayer'ın "İz
// ekle" listesindekilerle aynıdır: "light.energy", "light.color",
// "ui.color", "ui.position", "camera.zoom", "audio.volume",
// "shader:parlaklik"... Nesnede özellik yoksa tween hiçbir şey yapmadan biter.
TweenHandle propertyTo(const std::string& property, float value, float duration);
TweenHandle propertyTo(const std::string& property, const glm::vec2& value, float duration);
TweenHandle propertyTo(const std::string& property, const glm::vec3& color, float duration);
TweenHandle propertyTo(const std::string& property, const glm::vec4& value, float duration);
```

## RayHit

`#include "Physics/PhysicsQuery.h"` (Engine.h içerir)

```cpp
explicit operator bool() const;
```

## Physics

`#include "Physics/PhysicsQuery.h"` · `#include "Physics/PhysicsHelpers.h"` (Engine.h içerir)

```cpp
// İki nokta arasında ışın atar; EN YAKIN engeli döndürür.
RayHit raycast(Scene& scene, const glm::vec2& from, const glm::vec2& to, std::uint16_t mask = CollisionLayer::All);
// Yön + uzunlukla ışın (yön normalize edilmese de olur).
RayHit raycastDirection(Scene& scene, const glm::vec2& origin, const glm::vec2& direction, float length, std::uint16_t mask = CollisionLayer::All);
// Verilen entity'yi yok sayan ışın — nesnenin kendi collider'ına takılmasın.
RayHit raycastIgnoring(Scene& scene, const glm::vec2& from, const glm::vec2& to, entt::entity ignore, std::uint16_t mask = CollisionLayer::All);
// Dikdörtgenle örtüşen entity'ler (merkez + YARI boyut, piksel).
std::vector<entt::entity> overlapBox(Scene& scene, const glm::vec2& center, const glm::vec2& halfSize, std::uint16_t mask = CollisionLayer::All);
// Daireyle örtüşen entity'ler (piksel yarıçap).
std::vector<entt::entity> overlapCircle(Scene& scene, const glm::vec2& center, float radius, std::uint16_t mask = CollisionLayer::All);
// Noktanın içinde bulunduğu ilk entity (fare ile nesne seçme vb.).
entt::entity pointQuery(Scene& scene, const glm::vec2& point, std::uint16_t mask = CollisionLayer::All);
// Entity'nin ayaklarının hemen altında katı bir yüzey var mı?
// Collider'ının alt kenarından `probeDistance` piksel aşağı ışın atar.
// Yukarı doğru hızlıyken false döner → zıplama tepesinde çift zıplama olmaz.
bool isOnFloor(Scene& scene, entt::entity entity, float probeDistance = 4.f, std::uint16_t mask = CollisionLayer::All);
// Duvara temas (yön: -1 sol, +1 sağ).
bool isOnWall(Scene& scene, entt::entity entity, float direction, float probeDistance = 3.f, std::uint16_t mask = CollisionLayer::All);
inline b2BodyId getBodyId(const RigidBodyComponent& rb);
inline bool isValid(const RigidBodyComponent& rb);
```

### Velocity (m/s — metre/saniye)

```cpp
inline glm::vec2 getLinearVelocity(const RigidBodyComponent& rb);
inline void setLinearVelocity(RigidBodyComponent& rb, const glm::vec2& v);
inline float getAngularVelocity(const RigidBodyComponent& rb);
inline void setAngularVelocity(RigidBodyComponent& rb, float rad_per_sec);
```

### Force & Impulse

```cpp
// Sürekli kuvvet: N (Newton). Her karede (onUpdate) çağrılır; bir karede
// verilen kuvvetler toplanır ve sonraki karenin HER sabit fizik adımında
// uygulanır. Böylece etkisi kare hızından bağımsızdır (30 ya da 144 FPS
// aynı itişi verir). Çağırmayı bırakınca kuvvet de kalkar.
inline void beginForceWrite(RigidBodyComponent& rb);
inline void applyForce(RigidBodyComponent& rb, const glm::vec2& force_newtons);
// Impulse: anlık darbe (kg·m/s). Zıplama, patlama vb. için.
inline void applyImpulse(RigidBodyComponent& rb, const glm::vec2& impulse);
// Sürekli tork (N·m); applyForce gibi her karede çağrılır.
inline void applyTorque(RigidBodyComponent& rb, float torque);
```

### Pozisyon (teleport)

```cpp
// Fizik cismini belirli bir pikseldeki konuma taşır. Transform'u da
// değiştirmek gerekmez: nesnenin konumuna yazmak (setPosition) aynı işi
// yapar, fizik sistemi gövdeyi Transform'a taşır.
inline void teleport(RigidBodyComponent& rb, const glm::vec2& pixel_pos, float degrees = 0.f);
```

### Kütle ve durum

```cpp
inline float getMass(const RigidBodyComponent& rb);
inline void wakeUp(RigidBodyComponent& rb);
inline bool isAwake(const RigidBodyComponent& rb);
```

## AudioEngine

`#include "Audio/AudioEngine.h"` (Engine.h içerir)

```cpp
static bool init();
static void shutdown();
```

### Tek seferlik SFX

```cpp
// "Fire and forget" — ses çalınır, biter, otomatik temizlenir.
static void playSound(const std::string& path, float volume = 1.f, AudioBus bus = AudioBus::SFX);
// Dünyadaki bir noktadan: dinleyiciye (kamera) uzaklığına göre kısılır ve
// sağa/sola kayar (Audio2D). Dinleyici yoksa playSound gibi çalar.
static void playSoundAt(const std::string& path, glm::vec2 position, float volume = 1.f, AudioBus bus = AudioBus::SFX, float minDistance = 100.f, float maxDistance = 1000.f);
```

### Müzik / uzun ses

```cpp
// Bir seferde tek müzik çalar. Yeni müzik başlayınca eski durur.
static void playMusic(const std::string& path, bool loop = true, float volume = 1.f);
static void stopMusic();
static void setMusicVolume(float v);
static bool isMusicPlaying();
```

### Global kontrol

```cpp
// Ana yolun ses düzeyi (setBusVolume(AudioBus::Master, v) ile aynı).
static void setMasterVolume(float v);
static float getMasterVolume();
```

### Veri yolları (Audio/AudioMix.h)

```cpp
// Ayarlar ses aygıtı olmadan da saklanır; aygıt açılınca uygulanır.
static void setBusVolume(AudioBus bus, float volume);
static float busVolume(AudioBus bus);
static void setBusMuted(AudioBus bus, bool muted);
static bool isBusMuted(AudioBus bus);
static void setBusSolo(AudioBus bus, bool solo);
static bool isBusSolo(AudioBus bus);
// Alçak geçiren süzgeç: kesim frekansı (Hz); 0 kapatır.
static void setBusLowPass(AudioBus bus, float cutoffHz);
// Yankı: gecikme (sn) ve geri besleme (0 kapatır, en çok 0.9).
static void setBusEcho(AudioBus bus, float delaySeconds, float amount);
static AudioBusSettings busSettings(AudioBus bus);
static void setBusSettings(AudioBus bus, const AudioBusSettings& settings);
// Bütün yollar birden (proje ayarı, oturum geri yüklemesi).
static AudioMix mix();
static void applyMix(const AudioMix& mix);
```

### 2D dinleyici

```cpp
// Konumsal seslerin duyulduğu nokta (sahnenin birincil kamerası; ses
// kaynakları sistemi her kare yazar) ve ekranın yarım genişliği (dünya px).
static void setListener(glm::vec2 position, float halfWidth);
static void clearListener();
static bool hasListener();
// Çalan tek seferlik ses sayısı (testler ve istatistik için).
static int activeOneShots();
// Tek seferlik sesleri, müziği ve ses kaynaklarını susturur (editör
// Durdur'da: oyunun başlattığı hiçbir ses düzenlemeye taşınmaz).
static void stopAllSounds();
// Bütün sesi dondurur / sürdürür (editörün Duraklat düğmesi). Yalnız o an
// çalanlar durur ve sürdürülünce kaldıkları yerden devam eder. Duraklatma
// sürerken başlatılan sesler (tek kare ilerletme) normal çalar.
static void setPaused(bool paused);
static bool isPaused();
// Oyun oturumu (Runtime/GameSession): oturum duraklatılmamış başlar.
// Bitince oyunun başlattığı bütün sesler susar, duraklatma kalkar; yolların
// ayarları ve dinleyici oturumdan önceki haline döner.
static SessionScope beginSession();
// Dosyanın süresi (saniye); okunamıyor ya da çözülemiyorsa -1. Ses
// cihazı gerekmez (editör dosyayı denetlemek için kullanır). WAV, MP3,
// FLAC ve OGG Vorbis çözülür.
static float duration(const std::string& path);
```

## Random

`#include "Core/Random.h"` (Engine.h içerir)

```cpp
// Aynı tohum → aynı sayı dizisi. Tekrarlanabilir testler için.
inline void seed(std::uint32_t value);
// Yeniden rastgele tohumlar.
void reseed();
// Oyun oturumu (Runtime/GameSession): üreteci saklar ve taze bir tohumla
// başlatır; oturum bitince saklanan üreteç kaldığı yerden sürer. Oyunun
// koyduğu sabit tohum editöre ve sonraki Oynat'a taşınmaz.
SessionScope beginSession();
// [min, max] aralığında tamsayı (her iki uç dahil).
inline int range(int min, int max);
// [min, max) aralığında ondalık.
inline float range(float min, float max);
inline float value();
// p olasılıkla true (p = 0.25 → %25).
inline bool chance(float p);
inline bool coinFlip();
inline int sign();
// Bileşen bazında rastgele vektör.
inline glm::vec2 range(const glm::vec2& min, const glm::vec2& max);
// Birim çember üzerinde rastgele YÖN (uzunluk = 1).
inline glm::vec2 direction();
// Yarıçapı `radius` olan dairenin İÇİNDE düzgün dağılımlı nokta.
inline glm::vec2 insideCircle(float radius = 1.f);
// Konteynerden rastgele eleman (boşsa davranış tanımsızdır — önce boş mu bak).
template <typename Container> inline auto& pick(Container& c);
template <typename Container> inline const auto& pick(const Container& c);
// Ağırlıklı seçim: ağırlıkların indeksini döndürür (ganimet tabloları için).
inline int pickWeighted(const std::vector<float>& weights);
// Alfa = 1 olan rastgele parlak renk (hata ayıklama/efekt için).
inline glm::vec4 color();
```

## Math

`#include "Core/MathUtils.h"` (Engine.h içerir)

```cpp
inline float radians(float degrees);
inline float degrees(float radians);
template <typename T> inline T clamp(T value, T lo, T hi);
inline float clamp01(float v);
inline float sign(float v);
// Değeri hedefe doğru EN FAZLA `delta` kadar yaklaştırır; hedefi aşmaz.
// Lerp'ten farkı: hız sabittir ve hedefe gerçekten VARIR (lerp asla varmaz).
inline float moveToward(float from, float to, float delta);
inline glm::vec2 moveToward(const glm::vec2& from, const glm::vec2& to, float delta);
// Kare-alma olmadan uzaklık karşılaştırması (sıralama/menzil testleri için).
inline float distanceSquared(const glm::vec2& a, const glm::vec2& b);
inline float distance(const glm::vec2& a, const glm::vec2& b);
inline bool withinRange(const glm::vec2& a, const glm::vec2& b, float range);
// Sıfır uzunluklu vektörde NaN üretmeyen normalize.
inline glm::vec2 normalizedOrZero(const glm::vec2& v);
// Bir aralıktan diğerine doğrusal haritalama (girdi aralığı dışına taşabilir).
inline float remap(float value, float inMin, float inMax, float outMin, float outMax);
inline float remapClamped(float value, float inMin, float inMax, float outMin, float outMax);
// Değeri [0, range) aralığına sarar (negatiflerde de doğru çalışır).
inline float wrap(float value, float range);
// Izgaraya oturtma (snap) — editör ve tile tabanlı hareket için.
inline float snapped(float value, float step);
inline glm::vec2 snapped(const glm::vec2& v, float step);
// İki açı arasındaki EN KISA fark (derece) — sonuç [-180, 180].
inline float angleDelta(float fromDeg, float toDeg);
// Açılar arası lerp: 350° → 10° arası 20° döner, 340° değil.
inline float lerpAngle(float fromDeg, float toDeg, float t);
// Açıyı hedefe doğru sabit hızla döndürür (en kısa yön).
inline float rotateToward(float fromDeg, float toDeg, float maxDeltaDeg);
// Vektörün yönü (derece, +x ekseninden saat yönünün tersine).
inline float angleOf(const glm::vec2& v);
// Dereceden birim yön vektörü.
inline glm::vec2 fromAngle(float deg);
inline glm::vec2 rotate(const glm::vec2& v, float deg);
// Kare hızından bağımsız yumuşatma. Sabit `t` ile lerp, FPS değişince farklı
// hızda yumuşatır; bu sürüm dt'yi hesaba katar (kamera takibi vb. için).
inline float damp(float from, float to, float smoothing, float dt);
inline glm::vec2 damp(const glm::vec2& from, const glm::vec2& to, float smoothing, float dt);
// AABB örtüşme testi (merkez + yarı-boyut) — tetik/menzil kontrolleri için.
inline bool aabbOverlap(const glm::vec2& centerA, const glm::vec2& halfA, const glm::vec2& centerB, const glm::vec2& halfB);
```

## Localization

`#include "Core/Localization.h"` (Engine.h içerir)

```cpp
// RFC 4180 CSV: tırnaklı alanlar, "" kaçışı, hücre içinde satır sonu, BOM.
std::vector<std::vector<std::string>> parseCsv(const std::string& text);
// Gereken hücreleri tırnaklayarak yazar (çeviri tablosu düzenleyicisi).
std::string writeCsv(const std::vector<std::vector<std::string>>& rows);
// CSV metnini tablolara ekler (aynı anahtar ezilir). Hata varsa false.
bool loadCsvText(const std::string& text, std::string* error = nullptr);
// Dosyadan (oyun paketinden ya da diskten).
bool loadCsv(const std::string& path, std::string* error = nullptr);
// Projenin tabloları: translations.csv ve translations/*.csv. Yüklenen dosya sayısı.
int loadProject();
void clear();
std::vector<std::string> languages();
// "tr", "en", "pt_BR"... ya da "auto" (sistem dili). Bilinmeyen dil seçilebilir:
// çevirisi olmayan anahtarlar ilk dile düşer.
void setLanguage(const std::string& code);
// Oyun oturumu (Runtime/GameSession): oturum güncel dille başlar; oyun dili
// değiştirirse oturum bitince önceki seçim geri gelir.
SessionScope beginSession();
std::string language();
std::string systemLanguage();
// İşletim sisteminin tercih ettiği dil. Platform katmanı (pencere açılırken) verir;
// Core SDL'siz kalır. Verilmemişse "auto" ilk dile düşer.
void setSystemLanguage(const std::string& code);
bool has(const std::string& key);
// Çeviri; bu dilde yoksa ana dile ("pt_BR" → "pt"), sonra ilk dile düşer;
// anahtar hiç yoksa metnin kendisi döner. Kopya döner: tablo başka bir
// iş parçacığında yeniden yüklense de sonuç geçerli kalır.
std::string translate(const std::string& key);
// {0}, {1}... yerine args.
std::string format(const std::string& key, const std::vector<std::string>& args);
// Dil ya da tablolar değişince artar (çeviriyi önbelleğe alanlar için).
std::uint64_t revision();
```

## BackgroundTasks

`#include "Core/BackgroundTasks.h"` (Engine.h içerir)

```cpp
// İşi kuyruğa koyar. done (varsa) iş bitince ana iş parçacığında, pump'ta çalışır.
TaskId run(std::function<void()> work, std::function<void()> done =;
// Ana iş parçacığı: bitmiş işlerin geri çağrıları (Application her karenin başında).
// maxCallbacks < 0 → hepsi. Çağrılan geri çağrı sayısını döndürür.
int pump(int maxCallbacks = -1);
// Kuyrukta bekleyen + çalışan + geri çağrısı bekleyen iş sayısı.
std::size_t pending();
// Kuyruk ve çalışan işler bitene kadar bekler (testler, kapanış); geri
// çağrılar pump'ta çalışır. Süre dolarsa false.
bool waitIdle(double timeoutSeconds = 10.0);
// İş parçacığı sayısı (henüz kurulmadıysa kurulacak sayı).
int threadCount();
// Kapanış: kuyrukta bekleyen işler ve geri çağrılar atılır, çalışanlar beklenir.
// Sonra run yeniden çağrılırsa havuz yeniden kurulur.
void shutdown();
```
