#include "Core/PlatformPaths.h"

#include <system_error>
#include <vector>

#if defined(_WIN32)
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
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

} // namespace PlatformPaths
