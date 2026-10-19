#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

// Proje içerik tarayıcısı. Kökün dışına çıkmaya izin vermez; motorun kaynak ve
// derleme dizinlerini göstermez. Klasör oluşturma ve dışarıdan dosya kopyalama
// işlemleri doğrudan panelden yapılır.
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
    std::function<void(const std::string&)> onImportTilemap;
    std::function<void(const std::string&)> onInstantiatePrefab;
    std::function<void(const std::string&)> onSpawnSprite;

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
};
