#include "Scene/ProjectSettings.h"
#include "Core/Types.h"
#include "nlohmann/json.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace {
fs::path settingsFile(const std::string& projectRoot) {
    return fs::path(projectRoot.empty() ? "." : projectRoot) / "project.json";
}

nlohmann::json readSettings(const std::string& projectRoot) {
    std::ifstream in(settingsFile(projectRoot));
    if (!in) return nlohmann::json::object();
    try {
        nlohmann::json j = nlohmann::json::parse(in);
        return j.is_object() ? j : nlohmann::json::object();
    } catch (...) {
        LOG_WARN("project.json okunamadı; varsayılanlar kullanılacak");
        return nlohmann::json::object();
    }
}
} // namespace

namespace ProjectSettings {

std::string startScene(const std::string& projectRoot) {
    const nlohmann::json j = readSettings(projectRoot);
    const auto it = j.find("startScene");
    return (it != j.end() && it->is_string()) ? it->get<std::string>() : std::string{};
}

bool setStartScene(const std::string& scenePath, const std::string& projectRoot) {
    std::error_code ec;
    const fs::path root = fs::weakly_canonical(projectRoot.empty() ? "." : projectRoot, ec);
    fs::path scene(scenePath);
    if (scene.is_absolute()) {
        const fs::path rel = fs::weakly_canonical(scene, ec).lexically_relative(root);
        if (!rel.empty() && *rel.begin() != "..") scene = rel;
    }

    // Var olan diğer alanlar korunur; yalnız startScene değişir.
    nlohmann::json j = readSettings(projectRoot);
    j["startScene"] = scene.generic_string();

    const fs::path target = settingsFile(projectRoot);
    const fs::path temporary = target.string() + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << j.dump(2) << '\n';
        if (!out) return false;
    }
    fs::rename(temporary, target, ec);
    if (ec) {
        fs::remove(temporary, ec);
        return false;
    }
    return true;
}

std::vector<std::string> findSceneFiles(const std::string& projectRoot) {
    std::vector<std::string> scenes;
    std::error_code ec;
    const fs::path root = projectRoot.empty() ? fs::path(".") : fs::path(projectRoot);
    if (!fs::is_directory(root, ec)) return scenes;

    auto skipDirectory = [](const fs::path& dir) {
        const std::string name = dir.filename().string();
        return name.empty() || name[0] == '.' || name.rfind("build", 0) == 0 ||
               name == "vendor" || name == "export" || name == "x64" ||
               name == "CMakeFiles" || name == "node_modules";
    };
    auto isSceneFile = [](const fs::path& file) {
        const std::string name = file.filename().string();
        if (file.extension() != ".json" || name.empty() || name[0] == '.') return false;
        if (name.size() > 12 && name.compare(name.size() - 12, 12, ".prefab.json") == 0)
            return false;
        if (name == "project.json" || name == "game_boot.json" || name == "input.json")
            return false;
        std::error_code sizeEc;
        if (fs::file_size(file, sizeEc) > 8u * 1024u * 1024u || sizeEc) return false;
        std::ifstream in(file);
        if (!in) return false;
        try {
            const nlohmann::json j = nlohmann::json::parse(in);
            const auto it = j.find("entities");
            return j.is_object() && it != j.end() && it->is_array();
        } catch (...) {
            return false;
        }
    };

    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator end;
    for (; !ec && it != end; it.increment(ec)) {
        const fs::directory_entry& entry = *it;
        std::error_code typeEc;
        if (entry.is_directory(typeEc)) {
            if (skipDirectory(entry.path()) || it.depth() >= 6) it.disable_recursion_pending();
            continue;
        }
        if (entry.is_regular_file(typeEc) && isSceneFile(entry.path()))
            scenes.push_back(entry.path().lexically_relative(root).generic_string());
    }
    std::sort(scenes.begin(), scenes.end());
    return scenes;
}

std::string resolveStartScene(const std::string& projectRoot) {
    std::error_code ec;
    const fs::path root = projectRoot.empty() ? fs::path(".") : fs::path(projectRoot);
    const std::string configured = startScene(projectRoot);
    if (!configured.empty() && fs::is_regular_file(root / configured, ec))
        return configured;
    if (!configured.empty())
        LOG_WARN("project.json başlangıç sahnesi bulunamadı: " << configured);
    const std::vector<std::string> scenes = findSceneFiles(projectRoot);
    return scenes.empty() ? std::string{} : scenes.front();
}

} // namespace ProjectSettings
