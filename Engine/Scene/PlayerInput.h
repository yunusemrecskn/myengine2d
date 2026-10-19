#pragma once
#include <filesystem>

class SessionScope;

// ══════════════════════════════════════════════════════════════════════════════
//  PlayerInput — oyuncunun tuş ayarları, kendiliğinden kalıcı (C1.11)
//
//  Oyun başlarken o anki bağlamalar (projenin input.json'u + varsayılanlar)
//  InputMap'in varsayılanı olur; oyuncunun önceki oyunda değiştirdikleri
//  kayıt klasöründeki player.input.json'dan üstüne uygulanır. Oyun
//  InputMap::rebind / resetToDefaults ile değiştirdikçe flush (her kare sonu)
//  yalnız varsayılandan farklı eylemleri yazar; fark kalmayınca dosya silinir.
//  Kayıt klasörü yoksa (editör, oynamıyorken) hiçbir şey yapmaz.
// ══════════════════════════════════════════════════════════════════════════════
namespace PlayerInput {

std::filesystem::path file();   // kayıt klasörü ayarlı değilse boş
void begin();
void flush();
// Editörün Oynat'ı: oturum başında begin, bitince flush ve bırakma.
SessionScope beginSession();

} // namespace PlayerInput
