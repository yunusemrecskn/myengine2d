#include "Platform/PlatformPaths.h"

#include <system_error>
#include <vector>

#include <cstdlib>

#if defined(_WIN32)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
  #include <shlobj.h>
#elif defined(__APPLE__)
  #include <mach-o/dyld.h>
  #include <cstdlib>
#else
  #include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {

fs::path normalized(const fs::path& path) {
    if (path.empty()) return {};
    std::error_code ec;
    fs::path result = fs::weakly_canonical(path, ec);
    return ec ? path.lexically_normal() : result;
}

} // namespace

namespace PlatformPaths {

fs::path executablePath() {
#if defined(_WIN32)
    std::vector<wchar_t> buffer(512);
    for (;;) {
        SetLastError(ERROR_SUCCESS);
        DWORD length = GetModuleFileNameW(
            nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) return {};
        if (length < buffer.size() - 1 || GetLastError() != ERROR_INSUFFICIENT_BUFFER)
            return normalized(fs::path(buffer.data(), buffer.data() + length));
        buffer.resize(buffer.size() * 2);
    }
#elif defined(__APPLE__)
    uint32_t size = 0;
    (void)_NSGetExecutablePath(nullptr, &size);
    if (size == 0) return {};

    std::vector<char> buffer(static_cast<std::size_t>(size) + 1, '\0');
    if (_NSGetExecutablePath(buffer.data(), &size) != 0) return {};
    return normalized(fs::path(buffer.data()));
#else
    std::vector<char> buffer(512);
    for (;;) {
        const ssize_t length = readlink("/proc/self/exe", buffer.data(), buffer.size() - 1);
        if (length < 0) return {};
        if (static_cast<std::size_t>(length) < buffer.size() - 1) {
            buffer[static_cast<std::size_t>(length)] = '\0';
            return normalized(fs::path(buffer.data()));
        }
        buffer.resize(buffer.size() * 2);
    }
#endif
}

fs::path executableDirectory() {
    const fs::path executable = executablePath();
    return executable.empty() ? fs::path{} : executable.parent_path();
}

fs::path resourceDirectory() {
    const fs::path executableDir = executableDirectory();
    if (executableDir.empty()) return {};

#if defined(__APPLE__)
    // <Name>.app/Contents/MacOS/<binary> -> <Name>.app/Contents/Resources
    const fs::path contents = executableDir.parent_path();
    if (executableDir.filename() == "MacOS" && contents.filename() == "Contents") {
        const fs::path resources = contents / "Resources";
        std::error_code ec;
        if (fs::is_directory(resources, ec)) return normalized(resources);
    }
#endif

    return executableDir;
}

fs::path engineDataDirectory() {
    std::error_code ec;
    if (const char* overridden = std::getenv("MYENGINE_DATA_DIR");
        overridden && overridden[0] && fs::is_directory(overridden, ec))
        return normalized(overridden);
#ifdef MYENGINE_DEV_SOURCE_DIR
    // Geliştirmede kaynak ağacı önce gelir: derleme klasöründeki kopya ancak
    // uygulama yeniden bağlanınca tazelenir.
    if (fs::is_directory(MYENGINE_DEV_SOURCE_DIR "/templates", ec))
        return normalized(MYENGINE_DEV_SOURCE_DIR);
#endif
    const fs::path resources = resourceDirectory();
    if (!resources.empty() && fs::is_directory(resources / "engine", ec))
        return normalized(resources / "engine");
    return {};
}

namespace {

fs::path homeDirectory() {
#if defined(_WIN32)
    if (const char* profile = std::getenv("USERPROFILE"); profile && profile[0]) return profile;
#else
    if (const char* home = std::getenv("HOME"); home && home[0]) return home;
#endif
    return {};
}

#if defined(_WIN32)
fs::path knownFolder(REFKNOWNFOLDERID id) {
    PWSTR raw = nullptr;
    fs::path result;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &raw)) && raw)
        result = fs::path(raw);
    if (raw) CoTaskMemFree(raw);
    return result;
}
#endif

fs::path ensured(const fs::path& dir) {
    if (dir.empty()) return {};
    std::error_code ec;
    fs::create_directories(dir, ec);
    return fs::is_directory(dir, ec) ? dir : fs::path{};
}

// Uygulama adı klasör adı olur: oyunun başlığı "Oyun: Bölüm 1" ya da "A/B"
// olabilir. Dosya sisteminin kabul etmediği karakterler '_' olur; "." / ".."
// ve Windows'un ayrılmış adları (CON, NUL, COM1...) kullanılmaz.
std::string appOrDefault(const std::string& appName) {
    std::string out;
    for (const char c : appName) {
        const auto u = static_cast<unsigned char>(c);
        out += (u < 0x20 || std::string("<>:\"/\\|?*").find(c) != std::string::npos) ? '_' : c;
    }
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    std::string upper;
    for (const char c : out.substr(0, out.find('.')))
        upper += static_cast<char>(c >= 'a' && c <= 'z' ? c - 32 : c);
    static const char* reserved[] = { "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4",
                                      "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2",
                                      "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9" };
    for (const char* r : reserved)
        if (upper == r) out.insert(out.begin(), '_');
    return out.empty() ? std::string("MyEngine2D") : out;
}

} // namespace

fs::path userDataDirectory(const std::string& appName) {
    const std::string app = appOrDefault(appName);
    if (const char* root = std::getenv("MYENGINE_USER_ROOT"); root && root[0])
        return ensured(fs::u8path(root) / "data" / fs::u8path(app));
#if defined(_WIN32)
    const fs::path base = knownFolder(FOLDERID_RoamingAppData);
    return ensured(base.empty() ? fs::path{} : base / "MyEngine" / app);
#elif defined(__APPLE__)
    const fs::path home = homeDirectory();
    return ensured(home.empty() ? fs::path{}
                                : home / "Library" / "Application Support" / "MyEngine" / app);
#else
    const char* xdg = std::getenv("XDG_DATA_HOME");
    const fs::path base = (xdg && xdg[0]) ? fs::path(xdg) : homeDirectory() / ".local" / "share";
    return ensured(base / "MyEngine" / app);
#endif
}

fs::path cacheDirectory(const std::string& appName) {
    const std::string app = appOrDefault(appName);
    if (const char* root = std::getenv("MYENGINE_USER_ROOT"); root && root[0])
        return ensured(fs::u8path(root) / "cache" / fs::u8path(app));
#if defined(_WIN32)
    const fs::path base = knownFolder(FOLDERID_LocalAppData);
    return ensured(base.empty() ? fs::path{} : base / "MyEngine" / app / "Cache");
#elif defined(__APPLE__)
    const fs::path home = homeDirectory();
    return ensured(home.empty() ? fs::path{} : home / "Library" / "Caches" / app);
#else
    const char* xdg = std::getenv("XDG_CACHE_HOME");
    const fs::path base = (xdg && xdg[0]) ? fs::path(xdg) : homeDirectory() / ".cache";
    return ensured(base / app);
#endif
}

fs::path logDirectory(const std::string& appName) {
    const std::string app = appOrDefault(appName);
    if (const char* root = std::getenv("MYENGINE_USER_ROOT"); root && root[0])
        return ensured(fs::u8path(root) / "logs" / fs::u8path(app));
#if defined(_WIN32)
    const fs::path base = knownFolder(FOLDERID_LocalAppData);
    return ensured(base.empty() ? fs::path{} : base / "MyEngine" / app / "Logs");
#elif defined(__APPLE__)
    const fs::path home = homeDirectory();
    return ensured(home.empty() ? fs::path{} : home / "Library" / "Logs" / app);
#else
    return ensured(cacheDirectory(app) / "logs");
#endif
}

fs::path documentsDirectory() {
#if defined(_WIN32)
    fs::path docs = knownFolder(FOLDERID_Documents);
    if (!docs.empty()) return docs;
#endif
    const fs::path home = homeDirectory();
    if (home.empty()) return {};
    std::error_code ec;
    if (fs::is_directory(home / "Documents", ec)) return home / "Documents";
    return home;
}

} // namespace PlatformPaths
