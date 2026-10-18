#include "Editor/Tools/ScriptBuilder.h"
#include "Core/FileUtil.h"
#include "Platform/PlatformPaths.h"
#include "Platform/Process.h"
#include "Gameplay/ScriptModule.h"
#include "Scene/ProjectSettings.h"
#include "nlohmann/json.hpp"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sstream>
#include <thread>

namespace fs = std::filesystem;

namespace ScriptBuilder {

// ════════════════════════════════════════════════════════════════════════════
//  SDK
// ════════════════════════════════════════════════════════════════════════════
fs::path sdkFile() {
    std::error_code ec;
    if (const char* overridden = std::getenv("MYENGINE_SCRIPT_SDK"); overridden && overridden[0])
        return fs::u8path(overridden);
    // Paketlenmiş uygulama: <motor verisi>/sdk/script_sdk.txt
    if (const fs::path data = PlatformPaths::engineDataDirectory(); !data.empty()) {
        const fs::path packaged = data / "sdk" / "script_sdk.txt";
        if (fs::is_regular_file(packaged, ec)) return packaged;
    }
#ifdef MYENGINE_DEV_SCRIPT_SDK
    // Geliştirme: CMake'in derleme klasörüne yazdığı dosya (kaynak ağacı başlıkları).
    if (fs::is_regular_file(fs::u8path(MYENGINE_DEV_SCRIPT_SDK), ec))
        return fs::u8path(MYENGINE_DEV_SCRIPT_SDK);
#endif
    return {};
}

bool parseSdk(const std::string& text, const fs::path& baseDir, Sdk& out, std::string& error) {
    out = Sdk{};
    std::istringstream in(text);
    std::string line;
    int lineNo = 0;
    auto resolve = [&](const std::string& value) {
        const fs::path p = fs::u8path(value);
        return (p.is_absolute() ? p : baseDir / p).lexically_normal().string();
    };
    while (std::getline(in, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const size_t space = line.find(' ');
        const std::string key = line.substr(0, space);
        const std::string value = space == std::string::npos ? std::string{} : line.substr(space + 1);
        if (value.empty()) continue;
        if (key == "version") out.version = value;
        else if (key == "std") out.std = value;
        else if (key == "target") out.deploymentTarget = value;
        else if (key == "arch") out.archs.push_back(value);
        else if (key == "include") out.includeDirs.push_back(resolve(value));
        else if (key == "system") out.systemDirs.push_back(resolve(value));
        else if (key == "define") out.defines.push_back(value);
        else if (key == "option") out.options.push_back(value);
        else if (key == "link") out.linkOptions.push_back(value);
        else if (key == "lib") out.libs.push_back(resolve(value));
        else {
            error = "script SDK satır " + std::to_string(lineNo) + ": bilinmeyen anahtar '" + key + "'";
            return false;
        }
    }
    if (out.includeDirs.empty()) {
        error = "script SDK'sında başlık klasörü yok";
        return false;
    }
    return true;
}

bool loadSdk(Sdk& out, std::string& error) {
    const fs::path file = sdkFile();
    std::string text;
    if (file.empty() || !FileUtil::readFile(file, text)) {
        error = "Motorun script SDK'sı bulunamadı (kurulum eksik olabilir).";
        return false;
    }
    if (!parseSdk(text, file.parent_path(), out, error)) return false;
    out.file = file;
    return true;
}

// ════════════════════════════════════════════════════════════════════════════
//  Derleyici
// ════════════════════════════════════════════════════════════════════════════
namespace {
std::mutex g_toolchainMutex;
bool       g_toolchainFound = false;
Toolchain  g_toolchain;

#if defined(_WIN32)
// vcvars64 ortamının PATH'inde bir aracı bulur.
std::string findInPath(const std::vector<std::string>& env, const char* exe) {
    for (const std::string& e : env) {
        if (e.size() < 5) continue;
        std::string key = e.substr(0, 5);
        std::transform(key.begin(), key.end(), key.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (key != "PATH=") continue;
        std::stringstream dirs(e.substr(5));
        std::string dir;
        while (std::getline(dirs, dir, ';')) {
            // Göreli girdiler (ör. ".") çalışma klasörünü, yani açık projeyi gösterir: atlanır.
            if (dir.empty() || !fs::u8path(dir).is_absolute()) continue;
            std::error_code ec;
            const fs::path candidate = fs::u8path(dir) / exe;
            if (fs::is_regular_file(candidate, ec)) return candidate.string();
        }
    }
    return {};
}

bool findMsvc(Toolchain& t, std::string& error) {
    const char* hint = "Script'leri derlemek için Visual Studio Build Tools (\"C++ ile masaüstü "
                       "geliştirme\") gerekir. Yardım > Script derleyicisini kur.";
    const char* pf86 = std::getenv("ProgramFiles(x86)");
    const fs::path vswhere = fs::u8path(pf86 ? pf86 : "C:\\Program Files (x86)") /
                             "Microsoft Visual Studio" / "Installer" / "vswhere.exe";
    std::error_code ec;
    if (!fs::is_regular_file(vswhere, ec)) { error = hint; return false; }
    std::string install;
    if (Process::capture({ vswhere.string(), "-latest", "-products", "*", "-requires",
                           "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                           "-property", "installationPath" }, install) != 0 || install.empty()) {
        error = hint;
        return false;
    }
    install = install.substr(0, install.find('\n'));
    const fs::path vcvars = fs::u8path(install) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat";
    if (!fs::is_regular_file(vcvars, ec)) { error = hint; return false; }
    // vcvars64 ortamı: geçici bir .bat çağırıp "set" çıktısını okur.
    const fs::path bat = fs::temp_directory_path(ec) / "myengine_vcvars.bat";
    if (!FileUtil::writeFileAtomically(bat, "@call \"" + vcvars.string() + "\" >nul 2>&1\r\n@set\r\n")) {
        error = "Derleyici ortamı hazırlanamadı.";
        return false;
    }
    std::string envText;
    Process::capture({ "cmd.exe", "/d", "/c", bat.string() }, envText);
    std::istringstream lines(envText);
    std::string line;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.find('=') != std::string::npos && line[0] != '=') t.environment.push_back(line);
    }
    // Derleyici iletileri İngilizce: hata/uyarı ayıklama dile bağlı olmasın
    // (Türkçe Visual Studio "hata C2065" yazar).
    t.environment.push_back("VSLANG=1033");
    t.compiler = findInPath(t.environment, "cl.exe");
    t.linker = findInPath(t.environment, "link.exe");
    if (t.compiler.empty() || t.linker.empty()) { error = hint; return false; }
    std::string banner;
    Process::capture({ t.compiler }, banner, t.environment);   // cl sürüm satırını yazar
    t.version = banner.substr(0, banner.find('\n'));
    t.msvc = true;
    return true;
}
#endif
} // namespace

bool supported() {
    return ScriptModule::enabled();
}

const char* toolchainHint() {
#if defined(_WIN32)
    return "Visual Studio Build Tools'u kurun: iş yükü \"C++ ile masaüstü geliştirme\". "
           "Kurulum bitince editör script'leri kendiliğinden derler.";
#elif defined(__APPLE__)
    return "Xcode Komut Satırı Araçları'nı kurun (Terminal: xcode-select --install). "
           "Kurulum bitince editör script'leri kendiliğinden derler.";
#else
    return "Bir C++ derleyicisi kurun (g++ ya da clang++).";
#endif
}

bool findToolchain(Toolchain& out, std::string& error) {
    std::lock_guard<std::mutex> lock(g_toolchainMutex);
    if (g_toolchainFound) {
        out = g_toolchain;
        return true;
    }
    Toolchain t;
#if defined(_WIN32)
    if (!findMsvc(t, error)) return false;
#else
    if (const char* cxx = std::getenv("MYENGINE_CXX"); cxx && cxx[0]) t.compiler = cxx;
  #if defined(__APPLE__)
    std::string text;
    // xcode-select -p kurulum penceresi açmadan araçların varlığını söyler.
    if (t.compiler.empty() &&
        (Process::capture({ "/usr/bin/xcode-select", "-p" }, text) != 0 || text.empty())) {
        error = "C++ derleyicisi bulunamadı. Script'leri derlemek için Xcode Komut Satırı "
                "Araçları gerekir (bir kez kurulur). Yardım > Script derleyicisini kur "
                "ya da Terminal'de: xcode-select --install";
        return false;
    }
    if (t.compiler.empty()) {
        if (Process::capture({ "/usr/bin/xcrun", "--find", "clang++" }, text) != 0 || text.empty()) {
            error = "clang++ bulunamadı (xcrun --find clang++ başarısız). Xcode Komut Satırı "
                    "Araçlarını yeniden kurmayı deneyin: xcode-select --install";
            return false;
        }
        t.compiler = text;
    }
    if (Process::capture({ "/usr/bin/xcrun", "--show-sdk-path" }, text) == 0) t.sysroot = text;
  #else
    if (t.compiler.empty()) t.compiler = "c++";
  #endif
    std::string version;
    if (Process::capture({ t.compiler, "--version" }, version) != 0) {
        error = "Derleyici çalıştırılamadı: " + t.compiler;
        return false;
    }
    t.version = version.substr(0, version.find('\n'));
#endif
    g_toolchain = t;
    g_toolchainFound = true;
    out = t;
    return true;
}

void requestToolchainInstall() {
#if defined(__APPLE__)
    // Arka planda: Apple'ın kurulum penceresi açılır, editör beklemez.
    std::thread([] { Process::run({ "/usr/bin/xcode-select", "--install" }); }).detach();
#elif defined(_WIN32)
    std::thread([] {
        // winget (Windows 10 1809+ / 11) varsa Build Tools C++ iş yüküyle kurulur:
        // ayrı bir pencerede winget, ardından ilerlemeyi gösteren Visual Studio
        // Installer açılır (yönetici izni ister). Yoksa indirme sayfası.
        std::string out;
        if (Process::capture({ "winget", "--version" }, out) == 0) {
            Process::run({ "cmd.exe", "/c", "start", "MyEngine - C++ derleyicisi kurulumu",
                           "winget", "install", "--id", "Microsoft.VisualStudio.2022.BuildTools", "-e",
                           "--accept-package-agreements", "--accept-source-agreements", "--override",
                           "--passive --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended" });
            return;
        }
        Process::run({ "explorer.exe", "https://visualstudio.microsoft.com/visual-cpp-build-tools/" });
    }).detach();
#endif
}

// ════════════════════════════════════════════════════════════════════════════
//  Dosyalar
// ════════════════════════════════════════════════════════════════════════════
const char* moduleFileName() { return ScriptModule::defaultFileName(); }

std::vector<fs::path> findSources(const fs::path& projectRoot) {
    std::vector<fs::path> out;
    std::error_code ec;
    const fs::path dir = projectRoot / "Scripts";
    if (!fs::is_directory(dir, ec)) return out;
    for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (!name.empty() && name[0] == '.') {
            if (it->is_directory()) it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file()) continue;
        std::string ext = it->path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext == ".cpp" || ext == ".cc" || ext == ".cxx") out.push_back(it->path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

fs::path buildDirectory(const fs::path& projectRoot, Config config) {
    return projectRoot / ".myengine" / "build" / (config == Config::Debug ? "debug" : "release");
}

fs::path defaultModulePath(const fs::path& projectRoot, Config config) {
    return buildDirectory(projectRoot, config) / moduleFileName();
}

namespace {

std::string fnv1a(const std::string& text) {
    std::uint64_t h = 1469598103934665603ull;
    for (unsigned char c : text) { h ^= c; h *= 1099511628211ull; }
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return buf;
}

// clang/gcc -MD çıktısı: "hedef.o: a.cpp b.h \
//   c\ d.h". Kaçışlı boşluklar ve satır devamları çözülür.
std::vector<std::string> parseMakeDeps(const std::string& text) {
    std::vector<std::string> tokens;
    std::string cur;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\\' && i + 1 < text.size()) {
            const char n = text[i + 1];
            if (n == '\n') { ++i; continue; }
            if (n == '\r' && i + 2 < text.size() && text[i + 2] == '\n') { i += 2; continue; }
            if (n == ' ' || n == '#' || n == '\\') { cur += n; ++i; continue; }
        }
        if (c == '$' && i + 1 < text.size() && text[i + 1] == '$') { cur += '$'; ++i; continue; }
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            if (!cur.empty()) { tokens.push_back(cur); cur.clear(); }
            continue;
        }
        cur += c;
    }
    if (!cur.empty()) tokens.push_back(cur);
    // İlk belirteç hedef ("x.o:"), geri kalanlar bağımlılık.
    std::vector<std::string> deps;
    bool afterTarget = false;
    for (const std::string& t : tokens) {
        if (!afterTarget) {
            if (!t.empty() && t.back() == ':') afterTarget = true;
            continue;
        }
        if (t == ":") continue;
        deps.push_back(t);
    }
    return deps;
}

// MSVC /sourceDependencies JSON'u: Data.Source + Data.Includes.
std::vector<std::string> parseMsvcDeps(const std::string& text) {
    std::vector<std::string> deps;
    try {
        const nlohmann::json j = nlohmann::json::parse(text);
        const nlohmann::json& data = j.at("Data");
        deps.push_back(data.at("Source").get<std::string>());
        for (const auto& inc : data.at("Includes")) deps.push_back(inc.get<std::string>());
    } catch (...) {
        deps.clear();
    }
    return deps;
}

bool objectUpToDate(const fs::path& object, const fs::path& depFile, bool msvc) {
    std::error_code ec;
    if (!fs::is_regular_file(object, ec)) return false;
    const auto objTime = fs::last_write_time(object, ec);
    if (ec) return false;
    std::string text;
    if (!FileUtil::readFile(depFile, text)) return false;
    const std::vector<std::string> deps = msvc ? parseMsvcDeps(text) : parseMakeDeps(text);
    if (deps.empty()) return false;
    for (const std::string& dep : deps) {
        std::error_code depEc;
        const auto t = fs::last_write_time(fs::u8path(dep), depEc);
        if (depEc || t > objTime) return false;   // silinen ya da değişen başlık
    }
    return true;
}

struct Plan {
    Sdk sdk;
    Toolchain tool;
    std::vector<std::string> compileFlags;   // kaynak/obj hariç
    std::vector<std::string> linkFlags;
    std::string key;                         // bayraklar + derleyici
    fs::path buildDir, objDir, module;
    std::vector<fs::path> sources, objects, depFiles;
};

// Her modüle eklenen üretilmiş kaynak: motor modülü yüklerken bu kimliği
// kendi değerleriyle karşılaştırır (Gameplay/ModuleAbi.h, Faz B9d).
constexpr const char* kModuleAbiFile = "myengine_module_abi.cpp";
constexpr const char* kModuleAbiSource = R"(// ScriptBuilder üretti: script modülünün ABI kimliği (Gameplay/ModuleAbi.h).
#include "Gameplay/ModuleAbi.h"

extern "C"
#if defined(_WIN32)
__declspec(dllexport)
#else
__attribute__((visibility("default")))
#endif
const MyEngineModuleAbi* myengine_module_abi() {
    static const MyEngineModuleAbi abi = ModuleAbi::current();
    return &abi;
}
)";

bool makePlan(const Request& req, Plan& plan, Result& result) {
    plan.sources = findSources(req.projectRoot);
    result.sourceCount = static_cast<int>(plan.sources.size());
    if (plan.sources.empty()) {
        result.noScripts = true;
        return true;
    }
    std::string error;
    if (!findToolchain(plan.tool, error)) {
        result.toolchainMissing = true;
        result.error = error;
        return false;
    }
    if (!loadSdk(plan.sdk, error)) {
        result.error = error;
        return false;
    }
    const bool msvc = plan.tool.msvc;
    std::vector<std::string>& f = plan.compileFlags;
    std::vector<std::string>& l = plan.linkFlags;
    const bool debug = req.config == Config::Debug;

    if (msvc) {
        // Çalışma zamanı kütüphanesi (/MD ya da /MDd) SDK'dan gelir: motorla aynı
        // olmalı, yoksa modüller arası std::string/vector düzeni uyuşmaz.
        f = { "/nologo", "/c", "/EHsc", "/std:" + plan.sdk.std, "/utf-8", "/permissive-",
              "/Zc:__cplusplus", "/bigobj", "/W3", "/wd4251", "/wd4275" };
        if (debug) { f.push_back("/Od"); f.push_back("/Z7"); }
        else { f.push_back("/O2"); f.push_back("/DNDEBUG"); }
        for (const std::string& d : plan.sdk.defines) f.push_back("/D" + d);
        for (const std::string& o : plan.sdk.options) f.push_back(o);
        f.push_back("/I" + (req.projectRoot / "Scripts").string());
        f.push_back("/I" + req.projectRoot.string());
        for (const std::string& d : plan.sdk.includeDirs) f.push_back("/I" + d);
        if (!plan.sdk.systemDirs.empty()) f.push_back("/external:W0");
        for (const std::string& d : plan.sdk.systemDirs) { f.push_back("/external:I"); f.push_back(d); }

        l = { "/nologo", "/DLL", "/INCREMENTAL:NO" };
        if (debug) l.push_back("/DEBUG");
        for (const std::string& o : plan.sdk.linkOptions) l.push_back(o);
        for (const std::string& lib : plan.sdk.libs) l.push_back(lib);
    } else {
        const std::vector<std::string> archs = req.archs.empty() ? plan.sdk.archs : req.archs;
        f.push_back("-std=" + plan.sdk.std);
#if defined(__APPLE__)
        // Editörde (Debug) yalnız bu makinenin mimarisi: hızlı. Dışa aktarmada
        // (Release) SDK'nın bütün mimarileri: oyun Intel ve Apple Silicon'da çalışır.
        if (!debug || !req.archs.empty())
            for (const std::string& a : archs) { f.push_back("-arch"); f.push_back(a); }
        if (!plan.sdk.deploymentTarget.empty())
            f.push_back("-mmacosx-version-min=" + plan.sdk.deploymentTarget);
        if (!plan.tool.sysroot.empty()) { f.push_back("-isysroot"); f.push_back(plan.tool.sysroot); }
#endif
        f.push_back("-fPIC");
        if (debug) { f.push_back("-O0"); f.push_back("-g"); }
        else { f.push_back("-O2"); f.push_back("-DNDEBUG"); }
        for (const std::string& d : plan.sdk.defines) f.push_back("-D" + d);
        for (const std::string& o : plan.sdk.options) f.push_back(o);
        // Proje kökü ve Scripts/ de include yolunda: script'ler birbirinin başlığını bulur.
        f.push_back("-I" + (req.projectRoot / "Scripts").string());
        f.push_back("-I" + req.projectRoot.string());
        for (const std::string& d : plan.sdk.includeDirs) f.push_back("-I" + d);
        for (const std::string& d : plan.sdk.systemDirs) { f.push_back("-isystem"); f.push_back(d); }

#if defined(__APPLE__)
        if (!debug || !req.archs.empty())
            for (const std::string& a : archs) { l.push_back("-arch"); l.push_back(a); }
        if (!plan.sdk.deploymentTarget.empty())
            l.push_back("-mmacosx-version-min=" + plan.sdk.deploymentTarget);
        if (!plan.tool.sysroot.empty()) { l.push_back("-isysroot"); l.push_back(plan.tool.sysroot); }
        l.push_back("-bundle");
        // Motor sembolleri modülü yükleyen uygulamadan gelir.
        l.push_back("-undefined");
        l.push_back("dynamic_lookup");
#else
        l.push_back("-shared");
#endif
        for (const std::string& o : plan.sdk.linkOptions) l.push_back(o);
        for (const std::string& lib : plan.sdk.libs) l.push_back(lib);
    }

    plan.buildDir = buildDirectory(req.projectRoot, req.config);
    plan.objDir = plan.buildDir / "obj";
    // ABI kaynağı yalnız değişince yazılır: değişmeyen dosya yeniden derlenmez.
    const fs::path abiSource = plan.buildDir / kModuleAbiFile;
    std::string existing;
    std::error_code abiEc;
    fs::create_directories(plan.buildDir, abiEc);
    if (!FileUtil::readFile(abiSource, existing) || existing != kModuleAbiSource)
        FileUtil::writeFileAtomically(abiSource, kModuleAbiSource);
    plan.sources.push_back(abiSource);
    plan.module = req.output.empty() ? defaultModulePath(req.projectRoot, req.config) : req.output;
    // Motor sürümü de anahtarda: güncellemeden sonra her şey yeniden derlenir.
    std::string keyText = std::string(ProjectSettings::engineVersion()) + "\n" +
                          plan.tool.compiler + "\n" + plan.tool.version + "\n";
    for (const std::string& s : f) keyText += s + "\n";
    keyText += "--\n";
    for (const std::string& s : l) keyText += s + "\n";
    plan.key = fnv1a(keyText);
    for (const fs::path& src : plan.sources) {
        const fs::path rel = src == abiSource ? fs::path(kModuleAbiFile)
                                              : src.lexically_relative(req.projectRoot / "Scripts");
        const fs::path obj = plan.objDir / fs::u8path(rel.generic_string() + (msvc ? ".obj" : ".o"));
        plan.objects.push_back(obj);
        fs::path dep = obj;
        dep += msvc ? ".json" : ".d";
        plan.depFiles.push_back(dep);
    }
    return true;
}

fs::path stampFile(const Plan& plan) { return plan.buildDir / "stamp.txt"; }

std::string readStamp(const Plan& plan) {
    std::string text;
    FileUtil::readFile(stampFile(plan), text);
    return text.substr(0, text.find('\n'));
}

// Diagnostik satırlarında proje kökünü kısaltır (büyük/küçük harf duyarsız:
// MSVC yolları küçük harfle yazabilir).
std::string shorten(const std::string& line, const std::string& rootPrefix) {
    if (rootPrefix.empty()) return line;
    auto lower = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    };
    const std::string needle = lower(rootPrefix);
    std::string out = line;
    for (size_t pos = lower(out).find(needle); pos != std::string::npos; pos = lower(out).find(needle, pos))
        out.erase(pos, rootPrefix.size());
    return out;
}

// MSVC "Scripts\Oyuncu.cpp(12,5): error C2065: ..." → "Scripts/Oyuncu.cpp:12:5: error C2065: ..."
// (clang ile aynı biçim: konsol ve kullanıcı tek biçim görür).
std::string normalizeDiagnostic(const std::string& line) {
    const size_t close = line.find("): ");
    const size_t open = close == std::string::npos ? std::string::npos : line.rfind('(', close);
    if (open == std::string::npos || open == 0) return line;
    const std::string pos = line.substr(open + 1, close - open - 1);
    if (pos.empty() || pos.find_first_not_of("0123456789,") != std::string::npos) return line;
    std::string file = line.substr(0, open);
    std::replace(file.begin(), file.end(), '\\', '/');
    std::string where = pos;
    std::replace(where.begin(), where.end(), ',', ':');
    return file + ":" + where + ": " + line.substr(close + 3);
}

bool isErrorLine(const std::string& line) {
    return line.find(" error:") != std::string::npos || line.rfind("error:", 0) == 0 ||
           line.find("fatal error") != std::string::npos ||
           line.find(": error ") != std::string::npos || line.find("error LNK") != std::string::npos ||
           line.find("Undefined symbols") != std::string::npos || line.rfind("ld: ", 0) == 0;
}

// MSVC her dosyanın adını ayrıca yazar ("Oyuncu.cpp"); bağlayıcı "Creating
// library" der. Bunlar günlüğü kalabalıklaştırır.
bool isNoise(const std::string& line, const fs::path& source) {
    if (line.empty()) return true;
    if (!source.empty() && line == source.filename().string()) return true;
    return line.find("Creating library") != std::string::npos;
}

std::vector<std::string> compileCommand(const Plan& plan, size_t i) {
    std::vector<std::string> argv{ plan.tool.compiler };
    argv.insert(argv.end(), plan.compileFlags.begin(), plan.compileFlags.end());
    if (plan.tool.msvc) {
        argv.insert(argv.end(), { "/sourceDependencies", plan.depFiles[i].string(),
                                  "/Fo" + plan.objects[i].string(), plan.sources[i].string() });
    } else {
        argv.insert(argv.end(), { "-MD", "-MF", plan.depFiles[i].string(), "-c",
                                  plan.sources[i].string(), "-o", plan.objects[i].string() });
    }
    return argv;
}

fs::path engineStamp(const fs::path& module) { return module.parent_path() / "engine.txt"; }

// Harici IDE'ler (VS Code + clangd, CLion) için derleme veritabanı: editörün
// gerçek derleme komutları (C0-11). Bağımlılık dosyası bayrakları atılır;
// dosya yalnız içerik değişince yazılır. Kökte .clangd yoksa veritabanını
// gösteren bir tane oluşturulur (varsa kullanıcınındır, dokunulmaz).
void writeCompileDatabase(const Request& req, const Plan& plan) {
    nlohmann::json entries = nlohmann::json::array();
    for (size_t i = 0; i < plan.sources.size(); ++i) {
        std::vector<std::string> argv = compileCommand(plan, i);
        for (size_t k = 0; k < argv.size();) {
            if (argv[k] == "-MD") { argv.erase(argv.begin() + static_cast<long>(k)); continue; }
            if ((argv[k] == "-MF" || argv[k] == "/sourceDependencies") && k + 1 < argv.size()) {
                argv.erase(argv.begin() + static_cast<long>(k), argv.begin() + static_cast<long>(k) + 2);
                continue;
            }
            ++k;
        }
        entries.push_back({ { "directory", req.projectRoot.string() },
                            { "file", plan.sources[i].string() },
                            { "arguments", argv } });
    }
    const fs::path db = req.projectRoot / ".myengine" / "compile_commands.json";
    const std::string text = entries.dump(2) + "\n";
    std::string existing;
    if (!FileUtil::readFile(db, existing) || existing != text) {
        std::error_code ec;
        fs::create_directories(db.parent_path(), ec);
        FileUtil::writeFileAtomically(db, text);
    }
    const fs::path clangd = req.projectRoot / ".clangd";
    std::error_code ec;
    if (!fs::exists(clangd, ec))
        FileUtil::writeFileAtomically(clangd,
            "# MyEngine: script'lerin derleme komutları .myengine/compile_commands.json'da\n"
            "# (editör her derlemede yazar). VS Code'da clangd eklentisiyle tamamlama ve\n"
            "# hata işaretleri editördeki derlemeyle aynı olur.\n"
            "CompileFlags:\n"
            "  CompilationDatabase: .myengine\n");
}

} // namespace

std::string moduleEngineVersion(const fs::path& module) {
    std::string text;
    FileUtil::readFile(engineStamp(module), text);
    return text.substr(0, text.find_first_of("\r\n"));
}

void writeModuleEngineVersion(const fs::path& module) {
    FileUtil::writeFileAtomically(engineStamp(module), std::string(ProjectSettings::engineVersion()) + "\n");
}

bool moduleCompatible(const fs::path& module) {
    std::error_code ec;
    return fs::is_regular_file(module, ec) && moduleEngineVersion(module) == ProjectSettings::engineVersion();
}

bool upToDate(const Request& req) {
    Plan plan;
    Result result;
    if (!makePlan(req, plan, result) || result.noScripts) return false;
    if (readStamp(plan) != plan.key) return false;
    std::error_code ec;
    if (!moduleCompatible(plan.module)) return false;
    const auto moduleTime = fs::last_write_time(plan.module, ec);
    for (size_t i = 0; i < plan.sources.size(); ++i) {
        if (!objectUpToDate(plan.objects[i], plan.depFiles[i], plan.tool.msvc)) return false;
        if (fs::last_write_time(plan.objects[i], ec) > moduleTime) return false;
    }
    return true;
}

Result build(const Request& req, const LineSink& sink) {
    Result result;
    Plan plan;
    if (!makePlan(req, plan, result)) return result;
    if (result.noScripts) {
        result.ok = true;
        return result;
    }
    // Editörün (Debug) komutları; dışa aktarmanın Release derlemesi yazmaz.
    if (req.config == Config::Debug) writeCompileDatabase(req, plan);
    std::error_code ec;
    const std::string rootPrefix = (req.projectRoot / "").string();   // ayraçla biten kök
    const bool msvc = plan.tool.msvc;
    auto clean = [&](const std::string& line) {
        const std::string shortLine = shorten(line, rootPrefix);
        return msvc ? normalizeDiagnostic(shortLine) : shortLine;
    };
    auto emit = [&](const std::string& line) { if (sink) sink(clean(line)); };

    // Bayraklar/derleyici değiştiyse eski nesneler geçersiz.
    if (readStamp(plan) != plan.key) fs::remove_all(plan.objDir, ec);
    fs::create_directories(plan.objDir, ec);
    if (ec) {
        result.error = "Derleme klasörü oluşturulamadı: " + plan.objDir.string();
        return result;
    }

    // Derlenecekler.
    std::vector<size_t> todo;
    for (size_t i = 0; i < plan.sources.size(); ++i)
        if (!objectUpToDate(plan.objects[i], plan.depFiles[i], plan.tool.msvc)) todo.push_back(i);

    // Paralel derleme: her iş kendi çıktısını tutar, sonra kaynak sırasıyla yazılır.
    std::vector<std::vector<std::string>> outputs(todo.size());
    std::vector<int> codes(todo.size(), 0);
    std::atomic<size_t> next{ 0 };
    auto worker = [&] {
        for (size_t j = next.fetch_add(1); j < todo.size(); j = next.fetch_add(1)) {
            const size_t i = todo[j];
            std::error_code dirEc;
            fs::create_directories(plan.objects[i].parent_path(), dirEc);
            Process::Options options;
            options.environment = plan.tool.environment;
            options.onLine = [&outputs, &plan, i, j](const std::string& line) {
                if (!isNoise(line, plan.sources[i])) outputs[j].push_back(line);
            };
            std::string spawnError;
            codes[j] = Process::run(compileCommand(plan, i), options, &spawnError);
            if (codes[j] != 0) {
                if (!spawnError.empty()) outputs[j].push_back("error: " + spawnError);
                std::error_code rm;
                fs::remove(plan.objects[i], rm);   // yarım nesne bir sonraki derlemeyi kandırmasın
            }
        }
    };
    const size_t threads = std::max<size_t>(1, std::min<size_t>(
        todo.size(), std::max(1u, std::thread::hardware_concurrency())));
    std::vector<std::thread> pool;
    for (size_t t = 1; t < threads; ++t) pool.emplace_back(worker);
    worker();
    for (std::thread& t : pool) t.join();

    bool failed = false;
    bool anyCompiled = false;
    for (size_t j = 0; j < todo.size(); ++j) {
        for (const std::string& line : outputs[j]) {
            emit(line);
            if (result.error.empty() && isErrorLine(line)) result.error = clean(line);
        }
        // Üretilmiş ABI kaynağı kullanıcının script'lerinden sayılmaz.
        const bool generated = plan.sources[todo[j]].filename() == kModuleAbiFile;
        if (!generated) result.compiledSources.push_back(plan.sources[todo[j]]);
        if (codes[j] != 0) {
            failed = true;
        } else {
            anyCompiled = true;
            if (!generated) ++result.compiled;
        }
    }
    if (failed) {
        if (result.error.empty()) result.error = "Derleme başarısız";
        return result;
    }
    FileUtil::writeFileAtomically(stampFile(plan), plan.key + "\n");

    // Silinen kaynakların eski nesneleri bağlanmasın.
    const char* objExt = plan.tool.msvc ? ".obj" : ".o";
    for (auto it = fs::recursive_directory_iterator(plan.objDir, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file()) continue;
        const fs::path p = it->path();
        if (p.extension() != objExt) continue;
        if (std::find(plan.objects.begin(), plan.objects.end(), p) == plan.objects.end()) {
            std::error_code rm;
            fs::remove(p, rm);
        }
    }

    // Bağlama: modül yoksa, bir nesne yeniyse ya da nesne listesi değiştiyse.
    std::string objectList;
    for (const fs::path& o : plan.objects) objectList += o.string() + "\n";
    const fs::path listFile = plan.buildDir / "objects.txt";
    std::string previousList;
    FileUtil::readFile(listFile, previousList);
    bool relink = anyCompiled || previousList != objectList ||
                  !fs::is_regular_file(plan.module, ec);
    if (!relink) {
        const auto moduleTime = fs::last_write_time(plan.module, ec);
        for (const fs::path& o : plan.objects)
            if (fs::last_write_time(o, ec) > moduleTime) relink = true;
    }
    if (relink) {
        fs::create_directories(plan.module.parent_path(), ec);
        fs::path temporary = plan.module;
        temporary += ".tmp";
        std::vector<std::string> argv;
        if (plan.tool.msvc) {
            argv = { plan.tool.linker };
            argv.insert(argv.end(), plan.linkFlags.begin(), plan.linkFlags.end());
            fs::path pdb = plan.module;
            pdb.replace_extension(".pdb");
            if (req.config == Config::Debug) argv.push_back("/PDB:" + pdb.string());
            for (const fs::path& o : plan.objects) argv.push_back(o.string());
            argv.push_back("/OUT:" + temporary.string());
        } else {
            argv = { plan.tool.compiler };
            argv.insert(argv.end(), plan.linkFlags.begin(), plan.linkFlags.end());
            for (const fs::path& o : plan.objects) argv.push_back(o.string());
            argv.insert(argv.end(), { "-o", temporary.string() });
        }
        Process::Options options;
        options.environment = plan.tool.environment;
        std::vector<std::string> linkLines;
        options.onLine = [&linkLines](const std::string& line) {
            if (!isNoise(line, {})) linkLines.push_back(line);
        };
        std::string spawnError;
        const int code = Process::run(argv, options, &spawnError);
        for (const std::string& line : linkLines) {
            emit(line);
            if (code != 0 && result.error.empty() && isErrorLine(line))
                result.error = clean(line);
        }
        if (code != 0) {
            fs::remove(temporary, ec);
            if (result.error.empty())
                result.error = spawnError.empty() ? "Bağlama başarısız" : spawnError;
            return result;
        }
        // Yerine koyma tek adımda: yükleyici yarım dosya görmez. (Windows'ta
        // yüklü modül kilitli değildir: ScriptModule kopyasını açar.)
        if (!FileUtil::replaceFile(temporary, plan.module)) {
            result.error = "Modül yerine konamadı: " + plan.module.string();
            return result;
        }
        FileUtil::writeFileAtomically(listFile, objectList);
        writeModuleEngineVersion(plan.module);
        result.linked = true;
    }
    result.module = plan.module;
    result.ok = true;
    return result;
}

// ════════════════════════════════════════════════════════════════════════════
//  Hata konumları ve yazarken denetim
// ════════════════════════════════════════════════════════════════════════════
namespace {

std::string trim(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t\r");
    if (b == std::string::npos) return {};
    return s.substr(b, s.find_last_not_of(" \t\r") - b + 1);
}

bool allDigits(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c); });
}

} // namespace

bool parseDiagnostic(const std::string& line, const fs::path& projectRoot, Diagnostic& out) {
    struct Kind { const char* token; Diagnostic::Severity severity; };
    static const Kind kinds[] = {
        { ": fatal error", Diagnostic::Severity::Error },
        { ": error",       Diagnostic::Severity::Error },
        { ": warning",     Diagnostic::Severity::Warning },
        { ": note",        Diagnostic::Severity::Note },
    };
    // İletinin içinde de "error" geçebilir: konum ön ekine en yakın (ilk) eşleşme.
    size_t at = std::string::npos, tokenLength = 0;
    Diagnostic::Severity severity = Diagnostic::Severity::Error;
    for (const Kind& kind : kinds) {
        const size_t pos = line.find(kind.token);
        if (pos == std::string::npos || pos >= at) continue;
        const size_t after = pos + std::strlen(kind.token);
        if (after < line.size() && line[after] != ':' && line[after] != ' ') continue;
        at = pos;
        tokenLength = std::strlen(kind.token);
        severity = kind.severity;
    }
    if (at == std::string::npos) return false;

    // Ön ek: "dosya:satır[:sütun]" (sağdan; Windows sürücü harfi dosyada kalır).
    const std::string prefix = line.substr(0, at);
    const size_t c1 = prefix.rfind(':');
    if (c1 == std::string::npos) return false;
    std::string file;
    int lineNo = 0, column = 0;
    const std::string last = prefix.substr(c1 + 1);
    if (!allDigits(last)) return false;
    const size_t c2 = c1 == 0 ? std::string::npos : prefix.rfind(':', c1 - 1);
    if (c2 != std::string::npos && allDigits(prefix.substr(c2 + 1, c1 - c2 - 1))) {
        lineNo = std::atoi(prefix.substr(c2 + 1, c1 - c2 - 1).c_str());
        column = std::atoi(last.c_str());
        file = prefix.substr(0, c2);
    } else {
        lineNo = std::atoi(last.c_str());
        file = prefix.substr(0, c1);
    }
    file = trim(file);
    if (file.empty() || lineNo <= 0) return false;

    // İleti: clang "error: ileti"; MSVC "error C2065: ileti" → "ileti (C2065)".
    std::string rest = line.substr(at + tokenLength);
    std::string code;
    if (!rest.empty() && rest[0] == ' ') {
        const size_t colon = rest.find(':');
        const std::string candidate = colon == std::string::npos ? std::string{} : trim(rest.substr(0, colon));
        if (!candidate.empty() && std::isalpha(static_cast<unsigned char>(candidate[0])) &&
            candidate.find(' ') == std::string::npos && std::isdigit(static_cast<unsigned char>(candidate.back()))) {
            code = candidate;
            rest = rest.substr(colon + 1);
        }
    } else if (!rest.empty() && rest[0] == ':') {
        rest = rest.substr(1);
    }
    out = Diagnostic{};
    fs::path path = fs::u8path(file);
    if (path.is_relative() && !projectRoot.empty()) path = projectRoot / path;
    out.file = path.lexically_normal();
    out.line = lineNo;
    out.column = column;
    out.severity = severity;
    out.message = trim(rest);
    if (!code.empty()) out.message += " (" + code + ")";
    return true;
}

std::vector<Diagnostic> parseDiagnostics(const std::vector<std::string>& lines, const fs::path& projectRoot) {
    std::vector<Diagnostic> out;
    fs::path includeFile;          // "In file included from Scripts/Oyuncu.cpp:3:" (en dıştaki)
    int includeLine = 0;
    bool inIncludeChain = false;
    auto inProject = [&](const fs::path& p) { return !projectRoot.empty() && FileUtil::isInside(p, projectRoot); };
    for (const std::string& line : lines) {
        const char* kIncluded = "In file included from ";
        const size_t inc = line.find(kIncluded);
        const size_t from = inc != std::string::npos ? inc + std::strlen(kIncluded)
                          : (line.find_first_not_of(' ') != std::string::npos &&
                             line.compare(line.find_first_not_of(' '), 5, "from ") == 0 && inIncludeChain)
                                ? line.find_first_not_of(' ') + 5 : std::string::npos;
        if (from != std::string::npos) {
            // "yol:satır:" ya da "yol:satır," (GCC zinciri)
            std::string where = trim(line.substr(from));
            while (!where.empty() && (where.back() == ':' || where.back() == ',')) where.pop_back();
            const size_t colon = where.rfind(':');
            if (!inIncludeChain && colon != std::string::npos && allDigits(where.substr(colon + 1))) {
                fs::path file = fs::u8path(where.substr(0, colon));
                if (file.is_relative() && !projectRoot.empty()) file = projectRoot / file;
                includeFile = file.lexically_normal();
                includeLine = std::atoi(where.substr(colon + 1).c_str());
            }
            inIncludeChain = true;
            continue;
        }
        Diagnostic d;
        if (!parseDiagnostic(line, projectRoot, d)) continue;
        if (d.severity == Diagnostic::Severity::Note) {
            if (out.empty()) continue;
            Diagnostic& prev = out.back();
            prev.message += "\n  not: " + d.message;
            if (prev.originFile.empty() && !inProject(prev.file) && inProject(d.file)) {
                prev.originFile = d.file;
                prev.originLine = d.line;
                prev.originColumn = d.column;
            }
            continue;
        }
        if (inIncludeChain && !includeFile.empty()) {
            d.originFile = includeFile;
            d.originLine = includeLine;
        }
        inIncludeChain = false;
        includeFile.clear();
        out.push_back(std::move(d));
    }
    return out;
}

CheckResult checkSyntax(const fs::path& projectRoot, const fs::path& source, const std::string& text) {
    CheckResult out;
    Request req;
    req.projectRoot = projectRoot;
    req.config = Config::Debug;
    Plan plan;
    Result planResult;
    if (!makePlan(req, plan, planResult)) {
        out.toolchainMissing = planResult.toolchainMissing;
        out.error = planResult.error;
        return out;
    }
    if (planResult.noScripts) { out.error = "Projede script yok"; return out; }

    // Kaydedilmemiş metin ayrı bir dosyaya; #line ile hatalar asıl dosyanın
    // adı ve satırlarıyla raporlanır. Göreli #include'lar için asıl klasör de
    // arama yolunda.
    std::error_code ec;
    const fs::path checkDir = plan.buildDir / "check";
    fs::create_directories(checkDir, ec);
    std::string ext = source.extension().string();
    if (ext.empty()) ext = ".cpp";
    const fs::path temp = checkDir / ("denetim_" + fnv1a(source.string()) + ext);
    std::string quoted;
    for (char c : source.string()) {
        if (c == '\\' || c == '"') quoted += '\\';
        quoted += c;
    }
    if (!FileUtil::writeFileAtomically(temp, "#line 1 \"" + quoted + "\"\n" + text)) {
        out.error = "Denetim dosyası yazılamadı: " + temp.string();
        return out;
    }

    std::vector<std::string> argv{ plan.tool.compiler };
    argv.insert(argv.end(), plan.compileFlags.begin(), plan.compileFlags.end());
    if (plan.tool.msvc) {
        argv.insert(argv.end(), { "/Zs", "/I" + source.parent_path().string(), temp.string() });
    } else {
        argv.insert(argv.end(), { "-fsyntax-only", "-fno-caret-diagnostics", "-fno-color-diagnostics",
                                  "-ferror-limit=50", "-iquote", source.parent_path().string(), temp.string() });
    }
    std::vector<std::string> lines;
    const std::string rootPrefix = (projectRoot / "").string();
    Process::Options options;
    options.environment = plan.tool.environment;
    options.onLine = [&](const std::string& line) {
        const std::string shortLine = shorten(line, rootPrefix);
        lines.push_back(plan.tool.msvc ? normalizeDiagnostic(shortLine) : shortLine);
    };
    std::string spawnError;
    Process::run(argv, options, &spawnError);
    fs::remove(temp, ec);
    if (!spawnError.empty()) { out.error = spawnError; return out; }
    out.ran = true;
    out.diagnostics = parseDiagnostics(lines, projectRoot);
    // #line'ı görmeyen bir derleyici geçici dosyanın adını yazabilir.
    for (Diagnostic& d : out.diagnostics)
        if (d.file.filename() == temp.filename()) d.file = source;
    return out;
}

} // namespace ScriptBuilder
