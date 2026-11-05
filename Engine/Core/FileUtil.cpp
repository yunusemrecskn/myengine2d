#include "Core/FileUtil.h"
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

#if defined(_WIN32)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
  #include <io.h>
  #include <process.h>
#else
  #include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace FileUtil {

bool readFile(const fs::path& path, std::string& out) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    std::ostringstream ss;
    ss << file.rdbuf();
    if (file.bad()) return false;
    out = ss.str();
    return true;
}

bool writeFileAtomically(const fs::path& path, const std::string& contents, std::string* error) {
    auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    // Süreçler arasında da benzersiz; eski dosya veya symlink asla açılmaz.
    static std::atomic<unsigned> sequence{ 0 };
    fs::path temporary;
    int fd = -1;
    for (int attempt = 0; attempt < 64; ++attempt) {
        temporary = path;
#if defined(_WIN32)
        temporary += ".tmp" + std::to_string(_getpid()) + "-" + std::to_string(sequence.fetch_add(1));
        fd = _wopen(temporary.c_str(), _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY, _S_IREAD | _S_IWRITE);
#else
        temporary += ".tmp" + std::to_string(getpid()) + "-" + std::to_string(sequence.fetch_add(1));
        fd = ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666);
#endif
        if (fd >= 0 || errno != EEXIST) break;
    }
    if (fd < 0) return fail(path.filename().u8string() + " yazılamadı");
#if defined(_WIN32)
    FILE* out = _fdopen(fd, "wb");
#else
    FILE* out = fdopen(fd, "wb");
#endif
    const auto removeTemporary = [&] { std::error_code ignored; fs::remove(temporary, ignored); };
    if (!out) {
#if defined(_WIN32)
        _close(fd);
#else
        ::close(fd);
#endif
        removeTemporary();
        return fail(path.filename().u8string() + " yazılamadı");
    }
    bool ok = std::fwrite(contents.data(), 1, contents.size(), out) == contents.size();
    if (std::fflush(out) != 0) ok = false;
#if defined(_WIN32)
    if (ok && _commit(fd) != 0) ok = false;
#else
    if (ok && fsync(fd) != 0) ok = false;
#endif
    if (std::fclose(out) != 0) ok = false;
    if (!ok) {
        removeTemporary();
        return fail(path.filename().u8string() + " tamamlanamadı (disk dolu olabilir)");
    }
    if (!replaceFile(temporary, path)) {
#if defined(_WIN32)
        const DWORD replaceError = GetLastError();
#endif
        std::error_code ignored;
        fs::remove(temporary, ignored);
#if defined(_WIN32)
        return fail(path.filename().u8string() + " yerine konamadı (Windows " + std::to_string(replaceError) + ")");
#else
        return fail(path.filename().u8string() + " yerine konamadı");
#endif
    }
    return true;
}

bool replaceFile(const fs::path& from, const fs::path& to) {
#if defined(_WIN32)
    // A concurrent replacement or virus scanner can briefly hold the target
    // without FILE_SHARE_DELETE. Retrying the atomic rename preserves the old
    // file; deleting the destination first would lose that guarantee.
    const ULONGLONG started = GetTickCount64();
    for (;;) {
        if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return true;
        const DWORD failure = GetLastError();
        const DWORD attributes = GetFileAttributesW(to.c_str());
        const bool permanentTarget = attributes != INVALID_FILE_ATTRIBUTES &&
            (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY));
        if (permanentTarget || (failure != ERROR_SHARING_VIOLATION && failure != ERROR_LOCK_VIOLATION &&
                                failure != ERROR_ACCESS_DENIED) || GetTickCount64() - started >= 1000) {
            SetLastError(failure);
            return false;
        }
        Sleep(5);
    }
#else
    std::error_code ec;
    fs::rename(from, to, ec);
    return !ec;
#endif
}

bool isInside(const fs::path& child, const fs::path& parent) {
    if (child.empty() || parent.empty()) return false;
    const fs::path c = child.lexically_normal();
    const fs::path p = parent.lexically_normal();
    if (c == p) return true;
    const fs::path rel = c.lexically_relative(p);
    if (rel.empty() || rel.is_absolute()) return false;
    return *rel.begin() != "..";
}

} // namespace FileUtil
