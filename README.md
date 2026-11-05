# MyEngine 2D v5.1

C++17 ile geliştirilen, masaüstü odaklı bir 2D oyun motoru ve editörü. Motor; OpenGL, Metal ve Vulkan arka uçlarını ortak bir RHI katmanı üzerinden kullanır. Kullanılabilir arka uçlar derleme seçeneklerine ve işletim sistemine bağlıdır.

## Öne çıkanlar

- Entity/Component tabanlı sahne yapısı ve Godot tarzı sahne ağacı (ebeveyn-çocuk dönüşümleri)
- 2D fizik, çarpışma ve sensör desteği; Box2D v3 çözücüsü çok çekirdekte çalışır
- Sprite batching (quad başına 64 baytlık instance), görünürlük ayıklama ve kamera katmanları
- Karışım modları (toplama, çıkarma, çarpma), çizim başına doku filtresi ve döşeme
- Ekran efektleri: HDR, parlama (bloom), renk ayarı, vinyet
- 2D ışıklar, yumuşak gölgeler, normal map ve ortam ışığı (Godot PointLight2D / LightOccluder2D / CanvasModulate)
- Çokgen ve kalın çizgi (Polygon2D, Line2D), 9 dilimli sprite, parallax katmanları
- Godot benzeri özel shader'lar (`.shader`): Inspector'da düzenlenen uniform'lar, ekran okuma, sıcak yükleme; üç backend'de aynı derlenmiş kod
- Tilemap'ler GPU'da kalıcı parçalar halinde (Godot quadrant'ları gibi)
- Godot 4 ile aynı makinede, aynı görüntüyle kıyas paketi (`tools/compare_godot.sh`)
- Tilemap, parçacık, ses, animasyon ve bağlı prefab'lar (iç içe sahneler)
- Çok dilli oyunlar: CSV çeviri tabloları, oyuncunun sistem diline göre açılış
- Arayüz sistemi: çapalı yerleşim, kapsayıcılar, düğme, kaydırıcı, onay kutusu, ilerleme çubuğu; fare, klavye ve gamepad odağı
- Anahtar kareli animasyon (AnimationPlayer) ve editörde zaman çizelgesi: geçiş eğrileri, olay izleri, önizleme
- Mesafe alanlı (SDF) yazı: her boyutta, yakınlaştırmada ve döndürmede keskin; bütün puntolar tek atlası paylaşır
- GPU parçacıkları: on binlerce parçacık tek çizimle, kare başına CPU işi olmadan (yağmur, kar, ateş, patlama)
- OpenGL, Apple Metal ve Vulkan RHI arka uçları
- Son kullanıcıya hazır: indir-aç kurulum (macOS .dmg, Windows zip), açılış ekranında şablondan proje, projeler motordan ayrı (Belgeler/MyEngine Projeleri)
- Projeye özel C++ script'leri ve anında yeniden yükleme: motorun kaynak kodu ya da CMake gerekmez, yalnız bir C++ derleyicisi (örnek proje hazır derlenmiş gelir)
- Tek dosya dışa aktarma: macOS'ta tek `.app` + paylaşım `.zip`; Windows'ta oyun klasörü + `.zip`. Varlıklar tek pakette, oynayan kişi hiçbir şey kurmaz
- Otomatik kayıt ve çökme sonrası kurtarma, proje dosyası sürümü ve göç, güncelleme bildirimi
- Modern editör: tek satırlık başlık (menüler, sahne listesi, Oynat, Kaydet), sol etkinlik çubuğu, sahnede araç kutusu ve sağ tıkla nesne ekleme, şablonlu Yeni Sahne penceresi, yedi canlı tema
- CMake ile Windows, macOS ve Linux derleme akışı; Windows'ta çift tıklamayla derleyip açan `MyEngine.bat` ve taşınabilir paket üreten `Paketle-Windows.bat`
- Başlıksız mantık ve dışa aktarma testleri

## İndir ve kur

| Platform | Dosya | Kurulum |
|---|---|---|
| macOS 12+ (Apple Silicon ve Intel) | `MyEngine2D-<sürüm>-macOS.dmg` | `.dmg`'yi açın, açılan pencerede **MyEngine**'i **Uygulamalar** klasörüne sürükleyin. |
| Windows 10 (1903+) / 11, 64 bit | `MyEngine2D-<sürüm>-Windows-x64-Setup.exe` | Kurulum programını çalıştırın. Yönetici izni istemez; Başlat menüsüne (isterseniz masaüstüne) kısayol ekler, **Ayarlar > Uygulamalar**'dan kaldırılır. |
| Windows, kurulumsuz | `MyEngine2D-<sürüm>-Windows-x64.zip` | Zip'e sağ tıklayıp **Tümünü ayıkla**, sonra `MyEngine2D\MyEngine.exe`. |

**İlk açılış uyarısı:** Uygulama Apple'a kayıtlı (notarize) ve Windows'ta dijital olarak imzalı olmadığı için işletim sistemi ilk seferde uyarır. macOS'ta **Sistem Ayarları > Gizlilik ve Güvenlik** sayfasının altındaki **Yine de Aç** düğmesine basın (macOS 14 ve öncesinde uygulamaya sağ tıklayıp **Aç** da olur). Windows'ta **Ek bilgi > Yine de çalıştır** deyin. Bu yalnız bir kez gerekir.

**Güvenlik:** Dosyayı birinden aldıysanız, gönderenin ayrıca ilettiği SHA-256 özetiyle karşılaştırın: Windows'ta PowerShell'de `Get-FileHash .\MyEngine2D-<sürüm>-Windows-x64-Setup.exe`, macOS'ta Terminal'de `shasum -a 256 MyEngine2D-<sürüm>-macOS.dmg`. Editör internete yalnız güncelleme denetimi için çıkar (GitHub'dan sürüm numarasını okur, hiçbir şey indirip çalıştırmaz) ve dışarıdan bağlantı kabul etmez. Bir projenin C++ script'leri derlenip sizin yetkilerinizle çalışır: başkasından gelen projeyi, programını çalıştırır gibi, yalnız güvendiğiniz kişiden açın.

**C++ derleyicisi (isteğe bağlı):** Örnek projenin script'leri hazır derlenmiş gelir; motoru denemek ve oyun dışa aktarmak için derleyici gerekmez. Kendi script'lerinizi yazmak için bir kez kurun:

- **macOS:** Xcode Komut Satırı Araçları (`xcode-select --install`). Editör gerektiğinde kurulumu kendisi önerir.
- **Windows:** [Visual Studio Build Tools](https://visualstudio.microsoft.com/visual-cpp-build-tools/), iş yükü **C++ ile masaüstü geliştirme**.

Derleyici yoksa durum çubuğunda **DERLEYİCİ YOK** rozeti görünür; tıklamak kurulumu başlatır.

## İlk proje

MyEngine açıldığında **Proje Yöneticisi** gelir:

- **Yeni proje:** bir şablon seçin, ad ve konum verin. *Son Fener (örnek oyun)* üç bölümlük, menüsü, ayarları ve sonu olan oynanabilir bir aksiyon-platform oyunudur. Işık, gölge, fizik bulmacaları, düşman yapay zekâsı, shader, ses ve arayüz gibi motorun bütün özelliklerini kullanır; motoru tanımanın en hızlı yolu. *Boş proje* ilk sahneyi hazır bir sahne şablonundan oluşturur.
- **Yazı tipleri:** boş proje `fonts/` klasöründe dört OFL lisanslı yazı tipiyle gelir. Hepsi Türkçe harfleri kapsar ve lisans metinleri yanlarındadır.
  - Inter: arayüz.
  - Pixelify Sans: piksel sanatlı oyunlar.
  - PT Serif: masal, macera.
  - Patrick Hand: el yazısı, defter, çocuk oyunları.

  Yazı tipi alanının seçici listesinde her dosya kendi biçimiyle görünür; alanın küçük resmi seçili yazı tipiyle "Aa" gösterir.
- **Son projeler:** tıklayınca açılır; bulunamayan projeler soluk görünür, listeden kaldırmak dosyalara dokunmaz.
- **Klasörden aç:** `project.json` içeren bir proje klasörü seçin. Sahneleri olan ama `project.json`'u olmayan eski bir klasör projeye çevrilir.
- **Güven sorusu:** projenin C++ script'leri editörün içinde sizin kullanıcı yetkinizle çalışır. Bu yüzden bu bilgisayarda ilk kez açılan ve script'i olan bir proje (ör. internetten indirilmiş) açılmadan önce sorulur:
  - **Güven ve aç:** script'ler her zamanki gibi derlenip çalışır.
  - **Kısıtlı modda aç:** sahneler ve dosyalar incelenip düzenlenebilir, ama hiçbir proje kodu derlenmez ya da yüklenmez (hazır derlenmiş modül dahil); Oynat, ayrı pencerede oynatma ve dışa aktarma kapalıdır. Üstteki şeritteki **Bu projeye güven** düğmesiyle sonradan güvenebilirsiniz.

  Kendi oluşturduğunuz projeler ve script'i olmayan projeler sorulmaz. Güven **Dosya > Güveni kaldır** ile geri alınır. Liste ayar klasöründeki `trusted_projects.json` dosyasındadır; proje kendini güvenilir ilan edemez.

Projeler varsayılan olarak **Belgeler/MyEngine Projeleri** altında oluşturulur. Proje klasörü tamamen sizindir: motoru silmek, taşımak ya da güncellemek projelerinize dokunmaz. Klasörü olduğu gibi kopyalayıp başka bir bilgisayarda açabilir, sürüm kontrolüne koyabilirsiniz (`.myengine/` klasörü derleme çıktısı ve yedeklerdir; dışarıda bırakılabilir).

Editör son açılan projeyle başlar; başka bir projeye geçmek için **Dosya > Proje Yöneticisi** ya da **Dosya > Proje aç**.

`project.json` projenin kimliğidir:

```json
{
  "name": "Uzay Macerası",
  "formatVersion": 1,
  "engineVersion": "5.1.0",
  "startScene": "Menu.json",
  "game": { "title": "Uzay Macerası", "width": 1280, "height": 720, "fullscreen": false,
            "version": "1.0.0", "bundleId": "com.myengine.uzay-macerasi", "icon": "ikon.png" }
}
```

`game` bölümü dışa aktarma penceresinden düzenlenir. Bilinmeyen alanlar korunur.

## Ayarlar

**Dosya > Proje ayarları** (Ctrl/⌘+,) projenin bütün ayarlarını tek pencerede toplar:

- **Genel**: proje adı, oyun başlığı, sürüm, paket kimliği, simge, başlangıç sahnesi, oyun dili.
- **Görüntü**: oyun penceresinin boyutu, tam ekran ve oyunun **çizim arka ucu** (Otomatik, Metal, OpenGL, Vulkan). Dışa aktarılan oyun ve "Ayrı pencerede oyna" bunu kullanır; oyuncunun bilgisayarında açılamazsa oyun kendiliğinden diğerini dener.
- **Girdi**: eylemler (`jump`, `fire`, `move_left`...) ve bağlantıları. "+" ile tuşa ya da oyun kolu düğmesine basarak atanır; fare ve çubuk yönleri listeden seçilir. Projenin `input.json` dosyasına yazılır. Varsayılan haritada zıplama Boşluk ve kolun A düğmesidir. W ve yukarı ok `move_up`'tadır; yukarı nişan alan ya da tırmanan oyunda W zıplatmaz. W ile zıplamak isteyen oyun bunu buradan ekler.
- **Fizik katmanları**: 16 çarpışma katmanının adı (Inspector'daki katman seçimi bu adları gösterir) ve script hız birimi.
- **Editör > Çizim**: editörün kendi arka ucu; seçimden sonra "Şimdi yeniden başlat".

Paketlerde bulunan arka uçlar: macOS'ta Metal ve OpenGL, Windows'ta OpenGL ve Vulkan.

Hiyerarşide **kardeş nesneler aynı adı taşımaz**: oluşturulan, çoğaltılan ya da taşınan nesne gerekiyorsa numaralanır ("Coin", "Coin 2"). Eski sahnelerdeki aynı adlar hiyerarşide işaretlenir ve tek tıkla numaralandırılır. Birden çok nesneyi birlikte bulmak için gruplar kullanılır (`findAllInGroup("coin")`).

## Proje paneli ve içerik akışı

Editördeki **Proje** paneli yalnızca etkin oyun projesinin içeriğini gösterir. Motorun kendi `core/`, `editor/`, `thirdparty/` gibi kaynak dizinleri bu panelde gezinilebilir içerik olarak sunulmaz. Bu ayrım, oyun içeriği üzerinde çalışırken motor kaynaklarının yanlışlıkla değiştirilmesini önler.

Panelin üst satırında gezinme, konum, arama ve eylem ikonları (**Yeni**, **Dosya Ekle**, **Proje Aç**) yer alır; ipuçları her ikonun ne yaptığını söyler.

- **Proje Aç** başka bir proje açar (Proje Yöneticisi'nin **Klasörden aç**'ıyla aynı). Açık proje; sahne açma, Play ve dışa aktarma işlemlerinin bağlamıdır.
- **Yeni** menüsünden klasör, metin dosyası, C++ dosyası, shader veya sahne oluşturun.
- **Dosya Ekle** ile diskteki bir dosyayı panelde açık olan klasöre kopyalayın. Mevcut bir hedef varsa editör onay ister.
- Geri, ileri ve üst klasör düğmeleriyle gezinin; arama alanıyla etkin klasörü filtreleyin.
- Dosyaya çift tıklayarak uygun editörde açın. Desteklenen varlıklar Sahne görünümüne veya Inspector’a sürüklenebilir.
- **Yeniden adlandır** (sağ tık ya da `F2`): pencere dosyanın hangi dosyalarda kaç kez kullanıldığını listeler. **Başvuruları güncelle** açıkken sahnelerdeki, prefab'lardaki, script'lerdeki (`spawn("prefabs/...")`) ve `project.json`'daki tırnaklı yollar yeni ada yazılır.
- **Taşı:** dosyayı ya da klasörü başka bir klasöre veya üstteki konum çubuğuna sürükleyin. Başvurular aynı şekilde güncellenir; klasör taşınınca içindeki her yolun başvurusu da.
- Dosyanın yan dosyaları onunla gider: `resim.png.meta` (kimlik ve içe aktarma ayarı) ve karo görselinin `resim.tileset.json`'u. Açık sahne sekmeleri, geri alma geçmişi ve kod editöründeki açık dosyalar yeni yolları alır; kaydedilmiş sahne kirli sayılmaz.
- **Çöp Sepeti'ne taşı** (sağ tık ya da `Delete`): dosya kalıcı silinmez, sistemin Çöp Sepeti'ne (Windows'ta Geri Dönüşüm Kutusu) gider. Kullanılıyorsa pencere nerede kullanıldığını kırmızıyla gösterir. Sahne sekmesinde açık ya da kaydedilmemiş bir dosya silinmez; oyun çalışırken dosya taşınmaz.
- Seçili dosyanın bilgisi panelin altındaki şeritte görünür: görselse küçük resmi, piksel boyutu, dosya boyutu ve içe aktarma ayarı (değiştirilebilir).

Panel proje kökünün dışına çıkmaz; sembolik bağlantılar izlenmez ve derleme çıktıları gibi proje içeriği olmayan dizinler filtrelenir. Başka bir oyun üzerinde çalışmak için motor klasörünü taşımak yerine **Proje Aç** ile yeni bir kök seçin. Proje panelini klavyeden `Ctrl/⌘+P` ile öne getirebilirsiniz.

## Kod editörü

Dahili kod editörü şu dosya aileleri için sözdizimi renklendirmesi sağlar:

- C ve C++ kaynak/başlık dosyaları
- GLSL shader dosyaları
- Metal shader dosyaları
- JSON ve JSON tabanlı proje verileri

Kod, eşit genişlikli (monospace) bir yüzle çizilir; anahtar sözcükler ve önişlemci satırları kalın gösterilir.

### Hata işaretleri

C++ script'i yazarken hatalar kaydetmeden görünür: yazmayı bıraktıktan kısa süre sonra dosya arka planda projenin derleyicisiyle denetlenir (yalnız sözdizimi ve anlam denetimi; modül üretilmez, diskteki dosyaya dokunulmaz).

- Hatalı satır kırmızı, uyarılı satır sarı boyanır; satır numarasının yanında işaret çıkar.
- Hatalı yerin (tanımsız ad, eksik `;` …) altı dalgalı çizilir, ileti satırın sonunda soluk yazılır. Fareyle üzerine gelince iletinin tamamı ve notları görünür.
- Alt şeritte hata ve uyarı sayısı, imlecin satırındaki ileti ve imleç konumu yer alır. Sayaca tıklamak ya da **F8** sonraki hataya götürür (**Shift**: önceki).
- Script'in kendi başlığındaki hata, o başlığı içeren `#include` satırında gösterilir.
- Kaydedince yapılan derlemenin sonuçları da aynı işaretlere yansır. **Konsol**'daki derleyici hatasına tıklamak dosyayı o satırda açar.
- Denetim için derleyici gerekir (macOS'ta Xcode Komut Satırı Araçları, Windows'ta Visual Studio Build Tools); yoksa alt şerit bunu söyler.

### Kod tamamlama

C++ script'i yazarken öneri listesi kendiliğinden açılır; **Ctrl+Boşluk** onu kelime boşken de açar. Öneriler motorun kendi başlıklarından okunur, bu yüzden liste hep API ile aynıdır: Script'in yöntemleri imzası ve açıklamasıyla, `Input::` / `GameData::` / `Math::` / `Random::` / `Physics::` kapsamları, `Tween::Ease::` gibi sayımlar, belgedeki adlar ve C++ anahtar sözcükleri.

Tırnak içinde bağlama göre öneri gelir: `action("…")` girdi eylemlerini, `playSound("…")` ses dosyalarını, `spawn("…")` prefab'ları, `loadScene("…")` sahneleri, `find("…")` açık sahnedeki nesne adlarını, `inGroup(…, "…")` grupları önerir.

- **↑ / ↓** listede gezer (liste açıkken imleç satır değiştirmez).
- **Tab** ya da **Enter** seçili öneriyi yazar; yöntemlerde imleç parantezin içine gelir.
- **Esc** listeyi kapatır. Seçili önerinin açıklaması listenin altında görünür.

### Görünüm: renk şeması ve font

Kod Editörü araç çubuğundaki **Görünüm** düğmesi renk şemasını, fontu ve puntoyu değiştirir. Seçim kullanıcı ayarlarına yazılır ve sonraki açılışta korunur.

On bir renk şeması gelir. Modern şemalar: One Dark, Dracula, Monokai, Solarized Dark, Nord, Gruvbox Dark, GitHub Light, Solarized Light. Retro monokrom şemalar: **CRT Yeşil Fosfor**, **CRT Kehribar** ve **Monokrom** — bu üçünde tek bir hüzme rengi vardır ve sözdizimi ayrımı dönemin monitörlerindeki gibi yalnız parlaklık kademeleriyle (ve kalın yüzle) yapılır. Listede her adın yanında o şemanın kendi renklerinden küçük bir örnek görünür. Şema yalnız kodu etkiler; editörün genel arayüz teması ayrıdır (**Görünüm ▸ Tema** menüsü), böylece arayüzü koyu tutup kodu açık şemada okuyabilirsiniz.

Font listesi iki kaynaktan gelir:

- **Projeyle gelenler (modern):** JetBrains Mono, Fira Code, Source Code Pro, Cascadia Code ve IBM Plex Mono — normal + kalın yüzleriyle, SIL OFL 1.1 lisans dosyalarıyla birlikte.
- **Projeyle gelenler (retro):** VT323 (DEC terminal), PxPlus IBM VGA (MS-DOS 8×16 metin modu, CC BY-SA 4.0) ve Fixedsys Excelsior. Bunların kalın yüzü yoktur; dönemin metin modlarında da yoktu. Piksel ızgarasına oturdukları için tam sayı puntolarda en iyi görünürler — VGA için 16 veya 32, VT323 için 16 veya 24 punto deneyin.
- **Sistemde kurulu olanlar:** macOS'ta Menlo, SF Mono, Monaco; Windows'ta Consolas, Courier New; Linux'ta DejaVu Sans Mono, Liberation Mono ve benzerleri. Yalnız gerçekten kurulu olanlar listelenir.

Başka bir font eklemek için `.ttf`/`.otf` dosyasını `Assets/fonts/` klasörüne koymanız yeterlidir; listede kendiliğinden çıkar. `AdıX-Regular.ttf` ile `AdıX-Bold.ttf` çifti otomatik eşlenir.

Kaydetme işlemi önce aynı dizinde geçici bir dosya oluşturur ve ardından hedefi atomik olarak değiştirir; mevcut dosya izinleri korunur. Kaydedilmemiş bir sekmeyi kapatırken onay istenir. Kod editörü hafif düzenleme için tasarlanmıştır; derleme ve hata ayıklama CMake ile seçtiğiniz IDE veya terminal üzerinden yapılır.

## Oyun scripti yazma

Oyun davranışları projenin `Scripts/` klasöründeki C++ dosyalarında yaşar. **Bir script eklemek için tek yapmanız gereken bu klasöre bir `.cpp` koymaktır**: CMake'e dosya eklemek, motoru derlemek veya scripti bir kayıt listesine yazmak gerekmez. Editör script'leri projenin kendi modülüne (`.myengine/build/`) derler; motorun başlıkları uygulamayla gelir. Alt klasörler ve birbirini `#include` eden dosyalar desteklenir.

En kolay yol editörden geçer: nesneyi seçip Inspector'da **Bileşen ekle > Script > + Yeni script** deyin. Script nesnenin adıyla `Scripts/` altına yazılır, nesneye bağlanır ve kod editöründe açılır; kaydettikçe derlenir. **Kodu aç** bağlı script'in dosyasını açar. Proje panelindeki **Yeni ▸ Oyun scripti...** de aynı şablonu kullanır.

Bir script şöyle görünür (birimler piksel, saniye, derece):

```cpp
#include <Engine.h>

struct DusmanScript : Script {
    float hiz = 120.f;   // px/sn
    int   can = 3;

    // Inspector'da her nesne için ayrı ayarlanır (kodu değiştirmeden).
    void properties(ScriptProperties& p) override {
        p.add("hiz", hiz, 0.f, 600.f, "Yürüme hızı (px/sn)");
        p.add("can", can, 1, 20);
    }

    void onCreate() override {
        addToGroup("dusman");
        onCollision([this](Entity diger) {          // fizik teması ya da tetik
            if (inGroup(diger, "mermi")) { destroy(diger); if (--can <= 0) destroy(); }
        });
    }

    void onUpdate(float dt) override {
        Entity oyuncu = find("Player");
        if (oyuncu && isNear(oyuncu, 300.f)) moveToward(oyuncu, hiz * dt);
    }
};

// Motor scripti bu satır sayesinde tanır.
MYENGINE_REGISTER_SCRIPT(DusmanScript, "Dusman");
```

Sık kullanılanlar:

- **Yaşam döngüsü:** `onCreate` (kurulunca), `onReady` (aynı karede başlayan bütün script'ler kurulunca bir kez; başka nesnelerin hazır olduğu yer), `onUpdate(dt)` (her kare), `onFixedUpdate(dt)` (her sabit fizik adımından önce, saniyede 60 kez; kuvvet ve hız için, kare hızından bağımsız), `onLateUpdate(dt)` (bütün güncellemelerden ve animasyondan sonra, kameradan önce), `onEnable`/`onDisable` (nesne açılınca/kapanınca), `onDestroy`.
- **Ayarlar (`properties`)**: bildirilen değişkenler Inspector'daki Script kartında kaydırıcı, onay kutusu, renk ya da yazı olarak görünür. Değer nesneye özel kaydedilir ve `onCreate`'ten önce konur; oynarken kart canlı değeri gösterir, değişiklik hemen uygulanır.
- **Çarpışma**: `onCollision(fn)` / `onCollisionEnd(fn)` bu nesnenin fizik gövdesi bir şeye çarpınca ya da bir Tetik alanına girince çağrılır. İki **kinematik** gövde (ör. CharacterBody'li oyuncu ve kinematik düşman) birbirine çarpmaz ve temas olayı üretmez (Box2D kuralı); böyle bir temas için birinde tetik (sensör) çarpıştırıcı kullanın ya da `overlaps(diger)` ile sınayın.
- **Nesne üretme**: `spawn("prefabs/mermi.prefab.json", konum)` prefab'dan nesne kurar; fizik gövdesi hemen hazırdır (`setVelocityOf(mermi, {600, 0})`).
- **Patlama**: `spawnBurst(konum, 24, renk, stil)` tek seferlik parçacık patlaması kurar, bitince kendini siler. `BurstStyle` karışımı (`BlendMode::Add`: karanlıkta parlayan kıvılcım), ışıktan etkilenmemeyi, yerçekimini, katmanı, her yöne saçılmayı (`radial`) ve parçacık görselini belirler. Editörde tasarlanmış bir yayıcı da patlatılabilir: `spawnBurst("prefabs/kivilcim.prefab.json", konum)`.
- **Silme**: `destroy()` ve `destroy(diger)` nesneyi kare sonunda siler; çağrıdan sonraki satırlar güvenlidir.
- **Tween**: `tween().moveBy({0, 40}, 0.3f)`, `scaleTo`, `rotateTo`, `colorTo`, `fadeTo`, `shake` ve her canlandırılabilir özellik için `propertyTo`. Özellik adları AnimationPlayer'ın **İz ekle** listesindekilerle aynıdır:
  ```cpp
  tween(fener).propertyTo("light.energy", 0.f, 1.5f);                 // ışık söner
  tween(yazi).ease(Tween::Ease::OutQuad).propertyTo("ui.color", glm::vec4(1, 1, 1, 0), 0.4f);
  tween(kamera).propertyTo("camera.zoom", 1.6f, 0.8f);                // ayrıca camera.followOffset
  tween(muzik).delay(2.f).propertyTo("audio.volume", 0.f, 3.f);
  ```
  Diğer adlar: `ui.position`, `ui.size`, `ui.value`, `light.color`, `light.radius`, `sprite.color`, `text.color`, `line.width`, `shader:<uniform>`... Nesnede özellik yoksa tween uyarıyla biter.
- **Nesne başına tek script** (Godot gibi): ikinci bir davranış (ör. yükselme + öldürücü temas) bir çocuk nesneye konur. Script'i olan nesnede **Bileşen ekle > Script (çocuk nesneye)** çocuğu kurar ve seçer. Çocuk ebeveyniyle birlikte hareket eder, script'i `parent()` ile ebeveynine, ebeveyn de `findChild("ad")` ile çocuğuna ulaşır. İki script `scriptOf<T>` ya da olaylarla konuşur.
- **Başka nesnenin script'i**: `scriptOf<OyuncuScript>(diger)` ya da `scriptOf<KapiScript>("Kapi2")` o nesnenin script'ini verir; değişkenleri ve işlevleri doğrudan kullanılır (`if (auto* o = scriptOf<OyuncuScript>(diger)) o->hasarAl(1);`). Script henüz başlamadıysa (sahnenin ilk karesi) o anda başlatılır. Tür uymuyorsa ya da nesne yoksa `nullptr` döner. İşaretçiyi saklamak yerine her seferinde sorun: nesne silinince ve hot reload'da geçersiz olur. Gevşek bağlantı için olaylar (`emit`/`on<Olay>`) da kullanılabilir.
- **Fare**: `mouseWorldPosition()` imlecin oyun dünyasındaki yeri.
- **Ekran**: `isOnScreen(pay)` nesne kameranın gördüğü alanda mı (sprite boyutu dahil; ekrandan çıkan mermiyi silmek: `if (!isOnScreen(64.f)) destroy();`), `worldToScreen(nokta)` dünya noktasının ekrandaki yeri (0..1, sol alt köken; düşmanın üstünde can çubuğu).
- **Arka plan işi (çoklu iş parçacığı)**: `runInBackground(iş, bitti)` ağır bir hesabı (prosedürel harita, büyük kayıt dosyası) ana döngüyü dondurmadan ayrı bir iş parçacığında çalıştırır; `bitti` sonucu bir sonraki karede ana iş parçacığında alır (sahneye orada dokunulur; işin içinde sahneye ve script'in üyelerine dokunulmaz, girdiler değer olarak yakalanır). Script silinirse `bitti` çağrılmaz. Örnek: `runInBackground([w, h] { return labirentUret(w, h); }, [this](std::vector<int> harita) { kur(harita); });`. Motorun kendisi de çok çekirdek kullanır: fizik çözücüsü, ışık başına gölge haritaları ve aynı karede yol isteyen ajanların yol aramaları iş havuzunda paralel çalışır.
- Script'in kurduğu dinleyiciler (`onClick`, `onCollision`, `on<Olay>`) ve zamanlayıcılar (`after`, `every`) script silinince kendiliğinden kalkar.
- Hız ve itme (`setVelocity`, `velocity`, `applyImpulse`) piksel/sn'dir. 4.1'den önce oluşturulan projeler metre/sn ile çalışmaya devam eder; **Ayarlar > Fizik katmanları > Script hız birimi**'nden değiştirilebilir.

Son satırdaki ikinci değer scriptin **editörde görünen adıdır**. Sahne dosyaları da scriptleri bu adla saklar, bu yüzden bir scripti yayınladıktan sonra adını değiştirmek eski sahnelerdeki bağlantıyı koparır.

### Anında yeniden yükleme (hot reload)

Editörü kapatmanız gerekmez. Bir script dosyasını kaydettiğinizde, ister editörün kod editöründe ister VS Code gibi harici bir editörde, editör yalnız değişen dosyaları birkaç saniyede derler ve çalışan editöre yükler (Unreal'daki Live Coding gibi):

- Durum çubuğunda **SCRIPT DERLENİYOR** rozeti görünür; bitince yeni kod yüklenir. Yeni eklenen script Inspector'daki listeye kendiliğinden gelir.
- Oyun oynanırken kaydederseniz oyun yeni kodla baştan başlar.
- Derleme hatası olursa eski kod çalışmaya devam eder. Hatalar proje köküne göre yazılır (`Scripts/Dusman.cpp:12:5: error: ...`) ve Konsol'a düşer; **SCRIPT HATASI** rozetine tıklayınca Konsol açılır.
- Elle derlemek için **Dosya > Script'leri yeniden derle** ya da `Ctrl/⌘+R`.
- Derleme artımlıdır: yalnız kaynağı ya da include ettiği bir başlığı değişen dosyalar yeniden derlenir, dosyalar paralel derlenir.

Derleyici olarak macOS'ta Xcode Komut Satırı Araçları'nın `clang++`'ı, Windows'ta Visual Studio Build Tools'un `cl.exe`'si kullanılır; ikisi de kendiliğinden bulunur. Linux'ta script'ler şimdilik motora gömülüdür.

**Harici IDE (VS Code, CLion):** Editör her derlemede gerçek derleme komutlarını projenin `.myengine/compile_commands.json` dosyasına yazar. Proje kökünde `.clangd` yoksa bu veritabanını gösteren bir tane oluşturur; varsa ona dokunmaz. Böylece VS Code'un clangd eklentisinde ya da CLion'da tamamlama ve hata işaretleri editördeki derlemeyle aynı olur. Komut satırından derlemek için: `MyEngine --build-scripts <proje>`.

Bir nesneye script bağlamak için Inspector'da **Bileşen ekle > Script** deyip listeden adı seçin.

`Script` tabanı hareket, girdi eylemleri, gruplar, zamanlayıcılar, tween'ler, fizik sorguları, tetik alanları (`overlaps`), sahne geçişleri, kamera ve ses için kısayollar sunar; tamamı [Engine/Gameplay/Script.h](Engine/Gameplay/Script.h) başlığında belgelidir.

### Sahnenin kare sırası ve kendi sistemleriniz

Sahne her karede sistemlerini sırayla çalıştırır: durum etiketleri → kalıcı nesnelerin geri konması → arayüz → script başlatma → zincir kurulumu → yol takipçileri → fizik (her sabit adımdan önce `onFixedUpdate`) → zincir çizgileri → parallax → script güncelleme (ilk karede önce `onReady`) → yol bulma → animasyon ağacı → sprite animasyonu → parçacıklar → ses kaynakları → zamanlayıcılar → tween'ler → AnimationPlayer → animasyon ağacı karışımı → `onLateUpdate` → kamera → silme kuyruğu. Oyun bu sıraya kendi sistemini ekleyebilir; her sistemin süresi editörün **Profiler** panelinde (oynarken) görünür:

```cpp
void onCreate() override {
    // Fizikten hemen sonra, bütün düşmanlara rüzgâr uygula.
    world().systems().insertAfter("physics", "ruzgar", [](Scene& s, float dt) {
        s.forEachInGroup("dusman", [&](Entity e) { /* ... */ });
    });
}
```

## Sahne ağacı (ebeveyn ve çocuk nesneler)

Godot'taki düğüm ağacında olduğu gibi bir nesne başka bir nesnenin çocuğu olabilir. Çocuğun konumu, açısı ve ölçeği **ebeveynine göredir**: ebeveyn hareket ettiğinde, döndüğünde ya da büyüdüğünde çocuklar da onunla gider. Oyuncunun elindeki silah, bir aracın tekerlekleri ya da oyuncuyu izleyen kamera için kullanılır.

- **Editörde:** Hiyerarşi'de bir satırı başka bir satırın üstüne sürükleyince onun çocuğu olur. Satırın üst ya da alt kenarına bırakınca kardeş olarak sıralanır. Listenin boş alanına bırakınca köke taşınır. Nesne sahnede yerinde kalır. Sağ tık menüsünde **Alt nesne ekle** ve **Ebeveynden ayır** vardır. Inspector'daki Dönüşüm kartı değerlerin hangi ebeveyne göre olduğunu yazar.
- **Silme ve çoğaltma** bütün alt ağaçla birlikte yapılır. Sahne dosyasında çocuklar ebeveynin içinde `"Children"` dizisi olarak saklanır; eski sahneler olduğu gibi açılır.
- **Fizik:** Dinamik gövdeler fizikle hareket eder, ebeveynlerini izlemez (Godot'taki RigidBody2D gibi). Sabit ve kinematik gövdeler ebeveynleriyle birlikte taşınır; oyuncuya bağlı bir tetik alanı böyle yapılır. Tilemap'in ürettiği çarpıştırıcılar haritanın çocuklarıdır.
- **Script'ten:**

```cpp
Entity kilic = createChild("Kılıç");        // bu nesnenin çocuğu olarak oluştur
Entity kalkan = findChild("Kalkan");        // doğrudan çocuklar arasında ada göre
for (Entity cocuk : children()) { ... }
parent();                                   // ebeveyn (yoksa geçersiz Entity)
setParent(digerNesne);                      // başka bir nesneye bağla (dünyada yerinde kalır)
setParent(Entity{});                        // köke taşı

position();          // ebeveyne göre konum (Godot: position)
globalPosition();    // dünyadaki konum (Godot: global_position)
setGlobalPosition({ 100.f, 200.f });
```

`distanceTo`, `directionTo`, `moveToward`, `raycast` ve `overlapCircle` dünya konumlarıyla çalışır. Motor tarafında aynı işlemler `Engine/Scene/Hierarchy.h` içindedir (`Hierarchy::setParent`, `Hierarchy::world`...).

### Etkin, görünür ve duraklatma

Her nesne kapatılabilir ya da gizlenebilir. İkisi de alt ağaca geçer: kapalı ebeveynin çocukları da kapalıdır.
- **Kapalı:** çizilmez, script'i güncellenmez (henüz başlamadıysa açılınca başlar), fizik gövdesi devre dışıdır; animasyon, parçacık, yol bulma, tween ve zamanlayıcıları bekler. Inspector'da adın solundaki kutu, script'ten `setEnabled(false)`. Script'in `onDisable()` / `onEnable()` işlevleri çağrılır.
- **Gizli:** yalnız çizilmez, çalışmaya devam eder. Inspector'da ve hiyerarşi satırında göz düğmesi, script'ten `setVisible(false)`. Gizli nesne sahnede tıklanarak seçilmez (hiyerarşiden seçilir).
- **Duraklatma ve işleme modu** (Godot `process_mode`): `pauseGame()` fiziği durdurur ve nesneleri dondurur. Inspector'daki **İşleme** seçimi kimin çalışacağını belirler:
  - *Duraklatılabilir* (varsayılan): durur.
  - *Her zaman*: çalışır.
  - *Yalnız duraklatılınca*: yalnız duraklatmada çalışır; duraklatma menüsü için.
  - *Kapalı*: hiç işlemez ama görünür.
  - *Miras*: ebeveyninkini kullanır.

  Arayüz girdisi duraklatmada da çalışır. Böylece ayrı bir sahne açmadan duraklatma menüsü yapılır:

```cpp
if (action("pause").pressed()) { pauseGame(!isGamePaused()); setVisible(find("DuraklatMenu"), isGamePaused()); }
// DuraklatMenu nesnesinin İşleme modu: "Her zaman" (ya da "Yalnız duraklatılınca")
```

## Prefab'lar (iç içe sahneler)

Bir nesneyi (çocuklarıyla birlikte) prefab olarak kaydedip başka sahnelere **bağlı örnek** olarak koyabilirsiniz; Godot'taki iç içe sahnelerin karşılığıdır. Prefab'ı değiştirdiğinizde bütün örnekler bir sonraki yüklemede güncellenir.

- **Kaydetmek:** Nesneyi seçin, **Kaydet ▾ > Seçiliyi prefab olarak kaydet** (ya da sahnede sağ tık > Prefab olarak kaydet). Nesne `<ad>.prefab.json` olarak kaydedilir ve kendisi de o prefab'ın örneğine döner.
- **Sahneye koymak:** Proje panelinden prefab'ı sahneye sürükleyin ya da sağ tık > **Sahneye örnekle**.
- **Düzenlemek:** Proje panelinde prefab'a çift tıklayın ya da örneğin Inspector kartında **Prefab'ı aç**. Prefab tek köklü bir sahne olarak açılır; kaydedince bütün örnekler güncellenir.
- **Örnekte değişen ne?** Hiyerarşide örnek tek bir düğümdür; prefab'dan gelen iç nesneler gizlidir, sahnede onlara tıklamak örneğin kökünü seçer. Örneğin adı, dönüşümü ve grupları değişebilir; örneğe sonradan eklenen çocuklar da korunur.
- **Geçersiz kılma:** Örneğin kökündeki bileşenler Inspector'da yalnız o örnek için değiştirilebilir, eklenip kaldırılabilir. Örneğin her plakanın açtığı kapı farklı olabilir. Sahneye prefab'dan yalnız fark yazılır; bileşenin içinde de yalnız değişen alanlar yazılır. Prefab düzenlenince örnekte değiştirilmemiş alanlar yine güncellenir.
- Inspector'daki prefab kutusu bu örnekte değişen bileşenleri listeler. Çipe tıklamak o bileşeni, **Tümünü prefab'a döndür** hepsini prefab'daki haline döndürür. İç nesneler prefab açılarak düzenlenir.
- **Bağlantıyı koparmak:** Inspector'da **Bağlantıyı kopar**. Örnek sıradan nesnelere döner ve içi düzenlenebilir hâle gelir, ama prefab'daki değişiklikler artık gelmez. İç içe prefab'lar örnek olarak kalır.
- Prefab başka prefab'lar içerebilir. Kendini içeren bir prefab sonsuz döngüye girmez; kaynağı silinmiş bir örnek sahneyi bozmaz, yer tutucu olarak referansını korur.

Sahne dosyasında örnek yalnız bir referanstır:

```json
{ "Tag": { "name": "Plaka2" }, "Transform": { "position": [120, -120, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1] },
  "Prefab": { "source": "plaka.prefab.json",
              "overrides": { "Script": { "properties": { "kapi": "Kapi2" } } },
              "removed": [ "AudioSource" ] } }
```

`overrides` ve `removed` isteğe bağlıdır. Prefab'dan bir bileşen sonradan silinirse ve örnek o bileşenin yalnız bazı alanlarını değiştirmişse, sahne yine açılır; o fark uyarıyla atlanır.

## Karo haritaları ve otomatik karo

Sahnede **+ Ekle > Tilemap** bir karo haritası ekler. Karo seti görselini Inspector'daki **Karo seti** alanına sürükleyin ve sütun × satır sayısını girin. Nesnenin konumu haritanın sol üst köşesidir; satır 0 en üsttedir. **Çarpışma üret** açıkken oyun başlarken dolu hücrelerden az sayıda birleşik statik çarpıştırıcı üretilir. **Gölge düşürür** açıkken dolu karoların dış kenarları ışığı keser.

**Tile Paleti** (sol çubuktaki ızgara simgesi) seçili haritayı boyar:

- **Araçlar:**
  - **Fırça** sürükledikçe boyar.
  - **Çizgi** ve **Dikdörtgen** sürükleyip bırakınca uygulanır.
  - **Dolgu**, tıklanan hücreyle aynı karoyu taşıyan bitişik alanı doldurur.
- Sahnede imlecin altında etkilenecek hücreler gösterilir. **Shift** ya da **Silgi** siler, önizleme kırmızıya döner. Bir sürükleme tek geri alma adımıdır.
- Fırça ve çizgi için **Kalınlık** 1–4 hücredir. Harita boyutu içerik korunarak buradan değiştirilir.

### Otomatik karo (terrain)

Bir terrain, komşuluğa göre hangi karonun konacağını bilir. Zemin boyandığında kenar, köşe ve iç karolar kendiliğinden seçilir; silinen hücrenin komşuları da düzelir. Godot'daki terrain set'lerin karşılığıdır.

- **Kenar 16:** dört komşuya bakar ve 16 karo ister. Basit kenar setleri içindir.
- **Blob 47:** köşeleri de sayar ve 47 karo ister. Bir köşe ancak iki yanındaki kenar da doluysa sayılır.
- Bir maskeye birden çok karo verilirse çeşit olarak kullanılır. Çeşit hücrenin konumundan seçilir; yeniden boyamada değişmez.
- Eksik maske en yakın tanımlı karoya düşer: Blob'da önce köşesiz hali, sonra dolu karo.

**Tile Paleti > Terrain > + Terrain** yeni bir terrain oluşturur. Kenar 16 seti sıralıysa (maske *m* → seçili karo + *m*) tek tıkla dolar; değilse yuvalara tek tek karo atanır. Paletteki terrain düğmesi fırçayı o terrain'e çevirir; araçların hepsi terrain ile de çalışır.

Terrain'ler karo görselinin yanındaki dosyada durur ve o görseli kullanan bütün haritalarda geçerlidir (`art/tiles.png` → `art/tiles.tileset.json`):

```json
{ "format": 1, "terrains": [ { "name": "Kaya", "mode": "sides",
    "tiles": { "0": [1], "1": [2], "15": [17, 18, 19] },
    "extraFull": [33, 34] } ] }
```

Maske bitleri şöyledir: kuzey 1, doğu 2, güney 4, batı 8. Blob'da kuzey 1, kuzeydoğu 2, doğu 4, güneydoğu 8, güney 16, güneybatı 32, batı 64, kuzeybatı 128. `extraFull` isteğe bağlıdır ve elle konan dolu karoları listeler (ör. derinlikte koyu iç dolgu). Bu karolar komşulukta terrain sayılır ve dolu kaldıkça korunur, ama boyama onları seçmez. `outsideIsTerrain: false` harita kenarını boşluk sayar; kenara dayanan zemin de kenar karosu alır.

Script'ten boyamak da aynı işlevlerle yapılır. Çizim değişikliği kendiliğinden görür; çarpıştırıcılar `TilemapRenderer::rebuildColliders` ile yeniden üretilir:

```cpp
#include <Engine.h>

struct KazmaScript : Script {
    void onUpdate(float) override {
        if (!Input::isActionPressed("kaz")) return;
        Entity zemin = find("Zemin");
        auto& harita = zemin.getComponent<TilemapComponent>();
        const glm::vec2 kose = Hierarchy::world(reg(), zemin.getHandle()).position;
        const glm::ivec2 hucre = harita.cellAt(kose, globalPosition() + glm::vec2(0.f, -40.f));
        if (const Autotile::Terrain* kaya = Autotile::tilesetFor(harita.tilesetPath).find("Kaya")) {
            Autotile::erase(harita, hucre.x, hucre.y, *kaya);   // komşular kendiliğinden düzelir
            TilemapRenderer::rebuildColliders(world(), zemin.getHandle());
        }
    }
};
MYENGINE_REGISTER_SCRIPT(KazmaScript, "KazmaScript");
```

Diğer işlevler `Scene/Autotile.h`'tadır:
- `paint` / `erase`: tek hücre.
- `paintRect` / `eraseRect`: dikdörtgen.
- `lineCells`, `floodRegion`: araç bölgeleri.
- `paintCells` / `eraseCells`: hücre listesi.
- `refresh`: terrain değiştikten sonra bütün haritayı yeniden seçer.

### Karo ayarları

Paletten bir karo seçilince altında **Karo ayarları** açılır. Ayarlar terrain'lerle aynı `.tileset.json` dosyasına yazılır ve o karo setini kullanan bütün haritalarda geçerlidir:

- **Çarpışma:** *Dolu* (varsayılan), *Yok* (içinden geçilir: çimen, süs), *Tek yönlü platform* (yalnız üstten basılır, alttan zıplanıp geçilir), *Üst yarı*, *Alt yarı*, *Rampa* (sağa ya da sola yükselen üçgen). Dolu karolar yine birleşik az sayıda çarpıştırıcıya iner; tek yönlü ve yarım karolar satır boyunca birleşir. Yol bulma çarpışması olmayan ve tek yönlü karoları engel saymaz.
- **Gölge düşürür:** kapalı karolar haritanın gölgesine girmez.
- **Animasyon karesi:** karo ve karo setinde sağındaki karolar verilen hızda sırayla oynar (su, lav, meşale). Haritaya yalnız ilk karo konur; editörde de oynar.
- **Özellikler:** script'lerin okuduğu serbest ad = değer çiftleri (`tur = lav`, `hasar = 2`).

Palette ayarı olan karolar küçük işaretlerle görünür: sol altta çarpışma şekli, sağ altta animasyon, sağ üstte özellik noktası.

```cpp
// Oyuncunun ayağının altındaki karo (yukarıdaki KazmaScript gibi hücre bulunur):
Entity zemin = find("Zemin");
const auto& harita = zemin.getComponent<TilemapComponent>();
const glm::vec2 kose = Hierarchy::world(reg(), zemin.getHandle()).position;
const glm::ivec2 hucre = harita.cellAt(kose, globalPosition() + glm::vec2(0.f, -20.f));
if (Autotile::tileProperty(harita, hucre.x, hucre.y, "tur") == "lav") reloadScene();
can -= Autotile::tileNumber(harita, hucre.x, hucre.y, "hasar");
```

Tiled'dan aktarılan haritalarda karo setindeki karo animasyonları ve özellikleri bu ayarlara aktarılır; Tiled'da `shape` (`oneway`, `none`, `slopeRight`...) ve `shadow` özellikleri karo ayarı olarak okunur.

## Çizim sırası ve ışık katmanları

- Sprite, çokgen ve çizgilerin **Katman**ı (0–15) çizim sırasıdır; aynı katmanda sahne ağacı sırası geçerlidir.
- **Y sıralı katmanlar** (*Sahne → Görüntü*): işaretli katmanlarda aşağıdaki (y'si küçük) nesne önde çizilir; kuşbakışı oyunda karakter ağacın önünden ve arkasından geçer. Sprite'ın *Sıralama noktası* (ör. ayaklar için −boy/2) bu noktayı kaydırır.
- **Işığın katmanları**: Işık 2D'nin *Aydınlattığı katmanlar* alanı; yalnız işaretli katmanlar o ışıktan etkilenir (ör. fener uzak arka planı aydınlatmasın).
- **Tuval katmanı** (*Bileşen ekle → Görünüm → Tuval Katmanı*): nesnenin altındaki sprite, çokgen, çizgi ve metinler kameradan bağımsız, ekranın piksel uzayında (sol alt köken) ve nesnenin kendi konum/açı/ölçeğiyle çizilir: HUD'da canlı sprite'lar, ekrana yapışık ön plan, sinematik bantlar. Dünyanın ve ekran efektlerinin üstünde, arayüzün altındadır; *Sıra* birden çok katmanı dizer, *Kamerayla kay* içeriği dünyada tutar ama yine üstte çizer. Işıktan etkilenmez. Editörde içerik dünya kökenine yerleşmiş görünür.
- Ekranda aynı anda en çok **32 ışık** etkilidir; daha fazlası varsa görüş merkezine en yakın 32'si seçilir.

## Alt görüntü: mini harita, ayna, ekran

- **Alt Görüntü** (*Bileşen ekle → Görünüm → Alt Görüntü*, Godot SubViewport): sahneyi ana çizimden önce kendi dokusuna çizer. *Kamera* boşsa nesnenin konumundan *Yakınlık* ile bakar (oyuncunun çocuğu yapılırsa onu izler); bir kameranın adı seçilirse o kameranın gözünden. *Güncelleme*: her kare, bir kez (script'te `refresh()` ile yeniden) ya da kapalı. Arka plan sahnenin rengi, saydam ya da seçilen renk; istenirse ekran efektleri ve arayüz de çizilir.
- Dokuyu göstermek için bir sprite'ın, çokgenin, arayüz resminin ya da materyal dokusunun görseline `viewport:<nesnenin adı>` yazılır (ör. `viewport:Mini Harita`). Inspector kartı yolu ve canlı önizlemeyi gösterir; sahnede görüntünün baktığı bölge çerçeveyle çizilir.
- **Mini harita** (*Ekle → Efekt ve harita → Mini harita*): geniş bakan bir alt görüntü + sağ üst köşede çerçeveli ekranı.
- Kendi dokusunu gösteren bir çizim kendi görüntüsünde saydam görünür (geri besleme olmaz); bir görüntünün içinde görünen başka görüntü bir önceki karesiyle görünür. Parçacıklar ve tilemap `viewport:` dokusu kullanamaz.

## Yollar ve hareketli platformlar

- **Yol** (*Bileşen ekle → Davranış → Yol*, Godot Path2D): nesneye göre noktalardan geçen bir rota. *Kapalı* son noktayı ilkine bağlar (tur atan devriye), *Yumuşak* noktalardan geçen bir eğri çizer. Editörde sahnede çizilir ve noktaları sahnede düzenlenir (aşağıda). **Bezier tutamaçları** her noktanın giriş/çıkış yönünü verir: noktayı Alt+sürükleyince tutamaç çıkar, sağ tık *Yumuşat* komşulara göre tutamaç koyar, *Köşe yap* kaldırır. Seçili noktanın iki tutamacı sürüklenir; biri döndürülünce öteki aynı doğrultuda kalır, Alt basılıyken bağımsız döner. Inspector'daki *Tutamaçlar* düğmeleri hepsini yumuşatır ya da kaldırır. Yumuşak bir yola tutamaç eklemek şeklini değiştirmez.
- **Sahnede nokta düzenleme:** Yol, Çokgen 2D, Çokgen çarpıştırıcı, Kenar çarpıştırıcı, Çizgi 2D ve Işık engelleyici seçilince noktaları sahnede kare tutamaçlarla görünür. Noktayı sürükleyin (ızgaraya kenetleme açıksa ona oturur); eğriye ya da kenara çift tıklamak oraya nokta ekler (Bezier yolda eğri bozulmaz); sağ tık menüsü ya da Delete seçili noktayı siler.
- **Yol Takipçisi** (*Davranış → Yol Takipçisi*, Godot PathFollow2D): yol nesnesinin çocuğu olan nesne o yolda ilerler. *Yol* alanına bir yol nesnesinin adı yazılırsa ebeveyn gerekmez. *Hız* > 0 iken kendisi yürür; *Sonda*: başa dön, gidip gel ya da dur. *Yöne dön* nesneyi gidiş yönüne çevirir; *Kayma* yol boyunca ve yola dik kaydırır. Editörde takipçinin oyunda duracağı yer küçük bir baklavayla gösterilir.
- Hız 0 iken ilerlemeyi script ya da animasyon sürer (`path.progress` izi):

```cpp
auto& f = getComponent<PathFollow2DComponent>();
f.progress += 50.f * dt;                          // px; f.length yolun uzunluğu
if (f.finished) { f.progress = 0.f; f.finished = false; }   // Dur modunda baştan
```

- **Hareketli platform** (*Ekle → Fizik → Hareketli platform*): yol + yolda gidip gelen kinematik platform. Takipçiler fizikten önce yerleştiği için kinematik gövde hız kazanır ve üstündeki oyuncuyu ya da kutuyu taşır.

## Kamera

Oyun **Ana kamera** işaretli kameradan görünür. Kameranın yakınlaştırması, konumu ve açısı Inspector'dan ayarlanır.
- **Takip et:** bir nesnenin adı ya da grubu; kamera script'siz izler. **Takip kayması** ve **Yumuşaklık** (saniye, kare hızından bağımsız) ayarlanır.
- **Öne bakma:** hedefin gittiği yönde ilerisi gösterilir (px; x ve y ayrı). Hedef **Bakış hızı**'na varınca tam değere ulaşır; hız hedefin hareketinden ölçülür, hedef nasıl hareket ederse etsin çalışır.
- **Ölü bölge:** hedef kamera merkezinden bu yarı boyut içinde kaldıkça kamera kımıldamaz. Zıplamada ekran sallanmaz, dışına çıkınca kamera kenarından çekilir. Editörde kamera çerçevesinin içinde gösterilir.
- **Sınırlar:** kameranın gördüğü alan seviyenin dikdörtgeninin dışına taşmaz.
- Script'ten `shakeCamera(guc, sure)` kamerayı sarsar; `tween(kamera).propertyTo("camera.zoom", ...)` yakınlaşır.

### Ekran ölçekleme

*Ayarlar → Görüntü*'deki genişlik × yükseklik oyunun **taban çözünürlüğüdür**: arayüz bu boyuta göre tasarlanır, oyun penceresi bu boyutta açılır. Pencere farklı boyuttayken ne olacağını **Ekran ölçekleme** kartı belirler:

| Kip | Ne olur | Ne zaman |
|---|---|---|
| Kapalı | Kamera pencereyi doğrudan izler; pencere büyüyünce dünyanın daha çoğu görünür | Bu ayardan önceki projeler (varsayılan) |
| Tuval | Dünya ve arayüz pencereye ölçeklenir, pencerenin kendi çözünürlüğünde keskin çizilir | Çizim ya da yüksek çözünürlüklü görseller |
| Görüntü alanı | Oyun taban çözünürlükte çizilir, sonra en yakın komşuyla büyütülür | Pixel-art (ör. 320×180 taban) |

- **En-boy oranı:** *Koru* (artan yer siyah bant), *Genişlet* (uzun kenarda daha çok dünya görünür), *Ger* (pencereye gerilir).
- **Tam sayı ölçek:** yalnız 2×, 3×… büyütür; her oyun pikseli eşit boyda kalır.
- **Piksele oturt:** kamera ekran pikseline yuvarlanır; yavaş kayan sahne titremez.
- **Açılış penceresi:** küçük bir tabanı (320×180) büyük pencerede açmak için (0 = taban).

Kart, 1440×900'lük bir pencerede oyunun nereye oturacağını ve ne kadar dünya görüneceğini gösterir. Editörün Oynat görüntüsü ve Oyun önizlemesi de aynı kuralla çizilir; fare tıklamaları ve `mouseWorldPosition()` bantları hesaba katar.

## Fizik

Fizik Box2D v3 ile çalışır (1 metre = 32 piksel; editörde ve script'lerde her şey piksel cinsindendir). Bir nesneye **Fizik Gövdesi** (sabit, dinamik ya da kinematik) ve bir ya da daha çok çarpıştırıcı eklenir:

| Çarpıştırıcı | Kullanım |
|---|---|
| Kutu | Sandık, duvar, platform |
| Daire | Top, para, mermi |
| Kapsül | Karakterler: karo kenarlarına ve basamaklara takılmadan kayar |
| Çokgen | Herhangi bir kapalı şekil; içbükey çokgen kendiliğinden üçgenlere bölünür. Çokgen görseli olan nesnede "Çokgen görseli kopyala" ile tek tıkla |
| Kenar | Kalınlıksız çizgi: arazi, eğimli zemin, seviye sınırı; açık ya da kapalı. Çizgi görseli varsa "Çizgi görseli kopyala" |

**Tek yönlü platform:** kutu, çokgen ve kenar çarpıştırıcılarında *Tek yönlü platform* işaretlenirse platform yalnız üstten çarpışır: alttan zıplayan geçer, üstüne düşen durur. Platform döndürülmüşse "üst" onun yukarı yönüdür.

**Çarpışma katmanları:** her çarpıştırıcının bir katmanı ve çarpıştığı katmanlar vardır (Oyuncu, Düşman, Zemin, Mermi…). İki şekil ancak birbirinin listesindeyse çarpışır: mermi düşmana çarpar ama oyuncudan geçer.

**Fizik interpolasyonu:** Fizik saniyede 60 sabit adım atar. 120/144 Hz ekranda dinamik gövdeler çizimde son iki adımın arasında gösterilir; hareket akıcıdır, takılma görünmez. Oyun kodu her zaman gerçek fizik konumunu görür. Kamera takibi çizilen konumu izler. Ayarlar > Fizik'ten kapatılabilir.

**Eklemler:** *Eklem* bileşeni bu nesnenin gövdesini başka bir gövdeye (*Bağlı nesne*: adı ya da grubu) ya da boş bırakılırsa dünyaya bağlar:

| Tür | Ne yapar | Örnek |
|---|---|---|
| Menteşe | Bağlantı noktası etrafında döner; açı sınırı ve motor | Kapı, sarkaç, dönen engel |
| Yay | Dinlenme boyuna doğru çeker; sertlik (Hz) ve sönüm | Amortisör, lastik, zıplama tahtası |
| İp | En çok "boy" kadar uzaklaşabilir, gevşeyebilir | Avize, sallanan ip, zincir köprü |
| Ray | Yalnız bir eksen boyunca kayar; sınır ve motor | Asansör, piston, kayan kapı |
| Kaynak | İki gövde birlikte hareket eder | Birleşik parçalar |
| Tekerlek | Eksen boyunca yaylı süspansiyon ve dönme motoru | Araç tekerleği |

Sınırlar ve motor, bu nesnenin bağlı olduğu gövdeye göre hareketini anlatır: tekerlek araca göre döner, asansör dünyaya göre kayar. Eklemler F1 görünümünde pembe çizgiyle gösterilir.

**Zincir / ip köprü:** **Bileşen ekle > Fizik > Zincir / İp köprü** tek nesneden ip köprü, zincir ya da sarkan ip kurar.
- Nesnenin konumu başlangıç, **Bitiş** bitiş noktasıdır (nesneye göre).
- Oyun başlarken halkalar (dinamik gövdeler) nesnenin çocukları olarak kurulur ve menteşe eklemleriyle birbirine bağlanır.
- **Gevşeklik** sarkmayı verir: 0 gergin, 0,3 belirgin sarkık.
- Uçlar dünyaya sabitlenir ya da adı yazılan bir nesneye bağlanır; hareketli platformdaki ip onunla gider. Bitiş **Serbest** de olabilir (sallanan ip).
- Her halkaya **Halka görseli** (ör. tahta) gerilir ya da **Halka prefab'ı** kurulur. **Çizgi** halkalar boyunca ip çizer.
- Editörde halkalar sahneye yazılmaz; görüntü alanında planlanan halkalar ve uçlar gösterilir.

**Karakter gövdesi (Godot CharacterBody2D):** oyuncu ve düşmanlar gibi kodla yürütülen nesneler için. *Ekle > Karakter* hazır bir karakter (kapsül, kinematik gövde, Karakter Gövdesi) oluşturur. Script hızı ayarlar ve `moveAndSlide(dt)` çağırır; karakter duvarda durur, yokuş çıkar, yokuş inerken zeminden kopmaz, eğimde durunca kaymaz, tavana çarpınca zıplaması kesilir, tek yönlü platformlara alttan zıplayıp üstüne konar, hareketli platformla birlikte gider ve dinamik nesneleri iter. Yerçekimi havadayken kendiliğinden uygulanır (*Yerçekimi çarpanı* 0 ise kuşbakışı oyun).

```cpp
void onUpdate(float dt) override {
    setVelocityX(axis("sol", "sag") * 220.f);
    if (isOnFloor() && action("zipla").pressed()) setVelocityY(520.f);
    moveAndSlide(dt);
    if (isOnWall(+1)) { /* sağdaki duvara değiyor */ }
}
```

**Sorgular:** script'ten `raycast(yön, uzunluk)`, `overlapCircle(yarıçap)`, `isOnFloor()`, `isOnWall(yön)` ve `velocity()` / `setVelocity()` / `applyImpulse()` kullanılır.

## Yol bulma

Düşmanların ve NPC'lerin engellerin etrafından hedefe gitmesi için A* yol bulma (Godot AStarGrid2D / NavigationAgent2D karşılığı):

- **Izgara kendiliğinden kurulur:** statik fizik şekilleri (tetikler ve tek yönlü platformlar hariç) ve dolu tilemap hücreleri (karo ayarında çarpışması olanlar) engeldir. Ayarlar **Sahne → Yol bulma**'dadır: hücre boyu, ajan yarıçapı (yollar engellerden en az bu kadar uzak geçer) ve çapraz yürüyüş (köşe kesmeden). Bulunan yol, görüş hattı açık ara noktalar atlanarak düzleştirilir.
- **Yol Bulma Ajanı** bileşeni nesneyi hedefe kendisi yürütür. *Takip et* alanına bir nesnenin adı yazılırsa (ör. `Oyuncu`) onu kovalar; yol aralıklarla tazelenir. Nesnede Karakter Gövdesi varsa ajan onu `moveAndSlide` ile yürütür (platform karakterinde yalnız yatay; kuşbakışında her yöne).
- **Kaçınma** (ajanda): öteki ajanlara çarpmadan onları dolanarak yürür (örneklemeli RVO; karşılaşmada sağdan geçer). Kalabalık, sürü, kuşbakışı düşmanlar için; yerçekimli platform karakterinde kullanılmaz.
- **Yol Bulma Engeli** bileşeni (fizik gerekmez): nesnenin kapladığı dikdörtgen ya da daire ızgarada kapanır. Engel hareket edince yalnız eski ve yeni hücreleri yenilenir; yolu kesilen ajan kendiliğinden yeniden yol arar, açılan yol da kullanılır (itilen sandık, açılıp kapanan kapı). Seçili engelin alanı sahnede görünür.
- F1 görünümünde ajanların kalan yolları camgöbeği çizgiyle, ızgaranın kapalı hücreleri soluk kırmızıyla gösterilir.

```cpp
navigateTo(find("Sandik"));                      // ajanı bir nesneye ya da noktaya yönlendir
if (navigationFinished()) { /* vardı ya da ulaşılamıyor */ }
std::vector<glm::vec2> yol = findPath(hedef);    // yalnız yolu hesapla
refreshNavigation();                             // kapı açıldı: ızgarayı yeniden kur
```

Elle kurulan nokta ağları (yol ağı, duraklar, kilitli kapılar) için `Navigation::Graph`: `addPoint`, `connect`, `setDisabled`, `findPath`.

## Girdi: tuş atama ve dokunmatik

- **Oyun içi tuş atama**: tuş ayarı ekranında `Input::pressedBinding` oyuncunun bu karede bastığı tuşu, kol düğmesini ya da çubuk yönünü verir; `InputMap::rebind` eyleme atar. Aynı tuş başka eylemdeyse oradan kaldırılır (bir tuş iki işi yapmaz); klavye ve kol bağlamaları ayrı yuvalardır.

```cpp
bool bekliyor = false;   // "Zıpla" düğmesine basınca true (bir sonraki karede dinle)
void onUpdate(float) override {
    InputMap::Binding b;
    if (bekliyor && Input::pressedBinding(b)) {
        InputMap::rebind("jump", b);
        setUIText("Zipla Tusu", InputMap::describeAction("jump"));
        bekliyor = false;
    }
}
// "Varsayılanlar" düğmesi: InputMap::resetToDefaults();
```

- Oyuncunun değiştirdiği tuşlar **kendiliğinden saklanır**: kayıt klasöründeki `player.input.json` yalnız oyunun bağlamalarından farklı eylemleri tutar ve bir sonraki açılışta uygulanır; varsayılanlara dönülünce silinir. Projenin `input.json`'u değişmez.
- **Dokunmatik ekran**: `Input::touchCount()`, `Input::touch(i)` (kimlik, pencere noktası, hareket, değdi/kalktı) ve `Input::getGameTouch(i)` (oyun görünümünde 0..1). İlk parmak fare olarak da gelir, arayüz düğmeleri dokunmayla çalışır. Dizüstü dokunmatik yüzeyi (trackpad) parmak sayılmaz.
- **Ekran düğmeleri**: Düğme'nin *Girdi eylemi* alanı seçilirse fare ya da herhangi bir parmak üstündeyken o eylem basılı sayılır; birden çok parmak birden çok düğmeye aynı anda basar (sol/sağ + zıpla). Script'te `Input::setVirtualAction("jump", 1.f)`.

## Arayüz (UI): menüler, HUD, ayar ekranları

Godot'nun Control düğümlerine karşılık gelen arayüz nesneleri **Ekle → Arayüz** menüsündedir: hazır **Menü** (başlık ve üç düğme), Panel, Düğme, Etiket, Resim, İlerleme çubuğu, Kaydırıcı, Onay kutusu, Dikey kutu ve Yatay kutu. Bir panel ya da kutu seçiliyken eklenen arayüz nesnesi onun içine konur. **Yeni Sahne → Menü ekranı** da bu menüyle başlar.

- **Yerleşim:** her arayüz nesnesi ebeveyninin (en üstte ekranın) kutusuna **çapa + kayma** ile tutunur. Inspector'daki **Hazır konum** onu bir köşeye, kenara, ortaya ya da tam ekrana yerleştirir; pencere büyüse de orada kalır. Arayüz oyunun çözünürlüğünde (project.json → game.width × height) tasarlanır ve ekrana en-boy oranı korunarak ölçeklenir. Yazılar o ölçekteki piksel boyutunda çizildiği için keskin kalır.
- **Kapsayıcı:** içine konanları kendisi dizer: dikey kutu, yatay kutu, ızgara (sütun sayısı), ortala, kenar boşluğu. Aralık ve iç boşluk ayarlanır. Çocukların boyutu içeriklerinden (yazı, *En küçük boyut*) gelir; **Genişle** işaretli olan artan yeri paylaşır.
- **Görünüm:** panel ve düğme durumları (normal, üzerinde, basılı, devre dışı) için renk, çerçeve, yuvarlak köşe ya da 9 dilimli resim seçilir. Yazılar çeviri anahtarı olabilir.
- **Etkileşim:** fare (editörün Oynat görüntüsünde de), klavye ve gamepad. Ok tuşları ve Enter/A odaktaki kontrolü kullanır; **Açılınca odaklan** işaretli düğme menü açılınca odağı alır. Odak oyun tuşlarına kendiliğinden geçmez: HUD'daki bir düğme zıplama tuşuyla basılmaz. Üstteki panel (Fare: Yakala) altındakilere ve oyuna tıklama geçirmez.
- **Sahnede:** arayüz nesneleri tıklanıp seçilir ve sürüklenerek taşınır. Kapsayıcının içindekileri kapsayıcı yerleştirir.
- **Kaydırma kutusu** (*Ekle → Arayüz → Kaydırma kutusu*): kutudan uzun içerik (liste, ayar sayfası, günlük) kaydırılır; dışı kırpılır ve tıklanmaz. Fare tekerleği (Shift ile yatay), çubuğu sürükleme ve klavye/gamepad odağı kaydırır. Script'te `scrollUI("Liste", {0, 200})`, `uiScroll("Liste")`, `scrollUIToEnd("Günlük")`.
- **Metin kutusu** (*Ekle → Arayüz → Metin kutusu*): oyuncunun yazdığı tek satır (isim, sohbet, parola). Tıklayınca ya da odaktayken Enter ile yazılır; Enter gönderir, Esc bırakır (ikisi de odağı bırakır). Yazarken klavye oyunun eylemlerine gitmez; bittiğinde basılı kalan tuş da (Enter) eyleme sızmaz. Çince/Japonca/Korece giriş pencereleri (IME) çalışır; ⌘/Ctrl+V yapıştırır. *Parola* harfleri • gösterir, *En çok harf* sınır koyar. Seçim (Shift+ok) yoktur.
  ```cpp
  onTextSubmitted("Sohbet", [this](const std::string& yazi) { mesajGonder(yazi); setUIText("Sohbet", ""); });
  if (!isTypingText() && Input::isKeyHeld(SDLK_e)) etkiles();   // ham tuşlar için
  std::string ad = uiText("Ad");
  ```
- **Açılır liste** (*Ekle → Arayüz → Açılır liste*): satır başına bir seçenek; liste kutunun altında (sığmazsa üstünde) açılır, her şeyin üstünde çizilir. Fare ya da ok tuşları + Enter seçer, Esc ya da dışarı tıklamak kapatır. `onItemSelected("Zorluk", [](int sira, const std::string& yazi) { ... })`, `uiSelected("Zorluk")`, `setUISelected("Zorluk", 2)`.
- **Sekmeler** (*Ekle → Arayüz → Sekmeler*): nesnenin arayüz çocuklarının her biri bir sayfadır, sekme başlığı çocuğun adıdır; yalnız seçili sayfa görünür. Sekmeye tıklamak ya da odaktayken sol/sağ değiştirir. `onTabChanged("Ayarlar", [](int sayfa) { ... })`.
- **Tema** (*Bileşen ekle → Arayüz Teması*): bir `.theme.json` dosyası; eklendiği nesneye ve bütün alt arayüz nesnelerine uygulanır (yazı tipi, punto, yazı rengi, vurgu, panel, düğme durumları, kutu renkleri). Kontrolün kendisinde değiştirilmiş alanlar temayı ezer, varsayılanda kalanlar temadan gelir. *Yeni tema dosyası* düğmesi varsayılan görünümle bir dosya oluşturur; temel alanlar Inspector'dan düzenlenir ve dosyaya yazılır (oyun da değişikliği hemen görür). Ayarlar ekranının kök paneline tema vermek bütün menüyü tek yerden boyar.
- **İpucu:** her arayüz nesnesinin *İpucu* alanı; fare yarım saniye bekleyince imlecin yanında çıkar (çeviri anahtarı da olabilir).
- **Yazı:** etiket *Satır kaydır* ile kutu genişliğinde alt satırlara geçer, *Kutuya sığdır* ile sığmayan yazı küçülür (kutu yazıya göre büyümez). Metin bileşeninde *Satır genişliği* (px) aynı kaydırmayı dünya ve HUD yazısına verir.
- **Zengin metin** (etiket ve metin bileşeninde *Zengin metin* açılınca): `[color=#ffcc00]altın[/color]` (ya da `red`, `gold`… adları; `#rgb`, `#rrggbbaa`), `[b]kalın[/b]`, `[img]ui/coin.png[/img]` (satır yüksekliğinde simge; dokunun tamamı çizilir). Etiketler iç içe geçebilir; köşeli parantezin kendisi `[[`.
- **Harfler:** yazı tipinde bulunan her harf çizilir: Kiril, Yunan ve CJK gibi alfabeler (yazı tipi içeriyorsa) ilk göründüklerinde atlasa eklenir. Yazı tipinde olmayan harf `?` görünür; o dil için o harfleri içeren bir yazı tipi seçilir. Sağdan sola yazılan ve harf birleştirme gerektiren yazılar (Arapça, İbranice, Hintçe) desteklenmez.

```cpp
void onCreate() override {
    onClick("Başla",   [this] { loadScene("level1.json"); });
    onClick("Ayarlar", [this] { showUI("Ayar Paneli"); });
}
void onUpdate(float) override {
    setUIValue("Can", oyuncuCani);                  // ilerleme çubuğu
    if (buttonPressed("Duraklat")) pushScene("Pause.json");
    AudioEngine::setMasterVolume(uiValue("Ses") / 100.f);   // kaydırıcı
    if (!pointerOverUI() && Input::isMouseButtonPressed(SDL_BUTTON_LEFT)) atesEt();
}
```

`setUIText`, `hideUI`, `focusUI` de vardır. Olaylar `UIButtonPressed`, `UIValueChanged` ve `UIToggled` olarak da dinlenebilir (`on<UIToggled>(...)`).

## GPU parçacıkları

**Bileşen ekle → GPU Parçacıkları** (ya da **Ekle → GPU ateş / yağmur / patlama**) on binlerce parçacığı tek çizimle gösterir: yağmur, kar, büyü, ateş, patlama. Parçacıklar GPU'da kalıcı bir tampondadır. Her birinin konumu, rengi, boyutu ve açısı köşe shader'ında zamandan hesaplanır, yani kare başına CPU işi yoktur. CPU'daki **Parçacık Yayıcı** ise parçacık parçacık simülasyon yapar; yayıcı hareket ederken arkasında iz bırakan duman için o uygundur.

- **Akış:** adet, ömür, *patlama* (0 sürekli, 1 hepsi aynı anda), *tek tur*, *ön ısıtma* (sahne dolu başlar), hız çarpanı.
- **Çıkış:** nokta, daire ya da kutu; yön ± yayılım, hız aralığı, yerçekimi, sönüm.
- **Görünüm:** boyut (başlangıç → bitiş, çeşitlilik), *en-boy* ve *hıza hizala* (yağmur çizgisi, kıvılcım), dönüş, renk geçişi, doku (boşsa yumuşak daire), karışım.
- **Yerel uzay:** parçacıklar yayıcıyla birlikte hareket eder. *Yay* kapanınca yeni parçacık doğmaz, yaşayanlar ömrünü tamamlar.

```cpp
setEmitting(false);       // akışı kes (CPU ve GPU yayıcısı)
restartParticles();       // tek seferlik patlamayı yeniden oynat
```

## Animasyon (AnimationPlayer ve zaman çizelgesi)

### Sprite kareleri (adlı klipler)

Karakter animasyonu için en kısa yol **Bileşen ekle → Animasyon**'dur (Godot'taki AnimatedSprite2D). Sprite'ın görseli bir kare sayfasıdır. Inspector'da **Sütun × satır** girildikten sonra **+ Klip** ile adlı kare dizileri oluşturulur: "bekle", "kos", "zipla".

- **Kareler:** kartın altındaki ızgaradan seçilir. Tık kareyi ekler ya da çıkarır; **Shift**+tık son kareden tıklanana kadar aralık ekler. Kareler sol üstten başlayarak soldan sağa, satır satır numaralanır; seçilenlerin üstünde oynatma sırası yazar.
- Her klibin kendi hızı ve döngüsü vardır. **Önizleme** klibi Inspector'da oynatır.
- **Başlangıç klibi** sahne açılınca oynar; editörde sahnede onun ilk karesi görünür.
- Klip yoksa bileşen eskisi gibi 0'dan **Kare sayısı**'na kadar oynar.
- **Dilimleyici** (kartın *Dilimleyici...* düğmesi ya da Proje panelinde görsele sağ tık → *Sprite sayfası olarak dilimle...*): sayfayı büyük bir pencerede ızgaraya böler. Izgara *sütun × satır* ya da *kare boyu* ile girilir; **kenar boşluğu** ve **kareler arası aralık** (hazır sprite paketlerinde çoğu zaman 1-2 piksel) desteklenir. *Otomatik bul* kareler arasındaki saydam şeritlerden ızgarayı tahmin eder. Karelere tıklayıp *Seçili kareleri klip yap*, ya da *Her satırı klip yap* (boş kareler atlanır). *Uygula* seçili nesneye yazar; Proje panelinden açıldıysa görselden yeni bir nesne kurar.

```cpp
playFrames("kos");                       // aynı klip oynuyorsa baştan almaz; playFrames("kos", true) alır
playFrames(gorsel, "zipla");             // başka nesnenin (ör. çocuk) klibi
if (currentFrames() == "vurus" && framesFinished()) playFrames("bekle");   // döngüsüz klip bitti
```

### Zaman çizelgesi

Bir nesneye **Bileşen ekle → Animasyon Oynatıcı** eklenince **Animasyon** paneli (Görünüm menüsünde de) zaman çizelgesini açar. Bir nesnede birden çok animasyon olabilir ("yuru", "zipla", "kapi_acil"); her birinin süresi ve döngüsü (yok, döngü, ileri-geri) vardır.

- **İz:** bir özelliği zamanla değiştirir. Hedef nesnenin kendisi ya da altındaki bir çocuktur (ör. `Kol/El`). Konum, açı, ölçek, sprite rengi/karesi/çevirme, metin, ışık, çokgen/çizgi, arayüz (konum, boyut, görünürlük, renk, değer), shader parametreleri, ses düzeyi ve kamera yakınlığı canlandırılabilir.
- **Anahtar:** çift tık o zamana anahtar ekler (değer, nesnenin o anki değeridir). Anahtar sürüklenerek taşınır; sağ tıkla bir sonrakine geçiş eğrisi seçilir (doğrusal, yavaş başla/bitir, yumuşak, atlama, aşıp dön, sekme). Satırdaki **+** çizginin olduğu yere anahtar koyar.
- **Önizleme:** cetvelde sürükleyerek ya da ▶ ile animasyon sahnede oynatılır. Durgunken Inspector'da yapılan değişiklik korunur; + ile anahtara yazılır. Önizleme bitince değerler eski hallerine döner; kaydetme ve geri alma önizlemeyi görmez.
- **Olay izi:** zamanı gelince script'e haber verir (adım sesi, vuruş anı). `ses:dosya.wav` adlı olay sesi kendiliğinden çalar.
- Animasyon, script'lerden sonra uygulanır: aynı özelliği ikisi de değiştirirse animasyon kazanır.

```cpp
playAnimation("zipla");                                  // isAnimationPlaying(), stopAnimation()
onAnimationEvent("vurus", [this] { hasarVer(); });
onAnimationFinished([this](const std::string& ad) { if (ad == "zipla") playAnimation("yuru"); });
```

### Durum makinesi (Animasyon Ağacı)

Karakterin hangi animasyonu oynatacağına script yerine kurallar karar verir (Godot'daki AnimationTree). **Bileşen ekle → Görünüm → Animasyon Ağacı** nesnenin animasyonlarından birer durum kurar; **Durum Makinesi** paneli (Inspector'daki düğme ya da Görünüm menüsü) grafiği açar.

- **Durum:** bir animasyon oynatır. Önce Animasyon Oynatıcı'da o adda animasyon aranır, yoksa Sprite Animasyonu'nda o adda klip; yani sprite sayfalı karakterler de kullanır. *Hız* animasyonun hızıdır. Yeşil şeritli durum başlangıçtır.
- **Geçiş:** kutunun sağındaki noktadan başka kutuya sürüklenir. Koşulların hepsi sağlanınca geçer (`hiz > 10`, `yerde değil`); *Bitince geç* kaynak animasyonun bitmesini bekler; *Geçiş süresi* boyunca Animasyon Oynatıcı animasyonları karışarak geçer (sprite klipleri hemen geçer). **Herhangi durum** kutusundan çıkan geçiş her durumdan geçerlidir (ör. düşünce *Zıpla*). Geçişler listedeki sırayla denenir.
- **Parametreler:** *Sayı*, *Bayrak* ve *Tetik*. Tetik bir geçiş kullanınca (ya da kullanılmazsa o karenin sonunda) kendiliğinden kapanır: saldırı gibi tek seferlik istekler içindir.
- **1D karışım:** durum bir sayı parametresine göre noktalar arasında karışır (hız 0 → *yürü*, 300 → *koş*). Animasyon Oynatıcı animasyonları iki komşu nokta arasında ağırlıkla karışır; sprite kliplerinde en yakın nokta oynar.
- Grafikte çift tık yeni durum ekler, boş alanı sürüklemek görünümü kaydırır, tekerlek yakınlaştırır, Delete seçileni siler. Oynarken çalışan durum vurgulanır ve parametreler panelden değiştirilip denenebilir.

```cpp
void onUpdate(float) override {
    setAnimParam("hiz", std::abs(velocity().x));
    setAnimFlag("yerde", isOnFloor());
    if (Input::isActionPressed("saldir")) fireAnimTrigger("saldir");
}
// animState() → "Kos";  travelAnimState("Olum");  onAnimationState([](auto& onceki, auto& yeni) { ... });
```

## Ses

Desteklenen biçimler: **WAV, MP3, FLAC ve OGG Vorbis**. Ses dosyasını sahneye sürüklemek bir *Ses Kaynağı* nesnesi kurar; Inspector'da dosyanın süresi görünür, ▶ ile oyunu başlatmadan dinlenir (açılamayan dosya kırmızı uyarı verir).

- **Ses Kaynağı** bileşeni: *Başta çal* açıksa sahne başlayınca çalar; *Döngü* ortam sesleri içindir. Ses düzeyi her kare uygulanır (animasyonun *Ses düzeyi* izi de çalışır). Nesne silinince sesi de durur.
- **Müzik** sahne ayarlarındadır (*Sahne ayarları → Müzik*); sahne değişince yenisi başlar.
- **Veri yolları** (*Ayarlar → Ses*): her ses bir yoldan geçer — müzik *Müzik*, `playSound` *Efekt*, düğme tıklamaları *Arayüz*, Ses Kaynağı Inspector'da seçilen yol (ör. *Ortam*). Hepsi *Ana* yola akar. Her yolun ses düzeyi, sessiz (M) ve solo (S) düğmesi ve iki efekti var: **alçak geçiren süzgeç** (tizler kesilir: su altı, duvar arkası) ve **yankı** (gecikme + geri besleme: mağara, koridor). Ayarlar `project.json`'un `"audio"` bölümüne yazılır; dışa aktarılan oyun da kullanır. Gerçek oda yankısı (reverb) yoktur: kullanılan miniaudio sürümünde böyle bir düğüm bulunmuyor.
- **Konumsal ses**: Ses Kaynağı'nda *Konumsal* açılınca ses kameraya uzaklığına göre kısılır (*İç yarıçap* içinde tam, *Duyulma uzaklığı*nda sessiz; arada doğrusal) ve ekrandaki yerine göre sağa/sola kayar. Seçili kaynağın iki çemberi sahnede görünür.

```cpp
playSound("ses/ziplama.wav");            // tek seferlik
playSound("ses/adim.ogg", 0.4f);         // ses düzeyiyle (0..1)
playSoundAt("ses/patlama.wav", globalPosition());   // uzaklığa göre kısılır, sağa/sola kayar
playAudio();  stopAudio();  isAudioPlaying();   // bu nesnenin Ses Kaynağı
AudioEngine::playMusic("muzik/tema.ogg", true, 0.6f);

// Oyuncunun ayar menüsü ve oyun içi efektler
AudioEngine::setBusVolume(AudioBus::Music, Settings::getFloat("muzik", 0.8f));
AudioEngine::setBusMuted(AudioBus::SFX, true);
AudioEngine::setBusLowPass(AudioBus::SFX, 700.f);       // su altına girince; 0 kapatır
AudioEngine::setBusEcho(AudioBus::Ambient, 0.3f, 0.4f); // mağarada: gecikme (sn), geri besleme
AudioEngine::playSound("ses/tik.wav", 1.f, AudioBus::UI);
```

Oyun içinde yapılan yol değişiklikleri editörde Durdur'a basınca projedeki ayarlara döner.

## Çeviri (çok dilli oyun)

Metinler proje kökündeki `translations.csv` dosyasından (ya da `translations/` klasöründeki `.csv` dosyalarından) gelir. İlk satır dil kodlarıdır, ilk sütun anahtar. Excel, Numbers ya da Google E-Tablolar'dan CSV olarak kaydedilebilir:

```csv
anahtar,tr,en,de
MENU_START,Başlamak için ENTER'a bas,Press ENTER to start,Drücke ENTER
GOLD,"{0} altın","{0} gold","{0} Gold"
```

- Metin bileşenine anahtar yazılırsa (`MENU_START`) ekranda seçili dildeki karşılığı görünür. Inspector'da *Çeviri* satırı da bunu gösterir. Anahtar olmayan yazı olduğu gibi kalır.
- Dil **Oynat ▾ → Oyun dili** menüsünden seçilir: *Otomatik* oyuncunun sistem dilini kullanır. Dışa aktarılan oyun bu dille açılır; ayar dışa aktarma penceresinde de değişebilir.
- Bir dilde çevirisi olmayan anahtar önce ana dile (`pt_BR` → `pt`), sonra tablonun ilk diline düşer. `#` ile başlayan anahtarlar yorumdur.
- CSV kaydedilince editör tabloları kendiliğinden yeniden yükler.
- Editörde düzenlemek için Proje panelinde CSV'ye çift tıklayın. **Çeviri Tablosu** penceresinde:
  - Her dil bir sütundur; boş hücreler kırmızımsı görünür ve altta dil başına eksik sayısı yazar.
  - **+ Anahtar** ve **+ Dil** ile ekleyin, satırı × ile silin.
  - Metin olarak açmak için sağ tık > **Metin olarak aç**.

```cpp
yazi.getComponent<TextComponent>().text = tr("GOLD", { std::to_string(altin) });
setLanguage("en");                        // ayarlar menüsü: metinler hemen değişir
Settings::setString("dil", language());   // seçim kendiliğinden saklanır
setLanguage(Settings::getString("dil", "auto"));   // açılışta
```

## Görüntü: malzeme ve ekran efektleri

### Sprite malzemesi

Inspector'da Sprite kartının altında:

- **Karışım:** *Normal* (saydamlık), *Toplama* (ışık, ateş, parıltı — üst üste bindikçe parlar), *Çıkarma* (karartma), *Çarpma* (gölge, renklendirme). Parçacık yayıcıda da vardır; ateş şablonu toplamalı gelir.
- **Filtre:** *Doku* (dokunun kendi ayarı), *Keskin* (pixel-art), *Yumuşak* (büyütünce de pürüzsüz). Tilemap'te *Keskin*, karo kenarına komşu karonun renginin sızmasını da önler.
- **Dokunun kendi ayarı (içe aktarma):** Proje panelinde resme sağ tık > **İçe aktarma**: *Varsayılan*, *Piksel sanatı (keskin)* ya da *Yumuşak*. Seçim resmin yanındaki `resim.png.meta` dosyasına yazılır ve oyunla gider. Bu dosya kalıcı bir kimlik (UUID) de taşır. Doku hemen yeniden yüklenir; *Doku* filtreli bütün sprite'lar onu kullanır. Resim başka bir programda kaydedilince editör onu bir saniye içinde yeniler.
- **Tekrar ve Döşeme:** *Tekrarla* ya da *Aynala* seçilince doku sprite üzerinde Döşeme kadar tekrarlanır (zemin, duvar, kayan arka plan).

Script'ten: `get<SpriteComponent>().blend = BlendMode::Add;`

### Ekran efektleri (Sahne ayarları → Görüntü)

Hiçbir nesne seçili değilken Inspector sahne ayarlarını gösterir. **Görüntü** bölümü Godot'taki WorldEnvironment'ın 2D karşılığıdır:

| Ayar | Etki |
|---|---|
| Arka plan | Oyunun ve Oyun panelinin temizlendiği renk |
| Parlama | Eşiği aşan parlak yerler çevresine taşar (bloom); şiddet, eşik, yayılma |
| Renk ayarı | Parlaklık, kontrast, doygunluk, renk tonu |
| Vinyet | Ekran kenarlarını karartır ya da renklendirir |

Bir efekt açıkken sahne HDR (16 bit kayan nokta) bir ara hedefe çizilir. Bu yüzden üst üste binen toplamalı çizimler 1'in üstüne çıkar ve en çok onlar parlar. Parlama, yarım çözünürlükten başlayan 6 kademeli bir dual-Kawase zinciridir; HUD metinleri efektlerden sonra çizilir. Efektler GL, Metal ve Vulkan'da aynı shader'la çalışır; `tools/rhi_parity.sh` üç backend'in çıktısını karşılaştırır. Ayarlar scriptten de değiştirilebilir: `scene->settings().environment.glowIntensity = 2.f;`

### 2D ışıklar ve gölgeler

- **Işık 2D** bileşeni (Ekle → Işık): renk, enerji, yarıçap, zayıflama, yükseklik (normal map açısı), gölge ve gölge yumuşaklığı. Seçili ışığın erişim çemberi sahnede görünür.
- **Ortam ışığı** (Sahne ayarları → Görüntü): ışıksız yerlerin rengi (Godot CanvasModulate). Beyaz bırakılırsa ve sahnede ışık yoksa aydınlatma tamamen kapalıdır; ek maliyet yoktur.
- **Işık Engelleyici** bileşeni: yerel uzayda bir çokgen (Inspector'da noktalar, "Görsele sığdır"). *Önü aydınlık* açıkken (varsayılan) ışığa bakan yüz aydınlık kalır, gölge nesnenin arkasından başlar. Tilemap'te **Gölge düşürür** dolu karoların dış kenarlarını engelleyici yapar.
- **Normal map** (Sprite): ışıklar yüzeydeki kabartmaları gösterir; sprite dönse ya da aynalansa da doğru yönde.
- **Işıktan etkilenmez** (Sprite, Parçacık): arayüz, ateş ve parlayan nesneler karanlıkta da kendi rengindedir; ateş şablonu böyle gelir.

Aydınlatma ileri (forward) yöntemle batch shader'ında yapılır: her piksel karedeki görünür ışıkları dolaşır (en çok 32; görüş merkezine en yakın olanlar). Gölgeler her ışık için 1024 açılık kutupsal bir gölge haritasından okunur ve 5 örnekle yumuşatılır. Harita CPU'da, ışık başına paralel kurulur ve üç backend'de aynıdır.

### Çokgen, çizgi, 9 dilim ve parallax

- **Çokgen** (Ekle → Çokgen): noktalarla çizilen dolu şekil; içbükey olabilir. Doku verilirse doku kaydırma, ölçek ve açıyla döşenir (arazi, platform).
- **Çizgi** (Ekle → Çizgi): kalınlık, renk geçişi, birleşim (sivri/kesik/yuvarlak), uçlar (yok/kare/yuvarlak), kapalı çizgi, doku germe/döşeme (yol, ip, lazer, kenarlık).
- **9 dilim** (Sprite → 9 dilim): köşeler boyutunu korur, kenarlar ve orta uzar (panel, çerçeve, buton). Kenar payları doku pikseliyle verilir.
- **Parallax** (Bileşen ekle → Parallax): kaydırma oranı (0 ekranda sabit, 1 dünyayla birlikte), tekrar aralığı (sonsuz döşeme, alt ağaç dahil) ve kendiliğinden kayma.
  - **Kayma kökü:** *Kendi konumu* (editörün eklediği yeni katmanlarda varsayılan) kamera nesnenin üstündeyken nesneyi editörde konduğu yerde gösterir. *Dünya kökeni* (eski sahneler) kamera (0,0)'dayken öyle gösterir.
  - Düzenleme görünümünde kayma uygulanmaz, nesneler yazıldıkları yerde durur. Görünüm ▾ > **Parallax önizlemesi** açılınca oyun kamerası görünümün ortasındaymış gibi kayar. Oyun panelinde ve oynarken her zaman uygulanır.

Çokgen ve çizgiler sprite'larla aynı çizim sırasında, genel üçgen (mesh) yoluyla çizilir. Işıklar, karışım modları ve örnekleme bu şekillerde de çalışır.

### Özel shader'lar (.shader)

Godot'nun `canvas_item` shader'larına benzeyen `.shader` dosyaları sprite, çokgen, çizgi ve tilemap'lerin piksel rengini değiştirir. Proje panelindeki **+** düğmesi → **Shader dosyası** şablonla yeni bir dosya açar; Shader Materyali kartındaki **Yeni shader** düğmesi de aynısını yapar. Nesneye **Bileşen ekle → Shader Materyali** eklenip dosya seçildiğinde, shader'daki `uniform`'lar Inspector'da düzenlenebilir alanlar olarak görünür: kaydırıcı, renk seçici, onay kutusu ve doku alanı.

**Hazır efektler:** Shader Materyali kartındaki **Hazır efekt...** düğmesi bir galeri açar. Galeride gri ton/sepya, vuruş parlaması, hologram, kontur, dalgalanma, rüzgârda sallanma, çözülme, su, lav, kara su, buzlu cam, ısı titremesi ve şok dalgası var.
- Seçilen efekt projenin `shaders/` klasörüne kopyalanır ve materyale bağlanır; sonra istediğiniz gibi düzenleyebilirsiniz. Aynı adlı dosyayı değiştirmişseniz ona dokunulmaz, yeni bir ad (`dalga_2.shader`) kullanılır.
- Gürültü isteyen efektler için döşenebilir bir `shaders/gurultu.png` da üretilir.
- `uniform` satırının sonuna yazılan `//` açıklaması Inspector'da o alanın ipucu olur. **Tümünü varsayılana döndür** bütün değerleri sıfırlar.

```glsl
shader_type canvas_item;
render_mode unshaded, blend_add;          // isteğe bağlı

uniform float hiz : hint_range(0.0, 10.0) = 2.0;
uniform vec4  renk : source_color = vec4(1.0, 0.5, 0.2, 1.0);
uniform sampler2D gurultu : filter_linear, repeat_enable;

void fragment() {
    vec2 uv = UV + vec2(sin(UV.y * 20.0 + TIME * hiz) * 0.01, 0.0);
    COLOR = texture(TEXTURE, uv) * VERTEX_COLOR * renk;
}
```

| Yerleşik | Anlamı |
|---|---|
| `UV`, `COLOR`, `VERTEX_COLOR` | Doku koordinatı; giriş rengi (doku × sprite rengi) ve çıkış; sprite rengi |
| `TEXTURE`, `TEXTURE_PIXEL_SIZE` | Çizimin dokusu (`texture`, `textureLod`, `textureSize`) ve 1 / doku boyutu |
| `TIME`, `WORLD_POSITION` | Saniye (3600'de başa sarar); pikselin dünya konumu |
| `SCREEN_UV`, `SCREEN_PIXEL_SIZE` | Pikselin ekrandaki yeri ve 1 / hedef boyutu |
| `PI`, `TAU`, `E` | Sabitler |

**Köşe aşaması (`vertex()`, isteğe bağlı):** çizimin köşelerini taşır. Sallanan çimen, dalgalanan bayrak ve esneyen nesneler bununla yazılır. `VERTEX` quad'da sprite'ın merkeze göre yerel konumudur (ölçekli, dönüşsüz, Y yukarı; üst kenar `VERTEX.y > 0`). Çokgen ve çizgide ise dünya konumudur. `UV` ve `COLOR` köşede değiştirilirse fragment'a geçer (`VERTEX_COLOR`). `WORLD_POSITION` köşenin dünya konumunu, `TIME` ve uniform'lar ise fragment'takiyle aynı değerleri verir.

```glsl
void vertex() {
    float ust = step(0.0, VERTEX.y);                 // yalnız üst kenar
    VERTEX.x += sin(TIME * 2.0 + WORLD_POSITION.x * 0.02) * 10.0 * ust;
}
```

- **İpuçları:** `source_color`, `hint_range(min, max[, adım])`, `filter_nearest` / `filter_linear`, `repeat_enable` / `repeat_disable`, `hint_default_white` / `black` / `transparent`, `hint_normal`. Bir nesnede en çok 16 değer ve 4 doku kullanılabilir.
- **Ekran okuma:** `uniform sampler2D ekran : hint_screen_texture;` o ana kadar çizilmiş sahnenin kopyasını verir; `texture(ekran, SCREEN_UV)` ile okunur. Buzlu cam, ısı titremesi ve şok dalgası gibi efektler bununla yazılır. Kopya karede ilk kullanımda bir kez alınır.
- **render_mode:** `unshaded` (2D ışıklar uygulanmaz), `blend_mix` / `blend_add` / `blend_sub` / `blend_mul` / `blend_premul_alpha`.
- **Sıcak yükleme:** dosya kaydedilince shader yeniden derlenir ve sahnede hemen görünür. Hatada eski sürüm çizilmeye devam eder; hata kullanıcının dosyasındaki satır numarasıyla ("satır 12: …") Inspector'da ve durum çubuğunda gösterilir.
- **Script'ten:** `entity.getComponent<ShaderMaterialComponent>().setParam("miktar", t);` (`setTexture`, `resetParam`, `setShader` de vardır).

Son Fener şablonunun `shaders/` klasöründe 13 örnek var: dalga, su, çözülme, kontur, vuruş parlaması, gri ton/sepya, hologram, buzlu cam, ısı titremesi, şok dalgası, köşe aşamasıyla sallanma (`salinim.shader`), köşe aşamasında dalgalanan ışıksız lav (`lav.shader`) ve kara su (`kara_su.shader`). İlk on tanesi `ornekler/shader_vitrini.json` sahnesinde yan yana görülebilir; çözülme, vuruş parlaması, ısı titremesi, lav ve kara su oyunun kendisinde kullanılır.

Shader, motorun batch fragment shader'ına eklenen GLSL 450 koduna çevrilir. glslang onu SPIR-V'ye (Vulkan), SPIRV-Cross da GLSL 330'a (OpenGL) ve MSL'ye (Metal) dönüştürür. Böylece üç backend aynı derlenmiş kodu çalıştırır; `tools/rhi_parity.sh` bunu "shader" sahnesiyle karşılaştırır. Aynı shader'ı ve aynı değerleri kullanan nesneler tek draw call'da birleşir. Komut satırında derlemeyi denemek ve üretilen kodu görmek için: `./build/mac-release/MyEngineShaderc shaders/su.shader --msl` (`--glsl450`, `--glsl330`; sona `--vertex` eklenirse köşe aşaması).

## Sahneler ve sahne geçişleri

Motor hiçbir oyunu tanımaz: bir oyun **sahne dosyaları** (`.json`) ile bunlardaki **script'lerden** oluşur. Oyun, projenin **başlangıç sahnesiyle** açılır; bu sahne proje kökündeki `project.json` dosyasında durur:

```json
{ "startScene": "Menu.json" }
```

Sahneler arasında geçişi script'ler yapar. Yollar proje köküne göredir ve geçiş kare sonunda uygulanır:

```cpp
loadScene("level2.json");        // her şeyi kapat, bu sahneyi aç
loadScene("GameOver.json", 0.8f); // 0.8 sn içinde kararıp açılarak
pushScene("Pause.json");         // üstüne aç: alttaki sahne donar
popScene();                      // üstteki kapanır, alttaki kaldığı yerden sürer
reloadScene();                   // bölümü baştan başlat
quitGame();                      // oyundan çık (editörde yalnız oynatma durur)
```

Üste açılan sahne normalde alttakini örter. Yarı saydam bir duraklatma menüsü ya da envanter için o sahnenin ayarlarında (**Görüntü > Üst katman**) işaret konur. Böylece alttaki sahne donuk olarak görünmeye devam eder. Üst katman sahnenin arka planı ve ekran efektleri çizilmez, ekranı alttaki sahne temizler. Yarı saydam bir arayüz paneli karartma olarak kullanılır. Son Fener'in duraklatma ekranı (`Pause.json`) böyledir.

**Yükleme ekranı:** `loadSceneAsync("Bolum2.json")` sahnenin ve içindeki prefab'ların görsellerini arka planda yükler. Bu sırada oyun akmaya devam eder; hepsi hazır olunca sahne açılır. `loadingProgress()` 0..1 arası ilerlemeyi verir, yükleme yoksa -1 döner. Bir yükleme sahnesi açıp onun script'inde `loadSceneAsync` çağırmak ve ilerleme çubuğunu güncellemek yeterlidir.

Dışa aktarılan oyunda bütün sahne yığını değişince (loadScene) yeni sahnelerin kullanmadığı dokular bellekten bırakılır; geri dönülünce yeniden yüklenir. Bileşenlerde duran dokular korunur. Bir dokunun tanıtıcısını yalnız script değişkeninde sahneler arası taşımak yerine yolunu saklayıp `AssetManager::loadTexture` ile yeniden alın.

Sahne değişince sahnedeki her şey silinir; skor, can gibi değerler **GameData** ile taşınır:

```cpp
GameData::addInt("coins", 1);              // bölümde
int coins = GameData::getInt("coins");     // sonuç ekranında
GameData::setBool("won", true);
```

**Oyun kaydı:** `GameData` deposu diske yazılıp geri okunabilir. Birden çok kayıt yuvası olabilir; yazma tek adımda yapılır, kapanma yarım kayıt bırakmaz.

```cpp
saveGame();                    // "kayit" yuvasına (GameData::save)
saveGame("yuva2");
if (hasSave()) loadGame();     // "Devam et": depo kayıttakiyle değişir
deleteSave("yuva2");
GameData::saveSlots();         // var olan yuvalar; GameData::saveTime(yuva) kaydın zamanı
```

**Kayıt sürümü:** oyun kayıt düzenini değiştirince `GameData::setVersion(2)` der; sürüm kayda yazılır. Eski kayıt yüklenince `GameData::loadedVersion()` küçüktür (sürümsüz eski kayıt 0) ve oyun değerleri çevirir. `GameData::saveVersion(yuva)` yüklemeden okur ("uyumsuz kayıt" uyarısı için).

```cpp
GameData::setVersion(2);
if (GameData::load() && GameData::loadedVersion() < 2)
    GameData::setInt("can", GameData::getInt("hp") * 10);   // 1. sürümde can "hp" idi
```

**Kalıcı nesneler:** *Bileşen ekle → Davranış → Kalıcı (kayda girer)*. Nesnenin konumu (ve seçilen bileşenleri: sprite, script ayarları...) kayda kendiliğinden girer; oyunda yok edilirse kayıtta da yok kalır (toplanan altın, kırılan kutu, açılan sandık). Sahne kapanırken ve `saveGame()` anında yazılır, sahne yeniden açılınca ilk karede (script'ler başlamadan) geri konur. Kayıt yüklendikten sonra sahne açılır: `if (loadGame()) loadScene(GameData::getString("bolum"));`. Kimlik boşsa sahne ağacındaki yoludur ("Sandiklar/Sandik 2"); değerler GameData'da `persist:` ile başlayan anahtarlardadır. `GameData::clear()` (yeni oyun) hepsini sıfırlar. Oyunda sonradan yaratılan (spawn) nesneler kalıcı olamaz.

**Oyuncu ayarları:** Ses düzeyi, dil, tam ekran gibi tercihler `Settings`'te tutulur. Bu depo kayıttan ayrıdır: kayıt yüklemek ayarlara dokunmaz. Kendiliğinden kalıcıdır: değiştirmek yeter, oyun sonraki açılışta aynı değerlerle başlar. Değişiklikler kare sonunda toplu yazılır, bu yüzden kaydırıcı sürüklenirken her kare diske yazılmaz.

```cpp
Settings::setFloat("muzik", deger);                          // ayar menüsünde
AudioEngine::setMusicVolume(Settings::getFloat("muzik", 0.8f));   // açılışta
```

Dışa aktarılan oyunda kayıtlar ve ayarlar oyuncunun kullanıcı klasöründedir (macOS `~/Library/Application Support/MyEngine/<Oyun>/saves`, Windows `%APPDATA%\MyEngine\<Oyun>\saves`). Editörde oynarken projenin `.myengine/saves` klasörüne yazılır; **Oynat ▾ > Oyun kayıtlarını ve ayarlarını sil** onları temizler.

Her sahnenin **yerçekimi** ve **müziği** sahne dosyasında saklanır. Hiçbir nesne seçili değilken Inspector sahnenin kendisini gösterir ve bu ayarlar orada düzenlenir. Müziği boş bir sahne açılınca çalan müzik susar; üste açılan sahneler (duraklatma menüsü gibi) müziğe dokunmaz. Skor, can ve süre gibi arayüz yazıları için metin bileşeninde **Ekrana sabit (HUD)** seçilir; metin kamerayla kaymaz, seçilen ekran köşesine tutunur.

Editörde başlıktaki **sahne adı ▾** listesi (`Ctrl/⌘+O`) projedeki bütün sahneleri gösterir; buradan sahne değiştirilir, sahne farklı kaydedilir ve **başlangıç sahnesi** seçilir. Kaydedilmemiş değişiklik varken sahne değiştirmek "Kaydet ve geç / Kaydetmeden geç / İptal" diye sorar.

**Yeni sahne** (`Ctrl/⌘+N`) bir ad ve dört şablondan birini ister: Boş sahne, Platform (yerçekimi, zemin, fizik kutusu), Kuşbakışı (yerçekimi yok) ve Menü ekranı (başlık ve bilgi yazısı). Sahne hemen proje köküne kaydedilip açılır; projenin ilk sahnesi başlangıç sahnesi olur.

**Örnek oyun (Son Fener)** tamamen bu yolla yazılmıştır: `Menu.json` → `Level1.json` → `Level2.json` → `Level3.json` → `Ending.json`, üstüne `Pause.json`. Kurallar `Scripts/` klasöründedir:

- `PlayerScript`: koşu, değişken zıplama, coyote süresi, zıplama tamponu, duvar kayması, 8 yönlü atılma; can olarak fener.
- `LevelScript`: arayüz göstergeleri, ölüm ve kontrol noktasından dönüş, bölüm sonucu, duraklatma.
- `EnemyScripts`: yol bularak kovalayan ve ışıktan kaçan Gölge, kenarda dönen ve üstüne zıplanınca ezilen böcek.
- `WorldScripts`: diken, yay, düşen platform, basınç plakası ve kapı, ip köprü, yükselen lav, ipucu, Işık Taşı.
- `TorchScript`, `PickupScripts`, `CameraScript`, `MenuScripts` (menü, ayarlar, duraklatma, son ekranı).

Script'ler birbirine sahne olaylarıyla haber verir (`Common.h`: `HurtPlayer`, `CheckpointLit` …). Başka bir oyun yapmak için bu dosyaları ve sahneleri kendi oyununuzunkilerle değiştirmeniz yeterlidir; motor ya da editör kodu değişmez. Tasarım notları ve oyunu yazarken motorda karşılaşılan engellerin listesi `docs/SON_FENER.md`'dedir.

## Kaynaktan derleme

Bu bölüm motoru geliştirenler içindir; motoru kullanmak için [İndir ve kur](#indir-ve-kur) yeterlidir.

### Dağıtım paketlerini üretmek

```bash
./tools/package_mac.sh          # dist/MyEngine2D-<sürüm>-macOS.dmg
```

Betik bağımlılıkları (SDL2, Box2D, GLM, glslang, SPIRV-Cross) bir kez kaynaktan statik ve evrensel derler (`tools/build_deps_mac.sh`), `mac-dist` ön ayarıyla macOS 12+ için evrensel Release derler, uygulamaya şablonları, fontları, oyun çalıştırıcısını, script SDK'sını (`tools/make_script_sdk.py`) ve örnek projenin hazır script modülünü yerleştirir, imzalar ve kendini dener: paketlenmiş editör açılır, şablondan proje dışa aktarılır (derleyiciyle ve derleyicisiz), çıkan oyun çalıştırılır. Apple Developer ID ile imza ve notarizasyon için `MYENGINE_SIGN_ID` ve `MYENGINE_NOTARY_PROFILE` ortam değişkenleri (betiğin başında anlatılır).

`.dmg` penceresi (arka plan, ok, simge yerleri) `tools/make_dmg_background.cpp` ve `tools/dmg_settings.py` ile [dmgbuild](https://pypi.org/project/dmgbuild/) kullanılarak üretilir; dmgbuild ilk çalıştırmada `build/dmg-venv` altına kurulur.

Windows paketi `tools\windows\MyEngine.ps1 -Mode package` (ya da **Paketle-Windows.bat**, ya da GitHub Actions **Windows paketi** iş akışı) ile üretilir: `dist\MyEngine2D-<sürüm>-Windows-x64-Setup.exe` kurulum programı ([Inno Setup](https://jrsoftware.org/isinfo.php) 6.3+, betik `tools/windows/MyEngine2D.iss`) ve kurulumsuz kullanım için `dist\MyEngine2D-<sürüm>-Windows-x64.zip`. Aynı doğrulamayı (SDK, hazır script'ler, dışa aktarma) yapar; GitHub Actions ayrıca Setup.exe'yi sessizce kurar, kurulan editörle örnek projeyi dışa aktarır ve kaldırır. Authenticode imzası için `MYENGINE_SIGN_PFX` (ve gerekirse `MYENGINE_SIGN_PASSWORD`) ortam değişkenleri: exe/dll'ler ve kurulum programı imzalanır.

**Sürüm yayınlamak:** `CMakeLists.txt`'teki `project(MyEngine2D VERSION …)` değerini artırıp gönderin, **Windows paketi** iş akışını çalıştırın, bitince `./tools/release.sh` (taslak) ya da `./tools/release.sh --publish`. Betik o commit'in Windows dosyalarını iş akışından indirir, gerekirse dmg'yi üretir ve üçünü notlarıyla (`CHANGELOG_v3.md`) bir GitHub sürümüne yükler. Editörlerin güncelleme denetimi `MYENGINE_UPDATE_URL` adresine (varsayılan: bu deponun `releases/latest`'i) bakar; GitHub bu adresi gizli depolarda yalnız oturum açmış kişilere verdiği için bildirimin kullanıcılara ulaşması için deponun (ya da yalnız sürümlerin tutulduğu ayrı bir deponun) herkese açık olması gerekir.

### Windows 10/11

**En kolay yol:** Proje klasöründeki **MyEngine.bat** dosyasına çift tıklayın. Betik sırasıyla:

1. Visual Studio C++ araçlarını bulur (2019, 2022 ya da 2026; Community veya yalnız Build Tools yeterli). Bulamazsa `winget` ile Build Tools'u kurmayı önerir.
2. Bağımlılıkları (SDL2, GLEW, GLM, Box2D) `vcpkg.json` listesinden, sürümü sabitlenmiş vcpkg ile `%LOCALAPPDATA%\MyEngine\vcpkg` altına kurar. İlk açılış bu yüzden birkaç dakika sürer, sonrakiler hızlıdır.
3. Editörü `build\windows` altında derler ve bu pencereden bağımsız başlatır. Günlük `build\windows\MyEngine.log` dosyasına yazılır.

Bir adım başarısız olursa pencere hatayı gösterir ve Enter'a basılmasını bekler.

**Paylaşmak için paket:** **Paketle-Windows.bat** Release derler; `dist\` altına kurulum programını (`MyEngine2D-<sürüm>-Windows-x64-Setup.exe`, Inno Setup gerekir; yoksa betik `winget` ile kurmayı önerir) ve zip'i üretir. İkisinin içeriği aynıdır: `MyEngine.exe`, motor (`MyEngineCore.dll`), bütün DLL'ler (Visual C++ çalışma zamanı dahil) ve `engine\` klasörü (şablonlar, oyun çalıştırıcısı, script SDK'sı). Alan kişinin başka hiçbir şey kurması gerekmez.

**Mac'ten Windows paketi:** Depo GitHub'a gönderildiğinde `.github/workflows/windows.yml` Windows'ta derler, testleri çalıştırır ve paketi üretir. Paket, çalıştırmanın **Artifacts** bölümünden indirilir. Elle başlatmak için **Actions > Windows paketi > Run workflow**.

**Visual Studio ile geliştirme:** MyEngine.bat bir kez çalıştıktan sonra `build\windows\MyEngine2D.sln` çözümünü açın; F5 editörü proje kökünde başlatır. Derleme sistemi CMake'tir.

Komut isteminden:

```powershell
powershell -ExecutionPolicy Bypass -File tools\windows\MyEngine.ps1 -Mode run      # derle ve aç (Debug)
powershell -ExecutionPolicy Bypass -File tools\windows\MyEngine.ps1 -Mode test     # derle ve testleri çalıştır
powershell -ExecutionPolicy Bypass -File tools\windows\MyEngine.ps1 -Mode package  # dist\ altında Setup.exe ve zip
```

Kendi vcpkg kurulumunuzu kullanmak için `MYENGINE_VCPKG_ROOT` ortam değişkenini ayarlayın. CMake, araç zinciri verilmediğinde vcpkg'yi bu değişkende, `%LOCALAPPDATA%\MyEngine\vcpkg` altında ve `VCPKG_ROOT`'ta kendisi arar; bu yüzden `cmake --preset windows-vs2022` de ek seçenek istemez. Vulkan SDK kuruluysa Vulkan arka ucu da derlenir, yoksa OpenGL kullanılır.

### macOS

Temel bağımlılıklar:

```bash
brew install cmake ninja sdl2 glew glm box2d
```

Motoru Launchpad'den, Spotlight'tan ya da Dock'tan açmak için Uygulamalar klasörüne kurun:

```bash
./tools/install_mac.sh    # Release derler, /Applications/MyEngine.app olarak kurar
```

Betiği yeniden çalıştırmak kurulumu kaynağın son haliyle günceller (editör açıksa kurmaz). Bu bir geliştirme kurulumudur: şablonları ve script başlıklarını kaynak klasöründen okur. Başka bir bilgisayar için `tools/package_mac.sh` ile .dmg üretin. Uygulamalar'da daha önce başka bir MyEngine varsa (ör. eski bir .dmg'den) silinmez, Çöp Sepeti'ne taşınır. Hangi commit'in kurulu olduğu `MyEngine.app/Contents/Resources/dev_install.txt` dosyasında yazar.

Bağımlılıklar kurulduktan sonra motoru elle derlemeden açmak için Finder'da **MyEngine.command** dosyasına çift tıklayın. Betik proje klasörüne geçer, `mac-debug` ön ayarını yapılandırıp derler ve editörü başlatır.

Editör Terminal'den bağımsız çalışır: açılış penceresini kapatmak motoru kapatmaz. Motor günlükleri `build/<ön ayar>/MyEngine.log` dosyasına yazılır ve betik çıkarken yolu bildirir. Canlı izlemek için:

```bash
tail -f build/mac-debug/MyEngine.log
```

Derleme başarısız olursa ya da motor açılır açılmaz kapanırsa pencere hatayı ve günlüğün son satırlarını gösterip Enter bekler; çıktıyı okumadan pencere kapanmaz.

Terminal'den çalıştırırken davranışı ortam değişkenleriyle ayarlayabilirsiniz:

```bash
MYENGINE_PRESET=mac-release ./MyEngine.command   # Release derlemesi
MYENGINE_RHI=opengl ./MyEngine.command           # arka uç seçimi
MYENGINE_VSYNC=0 ./MyEngine.command              # VSync kapalı
```

Elle derlemeyi tercih ederseniz, yalnızca OpenGL ve Metal ile yapılandırmak için:

```bash
cmake --preset mac-debug -DMYENGINE_ENABLE_VULKAN=OFF
cmake --build --preset mac-debug --parallel
ctest --preset mac-debug
open build/mac-debug/MyEngine.app
```

Vulkan arka ucunu da derlemek isterseniz MoltenVK/Vulkan loader, headers ve shaderc paketlerini kurup `MYENGINE_ENABLE_VULKAN=OFF` seçeneğini kaldırın:

```bash
brew install molten-vk vulkan-loader vulkan-headers shaderc
```

### Linux

Dağıtımınızın SDL2, GLEW, GLM ve Box2D v3 geliştirme paketlerini kurun. Vulkan SDK yoksa arka ucu yapılandırma sırasında kapatın:

```bash
cmake -S . -B build/linux -DCMAKE_BUILD_TYPE=Release -DMYENGINE_ENABLE_VULKAN=OFF -DBUILD_TESTING=ON
cmake --build build/linux --parallel
ctest --test-dir build/linux --output-on-failure
```

Paket adları dağıtıma göre değişir.

## CMake seçenekleri

| Seçenek | Varsayılan | Açıklama |
|---|---:|---|
| `MYENGINE_BUILD_EDITOR` | `ON` | Editör arayüzünü derler |
| `MYENGINE_DIST` | `OFF` | Dağıtım derlemesi: motor verileri yalnız uygulamanın içinden okunur, kaynak ağacı yolu ikili dosyaya girmez (`mac-dist` ön ayarı açar) |
| `MYENGINE_UPDATE_URL` | GitHub `releases/latest` | Yeni sürüm denetiminin JSON adresi; boş bırakılırsa denetim kapalı |
| `MYENGINE_ENABLE_OPENGL` | `ON` | OpenGL arka ucunu etkinleştirir |
| `MYENGINE_ENABLE_METAL` | Apple’da `ON` | Metal arka ucunu etkinleştirir |
| `MYENGINE_ENABLE_VULKAN` | `ON` | Vulkan arka ucunu etkinleştirir; Vulkan SDK gerektirir |
| `MYENGINE_WARNINGS` | `ON` | Proje uyarı seçeneklerini etkinleştirir |
| `MYENGINE_ENABLE_SANITIZERS` | `OFF` | Desteklenen Clang/GCC yapılarında ASan/UBSan kullanır (`mac-asan` ön ayarı, `tools/sanitize.sh`) |
| `MYENGINE_LIBFUZZER` | `OFF` | Fuzz hedeflerini clang libFuzzer'ıyla derler (yoksa her derleyicide çalışan sürücüyle) |
| `BUILD_TESTING` | `ON` | CTest hedeflerini oluşturur |

Arka uç editörde **Ayarlar → Editör → Çizim**, oyun için **Proje → Görüntü** üzerinden seçilir. Editör seçimi yeniden başlatınca uygulanır. Komut satırında `--rhi metal` / `--rhi vulkan` / `--rhi opengl` / `--rhi auto` kullanılabilir. Öncelik: komut satırı → `MYENGINE_RHI` → kayıtlı tercih → platform varsayılanı.

Ortam değişkeni örnekleri:

```bash
MYENGINE_RHI=opengl ./MyEngine
MYENGINE_RHI=metal ./MyEngine    # yalnızca macOS
MYENGINE_RHI=vulkan ./MyEngine
```

Windows PowerShell örneği:

```powershell
$env:MYENGINE_RHI="vulkan"
.\MyEngine.exe
```

İstenen arka uç derlenmemiş veya başlatılamamışsa motor uygun bir arka uca geri dönmeyi dener ve nedeni gösterir. Ölçüm ve grafik testleri geri dönüş yapmaz. Kalıcı sprite paketleri, GPU culling/indirect çizim, kaynak ömrü ve doğrulama protokolü: [Render backend'leri](docs/RENDER.md).

## Editör kullanımı

**Sahne sekmeleri:** başka bir sahne ya da prefab açmak açık olanı kapatmaz, yeni bir sekmede açar (açıksa sekmesine geçer). Her sekmenin kendi geri alma geçmişi, seçimi ve görünümü vardır; kaydedilmemiş sekme noktayla işaretlenir ve kapatılırken sorulur. Çıkışta ve proje değişirken bütün sekmeler denetlenir.

Birden çok nesne seçiliyken sahnede sürüklemek ya da gizmo hepsini birlikte taşır, birincil nesnenin etrafında döndürür ve ölçekler. Inspector ortak alanları gösterir: farklı değerler "—" görünür, değiştirilen alan hepsine yazılır (dönüşüm, etkin/görünür ve hepsinde olan bileşenler). Çoğalt ve sil bütün seçime uygulanır.

### Temel kısayollar

Kısayollar **Ayarlar > Kısayollar**'dan (ya da komut paletinde "Kısayolları düzenle") değiştirilir:
- **Değiştir**'e basıp yeni tuş birleşimine basın. Birleşimi başka bir eylem kullanıyorsa kısayol o eylemden alınır ve size söylenir.
- **Kaldır** kısayolu siler, **Sıfırla** varsayılanına döndürür.
- Seçimler editörün ayar klasöründeki `shortcuts.json`'a yazılır.
- Oyun görünümünde de çalışan F5/F6/F7 sabittir.

| Kısayol | İşlem |
|---|---|
| `Ctrl/⌘+K` | Komut paletini aç |
| `Ctrl/⌘+P` | Hızlı Aç: dosya adının birkaç harfi ("lvl" → Level1.json); `@` ile açık sahnedeki nesne |
| `Ctrl/⌘+Shift+F` | Dosyalarda ara (sonuca tıklayınca kod editöründe o satır) |
| `Ctrl/⌘+F`, `Ctrl/⌘+G` (kod editöründe) | Bul / değiştir (Enter sonraki, Shift+Enter önceki, F3), satıra git |
| `Ctrl/⌘+N` | Yeni sahne |
| `Ctrl/⌘+O` | Sahne aç |
| `Ctrl/⌘+S` | Etkin belgeyi/sahneyi kaydet |
| `Ctrl/⌘+Z` | Geri al (bütün adımlar: **Görünüm > Geçmiş**) |
| `Ctrl/⌘+Y` veya `Ctrl/⌘+Shift+Z` | Yinele |
| `F5` | Play/Stop |
| `F6` / `F7` | Oynarken duraklat / tek kare ilerlet |
| `Delete` | Seçili nesneleri sil (Proje paneli odaktaysa seçili dosyayı Çöp Sepeti'ne taşı) |
| `F2` (Proje panelinde) | Seçili dosyayı / klasörü yeniden adlandır |
| `Ctrl/⌘+W` | Sahne sekmesini kapat |
| `Ctrl/⌘+C`, `Ctrl/⌘+X`, `Ctrl/⌘+V` | Seçili nesneleri kopyala / kes / yapıştır (başka sahneye ve başka editör penceresine de; sağ tık "Buraya yapıştır") |
| Shift/⌘ + tık (sahnede), Ctrl/⌘ + tık (hiyerarşide) | Seçime ekle / çıkar |
| Shift + tık (hiyerarşide) | Aralık seç |
| Boş alandan sürükle (sahnede) | Kutu seçimi (Shift/⌘ ile seçime ekler) |
| `Q`, `W`, `E`, `R` | Seç, taşı, döndür, ölçekle araçları |
| Sağ tık (sahnede) | Tıklanan noktaya nesne ekle; nesnenin üstündeyse Çoğalt / Odaklan / Sil |
| Sağ ya da orta tuşla sürükle | Sahne görünümünü kaydır |
| `F` | Seçili nesneye odaklan |

Komut paleti; sahne, panel, düzen ve çalıştırma eylemlerini adlarıyla aramanızı sağlar. Bütün kısayolların listesi **Yardım > Kısayollar ve hakkında**'dadır (menüler, palet, kısayollar ve bu liste aynı eylem kaydından üretilir). Menüleri tanımadan önce de `Ctrl/⌘+K` ile bir komut yazıp çalıştırabilirsiniz.

### Play modu

`F5` veya başlığın ortasındaki **Oynat** düğmesi açık sahneyi (kaydedilmemiş değişiklikler dahil) dışa aktarılan oyundakiyle aynı şekilde çalıştırır; oynarken aynı düğme **Durdur** olur. Script'lerin yaptığı sahne geçişleri Oynat'ta da çalışır. Her Oynat taze bir oyun oturumudur: `GameData` boş başlar, rastgele tohum yenilenir; Durdur'da oyunun değiştirdiği her şey (sahne yığını, GameData, girdi bağlamaları, fare modu, dil, ses düzeyi, çalan sesler) Oynat'tan önceki haline döner. Yanındaki ▾ listesi oynarken müzik çalma tercihini ve sahne ayarlarını içerir. `ESC` oyuna aittir (ör. duraklatma menüsü); Oynat'tan çıkmak için `F5` ya da **Durdur** kullanılır. Play sırasında yapılan sahne değişiklikleri düzenleme kopyasına yazılmaz; bunu hatırlatmak için sahnenin çevresinde kırmızı bir çerçeve görünür. Stres testi düğmeleri Play sırasında devre dışıdır.

### Arayüz düzeni

- **Başlık (tek satır):** Solda Dosya · Düzen · Görünüm · Yardım menüleri ve **sahne adı ▾**; ortada Oynat ▾ · Duraklat · Tek kare; sağda Geri al · Yinele · **Kaydet ▾** (farklı kaydet, prefab olarak kaydet, oyunu dışa aktar). Kaydet düğmesi kaydedilmemiş değişiklik varken aksan rengiyle dolar.
- **Etkinlik çubuğu (sol kenar):** Sahne, Oyun, Kod, Dosyalar, Konsol, Performans ve Tile Paleti tek tıkla öne gelir; kapalı panel açılır. En alttaki ⚙ tema galerisini, yerleşimi sıfırlamayı ve kısayolları içerir. Galerideki **Özel** temanın renkleri **Görünüm ▸ Tema ▸ Özel temayı düzenle...** penceresinden seçilir:
  - Bir hazır temadan başlanır; zemin, yazı, vurgu ve sahne degradesi renkleri anında uygulanır.
  - Alan zemini ve kenar tonları bu renklerden hesaplanır.
  - Seçim editörün ayar klasöründeki `custom_theme.json`'a yazılır.
- **Sahne görünümü:** Sol üstte araç kutusu (seç, taşı, döndür, ölçekle, kenetleme ▾ ve **+ Ekle**). Sağ altta yakınlaştırma göstergesi (tıklayınca %100) ve **Görünüm ▾** (ızgara, çarpıştırıcılar, oyun kamerasının çerçevesi, degrade arka plan, yakınlaştırma ön ayarları). İmlecin altındaki nesnenin çerçevesi belirir; kamera, boş nesne, ses ve parçacık yayıcı gibi görünmeyen nesneler küçük bir ikonla gösterilir. Sahne boşsa ortada bir **Nesne ekle** kartı çıkar.
- **Cetvel, kılavuzlar ve hizalama:** Sahnenin üst ve sol kenarındaki cetvel dünya koordinatlarını gösterir. Cetvelden sahneye sürükleyince kılavuz çizgisi oluşur: soldan dikey, üstten yatay. Kılavuz sürüklenerek taşınır, cetvele geri bırakılınca silinir. Kılavuzlar sahne başına `.myengine/guides.json`'da saklanır. Nesne sürüklenirken yakındaki nesnelerin kenarlarına, merkezlerine ve kılavuzlara oturur; oturduğu hiza pembe çizgiyle görünür (kenetleme ▾ > **Nesnelere ve kılavuzlara hizala**). Izgara, kenetleme adımı, cetvel ve hizalama ayarları editör kapanınca da hatırlanır.
- **Inspector:** Seçili nesnenin bileşenleri kartlar hâlinde. Hiçbir şey seçili değilken sahnenin ayarları: başlangıç sahnesi, yerçekimi (Platform · Ay · Yok), müzik.
- **Temalar:** Grafit, Gece Yarısı, Okyanus, Orman, Neon, Aydınlık ve Gün Batımı. Her tema zemin tonlarıyla birlikte kendi renk ailesindedir; galeride her biri küçük bir editör önizlemesi olarak görünür.
- **Konsol:** Günlük, kod editöründe seçilen fonttan bağımsız, okunaklı bir eşit genişlikli fontla (JetBrains Mono) gösterilir.
- Ana paneller (Sahne, Hiyerarşi, Inspector, Proje) her zaman yerleşimdedir. Düzen bozulursa ⚙ > **Yerleşimi sıfırla**.

## FPS ve Profiler

Durum çubuğundaki **FPS** göstergesine ya da etkinlik çubuğundaki **Performans** ikonuna tıklamak Profiler panelini açar. Profiler; anlık FPS ve kare süresinin yanında 1% Low, P95, draw call, gönderilen quad ve ayıklanan quad değerlerini gösterir. Grafikler son 240 örneği tutar.

Profiler ayrıca şunları gösterir:
- **GPU süresi:** karenin GPU'da ne kadar sürdüğü, zaman damgalarıyla üç arka uçta da (Metal, OpenGL, Vulkan) ölçülür. Kare süresi yüksek ama GPU süresi düşükse darboğaz CPU'dadır.
- **Bellek:** dokuların ve render hedeflerinin (editör görüntüleri, post-process, SubViewport) sayısı ve tahmini GPU belleği.
- **En büyük dokular:** listede yollarıyla ve boyutlarıyla görünür.

Karşılaştırılabilir bir ölçüm için:

1. Release yapı kullanın.
2. Play modunu durdurun.
3. Profiler’da **Testi Temizle** düğmesine basın.
4. **2500 Sprite** veya **10000 Sprite** testinden birini başlatın.
5. VSync kapalıyken birkaç saniye bekleyip FPS, kare süresi, 1% Low ve draw call değerlerini birlikte değerlendirin.

VSync varsayılan olarak açıktır. Ham performans ölçümü için uygulamayı aşağıdaki ortam değişkeniyle başlatabilirsiniz:

```bash
MYENGINE_VSYNC=0 ./MyEngine
```

```powershell
$env:MYENGINE_VSYNC="0"
.\MyEngine.exe
```

Sonuç; donanım, sürücü, seçilen RHI, pencere boyutu ve yapı türüne bağlıdır. Tek bir FPS sayısı yerine Profiler ölçümlerini aynı koşullarda karşılaştırın.

Profiler ayrıca **sahne CPU süresini** (culling + quad üretimi + GPU'ya gönderim) ve batch'in bu karede neden bölündüğünü (quad kapasitesi mi, 16 doku yuvası mı) gösterir.

### Render ölçüm aracı

`MyEngineRenderBench`, oyunun ve editörün kullandığı sahne çizim yolunu (`SceneRenderer`) deterministik sahnelerle ölçer: 10.000 sprite (dönüşsüz, ölçekli, dönen, 24 dokulu), 200×200 tilemap, 10.000 parçacık, dünya içi metin ve collider çizgileri. Release yapıda, depo kökünden çalıştırın:

```bash
cmake --preset mac-release && cmake --build --preset mac-release --parallel
./build/mac-release/MyEngineRenderBench metal
./build/mac-release/MyEngineRenderBench opengl --only rotated --frames 1200
./build/mac-release/MyEngineRenderBench vulkan --shots cikti/vk     # son kareleri PNG yazar
./build/mac-release/MyEngineRenderBench compare once.png sonra.png 2  # piksel farkı (tolerans 2)
```

Senaryo başına CPU/GPU süreleri, p50/p95/p99, `beginFrame`/`endFrame` beklemeleri, draw call, upload, tahsis ve descriptor sayaçları raporlanır. Varsayılan offscreen yol Metal drawable/Vulkan swapchain edinmez ve sunum yapmaz. Toplam süre GPU kuyruğunun tamamlanmasını içerir; ekran okuma ve dosya yazımı ölçüm dışındadır. Kontrollü önce/sonra karşılaştırması, ham kare kayıtları ve görüntü delilleri için [render protokolünü](docs/RENDER.md) kullanın.

`--window` sahneyi offscreen hedef yerine 1280×720 piksellik pencereye doğrudan çizer (gerçek oyun döngüsü), `--count N` sprite/gövde sayısını değiştirir. Ek senaryolar: `empty`, `glow` (ekran efektleri), `hierarchy` (100 dönen ebeveyn × 100 çocuk), `overdraw` (300 adet 512×512 yarı saydam katman), `physics_boxes`/`physics_circles` (kaba dökülen gövdeler; her kare bir 1/60 sn fizik adımı).

### Godot ile karşılaştırma

`bench/godot`, ölçüm senaryolarının Godot 4 karşılığıdır: aynı sayılar, boyutlar, konumlar, dokular, kamera ve çizim sırası. Son ölçüm (2026-10-20, Apple M4, prizde, Godot 4.7.2, Metal; ayrıntılar ve bütün koşular [`docs/OLCUM_GODOT.md`](docs/OLCUM_GODOT.md)):

- **10 bin sprite:** iki motor da macOS'un pencere sunum tabanında (~2,1 ms); çizim senaryolarının çoğunda fark ölçülemiyor. 24 dokulu sahnede MyEngine 1,55× hızlı.
- **100 bin sprite:** MyEngine 5,7–6,1× hızlı, 24 dokulu sahnede 8,4× (Godot'da her sprite bir `Sprite2D` düğümü; `MultiMeshInstance2D` yolu kapsam dışı).
- **Fizik, 1000 gövde:** kutularda MyEngine 1,32×, dairelerde Godot 1,12× hızlı. 3000 gövdede Godot'nun çözücüsü yığını sızdırdığı için o test eşit şartlı değildir.

Kanıtlı ölçüm betiği koşulları denetler (pilde ya da düşük güç modunda ölçmez), ortamı kaydeder, iki motoru sırası her turda değişerek çalıştırır, her koşunun ham sonucunu saklar ve son kareleri piksel piksel karşılaştırır:

```bash
cmake --build --preset mac-release --parallel
caffeinate -d -i -m ./tools/bench_suite.sh --out bench/results/<tarih>-godot --reps 5
caffeinate -d -i -m ./tools/bench_suite.sh --out bench/results/<tarih>-godot-100k \
    --scenarios "static glow lights scaled rotated multitex" --physics "" --frames 600 --count 100000
python3 tools/bench_report.py bench/results/<tarih>-godot     # report.md: bütün koşuların dağılımı
./tools/compare_godot.sh                                       # hızlı göz atma (yalnız en iyi koşular)
```

Godot `~/Desktop/Godot.app` (ya da `GODOT=/yol/Godot`). Fizik senaryolarında iki motorda da uyku kapalıdır; Godot `--fixed-fps 60` ile her kare tam bir fizik adımı atar. Ölçüm sırasında bilgisayar kullanılmamalı ve video oynatılmamalıdır (pencere sunucusunu meşgul eder; arka plana düşen pencere 60 Hz'e kısılır).

## Testler

Birleşik kalite taraması: `python3 tools/qa.py --build build/mac-debug --profile smoke`.
Tam editör, dışa aktarma, sanitizer/fuzz ve uzun kararlılık koşuları için
[test yönergesine](tests/README.md#birleşik-kalite-doğrulaması) bakın.

CTest 14 başlıksız hedef çalıştırır; sekiz test programında toplam 1226 kontrol, üç fuzz hedefi ve üç betik denetimi vardır:

| CTest adı | Çalıştırılabilir hedef | Kontrol | Ana kapsam |
|---|---|---:|---|
| `engine_core` | `MyEngineCoreTests` | 227 | Entity/sahne verisi, serileştirme, geçmiş, tilemap ve karo ayarları, parçacık, girdi, fizik sensörleri, quad ve instance düzeni, UTF-8 ve fontlar (dinamik SDF atlası, zengin metin), malzeme/ortam/ışık, JobSystem, fizik determinizmi, gölge haritası, çokgen ve çizgi geometrisi, parallax, shader derleyicisi, **çökme işleyicisi** (alt süreç bilerek çöker; rapor ve yığın izi denetlenir) |
| `gameplay_layer` | `MyEngineGameplayTests` | 221 | A1 fizik ↔ Transform senkronu, kuvvetler, matematik/rastgele, InputMap, sinyal, zamanlayıcı, tween, gruplar, fizik sorguları, kamera, karakter gövdesi |
| `scene_correctness` | `MyEngineSceneCorrectnessTests` | 454 | Script yaşam döngüsü, sahne geçişleri, GameData ve kayıt v2, prefab örnekleri ve geçersiz kılmalar, sahne ağacı, etkin/görünür bayrakları, `onFixedUpdate` ve interpolasyon, varlık sistemi, ses veri yolları, ekran ölçekleme, UI v2, yol bulma ve kaçınma, y-sort, CanvasLayer, Path2D, SubViewport, girdi, sistem boru hattı, Son Fener'den çıkan hatalar |
| `editor_tools` | `MyEngineEditorTests` | 106 | Editörün pencere açmadan denenebilen parçaları: seçim ve kutu seçimi, pano, arama, varlık yeniden adlandırma/taşıma, geçmiş etiketleri, hizalama, canlı hata ayıklayıcı kanalı, kısayollar, çeviri tablosu, tema, shader galerisi, sprite dilimleme, yol düzenleme, durum makinesi, karo ayarları, güvenilen projeler, eylem kaydı |
| `baseline` | `MyEngineBaselineTests` | 82 | Serileştirici altın dosyaları (`tests/golden`: şablon sahneleri, her alanı dolu ve tamamen varsayılan sahne, eski biçimler) ve sistem çağrı sırası |
| `game_exporter` | `MyEngineExporterTests` | 45 | Proje kökü, varlık toplama ve atlama kuralları, game.pak, açılış bilgisi, Info.plist ve zip, sprite atlası (paketleme, uygunluk, sayfa yönü, kenar uzatma, manifest), pencere simgesi |
| `script_builder` | `MyEngineScriptBuilderTests` | 39 | Script SDK tanımı, gerçek derleme (macOS clang / Windows MSVC): artımlılık, başlık bağımlılığı, hata satırları, Release, modül ABI denetimi, `tests/sdk/KitchenSink.cpp` |
| `sonfener` | `MyEngineSonFenerTests` | 52 | Örnek oyun gerçek script'leriyle pencere açmadan klavye olaylarıyla oynanır: menü → üç bölüm → son |
| `fuzz_scene` · `fuzz_pak` · `fuzz_project` | `MyEngineFuzz_*` | 3 × 3000 girdi | Güvenilmeyen içerik okuyucuları bozuk girdiyle: sahne/prefab JSON'u (okunur, bir kare çalışır, yeniden yazılır ve okunur), oyun paketi, `project.json` |
| `architecture_layers` | `tools/check_layers.py --strict` | — | Katman kuralı: bir katman yalnız altındakileri içerir; başlıklarda değişken statik yok |
| `game_purity` | `tools/check_player.py` | — | Oyun çalıştırıcısında editör/ImGui sembolü, script SDK'sında editör başlığı yok (macOS) |
| `api_doc` | `tools/make_api_doc.py --check` | — | `docs/API.md` başlık yorumlarıyla aynı |

```bash
cmake --preset mac-debug && cmake --build --preset mac-debug && ctest --preset mac-debug
```

- **Bellek ve tanımsız davranış:** `tools/sanitize.sh` her şeyi AddressSanitizer + UndefinedBehaviorSanitizer ile derler (`build/mac-asan`), bütün testleri ve fuzz hedeflerini çalıştırır. Taşma, serbest bırakılmış belleğe erişim, işaretli taşma, sınır dışı float→int çevirisi gibi bir hata o satırda yığın iziyle durdurur.
- **Fuzz:** `MyEngineFuzz_scene|pak|project [--seconds N] [--seed S] <çekirdek dosya/klasör>` güvenilmeyen içerik okuyucularını bozuk girdiyle dener (bayt düzeyinde ve JSON ağacında). Hedefler libFuzzer biçimindedir; clang'in libFuzzer'ı varsa `-DMYENGINE_LIBFUZZER=ON` ile onunla derlenir.
- **Çökme raporu:** editör, oyun ve testler çökünce yığın izini yazar (editör `~/Library/Logs/MyEngine2D/crash.log`, dışa aktarılan oyun kendi günlük klasöründe `crash.log`); editör ve oyun bir pencereyle haber verir.
- Yeni test: `tests/TestHarness.h` (`CHECK(koşul, "açıklama")`, `TestHarness::finish`). Ayrıntılar: [tests/README.md](tests/README.md).
- Grafik arka uç karşılaştırması (`tools/rhi_parity.sh`) ve render ölçümü (`tools/compare_godot.sh`) pencere gerektirdiği için CTest'in dışındadır.

## Oyunu dışa aktarma

**Dosya > Oyunu dışa aktar** oynayan kişinin hiçbir şey kurmadan açacağı bir oyun üretir. Pencerede uygulama adı, pencere başlığı, sürüm, başlangıç sahnesi, pencere boyutu, tam ekran ve ikon (PNG) seçilir. Değerler projenin `project.json` dosyasına yazılır, bir sonraki dışa aktarma aynı ayarlarla başlar. İkon hem uygulamanın (macOS `.icns`, Windows `.exe`) hem de çalışan oyun penceresinin simgesidir; *Ayrı pencerede oyna* da aynı simgeyle açılır. Kare ve en az 256 piksel bir PNG önerilir.

| Platform | Oynanacak | Paylaşılacak |
|---|---|---|
| macOS | `Oyun.app` (tek dosya gibi taşınır; Apple Silicon ve Intel) | `Oyun-macOS.zip` |
| Windows | `Oyun\Oyun.exe` (yanında motorun DLL'leri) | `Oyun-Windows.zip` |

- Oyun, editörü ve arayüz kütüphanesini (Dear ImGui) taşımayan ayrı bir çalıştırıcıyla gelir. Örnek platform oyunu macOS'ta 10 MB (zip 5,4 MB) tutar; bunun 6 MB'ı çalıştırıcı, 3,8 MB'ı oyunun varlıklarıdır.
- Bütün varlıklar (sahneler, görseller, sesler, fontlar, shader'lar) tek bir pakettedir: macOS'ta uygulamanın içinde `game.pak`, Windows'ta `.exe`'nin sonunda. Klasör yapısı paketin içinde korunur. Derleme klasörleri, `.myengine/` ve kaynak kod pakete girmez.
- Script'ler Release olarak derlenip oyuna eklenir (macOS'ta evrensel: arm64 + x86_64). Derleyici yoksa şablonla gelen hazır modül kullanılır.
- **Sprite atlası** (pencerede *Küçük görselleri birleştir*, varsayılan açık): yalnız Sprite dokusu olarak kullanılan küçük PNG'ler (en çok 512 px; shader materyali, normal haritası ya da tekrar eden sarma olmadan) 2048 piksellik atlas sayfalarına paketlenir ve orijinalleri pakete ayrıca konmaz. Oyun aynı yolları atlasın bölgesinden çizer; sahne dosyaları ve script'ler değişmez. Aynı katmanda çok farklı küçük görsel olan sahnelerde çizim çağrısı azalır. Başka bir bileşende, ayar dosyasında ya da script kaynağında adı geçen görsel atlasa girmez. Kapatmak için komut satırında `--no-atlas`.
- İş arka planda yapılır ve ilerleme gösterilir; bitince **Klasörde göster** ve **Oyunu aç** düğmeleri çıkar.
- Oyunu indiren kişi de ilk açılışta işletim sisteminin imza uyarısını görür (bkz. [İndir ve kur](#indir-ve-kur)).
- Oyun bir hata ile açılamazsa nedeni bir pencerede söyler. Günlük: macOS `~/Library/Logs/<Oyun>/game.log`, Windows `%LOCALAPPDATA%\MyEngine\<Oyun>\Logs\game.log`. Oyun çökerse oyuncuya "beklenmedik şekilde kapandı" penceresi çıkar ve yığın izi aynı klasörde `crash.log`'a yazılır; oyuncu bu dosyayı size gönderebilir.

**Ayrı pencerede oyna** (Oynat ▾ menüsü) oyunu dışa aktarmadan, editörsüz oyun çalıştırıcısıyla açar: dışa aktarılmış halin aynısını denemenin en hızlı yolu.

Bu şekilde açılan oyun editörün **Canlı Oyun** paneline bağlanır (canlı hata ayıklayıcı):
- Panel oyunun sahne ağacını gösterir; seçilen nesnenin bileşenleri canlı görünür ve düzenlenebilir (konum, ad ve yansımayla tanımlı bileşenlerin alanları anında oyuna yazılır).
- FPS, kare süresi, çizim ve nesne sayısıyla sistem başına süreler görünür; oyun **Duraklat** ile durdurulur.
- Oyunun günlüğü Konsol'a `[oyun]` önekiyle akar.
- **Hata ayıklayıcıyı iliştir**, macOS'ta Terminal'de `lldb -p <pid>` açar (kesme noktası: `b Dosya.cpp:satır`); Windows'ta Visual Studio'nun hata ayıklayıcısını sürece bağlar. Komut panoya da kopyalanır.
- Kanal yalnız bu bilgisayar içindedir (127.0.0.1) ve oyun ancak editör onu `--debug-port` ile başlattığında bağlanır. Dışa aktarılan oyun hiçbir port açmaz.

Komut satırından (derleme sunucusu, toplu dışa aktarma):

```bash
MyEngine --export "<proje klasörü>" --out "<hedef>" [--name Oyun] [--no-zip] [--no-atlas]
MyEngine --build-scripts "<proje klasörü>" [--release]
```

## Güncelleme ve veri güvenliği

- **Yeni sürüm bildirimi:** editör günde en çok bir kez, arka planda yeni sürüm olup olmadığına bakar; varsa Proje Yöneticisi'nde ve durum çubuğunda **GÜNCELLEME** düğmesi çıkar (indirme sayfasını açar). Ağ yoksa hiçbir şey olmaz. ⚙ menüsünden kapatılabilir.
- **Güncellemek:** macOS'ta yeni `.dmg`'deki MyEngine'i yine **Uygulamalar**'a sürükleyip eskisinin yerine koyun. Windows'ta yeni sürümün Setup.exe'sini çalıştırın: kurulu sürümün üstüne kurar, editör açıksa kapatmayı önerir (zip kullanıyorsanız yeni zip'i eski klasörün yerine ayıklayın). Projeler ve ayarlar uygulamanın dışında durduğu için etkilenmez; kaldırma da onlara dokunmaz.
- **Proje dosyası sürümü:** yeni bir motor sürümü proje biçimini değiştirirse proje açılırken bir kez taşınır; eski `project.json` önce `.myengine/yedek/` altına kopyalanır. Daha yeni bir motorla kaydedilmiş bir proje eski motorda açılınca uyarı verilir.
- **Otomatik kayıt:** kaydedilmemiş sahne değişiklikleri dakikada bir `.myengine/autosave/` altına yazılır. Editör beklenmedik şekilde kapanırsa sahne yeniden açılınca **Geri yükle** önerilir.
- **Günlükler:** editör `~/Library/Logs/MyEngine2D/editor.log` (macOS), `%LOCALAPPDATA%\MyEngine\MyEngine2D\Logs\editor.log` (Windows). Önceki oturumun günlüğü `.1` uzantısıyla saklanır. Editör çökerse yığın izi aynı klasörde `crash.log`'dadır.
- **Ayarlar:** tema, paneller, son projeler ve güvenilen projeler `~/Library/Application Support/MyEngine/MyEngine2D` (macOS), `%APPDATA%\MyEngine\MyEngine2D` (Windows).

## Mimari

Motor katmanlara ayrılmıştır (Core → RHI → Platform → Renderer/Audio → Assets → Scene → Physics → Systems → SceneRender → Gameplay → Runtime); bir katman yalnız altındakileri kullanır ve kural testle denetlenir. Süreç düzeyindeki sistemler (pencere, GPU, doku önbelleği, ses aygıtı) `EngineContext`'te, oyunun değiştirdiği durum (sahne yığını, GameData, girdi, dil, sesler) `GameSession`'dadır. Her bileşen tek yerde tanımlıdır; sahne dosyası, editör menüsü ve animasyon izleri bu tanımdan üretilir. Ayrıntılar ve "yeni bileşen/sistem nasıl eklenir": [`docs/MIMARI.md`](docs/MIMARI.md). Bütün özelliklerin mekanizmalarıyla anlatımı: [`docs/BITIRME.md`](docs/BITIRME.md) (Word sürümü `docs/BITIRME.docx`, `python3 tools/md_to_docx.py docs/BITIRME.md docs/BITIRME.docx` ile üretilir).

## Depo yapısı

```text
2D Game Engine/
├── Engine/           Motor (oyun çalıştırıcısına giren her şey); include kökü, klasör = katman:
│   ├── Core/         Günlük, matematik, sinyal, JobSystem, sanal dosya sistemi, UTF-8, çeviri
│   ├── Platform/     Pencere, giriş, girdi haritası, süreç, platform yolları
│   ├── RHI/          Grafik arka uçları (OpenGL, Metal, Vulkan)
│   ├── Renderer/     Renderer2D, fontlar, shader derleyicisi, ekran efektleri, 2D ışık çekirdeği
│   ├── Audio/        miniaudio tabanlı ses
│   ├── Assets/       Varlık yönetimi
│   ├── Scene/        Sahne, bileşenler (Components/), serileştirme, prefab, GameData, Tiled içe aktarma
│   ├── Physics/      Box2D v3 sarmalayıcısı, CharacterBody, sorgular
│   ├── Systems/      Yol bulma, animasyon, parçacıklar, arayüz
│   ├── SceneRender/  Sahne, tilemap, arayüz ve hata ayıklama çizimi, parallax
│   ├── Gameplay/     Script tabanı (Script.h), script kaydı, hot reload modülü
│   ├── Runtime/      Application, EngineContext, GameSession, GameLauncher, SceneManager
│   └── Engine.h      Script'lerin tek include'u (<Engine.h>)
├── Editor/           Editör (oyuna girmez):
│   ├── App/          EditorApp kabuğu, eylem kaydı (EditorActions), geri alma geçmişi
│   ├── Panels/       Hiyerarşi, Inspector, Proje, Kod, Konsol, Animasyon, Profiler, Ayarlar...
│   ├── Tools/        Script derleyici, hot reload, dışa aktarma, kod tamamlama, güncelleme denetimi
│   ├── UI/           Widget'lar, tema, gizmo, bileşen simgeleri
│   ├── Content/      Hazır nesne/sahne şablonları, script şablonları, dosya türleri
│   └── ImGuiBackend/ Dear ImGui'nin OpenGL/Metal/Vulkan arka uçları
├── Apps/             Giriş noktaları: Editor/main.cpp (MyEngine), Player/main.cpp (oyun çalıştırıcısı)
├── Assets/fonts/     Editör fontları (motor verisi)
├── templates/        Proje şablonları: sonfener/ (örnek oyun: sahneler, prefab'lar, varlıklar, Scripts/), empty/
├── tests/            Başlıksız testler, RHI paritesi, render ölçüm aracı
├── bench/godot/      Ölçüm senaryolarının Godot 4 karşılığı (tools/compare_godot.sh)
├── tools/            Kurulum ve paketleme (install_mac.sh, package_mac.sh, build_deps_mac.sh, make_script_sdk.py, make_icon.cpp),
│                     ölçüm araçları; tools/windows/ Windows başlatıcı ve paketleyici
│                     tools/sonfener/ örnek oyunun görsel, ses ve bölüm üreticileri
├── cmake/            Info.plist, uygulama ikonu, Windows manifesti, üçüncü taraf lisansları
├── docs/             Mimari (MIMARI.md), script API başvurusu (API.md, üretilir), bitirme belgesi (BITIRME.md + .docx),
│                     sunum ve demo videosu planı (SUNUM_VE_DEMO.md), büyük plan (BUYUK_PLAN.md), eski sürüm belgeleri (gecmis/)
├── ThirdParty/       Dear ImGui, EnTT, nlohmann/json, stb (image, image_write, truetype, vorbis), miniaudio
├── CMakeLists.txt, CMakePresets.json, vcpkg.json
├── MyEngine.command  macOS başlatıcısı (Finder'dan çift tıklama)
├── MyEngine.bat      Windows başlatıcısı (Explorer'dan çift tıklama)
└── Paketle-Windows.bat  Windows taşınabilir paketi (dist\*.zip)
```

## Lisans

Bu proje eğitim ve portföy amaçlı geliştirilmektedir.
