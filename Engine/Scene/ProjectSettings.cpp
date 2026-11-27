#include "Scene/ProjectSettings.h"
#include "Core/FileUtil.h"
#include "Core/VirtualFS.h"
#include "Core/Types.h"
#include "nlohmann/json.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

#ifndef MYENGINE_VERSION
  #define MYENGINE_VERSION "0.0.0"
#endif

namespace fs = std::filesystem;

namespace {
fs::path settingsFile(const std::string& projectRoot) {
    return fs::path(projectRoot.empty() ? "." : projectRoot) / "project.json";
}

nlohmann::json readSettings(const std::string& projectRoot) {
    std::string text;
    if (!VirtualFS::readFile(settingsFile(projectRoot).string(), text)) return nlohmann::json::object();
    try {
        nlohmann::json j = nlohmann::json::parse(text);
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
    return FileUtil::writeFileAtomically(settingsFile(projectRoot), j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n");
}

const char* engineVersion() { return MYENGINE_VERSION; }

bool isProject(const std::string& projectRoot) {
    std::error_code ec;
    return !projectRoot.empty() && fs::is_regular_file(settingsFile(projectRoot), ec);
}

namespace {

std::string folderName(const std::string& projectRoot) {
    std::error_code ec;
    fs::path root = fs::weakly_canonical(projectRoot.empty() ? "." : projectRoot, ec);
    if (ec) root = fs::path(projectRoot);
    std::string name = root.filename().string();
    if (name.empty()) name = root.parent_path().filename().string();
    return name.empty() ? std::string("Oyun") : name;
}

// "audio": { "<yol>": { "volume", "muted", "solo", "lowPass", "echoDelay", "echoAmount",
//                      "reverbAmount", "reverbRoom" } }
// Yalnız varsayılandan farklı alanlar yazılır; tamamen varsayılan yol yazılmaz.
nlohmann::json mixToJson(const AudioMix& mix) {
    nlohmann::json out = nlohmann::json::object();
    const AudioBusSettings def;
    for (int i = 0; i < kAudioBusCount; ++i) {
        const AudioBusSettings& s = mix[static_cast<std::size_t>(i)];
        nlohmann::json bus = nlohmann::json::object();
        if (s.volume != def.volume) bus["volume"] = s.volume;
        if (s.muted) bus["muted"] = true;
        if (s.solo) bus["solo"] = true;
        if (s.lowPassHz != def.lowPassHz) bus["lowPass"] = s.lowPassHz;
        if (s.echoAmount != def.echoAmount) bus["echoAmount"] = s.echoAmount;
        if (s.echoDelay != def.echoDelay) bus["echoDelay"] = s.echoDelay;
        if (s.reverbAmount != def.reverbAmount) bus["reverbAmount"] = s.reverbAmount;
        if (s.reverbRoom != def.reverbRoom) bus["reverbRoom"] = s.reverbRoom;
        if (!bus.empty()) out[AudioBuses::key(static_cast<AudioBus>(i))] = std::move(bus);
    }
    return out;
}

void mixFromJson(const nlohmann::json& j, AudioMix& mix) {
    mix = AudioMix{};
    if (!j.is_object()) return;
    auto number = [](const nlohmann::json& o, const char* key, float fallback) {
        const auto it = o.find(key);
        return it != o.end() && it->is_number() ? it->get<float>() : fallback;
    };
    auto flag = [](const nlohmann::json& o, const char* key) {
        const auto it = o.find(key);
        return it != o.end() && it->is_boolean() && it->get<bool>();
    };
    for (auto it = j.begin(); it != j.end(); ++it) {
        AudioBus bus;
        if (!it->is_object() || !AudioBuses::parse(it.key(), bus)) continue;
        AudioBusSettings s;
        s.volume     = number(*it, "volume", s.volume);
        s.muted      = flag(*it, "muted");
        s.solo       = flag(*it, "solo");
        s.lowPassHz  = number(*it, "lowPass", s.lowPassHz);
        s.echoDelay  = number(*it, "echoDelay", s.echoDelay);
        s.echoAmount = number(*it, "echoAmount", s.echoAmount);
        s.reverbRoom   = number(*it, "reverbRoom", s.reverbRoom);
        s.reverbAmount = number(*it, "reverbAmount", s.reverbAmount);
        mix[static_cast<std::size_t>(bus)] = AudioBuses::sanitized(s);
    }
}

void fromJson(const nlohmann::json& j, const std::string& projectRoot, ProjectInfo& info) {
    auto str = [&](const nlohmann::json& o, const char* key, const std::string& fallback) {
        const auto it = o.find(key);
        return (it != o.end() && it->is_string()) ? it->get<std::string>() : fallback;
    };
    auto num = [&](const nlohmann::json& o, const char* key, int fallback) {
        const auto it = o.find(key);
        return (it != o.end() && it->is_number_integer()) ? it->get<int>() : fallback;
    };
    info = ProjectInfo{};
    info.name          = str(j, "name", folderName(projectRoot));
    info.formatVersion = num(j, "formatVersion", 0);
    info.engineVersion = str(j, "engineVersion", "");
    info.startScene    = str(j, "startScene", "");
    const auto game = j.find("game");
    if (game != j.end() && game->is_object()) {
        info.game.title      = str(*game, "title", "");
        info.game.width      = std::clamp(num(*game, "width", info.game.width), kMinGameSize, kMaxGameSize);
        info.game.height     = std::clamp(num(*game, "height", info.game.height), kMinGameSize, kMaxGameSize);
        const auto full = game->find("fullscreen");
        info.game.fullscreen = full != game->end() && full->is_boolean() && full->get<bool>();
        info.game.version    = str(*game, "version", info.game.version);
        info.game.bundleId   = str(*game, "bundleId", "");
        info.game.icon       = str(*game, "icon", "");
        info.game.language   = str(*game, "language", "auto");
        info.game.renderer   = str(*game, "renderer", "auto");
        info.game.stretch    = ScreenFit::parseMode(str(*game, "stretch", "disabled"));
        info.game.aspect     = ScreenFit::parseAspect(str(*game, "aspect", "keep"));
        auto flag = [&](const char* key) {
            const auto it = game->find(key);
            return it != game->end() && it->is_boolean() && it->get<bool>();
        };
        info.game.integerScale = flag("integerScale");
        info.game.pixelSnap    = flag("pixelSnap");
        const int ww = num(*game, "windowWidth", 0), wh = num(*game, "windowHeight", 0);
        info.game.windowWidth  = ww > 0 ? std::clamp(ww, kMinGameSize, kMaxGameSize) : 0;
        info.game.windowHeight = wh > 0 ? std::clamp(wh, kMinGameSize, kMaxGameSize) : 0;
    }
    const auto physics = j.find("physics");
    // Ayardan önceki projeler metre/sn ile yazıldı: davranışları korunur.
    info.layers.scriptUnits = "meters";
    if (physics != j.end() && physics->is_object()) {
        info.layers.scriptUnits = str(*physics, "scriptUnits", "meters") == "pixels" ? "pixels" : "meters";
        if (const auto it = physics->find("interpolation"); it != physics->end() && it->is_boolean())
            info.layers.interpolation = it->get<bool>();
        const auto layers = physics->find("layers");
        if (layers != physics->end() && layers->is_array())
            for (std::size_t i = 0; i < layers->size() && i < info.layers.names.size(); ++i)
                if ((*layers)[i].is_string()) info.layers.names[i] = (*layers)[i].get<std::string>();
    }
    if (const auto audio = j.find("audio"); audio != j.end()) mixFromJson(*audio, info.audio);
    if (info.name.empty()) info.name = folderName(projectRoot);
}

void toJson(const ProjectInfo& info, nlohmann::json& j) {
    j["name"] = info.name;
    j["formatVersion"] = info.formatVersion;
    j["engineVersion"] = info.engineVersion;
    if (!info.startScene.empty()) j["startScene"] = info.startScene;
    nlohmann::json& game = j["game"];
    if (!game.is_object()) game = nlohmann::json::object();
    game["title"]      = info.game.title;
    game["width"]      = info.game.width;
    game["height"]     = info.game.height;
    game["fullscreen"] = info.game.fullscreen;
    game["version"]    = info.game.version;
    game["bundleId"]   = info.game.bundleId;
    game["icon"]       = info.game.icon;
    game["language"]   = info.game.language;
    game["renderer"]   = info.game.renderer;
    // Ekran ölçekleme: yalnız varsayılan dışındaki alanlar (eski projeler aynı kalır).
    auto setOrErase = [&game](const char* key, bool keep, const nlohmann::json& value) {
        if (keep) game[key] = value;
        else game.erase(key);
    };
    setOrErase("stretch", info.game.stretch != StretchMode::Disabled, ScreenFit::modeKey(info.game.stretch));
    setOrErase("aspect", info.game.aspect != StretchAspect::Keep, ScreenFit::aspectKey(info.game.aspect));
    setOrErase("integerScale", info.game.integerScale, true);
    setOrErase("pixelSnap", info.game.pixelSnap, true);
    setOrErase("windowWidth", info.game.windowWidth > 0, info.game.windowWidth);
    setOrErase("windowHeight", info.game.windowHeight > 0, info.game.windowHeight);
    nlohmann::json& physics = j["physics"];
    if (!physics.is_object()) physics = nlohmann::json::object();
    physics["layers"] = info.layers.names;
    physics["scriptUnits"] = info.layers.scriptUnits;
    if (!info.layers.interpolation) physics["interpolation"] = false;   // varsayılan açık: yazılmaz
    else physics.erase("interpolation");
    if (nlohmann::json audio = mixToJson(info.audio); !audio.empty()) j["audio"] = std::move(audio);
    else j.erase("audio");
}

std::string timestamp() {
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", &local);
    return buf;
}

} // namespace

std::string audioMixJson(const AudioMix& mix) { return mixToJson(mix).dump(); }

bool parseAudioMix(const std::string& text, AudioMix& mix) {
    mix = AudioMix{};
    try {
        mixFromJson(nlohmann::json::parse(text), mix);
        return true;
    } catch (...) {
        return false;
    }
}

bool load(const std::string& projectRoot, ProjectInfo& info) {
    fromJson(nlohmann::json::object(), projectRoot, info);
    std::ifstream in(settingsFile(projectRoot));
    if (!in) return false;
    try {
        const nlohmann::json j = nlohmann::json::parse(in);
        if (!j.is_object()) return false;
        fromJson(j, projectRoot, info);
        return true;
    } catch (...) {
        return false;
    }
}

bool save(const std::string& projectRoot, const ProjectInfo& info, std::string* error) {
    nlohmann::json j = readSettings(projectRoot);
    toJson(info, j);
    return FileUtil::writeFileAtomically(settingsFile(projectRoot), j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n", error);
}

OpenResult prepareForOpen(const std::string& projectRoot, std::string& message) {
    message.clear();
    const fs::path file = settingsFile(projectRoot);
    std::string text;
    if (!FileUtil::readFile(file, text)) {
        message = "Bu klasörde project.json yok; MyEngine projesi değil.";
        return OpenResult::Invalid;
    }
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(text);
    } catch (const std::exception& e) {
        message = std::string("project.json okunamadı: ") + e.what();
        return OpenResult::Invalid;
    }
    if (!j.is_object()) {
        message = "project.json bir JSON nesnesi değil.";
        return OpenResult::Invalid;
    }
    ProjectInfo info;
    fromJson(j, projectRoot, info);

    if (info.formatVersion > kFormatVersion) {
        message = "Bu proje daha yeni bir MyEngine sürümüyle kaydedilmiş (" +
                  (info.engineVersion.empty() ? std::string("bilinmeyen sürüm")
                                              : info.engineVersion) +
                  "). Motoru güncellemen önerilir.";
        return OpenResult::NewerFormat;
    }

    const bool upgrade = info.formatVersion < kFormatVersion;
    if (upgrade) {
        // Göçten önce yedek: kullanıcı eski motora dönerse dosyası elinde olsun.
        std::error_code ec;
        const fs::path backupDir = fs::path(projectRoot) / ".myengine" / "yedek";
        fs::create_directories(backupDir, ec);
        const fs::path backup = backupDir /
            ("project-v" + std::to_string(info.formatVersion) + "-" + timestamp() + ".json");
        if (!FileUtil::writeFileAtomically(backup, text)) {
            message = "project.json yedeklenemedi; proje taşınmadı.";
            return OpenResult::Invalid;
        }
        // v0 → v1: ad, oyun ayarları ve sürüm alanları eklenir.
        info.formatVersion = kFormatVersion;
        if (info.game.title.empty()) info.game.title = info.name;
        if (info.game.bundleId.empty()) info.game.bundleId = "com.myengine." + slug(info.name);
    }
    if (!upgrade && info.engineVersion == engineVersion()) return OpenResult::Ok;

    info.engineVersion = engineVersion();
    toJson(info, j);
    std::string error;
    if (!FileUtil::writeFileAtomically(file, j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n", &error)) {
        // Salt okunur bir klasör açılabilir; sürüm damgası yazılamaması engel değil.
        if (upgrade) {
            message = "project.json güncellenemedi: " + error;
            return OpenResult::Invalid;
        }
        return OpenResult::Ok;
    }
    if (upgrade) {
        message = "Proje dosyası bu sürüme taşındı (eski dosya .myengine/yedek altında).";
        return OpenResult::Upgraded;
    }
    return OpenResult::Ok;
}

std::string slug(const std::string& name) {
    std::string out;
    bool dash = false;
    auto put = [&](char c) {
        if (c == '-') {
            if (!out.empty()) dash = true;
            return;
        }
        if (dash) { out += '-'; dash = false; }
        out += c;
    };
    for (size_t i = 0; i < name.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(name[i]);
        if (c < 0x80) {
            if (std::isalnum(c)) put(static_cast<char>(std::tolower(c)));
            else put('-');
            continue;
        }
        // Türkçe harfler ASCII karşılıklarına; diğer çok baytlı karakterler ayraç.
        const unsigned char d = i + 1 < name.size() ? static_cast<unsigned char>(name[i + 1]) : 0;
        char mapped = 0;
        if (c == 0xC3) {
            if (d == 0xA7 || d == 0x87) mapped = 'c';
            else if (d == 0xB6 || d == 0x96) mapped = 'o';
            else if (d == 0xBC || d == 0x9C) mapped = 'u';
        } else if (c == 0xC4) {
            if (d == 0x9F || d == 0x9E) mapped = 'g';
            else if (d == 0xB1 || d == 0xB0) mapped = 'i';
        } else if (c == 0xC5) {
            if (d == 0x9F || d == 0x9E) mapped = 's';
        }
        put(mapped ? mapped : '-');
        // Çok baytlı dizinin devam baytlarını atla.
        while (i + 1 < name.size() && (static_cast<unsigned char>(name[i + 1]) & 0xC0) == 0x80) ++i;
    }
    return out.empty() ? std::string("oyun") : out;
}

int compareVersions(const std::string& a, const std::string& b) {
    auto parts = [](const std::string& v) {
        std::vector<long> out;
        std::string cur;
        for (char c : v) {
            if (std::isdigit(static_cast<unsigned char>(c))) cur += c;
            else if (c == '.') { out.push_back(cur.empty() ? 0 : std::strtol(cur.c_str(), nullptr, 10)); cur.clear(); }
            else break;   // "3.14.0-beta" → 3.14.0
        }
        out.push_back(cur.empty() ? 0 : std::strtol(cur.c_str(), nullptr, 10));
        return out;
    };
    std::vector<long> pa = parts(a), pb = parts(b);
    const size_t n = std::max(pa.size(), pb.size());
    pa.resize(n, 0);
    pb.resize(n, 0);
    for (size_t i = 0; i < n; ++i)
        if (pa[i] != pb[i]) return pa[i] < pb[i] ? -1 : 1;
    return 0;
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
    // Dışa aktarılan oyunda sahneler pakettedir: VirtualFS paket ve diske bakar.
    if (!configured.empty() && VirtualFS::exists((root / configured).generic_u8string()))
        return configured;
    if (!configured.empty())
        LOG_WARN("project.json başlangıç sahnesi bulunamadı: " << configured);
    const std::vector<std::string> scenes = findSceneFiles(projectRoot);
    return scenes.empty() ? std::string{} : scenes.front();
}

} // namespace ProjectSettings
