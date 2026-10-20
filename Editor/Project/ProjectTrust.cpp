#include "Editor/Project/ProjectTrust.h"
#include "Core/FileUtil.h"
#include "Editor/Tools/ScriptBuilder.h"
#include "nlohmann/json.hpp"
#include <algorithm>
#include <cctype>

namespace fs = std::filesystem;

std::string ProjectTrust::key(const std::string& root) {
    if (root.empty()) return {};
    std::error_code ec;
    fs::path path = fs::weakly_canonical(fs::absolute(fs::u8path(root), ec), ec);
    if (ec) path = fs::u8path(root).lexically_normal();
    std::string out = path.generic_u8string();
    while (out.size() > 1 && out.back() == '/') out.pop_back();
#if defined(_WIN32)
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
    return out;
}

void ProjectTrust::init(const fs::path& file, const std::vector<std::string>& migrate) {
    m_file = file;
    m_items.clear();
    std::string text;
    std::error_code ec;
    if (!m_file.empty() && !fs::exists(m_file, ec)) {
        // İlk açılış: bu sürümden önce açılan projeler zaten derlenip çalışmıştı.
        for (const std::string& root : migrate) {
            const std::string k = key(root);
            if (!k.empty() && std::find(m_items.begin(), m_items.end(), k) == m_items.end())
                m_items.push_back(k);
        }
        save();
        return;
    }
    if (m_file.empty() || !FileUtil::readFile(m_file, text)) return;
    try {
        const nlohmann::json j = nlohmann::json::parse(text);
        for (const nlohmann::json& item : j.value("projects", nlohmann::json::array()))
            if (item.is_string() && !item.get<std::string>().empty()) m_items.push_back(item.get<std::string>());
    } catch (...) {
        m_items.clear();   // bozuk liste: hiçbir proje güvenilir sayılmaz (yeniden sorulur)
    }
}

bool ProjectTrust::trusted(const std::string& root) const {
    const std::string k = key(root);
    return !k.empty() && std::find(m_items.begin(), m_items.end(), k) != m_items.end();
}

void ProjectTrust::trust(const std::string& root) {
    const std::string k = key(root);
    if (k.empty() || trusted(root)) return;
    m_items.push_back(k);
    save();
}

void ProjectTrust::revoke(const std::string& root) {
    const std::string k = key(root);
    const auto it = std::remove(m_items.begin(), m_items.end(), k);
    if (it == m_items.end()) return;
    m_items.erase(it, m_items.end());
    save();
}

void ProjectTrust::save() const {
    if (m_file.empty()) return;
    std::error_code ec;
    fs::create_directories(m_file.parent_path(), ec);
    FileUtil::writeFileAtomically(m_file, nlohmann::json{ {"projects", m_items} }.dump(
        2, ' ', false, nlohmann::json::error_handler_t::replace));
}

bool ProjectTrust::hasCode(const fs::path& root) {
    if (root.empty()) return false;
    if (!ScriptBuilder::findSources(root).empty()) return true;
    std::error_code ec;
    const fs::path build = root / ".myengine" / "build";
    return fs::is_directory(build, ec) && !fs::is_empty(build, ec);
}
