#include "Core/FileUtil.h"
#include <atomic>
#include <fstream>
#include <sstream>

#if defined(_WIN32)
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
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
    // Aynı süreçte eşzamanlı iki yazma aynı geçici adı kullanmasın.
    static std::atomic<unsigned> sequence{ 0 };
    const fs::path temporary =
        path.string() + ".tmp" + std::to_string(sequence.fetch_add(1));
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) return fail(path.filename().string() + " yazılamadı");
        out << contents;
        out.flush();
        if (!out) {
            out.close();
            std::error_code ignored;
            fs::remove(temporary, ignored);
            return fail(path.filename().string() + " tamamlanamadı (disk dolu olabilir)");
        }
    }
#if defined(_WIN32)
    if (!MoveFileExW(temporary.wstring().c_str(), path.wstring().c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        return fail(path.filename().string() + " yerine konamadı");
    }
#else
    std::error_code ec;
    fs::rename(temporary, path, ec);
    if (ec) {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        return fail(path.filename().string() + " yerine konamadı: " + ec.message());
    }
#endif
    return true;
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
