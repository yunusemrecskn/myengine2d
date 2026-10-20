// Fuzz sürücüsü (libFuzzer olmayan derleyiciler için; C5.2).
//
//   MyEngineFuzz_scene [--iterations N] [--seconds T] [--seed S] [--max-len L]
//                      [--keep-last DOSYA] [--repro DOSYA] <çekirdek dosya/klasör>...
//
// Çekirdekleri olduğu gibi, sonra rastgele bozarak hedefe verir: bit çevirme,
// ilginç bayt, silme, ekleme, parça çoğaltma, JSON belirteçleri (null, 1e309,
// derin iç içe), sayı değiştirme, başka çekirdekle birleştirme, kesme. JSON
// çekirdeklerde yarı yarıya yapıyı bilen bozma: ağaçtan rastgele bir değer uç
// değere, yanlış türe ya da boşa çevrilir, alan silinir, dizi elemanı
// çoğaltılır (ayrıştırıcıdan geçip okuyucunun derinine iner). Tohum
// aynıysa dizi aynıdır. Çökmede yığın izi yazılır; --keep-last her girdiyi
// çağırmadan önce dosyaya yazar (yavaş; çöken girdiyi yakalamak için).
#include "FuzzTarget.h"
#include "Core/Log.h"
#include "Platform/CrashHandler.h"
#include "nlohmann/json.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>

namespace fs = std::filesystem;

[[noreturn]] void fuzzFail(const char* what) {
    std::fprintf(stderr, "FUZZ HATASI: %s\n", what);
    std::fflush(stderr);
    std::abort();
}

namespace {

std::string readAll(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void collect(const fs::path& path, std::vector<std::string>& out) {
    std::error_code ec;
    if (fs::is_directory(path, ec)) {
        for (fs::recursive_directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_regular_file(ec) && it->file_size(ec) <= (1u << 20)) out.push_back(readAll(it->path()));
    } else if (fs::is_regular_file(path, ec)) {
        out.push_back(readAll(path));
    } else {
        std::fprintf(stderr, "çekirdek bulunamadı: %s\n", path.u8string().c_str());
    }
}

const char* const kTokens[] = {
    "null", "true", "false", "0", "-1", "1e309", "-1e309", "1e-320", "2147483648", "-2147483649",
    "18446744073709551616", "0.5", "\"\"", "[]", "{}", "[[[[[[[[[[[[[[[[", "{\"\":{\"\":{\"\":",
    "\"\\u0000\"", "\"\\ud800\"", "\"../../\"", "\"/\"", ",", ":", "\"", "\\", "\xff\xfe", "\xc3\x28",
};

struct Mutator {
    std::mt19937_64 rng;
    std::size_t maxLen;
    std::size_t pick(std::size_t n) { return n ? static_cast<std::size_t>(rng() % n) : 0; }

    void nodes(nlohmann::json& j, std::vector<nlohmann::json*>& out) {
        out.push_back(&j);
        if (j.is_structured())
            for (auto& child : j) nodes(child, out);
    }

    nlohmann::json oddValue(const nlohmann::json& doc) {
        switch (pick(12)) {
        case 0: return nullptr;
        case 1: return 0;
        case 2: return -1;
        case 3: return 2147483647;
        case 4: return -1e30;
        case 5: return 1e30;
        case 6: return 1e-30;
        case 7: return "";
        case 8: return std::string(1 + pick(300), 'x');
        case 9: return nlohmann::json::array();
        case 10: return nlohmann::json::object();
        default: {   // belgenin başka bir yerinden bir değer (yanlış yerde doğru tür)
            std::vector<nlohmann::json*> all;
            nlohmann::json copy = doc;
            nodes(copy, all);
            return *all[pick(all.size())];
        }
        }
    }

    // JSON'un değerlerini bozar; dönen metin her zaman geçerli JSON'dur.
    bool mutateJson(std::string& s) {
        nlohmann::json doc = nlohmann::json::parse(s, nullptr, false);
        if (doc.is_discarded()) return false;
        const int steps = 1 + static_cast<int>(pick(4));
        for (int step = 0; step < steps; ++step) {
            std::vector<nlohmann::json*> all;
            nodes(doc, all);
            nlohmann::json& node = *all[pick(all.size())];
            switch (pick(6)) {
            case 0: case 1:
                node = oddValue(doc);
                break;
            case 2:   // sayıyı oynat
                if (node.is_number()) node = node.get<double>() * (pick(2) ? -1.0 : 1000.0);
                else node = oddValue(doc);
                break;
            case 3:   // alan sil
                if (node.is_object() && !node.empty()) {
                    auto it = node.begin();
                    std::advance(it, static_cast<long>(pick(node.size())));
                    node.erase(it);
                }
                break;
            case 4:   // dizi elemanı çoğalt (ağır sahne, çok çocuk)
                if (node.is_array() && !node.empty() && node.size() < 4096) {
                    const nlohmann::json item = node[pick(node.size())];
                    for (std::size_t n = 1 + pick(8); n > 0; --n) node.push_back(item);
                }
                break;
            default:   // dizi elemanı sil
                if (node.is_array() && !node.empty()) node.erase(node.begin() + static_cast<long>(pick(node.size())));
                break;
            }
        }
        s = doc.dump();
        return true;
    }

    void mutate(std::string& s, const std::vector<std::string>& seeds) {
        if (pick(2) && mutateJson(s)) {
            if (s.size() > maxLen) s.resize(maxLen);
            return;
        }
        const int steps = 1 + static_cast<int>(pick(6));
        for (int step = 0; step < steps; ++step) {
            switch (pick(10)) {
            case 0:   // bit çevir
                if (!s.empty()) s[pick(s.size())] ^= static_cast<char>(1u << pick(8));
                break;
            case 1: {   // ilginç bayt
                static const char kBytes[] = { 0, '\xff', '"', '{', '}', '[', ']', ',', ':', '-', '0', '9', 'e', '\\', '\n', '.' };
                if (!s.empty()) s[pick(s.size())] = kBytes[pick(sizeof(kBytes))];
                break;
            }
            case 2:   // sil
                if (!s.empty()) { const std::size_t at = pick(s.size()); s.erase(at, 1 + pick(16)); }
                break;
            case 3: {   // rastgele bayt ekle
                std::string bytes(1 + pick(8), '\0');
                for (char& c : bytes) c = static_cast<char>(rng());
                s.insert(pick(s.size() + 1), bytes);
                break;
            }
            case 4:   // parça çoğalt
                if (!s.empty()) {
                    const std::size_t at = pick(s.size());
                    const std::string chunk = s.substr(at, 1 + pick(64));
                    s.insert(pick(s.size() + 1), chunk);
                }
                break;
            case 5: case 6:   // belirteç ekle / değiştir
                if (!s.empty() && pick(2)) {
                    const std::size_t at = pick(s.size());
                    s.replace(at, 1 + pick(8), kTokens[pick(std::size(kTokens))]);
                } else {
                    s.insert(pick(s.size() + 1), kTokens[pick(std::size(kTokens))]);
                }
                break;
            case 7: {   // sayıyı değiştir
                std::vector<std::size_t> starts;
                for (std::size_t i = 0; i < s.size(); ++i)
                    if ((s[i] >= '0' && s[i] <= '9') && (i == 0 || s[i - 1] < '0' || s[i - 1] > '9')) starts.push_back(i);
                if (starts.empty()) break;
                const std::size_t at = starts[pick(starts.size())];
                std::size_t end = at;
                while (end < s.size() && ((s[end] >= '0' && s[end] <= '9') || s[end] == '.' || s[end] == 'e')) ++end;
                static const char* const kNumbers[] = { "0", "-1", "99999999", "1e30", "-1e30", "65536", "4294967295", "1e309", "0.000001" };
                s.replace(at, end - at, kNumbers[pick(std::size(kNumbers))]);
                break;
            }
            case 8:   // başka çekirdekle birleştir
                if (!seeds.empty()) {
                    const std::string& other = seeds[pick(seeds.size())];
                    if (!other.empty()) s = s.substr(0, pick(s.size() + 1)) + other.substr(pick(other.size()));
                }
                break;
            default:   // kes
                if (!s.empty()) s.resize(pick(s.size()));
                break;
            }
        }
        if (s.size() > maxLen) s.resize(maxLen);
    }
};

int call(const std::string& input, const char* keepLast) {
    if (keepLast) std::ofstream(keepLast, std::ios::binary | std::ios::trunc) << input;
    return LLVMFuzzerTestOneInput(reinterpret_cast<const std::uint8_t*>(input.data()), input.size());
}

} // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    long long iterations = 2000;
    double seconds = 0.0;
    unsigned long long seed = 1;
    std::size_t maxLen = 64 * 1024;
    const char* keepLast = nullptr;
    const char* repro = nullptr;
    std::vector<std::string> seeds;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const bool more = i + 1 < argc;
        if (a == "--iterations" && more) iterations = std::atoll(argv[++i]);
        else if (a == "--seconds" && more) seconds = std::atof(argv[++i]);
        else if (a == "--seed" && more) seed = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--max-len" && more) maxLen = static_cast<std::size_t>(std::atoll(argv[++i]));
        else if (a == "--keep-last" && more) keepLast = argv[++i];
        else if (a == "--repro" && more) repro = argv[++i];
        else collect(fs::u8path(a), seeds);
    }
    const std::string name = fs::u8path(argv[0]).stem().u8string();
    CrashHandler::install(name);
    if (repro) {   // tek girdiyi günlük açıkken çalıştır
        call(readAll(fs::u8path(repro)), nullptr);
        std::printf("tekrar: %s çökmedi\n", repro);
        return 0;
    }
    Log::setConsole(false);
    fuzzSeeds(seeds);
    if (seeds.empty()) seeds.emplace_back();
    std::printf("=== %s: %zu çekirdek, tohum %llu ===\n", name.c_str(), seeds.size(), seed);

    for (const std::string& s : seeds) call(s, keepLast);   // önce bozulmamış halleri
    Mutator m{ std::mt19937_64(seed), maxLen };
    const auto start = std::chrono::steady_clock::now();
    long long done = 0;
    for (; seconds > 0.0 || done < iterations; ++done) {
        if (seconds > 0.0 &&
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() >= seconds)
            break;
        std::string input = seeds[m.pick(seeds.size())];
        m.mutate(input, seeds);
        call(input, keepLast);
        if ((done + 1) % 1000 == 0) std::printf("  %lld girdi\n", done + 1);
    }
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::printf("=== %s: %lld bozuk girdi %.1f sn, çökme yok ===\n", name.c_str(), done, took);
    return 0;
}
