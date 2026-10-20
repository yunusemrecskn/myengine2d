#include "Editor/Panels/ProjectManager.h"
#include "Core/FileUtil.h"
#include "Platform/PlatformPaths.h"
#include "Gameplay/ScriptModule.h"
#include "Editor/UI/EditorTheme.h"
#include "Editor/UI/EditorWidgets.h"
#include "Editor/Tools/NativeFileDialog.h"
#include "Scene/ProjectSettings.h"
#include "nlohmann/json.hpp"
#include <imgui.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace fs = std::filesystem;

// ════════════════════════════════════════════════════════════════════════════
//  Şablonlar
// ════════════════════════════════════════════════════════════════════════════
namespace ProjectTemplates {

std::vector<Template> list(const fs::path& templatesDir) {
    std::vector<Template> out;
    std::error_code ec;
    if (!fs::is_directory(templatesDir, ec)) return out;
    for (const fs::directory_entry& entry : fs::directory_iterator(templatesDir, ec)) {
        if (!entry.is_directory(ec)) continue;
        Template t;
        t.id = entry.path().filename().string();
        t.dir = entry.path();
        t.name = t.id;
        std::string text;
        if (!FileUtil::readFile(entry.path() / "template.json", text)) continue;
        try {
            const nlohmann::json j = nlohmann::json::parse(text);
            t.name        = j.value("name", t.id);
            t.description = j.value("description", std::string{});
            t.icon        = j.value("icon", std::string{});
            t.order       = j.value("order", 100);
        } catch (...) {
            continue;
        }
        out.push_back(std::move(t));
    }
    std::sort(out.begin(), out.end(), [](const Template& a, const Template& b) {
        return a.order != b.order ? a.order < b.order : a.name < b.name;
    });
    return out;
}

std::vector<Template> list() {
    const fs::path data = PlatformPaths::engineDataDirectory();
    return data.empty() ? std::vector<Template>{} : list(data / "templates");
}

std::string validateName(const std::string& name) {
    if (name.empty()) return "Bir proje adı yazın.";
    if (name.size() > 80) return "Ad en çok 80 karakter olabilir.";
    if (name.find_first_of("/\\:*?\"<>|") != std::string::npos)
        return "Ad şu karakterleri içeremez: / \\ : * ? \" < > |";
    if (name.front() == '.' || name.front() == ' ' || name.back() == ' ' || name.back() == '.')
        return "Ad nokta ya da boşlukla başlayıp bitemez.";
    return {};
}

bool create(const Template& tpl, const fs::path& parentDir, const std::string& name,
            fs::path& outRoot, std::string& error) {
    error.clear();
    if (const std::string why = validateName(name); !why.empty()) { error = why; return false; }
    std::error_code ec;
    if (!fs::is_directory(tpl.dir, ec)) { error = "Şablon bulunamadı: " + tpl.name; return false; }
    if (parentDir.empty()) { error = "Konum seçin."; return false; }
    fs::create_directories(parentDir, ec);
    if (ec || !fs::is_directory(parentDir, ec)) {
        error = "Konum oluşturulamadı: " + parentDir.string();
        return false;
    }
    const fs::path root = parentDir / fs::u8path(name);
    if (fs::exists(root, ec) && !fs::is_empty(root, ec)) {
        error = "Bu konumda \"" + name + "\" adlı dolu bir klasör zaten var.";
        return false;
    }
    fs::create_directories(root, ec);
    if (ec) { error = "Proje klasörü oluşturulamadı: " + ec.message(); return false; }

    // Şablonun kopyası. Şablonun kendi tanımı ve editör/derleme artıkları girmez.
    auto skip = [](const fs::path& p) {
        const std::string n = p.filename().string();
        return n == "template.json" || n == ".DS_Store" || n == "imgui.ini" ||
               n == ".myengine" || n == ".editor_play" || n == "Thumbs.db";
    };
    for (auto it = fs::recursive_directory_iterator(tpl.dir, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (skip(it->path())) {
            if (it->is_directory()) it.disable_recursion_pending();
            continue;
        }
        const fs::path rel = it->path().lexically_relative(tpl.dir);
        const fs::path target = root / rel;
        std::error_code itemEc;
        if (it->is_directory(itemEc)) {
            fs::create_directories(target, itemEc);
        } else if (it->is_regular_file(itemEc)) {
            fs::create_directories(target.parent_path(), itemEc);
            fs::copy_file(it->path(), target, fs::copy_options::overwrite_existing, itemEc);
        }
        if (itemEc) {
            error = "Kopyalanamadı: " + rel.generic_string() + " (" + itemEc.message() + ")";
            return false;
        }
    }
    if (ec) { error = "Şablon okunamadı: " + ec.message(); return false; }
    // Şablonla gelen hazır derlenmiş script modülü (paketleme üretir): derleyicisi
    // olmayan kullanıcı örnek projeyi yine de oynayabilsin.
    {
        const fs::path prebuilt = tpl.dir / ".myengine" / "build" / "debug" / ScriptModule::defaultFileName();
        std::error_code pre;
        if (fs::is_regular_file(prebuilt, pre)) {
            const fs::path dst = root / ".myengine" / "build" / "debug" / ScriptModule::defaultFileName();
            fs::create_directories(dst.parent_path(), pre);
            fs::copy_file(prebuilt, dst, fs::copy_options::overwrite_existing, pre);
            const fs::path stamp = prebuilt.parent_path() / "engine.txt";
            if (fs::is_regular_file(stamp, pre))
                fs::copy_file(stamp, dst.parent_path() / "engine.txt",
                              fs::copy_options::overwrite_existing, pre);
        }
    }

    ProjectInfo info;
    ProjectSettings::load(root.string(), info);   // şablonun ayarları (başlangıç sahnesi…)
    info.name = name;
    info.formatVersion = ProjectSettings::kFormatVersion;
    info.engineVersion = ProjectSettings::engineVersion();
    info.game.title = name;
    info.game.bundleId = "com.myengine." + ProjectSettings::slug(name);
    info.game.version = "1.0.0";
    if (!ProjectSettings::save(root.string(), info, &error)) return false;
    outRoot = root;
    return true;
}

fs::path defaultLocation() {
    const fs::path docs = PlatformPaths::documentsDirectory();
    return docs.empty() ? fs::path{} : docs / "MyEngine Projeleri";
}

} // namespace ProjectTemplates

// ════════════════════════════════════════════════════════════════════════════
//  Son projeler
// ════════════════════════════════════════════════════════════════════════════
namespace {

long long nowSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

} // namespace

void RecentProjects::load() {
    m_items.clear();
    std::string text;
    if (m_file.empty() || !FileUtil::readFile(m_file, text)) return;
    try {
        const nlohmann::json j = nlohmann::json::parse(text);
        for (const nlohmann::json& item : j.value("projects", nlohmann::json::array())) {
            RecentProject p;
            p.path = item.value("path", std::string{});
            p.name = item.value("name", std::string{});
            p.lastOpened = item.value("lastOpened", 0LL);
            if (!p.path.empty()) m_items.push_back(std::move(p));
        }
    } catch (...) {
        m_items.clear();
    }
    if (m_items.size() > kMax) m_items.resize(kMax);
}

void RecentProjects::save() const {
    if (m_file.empty()) return;
    nlohmann::json list = nlohmann::json::array();
    for (const RecentProject& p : m_items)
        list.push_back({ {"path", p.path}, {"name", p.name}, {"lastOpened", p.lastOpened} });
    std::error_code ec;
    fs::create_directories(m_file.parent_path(), ec);
    FileUtil::writeFileAtomically(m_file, nlohmann::json{ {"projects", list} }.dump(2, ' ', false, nlohmann::json::error_handler_t::replace));
}

void RecentProjects::touch(const std::string& path, const std::string& name) {
    remove(path);
    m_items.insert(m_items.begin(), RecentProject{ path, name, nowSeconds() });
    if (m_items.size() > kMax) m_items.resize(kMax);
    save();
}

void RecentProjects::remove(const std::string& path) {
    m_items.erase(std::remove_if(m_items.begin(), m_items.end(),
                                 [&](const RecentProject& p) { return p.path == path; }),
                  m_items.end());
    save();
}

// ════════════════════════════════════════════════════════════════════════════
//  Açılış ekranı
// ════════════════════════════════════════════════════════════════════════════
namespace {

using EditorUI::Icon;

std::string displayPath(const std::string& path) {
    const char* home = std::getenv("HOME");
#if defined(_WIN32)
    if (!home) home = std::getenv("USERPROFILE");
#endif
    if (home && home[0]) {
        const std::string h(home);
        if (path.size() >= h.size() && path.compare(0, h.size(), h) == 0)
            return "~" + path.substr(h.size());
    }
    return path;
}

std::string relativeTime(long long then) {
    if (then <= 0) return {};
    const long long d = std::max(0LL, nowSeconds() - then);
    if (d < 60) return "az önce";
    if (d < 3600) return std::to_string(d / 60) + " dakika önce";
    if (d < 86400) return std::to_string(d / 3600) + " saat önce";
    if (d < 86400 * 2) return "dün";
    if (d < 86400 * 30) return std::to_string(d / 86400) + " gün önce";
    if (d < 86400 * 365) return std::to_string(d / (86400 * 30)) + " ay önce";
    return std::to_string(d / (86400 * 365)) + " yıl önce";
}

// Sığmayan yolu baştan kısaltır: "…/MyEngine Projeleri/Uzay Macerası"
// (klasör adı yolun en anlamlı kısmıdır).
std::string elideLeft(const std::string& text, float maxWidth) {
    if (ImGui::CalcTextSize(text.c_str()).x <= maxWidth) return text;
    const std::string ellipsis = "…";
    for (size_t i = 1; i < text.size(); ++i) {
        if ((static_cast<unsigned char>(text[i]) & 0xC0) == 0x80) continue;   // UTF-8 devamı
        const std::string candidate = ellipsis + text.substr(i);
        if (ImGui::CalcTextSize(candidate.c_str()).x <= maxWidth) return candidate;
    }
    return ellipsis;
}

Icon templateIcon(const std::string& icon) {
    if (icon == "play") return Icon::Play;
    if (icon == "scene") return Icon::Scene;
    if (icon == "code") return Icon::Code;
    if (icon == "spark") return Icon::Spark;
    if (icon == "plus") return Icon::Plus;
    return Icon::Box;
}

// Aksan renkli ana düğme (Oluştur, Aç).
bool AccentButton(const char* label, ImVec2 size, bool enabled = true) {
    const auto& pal = EditorTheme::pal();
    if (!enabled) ImGui::BeginDisabled();
    ImGui::PushStyleColor(ImGuiCol_Button, pal.accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accentHi);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal.accentLo);
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::onAccent());
    const bool clicked = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    if (!enabled) ImGui::EndDisabled();
    return clicked;
}

void DrawLogo(ImDrawList* dl, ImVec2 mn, float size) {
    const auto& pal = EditorTheme::pal();
    const ImVec2 mx(mn.x + size, mn.y + size);
    dl->AddRectFilled(mn, mx, EditorTheme::U32(pal.accent), size * 0.3f);
    const ImVec2 c((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f);
    const float r = size * 0.27f;
    dl->AddQuadFilled(ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y), ImVec2(c.x, c.y + r),
                      ImVec2(c.x - r, c.y), EditorTheme::U32(EditorTheme::onAccent()));
    dl->AddCircleFilled(ImVec2(mx.x - size * 0.04f, mn.y + size * 0.04f), size * 0.15f,
                        EditorTheme::U32(pal.accent2));
}

// Konumda boş (kullanılmayan) bir proje adı: "Yeni Oyunum" doluysa
// "Yeni Oyunum 2", "Yeni Oyunum 3"...
std::string freeProjectName(const fs::path& location, const std::string& wanted) {
    std::string base = wanted.empty() ? std::string("Yeni Oyunum") : wanted;
    // Sondaki sayı ayrılır: "Oyun 3" doluysa "Oyun 4" önerilir, "Oyun 3 2" değil.
    if (const auto space = base.find_last_of(' '); space != std::string::npos && space + 1 < base.size() &&
        base.find_first_not_of("0123456789", space + 1) == std::string::npos)
        base.resize(space);
    auto taken = [&](const std::string& n) {
        std::error_code ec;
        const fs::path p = location / fs::u8path(n);
        return fs::exists(p, ec) && !fs::is_empty(p, ec);
    };
    if (!taken(wanted.empty() ? base : wanted)) return wanted.empty() ? base : wanted;
    for (int i = 2; i < 1000; ++i) {
        const std::string candidate = base + " " + std::to_string(i);
        if (!taken(candidate)) return candidate;
    }
    return base;
}

// Kart zemini: yuvarlak köşeli, ince kenarlıklı.
void CardBackground(ImVec2 mn, ImVec2 mx) {
    const auto& pal = EditorTheme::pal();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(mn, mx, EditorTheme::U32(pal.bg0), 14.f);
    dl->AddRect(mn, mx, EditorTheme::U32(pal.border), 14.f, 0, 1.f);
}

} // namespace

void ProjectManagerPanel::init(const fs::path& recentFile) {
    m_recent.setFile(recentFile);
    m_recent.load();
    // Şablonlar templates/ klasöründen okunur (template.json "order" sırasıyla);
    // motor hiçbir şablonu adıyla tanımaz. Varsayılan seçim listenin ilkidir.
    m_templates = ProjectTemplates::list();
    m_template = 0;
    const fs::path location = ProjectTemplates::defaultLocation();
    std::snprintf(m_location, sizeof(m_location), "%s", location.string().c_str());
    // Varsayılan ad konumda doluysa ilk boş numaralı ad (düğme kapalı kalmasın).
    std::snprintf(m_name, sizeof(m_name), "%s", freeProjectName(location, m_name).c_str());
}

void ProjectManagerPanel::openRoot(const std::string& root) {
    if (!onOpen) return;
    std::string error;
    if (onOpen(root, error)) {
        m_message.clear();
    } else {
        setMessage(error.empty() ? "Proje açılamadı." : error, true);
    }
}

void ProjectManagerPanel::draw(bool canClose) {
    const auto& pal = EditorTheme::pal();
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::SetNextWindowViewport(vp->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, pal.canvas);
    ImGui::Begin("##ProjectManager", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);

    // İçerik ortada, en çok 1180 px genişlikte.
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float width = std::min(1180.f, avail.x - 64.f);
    const float left = std::max(32.f, (avail.x - width) * 0.5f);
    const float top = std::max(28.f, std::min(72.f, avail.y * 0.07f));
    ImGui::SetCursorPos(ImVec2(left, top));
    ImGui::BeginGroup();
    drawHeader(width, canClose);
    ImGui::Dummy(ImVec2(0.f, 22.f));

    const float gap = 22.f;
    const float bodyH = std::max(360.f, avail.y - ImGui::GetCursorPosY() - 40.f);
    const float newW = std::max(380.f, width * 0.44f);
    drawNewProject(newW, bodyH);
    ImGui::SameLine(0.f, gap);
    drawRecent(width - newW - gap, bodyH);
    ImGui::EndGroup();
    ImGui::End();
}

void ProjectManagerPanel::drawHeader(float width, bool canClose) {
    const auto& pal = EditorTheme::pal();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float logo = 52.f;
    DrawLogo(dl, p, logo);

    ImGui::SetCursorScreenPos(ImVec2(p.x + logo + 18.f, p.y + 1.f));
    ImGui::BeginGroup();
    ImGui::PushFont(nullptr, 27.f);
    ImGui::TextUnformatted("MyEngine 2D");
    ImGui::PopFont();
    ImGui::PushStyleColor(ImGuiCol_Text, pal.textDim);
    ImGui::Text("Sürüm %s  ·  2D oyun motoru ve editörü", ProjectSettings::engineVersion());
    ImGui::PopStyleColor();
    ImGui::EndGroup();

    // Sağ üst: güncelleme bildirimi ve editöre dönüş.
    float right = p.x + width;
    if (canClose) {
        const float bw = 150.f;
        ImGui::SetCursorScreenPos(ImVec2(right - bw, p.y + (logo - 34.f) * 0.5f));
        if (ImGui::Button("Editöre dön", ImVec2(bw, 34.f)) && onClose) onClose();
        right -= bw + 12.f;
    }
    if (!updateText.empty()) {
        const ImVec2 ts = ImGui::CalcTextSize(updateText.c_str());
        const float bw = ts.x + 44.f;
        ImGui::SetCursorScreenPos(ImVec2(right - bw, p.y + (logo - 34.f) * 0.5f));
        ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::alpha(pal.accent2, 0.16f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::alpha(pal.accent2, 0.26f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorTheme::alpha(pal.accent2, 0.34f));
        ImGui::PushStyleColor(ImGuiCol_Text, pal.accent2);
        if (ImGui::Button(updateText.c_str(), ImVec2(bw, 34.f)) && onUpdateClicked)
            onUpdateClicked();
        ImGui::PopStyleColor(4);
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + logo));
    ImGui::Dummy(ImVec2(width, 0.f));
}

void ProjectManagerPanel::drawNewProject(float width, float height) {
    const auto& pal = EditorTheme::pal();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    CardBackground(origin, ImVec2(origin.x + width, origin.y + height));
    const float pad = 26.f;
    const float inner = width - pad * 2.f;

    ImGui::BeginGroup();
    ImGui::SetCursorScreenPos(ImVec2(origin.x + pad, origin.y + pad));
    ImGui::BeginGroup();
    ImGui::PushFont(nullptr, 19.f);
    ImGui::TextUnformatted("Yeni proje");
    ImGui::PopFont();
    ImGui::PushStyleColor(ImGuiCol_Text, pal.textDim);
    ImGui::TextUnformatted("Bir şablon seç; her şeyi sonra değiştirebilirsin.");
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0.f, 10.f));

    // Şablon kartları (alt alta).
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool doubleClicked = false;
    if (m_templates.empty()) {
        ImGui::TextColored(ImVec4(0.96f, 0.42f, 0.38f, 1.f),
                           "Şablon bulunamadı: motor verisi eksik (templates/).");
    }
    for (int i = 0; i < static_cast<int>(m_templates.size()); ++i) {
        const ProjectTemplates::Template& t = m_templates[static_cast<size_t>(i)];
        ImGui::PushID(i);
        // Yükseklik açıklamaya göre: uzun açıklama kartın dışına taşmaz.
        const float descH = ImGui::CalcTextSize(t.description.c_str(), nullptr, false,
                                                inner - 90.f).y;
        const ImVec2 card(inner, std::max(78.f, 37.f + descH + 14.f));
        if (ImGui::InvisibleButton("##tpl", card)) m_template = i;
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            m_template = i;
            doubleClicked = true;
        }
        const bool sel = m_template == i;
        const bool hov = ImGui::IsItemHovered();
        const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
        const ImVec4 bg = sel ? EditorTheme::alpha(pal.accent, 0.13f) : (hov ? pal.bg2 : pal.bg1);
        dl->AddRectFilled(mn, mx, EditorTheme::U32(bg), 12.f);
        dl->AddRect(mn, mx, EditorTheme::U32(sel ? pal.accent : pal.border), 12.f, 0,
                    sel ? 2.f : 1.f);
        const ImVec2 ic(mn.x + 38.f, mn.y + card.y * 0.5f);
        dl->AddCircleFilled(ic, 21.f, EditorTheme::U32(EditorTheme::alpha(pal.accent, sel ? 0.28f : 0.14f)));
        EditorUI::DrawIcon(dl, templateIcon(t.icon), ic, 9.f, EditorTheme::U32(pal.accent), 1.9f);
        dl->AddText(ImVec2(mn.x + 74.f, mn.y + 15.f), EditorTheme::U32(pal.text), t.name.c_str());
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(mn.x + 74.f, mn.y + 37.f),
                    EditorTheme::U32(pal.textDim), t.description.c_str(), nullptr,
                    card.x - 90.f);
        ImGui::PopID();
        ImGui::Dummy(ImVec2(0.f, 2.f));
    }
    ImGui::Dummy(ImVec2(0.f, 10.f));

    ImGui::TextUnformatted("Proje adı");
    ImGui::SetNextItemWidth(inner);
    const bool enter = ImGui::InputText("##pm_name", m_name, sizeof(m_name),
                                        ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::Dummy(ImVec2(0.f, 6.f));
    ImGui::TextUnformatted("Konum");
    const float browseW = 96.f;
    ImGui::SetNextItemWidth(inner - browseW - 8.f);
    ImGui::InputText("##pm_loc", m_location, sizeof(m_location));
    ImGui::SameLine(0.f, 8.f);
    if (ImGui::Button("Seç...", ImVec2(browseW, 0.f))) {
        if (auto dir = NativeFileDialog::chooseFolder("Projelerin konumu", fs::u8path(m_location)))
            std::snprintf(m_location, sizeof(m_location), "%s", dir->string().c_str());
    }

    const std::string name = m_name;
    const std::string why = ProjectTemplates::validateName(name);
    const fs::path target = fs::u8path(m_location) / fs::u8path(name.empty() ? "?" : name);
    std::error_code ec;
    const bool exists = why.empty() && fs::exists(target, ec) && !fs::is_empty(target, ec);
    ImGui::Dummy(ImVec2(0.f, 2.f));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + inner);
    if (!why.empty())
        ImGui::TextColored(ImVec4(0.96f, 0.42f, 0.38f, 1.f), "%s", why.c_str());
    else if (exists) {
        ImGui::TextColored(ImVec4(0.98f, 0.80f, 0.30f, 1.f), "Bu konumda aynı adlı dolu bir klasör var.");
        const std::string suggestion = freeProjectName(fs::u8path(m_location), name);
        if (suggestion != name) {
            const std::string label = "\"" + suggestion + "\" adını kullan";
            if (ImGui::SmallButton(label.c_str()))
                std::snprintf(m_name, sizeof(m_name), "%s", suggestion.c_str());
        }
    } else
        ImGui::TextDisabled("%s", displayPath(target.string()).c_str());
    ImGui::PopTextWrapPos();

    // Oluştur düğmesi kartın dibine yaslı.
    const float bh = 40.f;
    const float bottom = origin.y + height - pad - bh;
    if (ImGui::GetCursorScreenPos().y < bottom)
        ImGui::SetCursorScreenPos(ImVec2(origin.x + pad, bottom));
    const bool canCreate = why.empty() && !exists && !m_templates.empty() && m_location[0];
    if ((AccentButton("Projeyi oluştur", ImVec2(inner, bh), canCreate) ||
         ((enter || doubleClicked) && canCreate))) {
        fs::path root;
        std::string error;
        if (ProjectTemplates::create(m_templates[static_cast<size_t>(m_template)],
                                     fs::u8path(m_location), name, root, error)) {
            // Bir sonraki yeni proje için ad hazır (aynı ad artık dolu).
            std::snprintf(m_name, sizeof(m_name), "%s",
                          freeProjectName(fs::u8path(m_location), name).c_str());
            if (onCreated) onCreated(root.string());
            openRoot(root.string());
        } else {
            setMessage(error, true);
        }
    }
    ImGui::EndGroup();
    ImGui::EndGroup();
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy(ImVec2(width, height));
}

void ProjectManagerPanel::drawRecent(float width, float height) {
    const auto& pal = EditorTheme::pal();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    CardBackground(origin, ImVec2(origin.x + width, origin.y + height));
    const float pad = 26.f;
    const float inner = width - pad * 2.f;

    ImGui::BeginGroup();
    ImGui::SetCursorScreenPos(ImVec2(origin.x + pad, origin.y + pad));
    ImGui::BeginGroup();
    const ImVec2 titlePos = ImGui::GetCursorScreenPos();
    ImGui::PushFont(nullptr, 19.f);
    ImGui::TextUnformatted("Son projeler");
    ImGui::PopFont();
    ImGui::PushStyleColor(ImGuiCol_Text, pal.textDim);
    ImGui::TextUnformatted("Açmak için tıkla. Listeden kaldırmak dosyalara dokunmaz.");
    ImGui::PopStyleColor();

    // Sağ üstte "Klasörden aç".
    {
        const char* label = "Klasörden aç...";
        const float bw = ImGui::CalcTextSize(label).x + 54.f;
        const ImVec2 back = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(ImVec2(origin.x + width - pad - bw, titlePos.y + 2.f));
        if (EditorUI::FilledButton("##pm_open", Icon::Folder, label,
                                   EditorTheme::U32(pal.bg2), ImVec2(bw, 34.f),
                                   "project.json içeren bir proje klasörü seç")) {
            const fs::path start = m_recent.items().empty()
                ? ProjectTemplates::defaultLocation()
                : fs::u8path(m_recent.items().front().path).parent_path();
            if (auto dir = NativeFileDialog::chooseFolder("Proje klasörünü seç", start))
                openRoot(dir->string());
        }
        ImGui::SetCursorScreenPos(back);
    }
    ImGui::Dummy(ImVec2(0.f, 10.f));

    if (!m_message.empty()) {
        const ImVec4 col = m_messageError ? ImVec4(0.96f, 0.42f, 0.38f, 1.f) : pal.accent;
        const ImVec2 mn = ImGui::GetCursorScreenPos();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + inner - 24.f);
        const ImVec2 ts = ImGui::CalcTextSize(m_message.c_str(), nullptr, false, inner - 24.f);
        ImGui::GetWindowDrawList()->AddRectFilled(
            mn, ImVec2(mn.x + inner, mn.y + ts.y + 18.f),
            EditorTheme::U32(EditorTheme::alpha(col, 0.12f)), 10.f);
        ImGui::SetCursorScreenPos(ImVec2(mn.x + 12.f, mn.y + 9.f));
        ImGui::TextColored(col, "%s", m_message.c_str());
        ImGui::PopTextWrapPos();
        ImGui::SetCursorScreenPos(ImVec2(mn.x, mn.y + ts.y + 26.f));
    }

    const float listH = origin.y + height - pad - ImGui::GetCursorScreenPos().y;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("##pm_recent", ImVec2(inner, std::max(80.f, listH)), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleColor();
    const auto& items = m_recent.items();
    if (items.empty()) {
        ImGui::Dummy(ImVec2(0.f, 30.f));
        const char* text = "Henüz proje yok. Soldan bir şablonla ilk projeni oluştur.";
        const float tw = ImGui::CalcTextSize(text).x;
        ImGui::SetCursorPosX(std::max(0.f, (inner - tw) * 0.5f));
        ImGui::TextDisabled("%s", text);
    }
    std::string removePath, openPath;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (size_t i = 0; i < items.size(); ++i) {
        const RecentProject& p = items[i];
        ImGui::PushID(static_cast<int>(i));
        std::error_code ec;
        const bool missing = !ProjectSettings::isProject(p.path);
        const float rowH = 66.f;
        const ImVec2 mn = ImGui::GetCursorScreenPos();
        const ImVec2 mx(mn.x + inner, mn.y + rowH);
        const float removeW = 30.f;
        if (ImGui::InvisibleButton("##row", ImVec2(inner - removeW - 12.f, rowH)) && !missing)
            openPath = p.path;
        const bool hov = ImGui::IsItemHovered();
        ImGui::SameLine(0.f, 0.f);
        ImGui::SetCursorScreenPos(ImVec2(mx.x - removeW - 14.f, mn.y + (rowH - removeW) * 0.5f));
        const bool removeClicked = ImGui::InvisibleButton("##rm", ImVec2(removeW, removeW));
        const bool rmHov = ImGui::IsItemHovered();
        if (rmHov) ImGui::SetTooltip("Listeden kaldır (dosyalar silinmez)");
        if (removeClicked) removePath = p.path;
        const bool rowHot = hov || rmHov;

        if (rowHot) dl->AddRectFilled(mn, mx, EditorTheme::U32(pal.bg2), 10.f);
        const ImVec2 ic(mn.x + 30.f, mn.y + rowH * 0.5f);
        dl->AddRectFilled(ImVec2(ic.x - 18.f, ic.y - 18.f), ImVec2(ic.x + 18.f, ic.y + 18.f),
                          EditorTheme::U32(missing ? pal.bg2 : EditorTheme::alpha(pal.accent, 0.16f)), 9.f);
        EditorUI::DrawIcon(dl, Icon::Folder, ic, 8.f,
                           EditorTheme::U32(missing ? pal.textDim : pal.accent), 1.8f);
        const std::string title = p.name.empty() ? fs::u8path(p.path).filename().string() : p.name;
        dl->AddText(ImVec2(mn.x + 62.f, mn.y + 13.f),
                    EditorTheme::U32(missing ? pal.textDim : pal.text), title.c_str());
        const float subW = inner - 62.f - removeW - 30.f;
        std::string sub = elideLeft(displayPath(p.path), subW - (missing ? 90.f : 0.f));
        if (missing) sub = "Bulunamadı · " + sub;
        dl->AddText(ImVec2(mn.x + 62.f, mn.y + 36.f), EditorTheme::U32(pal.textDim), sub.c_str());
        const std::string when = relativeTime(p.lastOpened);
        const ImVec2 ws = ImGui::CalcTextSize(when.c_str());
        dl->AddText(ImVec2(mx.x - removeW - 26.f - ws.x, mn.y + 13.f),
                    EditorTheme::U32(pal.textDim), when.c_str());
        if (rowHot) {
            const ImVec2 rc(mx.x - removeW * 0.5f - 14.f, mn.y + rowH * 0.5f);
            if (rmHov) dl->AddCircleFilled(rc, 14.f, EditorTheme::U32(pal.bg3));
            const float r = 5.f;
            const ImU32 xc = EditorTheme::U32(rmHov ? pal.text : pal.textDim);
            dl->AddLine(ImVec2(rc.x - r, rc.y - r), ImVec2(rc.x + r, rc.y + r), xc, 1.6f);
            dl->AddLine(ImVec2(rc.x - r, rc.y + r), ImVec2(rc.x + r, rc.y - r), xc, 1.6f);
        }
        if (hov && !missing) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::SetCursorScreenPos(ImVec2(mn.x, mx.y));
        ImGui::Dummy(ImVec2(inner, 4.f));
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::EndGroup();
    ImGui::EndGroup();
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy(ImVec2(width, height));

    if (!removePath.empty()) m_recent.remove(removePath);
    if (!openPath.empty()) openRoot(openPath);
}
