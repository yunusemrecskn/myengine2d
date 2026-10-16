#pragma once
#include "Scene/Scene.h"
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  RuntimeScene — Bir sahne dosyasından kurulan, oynanabilir sahne
//
//  Oyunun her sahnesi budur: dışa aktarılan oyun da, editörün Oynat modu da
//  sahneyi bununla açar. Oyuna özgü hiçbir kural içermez; davranış sahnedeki
//  script'lerden, ayarlar (yerçekimi, müzik) sahne dosyasından gelir:
//
//    1) Sahne dosyası yüklenir (entity'ler, component'ler, script adları)
//    2) Tilemap'lerin dolu hücrelerinden statik collider'lar üretilir
//    3) Fizik, sahnenin yerçekimiyle açılır
//    4) Yığına yerleşince (activate) applyMusic ise sahnenin müziği çalar
//       (yoksa müzik susar)
//
//  Geçişler SceneManager üzerindendir: loadScene / pushSceneFile / reloadScene.
// ══════════════════════════════════════════════════════════════════════════════
class RuntimeScene : public Scene {
public:
    // applyMusic=false: üst üste açılan sahneler (duraklatma menüsü gibi)
    // alttaki sahnenin müziğine dokunmaz.
    explicit RuntimeScene(std::string path, bool applyMusic = true);

    // Sahne yığına yerleştikten SONRA (eski sahne kapandıktan sonra)
    // SceneManager çağırır: sahnenin müziği burada başlar. Böylece kapanan
    // sahnenin onDestroy'daki stopMusic'i yeni müziği susturmaz. Bir kez çalışır.
    void activate();

    bool               isLoaded()   const { return m_loaded; }
    const std::string& sourcePath() const { return m_path; }

    // Editör, Oynat modunda müziği kullanıcı tercihine göre açıp kapatır.
    static void setMusicEnabled(bool enabled);
    static bool musicEnabled();

private:
    std::string m_path;
    bool        m_loaded = false;
    bool        m_applyMusic = true;
    bool        m_activated = false;
};
