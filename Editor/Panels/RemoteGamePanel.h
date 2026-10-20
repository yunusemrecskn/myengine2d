#pragma once
#include "nlohmann/json.hpp"
#include <functional>
#include <string>
#include <unordered_map>

class DebugClient;

// ══════════════════════════════════════════════════════════════════════════════
//  RemoteGamePanel — "Canlı Oyun": ayrı pencerede çalışan oyunun hata ayıklayıcısı (C2.8)
//
//  Bağlı oyunun sahne ağacı (solda) ve seçilen nesnenin bileşenleri (sağda,
//  düzenlenebilir: değer anında oyuna yazılır), FPS/çizim/sistem süreleri,
//  duraklat/devam ve "Hata ayıklayıcıyı iliştir" (lldb / Visual Studio).
//  Oyunun günlüğü Konsol'a "[oyun]" önekiyle akar.
// ══════════════════════════════════════════════════════════════════════════════
class RemoteGamePanel {
public:
    void draw(DebugClient& client, bool* open);

    std::function<void()> onStart;              // "Ayrı pencerede oyna"
    std::function<void(long long pid)> onAttach;  // hata ayıklayıcıyı iliştir

private:
    void drawTree(DebugClient& client);
    void drawInspector(DebugClient& client);
    // Değer düzenlendiyse true (dizgiler odaktan çıkınca).
    bool editValue(const std::string& field, nlohmann::json& value, bool editable);

    char m_filter[64]{};
    bool m_showSystems = false;
    std::unordered_map<std::string, bool> m_open;   // bileşen kartı açık mı
};
