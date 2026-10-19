#pragma once
// Kayıt bileşenleri (C1.12). Toplayıcı: Scene/Components/Components.h
#include <string>

// ─── Kalıcı nesne ────────────────────────────────────────────────────────
//  Oyun kaydına kendiliğinden giren nesne: yerinden oynatılan sandık, açılan
//  kapı, toplanan altın. Sahne kapanırken ve GameData::save'de durumu kayda
//  yazılır; sahne yeniden açılınca (ya da kayıt yüklenip sahne açılınca) ilk
//  karede geri konur. Oyunda yok edilen nesne (removal) sonra da yok kalır.
//  Değerler GameData'da "persist:<sahne>/<kimlik>" anahtarlarında durur.
struct PersistComponent {
    std::string id;              // boş: sahne ağacındaki yolu ("Sandiklar/Sandik 2")
    bool        transform = true;   // konum, açı, ölçek
    std::string components;      // ayrıca saklanan bileşenler, virgülle: "Script,Sprite"
    bool        removal = true;  // oyunda yok edilirse kayıtta da yok kalır

    // ── Durum (serileştirilmez) ─────────────────────────────────────────
    bool applied = false;        // kayıttaki durum bu sahnede uygulandı
};
