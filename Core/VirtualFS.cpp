#include "Core/VirtualFS.h"
#include <cctype>
#include "Core/FileUtil.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace fs = std::filesystem;

namespace {

constexpr char kMagic[8]    = { 'M', 'E', 'P', 'A', 'K', '0', '0', '1' };
constexpr char kEndMagic[8] = { 'M', 'E', 'P', 'A', 'K', 'E', 'N', 'D' };

struct PakEntry {
    std::uint64_t offset = 0;   // dosya başına göre (mutlak)
    std::uint64_t size = 0;
};

std::mutex g_mutex;
fs::path g_file;
std::unordered_map<std::string, PakEntry> g_entries;

template <typename T> void putLE(std::string& out, T value) {
    for (size_t i = 0; i < sizeof(T); ++i)
        out += static_cast<char>((static_cast<std::uint64_t>(value) >> (8 * i)) & 0xFF);
}

template <typename T> T getLE(const unsigned char* p) {
    std::uint64_t v = 0;
    for (size_t i = 0; i < sizeof(T); ++i) v |= static_cast<std::uint64_t>(p[i]) << (8 * i);
    return static_cast<T>(v);
}

} // namespace

namespace VirtualFS {

std::string normalize(const std::string& path) {
    std::string p = path;
    std::replace(p.begin(), p.end(), '\\', '/');
    if (!p.empty() && (p[0] == '/' || (p.size() > 1 && p[1] == ':'))) return p;   // mutlak
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= p.size()) {
        const size_t slash = p.find('/', start);
        const std::string part = p.substr(start, slash == std::string::npos ? std::string::npos
                                                                            : slash - start);
        if (part == "..") {
            if (!parts.empty() && parts.back() != "..") parts.pop_back();
            else parts.push_back(part);
        } else if (!part.empty() && part != ".") {
            parts.push_back(part);
        }
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    std::string out;
    for (const std::string& part : parts) {
        if (!out.empty()) out += '/';
        out += part;
    }
    return out;
}

bool mount(const fs::path& file, std::string& error) {
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    if (!in) { error = "paket açılamadı: " + file.string(); return false; }
    const std::uint64_t fileSize = static_cast<std::uint64_t>(in.tellg());
    if (fileSize < 32) { error = "paket çok küçük"; return false; }
    unsigned char tail[16];
    in.seekg(static_cast<std::streamoff>(fileSize - 16));
    in.read(reinterpret_cast<char*>(tail), 16);
    if (!in || std::memcmp(tail + 8, kEndMagic, 8) != 0) {
        error = "paket imzası yok";
        return false;
    }
    const std::uint64_t indexOffset = getLE<std::uint64_t>(tail);   // mutlak
    // Taşmaya dayanıklı denetim: bozuk bir paket dev bir ayırmaya yol açmasın.
    if (indexOffset > fileSize - 16 || fileSize - 16 - indexOffset < 4) {
        error = "paket dizini bozuk";
        return false;
    }
    std::string index(static_cast<size_t>(fileSize - 16 - indexOffset), '\0');
    in.seekg(static_cast<std::streamoff>(indexOffset));
    in.read(index.data(), static_cast<std::streamsize>(index.size()));
    if (!in) { error = "paket dizini okunamadı"; return false; }

    const auto* p = reinterpret_cast<const unsigned char*>(index.data());
    const unsigned char* end = p + index.size();
    const std::uint32_t count = getLE<std::uint32_t>(p);
    p += 4;
    // Her girdi en az 18 bayttır (u16 uzunluk + u64 konum + u64 boyut).
    if (count > (index.size() - 4) / 18) { error = "paket dizini bozuk"; return false; }
    std::unordered_map<std::string, PakEntry> entries;
    entries.reserve(count);
    std::uint64_t lowest = indexOffset;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (end - p < 2) { error = "paket dizini kısa"; return false; }
        const std::uint16_t len = getLE<std::uint16_t>(p);
        p += 2;
        if (end - p < static_cast<std::ptrdiff_t>(len) + 16) { error = "paket dizini kısa"; return false; }
        std::string name(reinterpret_cast<const char*>(p), len);
        p += len;
        PakEntry e;
        e.offset = getLE<std::uint64_t>(p);
        e.size = getLE<std::uint64_t>(p + 8);
        p += 16;
        if (e.offset < 8 || e.offset > indexOffset || e.size > indexOffset - e.offset) {
            error = "paket girdisi taşıyor: " + name;
            return false;
        }
        lowest = std::min(lowest, e.offset);
        entries[normalize(name)] = e;
    }
    // Başlık imzası, paketin başında (dosyanın sonuna eklenmişse ortasında).
    const std::uint64_t base = count ? lowest - 8 : indexOffset - 8;
    char head[8];
    in.seekg(static_cast<std::streamoff>(base));
    in.read(head, 8);
    if (!in || std::memcmp(head, kMagic, 8) != 0) { error = "paket başlığı yok"; return false; }

    std::lock_guard<std::mutex> lock(g_mutex);
    g_file = file;
    g_entries = std::move(entries);
    return true;
}

void unmount() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_file.clear();
    g_entries.clear();
}

bool mounted() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return !g_file.empty();
}

std::size_t entryCount() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_entries.size();
}

bool inPack(const std::string& path) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return !g_file.empty() && g_entries.count(normalize(path)) > 0;
}

bool readFile(const std::string& path, std::string& out) {
    PakEntry entry;
    fs::path file;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_file.empty()) {
            const auto it = g_entries.find(normalize(path));
            if (it != g_entries.end()) {
                entry = it->second;
                file = g_file;
            }
        }
    }
    if (!file.empty()) {
        // Her okuma kendi akışını açar: ses iş parçacığı ile ana iş parçacığı
        // aynı anda okuyabilir.
        std::ifstream in(file, std::ios::binary);
        if (!in) return false;
        out.assign(static_cast<size_t>(entry.size), '\0');
        in.seekg(static_cast<std::streamoff>(entry.offset));
        in.read(out.data(), static_cast<std::streamsize>(entry.size));
        return static_cast<bool>(in);
    }
    return FileUtil::readFile(fs::u8path(path), out);
}

bool exists(const std::string& path) {
    if (inPack(path)) return true;
    std::error_code ec;
    return fs::is_regular_file(fs::u8path(path), ec);
}

} // namespace VirtualFS

namespace VirtualFS {

std::vector<std::string> list(const std::string& directory, const std::string& extension) {
    std::string prefix = normalize(directory);
    if (prefix == "." ) prefix.clear();
    if (!prefix.empty() && prefix.back() != '/') prefix += '/';
    auto matches = [&](const std::string& path) {
        if (path.compare(0, prefix.size(), prefix) != 0) return false;
        if (extension.empty()) return true;
        if (path.size() < extension.size()) return false;
        std::string tail = path.substr(path.size() - extension.size());
        std::transform(tail.begin(), tail.end(), tail.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return tail == extension;
    };
    std::vector<std::string> out;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (const auto& [path, entry] : g_entries)
            if (matches(path)) out.push_back(path);
    }
    std::error_code ec;
    const fs::path dir = prefix.empty() ? fs::path(".") : fs::u8path(prefix);
    if (fs::is_directory(dir, ec)) {
        for (auto it = fs::recursive_directory_iterator(dir, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            const std::string path = normalize(it->path().generic_u8string());
            if (matches(path)) out.push_back(path);
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

} // namespace VirtualFS

namespace PakWriter {

bool write(const fs::path& target, const std::vector<Entry>& entries, std::string& error,
           bool append, std::uint64_t* bytesWritten) {
    std::error_code ec;
    std::uint64_t base = 0;
    if (append) {
        base = fs::exists(target, ec) ? static_cast<std::uint64_t>(fs::file_size(target, ec)) : 0;
        if (ec) { error = "hedef okunamadı: " + target.string(); return false; }
    }
    std::ofstream out(target, append ? (std::ios::binary | std::ios::app)
                                     : (std::ios::binary | std::ios::trunc));
    if (!out) { error = "paket yazılamadı: " + target.string(); return false; }
    out.write(kMagic, 8);
    std::uint64_t pos = base + 8;

    std::string index;
    putLE<std::uint32_t>(index, static_cast<std::uint32_t>(entries.size()));
    std::unordered_set<std::string> seen;
    for (const Entry& e : entries) {
        const std::string name = VirtualFS::normalize(e.name);
        if (name.empty() || name.size() > 0xFFFF) { error = "geçersiz paket yolu: " + e.name; return false; }
        if (!seen.insert(name).second) {
            error = "pakette yinelenen yol: " + name;
            return false;
        }
        std::string data;
        if (!e.source.empty()) {
            if (!FileUtil::readFile(e.source, data)) { error = "okunamadı: " + e.source.string(); return false; }
        } else {
            data = e.data;
        }
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        if (!out) { error = "paket yazılamadı (disk dolu olabilir)"; return false; }
        putLE<std::uint16_t>(index, static_cast<std::uint16_t>(name.size()));
        index += name;
        putLE<std::uint64_t>(index, pos);
        putLE<std::uint64_t>(index, static_cast<std::uint64_t>(data.size()));
        pos += data.size();
    }
    const std::uint64_t indexOffset = pos;
    out.write(index.data(), static_cast<std::streamsize>(index.size()));
    std::string tail;
    putLE<std::uint64_t>(tail, indexOffset);
    tail.append(kEndMagic, 8);
    out.write(tail.data(), static_cast<std::streamsize>(tail.size()));
    out.flush();
    if (!out) { error = "paket tamamlanamadı (disk dolu olabilir)"; return false; }
    if (bytesWritten) *bytesWritten = pos + index.size() + tail.size() - base;
    return true;
}

} // namespace PakWriter
