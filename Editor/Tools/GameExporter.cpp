#include "Editor/Tools/GameExporter.h"
#include "Editor/Tools/AtlasBuilder.h"
#include "Editor/Content/AssetTypes.h"
#include "Core/FileUtil.h"
#include "Core/Log.h"
#include "Platform/PlatformPaths.h"
#include "Platform/Process.h"
#include "Core/VirtualFS.h"
#include "Gameplay/ScriptModule.h"
#include "Editor/Tools/ScriptBuilder.h"
#include "Scene/ProjectSettings.h"
#include "nlohmann/json.hpp"
#include "stb/stb_image.h"
#include "stb/stb_image_write.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ctime>
#include <set>
#include <sstream>

#if defined(_WIN32)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
#endif

namespace fs = std::filesystem;
using json = nlohmann::json;

// ════════════════════════════════════════════════════════════════════════════
std::string GameExporter::selfExePath() {
    return PlatformPaths::executablePath().string();
}

fs::path GameExporter::playerTemplate() {
    std::error_code ec;
    if (const char* overridden = std::getenv("MYENGINE_PLAYER"); overridden && overridden[0])
        return overridden;
#if defined(__APPLE__)
    const fs::path name = "MyEnginePlayer.app";
#elif defined(_WIN32)
    const fs::path name = "MyEnginePlayer.exe";
#else
    const fs::path name = "MyEnginePlayer";
#endif
    if (const fs::path data = PlatformPaths::engineDataDirectory(); !data.empty()) {
        const fs::path packaged = data / "player" / name;
        if (fs::exists(packaged, ec)) return packaged;
    }
#ifdef MYENGINE_DEV_PLAYER
    if (fs::exists(MYENGINE_DEV_PLAYER, ec)) return MYENGINE_DEV_PLAYER;
#endif
    return {};
}

namespace {

// ── kopyalanacak varlık uzantıları (küçük harf) ─────────────────────────────
bool isAssetExt(std::string ext) {
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    // Editörün tanıdığı türlerle aynı liste (Editor/Content/AssetTypes.h): editörde
    // çalışan dosya dışa aktarılan oyunda da bulunur.
    return AssetTypes::isGameAsset(ext);
}

// ── atlanacak geliştirme klasörleri ─────────────────────────────────────────
bool isSkippedDir(const std::string& name) {
    static const std::set<std::string> skip = {
        "build", "x64", "debug", "release", ".vs", ".git", ".vscode",
        "vendor", "docs", "tests", "export", "node_modules", "__pycache__",
        ".editor_play",   // editörün Oynat modu geçici klasörü
        ".myengine",      // script derleme çıktısı ve yedekler
        "dist", ".github", "tools", "scripts",
    };
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return skip.count(lower) > 0;
}

bool isSkippedFile(const std::string& name) {
    static const std::set<std::string> skip = {
        "game_boot.json", "imgui.ini", ".editor_play_tmp.json",
        "vcpkg.json", "vcpkg-configuration.json", "CMakePresets.json",
        "CMakeUserPresets.json", "compile_commands.json", "CMakeLists.txt",
    };
    return skip.count(name) > 0 || (!name.empty() && name[0] == '.');
}

std::string xmlEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c;
        }
    }
    return out;
}

// Dosya adı olarak güvenli: yol ayraçları ve denetim karakterleri atılır.
std::string safeFileName(const std::string& name) {
    std::string out;
    for (char c : name) {
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' ||
            c == '<' || c == '>' || c == '|' || static_cast<unsigned char>(c) < 0x20)
            continue;
        out += c;
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    while (!out.empty() && (out.front() == ' ' || out.front() == '.')) out.erase(out.begin());
    return out;
}

void progress(const ExportOptions& opt, const std::string& line) {
    LOG_INFO("Dışa aktarma: " << line);
    if (opt.onLine) opt.onLine(line);
}

#if defined(__APPLE__)
std::string readPlistValue(const fs::path& plist, const char* key) {
    std::string out;
    Process::capture({ "/usr/libexec/PlistBuddy", "-c", std::string("Print :") + key,
                       plist.string() }, out);
    return out;
}

std::string makeInfoPlist(const std::string& executable, const std::string& name,
                          const std::string& bundleId, const std::string& version,
                          const std::string& minSystem, bool hasIcon) {
    std::ostringstream p;
    p << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      << "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
         "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
      << "<plist version=\"1.0\">\n<dict>\n";
    auto kv = [&](const char* k, const std::string& v) {
        p << "    <key>" << k << "</key>\n    <string>" << xmlEscape(v) << "</string>\n";
    };
    kv("CFBundleDevelopmentRegion", "tr");
    kv("CFBundleDisplayName", name);
    kv("CFBundleName", name);
    kv("CFBundleExecutable", executable);
    kv("CFBundleIdentifier", bundleId);
    kv("CFBundleInfoDictionaryVersion", "6.0");
    kv("CFBundlePackageType", "APPL");
    kv("CFBundleShortVersionString", version);
    kv("CFBundleVersion", version);
    if (!minSystem.empty()) kv("LSMinimumSystemVersion", minSystem);
    kv("LSApplicationCategoryType", "public.app-category.games");
    kv("NSPrincipalClass", "NSApplication");
    if (hasIcon) kv("CFBundleIconFile", "AppIcon");
    p << "    <key>NSHighResolutionCapable</key>\n    <true/>\n"
      << "    <key>NSSupportsAutomaticGraphicsSwitching</key>\n    <true/>\n"
      << "</dict>\n</plist>\n";
    return p.str();
}

// PNG → AppIcon.icns (macOS'un kendi sips ve iconutil araçlarıyla).
bool makeIcns(const fs::path& png, const fs::path& icns, std::string& error) {
    std::error_code ec;
    const fs::path work = fs::temp_directory_path(ec) / ("myengine_icon_" +
        std::to_string(std::hash<std::string>{}(icns.string())) + ".iconset");
    fs::remove_all(work, ec);
    fs::create_directories(work, ec);
    struct Size { int px; const char* name; };
    const Size sizes[] = {
        { 16, "icon_16x16.png" }, { 32, "icon_16x16@2x.png" }, { 32, "icon_32x32.png" },
        { 64, "icon_32x32@2x.png" }, { 128, "icon_128x128.png" }, { 256, "icon_128x128@2x.png" },
        { 256, "icon_256x256.png" }, { 512, "icon_256x256@2x.png" }, { 512, "icon_512x512.png" },
        { 1024, "icon_512x512@2x.png" },
    };
    for (const Size& s : sizes) {
        const std::string px = std::to_string(s.px);
        std::string out;
        if (Process::capture({ "/usr/bin/sips", "-s", "format", "png", "-z", px, px, png.string(),
                               "--out", (work / s.name).string() }, out) != 0) {
            error = "ikon ölçeklenemedi (PNG mi?): " + png.filename().string();
            fs::remove_all(work, ec);
            return false;
        }
    }
    std::string out;
    const int code = Process::capture({ "/usr/bin/iconutil", "-c", "icns", work.string(), "-o",
                                        icns.string() }, out);
    fs::remove_all(work, ec);
    if (code != 0) {
        error = "ikon dosyası oluşturulamadı: " + out;
        return false;
    }
    return true;
}
#endif

#if defined(_WIN32)
// Projenin PNG ikonunu çalıştırıcıya gömer: 256×256 PNG tek bir RT_ICON olur,
// RT_GROUP_ICON 1 onu gösterir (cmake/app.rc.in içindeki "1 ICON" yerine). Paket
// .exe'nin sonuna eklenmeden ÖNCE yapılmalı: kaynak güncellemesi ek veriyi atar.
bool setExeIcon(const fs::path& exe, const fs::path& png, std::string& error) {
    int w = 0, h = 0, n = 0;
    stbi_set_flip_vertically_on_load_thread(false);
    unsigned char* pixels = stbi_load(png.string().c_str(), &w, &h, &n, 4);
    if (!pixels) { error = "ikon okunamadı (PNG mi?): " + png.filename().string(); return false; }
    // Kutu süzgeciyle 256×256'ya (oran korunmaz; ikonlar kare olmalı).
    const int S = 256;
    std::vector<unsigned char> scaled(static_cast<size_t>(S) * S * 4);
    for (int y = 0; y < S; ++y) {
        const int y0 = y * h / S, y1 = std::max(y0 + 1, (y + 1) * h / S);
        for (int x = 0; x < S; ++x) {
            const int x0 = x * w / S, x1 = std::max(x0 + 1, (x + 1) * w / S);
            unsigned sum[4] = { 0, 0, 0, 0 }, count = 0;
            for (int sy = y0; sy < y1 && sy < h; ++sy)
                for (int sx = x0; sx < x1 && sx < w; ++sx) {
                    const unsigned char* p = pixels + (static_cast<size_t>(sy) * w + sx) * 4;
                    for (int c = 0; c < 4; ++c) sum[c] += p[c];
                    ++count;
                }
            for (int c = 0; c < 4; ++c)
                scaled[(static_cast<size_t>(y) * S + x) * 4 + c] =
                    static_cast<unsigned char>(count ? sum[c] / count : 0);
        }
    }
    stbi_image_free(pixels);
    std::vector<unsigned char> encoded;
    stbi_write_png_to_func([](void* ctx, void* data, int size) {
        auto* out = static_cast<std::vector<unsigned char>*>(ctx);
        const auto* bytes = static_cast<const unsigned char*>(data);
        out->insert(out->end(), bytes, bytes + size);
    }, &encoded, S, S, 4, scaled.data(), S * 4);
    if (encoded.empty()) { error = "ikon kodlanamadı"; return false; }

    // Var olan ikon grubunun dili ve ikon numaraları (silmek için).
    std::vector<WORD> langs;
    std::vector<WORD> oldIcons;
    if (HMODULE module = LoadLibraryExW(exe.wstring().c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE)) {
        EnumResourceLanguagesW(module, MAKEINTRESOURCEW(14) /*RT_GROUP_ICON*/, MAKEINTRESOURCEW(1),
            [](HMODULE, LPCWSTR, LPCWSTR, WORD lang, LONG_PTR param) -> BOOL {
                reinterpret_cast<std::vector<WORD>*>(param)->push_back(lang);
                return TRUE;
            }, reinterpret_cast<LONG_PTR>(&langs));
        if (!langs.empty()) {
            if (HRSRC res = FindResourceExW(module, MAKEINTRESOURCEW(14), MAKEINTRESOURCEW(1), langs[0])) {
                if (HGLOBAL data = LoadResource(module, res)) {
                    const auto* bytes = static_cast<const unsigned char*>(LockResource(data));
                    const DWORD size = SizeofResource(module, res);
                    if (bytes && size >= 6) {
                        const WORD count = static_cast<WORD>(bytes[4] | (bytes[5] << 8));
                        for (WORD i = 0; i < count && 6u + 14u * (i + 1u) <= size; ++i) {
                            const unsigned char* e = bytes + 6 + 14 * i;
                            oldIcons.push_back(static_cast<WORD>(e[12] | (e[13] << 8)));
                        }
                    }
                }
            }
        }
        FreeLibrary(module);
    }
    if (langs.empty()) langs.push_back(MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL));

    HANDLE update = BeginUpdateResourceW(exe.wstring().c_str(), FALSE);
    if (!update) { error = "ikon yazılamadı (kaynak güncellenemedi)"; return false; }
    // GRPICONDIR (6 bayt) + tek GRPICONDIRENTRY (14 bayt).
    std::vector<unsigned char> group = { 0, 0, 1, 0, 1, 0,
                                         0, 0, 0, 0, 1, 0, 32, 0, 0, 0, 0, 0, 1, 0 };
    const auto size = static_cast<std::uint32_t>(encoded.size());
    group[14] = static_cast<unsigned char>(size & 0xFF);
    group[15] = static_cast<unsigned char>((size >> 8) & 0xFF);
    group[16] = static_cast<unsigned char>((size >> 16) & 0xFF);
    group[17] = static_cast<unsigned char>((size >> 24) & 0xFF);
    bool ok = true;
    for (WORD lang : langs) {
        for (WORD id : oldIcons)
            UpdateResourceW(update, MAKEINTRESOURCEW(3) /*RT_ICON*/, MAKEINTRESOURCEW(id), lang, nullptr, 0);
        ok &= UpdateResourceW(update, MAKEINTRESOURCEW(3), MAKEINTRESOURCEW(1), lang,
                              encoded.data(), static_cast<DWORD>(encoded.size())) != FALSE;
        ok &= UpdateResourceW(update, MAKEINTRESOURCEW(14), MAKEINTRESOURCEW(1), lang,
                              group.data(), static_cast<DWORD>(group.size())) != FALSE;
    }
    if (!EndUpdateResourceW(update, ok ? FALSE : TRUE) || !ok) {
        error = "ikon yazılamadı";
        return false;
    }
    return true;
}

// Oyunun adı ve sürümü .exe'nin sürüm bilgisine (Görev Yöneticisi, Gezgin >
// Özellikler > Ayrıntılar). Biçim: VS_VERSIONINFO ağacı, UTF-16, 32 bit hizalı.
bool setExeVersionInfo(const fs::path& exe, const std::string& title, const std::string& version,
                       const std::string& fileName, std::string& error) {
    auto wide = [](const std::string& utf8) {
        std::wstring out;
        const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
        out.resize(static_cast<size_t>(n));
        if (n > 0) MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
        return out;
    };
    using Blob = std::vector<unsigned char>;
    auto pad = [](Blob& b) { while (b.size() % 4) b.push_back(0); };
    auto putWord = [](Blob& b, size_t at, size_t v) {
        b[at] = static_cast<unsigned char>(v & 0xFF);
        b[at + 1] = static_cast<unsigned char>((v >> 8) & 0xFF);
    };
    // Düğüm: wLength, wValueLength, wType, szKey, hizalama, değer, hizalama, çocuklar.
    auto node = [&](const std::wstring& key, const Blob& value, size_t valueLength, bool text,
                    const std::vector<Blob>& children) {
        Blob b(6, 0);
        for (wchar_t c : key) { b.push_back(static_cast<unsigned char>(c & 0xFF)); b.push_back(static_cast<unsigned char>(c >> 8)); }
        b.push_back(0); b.push_back(0);
        pad(b);
        b.insert(b.end(), value.begin(), value.end());
        for (const Blob& child : children) { pad(b); b.insert(b.end(), child.begin(), child.end()); }
        putWord(b, 0, b.size());
        putWord(b, 2, valueLength);
        putWord(b, 4, text ? 1 : 0);
        return b;
    };
    auto textNode = [&](const std::wstring& key, const std::wstring& value) {
        Blob v;
        for (wchar_t c : value) { v.push_back(static_cast<unsigned char>(c & 0xFF)); v.push_back(static_cast<unsigned char>(c >> 8)); }
        v.push_back(0); v.push_back(0);
        return node(key, v, value.size() + 1, true, {});
    };

    // "1.2.3" → 1,2,3,0
    unsigned parts[4] = { 0, 0, 0, 0 };
    std::sscanf(version.c_str(), "%u.%u.%u.%u", &parts[0], &parts[1], &parts[2], &parts[3]);
    const std::uint32_t ms = (std::min(parts[0], 0xFFFFu) << 16) | std::min(parts[1], 0xFFFFu);
    const std::uint32_t ls = (std::min(parts[2], 0xFFFFu) << 16) | std::min(parts[3], 0xFFFFu);
    const std::uint32_t fixed[13] = {
        0xFEEF04BD, 0x00010000, ms, ls, ms, ls,
        0x3F /*FILEFLAGSMASK*/, 0, 0x00040004 /*VOS_NT_WINDOWS32*/, 0x1 /*VFT_APP*/, 0, 0, 0 };
    Blob fixedBlob(sizeof(fixed));
    std::memcpy(fixedBlob.data(), fixed, sizeof(fixed));

    const std::wstring wTitle = wide(title), wVersion = wide(version);
    const Blob table = node(L"040904B0", {}, 0, true, {
        textNode(L"FileDescription", wTitle),
        textNode(L"FileVersion", wVersion),
        textNode(L"InternalName", wide(fileName)),
        textNode(L"OriginalFilename", wide(fileName + ".exe")),
        textNode(L"ProductName", wTitle),
        textNode(L"ProductVersion", wVersion),
    });
    const Blob strings = node(L"StringFileInfo", {}, 0, true, { table });
    const Blob translation = node(L"Translation", { 0x09, 0x04, 0xB0, 0x04 }, 4, false, {});
    const Blob vars = node(L"VarFileInfo", {}, 0, true, { translation });
    const Blob root = node(L"VS_VERSION_INFO", fixedBlob, fixedBlob.size(), false, { strings, vars });

    HANDLE update = BeginUpdateResourceW(exe.wstring().c_str(), FALSE);
    if (!update) { error = "sürüm bilgisi yazılamadı (kaynak güncellenemedi)"; return false; }
    const bool ok = UpdateResourceW(update, MAKEINTRESOURCEW(16) /*RT_VERSION*/, MAKEINTRESOURCEW(1),
                                    MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US),
                                    const_cast<unsigned char*>(root.data()),
                                    static_cast<DWORD>(root.size())) != FALSE;
    if (!EndUpdateResourceW(update, ok ? FALSE : TRUE) || !ok) {
        error = "sürüm bilgisi yazılamadı";
        return false;
    }
    return true;
}
#endif

} // namespace

// stb_image_write'ın zlib sıkıştırıcısı (Renderer/ScreenCapture.cpp'de derlenir).
extern "C" unsigned char* stbi_zlib_compress(unsigned char* data, int data_len, int* out_len, int quality);

// ════════════════════════════════════════════════════════════════════════════
bool GameExporter::writeZip(const fs::path& zipPath, const fs::path& folder, std::string& error) {
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) { error = "Klasör yok: " + folder.u8string(); return false; }
    static std::uint32_t table[256];
    static const bool tableReady = [] {
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        return true;
    }();
    (void)tableReady;
    auto crc32 = [](const unsigned char* p, size_t n) {
        std::uint32_t c = 0xFFFFFFFFu;
        for (size_t i = 0; i < n; ++i) c = table[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
        return c ^ 0xFFFFFFFFu;
    };
    std::vector<fs::path> files;
    for (auto it = fs::recursive_directory_iterator(folder, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (it->is_regular_file()) files.push_back(it->path());
    if (ec) { error = "Klasör okunamadı: " + ec.message(); return false; }
    std::sort(files.begin(), files.end());
    if (files.size() >= 0xFFFF) { error = "Zip için çok fazla dosya"; return false; }

    // MS-DOS saati (yerel saat yerine sabit UTC'ye yakın: yalnız bilgi amaçlı).
    const std::time_t now = std::time(nullptr);
    std::tm t{};
#if defined(_WIN32)
    localtime_s(&t, &now);
#else
    localtime_r(&now, &t);
#endif
    const std::uint16_t dosTime = static_cast<std::uint16_t>((t.tm_hour << 11) | (t.tm_min << 5) | (t.tm_sec / 2));
    const std::uint16_t dosDate = static_cast<std::uint16_t>(((t.tm_year - 80) << 9) | ((t.tm_mon + 1) << 5) | t.tm_mday);

    std::vector<unsigned char> central;
    std::ofstream out(zipPath, std::ios::binary | std::ios::trunc);
    if (!out) { error = "Zip yazılamadı: " + zipPath.u8string(); return false; }
    std::uint64_t offset = 0;
    auto put16 = [](std::vector<unsigned char>& b, std::uint16_t v) {
        b.push_back(static_cast<unsigned char>(v & 0xFF)); b.push_back(static_cast<unsigned char>(v >> 8));
    };
    auto put32 = [](std::vector<unsigned char>& b, std::uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<unsigned char>((v >> (8 * i)) & 0xFF));
    };
    for (const fs::path& file : files) {
        const std::string name = (folder.filename() / file.lexically_relative(folder)).generic_u8string();
        std::string data;
        if (!FileUtil::readFile(file, data)) { error = "Okunamadı: " + file.u8string(); return false; }
        if (data.size() > 0x7FFFFFFFu) { error = "Zip için çok büyük dosya: " + name; return false; }
        auto* raw = reinterpret_cast<unsigned char*>(data.data());
        const std::uint32_t crc = crc32(raw, data.size());
        std::uint16_t method = 0;
        const unsigned char* payload = raw;
        std::uint32_t payloadSize = static_cast<std::uint32_t>(data.size());
        int compressedLength = 0;
        unsigned char* compressed = data.empty() ? nullptr
            : stbi_zlib_compress(raw, static_cast<int>(data.size()), &compressedLength, 8);
        // zlib akışı = 2 bayt başlık + ham deflate + 4 bayt adler32; zip ham deflate ister.
        if (compressed && compressedLength > 6 &&
            static_cast<std::uint32_t>(compressedLength - 6) < payloadSize) {
            method = 8;
            payload = compressed + 2;
            payloadSize = static_cast<std::uint32_t>(compressedLength - 6);
        }
        std::vector<unsigned char> header;
        put32(header, 0x04034b50u);
        put16(header, 20); put16(header, 0x0800);   // sürüm 2.0, adlar UTF-8
        put16(header, method); put16(header, dosTime); put16(header, dosDate);
        put32(header, crc); put32(header, payloadSize); put32(header, static_cast<std::uint32_t>(data.size()));
        put16(header, static_cast<std::uint16_t>(name.size())); put16(header, 0);
        header.insert(header.end(), name.begin(), name.end());
        out.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
        out.write(reinterpret_cast<const char*>(payload), payloadSize);
        std::free(compressed);

        put32(central, 0x02014b50u);
        put16(central, 20); put16(central, 20); put16(central, 0x0800);
        put16(central, method); put16(central, dosTime); put16(central, dosDate);
        put32(central, crc); put32(central, payloadSize); put32(central, static_cast<std::uint32_t>(data.size()));
        put16(central, static_cast<std::uint16_t>(name.size()));
        put16(central, 0); put16(central, 0); put16(central, 0); put16(central, 0);
        put32(central, 0);
        put32(central, static_cast<std::uint32_t>(offset));
        central.insert(central.end(), name.begin(), name.end());
        offset += header.size() + payloadSize;
        if (offset > 0xFFFFFFF0u) { error = "Zip 4 GB sınırını aşıyor"; return false; }
    }
    std::vector<unsigned char> end;
    put32(end, 0x06054b50u);
    put16(end, 0); put16(end, 0);
    put16(end, static_cast<std::uint16_t>(files.size())); put16(end, static_cast<std::uint16_t>(files.size()));
    put32(end, static_cast<std::uint32_t>(central.size())); put32(end, static_cast<std::uint32_t>(offset));
    put16(end, 0);
    out.write(reinterpret_cast<const char*>(central.data()), static_cast<std::streamsize>(central.size()));
    out.write(reinterpret_cast<const char*>(end.data()), static_cast<std::streamsize>(end.size()));
    if (!out) { error = "Zip yazılamadı: " + zipPath.u8string(); return false; }
    return true;
}

// ════════════════════════════════════════════════════════════════════════════
std::vector<std::pair<std::string, fs::path>>
GameExporter::collectAssets(const fs::path& projectRoot, const fs::path& excludeDir) {
    std::vector<std::pair<std::string, fs::path>> out;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(
             projectRoot, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        const fs::path& p = it->path();
        std::error_code typeEc;
        if (it->is_directory(typeEc)) {
            const std::string dname = p.filename().string();
            const fs::path pc = fs::weakly_canonical(p, typeEc);
            const bool insideOut = !excludeDir.empty() && FileUtil::isInside(pc, excludeDir);
            if (isSkippedDir(dname) || (!dname.empty() && dname[0] == '.') || insideOut)
                it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(typeEc)) continue;
        const std::string fname = p.filename().string();
        if (isSkippedFile(fname) || !isAssetExt(p.extension().string())) continue;
        const fs::path rel = p.lexically_relative(projectRoot);
        if (rel.empty()) continue;
        out.emplace_back(rel.generic_string(), p);
    }
    std::sort(out.begin(), out.end());
    return out;
}

ExportOptions GameExporter::optionsFromProject(const std::string& projectRoot, const ProjectInfo& info) {
    ExportOptions o;
    o.projectRoot = projectRoot;
    o.exeName = info.name;
    o.scene = ProjectSettings::resolveStartScene(projectRoot);
    o.title = info.game.title.empty() ? info.name : info.game.title;
    o.width = info.game.width;
    o.height = info.game.height;
    o.fullscreen = info.game.fullscreen;
    o.version = info.game.version.empty() ? "1.0.0" : info.game.version;
    o.bundleId = info.game.bundleId;
    o.icon = info.game.icon;
    o.language = info.game.language.empty() ? "auto" : info.game.language;
    o.renderer = info.game.renderer;
    o.scriptUnits = info.layers.scriptUnits;
    o.interpolation = info.layers.interpolation;
    o.audio = info.audio;
    o.screen = info.game.screenScaling();
    o.windowWidth = info.game.windowWidth;
    o.windowHeight = info.game.windowHeight;
    return o;
}

namespace {
// Build beside the destination, then publish. A late pack/sign/zip failure
// must not remove the user's last working export. Backups also allow rollback
// if publishing one of the two artifacts fails.
struct ExportStage {
    fs::path path;
    bool keep = false;
    ~ExportStage() { if (!keep && !path.empty()) { std::error_code ec; fs::remove_all(path, ec); } }
    bool create(const fs::path& out, std::string& error) {
        static std::atomic<unsigned> next{0};
        for (int i = 0; i < 64; ++i) {
            const auto candidate = out / (".myengine-export-" + std::to_string(Process::currentId()) +
                                           "-" + std::to_string(next.fetch_add(1)));
            std::error_code ec;
            if (fs::create_directory(candidate, ec)) { path = candidate; return true; }
            if (ec && ec != std::errc::file_exists) break;
        }
        error = "Geçici dışa aktarma klasörü oluşturulamadı.";
        return false;
    }
    bool publish(const fs::path& out, const std::vector<fs::path>& artifacts, std::string& error) {
        struct Entry { fs::path source, target, backup; bool saved = false, installed = false; };
        std::vector<Entry> entries;
        for (const auto& source : artifacts)
            entries.push_back({source, out / source.filename(), path / ("previous-" + std::to_string(entries.size()))});
        std::error_code ec;
        for (auto& entry : entries) {
            if (fs::exists(entry.target, ec)) {
                if (fs::is_directory(entry.target, ec) != fs::is_directory(entry.source, ec)) {
                    error = "Hedef türü farklı: " + entry.target.u8string();
                    break;
                }
                fs::rename(entry.target, entry.backup, ec);
                if (ec) { error = "Eski çıktı korunamadı: " + ec.message(); break; }
                entry.saved = true;
            }
            fs::rename(entry.source, entry.target, ec);
            if (ec) { error = "Yeni çıktı yerleştirilemedi: " + ec.message(); break; }
            entry.installed = true;
        }
        if (error.empty()) return true;
        for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
            if (it->installed) fs::rename(it->target, it->source, ec);
            if (it->saved) {
                fs::rename(it->backup, it->target, ec);
                if (ec) { keep = true; error += " — Yedek korundu: " + it->backup.u8string(); }
            }
        }
        return false;
    }
};
} // namespace

// ════════════════════════════════════════════════════════════════════════════
bool GameExporter::run(const ExportOptions& opt, std::string& summary, std::string& err,
                       ExportReport* report) {
    err.clear(); summary.clear();
    ExportReport rep;
    std::error_code ec;

    if (opt.scene.empty()) { err = "Başlangıç sahnesi boş."; return false; }
    const std::string appName = safeFileName(opt.exeName);
    if (appName.empty() || appName != opt.exeName) {
        err = "Uygulama adı boş ya da geçersiz karakter içeriyor ( / \\ : * ? \" < > | ).";
        return false;
    }
    if (opt.width < kMinGameSize || opt.height < kMinGameSize ||
        opt.width > kMaxGameSize || opt.height > kMaxGameSize) {
        err = "Çözünürlük " + std::to_string(kMinGameSize) + "x" + std::to_string(kMinGameSize) + " ile 16384x16384 arasında olmalı.";
        return false;
    }

    // ── 0) Yollar ───────────────────────────────────────────────────────
    fs::path requestedRoot = opt.projectRoot.empty()
                           ? fs::current_path(ec) : fs::u8path(opt.projectRoot);
    if (ec) { err = "Proje klasörü belirlenemedi."; return false; }
    requestedRoot = fs::absolute(requestedRoot, ec);
    const fs::path projectRoot = ec ? fs::path{} : fs::weakly_canonical(requestedRoot, ec);
    if (ec || projectRoot.empty() || !fs::is_directory(projectRoot, ec)) {
        err = "Proje klasörü bulunamadı.";
        return false;
    }
    const fs::path requestedOut = fs::u8path(opt.outDir);
    fs::path out = requestedOut.is_absolute() ? requestedOut : projectRoot / requestedOut;
    out = fs::absolute(out, ec);
    if (ec) { err = "Hedef yol geçersiz."; return false; }

    // Paketteki sahne yolu proje-göreli ve taşınabilir olmalı.
    const fs::path requestedScene = fs::u8path(opt.scene);
    fs::path scenePath = requestedScene.is_absolute() ? requestedScene : projectRoot / requestedScene;
    scenePath = fs::weakly_canonical(scenePath, ec);
    if (ec || !fs::is_regular_file(scenePath, ec) || !FileUtil::isInside(scenePath, projectRoot)) {
        err = "Başlangıç sahnesi proje içinde bulunamadı.";
        return false;
    }
    const std::string bootScene = scenePath.lexically_relative(projectRoot).generic_string();

    fs::path iconPng;
    if (!opt.icon.empty()) {
        const fs::path requested = fs::u8path(opt.icon);
        iconPng = fs::weakly_canonical(requested.is_absolute() ? requested : projectRoot / requested, ec);
        if (ec || !fs::is_regular_file(iconPng, ec)) {
            err = "İkon dosyası bulunamadı: " + opt.icon;
            return false;
        }
    }

    // ── 1) Script'ler (Release) ─────────────────────────────────────────
    fs::path scriptModule;
    if (ScriptBuilder::supported() && !ScriptBuilder::findSources(projectRoot).empty()) {
        progress(opt, "Script'ler derleniyor (Release)...");
        ScriptBuilder::Request request;
        request.projectRoot = projectRoot;
        request.config = ScriptBuilder::Config::Release;
        const ScriptBuilder::Result built = ScriptBuilder::build(request, opt.onLine);
        if (built.ok) {
            scriptModule = built.module;
        } else if (built.toolchainMissing) {
            // Derleyici yok: kaynaklardan yeni hazır modül (şablonla gelen) varsa o.
            const fs::path prebuilt = ScriptBuilder::defaultModulePath(projectRoot,
                                                                       ScriptBuilder::Config::Debug);
            bool fresh = ScriptBuilder::moduleCompatible(prebuilt);
            if (fresh) {
                const auto moduleTime = fs::last_write_time(prebuilt, ec);
                for (const fs::path& src : ScriptBuilder::findSources(projectRoot))
                    if (fs::last_write_time(src, ec) > moduleTime) fresh = false;
            }
            if (!fresh) { err = built.error; return false; }
            progress(opt, "Derleyici yok: hazır derlenmiş script modülü kullanılıyor.");
            scriptModule = prebuilt;
        } else {
            err = "Script'ler derlenemedi: " + built.error;
            return false;
        }
        rep.scripts = true;
    }

    fs::create_directories(out, ec);
    if (ec) { err = "Hedef klasör oluşturulamadı: " + out.string(); return false; }
    const fs::path outCanon = fs::weakly_canonical(out, ec);
    if (ec || FileUtil::isInside(projectRoot, outCanon)) {
        err = "Dışa aktarma hedefi proje klasörü ya da üst klasörü olamaz.";
        return false;
    }

    // ── 2) Varlıklar + açılış ayarı → paket girdileri ───────────────────
    std::vector<PakWriter::Entry> entries;
    const auto assets = collectAssets(projectRoot, outCanon);
    AtlasBuilder::Result atlas;
    if (opt.atlas) {
        progress(opt, "Sprite atlası hazırlanıyor...");
        std::string atlasError;
        if (!AtlasBuilder::build(projectRoot, assets, atlas, atlasError)) {
            err = "Sprite atlası kurulamadı: " + atlasError;
            return false;
        }
    }
    for (const auto& [name, source] : assets)
        if (!std::binary_search(atlas.packed.begin(), atlas.packed.end(), name))
            entries.push_back(PakWriter::Entry{ name, source, {} });
    rep.assets = static_cast<int>(entries.size());
    rep.atlasSprites = static_cast<int>(atlas.packed.size());
    rep.atlasPages = atlas.pages;
    if (rep.atlasSprites > 0)
        progress(opt, "Atlas: " + std::to_string(rep.atlasSprites) + " görsel, " +
                      std::to_string(rep.atlasPages) + " sayfa");
    for (PakWriter::Entry& e : atlas.entries) entries.push_back(std::move(e));
    {
        json boot;
        boot["scene"]      = bootScene;
        boot["title"]      = opt.title;
        boot["width"]      = opt.width;
        boot["height"]     = opt.height;
        boot["fullscreen"] = opt.fullscreen;
        boot["version"]    = opt.version;
        boot["language"]   = opt.language.empty() ? std::string("auto") : opt.language;
        boot["renderer"]   = opt.renderer.empty() ? std::string("auto") : opt.renderer;
        boot["scriptUnits"] = opt.scriptUnits == "meters" ? "meters" : "pixels";
        boot["interpolation"] = opt.interpolation;
        if (const json audio = json::parse(ProjectSettings::audioMixJson(opt.audio)); !audio.empty())
            boot["audio"] = audio;
        if (opt.screen.mode != StretchMode::Disabled) boot["stretch"] = ScreenFit::modeKey(opt.screen.mode);
        if (opt.screen.aspect != StretchAspect::Keep) boot["aspect"] = ScreenFit::aspectKey(opt.screen.aspect);
        if (opt.screen.integerScale) boot["integerScale"] = true;
        if (opt.screen.pixelSnap) boot["pixelSnap"] = true;
        if (opt.windowWidth > 0 && opt.windowHeight > 0) {
            boot["windowWidth"] = opt.windowWidth;
            boot["windowHeight"] = opt.windowHeight;
        }
        // Çalışan pencerenin simgesi (C4): ayrı bir girdi, atlas ya da adlandırma onu etkilemez.
        if (std::string icon; !iconPng.empty() && FileUtil::readFile(iconPng, icon)) {
            entries.push_back(PakWriter::Entry{ "game_icon.png", {}, std::move(icon) });
            boot["icon"] = "game_icon.png";
        }
        entries.push_back(PakWriter::Entry{ "game_boot.json", {}, boot.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) });
    }

    const fs::path publishOut = out;
    ExportStage stage;
    if (!stage.create(publishOut, err)) return false;
    out = stage.path;

#if defined(__APPLE__)
    // ── 3) macOS: oyun çalıştırıcısından .app ───────────────────────────
    const fs::path player = playerTemplate();
    if (player.empty()) {
        err = "Oyun çalıştırıcısı (MyEnginePlayer.app) bulunamadı; MyEngine kurulumu eksik.";
        return false;
    }
    const fs::path app = out / fs::u8path(appName + ".app");
    const fs::path previousApp = publishOut / app.filename();
    if (fs::exists(previousApp, ec)) {
        // Yalnız daha önce bizim ürettiğimiz bir uygulamanın üstüne yazılır.
        if (!fs::exists(previousApp / "Contents" / "Info.plist", ec)) {
            err = "Hedefte aynı adlı başka bir dosya var: " + previousApp.string();
            return false;
        }
    }
    progress(opt, "Uygulama hazırlanıyor...");
    fs::copy(player, app, fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
    if (ec) { err = "Oyun çalıştırıcısı kopyalanamadı: " + ec.message(); return false; }

    const fs::path contents = app / "Contents";
    fs::create_directories(contents / "Resources", ec);
    const std::string templateExe = readPlistValue(player / "Contents" / "Info.plist",
                                                   "CFBundleExecutable");
    const std::string minSystem = readPlistValue(player / "Contents" / "Info.plist",
                                                 "LSMinimumSystemVersion");
    const fs::path exeFrom = contents / "MacOS" / (templateExe.empty() ? "MyEnginePlayer" : templateExe);
    const fs::path exeTo = contents / "MacOS" / fs::u8path(appName);
    if (exeFrom != exeTo) {
        fs::rename(exeFrom, exeTo, ec);
        if (ec) { err = "Çalıştırıcı adlandırılamadı: " + ec.message(); return false; }
    }

    bool hasIcon = fs::exists(contents / "Resources" / "AppIcon.icns", ec);
    if (!iconPng.empty()) {
        progress(opt, "İkon hazırlanıyor...");
        std::string iconError;
        if (!makeIcns(iconPng, contents / "Resources" / "AppIcon.icns", iconError)) {
            err = iconError;
            return false;
        }
        hasIcon = true;
    }
    const std::string bundleId = opt.bundleId.empty()
        ? "com.myengine." + ProjectSettings::slug(appName) : opt.bundleId;
    if (!FileUtil::writeFileAtomically(contents / "Info.plist",
            makeInfoPlist(appName, opt.title.empty() ? appName : opt.title, bundleId,
                          opt.version.empty() ? "1.0.0" : opt.version, minSystem, hasIcon), &err))
        return false;

    progress(opt, "Varlıklar paketleniyor (" + std::to_string(rep.assets) + " dosya)...");
    if (!PakWriter::write(contents / "Resources" / "game.pak", entries, err, false, &rep.packBytes)) {
        err = "Paket yazılamadı: " + err;
        return false;
    }
    if (!scriptModule.empty()) {
        fs::create_directories(contents / "Frameworks", ec);
        fs::copy_file(scriptModule, contents / "Frameworks" / ScriptModule::defaultFileName(),
                      fs::copy_options::overwrite_existing, ec);
        if (ec) { err = "Script modülü kopyalanamadı: " + ec.message(); return false; }
    }

    // Ad-hoc imza: Apple Silicon imzasız kodu çalıştırmaz; içerik değişti.
    progress(opt, "İmzalanıyor...");
    {
        std::string signOut;
        const int code = Process::capture({ "/usr/bin/codesign", "--force", "--deep", "--sign", "-",
                                            "--timestamp=none", app.string() }, signOut);
        if (code != 0) {
            err = "Uygulama imzalanamadı: " + signOut;
            return false;
        }
    }
    rep.app = app;

    if (opt.zip) {
        progress(opt, "Paylaşım dosyası (.zip) hazırlanıyor...");
        const fs::path zip = out / fs::u8path(appName + "-macOS.zip");
        fs::remove(zip, ec);
        std::string zipOut;
        if (Process::capture({ "/usr/bin/ditto", "-c", "-k", "--sequesterRsrc", "--keepParent",
                               app.string(), zip.string() }, zipOut) != 0) {
            err = "Zip oluşturulamadı: " + zipOut;
            return false;
        }
        rep.zip = zip;
    }
#else
    // ── 3) Windows / Linux: <Ad>/ klasörü: çalıştırıcı (paket sonunda) + DLL'ler ──
    const fs::path selfP = fs::u8path(selfExePath());
    fs::path runtimeSource = playerTemplate();
    if (runtimeSource.empty()) runtimeSource = selfP;   // script'leri gömülü motor
    const fs::path gameDir = out / fs::u8path(appName);
    const fs::path previousGame = publishOut / gameDir.filename();
    if (fs::exists(previousGame, ec) && !fs::is_directory(previousGame, ec)) {
        err = "Hedefte aynı adlı bir dosya var: " + previousGame.string();
        return false;
    }
    if (fs::is_directory(previousGame, ec)) {
        fs::copy(previousGame, gameDir, fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
        if (ec) { err = "Eski çıktı kopyalanamadı: " + ec.message(); return false; }
    }
    fs::create_directories(gameDir, ec);
#if defined(_WIN32)
    const fs::path exeDst = gameDir / fs::u8path(appName + ".exe");
#else
    const fs::path exeDst = gameDir / fs::u8path(appName);
#endif
    progress(opt, "Uygulama hazırlanıyor...");
    fs::copy_file(runtimeSource, exeDst, fs::copy_options::overwrite_existing, ec);
    if (ec) { err = "Çalıştırıcı kopyalanamadı: " + ec.message(); return false; }
#if !defined(_WIN32)
    fs::permissions(exeDst, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                    fs::perm_options::add, ec);
#else
    if (!iconPng.empty()) {
        progress(opt, "İkon hazırlanıyor...");
        std::string iconError;
        if (!setExeIcon(exeDst, iconPng, iconError))
            progress(opt, "Uyarı: " + iconError + " (motorun ikonu kullanılacak)");
    }
    {
        std::string versionError;
        if (!setExeVersionInfo(exeDst, opt.title.empty() ? appName : opt.title,
                               opt.version.empty() ? "1.0.0" : opt.version, appName, versionError))
            progress(opt, "Uyarı: " + versionError);
    }
#endif
    // Çalıştırıcının yanındaki DLL'ler: motor (MyEngineCore.dll), SDL2, Box2D...
    int dlls = 0;
    for (const auto& e : fs::directory_iterator(runtimeSource.parent_path(), ec)) {
        if (!e.is_regular_file()) continue;
        std::string x = e.path().extension().string();
        std::transform(x.begin(), x.end(), x.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (x != ".dll") continue;
        if (e.path().filename() == ScriptModule::defaultFileName()) continue;
        std::error_code copyEc;
        fs::copy_file(e.path(), gameDir / e.path().filename(), fs::copy_options::overwrite_existing, copyEc);
        if (copyEc) { err = "DLL kopyalanamadı: " + e.path().filename().u8string() + " — " + copyEc.message(); return false; }
        ++dlls;
    }
    progress(opt, "Varlıklar paketleniyor (" + std::to_string(rep.assets) + " dosya)...");
    if (!PakWriter::write(exeDst, entries, err, /*append=*/true, &rep.packBytes)) {
        err = "Paket yazılamadı: " + err;
        return false;
    }
    if (!scriptModule.empty()) {
        fs::copy_file(scriptModule, gameDir / ScriptModule::defaultFileName(),
                      fs::copy_options::overwrite_existing, ec);
        if (ec) { err = "Script modülü kopyalanamadı: " + ec.message(); return false; }
    } else {
        fs::remove(gameDir / ScriptModule::defaultFileName(), ec);   // eski dışa aktarmadan kalan
    }
    rep.app = exeDst;
    (void)dlls;

#if defined(_WIN32)
    if (opt.zip) {
        // Windows 10'dan beri tar.exe zip yazabilir (-a: uzantıdan biçim).
        progress(opt, "Paylaşım dosyası (.zip) hazırlanıyor...");
        const fs::path zip = out / fs::u8path(appName + "-Windows.zip");
        fs::remove(zip, ec);
        std::string zipError;
        if (!writeZip(zip, gameDir, zipError)) {
            err = "Zip oluşturulamadı: " + zipError;
            return false;
        }
        rep.zip = zip;
    }
#endif
#endif

    std::vector<fs::path> artifacts;
#if defined(__APPLE__)
    artifacts.push_back(rep.app);
#else
    artifacts.push_back(rep.app.parent_path());
#endif
    if (!rep.zip.empty()) artifacts.push_back(rep.zip);
    const fs::path relativeApp = rep.app.lexically_relative(stage.path);
    const fs::path relativeZip = rep.zip.empty() ? fs::path{} : rep.zip.lexically_relative(stage.path);
    if (!stage.publish(publishOut, artifacts, err)) return false;
    rep.app = publishOut / relativeApp;
    if (!relativeZip.empty()) rep.zip = publishOut / relativeZip;

    char buf[512];
    const std::string atlasNote = rep.atlasSprites > 0
        ? ", atlas: " + std::to_string(rep.atlasSprites) + " görsel" : std::string();
    std::snprintf(buf, sizeof(buf), "%s — %d varlık (%.1f MB)%s%s",
                  rep.app.filename().string().c_str(), rep.assets,
                  static_cast<double>(rep.packBytes) / (1024.0 * 1024.0),
                  rep.scripts ? ", script'ler derlendi" : "", atlasNote.c_str());
    summary = buf;
    if (report) *report = rep;
    LOG_INFO("Dışa aktarma tamam: " << rep.app.string());
    return true;
}
