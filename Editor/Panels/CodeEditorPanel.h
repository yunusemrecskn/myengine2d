#pragma once
#include "Editor/UI/CodeTheme.h"
#include "Editor/Tools/CodeCompletion.h"
#include "Editor/Tools/TextSearch.h"
#include <atomic>
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>
#include <functional>
#include <mutex>
#include <thread>

struct ImGuiInputTextCallbackData;
struct ImVec2;

// ══════════════════════════════════════════════════════════════════════════════
//  CodeEditorPanel — Basit metin/kod editörü (Scripts/*.h, .json, .glsl ...)
//
//  • Dosyayı diskten açar, sekmelerde düzenlenebilir; Ctrl+S → diske yazar.
//  • Kaydedince onAfterSave(path) tetiklenir (editör sahneyi tazeleyebilir).
//  • anyDirty() → kaydedilmemiş değişiklik var mı (çıkış onayı için).
//
//  • Hata işaretleri: C++ dosyası yazılırken (kısa bir duraklamadan sonra)
//    arka planda derleyiciyle denetlenir; kaydetmek gerekmez. Hatalı satır
//    boyanır, hatalı yerin altı dalgalı çizilir, ileti satır sonunda ve fare
//    üzerine gelince görünür; alt şeritteki sayaç hatadan hataya götürür (F8).
//    Kaydedince yapılan derlemenin sonuçları da aynı işaretlere yansır.
//
//  Script'i derleyip yeniden yükleyen ScriptHotReload'dur (kaydedince).
// ══════════════════════════════════════════════════════════════════════════════
struct CodeDiagnostic {
    int  line = 0;          // 1 tabanlı
    int  column = 0;        // 1 tabanlı; 0: satırın tamamı
    bool error = true;      // false: uyarı
    std::string message;
};

class CodeEditorPanel {
public:
    ~CodeEditorPanel();

    void openFile(const std::string& path);
    // Dosyayı açar ve imleci satıra/sütuna götürür (Konsol, hata listesi).
    void openFileAt(const std::string& path, int line, int column = 0);

    // Kaydedilmemiş metni denetleyen işlev; arka plan iş parçacığında çağrılır.
    // false: denetlenemedi (derleyici yok vb.), işaretler değişmez. Proje
    // değişince yeniden verilir; açık C++ dosyaları yeniden denetlenir.
    using SyntaxChecker = std::function<bool(const std::string& path, const std::string& text,
                                             std::vector<CodeDiagnostic>& out)>;
    void setSyntaxChecker(SyntaxChecker checker);
    // Derlemenin bulduğu hatalar (kaydedilmiş metin): yalnız kaydedilmemiş
    // değişikliği olmayan açık dosyaya uygulanır.
    void setFileDiagnostics(const std::string& path, std::vector<CodeDiagnostic> diagnostics);
    bool isOpen(const std::string& path) const { return findDocNormalized(path) >= 0; }
    std::vector<std::string> openPaths() const;
    // open verilirse pencere başlığında kapatma çarpısı çıkar ve kapatınca
    // *open false olur (Konsol/Profiler panelleriyle aynı davranış).
    void draw(bool* open = nullptr);
    bool hasFocus() const { return m_focused; }
    // Bul çubuğunu verilen metinle açar ve ilk eşleşmeye gider (görsel doğrulama).
    void openFind(const char* text) {
        m_findOpen = true;
        std::snprintf(m_findText, sizeof(m_findText), "%s", text ? text : "");
        m_findStepPending = true;
    }
    bool saveActive();                  // false: disk yazma/değiştirme başarısız
    bool saveAll();                     // false: en az bir kirli dosya kaydedilemedi
    bool closeAll();                    // yalnız tüm belgeler temizse kapatır

    bool anyDirty() const;              // kaydedilmemiş dosya var mı?
    std::vector<std::string> dirtyList() const;

    // Varlık taşındı (C2.5): belgenin yolu yeni yere geçer (remap boşsa
    // değişmez); kaydedilmemiş belgede ya da diskte güncellenmiş belgede
    // eski başvurular rewrite ile düzeltilir.
    void applyAssetMove(const std::function<std::string(const std::string&)>& remap,
                        const std::function<int(std::string&)>& rewrite,
                        const std::function<bool(const std::string&)>& rewrittenOnDisk);
    // Silinen dosyalar: kaydedilmemiş belgesi olan silinmemeli; closeWhere kapatır.
    bool anyDirtyWhere(const std::function<bool(const std::string&)>& match) const;
    void closeWhere(const std::function<bool(const std::string&)>& match);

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

        // Hata işaretleri
        std::vector<CodeDiagnostic> diagnostics;
        bool          diagnosticsStale = false;   // metin denetimden sonra değişti
        bool          checked = false;            // en az bir kez denetlendi
        bool          checkUnavailable = false;   // denetleyici çalışamadı
        bool          checkWanted = false;
        double        lastEdit = 0.0;             // ImGui::GetTime()
        std::uint64_t textVersion = 0;
        int           jumpLine = 0, jumpColumn = 0, jumpFrames = 0;
        int           jumpSelect = 0;              // atlanınca seçilecek bayt sayısı (Bul)
        int           diagnosticCursor = -1;      // F8 / sayaç: son gidilen hata

        // Kod tamamlama: kabul edilen öneri InputText'in kendi geri çağrısında
        // (CallbackAlways) yazılır; liste gezilirken ok tuşlarının oynattığı
        // imleç aynı yerde geri konur.
        bool          hasPendingInsert = false;
        std::string   pendingInsert;
        std::size_t   pendingReplaceStart = 0;
        int           pendingCursorBack = 0;
        bool          insertedByCompletion = false;   // bu karenin değişikliği öneriden
        int           restoreCursor = -1;
        std::size_t   prevTextSize = 0;
    };

    // Açık öneri listesi (aynı anda tek belgede).
    struct CompletionState {
        bool          open = false;
        std::uint64_t docUid = 0;
        std::size_t   replaceStart = 0;
        std::size_t   anchorCursor = 0;   // listenin hesaplandığı imleç
        std::vector<CodeCompletion::Item> items;
        int           selected = 0;
        int           first = 0;          // görünen ilk satır
    };
    CompletionState m_completion;
    void closeCompletion() { m_completion.open = false; m_completion.items.clear(); }
    // Öneriler yeniden hesaplanır; yoksa liste kapanır.
    void refreshCompletion(Doc& d, bool explicitRequest);
    void drawCompletionPopup(const Doc& d, const ImVec2& at);

    int findDoc(const std::string& path) const;
    int findDocNormalized(const std::string& path) const;
    static bool checkable(const Doc& d);
    void pumpChecks();
    void jumpToDiagnostic(Doc& d, int direction);
    int findDocByUid(std::uint64_t uid) const;
    void eraseDoc(int index);
    bool saveDoc(Doc& d);
    void drawDocument(Doc& d, float reserveBottom);
    void drawDiagnosticsBar(Doc& d);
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
    std::uint64_t m_selectTabUid = 0;   // bir sonraki karede seçilecek sekme
    bool m_focused = false;
    std::string m_error;

    // Bul / değiştir / satıra git (C2.4): Ctrl/⌘+F, Ctrl/⌘+G; Enter sonraki,
    // Shift+Enter önceki, F3. Eşleşmeler kodun üstünde vurgulanır.
    bool m_findOpen = false, m_findFocus = false, m_findRefocus = false, m_replaceOpen = false;
    bool m_findCase = false, m_findWord = false;
    char m_findText[256] = "";
    char m_replaceText[256] = "";
    std::vector<TextSearch::Match> m_findMatches;
    std::string m_findKey;          // eşleşmelerin hesaplandığı belge+sürüm+arama
    int  m_findCurrent = -1;
    bool m_gotoOpen = false;
    char m_gotoText[16] = "";
    bool m_findStepPending = false;
    void refreshFind(Doc& d);
    void findStep(Doc& d, bool forward);
    void drawFindBar(Doc& d);
    CodeTheme::Id m_theme = CodeTheme::Id::OneDark;
    std::string   m_fontName;

    // Yazarken denetim: aynı anda tek iş (önce etkin belge).
    struct CheckJob {
        std::uint64_t uid = 0, version = 0, generation = 0;
        bool ok = false;
        std::vector<CodeDiagnostic> diagnostics;
    };
    SyntaxChecker     m_checker;
    std::uint64_t     m_checkerGeneration = 0;   // proje değişince eski sonuçlar atılır
    std::thread       m_checkThread;
    std::atomic<bool> m_checkDone{ false };
    bool              m_checkRunning = false;
    std::uint64_t     m_checkingUid = 0;
    std::mutex        m_checkMutex;
    CheckJob          m_checkResult;
};
