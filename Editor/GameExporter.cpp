#include "Editor/GameExporter.h"
#include "Core/FileUtil.h"
#include "Core/Log.h"
#include "Core/PlatformPaths.h"
#include "Core/Process.h"
#include "Core/VirtualFS.h"
#include "ECS/ScriptModule.h"
#include "Editor/ScriptBuilder.h"
#include "Scene/ProjectSettings.h"
#include "nlohmann/json.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <sstream>

namespace fs = std::filesystem;
using json = nlohmann::json;

// ════════════════════════════════════════════════════════════════════════════
std::string GameExporter::selfExePath() {
    return PlatformPaths::executablePath().string();
}

fs::path GameExporter::playerTemplate() {
    std::error_code ec;
    if (const char* overridden = std::getenv("MYENGINE_PLAYER"); overridden && overridden[0])
        return overridden;
#if defined(__APPLE__)
    const fs::path name = "MyEnginePlayer.app";
#elif defined(_WIN32)
    const fs::path name = "MyEnginePlayer.exe";
#else
    const fs::path name = "MyEnginePlayer";
#endif
    if (const fs::path data = PlatformPaths::engineDataDirectory(); !data.empty()) {
        const fs::path packaged = data / "player" / name;
        if (fs::exists(packaged, ec)) return packaged;
    }
#ifdef MYENGINE_DEV_PLAYER
    if (fs::exists(MYENGINE_DEV_PLAYER, ec)) return MYENGINE_DEV_PLAYER;
#endif
    return {};
}

namespace {

// ── kopyalanacak varlık uzantıları (küçük harf) ─────────────────────────────
bool isAssetExt(std::string ext) {
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    static const std::set<std::string> ok = {
        ".json", ".tmj", ".tsj",
        ".png", ".jpg", ".jpeg", ".bmp",
        ".wav", ".mp3", ".ogg", ".flac",
        ".ttf", ".otf", ".glsl", ".metal", ".metallib", ".spv", ".shader",
        ".txt", ".csv",
    };
    return ok.count(ext) > 0;
}

// ── atlanacak geliştirme klasörleri ─────────────────────────────────────────
bool isSkippedDir(const std::string& name) {
    static const std::set<std::string> skip = {
        "build", "x64", "debug", "release", ".vs", ".git", ".vscode",
        "vendor", "docs", "tests", "export", "node_modules", "__pycache__",
        ".editor_play",   // editörün Oynat modu geçici klasörü
        ".myengine",      // script derleme çıktısı ve yedekler
        "dist", ".github", "tools", "scripts",
    };
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return skip.count(lower) > 0;
}

bool isSkippedFile(const std::string& name) {
    static const std::set<std::string> skip = {
        "game_boot.json", "imgui.ini", ".editor_play_tmp.json",
        "vcpkg.json", "vcpkg-configuration.json", "CMakePresets.json",
        "CMakeUserPresets.json", "compile_commands.json", "CMakeLists.txt",
    };
    return skip.count(name) > 0 || (!name.empty() && name[0] == '.');
}

std::string xmlEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c;
        }
    }
    return out;
}

// Dosya adı olarak güvenli: yol ayraçları ve denetim karakterleri atılır.
std::string safeFileName(const std::string& name) {
    std::string out;
    for (char c : name) {
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' ||
            c == '<' || c == '>' || c == '|' || static_cast<unsigned char>(c) < 0x20)
            continue;
        out += c;
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    while (!out.empty() && (out.front() == ' ' || out.front() == '.')) out.erase(out.begin());
    return out;
}

void progress(const ExportOptions& opt, const std::string& line) {
    LOG_INFO("Dışa aktarma: " << line);
    if (opt.onLine) opt.onLine(line);
}

#if defined(__APPLE__)
std::string readPlistValue(const fs::path& plist, const char* key) {
    std::string out;
    Process::capture({ "/usr/libexec/PlistBuddy", "-c", std::string("Print :") + key,
                       plist.string() }, out);
    return out;
}

std::string makeInfoPlist(const std::string& executable, const std::string& name,
                          const std::string& bundleId, const std::string& version,
                          const std::string& minSystem, bool hasIcon) {
    std::ostringstream p;
    p << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      << "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
         "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
      << "<plist version=\"1.0\">\n<dict>\n";
    auto kv = [&](const char* k, const std::string& v) {
        p << "    <key>" << k << "</key>\n    <string>" << xmlEscape(v) << "</string>\n";
    };
    kv("CFBundleDevelopmentRegion", "tr");
    kv("CFBundleDisplayName", name);
    kv("CFBundleName", name);
    kv("CFBundleExecutable", executable);
    kv("CFBundleIdentifier", bundleId);
    kv("CFBundleInfoDictionaryVersion", "6.0");
    kv("CFBundlePackageType", "APPL");
    kv("CFBundleShortVersionString", version);
    kv("CFBundleVersion", version);
    if (!minSystem.empty()) kv("LSMinimumSystemVersion", minSystem);
    kv("LSApplicationCategoryType", "public.app-category.games");
    kv("NSPrincipalClass", "NSApplication");
    if (hasIcon) kv("CFBundleIconFile", "AppIcon");
    p << "    <key>NSHighResolutionCapable</key>\n    <true/>\n"
      << "    <key>NSSupportsAutomaticGraphicsSwitching</key>\n    <true/>\n"
      << "</dict>\n</plist>\n";
    return p.str();
}

// PNG → AppIcon.icns (macOS'un kendi sips ve iconutil araçlarıyla).
bool makeIcns(const fs::path& png, const fs::path& icns, std::string& error) {
    std::error_code ec;
    const fs::path work = fs::temp_directory_path(ec) / ("myengine_icon_" +
        std::to_string(std::hash<std::string>{}(icns.string())) + ".iconset");
    fs::remove_all(work, ec);
    fs::create_directories(work, ec);
    struct Size { int px; const char* name; };
    const Size sizes[] = {
        { 16, "icon_16x16.png" }, { 32, "icon_16x16@2x.png" }, { 32, "icon_32x32.png" },
        { 64, "icon_32x32@2x.png" }, { 128, "icon_128x128.png" }, { 256, "icon_128x128@2x.png" },
        { 256, "icon_256x256.png" }, { 512, "icon_256x256@2x.png" }, { 512, "icon_512x512.png" },
        { 1024, "icon_512x512@2x.png" },
    };
    for (const Size& s : sizes) {
        const std::string px = std::to_string(s.px);
        std::string out;
        if (Process::capture({ "/usr/bin/sips", "-s", "format", "png", "-z", px, px, png.string(),
                               "--out", (work / s.name).string() }, out) != 0) {
            error = "ikon ölçeklenemedi (PNG mi?): " + png.filename().string();
            fs::remove_all(work, ec);
            return false;
        }
    }
    std::string out;
    const int code = Process::capture({ "/usr/bin/iconutil", "-c", "icns", work.string(), "-o",
                                        icns.string() }, out);
    fs::remove_all(work, ec);
    if (code != 0) {
        error = "ikon dosyası oluşturulamadı: " + out;
        return false;
    }
    return true;
}
#endif

} // namespace

// ════════════════════════════════════════════════════════════════════════════
std::vector<std::pair<std::string, fs::path>>
GameExporter::collectAssets(const fs::path& projectRoot, const fs::path& excludeDir) {
    std::vector<std::pair<std::string, fs::path>> out;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(
             projectRoot, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        const fs::path& p = it->path();
        std::error_code typeEc;
        if (it->is_directory(typeEc)) {
            const std::string dname = p.filename().string();
            const fs::path pc = fs::weakly_canonical(p, typeEc);
            const bool insideOut = !excludeDir.empty() && FileUtil::isInside(pc, excludeDir);
            if (isSkippedDir(dname) || (!dname.empty() && dname[0] == '.') || insideOut)
                it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(typeEc)) continue;
        const std::string fname = p.filename().string();
        if (isSkippedFile(fname) || !isAssetExt(p.extension().string())) continue;
        const fs::path rel = p.lexically_relative(projectRoot);
        if (rel.empty()) continue;
        out.emplace_back(rel.generic_string(), p);
    }
    std::sort(out.begin(), out.end());
    return out;
}

// ════════════════════════════════════════════════════════════════════════════
bool GameExporter::run(const ExportOptions& opt, std::string& summary, std::string& err,
                       ExportReport* report) {
    err.clear(); summary.clear();
    ExportReport rep;
    std::error_code ec;

    if (opt.scene.empty()) { err = "Başlangıç sahnesi boş."; return false; }
    const std::string appName = safeFileName(opt.exeName);
    if (appName.empty() || appName != opt.exeName) {
        err = "Uygulama adı boş ya da geçersiz karakter içeriyor ( / \\ : * ? \" < > | ).";
        return false;
    }
    if (opt.width < 320 || opt.height < 240 ||
        opt.width > 16384 || opt.height > 16384) {
        err = "Çözünürlük 320x240 ile 16384x16384 arasında olmalı.";
        return false;
    }

    // ── 0) Yollar ───────────────────────────────────────────────────────
    fs::path requestedRoot = opt.projectRoot.empty()
                           ? fs::current_path(ec) : fs::u8path(opt.projectRoot);
    if (ec) { err = "Proje klasörü belirlenemedi."; return false; }
    requestedRoot = fs::absolute(requestedRoot, ec);
    const fs::path projectRoot = ec ? fs::path{} : fs::weakly_canonical(requestedRoot, ec);
    if (ec || projectRoot.empty() || !fs::is_directory(projectRoot, ec)) {
        err = "Proje klasörü bulunamadı.";
        return false;
    }
    const fs::path requestedOut = fs::u8path(opt.outDir);
    fs::path out = requestedOut.is_absolute() ? requestedOut : projectRoot / requestedOut;
    out = fs::absolute(out, ec);
    if (ec) { err = "Hedef yol geçersiz."; return false; }

    // Paketteki sahne yolu proje-göreli ve taşınabilir olmalı.
    const fs::path requestedScene = fs::u8path(opt.scene);
    fs::path scenePath = requestedScene.is_absolute() ? requestedScene : projectRoot / requestedScene;
    scenePath = fs::weakly_canonical(scenePath, ec);
    if (ec || !fs::is_regular_file(scenePath, ec) || !FileUtil::isInside(scenePath, projectRoot)) {
        err = "Başlangıç sahnesi proje içinde bulunamadı.";
        return false;
    }
    const std::string bootScene = scenePath.lexically_relative(projectRoot).generic_string();

    fs::path iconPng;
    if (!opt.icon.empty()) {
        const fs::path requested = fs::u8path(opt.icon);
        iconPng = fs::weakly_canonical(requested.is_absolute() ? requested : projectRoot / requested, ec);
        if (ec || !fs::is_regular_file(iconPng, ec)) {
            err = "İkon dosyası bulunamadı: " + opt.icon;
            return false;
        }
    }

    // ── 1) Script'ler (Release) ─────────────────────────────────────────
    fs::path scriptModule;
    if (ScriptBuilder::supported() && !ScriptBuilder::findSources(projectRoot).empty()) {
        progress(opt, "Script'ler derleniyor (Release)...");
        ScriptBuilder::Request request;
        request.projectRoot = projectRoot;
        request.config = ScriptBuilder::Config::Release;
        const ScriptBuilder::Result built = ScriptBuilder::build(request, opt.onLine);
        if (built.ok) {
            scriptModule = built.module;
        } else if (built.toolchainMissing) {
            // Derleyici yok: kaynaklardan yeni hazır modül (şablonla gelen) varsa o.
            const fs::path prebuilt = ScriptBuilder::defaultModulePath(projectRoot,
                                                                       ScriptBuilder::Config::Debug);
            bool fresh = ScriptBuilder::moduleCompatible(prebuilt);
            if (fresh) {
                const auto moduleTime = fs::last_write_time(prebuilt, ec);
                for (const fs::path& src : ScriptBuilder::findSources(projectRoot))
                    if (fs::last_write_time(src, ec) > moduleTime) fresh = false;
            }
            if (!fresh) { err = built.error; return false; }
            progress(opt, "Derleyici yok: hazır derlenmiş script modülü kullanılıyor.");
            scriptModule = prebuilt;
        } else {
            err = "Script'ler derlenemedi: " + built.error;
            return false;
        }
        rep.scripts = true;
    }

    fs::create_directories(out, ec);
    if (ec) { err = "Hedef klasör oluşturulamadı: " + out.string(); return false; }
    const fs::path outCanon = fs::weakly_canonical(out, ec);

    // ── 2) Varlıklar + açılış ayarı → paket girdileri ───────────────────
    std::vector<PakWriter::Entry> entries;
    for (const auto& [name, source] : collectAssets(projectRoot, outCanon))
        entries.push_back(PakWriter::Entry{ name, source, {} });
    rep.assets = static_cast<int>(entries.size());
    {
        json boot;
        boot["scene"]      = bootScene;
        boot["title"]      = opt.title;
        boot["width"]      = opt.width;
        boot["height"]     = opt.height;
        boot["fullscreen"] = opt.fullscreen;
        boot["version"]    = opt.version;
        entries.push_back(PakWriter::Entry{ "game_boot.json", {}, boot.dump(2) });
    }

#if defined(__APPLE__)
    // ── 3) macOS: oyun çalıştırıcısından .app ───────────────────────────
    const fs::path player = playerTemplate();
    if (player.empty()) {
        err = "Oyun çalıştırıcısı (MyEnginePlayer.app) bulunamadı; MyEngine kurulumu eksik.";
        return false;
    }
    const fs::path app = out / fs::u8path(appName + ".app");
    if (fs::exists(app, ec)) {
        // Yalnız daha önce bizim ürettiğimiz bir uygulamanın üstüne yazılır.
        if (!fs::exists(app / "Contents" / "Info.plist", ec)) {
            err = "Hedefte aynı adlı başka bir dosya var: " + app.string();
            return false;
        }
        fs::remove_all(app, ec);
        if (ec) { err = "Eski uygulama silinemedi: " + ec.message(); return false; }
    }
    progress(opt, "Uygulama hazırlanıyor...");
    fs::copy(player, app, fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
    if (ec) { err = "Oyun çalıştırıcısı kopyalanamadı: " + ec.message(); return false; }

    const fs::path contents = app / "Contents";
    fs::create_directories(contents / "Resources", ec);
    const std::string templateExe = readPlistValue(player / "Contents" / "Info.plist",
                                                   "CFBundleExecutable");
    const std::string minSystem = readPlistValue(player / "Contents" / "Info.plist",
                                                 "LSMinimumSystemVersion");
    const fs::path exeFrom = contents / "MacOS" / (templateExe.empty() ? "MyEnginePlayer" : templateExe);
    const fs::path exeTo = contents / "MacOS" / fs::u8path(appName);
    if (exeFrom != exeTo) {
        fs::rename(exeFrom, exeTo, ec);
        if (ec) { err = "Çalıştırıcı adlandırılamadı: " + ec.message(); return false; }
    }

    bool hasIcon = fs::exists(contents / "Resources" / "AppIcon.icns", ec);
    if (!iconPng.empty()) {
        progress(opt, "İkon hazırlanıyor...");
        std::string iconError;
        if (!makeIcns(iconPng, contents / "Resources" / "AppIcon.icns", iconError)) {
            err = iconError;
            return false;
        }
        hasIcon = true;
    }
    const std::string bundleId = opt.bundleId.empty()
        ? "com.myengine." + ProjectSettings::slug(appName) : opt.bundleId;
    if (!FileUtil::writeFileAtomically(contents / "Info.plist",
            makeInfoPlist(appName, opt.title.empty() ? appName : opt.title, bundleId,
                          opt.version.empty() ? "1.0.0" : opt.version, minSystem, hasIcon), &err))
        return false;

    progress(opt, "Varlıklar paketleniyor (" + std::to_string(rep.assets) + " dosya)...");
    if (!PakWriter::write(contents / "Resources" / "game.pak", entries, err, false, &rep.packBytes)) {
        err = "Paket yazılamadı: " + err;
        return false;
    }
    if (!scriptModule.empty()) {
        fs::create_directories(contents / "Frameworks", ec);
        fs::copy_file(scriptModule, contents / "Frameworks" / ScriptModule::defaultFileName(),
                      fs::copy_options::overwrite_existing, ec);
        if (ec) { err = "Script modülü kopyalanamadı: " + ec.message(); return false; }
    }

    // Ad-hoc imza: Apple Silicon imzasız kodu çalıştırmaz; içerik değişti.
    progress(opt, "İmzalanıyor...");
    {
        std::string signOut;
        const int code = Process::capture({ "/usr/bin/codesign", "--force", "--deep", "--sign", "-",
                                            "--timestamp=none", app.string() }, signOut);
        if (code != 0) {
            err = "Uygulama imzalanamadı: " + signOut;
            return false;
        }
    }
    rep.app = app;

    if (opt.zip) {
        progress(opt, "Paylaşım dosyası (.zip) hazırlanıyor...");
        const fs::path zip = out / fs::u8path(appName + "-macOS.zip");
        fs::remove(zip, ec);
        std::string zipOut;
        if (Process::capture({ "/usr/bin/ditto", "-c", "-k", "--sequesterRsrc", "--keepParent",
                               app.string(), zip.string() }, zipOut) != 0) {
            err = "Zip oluşturulamadı: " + zipOut;
            return false;
        }
        rep.zip = zip;
    }
#else
    // ── 3) Windows / Linux: <Ad>/ klasörü: çalıştırıcı (paket sonunda) + DLL'ler ──
    const fs::path selfP = fs::u8path(selfExePath());
    fs::path runtimeSource = playerTemplate();
    if (runtimeSource.empty()) runtimeSource = selfP;   // script'leri gömülü motor
    const fs::path gameDir = out / fs::u8path(appName);
    if (fs::exists(gameDir, ec) && !fs::is_directory(gameDir, ec)) {
        err = "Hedefte aynı adlı bir dosya var: " + gameDir.string();
        return false;
    }
    fs::create_directories(gameDir, ec);
#if defined(_WIN32)
    const fs::path exeDst = gameDir / fs::u8path(appName + ".exe");
#else
    const fs::path exeDst = gameDir / fs::u8path(appName);
#endif
    progress(opt, "Uygulama hazırlanıyor...");
    fs::copy_file(runtimeSource, exeDst, fs::copy_options::overwrite_existing, ec);
    if (ec) { err = "Çalıştırıcı kopyalanamadı: " + ec.message(); return false; }
#if !defined(_WIN32)
    fs::permissions(exeDst, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                    fs::perm_options::add, ec);
#endif
    // Çalıştırıcının yanındaki DLL'ler: motor (MyEngineCore.dll), SDL2, Box2D...
    int dlls = 0;
    for (const auto& e : fs::directory_iterator(runtimeSource.parent_path(), ec)) {
        if (!e.is_regular_file()) continue;
        std::string x = e.path().extension().string();
        std::transform(x.begin(), x.end(), x.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (x != ".dll") continue;
        if (e.path().filename() == ScriptModule::defaultFileName()) continue;
        std::error_code copyEc;
        fs::copy_file(e.path(), gameDir / e.path().filename(), fs::copy_options::overwrite_existing, copyEc);
        if (!copyEc) ++dlls;
    }
    progress(opt, "Varlıklar paketleniyor (" + std::to_string(rep.assets) + " dosya)...");
    if (!PakWriter::write(exeDst, entries, err, /*append=*/true, &rep.packBytes)) {
        err = "Paket yazılamadı: " + err;
        return false;
    }
    if (!scriptModule.empty()) {
        fs::copy_file(scriptModule, gameDir / ScriptModule::defaultFileName(),
                      fs::copy_options::overwrite_existing, ec);
        if (ec) { err = "Script modülü kopyalanamadı: " + ec.message(); return false; }
    } else {
        fs::remove(gameDir / ScriptModule::defaultFileName(), ec);   // eski dışa aktarmadan kalan
    }
    rep.app = exeDst;
    (void)dlls;

#if defined(_WIN32)
    if (opt.zip) {
        // Windows 10'dan beri tar.exe zip yazabilir (-a: uzantıdan biçim).
        progress(opt, "Paylaşım dosyası (.zip) hazırlanıyor...");
        const fs::path zip = out / fs::u8path(appName + "-Windows.zip");
        fs::remove(zip, ec);
        std::string zipOut;
        if (Process::capture({ "tar.exe", "-a", "-c", "-f", zip.string(), "-C", out.string(),
                               appName }, zipOut) != 0) {
            err = "Zip oluşturulamadı: " + zipOut;
            return false;
        }
        rep.zip = zip;
    }
#endif
#endif

    char buf[512];
    std::snprintf(buf, sizeof(buf), "%s — %d varlık (%.1f MB)%s",
                  rep.app.filename().string().c_str(), rep.assets,
                  static_cast<double>(rep.packBytes) / (1024.0 * 1024.0),
                  rep.scripts ? ", script'ler derlendi" : "");
    summary = buf;
    if (report) *report = rep;
    LOG_INFO("Dışa aktarma tamam: " << rep.app.string());
    return true;
}
