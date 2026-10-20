#pragma once
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  TranslationTablePanel — çeviri tablosu düzenleyicisi (C2.10b)
//
//  translations.csv gibi bir CSV ızgara olarak düzenlenir: ilk sütun anahtar,
//  diğerleri diller (ilk satır dil kodları). Boş çeviri hücreleri vurgulanır,
//  her dilin eksik sayısı altta görünür; satır ve dil eklenir, satır silinir.
//  Kaydet CSV'yi yazar (gereken hücreler tırnaklı); editör çeviri dosyalarını
//  izlediği için sahnedeki yazılar hemen yenilenir.
// ══════════════════════════════════════════════════════════════════════════════
class TranslationTablePanel {
public:
    bool open(const std::string& path, std::string* error = nullptr);
    void draw();
    bool isOpen() const { return m_open; }
    bool dirty() const { return m_dirty; }
    const std::string& path() const { return m_path; }
    bool save();

private:
    void addLanguage();

    std::string m_path;
    std::vector<std::vector<std::string>> m_rows;   // [0] = başlık
    bool m_open = false;
    bool m_dirty = false;
    bool m_focus = false;
    bool m_askClose = false;
    char m_filter[64] = {};
    char m_language[16] = {};
    std::string m_message;
    bool m_messageError = false;
};
