#pragma once
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  HistoryLabel — geri alma adımının etiketi (C2.6; ImGui'siz, test edilir)
//
//  İki sahne anlık görüntüsünü (SceneSerializer metni) karşılaştırır ve Geçmiş
//  panelindeki kısa Türkçe etiketi üretir: "Eklendi: Coin 2", "Silindi: Kutu",
//  "Yeniden adlandırıldı: A → B", "Kutu · Sprite", "3 nesne · Dönüşüm",
//  "Sahne ayarları". Nesneler sahnedeki ad yollarıyla eşlenir ("Bekci/Gorsel");
//  eklenen/silinen alt ağaç tek nesne sayılır. Böylece her düzenleme çağrısının
//  ayrıca etiket vermesi gerekmez.
// ══════════════════════════════════════════════════════════════════════════════
namespace HistoryLabel {

std::string describe(const std::string& before, const std::string& after);

} // namespace HistoryLabel
