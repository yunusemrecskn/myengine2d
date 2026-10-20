#pragma once
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  ThemeEditorPanel — "Tema Renkleri": özel temanın düzenleyicisi (C2.10c)
//
//  Özel tema (EditorTheme::Id::Custom) bir hazır temadan başlar; zemin, yazı,
//  vurgu ve sahne degradesi renkleri burada değişir ve anında uygulanır.
//  Türetilen tonlar (alan zemini, kenar) temaların ortak kuralıyla hesaplanır.
//  Renkler editör ayar klasöründeki custom_theme.json'a yazılır.
// ══════════════════════════════════════════════════════════════════════════════
class ThemeEditorPanel {
public:
    // preset: "Bu temadan başla" listesinde seçili gelecek hazır tema (sırası).
    void open(int preset = -1) {
        m_open = true;
        m_focus = true;
        if (preset >= 0) m_preset = preset;
    }
    bool isOpen() const { return m_open; }
    // Bir renk değiştiyse true (çağıran temayı uygular ve dosyaya yazar).
    bool draw();

    static std::string toJson();                     // EditorTheme::g_customBase
    static bool fromJson(const std::string& text);   // dosyadan g_customBase

private:
    bool m_open = false;
    bool m_focus = false;
    int  m_preset = 0;
};
