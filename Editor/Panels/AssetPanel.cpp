#include "Editor/Panels/AssetPanel.h"
#include "Assets/AssetManager.h"
#include "Assets/AssetMeta.h"
#include "Editor/Content/AssetTypes.h"
#include "Editor/Content/ScriptTemplates.h"
#include "Renderer/ShaderCompiler.h"
#include "Editor/UI/EditorTheme.h"
#include "Editor/UI/EditorWidgets.h"
#include "Editor/Tools/NativeFileDialog.h"

#include <imgui.h>
#include "nlohmann/json.hpp"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <system_error>
#include <unordered_map>
#include <unordered_set>

namespace fs = std::filesystem;

namespace {

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

bool hasSuffix(const std::string& value, const char* suffix) {
    const std::size_t length = std::strlen(suffix);
    return value.size() >= length &&
           value.compare(value.size() - length, length, suffix) == 0;
}

bool isEditableText(const std::string& extension) { return AssetTypes::isText(extension); }

// Oyun scripti = kullanıcının yazdığı C++ kaynağı. Scripts/ altındaki her
// .cpp motor tarafından otomatik derlenip kaydedilir.
bool isGameScript(const std::string& extension) { return AssetTypes::isScriptSource(extension); }
bool isCppHeader(const std::string& extension) { return AssetTypes::isScriptHeader(extension); }
bool isImage(const std::string& extension) { return AssetTypes::isImage(extension); }
bool isAudio(const std::string& extension) { return AssetTypes::isAudio(extension); }

// JSON dosyası bir sahne mi ("entities" dizisi olan nesne)? project.json,
// input.json ve oyunun kendi veri dosyaları sahne değildir: onlar metin
// olarak açılır. Sonuç değişiklik zamanıyla önbellektedir.
bool isSceneJson(const fs::path& path) {
    struct Cached { fs::file_time_type stamp{}; bool scene = false; };
    static std::unordered_map<std::string, Cached> cache;
    std::error_code ec;
    const auto stamp = fs::last_write_time(path, ec);
    const std::string key = path.u8string();
    if (const auto it = cache.find(key); it != cache.end() && !ec && it->second.stamp == stamp)
        return it->second.scene;
    bool scene = false;
    const std::string name = lower(path.filename().u8string());
    if (name != "project.json" && name != "input.json" && name != "game_boot.json" &&
        fs::file_size(path, ec) < 32u * 1024u * 1024u && !ec) {
        std::ifstream in(path, std::ios::binary);
        try {
            const nlohmann::json j = nlohmann::json::parse(in);
            const auto it = j.find("entities");
            scene = j.is_object() && it != j.end() && it->is_array();
        } catch (...) {
            scene = false;
        }
    }
    cache[key] = { stamp, scene };
    return scene;
}

const char* kindLabel(const AssetPanel::Entry& entry) {
    if (entry.directory) return "klasör";
    if (entry.prefab) return "prefab";
    if (entry.extension == ".tmj" || entry.extension == ".tsj") return "tilemap";
    if (entry.name == "project.json") return "proje ayarı";
    if (entry.name == "input.json") return "girdi haritası";
    if (entry.extension == ".json") return entry.scene ? "sahne" : "veri (JSON)";
    if (entry.extension == ".csv") return "tablo (CSV)";
    if (isImage(entry.extension)) return "görsel";
    if (isAudio(entry.extension)) return "ses";
    if (AssetTypes::isFont(entry.extension)) return "font";
    if (isGameScript(entry.extension)) return "script";
    if (isCppHeader(entry.extension)) return "başlık";
    if (AssetTypes::isShader(entry.extension)) return "shader";
    if (isEditableText(entry.extension)) return "metin";
    return "dosya";
}

EditorUI::Icon entryIcon(const AssetPanel::Entry& entry) {
    if (entry.directory) return EditorUI::Icon::Folder;
    if (entry.prefab) return EditorUI::Icon::Copy;
    if (entry.extension == ".tmj" || entry.extension == ".tsj")
        return EditorUI::Icon::Grid;
    if (entry.extension == ".json") return entry.scene ? EditorUI::Icon::Monitor : EditorUI::Icon::File;
    if (isImage(entry.extension)) return EditorUI::Icon::Box;
    if (isAudio(entry.extension)) return EditorUI::Icon::Sound;
    if (AssetTypes::isFont(entry.extension)) return EditorUI::Icon::Text;
    if (isGameScript(entry.extension) || isCppHeader(entry.extension))
        return EditorUI::Icon::Code;
    if (entry.extension == ".shader") return EditorUI::Icon::Shader;
    return EditorUI::Icon::File;
}

// ── Oyun scripti şablonu ────────────────────────────────────────────────────
// Kullanıcı yalnız bir ad verir; sınıf adı, kayıt adı ve kaydın kendisi
// buradan üretilir. Motorun kaydına elle dokunmak GEREKMEZ.

// "Düşman Script" → "DusmanScript". Türkçe harfler ASCII karşılığına çevrilir,
// kalan geçersiz karakterler '_' olur; rakamla başlayan ad '_' ile öne alınır.
bool validFolderName(const std::string& name) {
    if (name.empty() || name == "." || name == "..") return false;
    if (name.front() == '.' || name.back() == '.' || name.back() == ' ')
        return false;
    if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos)
        return false;
    if (name.find_first_of("<>:\"|?*") != std::string::npos) return false;
    const std::string folded = lower(name);
    static const std::unordered_set<std::string> hiddenAfterCreation = {
        "build", "bin", "obj", "out", "debug", "release", "x64",
        "cmakefiles", "node_modules", "__pycache__",
    };
    if (hiddenAfterCreation.count(folded)) return false;
    static const std::unordered_set<std::string> windowsReserved = {
        "con", "prn", "aux", "nul", "com1", "com2", "com3", "com4",
        "com5", "com6", "com7", "com8", "com9", "lpt1", "lpt2", "lpt3",
        "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9",
    };
    const std::size_t dot = folded.find('.');
    const std::string base = folded.substr(0, dot);
    return windowsReserved.count(base) == 0;
}

} // namespace

bool AssetPanel::isSceneFile(const std::string& path) { return isSceneJson(fs::u8path(path)); }

void AssetPanel::setStatus(std::string message, bool error) {
    m_status = std::move(message);
    m_statusError = error;
}

void AssetPanel::setRoot(const std::string& root) {
    setRootPath(root.empty() ? fs::path(".") : fs::path(root), true);
}

bool AssetPanel::setRootPath(const fs::path& requested, bool notify) {
    std::error_code ec;
    const fs::path absolute = fs::absolute(requested, ec);
    const fs::path resolved = ec ? fs::path{} : fs::weakly_canonical(absolute, ec);
    if (ec || resolved.empty() || !fs::is_directory(resolved, ec)) {
        setStatus("Proje klasörü bulunamadı: " + requested.string(), true);
        return false;
    }
    if (notify && !m_root.empty() && resolved != m_root &&
        onRootChangeRequested && !onRootChangeRequested(resolved.string())) {
        // Nedeni geri çağrı yazar (kaydedilmemiş değişiklik, proje değil...).
        return false;
    }
    if (m_hiddenRootAnchor.empty() && !m_hiddenRoot.empty())
        m_hiddenRootAnchor = resolved;
    m_root = resolved;
    m_current = resolved;
    m_selected.clear();
    m_filter.clear();
    refresh();
    setStatus("Proje açıldı: " + m_root.filename().string());
    if (notify && onRootChanged) onRootChanged(m_root.string());
    return true;
}

void AssetPanel::setHiddenRootEntries(std::vector<std::string> names) {
    m_hiddenRoot.clear();
    for (std::string& name : names) m_hiddenRoot.insert(lower(std::move(name)));
    refresh();
}

void AssetPanel::setHiddenRootFilterAnchor(const std::string& root) {
    std::error_code ec;
    const fs::path absolute = fs::absolute(root, ec);
    const fs::path resolved = ec ? fs::path{} : fs::weakly_canonical(absolute, ec);
    if (!ec && !resolved.empty()) m_hiddenRootAnchor = resolved;
    refresh();
}

void AssetPanel::refresh() { m_cacheDirty = true; }

void AssetPanel::goHome() {
    if (!m_root.empty()) navigateTo(m_root);
}

void AssetPanel::chooseProjectRoot() {
    if (auto selected = NativeFileDialog::chooseFolder(
            "Oyun projesini aç", m_root)) {
        setRootPath(*selected, true);
    }
#if !defined(__APPLE__) && !defined(_WIN32)
    else {
        m_pathBuffer[0] = '\0';
        m_openPathProject = true;
    }
#endif
}

void AssetPanel::chooseFileToImport() {
    if (auto selected = NativeFileDialog::chooseFile(
            "Projeye dosya ekle", m_current)) {
        requestImport(*selected);
    }
#if !defined(__APPLE__) && !defined(_WIN32)
    else {
        m_pathBuffer[0] = '\0';
        m_openPathImport = true;
    }
#endif
}

void AssetPanel::beginCreateFolder() {
    m_newFolderName[0] = '\0';
    m_openNewFolder = true;
}

bool AssetPanel::isInsideRoot(const fs::path& requested) const {
    if (m_root.empty()) return false;
    std::error_code ec;
    const fs::path resolved = fs::weakly_canonical(requested, ec);
    if (ec || resolved.empty()) return false;
    if (resolved == m_root) return true;
    const fs::path relative = resolved.lexically_relative(m_root);
    // Farklı Windows sürücülerinde boş relative sonuç dönebilir; bu durum
    // proje içi sayılmaz.
    if (relative.empty() || relative.is_absolute()) return false;
    const auto first = relative.begin();
    return first != relative.end() && *first != "..";
}

bool AssetPanel::navigateTo(const fs::path& directory) {
    std::error_code ec;
    const fs::path resolved = fs::weakly_canonical(directory, ec);
    if (ec || !fs::is_directory(resolved, ec) || !isInsideRoot(resolved)) {
        setStatus("Bu klasör proje kökünün dışında.", true);
        return false;
    }
    m_current = resolved;
    m_selected.clear();
    refresh();
    return true;
}

bool AssetPanel::isHidden(const fs::directory_entry& entry) const {
    const std::string name = entry.path().filename().string();
    const std::string folded = lower(name);
    if (name.empty() || name.front() == '.') return true;

    std::error_code ec;
    const bool directory = entry.is_directory(ec);
    static const std::unordered_set<std::string> blockedDirectories = {
        "build", "bin", "obj", "out", "debug", "release", "x64",
        "cmakefiles", "vendor", "node_modules", "__pycache__", ".git",
    };
    if (directory && blockedDirectories.count(folded)) return true;
    if (m_current == m_root && m_root == m_hiddenRootAnchor &&
        m_hiddenRoot.count(folded)) return true;

    static const std::unordered_set<std::string> blockedExtensions = {
        ".o", ".obj", ".a", ".lib", ".dll", ".exe", ".dylib", ".so", ".pdb",
        ".ilk", ".exp", ".sln", ".vcxproj", ".filters", ".user", ".cmake",
        ".ninja", ".make", ".log", ".tmp", ".bak",
        ".meta",   // varlığın içe aktarma ayarı: dosyanın sağ tık menüsünden değişir
    };
    const std::string extension = lower(entry.path().extension().string());
    return !directory && blockedExtensions.count(extension) != 0;
}

void AssetPanel::rebuildCache() {
    m_cacheDirty = false;
    m_entries.clear();
    if (m_current.empty() || !isInsideRoot(m_current)) m_current = m_root;

    std::error_code ec;
    fs::directory_iterator iterator(m_current,
                                    fs::directory_options::skip_permission_denied,
                                    ec);
    if (ec) {
        setStatus("Klasör okunamadı: " + ec.message(), true);
        return;
    }

    for (const fs::directory_entry& item : iterator) {
        std::error_code itemEc;
        if (item.is_symlink(itemEc)) continue;
        const bool directory = item.is_directory(itemEc);
        if (!directory && !item.is_regular_file(itemEc)) continue;
        if (isHidden(item) || !isInsideRoot(item.path())) continue;

        Entry entry;
        entry.path = item.path();
        entry.name = item.path().filename().string();
        entry.directory = directory;
        entry.extension = directory ? std::string{} :
                          lower(item.path().extension().string());
        entry.prefab = !directory && hasSuffix(lower(entry.name), ".prefab.json");
        entry.scene = !directory && !entry.prefab && entry.extension == ".json" &&
                      isSceneJson(entry.path);
        m_entries.push_back(std::move(entry));
    }

    std::sort(m_entries.begin(), m_entries.end(),
        [](const Entry& a, const Entry& b) {
            if (a.directory != b.directory) return a.directory > b.directory;
            return lower(a.name) < lower(b.name);
        });
}

// Tek satırlık başlık: [← ⌂ ⟳]  Proje > klasör > ...        [ara...] [+][⇩][📁]
// Panel darsa arama ve eylemler ikinci satıra iner; hiçbir şey kırpılmaz.
void AssetPanel::drawToolbar() {
    using EditorUI::Icon;
    using EditorUI::ToolButton;
    const ImVec2 BTN(28.f, 26.f);
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float rightEdge = ImGui::GetWindowContentRegionMax().x;

    const bool canGoUp = !m_current.empty() && m_current != m_root;
    if (ToolButton("project_back", Icon::Back, false, canGoUp, "Üst klasöre dön", BTN))
        navigateTo(m_current.parent_path());
    ImGui::SameLine();
    if (ToolButton("project_home", Icon::Home, false, true, "Proje köküne dön", BTN))
        goHome();
    ImGui::SameLine();
    if (ToolButton("project_refresh", Icon::Refresh, false, true,
                   "Dosya listesini yenile", BTN))
        refresh();
    ImGui::SameLine(0.f, 12.f);
    ImGui::AlignTextToFramePadding();
    drawBreadcrumbs();

    // Sağ grup: arama + üç eylem ikonu.
    const float searchW = 200.f;
    const float actionsW = BTN.x * 3.f + gap * 2.f;
    const float groupW = searchW + gap + actionsW;
    const float afterCrumbs = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x;
    if (rightEdge - afterCrumbs >= groupW + 24.f) {
        ImGui::SameLine();
        ImGui::SetCursorPosX(rightEdge - groupW);
        ImGui::SetNextItemWidth(searchW);
    } else {
        ImGui::SetNextItemWidth(std::max(60.f, rightEdge - ImGui::GetCursorPosX()
                                                   - actionsW - gap));
    }
    char filterBuffer[256]{};
    std::strncpy(filterBuffer, m_filter.c_str(), sizeof(filterBuffer) - 1);
    if (ImGui::InputTextWithHint("##project_filter", "Ara...",
                                 filterBuffer, sizeof(filterBuffer)))
        m_filter = filterBuffer;

    ImGui::SameLine();
    if (ToolButton("project_new", Icon::Plus, false, true,
                   "Yeni: klasör, metin, C++ dosyası, oyun scripti veya shader", BTN))
        m_openCreateMenu = true;
    ImGui::SameLine();
    if (ToolButton("project_import", Icon::Import, false, true,
                   "Dosya ekle\nBilgisayardan dosya seçip bu klasöre kopyalar", BTN))
        chooseFileToImport();
    ImGui::SameLine();
    if (ToolButton("project_open", Icon::Folder, false, true,
                   "Başka bir oyun proje klasörü aç", BTN))
        chooseProjectRoot();
}

void AssetPanel::drawBreadcrumbs() {
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(7.f, 4.f));
    if (ImGui::SmallButton("Proje")) goHome();

    std::error_code ec;
    const fs::path relative = fs::relative(m_current, m_root, ec);
    fs::path accumulated = m_root;
    if (!ec && relative != ".") {
        for (const fs::path& part : relative) {
            accumulated /= part;
            ImGui::SameLine(0.f, 5.f);
            ImGui::TextDisabled(">");
            ImGui::SameLine(0.f, 5.f);
            ImGui::PushID(accumulated.string().c_str());
            if (ImGui::SmallButton(part.string().c_str())) navigateTo(accumulated);
            ImGui::PopID();
        }
    }
    ImGui::PopStyleVar();
}

bool AssetPanel::reveal(const std::filesystem::path& file) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec) || !isInsideRoot(file)) return false;
    if (!navigateTo(file.parent_path())) return false;
    m_selected = file.string();
    return true;
}

void AssetPanel::openEntry(const Entry& entry) {
    if (entry.directory) {
        navigateTo(entry.path);
        return;
    }
    const std::string full = entry.path.string();
    // Prefab çift tıklamayla düzenlemek için açılır (Godot gibi); sahneye
    // koymak için sürüklenir ya da sağ tık > Sahneye örnekle.
    if (entry.prefab && onOpenScene) onOpenScene(full);
    else if (entry.extension == ".tmj" && onImportTilemap) onImportTilemap(full);
    else if (entry.scene && onOpenScene) onOpenScene(full);
    else if (isAudio(entry.extension)) {   // dinle / durdur
        if (EditorUI::IsAudioPreviewPlaying(full)) EditorUI::StopAudioPreview();
        else EditorUI::PlayAudioPreview(full);
    }
    else if (isEditableText(entry.extension) && onOpenText) onOpenText(full);
    else EditorUI::RevealInFileManager(full);   // görsel, font...: sistemde göster
}

void AssetPanel::drawEntries() {
    if (m_cacheDirty) rebuildCache();

    ImGui::BeginChild("##project_entries", ImVec2(0.f, -24.f), false);

    const std::string needle = lower(m_filter);
    int shown = 0;
    for (const Entry& entry : m_entries) {
        if (!needle.empty() && lower(entry.name).find(needle) == std::string::npos)
            continue;
        ++shown;

        ImGui::PushID(entry.path.string().c_str());
        const EditorUI::Icon icon = entryIcon(entry);
        const bool selected = m_selected == entry.path.string();
        if (EditorUI::RowSelectable("##asset", entry.name.c_str(), selected, &icon))
            m_selected = entry.path.string();

        const bool hovered = ImGui::IsItemHovered();
        if (!entry.directory && ImGui::BeginDragDropSource(
                ImGuiDragDropFlags_SourceAllowNullID)) {
            const std::string full = entry.path.string();
            ImGui::SetDragDropPayload("ASSET_PATH", full.c_str(), full.size() + 1);
            ImGui::TextUnformatted(entry.name.c_str());
            ImGui::TextDisabled("Sahneye veya Inspector'a bırak");
            ImGui::EndDragDropSource();
        }

        if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            openEntry(entry);
        EditorUI::RowTrailingText(kindLabel(entry));

        if (ImGui::BeginPopupContextItem("##asset_context")) {
            if (entry.directory) {
                if (ImGui::MenuItem("Klasörü Aç")) navigateTo(entry.path);
            } else {
                if (entry.prefab && ImGui::MenuItem("Sahneye örnekle") &&
                    onInstantiatePrefab) onInstantiatePrefab(entry.path.string());
                if (entry.prefab && ImGui::MenuItem("Prefab'ı düzenle") && onOpenScene)
                    onOpenScene(entry.path.string());
                if (entry.scene && ImGui::MenuItem("Sahne Olarak Aç") && onOpenScene)
                    onOpenScene(entry.path.string());
                if (isAudio(entry.extension)) {
                    const bool playing = EditorUI::IsAudioPreviewPlaying(entry.path.string());
                    if (ImGui::MenuItem(playing ? "Durdur" : "Dinle")) {
                        if (playing) EditorUI::StopAudioPreview();
                        else EditorUI::PlayAudioPreview(entry.path.string());
                    }
                }
                if (entry.extension == ".tmj" &&
                    ImGui::MenuItem("Tilemap İçe Aktar") && onImportTilemap)
                    onImportTilemap(entry.path.string());
                if (isImage(entry.extension) &&
                    ImGui::MenuItem("Sahneye Sprite Ekle") && onSpawnSprite)
                    onSpawnSprite(entry.path.string());
                // İçe aktarma ayarı (C1.3): dokunun kendi filtresi, yan dosyaya (.meta) yazılır.
                if (isImage(entry.extension) && ImGui::BeginMenu("İçe aktarma")) {
                    std::error_code relEc;
                    const std::string rel = fs::relative(entry.path, fs::current_path(relEc), relEc).generic_string();
                    const std::string key = relEc || rel.empty() ? entry.path.generic_string() : rel;
                    AssetMeta::Meta meta;
                    AssetMeta::load(key, meta);
                    struct Option { AssetMeta::TextureImport mode; const char* label; const char* hint; };
                    static const Option kOptions[] = {
                        { AssetMeta::TextureImport::Default, "Varsayılan", "Küçültürken yumuşak, büyütürken keskin." },
                        { AssetMeta::TextureImport::Pixel, "Piksel sanatı (keskin)", "Her boyutta keskin, bulanıklık yok." },
                        { AssetMeta::TextureImport::Smooth, "Yumuşak", "Büyütürken de yumuşak (fotoğraf, büyük arka plan)." },
                    };
                    for (const Option& o : kOptions) {
                        if (ImGui::MenuItem(o.label, nullptr, meta.texture == o.mode) && meta.texture != o.mode) {
                            meta.texture = o.mode;
                            AssetMeta::save(key, meta);
                            AssetManager::reimport(key);
                        }
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", o.hint);
                    }
                    ImGui::EndMenu();
                }
                if (isEditableText(entry.extension) &&
                    ImGui::MenuItem(entry.scene || entry.prefab ? "Metin olarak aç" : "Editörde Aç") &&
                    onOpenText)
                    onOpenText(entry.path.string());
            }
            if (ImGui::MenuItem(EditorUI::RevealLabel()))
                EditorUI::RevealInFileManager(entry.path.string());
            ImGui::Separator();
            ImGui::TextDisabled("%s", entry.path.filename().string().c_str());
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }

    if (shown == 0) {
        const ImVec2 available = ImGui::GetContentRegionAvail();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::max(20.f, available.y * 0.25f));
        const char* title = needle.empty() ? "Bu klasör boş" : "Eşleşen dosya yok";
        const float width = ImGui::CalcTextSize(title).x;
        ImGui::SetCursorPosX(std::max(0.f, (available.x - width) * 0.5f));
        ImGui::TextDisabled("%s", title);
        if (needle.empty()) {
            const char* hint = "Yeni klasör oluşturun veya dosya ekleyin.";
            const float hintWidth = ImGui::CalcTextSize(hint).x;
            ImGui::SetCursorPosX(std::max(0.f, (available.x - hintWidth) * 0.5f));
            ImGui::TextDisabled("%s", hint);
        }
    }
    ImGui::EndChild();

    if (!m_status.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text,
            m_statusError ? ImVec4(0.96f, 0.42f, 0.38f, 1.f)
                          : EditorTheme::pal().textDim);
        ImGui::TextUnformatted(m_status.c_str());
        ImGui::PopStyleColor();
    }
}

std::string AssetPanel::importExternalFile(const fs::path& source) {
    std::error_code ec;
    if (fs::is_directory(source, ec)) {
        setStatus("Klasörler sürüklenemez: içindeki dosyaları seçip sürükleyin.", true);
        return {};
    }
    if (!requestImport(source) || !m_pendingImport.empty() || m_openOverwrite) return {};
    return (m_current / fs::weakly_canonical(source, ec).filename()).string();
}

bool AssetPanel::requestImport(const fs::path& source) {
    std::error_code ec;
    const fs::path resolved = fs::weakly_canonical(source, ec);
    if (ec || !fs::is_regular_file(resolved, ec)) {
        setStatus("Seçilen dosya okunamıyor.", true);
        return false;
    }
    m_pendingImport = resolved;
    const fs::path destination = m_current / resolved.filename();
    if (fs::exists(destination, ec)) {
        if (fs::equivalent(resolved, destination, ec) && !ec) {
            setStatus("Dosya zaten bu proje klasöründe: " +
                      destination.filename().string());
            m_selected = destination.string();
            m_pendingImport.clear();
            return true;
        }
        m_openOverwrite = true;
        return true;
    }
    return finishImport(false);
}

bool AssetPanel::finishImport(bool overwrite) {
    if (m_pendingImport.empty()) return false;
    if (!isInsideRoot(m_current)) {
        setStatus("Hedef klasör artık proje içinde değil.", true);
        return false;
    }
    const fs::path destination = m_current / m_pendingImport.filename();
    std::error_code ec;
    const fs::file_status destinationStatus = fs::symlink_status(destination, ec);
    if (!ec && fs::is_symlink(destinationStatus)) {
        setStatus("Güvenlik nedeniyle sembolik bağlantının üzerine yazılamaz.",
                  true);
        return false;
    }
    ec.clear();
    if (!isInsideRoot(destination.parent_path())) {
        setStatus("Hedef proje kökünün dışında.", true);
        return false;
    }
    // Önce aynı hedef dizindeki geçici dosyaya kopyala. Büyük dosyada işlem
    // yarıda kalırsa mevcut proje varlığı yarım içerikle bozulmaz.
    const fs::path temporary = destination.parent_path() /
        ("." + destination.filename().string() + ".myengine-importing");
    fs::remove(temporary, ec);
    ec.clear();
    fs::copy_file(m_pendingImport, temporary, fs::copy_options::none, ec);
    if (ec) {
        setStatus("Dosya eklenemedi: " + ec.message(), true);
        return false;
    }
    fs::rename(temporary, destination, ec);
    if (ec && overwrite) {
        ec.clear();
        fs::remove(destination, ec); // Windows mevcut hedef üstüne rename yapmaz.
        if (!ec) fs::rename(temporary, destination, ec);
    }
    if (ec) {
        fs::remove(temporary, ec);
        setStatus("Dosya yerleştirilemedi: " + ec.message(), true);
        return false;
    }
    setStatus("Eklendi: " + destination.filename().string());
    m_selected = destination.string();
    m_pendingImport.clear();
    refresh();
    return true;
}

void AssetPanel::beginCreateFile(int kind) {
    m_newFileKind = kind;
    const char* suggested = "YeniDosya.txt";
    if (kind == 1) suggested = "DusmanScript.cpp";
    else if (kind == 2) suggested = "YeniShader.shader";
    else if (kind == 3) suggested = "YeniSahne.json";
    std::strncpy(m_newFileName, suggested, sizeof(m_newFileName) - 1);
    m_newFileName[sizeof(m_newFileName) - 1] = '\0';
    m_openNewFile = true;
}

bool AssetPanel::createPendingFile() {
    const std::string name = m_newFileName;
    if (!validFolderName(name) || name.front() == '.') {
        setStatus("Dosya adı geçersiz.", true);
        return false;
    }
    std::error_code ec;

    // Oyun scriptleri her zaman Scripts/ altına gider: motor yalnız orayı
    // otomatik derlediği için başka bir klasöre konan script sessizce
    // çalışmazdı. Kullanıcının klasör bilmesi gerekmesin diye klasör yoksa
    // burada açılır.
    fs::path targetDirectory = m_current;
    std::string fileName = name;
    if (m_newFileKind == 1) {
        targetDirectory = m_root / "Scripts";
        if (!fs::is_directory(targetDirectory, ec)) {
            ec.clear();
            fs::create_directory(targetDirectory, ec);
            if (ec) {
                setStatus("Scripts klasörü oluşturulamadı: " + ec.message(), true);
                return false;
            }
        }
        ec.clear();
        // Dosya adı sınıf adıdır ("oyuncu" → OyuncuScript.cpp); .cpp dışı derlenmezdi.
        fileName = ScriptTemplates::className(fs::path(fileName).stem().u8string()) + ".cpp";
    } else if (m_newFileKind == 2) {
        // Materyallerin seçicisi yalnız .shader dosyalarını listeler.
        const fs::path given(fileName);
        if (lower(given.extension().string()) != ".shader")
            fileName = given.stem().string() + ".shader";
    }

    const fs::path destination = targetDirectory / fileName;
    if (!isInsideRoot(destination.parent_path())) {
        setStatus("Dosya proje kökünün dışında oluşturulamaz.", true);
        return false;
    }
    if (fs::exists(destination, ec)) {
        setStatus("Bu isimde bir dosya zaten var.", true);
        return false;
    }

    std::string contents;
    std::string registryName;
    if (m_newFileKind == 1) {
        const std::string className = fs::path(fileName).stem().u8string();
        registryName = ScriptTemplates::registryName(className);
        if (!ScriptTemplates::findSource(m_root, registryName).empty()) {
            setStatus("\"" + registryName + "\" adında bir script zaten var.", true);
            return false;
        }
        contents = ScriptTemplates::source(className, registryName);
    } else if (m_newFileKind == 2) {
        contents = ShaderCompiler::newShaderTemplate();
    } else if (m_newFileKind == 3) {
        contents = "{\n  \"name\": \"YeniSahne\",\n  \"entities\": []\n}\n";
    }
    std::ofstream stream(destination, std::ios::binary | std::ios::trunc);
    stream << contents;
    stream.flush();
    if (!stream) {
        setStatus("Dosya oluşturulamadı: " + destination.filename().string(), true);
        return false;
    }

    // Script başka klasöre yazıldıysa kullanıcı dosyayı görebilsin.
    if (m_newFileKind == 1 && targetDirectory != m_current)
        navigateTo(targetDirectory);

    m_selected = destination.string();
    if (m_newFileKind == 1) {
        setStatus("Script hazır: " + destination.filename().string() +
                  " — kaydedince derlenir ve Inspector'da \"" + registryName +
                  "\" adıyla seçilebilir.");
    } else {
        setStatus("Oluşturuldu: " + destination.filename().string());
    }
    refresh();
    if (onOpenText) onOpenText(destination.string());
    return true;
}

void AssetPanel::drawPopups() {
    if (m_openCreateMenu) {
        ImGui::OpenPopup("##project_create");
        m_openCreateMenu = false;
    }
    if (ImGui::BeginPopup("##project_create")) {
        ImGui::TextDisabled("Yeni oluştur");
        ImGui::Separator();
        if (ImGui::MenuItem("Klasör...")) beginCreateFolder();
        if (ImGui::MenuItem("Metin dosyası...")) beginCreateFile(0);
        if (ImGui::MenuItem("Oyun scripti...")) beginCreateFile(1);
        if (ImGui::MenuItem("Shader dosyası...")) beginCreateFile(2);
        if (ImGui::MenuItem("Sahne dosyası...")) beginCreateFile(3);
        ImGui::EndPopup();
    }

    if (m_openNewFolder) {
        ImGui::OpenPopup("Yeni Klasör");
        m_openNewFolder = false;
    }
    if (ImGui::BeginPopupModal("Yeni Klasör", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Klasör adı");
        ImGui::SetNextItemWidth(320.f);
        const bool submit = ImGui::InputText("##folder_name", m_newFolderName,
            sizeof(m_newFolderName), ImGuiInputTextFlags_EnterReturnsTrue |
                                     ImGuiInputTextFlags_AutoSelectAll);
        const std::string name = m_newFolderName;
        const bool valid = validFolderName(name);
        if (!valid && !name.empty())
            ImGui::TextColored(ImVec4(0.96f, 0.42f, 0.38f, 1.f),
                               "Bu klasör adı kullanılamaz.");

        ImGui::BeginDisabled(!valid);
        if (ImGui::Button("Oluştur", ImVec2(100.f, 0.f)) || (submit && valid)) {
            std::error_code ec;
            const bool created = fs::create_directory(m_current / name, ec);
            if (created && !ec) {
                setStatus("Klasör oluşturuldu: " + name);
                refresh();
                ImGui::CloseCurrentPopup();
            } else {
                setStatus(ec ? "Klasör oluşturulamadı: " + ec.message()
                             : "Bu isimde bir öğe zaten var.", true);
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("İptal", ImVec2(90.f, 0.f))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (m_openNewFile) {
        ImGui::OpenPopup("Yeni Dosya");
        m_openNewFile = false;
    }
    if (ImGui::BeginPopupModal("Yeni Dosya", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        const bool script = m_newFileKind == 1;
        ImGui::TextUnformatted(script ? "Script adı" : "Dosya adı ve uzantısı");
        ImGui::SetNextItemWidth(340.f);
        const bool submit = ImGui::InputText(
            "##new_file_name", m_newFileName, sizeof(m_newFileName),
            ImGuiInputTextFlags_EnterReturnsTrue |
            ImGuiInputTextFlags_AutoSelectAll);
        if (script) {
            // Kullanıcı klasör/uzantı/kayıt derdine girmesin diye sonucu
            // baştan söylüyoruz.
            const std::string className =
                ScriptTemplates::className(std::filesystem::path(m_newFileName).stem().u8string());
            ImGui::TextDisabled("Scripts/%s.cpp — script listesinde \"%s\" olarak görünür",
                                className.c_str(), ScriptTemplates::registryName(className).c_str());
        }
        if (ImGui::Button("Oluştur ve Aç", ImVec2(130.f, 0.f)) || submit) {
            if (createPendingFile()) ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("İptal", ImVec2(90.f, 0.f)))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    auto drawPathPopup = [&](const char* title, bool project) {
        bool& request = project ? m_openPathProject : m_openPathImport;
        if (request) { ImGui::OpenPopup(title); request = false; }
        if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
            return;
        ImGui::TextUnformatted(project ? "Proje klasörünün tam yolu"
                                       : "Eklenecek dosyanın tam yolu");
        ImGui::SetNextItemWidth(440.f);
        const bool submit = ImGui::InputText("##native_path", m_pathBuffer,
            sizeof(m_pathBuffer), ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::Button(project ? "Projeyi Aç" : "Dosyayı Ekle",
                          ImVec2(120.f, 0.f)) || submit) {
            const bool ok = project ? setRootPath(m_pathBuffer, true)
                                    : requestImport(m_pathBuffer);
            if (ok) ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("İptal", ImVec2(90.f, 0.f))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    };
    drawPathPopup("Proje Klasörü Aç", true);
    drawPathPopup("Dosya Ekle", false);

    if (m_openOverwrite) {
        ImGui::OpenPopup("Dosya Zaten Var");
        m_openOverwrite = false;
    }
    if (ImGui::BeginPopupModal("Dosya Zaten Var", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%s zaten bu klasörde.",
                    m_pendingImport.filename().string().c_str());
        ImGui::TextDisabled("Mevcut dosyanın üzerine yazmak istiyor musunuz?");
        if (ImGui::Button("Üzerine Yaz", ImVec2(120.f, 0.f))) {
            if (finishImport(true)) ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("İptal", ImVec2(90.f, 0.f))) {
            m_pendingImport.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void AssetPanel::draw(bool* open) {
    if (!ImGui::Begin("Proje", open)) {
        ImGui::End();
        return;
    }
    if (m_root.empty()) setRootPath(".", true);
    drawToolbar();   // gezinme + konum + arama + eylemler (tek satır)
    ImGui::Separator();
    drawEntries();
    drawPopups();
    ImGui::End();
}
