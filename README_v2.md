# 2D Game Engine v2 — Veri Odaklı Modüler 2D Oyun Motoru + Görsel Editör

**FSMVÜ Bilgisayar Mühendisliği — Lisans Bitirme Projesi II**
Yunus Emre COŞKUN (2021221055) · Mehmet Fatih OKUR (2221221028)
Danışman: Dr. Öğr. Üyesi Kadir ARAM

---

## Bu pakette ne var?

Bitirme I'de teslim edilen C++ / ECS / OpenGL / Box2D motor çekirdeğinin üzerine
**Dear ImGui tabanlı görsel editör** eklenmiş ve Bitirme I'de tespit edilen iki hata
giderilmiş halidir.

- **Editör:** Hiyerarşi + Inspector + Viewport (pan/zoom/seç/taşı) + İstatistik panelleri,
  EDIT/PLAY modu, sahne kaydet/aç.
- **Düzeltmeler:** "hayalet collider" coin bug'ı ve entity silmede Box2D gövde sızıntısı.

## Hızlı başlangıç

**Visual Studio:** `VISUAL_STUDIO_KURULUM.md` dosyasını izleyin. Özet: yeni dosyalar
`.vcxproj`'a zaten eklendi; sadece include yollarını doğrulayıp derleyin. `main.cpp`
içindeki `EDITOR_BUILD` makrosu `1` ise editör, `0` ise oyun açılır.

**CMake (Linux/Mac/komut satırı):**
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Debug -DBOX2D_ROOT=<box2d_v3_yolu>
cmake --build build -j8
```

Ayrıntılar için: `CHANGELOG_v2.md` (tüm değişiklikler), `VISUAL_STUDIO_KURULUM.md` (kurulum).

> Bu sürüm Linux'ta CMake ile derlenip çalıştırılarak doğrulanmıştır (editör açılıyor,
> level1.json'daki 17 entity yükleniyor, EDIT/PLAY geçişi ve fizik çalışıyor, çökme yok).
