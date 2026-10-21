#include "Editor/Tools/TextSearch.h"
#include "Core/FileUtil.h"
#include <algorithm>
#include <cctype>

namespace fs = std::filesystem;

namespace TextSearch {

namespace {

char fold(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
bool wordChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || (static_cast<unsigned char>(c) & 0x80); }

bool matchesAt(const std::string& text, std::size_t at, const std::string& needle, bool matchCase) {
    if (at + needle.size() > text.size()) return false;
    for (std::size_t i = 0; i < needle.size(); ++i) {
        const char a = text[at + i], b = needle[i];
        if (matchCase ? a != b : fold(a) != fold(b)) return false;
    }
    return true;
}

bool wholeWordAt(const std::string& text, std::size_t at, std::size_t length) {
    const bool before = at == 0 || !wordChar(text[at - 1]);
    const bool after = at + length >= text.size() || !wordChar(text[at + length]);
    return before && after;
}

bool skippedDirectory(const std::string& name) {
    return name.empty() || name[0] == '.' || name == "build" || name == "export" || name == "dist" ||
           name == "node_modules";
}

} // namespace

std::string searchKey(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        const auto next = i + 1 < text.size() ? static_cast<unsigned char>(text[i + 1]) : 0u;
        char folded = 0;
        if (c == 0xC4 && (next == 0xB1 || next == 0xB0)) folded = 'i';        // ı İ
        else if (c == 0xC5 && (next == 0x9F || next == 0x9E)) folded = 's';   // ş Ş
        else if (c == 0xC4 && (next == 0x9F || next == 0x9E)) folded = 'g';   // ğ Ğ
        else if (c == 0xC3 && (next == 0xBC || next == 0x9C)) folded = 'u';   // ü Ü
        else if (c == 0xC3 && (next == 0xB6 || next == 0x96)) folded = 'o';   // ö Ö
        else if (c == 0xC3 && (next == 0xA7 || next == 0x87)) folded = 'c';   // ç Ç
        if (folded) {
            out += folded;
            ++i;
            continue;
        }
        out += fold(static_cast<char>(c));
    }
    return out;
}

bool containsQuery(const std::string& text, const std::string& query) {
    const std::string q = searchKey(query);
    return q.empty() || searchKey(text).find(q) != std::string::npos;
}

bool isTextFile(const fs::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    static const char* kExts[] = { ".cpp", ".h", ".hpp", ".c", ".cc", ".json", ".shader", ".csv", ".md",
                                   ".txt", ".tmj", ".glsl", ".ini", ".cmake" };
    return std::any_of(std::begin(kExts), std::end(kExts), [&](const char* e) { return ext == e; });
}

std::vector<Match> findAll(const std::string& text, const std::string& needle, bool matchCase, bool wholeWord) {
    std::vector<Match> out;
    if (needle.empty()) return out;
    int line = 1;
    std::size_t lineStart = 0;
    for (std::size_t i = 0; i + needle.size() <= text.size(); ++i) {
        if (text[i] == '\n') {
            ++line;
            lineStart = i + 1;
            continue;
        }
        if (!matchesAt(text, i, needle, matchCase) || (wholeWord && !wholeWordAt(text, i, needle.size()))) continue;
        out.push_back({ i, needle.size(), line, static_cast<int>(i - lineStart) + 1 });
        // Eşleşmenin içindeki satır sonları sayılır (çok satırlı aramada satır kaymasın).
        for (std::size_t k = i + 1; k < i + needle.size(); ++k)
            if (text[k] == '\n') { ++line; lineStart = k + 1; }
        i += needle.size() - 1;
    }
    return out;
}

int nearest(const std::vector<Match>& matches, std::size_t cursor, bool forward) {
    if (matches.empty()) return -1;
    if (forward) {
        for (std::size_t i = 0; i < matches.size(); ++i)
            if (matches[i].begin >= cursor) return static_cast<int>(i);
        return 0;
    }
    for (std::size_t i = matches.size(); i-- > 0;)
        if (matches[i].begin < cursor) return static_cast<int>(i);
    return static_cast<int>(matches.size()) - 1;
}

std::string replaceAll(const std::string& text, const std::string& needle, const std::string& replacement,
                       bool matchCase, bool wholeWord, int* count) {
    const std::vector<Match> matches = findAll(text, needle, matchCase, wholeWord);
    if (count) *count = static_cast<int>(matches.size());
    if (matches.empty()) return text;
    std::string out;
    out.reserve(text.size());
    std::size_t at = 0;
    for (const Match& m : matches) {
        out.append(text, at, m.begin - at);
        out += replacement;
        at = m.begin + m.length;
    }
    out.append(text, at, std::string::npos);
    return out;
}

namespace {
// candidate[from..] içinde açgözlü sıralı eşleşme; eşleşmezse -1.
int fuzzyFrom(const std::string& query, const std::string& candidate, std::size_t from) {
    int score = 0, run = 0;
    std::size_t qi = 0, last = std::string::npos;
    for (std::size_t ci = from; ci < candidate.size() && qi < query.size(); ++ci) {
        if (fold(candidate[ci]) != fold(query[qi])) {
            run = 0;
            continue;
        }
        int bonus = 2;
        const char prev = ci > 0 ? candidate[ci - 1] : '/';
        if (prev == '/' || prev == '\\' || prev == '_' || prev == '-' || prev == ' ' || prev == '.') bonus += 8;
        else if (std::isupper(static_cast<unsigned char>(candidate[ci])) && std::islower(static_cast<unsigned char>(prev))) bonus += 6;
        bonus += run * 4;   // ardışık harfler
        if (last != std::string::npos) bonus -= static_cast<int>(std::min<std::size_t>(ci - last - 1, 8));   // aradaki boşluk
        score += bonus;
        last = ci;
        ++run;
        ++qi;
    }
    return qi < query.size() ? -1 : score;
}
} // namespace

int fuzzyScore(const std::string& query, const std::string& candidate) {
    if (query.empty()) return 0;
    const std::size_t slash = candidate.find_last_of("/\\");
    const std::size_t nameStart = slash == std::string::npos ? 0 : slash + 1;
    // Önce yalnız dosya adında (değerli), olmazsa bütün yolda.
    int score = fuzzyFrom(query, candidate, nameStart);
    if (score >= 0) {
        score += 30;
        if (candidate.size() - nameStart >= query.size() && matchesAt(candidate, nameStart, query, false))
            score += 25;   // ad bu sorguyla başlıyor
    } else {
        score = fuzzyFrom(query, candidate, 0);
        if (score < 0) return -1;
    }
    return std::max(0, score * 4 - static_cast<int>(std::min<std::size_t>(candidate.size(), 200)) / 8);
}

std::vector<std::string> listProjectFiles(const fs::path& root, std::size_t maxFiles) {
    std::vector<std::string> out;
    std::error_code ec;
    if (!fs::is_directory(root, ec)) return out;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().u8string();
        std::error_code typeEc;
        if (it->is_directory(typeEc)) {
            if (skippedDirectory(name)) it.disable_recursion_pending();
            continue;
        }
        if (name.empty() || name[0] == '.' || !it->is_regular_file(typeEc)) continue;
        out.push_back(fs::relative(it->path(), root, typeEc).generic_u8string());
        if (out.size() >= maxFiles) break;
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<FileHit> searchFiles(const fs::path& root, const std::string& needle, bool matchCase, std::size_t maxHits) {
    std::vector<FileHit> out;
    if (needle.empty()) return out;
    for (const std::string& rel : listProjectFiles(root)) {
        const fs::path path = root / fs::u8path(rel);
        if (!isTextFile(path)) continue;
        std::string text;
        if (!FileUtil::readFile(path, text) || text.size() > 4u * 1024u * 1024u) continue;
        for (const Match& m : findAll(text, needle, matchCase)) {
            std::size_t ls = text.rfind('\n', m.begin);
            ls = ls == std::string::npos ? 0 : ls + 1;
            std::size_t le = text.find('\n', m.begin);
            if (le == std::string::npos) le = text.size();
            std::string snippet = text.substr(ls, std::min<std::size_t>(le - ls, 200));
            const std::size_t first = snippet.find_first_not_of(" \t");
            snippet = first == std::string::npos ? std::string() : snippet.substr(first);
            // CRLF dosyalar (Windows): satır sonundaki \r ve boşluklar kırpılır.
            while (!snippet.empty() && (snippet.back() == '\r' || snippet.back() == ' ' || snippet.back() == '\t'))
                snippet.pop_back();
            out.push_back({ rel, m.line, m.column, snippet });
            if (out.size() >= maxHits) return out;
        }
    }
    return out;
}

} // namespace TextSearch
