#pragma once

#include "Editor/Tools/AssetRefactor.h"
#include <filesystem>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

// Proje içerik tarayıcısı. Kökün dışına çıkmaya izin vermez; motorun kaynak ve
// derleme dizinlerini göstermez. Klasör oluşturma, dışarıdan dosya kopyalama,
// yeniden adlandırma, taşıma (klasöre sürükle) ve silme (Çöp Sepeti'ne)
// doğrudan panelden yapılır; taşımada başvurular güncellenir (AssetRefactor).
class AssetPanel {
public:
    // JSON dosyası bir sahne mi ("entities" dizisi olan nesne)? project.json,
    // input.json ve oyunun veri dosyaları değildir. Değişiklik zamanıyla önbellekli.
    static bool isSceneFile(const std::string& path);
    struct Entry {
        std::filesystem::path path;
        std::string name;
        std::string extension;
        bool directory = false;
        bool prefab = false;
        bool scene = false;   // "entities" dizisi olan JSON (sahne); değilse veri dosyası
    };

    void setRoot(const std::string& root);
    std::string getRoot() const { return m_root.string(); }
    void goHome();
    void refresh();
    void chooseProjectRoot();
    void chooseFileToImport();
    void beginCreateFolder();

    // Eski proje yerleşimi motor ve oyun içeriğini aynı kökte tutuyorsa kökte
    // gizlenecek motor girişleri buradan genişletilebilir. Bunları gösterecek
    // bir UI anahtarı bilerek yoktur.
    void setHiddenRootEntries(std::vector<std::string> names);
    void setHiddenRootFilterAnchor(const std::string& root);

    std::function<void(const std::string&)> onRootChanged;
    // false dönerse (örn. kaydedilmemiş belge varken) kök değiştirilmez.
    std::function<bool(const std::string&)> onRootChangeRequested;
    std::function<void(const std::string&)> onOpenScene;
    std::function<void(const std::string&)> onOpenText;
    std::function<void(const std::string&)> onOpenTable;   // CSV → çeviri tablosu düzenleyicisi
    std::function<void(const std::string&)> onImportTilemap;
    std::function<void(const std::string&)> onInstantiatePrefab;
    std::function<void(const std::string&)> onSpawnSprite;
    std::function<void(const std::string&)> onSliceSheet;   // sprite sayfası dilimleyici (C3.4)
    // Taşıma / silme öncesi: false dönerse yapılmaz, reason durum satırına yazılır
    // (oyun çalışıyor, dosya açık sahne...).
    std::function<bool(const std::filesystem::path& path, bool deleting, std::string& reason)> canModify;
    // Taşındı / yeniden adlandırıldı: açık sahneler ve belgeler yeni yollara geçer.
    std::function<void(const AssetRefactor::Move&, const AssetRefactor::Result&, bool referencesUpdated)> onMoved;
    std::function<void(const std::filesystem::path& path, bool directory)> onDeleted;

    // open verilirse pencere başlığında kapatma çarpısı çıkar ve kapatınca
    // *open false olur (tüm paneller aynı davranır).
    void draw(bool* open = nullptr);

public:
    // Panelin alt satırındaki durum mesajı.
    void setStatus(std::string message, bool error = false);

    // Dışarıdan (Finder/Gezgin'den pencereye sürüklenen) dosyayı açık klasöre
    // kopyalar. Hemen eklendiyse projedeki yolu döner; üzerine yazma onayı
    // beklenirse ya da eklenemediyse boş.
    std::string importExternalFile(const std::filesystem::path& source);
    // Dosyanın klasörüne gider ve onu seçili gösterir (Hızlı Aç, C2.4).
    bool reveal(const std::filesystem::path& file);
    // Seçili öğe için yeniden adlandırma / silme penceresi (F2, Delete).
    void beginRename();
    void beginDelete();
    // from'u to'ya taşır / yeniden adlandırır (mutlak yollar); onMoved çağrılır.
    bool moveAsset(const std::filesystem::path& from, const std::filesystem::path& to, bool updateReferences);
    bool hasFocus() const { return m_focused; }
    bool hasSelection() const { return !m_selected.empty(); }

private:
    bool setRootPath(const std::filesystem::path& root, bool notify);
    bool navigateTo(const std::filesystem::path& directory);
    bool isInsideRoot(const std::filesystem::path& path) const;
    bool isHidden(const std::filesystem::directory_entry& entry) const;
    void rebuildCache();
    void drawToolbar();
    void drawBreadcrumbs();
    void drawEntries();
    void drawPopups();
    void beginCreateFile(int kind);
    bool createPendingFile();
    void openEntry(const Entry& entry);
    bool requestImport(const std::filesystem::path& source);
    bool finishImport(bool overwrite);
    std::string relative(const std::filesystem::path& path) const;   // köke göreli, '/' ayraçlı
    bool moveInto(const std::filesystem::path& source, const std::filesystem::path& directory);
    bool acceptMoveDrop(const std::filesystem::path& directory);   // sürükle-bırak hedefi
    void drawRenamePopup();
    void drawDeletePopup();
    void drawDetails(float height);   // seçili dosyanın bilgi şeridi

    std::filesystem::path m_root;
    std::filesystem::path m_current;
    std::vector<Entry> m_entries;
    std::unordered_set<std::string> m_hiddenRoot;
    // Motor kaynaklarıyla oyun örneğinin aynı dizinde bulunduğu eski kök.
    // Kara liste yalnız bu kökte geçerlidir; harici projelerin Assets/Core
    // gibi meşru klasörleri hiçbir zaman yanlışlıkla saklanmaz.
    std::filesystem::path m_hiddenRootAnchor;
    std::string m_selected;
    std::string m_filter;
    std::string m_status;
    bool m_statusError = false;
    bool m_cacheDirty = true;
    bool m_focused = false;

    bool m_openNewFolder = false;
    bool m_openCreateMenu = false;
    bool m_openNewFile = false;
    bool m_openPathImport = false;
    bool m_openPathProject = false;
    bool m_openOverwrite = false;
    char m_newFolderName[128]{};
    char m_newFileName[128]{};
    int  m_newFileKind = 0;
    char m_pathBuffer[1024]{};
    std::filesystem::path m_pendingImport;

    // Yeniden adlandırma / silme penceresi
    bool m_openRename = false;
    bool m_openDelete = false;
    std::filesystem::path m_opPath;
    bool m_opDirectory = false;
    char m_renameBuffer[256]{};
    bool m_updateReferences = true;
    std::vector<AssetRefactor::FileRefs> m_opRefs;
    std::vector<std::string> m_opSidecars;
};
