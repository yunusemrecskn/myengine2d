#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  ProjectManager — projeler: şablondan oluşturma, son projeler, açılış ekranı
//
//  Kullanıcının oyunları motorun içinde değil, kendi seçtiği klasörlerdedir
//  (varsayılan: Belgeler/MyEngine Projeleri). Motor güncellendiğinde ya da
//  silindiğinde projeler etkilenmez. Şablonlar motor verisindedir
//  (templates/<ad>/template.json) ve salt okunurdur: yeni proje şablonun
//  kopyasıdır.
//
//  ProjectManagerPanel, açık proje yokken editörün yerine çizilen tam ekran
//  açılış ekranıdır (Dosya > Proje Yöneticisi ile de açılır).
// ══════════════════════════════════════════════════════════════════════════════
namespace ProjectTemplates {

struct Template {
    std::string id;            // klasör adı (templates/<id>)
    std::string name;          // "Platform oyunu"
    std::string description;
    std::string icon;          // "play", "box" ...
    std::filesystem::path dir;
    int order = 100;
};

// engineDataDirectory()/templates altındaki şablonlar (order'a göre sıralı).
std::vector<Template> list();
std::vector<Template> list(const std::filesystem::path& templatesDir);

// Proje adı geçerli mi? Geçerliyse boş, değilse kullanıcıya gösterilecek neden.
std::string validateName(const std::string& name);

// Şablonu parentDir/name klasörüne kopyalar ve project.json'u bu projeye göre
// yazar (ad, sürüm, oyun kimliği). Hedef klasör varsa ve boş değilse reddeder.
bool create(const Template& tpl, const std::filesystem::path& parentDir,
            const std::string& name, std::filesystem::path& outRoot, std::string& error);

// Varsayılan proje klasörü: Belgeler/MyEngine Projeleri.
std::filesystem::path defaultLocation();

} // namespace ProjectTemplates

struct RecentProject {
    std::string path;          // mutlak
    std::string name;
    long long   lastOpened = 0;   // Unix saniyesi
};

class RecentProjects {
public:
    static constexpr size_t kMax = 16;

    // file boşsa kalıcılık kapalıdır (MYENGINE_EDITOR_NO_PERSIST).
    void setFile(std::filesystem::path file) { m_file = std::move(file); }
    void load();
    void save() const;
    // Listenin başına taşır (yoksa ekler) ve kaydeder.
    void touch(const std::string& path, const std::string& name);
    void remove(const std::string& path);
    const std::vector<RecentProject>& items() const { return m_items; }

private:
    std::filesystem::path      m_file;
    std::vector<RecentProject> m_items;
};

class ProjectManagerPanel {
public:
    void init(const std::filesystem::path& recentFile);

    // Ana pencerenin tamamına çizer. canClose: açık bir proje var (editöre dön).
    void draw(bool canClose);

    // Projeyi açar; başarısızsa false ve error. (EditorApp bağlar.)
    std::function<bool(const std::string& root, std::string& error)> onOpen;
    std::function<void()> onClose;
    // Şablondan yeni proje oluşturuldu (açılmadan önce; güvenilir sayılır).
    std::function<void(const std::string& root)> onCreated;

    RecentProjects& recent() { return m_recent; }
    void setMessage(const std::string& text, bool error) { m_message = text; m_messageError = error; }
    // Güncelleme bildirimi (boşsa gösterilmez).
    std::string updateText;
    std::function<void()> onUpdateClicked;

private:
    void drawHeader(float width, bool canClose);
    void drawNewProject(float width, float height);
    void drawRecent(float width, float height);
    void openRoot(const std::string& root);

    RecentProjects m_recent;
    std::vector<ProjectTemplates::Template> m_templates;
    int  m_template = 0;
    char m_name[128] = "Yeni Oyunum";
    char m_location[512] = "";
    std::string m_message;
    bool m_messageError = false;
};
