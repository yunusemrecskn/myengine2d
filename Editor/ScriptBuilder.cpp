#include "Editor/ScriptBuilder.h"
#include "Core/FileUtil.h"
#include "Core/PlatformPaths.h"
#include "Core/Process.h"
#include "ECS/ScriptModule.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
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
        return overridden;
    // Paketlenmiş uygulama: Resources/engine/sdk/script_sdk.txt
    if (const fs::path data = PlatformPaths::engineDataDirectory(); !data.empty()) {
        const fs::path packaged = data / "sdk" / "script_sdk.txt";
        if (fs::is_regular_file(packaged, ec)) return packaged;
    }
#ifdef MYENGINE_DEV_SCRIPT_SDK
    // Geliştirme: CMake'in derleme klasörüne yazdığı dosya (kaynak ağacı başlıkları).
    if (fs::is_regular_file(MYENGINE_DEV_SCRIPT_SDK, ec)) return MYENGINE_DEV_SCRIPT_SDK;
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
} // namespace

bool supported() {
    return ScriptModule::enabled();
}

bool findToolchain(Toolchain& out, std::string& error) {
    std::lock_guard<std::mutex> lock(g_toolchainMutex);
    if (g_toolchainFound) {
        out = g_toolchain;
        return true;
    }
    Toolchain t;
    if (const char* cxx = std::getenv("MYENGINE_CXX"); cxx && cxx[0]) {
        t.compiler = cxx;
    }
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
#elif defined(_WIN32)
    if (t.compiler.empty()) {
        error = "Windows'ta script derleme bu sürümde yok; script'ler motora gömülüdür.";
        return false;
    }
#else
    if (t.compiler.empty()) t.compiler = "c++";
#endif
    std::string version;
    if (Process::capture({ t.compiler, "--version" }, version) != 0) {
        error = "Derleyici çalıştırılamadı: " + t.compiler;
        return false;
    }
    t.version = version.substr(0, version.find('\n'));
    g_toolchain = t;
    g_toolchainFound = true;
    out = t;
    return true;
}

void requestToolchainInstall() {
#if defined(__APPLE__)
    // Arka planda: Apple'ın kurulum penceresi açılır, editör beklemez.
    std::thread([] { Process::run({ "/usr/bin/xcode-select", "--install" }); }).detach();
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

// Derleyicinin -MD çıktısı: "hedef.o: a.cpp b.h \
//   c\ d.h". Kaçışlı boşluklar ve satır devamları çözülür.
std::vector<std::string> parseDepFile(const std::string& text) {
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

bool objectUpToDate(const fs::path& object, const fs::path& depFile) {
    std::error_code ec;
    if (!fs::is_regular_file(object, ec)) return false;
    const auto objTime = fs::last_write_time(object, ec);
    if (ec) return false;
    std::string text;
    if (!FileUtil::readFile(depFile, text)) return false;
    const std::vector<std::string> deps = parseDepFile(text);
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
    std::vector<fs::path> sources, objects;
};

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
    const std::vector<std::string> archs = req.archs.empty() ? plan.sdk.archs : req.archs;

    std::vector<std::string>& f = plan.compileFlags;
    f.push_back("-std=" + plan.sdk.std);
#if defined(__APPLE__)
    for (const std::string& a : archs) { f.push_back("-arch"); f.push_back(a); }
    if (!plan.sdk.deploymentTarget.empty())
        f.push_back("-mmacosx-version-min=" + plan.sdk.deploymentTarget);
    if (!plan.tool.sysroot.empty()) { f.push_back("-isysroot"); f.push_back(plan.tool.sysroot); }
#endif
    f.push_back("-fPIC");
    if (req.config == Config::Debug) {
        f.push_back("-O0");
        f.push_back("-g");
    } else {
        f.push_back("-O2");
        f.push_back("-DNDEBUG");
    }
    for (const std::string& d : plan.sdk.defines) f.push_back("-D" + d);
    for (const std::string& o : plan.sdk.options) f.push_back(o);
    // Proje kökü ve Scripts/ de include yolunda: script'ler birbirinin başlığını bulur.
    f.push_back("-I" + (req.projectRoot / "Scripts").string());
    f.push_back("-I" + req.projectRoot.string());
    for (const std::string& d : plan.sdk.includeDirs) f.push_back("-I" + d);
    for (const std::string& d : plan.sdk.systemDirs) { f.push_back("-isystem"); f.push_back(d); }

    std::vector<std::string>& l = plan.linkFlags;
#if defined(__APPLE__)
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

    plan.buildDir = buildDirectory(req.projectRoot, req.config);
    plan.objDir = plan.buildDir / "obj";
    plan.module = req.output.empty() ? defaultModulePath(req.projectRoot, req.config) : req.output;
    std::string keyText = plan.tool.compiler + "\n" + plan.tool.version + "\n";
    for (const std::string& s : f) keyText += s + "\n";
    keyText += "--\n";
    for (const std::string& s : l) keyText += s + "\n";
    plan.key = fnv1a(keyText);
    for (const fs::path& src : plan.sources) {
        fs::path rel = src.lexically_relative(req.projectRoot / "Scripts");
        plan.objects.push_back(plan.objDir / (rel.generic_string() + ".o"));
    }
    return true;
}

fs::path stampFile(const Plan& plan) { return plan.buildDir / "stamp.txt"; }

std::string readStamp(const Plan& plan) {
    std::string text;
    FileUtil::readFile(stampFile(plan), text);
    return text.substr(0, text.find('\n'));
}

// Diagnostik satırlarında proje kökünü kısaltır.
std::string shorten(const std::string& line, const std::string& rootPrefix) {
    std::string out = line;
    size_t pos = 0;
    while ((pos = out.find(rootPrefix, pos)) != std::string::npos) out.erase(pos, rootPrefix.size());
    return out;
}

bool isErrorLine(const std::string& line) {
    return line.find(" error:") != std::string::npos || line.rfind("error:", 0) == 0 ||
           line.find("fatal error:") != std::string::npos ||
           line.find("Undefined symbols") != std::string::npos || line.rfind("ld: ", 0) == 0;
}

} // namespace

bool upToDate(const Request& req) {
    Plan plan;
    Result result;
    if (!makePlan(req, plan, result) || result.noScripts) return false;
    if (readStamp(plan) != plan.key) return false;
    std::error_code ec;
    if (!fs::is_regular_file(plan.module, ec)) return false;
    const auto moduleTime = fs::last_write_time(plan.module, ec);
    for (size_t i = 0; i < plan.sources.size(); ++i) {
        fs::path dep = plan.objects[i];
        dep.replace_extension(".d");
        if (!objectUpToDate(plan.objects[i], dep)) return false;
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
    std::error_code ec;
    const std::string rootPrefix = req.projectRoot.string() + "/";
    auto emit = [&](const std::string& line) { if (sink) sink(shorten(line, rootPrefix)); };

    // Bayraklar/derleyici değiştiyse eski nesneler geçersiz.
    if (readStamp(plan) != plan.key) fs::remove_all(plan.objDir, ec);
    fs::create_directories(plan.objDir, ec);
    if (ec) {
        result.error = "Derleme klasörü oluşturulamadı: " + plan.objDir.string();
        return result;
    }

    // Derlenecekler.
    std::vector<size_t> todo;
    for (size_t i = 0; i < plan.sources.size(); ++i) {
        fs::path dep = plan.objects[i];
        dep.replace_extension(".d");
        if (!objectUpToDate(plan.objects[i], dep)) todo.push_back(i);
    }

    // Paralel derleme: her iş kendi çıktısını tutar, sonra kaynak sırasıyla yazılır.
    std::vector<std::vector<std::string>> outputs(todo.size());
    std::vector<int> codes(todo.size(), 0);
    std::atomic<size_t> next{ 0 };
    auto worker = [&] {
        for (size_t j = next.fetch_add(1); j < todo.size(); j = next.fetch_add(1)) {
            const size_t i = todo[j];
            const fs::path& obj = plan.objects[i];
            fs::path dep = obj;
            dep.replace_extension(".d");
            std::error_code dirEc;
            fs::create_directories(obj.parent_path(), dirEc);
            std::vector<std::string> argv{ plan.tool.compiler };
            argv.insert(argv.end(), plan.compileFlags.begin(), plan.compileFlags.end());
            argv.insert(argv.end(), { "-MD", "-MF", dep.string(), "-c", plan.sources[i].string(),
                                      "-o", obj.string() });
            Process::Options options;
            options.onLine = [&outputs, j](const std::string& line) { outputs[j].push_back(line); };
            std::string spawnError;
            codes[j] = Process::run(argv, options, &spawnError);
            if (codes[j] != 0) {
                if (!spawnError.empty()) outputs[j].push_back("error: " + spawnError);
                std::error_code rm;
                fs::remove(obj, rm);   // yarım nesne bir sonraki derlemeyi kandırmasın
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
    for (size_t j = 0; j < todo.size(); ++j) {
        for (const std::string& line : outputs[j]) {
            emit(line);
            if (result.error.empty() && isErrorLine(line)) result.error = shorten(line, rootPrefix);
        }
        if (codes[j] != 0) failed = true;
        else ++result.compiled;
    }
    if (failed) {
        if (result.error.empty()) result.error = "Derleme başarısız";
        return result;
    }
    FileUtil::writeFileAtomically(stampFile(plan), plan.key + "\n");

    // Silinen kaynakların eski nesneleri bağlanmasın.
    for (auto it = fs::recursive_directory_iterator(plan.objDir, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file()) continue;
        const fs::path p = it->path();
        if (p.extension() != ".o") continue;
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
    bool relink = result.compiled > 0 || previousList != objectList ||
                  !fs::is_regular_file(plan.module, ec);
    if (!relink) {
        const auto moduleTime = fs::last_write_time(plan.module, ec);
        for (const fs::path& o : plan.objects)
            if (fs::last_write_time(o, ec) > moduleTime) relink = true;
    }
    if (relink) {
        fs::create_directories(plan.module.parent_path(), ec);
        const fs::path temporary = plan.module.string() + ".tmp";
        std::vector<std::string> argv{ plan.tool.compiler };
        argv.insert(argv.end(), plan.linkFlags.begin(), plan.linkFlags.end());
        for (const fs::path& o : plan.objects) argv.push_back(o.string());
        argv.insert(argv.end(), { "-o", temporary.string() });
        Process::Options options;
        std::vector<std::string> linkLines;
        options.onLine = [&linkLines](const std::string& line) { linkLines.push_back(line); };
        std::string spawnError;
        const int code = Process::run(argv, options, &spawnError);
        for (const std::string& line : linkLines) {
            emit(line);
            if (code != 0 && result.error.empty() && isErrorLine(line))
                result.error = shorten(line, rootPrefix);
        }
        if (code != 0) {
            fs::remove(temporary, ec);
            if (result.error.empty())
                result.error = spawnError.empty() ? "Bağlama başarısız" : spawnError;
            return result;
        }
        // Yerine koyma tek adımda: yükleyici yarım dosya görmez.
        fs::rename(temporary, plan.module, ec);
        if (ec) {
            result.error = "Modül yerine konamadı: " + ec.message();
            return result;
        }
        FileUtil::writeFileAtomically(listFile, objectList);
        result.linked = true;
    }
    result.module = plan.module;
    result.ok = true;
    return result;
}

} // namespace ScriptBuilder
