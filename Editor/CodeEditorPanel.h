#pragma once
#include "Editor/CodeTheme.h"
#include <cstdint>
#include <string>
#include <vector>
#include <functional>

struct ImGuiInputTextCallbackData;

// ══════════════════════════════════════════════════════════════════════════════
//  CodeEditorPanel — Basit metin/kod editörü (Scripts/*.h, .json, .glsl ...)
//
//  • Dosyayı diskten açar, sekmelerde düzenlenebilir; Ctrl+S → diske yazar.
//  • Kaydedince onAfterSave(path) tetiklenir (editör sahneyi tazeleyebilir).
//  • anyDirty() → kaydedilmemiş değişiklik var mı (çıkış onayı için).
//
//  Panel script'i DERLEYİP çalıştırmaz; C++ derlemesi ayrı bir adımdır.
//  Akış: editörde yaz → kaydet → motoru MyEngine.command ile yeniden başlat
//  (başlatıcı derlemeyi kendisi yapar). Gerçek motorların akışı da budur.
// ══════════════════════════════════════════════════════════════════════════════
class CodeEditorPanel {
public:
    void openFile(const std::string& path);
    // open verilirse pencere başlığında kapatma çarpısı çıkar ve kapatınca
    // *open false olur (Konsol/Profiler panelleriyle aynı davranış).
    void draw(bool* open = nullptr);
    bool hasFocus() const { return m_focused; }
    bool saveActive();                  // false: disk yazma/değiştirme başarısız
    bool saveAll();                     // false: en az bir kirli dosya kaydedilemedi
    bool closeAll();                    // yalnız tüm belgeler temizse kapatır

    bool anyDirty() const;              // kaydedilmemiş dosya var mı?
    std::vector<std::string> dirtyList() const;

    // Bir dosya kaydedildiğinde çağrılır (yol). Editör sahneyi tazelemek için bağlar.
    std::function<void(const std::string&)> onAfterSave;

    // ── Görünüm ─────────────────────────────────────────────────────────
    //  Kod renk şeması ve font seçimi panelin kendi içinde yapılır; EditorApp
    //  yalnız değerleri tercihlere yazar/okur.
    CodeTheme::Id theme() const { return m_theme; }
    void setTheme(CodeTheme::Id t) { m_theme = t; }
    const std::string& fontName() const { return m_fontName; }
    void setFontName(std::string name) { m_fontName = std::move(name); }

    // Kullanıcı listeden başka bir font ya da punto seçtiğinde çağrılır. Font
    // atlası kare ORTASINDA değiştirilemediği için EditorApp isteği kuyruğa
    // alıp bir sonraki karenin başında uygular.
    std::function<void(int catalogIndex)> onFontSelected;
    std::function<void(float size)> onFontSizeSelected;

private:
    enum class Language {
        PlainText,
        Cpp,
        Glsl,
        Metal,
        Json,
    };

    enum class TokenKind {
        Keyword,
        Type,
        String,
        Number,
        Comment,
        Preprocessor,
        Property,
    };

    struct Token {
        std::size_t begin = 0;
        std::size_t end = 0;
        TokenKind kind = TokenKind::Keyword;
    };

    struct Line {
        std::size_t begin = 0;
        std::size_t end = 0;
        std::size_t firstToken = 0;
        std::size_t tokenCount = 0;
    };

    struct Doc {
        std::uint64_t uid = 0;       // vector sırası değişse de ImGui kimliği sabit
        std::string path;
        std::string title;
        std::string text;       // std::string: ImGui resize callback ile büyür (duraksama yok)
        bool dirty = false;
        Language language = Language::PlainText;
        std::vector<Line> lines;
        std::vector<Token> tokens;
        std::size_t cursorByte = 0;
        bool syntaxDirty = true;
        bool rejectedEdit = false;
        std::string editError;
    };

    int findDoc(const std::string& path) const;
    int findDocByUid(std::uint64_t uid) const;
    void eraseDoc(int index);
    bool saveDoc(Doc& d);
    void drawDocument(Doc& d);
    void drawAppearanceMenu();
    void reportError(const std::string& message);

    static Language languageForPath(const std::string& path);
    static const char* languageName(Language language);
    static bool validateText(const char* data, std::size_t size,
                             std::string& error);
    static void rebuildSyntax(Doc& d);
    static int inputCallback(ImGuiInputTextCallbackData* data);

    std::vector<Doc> m_docs;
    int  m_active = -1;
    std::uint64_t m_nextDocUid = 1;
    std::uint64_t m_pendingCloseUid = 0;
    bool m_openCloseConfirmation = false;
    bool m_focused = false;
    std::string m_error;
    CodeTheme::Id m_theme = CodeTheme::Id::OneDark;
    std::string   m_fontName;
};
