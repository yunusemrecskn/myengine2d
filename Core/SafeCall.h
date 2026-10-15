#pragma once
#include "Core/Log.h"
#include <exception>
#include <utility>

// ══════════════════════════════════════════════════════════════════════════════
//  safeCall — oyun kodunun geri çağrısını istisnaya karşı korur
//
//  Zamanlayıcı, tween, olay ve sinyal dinleyicileri script'lerin yazdığı
//  kodlardır. İçlerinden kaçan bir istisna (ör. vector::at) ana döngüye
//  ulaşırsa editör kaydedilmemiş işle birlikte kapanırdı. Hata konsola yazılır,
//  oyun bir sonraki geri çağrıyla sürer — script'in onUpdate'i gibi.
// ══════════════════════════════════════════════════════════════════════════════
template <typename Fn, typename... Args>
inline bool safeCall(const char* what, Fn&& fn, Args&&... args) {
    try {
        std::forward<Fn>(fn)(std::forward<Args>(args)...);
        return true;
    } catch (const std::exception& ex) {
        LOG_ERROR(what << " hata verdi: " << ex.what());
    } catch (...) {
        LOG_ERROR(what << " hata verdi (bilinmeyen istisna)");
    }
    return false;
}
