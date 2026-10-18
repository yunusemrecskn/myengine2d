#pragma once
#include <entt/entt.hpp>

// ══════════════════════════════════════════════════════════════════════════════
//  UIRenderer — arayüzü (Scene/Components/UIComponents.h) hedefin piksel uzayında çizer
//
//  SceneRenderer sahnenin ve ekran efektlerinin ÜSTÜNE çağırır. Önce UI::layout
//  hedefin boyutuyla yapılır; sonra nesneler ağaç sırasıyla çizilir (sonraki
//  üstte). Kutular yuvarlak köşeli ve kenarı yumuşatılmış üçgen ağlarıdır;
//  yazı, fontSize · ölçek piksel boyutunda yüklenen fontla keskin çizilir.
// ══════════════════════════════════════════════════════════════════════════════
namespace UIRenderer {

// Arayüz nesnesi yoksa hiçbir şey yapmaz. Çizim varsa true.
bool render(entt::registry& reg, int width, int height);

}  // namespace UIRenderer
