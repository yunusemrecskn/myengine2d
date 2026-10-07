#include "Editor/GameExporter.h"
#include "Core/Log.h"
#include "Core/PlatformPaths.h"
#include "nlohmann/json.hpp"
#include <filesystem>
#include <fstream>
#include <set>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <sstream>

#if defined(__APPLE__)
  #include <spawn.h>
  #include <sys/wait.h>
  extern char** environ;
#endif

namespace fs = std::filesystem;
using json = nlohmann::json;

// ════════════════════════════════════════════════════════════════════════════
std::string GameExporter::selfExePath() {
    return PlatformPaths::executablePath().string();
}

// ── kopyalanacak varlık uzantıları (küçük harf) ─────────────────────────────
static bool isAssetExt(std::string ext) {
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    static const std::set<std::string> ok = {
        ".json", ".tmj", ".tsj",
        ".png", ".jpg", ".jpeg", ".bmp",
        ".wav", ".mp3", ".ogg",
        ".ttf", ".otf", ".glsl", ".metal", ".metallib", ".spv", ".shader",
    };
    return ok.count(ext) > 0;
}

// ── atlanacak geliştirme klasörleri ─────────────────────────────────────────
static bool isSkippedDir(const std::string& name) {
    static const std::set<std::string> skip = {
        "build", "x64", "debug", "release", ".vs", ".git", ".vscode",
        "vendor", "docs", "tests", "export", "node_modules", "__pycache__",
        ".editor_play",   // editörün Oynat modu geçici klasörü
        ".myengine",      // script derleme çıktısı ve yedekler
        "dist", ".github", "tools",
    };
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return skip.count(lower) > 0;
}

static bool isInside(const fs::path& child, const fs::path& parent) {
    if (child.empty() || parent.empty()) return false;
    if (child == parent) return true;
    const fs::path rel = child.lexically_relative(parent);
    // Windows'ta farklı sürücüler lexically_relative için boş sonuç
    // üretebilir; boşluk hiçbir zaman "içeride" anlamına gelmemelidir.
    if (rel.empty() || rel.is_absolute()) return false;
    const auto first = *rel.begin();
    return first != "..";
}

static bool writeTextAtomically(const fs::path& destination,
                                const std::string& contents,
                                std::string& err) {
    const fs::path temporary = destination.string() + ".tmp";
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        if (!stream) {
            err = destination.filename().string() + " yazılamadı.";
            return false;
        }
        stream << contents;
        stream.flush();
        if (!stream) {
            err = destination.filename().string() + " tamamlanamadı.";
            return false;
        }
    }
    std::error_code ec;
    fs::rename(temporary, destination, ec);
    if (ec) {
        // Windows rename mevcut dosyanın üstüne yazmaz.
        fs::remove(destination, ec);
        ec.clear();
        fs::rename(temporary, destination, ec);
    }
    if (ec) {
        fs::remove(temporary, ec);
        err = destination.filename().string() + " yerleştirilemedi.";
        return false;
    }
    return true;
}

#if defined(__APPLE__)
static fs::path containingAppBundle(const fs::path& executable) {
    const fs::path macOS = executable.parent_path();
    const fs::path contents = macOS.parent_path();
    const fs::path app = contents.parent_path();
    if (macOS.filename() == "MacOS" && contents.filename() == "Contents" &&
        app.extension() == ".app") return app;
    return {};
}

static bool adHocSign(const fs::path& bundle) {
    std::string path = bundle.string();
    char tool[] = "/usr/bin/codesign";
    char force[] = "--force";
    char deep[] = "--deep";
    char sign[] = "--sign";
    char identity[] = "-";
    char timestamp[] = "--timestamp=none";
    char* argv[] = { tool, force, deep, sign, identity, timestamp,
                     path.data(), nullptr };
    pid_t pid = 0;
    if (posix_spawn(&pid, tool, nullptr, nullptr, argv, environ) != 0) return false;
    int status = 0;
    return waitpid(pid, &status, 0) == pid && WIFEXITED(status) &&
           WEXITSTATUS(status) == 0;
}
#endif

// ════════════════════════════════════════════════════════════════════════════
bool GameExporter::run(const ExportOptions& opt,
                       std::string& summary, std::string& err) {
    err.clear(); summary.clear();
    std::error_code ec;

    if (opt.scene.empty()) { err = "Başlangıç sahnesi boş."; return false; }
    const fs::path requestedName(opt.exeName);
    if (opt.exeName.empty() || requestedName.filename() != requestedName ||
        opt.exeName == "." || opt.exeName == "..") {
        err = "Runtime adı boş veya geçersiz.";
        return false;
    }
    if (opt.width < 320 || opt.height < 240 ||
        opt.width > 16384 || opt.height > 16384) {
        err = "Çözünürlük 320x240 ile 16384x16384 arasında olmalı.";
        return false;
    }

    // ── 0) Yollar ───────────────────────────────────────────────────────
    fs::path requestedRoot = opt.projectRoot.empty()
                           ? fs::current_path(ec) : fs::path(opt.projectRoot);
    if (ec) { err = "Proje klasörü belirlenemedi."; return false; }
    requestedRoot = fs::absolute(requestedRoot, ec);
    fs::path projectRoot = ec ? fs::path{} : fs::weakly_canonical(requestedRoot, ec);
    if (ec || projectRoot.empty() || !fs::is_directory(projectRoot, ec)) {
        err = "Proje klasörü bulunamadı.";
        return false;
    }

    const fs::path requestedOut(opt.outDir);
    fs::path out = requestedOut.is_absolute()
                 ? requestedOut : projectRoot / requestedOut;
    out = fs::absolute(out, ec);
    if (ec) { err = "Hedef yol geçersiz."; return false; }

    // Boot dosyasına geliştirici makinesinin mutlak yolu yazılmaz. Sahne
    // proje kökünün içinde ve mevcut olmalı; pakette göreli POSIX yol tutulur.
    const fs::path requestedScene(opt.scene);
    fs::path scenePath = requestedScene.is_absolute()
                       ? requestedScene : projectRoot / requestedScene;
    scenePath = fs::weakly_canonical(scenePath, ec);
    if (ec || !fs::is_regular_file(scenePath, ec) ||
        !isInside(scenePath, projectRoot)) {
        err = "Başlangıç sahnesi proje içinde bulunamadı.";
        return false;
    }
    const std::string bootScene = fs::relative(scenePath, projectRoot, ec)
                                      .generic_string();
    if (ec || bootScene.empty()) {
        err = "Başlangıç sahnesi yolu hesaplanamadı.";
        return false;
    }

    std::string self = selfExePath();
    if (self.empty()) {
        err = "Çalışan uygulama yolu belirlenemedi.";
        return false;
    }

    fs::create_directories(out, ec);
    if (ec) { err = "Hedef klasör oluşturulamadı: " + out.string(); return false; }

    // Hedef, proje kökünün İÇİNDEyse asset tarayıcısı onu atlamalı
    // (kendi çıktımızı yeniden kopyalama döngüsü olmasın).
    fs::path outCanon = fs::weakly_canonical(out, ec);

    int copiedAssets = 0, copiedDlls = 0;

    // ── 1) Runtime exe ──────────────────────────────────────────────────
    fs::path selfP(self);
    fs::path runtimeRoot = out;
    fs::path exeDst;
#if defined(__APPLE__)
    const fs::path sourceBundle = containingAppBundle(selfP);
    fs::path destinationBundle;
    if (!sourceBundle.empty()) {
        destinationBundle = out / (opt.exeName + ".app");
        fs::remove_all(destinationBundle, ec);
        if (ec) { err = "Eski .app kaldırılamadı: " + ec.message(); return false; }
        fs::copy(sourceBundle, destinationBundle,
                 fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
        if (ec) { err = ".app kopyalanamadı: " + ec.message(); return false; }
        runtimeRoot = destinationBundle / "Contents" / "Resources";
        fs::create_directories(runtimeRoot, ec);
        exeDst = destinationBundle;
    } else {
        exeDst = out / opt.exeName;
        fs::copy_file(selfP, exeDst, fs::copy_options::overwrite_existing, ec);
    }
#elif defined(_WIN32)
    exeDst = out / (opt.exeName + ".exe");
    fs::copy_file(selfP, exeDst, fs::copy_options::overwrite_existing, ec);
#else
    exeDst = out / opt.exeName;
    fs::copy_file(selfP, exeDst, fs::copy_options::overwrite_existing, ec);
#endif
    if (ec) { err = "Runtime kopyalanamadı: " + ec.message(); return false; }
#if !defined(_WIN32)
    if (exeDst.extension() != ".app") {
        fs::permissions(exeDst,
            fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
            fs::perm_options::add, ec);
        if (ec) { err = "Çalıştırma izni ayarlanamadı: " + ec.message(); return false; }
    }
#endif

    // ── 2) Exe'nin yanindaki DLL'ler (SDL2.dll, glew32.dll ...) ────────
    for (auto& e : fs::directory_iterator(selfP.parent_path(), ec)) {
        if (!e.is_regular_file()) continue;
        std::string x = e.path().extension().string();
        std::transform(x.begin(), x.end(), x.begin(), ::tolower);
        if (x != ".dll") continue;
        fs::copy_file(e.path(), out / e.path().filename(),
                      fs::copy_options::overwrite_existing, ec);
        if (!ec) copiedDlls++;
    }

    // ── 3) Oyun varlıkları (klasör yapısı korunarak) ────────────────────
    for (auto it = fs::recursive_directory_iterator(
             projectRoot, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); ++it) {

        const fs::path& p = it->path();

        if (it->is_directory()) {
            std::string dname = p.filename().string();
            fs::path pc = fs::weakly_canonical(p, ec);
            bool insideOut = !outCanon.empty() && isInside(pc, outCanon);
            if (isSkippedDir(dname) || insideOut) {
                it.disable_recursion_pending();
                continue;
            }
            continue;
        }
        if (!it->is_regular_file()) continue;

        std::string fname = p.filename().string();
        if (fname == "game_boot.json" || fname == "imgui.ini" ||
            fname == ".editor_play_tmp.json") continue;
        // Derleme sisteminin JSON'ları oyun varlığı değildir.
        if (fname == "vcpkg.json" || fname == "vcpkg-configuration.json" ||
            fname == "CMakePresets.json" || fname == "CMakeUserPresets.json" ||
            fname == "compile_commands.json") continue;
        if (!isAssetExt(p.extension().string())) continue;

        fs::path rel = fs::relative(p, projectRoot, ec);
        if (ec || rel.empty()) continue;
        fs::path dst = runtimeRoot / rel;
        fs::create_directories(dst.parent_path(), ec);
        fs::copy_file(p, dst, fs::copy_options::overwrite_existing, ec);
        if (!ec) copiedAssets++;
    }

    // ── 4) game_boot.json — exe'nin "oyun kimliği" ──────────────────────
    {
        json boot;
        boot["scene"]      = bootScene;
        boot["title"]      = opt.title;
        boot["width"]      = opt.width;
        boot["height"]     = opt.height;
        boot["fullscreen"] = opt.fullscreen;
        if (!writeTextAtomically(runtimeRoot / "game_boot.json",
                                 boot.dump(2), err)) return false;
    }

    // ── 5) Oynayan kişi için kısa not ───────────────────────────────────
    {
        std::ostringstream readme;
        readme << "===========================================\n"
               << "  " << opt.title << "\n"
               << "===========================================\n\n"
               << "Oynamak için: " << opt.exeName
#ifdef _WIN32
               << ".exe"
#elif defined(__APPLE__)
               << ".app"
#endif
               << " dosyasına çift tıklayın.\n\n"
               << "Bu klasördeki TÜM dosyalar gereklidir (varlıklar +\n"
               << "game_boot.json). Klasörü olduğu gibi taşıyın/zipleyin.\n\n"
               << "Kontroller: A/D veya ok tuşları = hareket, Space = zıpla,\n"
               << "ESC = duraklat.\n";
        if (!writeTextAtomically(out / "BENIOKU.txt", readme.str(), err)) return false;
    }

#if defined(__APPLE__)
    if (exeDst.extension() == ".app" && !adHocSign(exeDst)) {
        err = "macOS .app oluşturuldu fakat codesign başarısız oldu.";
        return false;
    }
#endif

    char buf[256];
    std::snprintf(buf, sizeof(buf),
        "%d varlık + runtime%s kopyalandı → %s",
        copiedAssets,
        copiedDlls ? (" + " + std::to_string(copiedDlls) + " dll").c_str() : "",
        out.string().c_str());
    summary = buf;

    LOG_INFO("Disa aktarma tamam: " << summary);
    return true;
}
