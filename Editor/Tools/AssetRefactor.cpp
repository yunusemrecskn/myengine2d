#include "Editor/Tools/AssetRefactor.h"
#include "Assets/AssetMeta.h"
#include "Core/FileUtil.h"
#include "Editor/Content/AssetTypes.h"
#include "Editor/Tools/TextSearch.h"
#include "Scene/Autotile.h"

namespace fs = std::filesystem;

namespace AssetRefactor {

namespace {

// Tırnaklı başvuruları sayar; out verilirse yeni yollu metni yazar. Dosyada
// yalnız tam yol ("art/a.png"), klasörde yalnız önek ("art/...) eşleşir:
// "art" adında bir nesne adı klasör başvurusu sayılmaz.
int scan(const std::string& text, const Move& move, std::string* out) {
    const std::string needle = "\"" + move.from + (move.directory ? "/" : "\"");
    int count = 0;
    std::size_t pos = 0, copied = 0;
    while ((pos = text.find(needle, pos)) != std::string::npos) {
        ++count;
        if (out) {
            out->append(text, copied, pos + 1 - copied);
            out->append(move.to);
            copied = pos + 1 + move.from.size();
        }
        pos += needle.size();
    }
    if (out && count) out->append(text, copied, std::string::npos);
    return count;
}

// Taşınan dosyanın yan dosyaları: (eski, yeni) köke göreli.
std::vector<std::pair<std::string, std::string>> sidecarMoves(const fs::path& root, const Move& move) {
    std::vector<std::pair<std::string, std::string>> out;
    if (move.directory) return out;   // klasörün içindekiler zaten onunla gider
    std::error_code ec;
    const auto add = [&](const std::string& from, const std::string& to) {
        if (!from.empty() && from != move.from && fs::is_regular_file(root / fs::u8path(from), ec))
            out.emplace_back(from, to);
    };
    add(AssetMeta::metaPath(move.from), AssetMeta::metaPath(move.to));
    if (AssetTypes::isImage(fs::u8path(move.from).extension().u8string()))
        add(Autotile::sidecarPath(move.from), Autotile::sidecarPath(move.to));
    return out;
}

bool present(const fs::path& path) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(path, ec));
}

// Hedef boş mu? Yalnız harf büyüklüğü değişen ad (macOS/Windows'ta aynı dosya) da boş sayılır.
bool targetFree(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    return !present(to) || fs::equivalent(from, to, ec);
}

} // namespace

int rewrite(std::string& text, const Move& move) {
    if (move.from.empty()) return 0;
    std::string out;
    const int count = scan(text, move, &out);
    if (count) text = std::move(out);
    return count;
}

std::string remap(const std::string& path, const Move& move) {
    if (path == move.from) return move.to;
    const std::size_t n = move.from.size();
    if (move.directory && path.size() > n && path.compare(0, n, move.from) == 0 && path[n] == '/')
        return move.to + path.substr(n);
    return {};
}

std::vector<std::string> sidecars(const fs::path& root, const std::string& rel) {
    std::vector<std::string> out;
    for (const auto& [from, to] : sidecarMoves(root, { rel, rel, false })) out.push_back(from);
    return out;
}

std::vector<FileRefs> findReferences(const fs::path& root, const std::string& rel, bool directory) {
    std::vector<FileRefs> out;
    if (rel.empty()) return out;
    const Move probe{ rel, rel, directory };
    for (const std::string& file : TextSearch::listProjectFiles(root)) {
        const fs::path path = root / fs::u8path(file);
        if (!TextSearch::isTextFile(path)) continue;
        std::string text;
        if (!FileUtil::readFile(path, text) || text.size() > 4u * 1024u * 1024u) continue;
        if (const int count = scan(text, probe, nullptr)) out.push_back({ file, count });
    }
    return out;
}

int totalReferences(const std::vector<FileRefs>& refs) {
    int total = 0;
    for (const FileRefs& r : refs) total += r.count;
    return total;
}

Result move(const fs::path& root, const Move& move, bool updateReferences) {
    Result result;
    const auto fail = [&](std::string why) {
        result.error = std::move(why);
        return result;
    };
    if (move.from.empty() || move.to.empty() || move.from == move.to) return fail("Yeni yer eskisiyle aynı.");
    const fs::path from = root / fs::u8path(move.from);
    const fs::path to = root / fs::u8path(move.to);
    if (!FileUtil::isInside(from, root) || !FileUtil::isInside(to, root) ||
        from.lexically_normal() == root.lexically_normal())
        return fail("Proje klasörünün dışına taşınamaz.");
    std::error_code ec;
    if (!present(from)) return fail("Bulunamadı: " + move.from);
    if (move.directory && !remap(move.to, move).empty())
        return fail("Klasör kendi içine taşınamaz.");
    if (!fs::is_directory(to.parent_path(), ec)) return fail("Hedef klasör yok.");
    if (!targetFree(from, to)) return fail("Bu adda bir öğe zaten var: " + to.filename().u8string());

    const auto sides = sidecarMoves(root, move);
    for (const auto& [sideFrom, sideTo] : sides)
        if (!targetFree(root / fs::u8path(sideFrom), root / fs::u8path(sideTo)))
            return fail("Yan dosya zaten var: " + sideTo);

    // Başvurular taşımadan önce eski yerlerinde bulunur.
    const std::vector<FileRefs> refs =
        updateReferences ? findReferences(root, move.from, move.directory) : std::vector<FileRefs>{};

    fs::rename(from, to, ec);
    if (ec) return fail("Taşınamadı: " + ec.message());
    result.ok = true;
    result.moved.emplace_back(move.from, move.to);
    for (const auto& [sideFrom, sideTo] : sides) {
        fs::rename(root / fs::u8path(sideFrom), root / fs::u8path(sideTo), ec);
        if (ec) result.warnings.push_back(sideFrom + " taşınamadı: " + ec.message());
        else result.moved.emplace_back(sideFrom, sideTo);
    }

    for (const FileRefs& ref : refs) {
        std::string now = remap(ref.path, move);
        for (const auto& [sideFrom, sideTo] : sides)
            if (ref.path == sideFrom) now = sideTo;
        if (now.empty()) now = ref.path;
        const fs::path path = root / fs::u8path(now);
        std::string text, error;
        if (!FileUtil::readFile(path, text)) {
            result.warnings.push_back(now + " okunamadı");
            continue;
        }
        const int count = rewrite(text, move);
        if (count == 0) continue;
        if (!FileUtil::writeFileAtomically(path, text, &error)) {
            result.warnings.push_back(now + " yazılamadı: " + error);
            continue;
        }
        result.rewritten.push_back(now);
        result.references += count;
    }
    return result;
}

} // namespace AssetRefactor
