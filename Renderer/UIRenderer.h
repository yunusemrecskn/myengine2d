#pragma once
#include <entt/entt.hpp>

// ══════════════════════════════════════════════════════════════════════════════
//  UIRenderer — arayüzü (ECS/UIComponents.h) hedefin piksel uzayında çizer
//
//  SceneRenderer sahnenin ve ekran efektlerinin ÜSTÜNE çağırır. Önce UI::layout
//  hedefin boyutuyla yapılır; sonra nesneler ağaç sırasıyla çizilir (sonraki
//  üstte). Kutular yuvarlak köşeli ve kenarı yumuşatılmış üçgen ağlarıdır;
//  yazı, fontSize · ölçek piksel boyutunda yüklenen fontla keskin çizilir.
// ══════════════════════════════════════════════════════════════════════════════
namespace UIRenderer {

// Arayüz nesnesi yoksa hiçbir şey yapmaz. Çizim varsa true.
// excludeTexture: bu dokuyu gösteren resimler atlanır (alt görüntü kendini çizmesin).
bool render(entt::registry& reg, int width, int height, unsigned int excludeTexture = 0);

}  // namespace UIRenderer
