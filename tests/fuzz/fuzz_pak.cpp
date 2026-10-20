// Fuzz: oyun paketi (game.pak; C5.2). Bağlanabilen paketin her girdisi okunur.
#include "FuzzTarget.h"
#include "Core/VirtualFS.h"
#include <filesystem>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;

namespace {
fs::path scratchFile() {
    static const fs::path path = fs::temp_directory_path() /
        ("myengine_fuzz_" + std::to_string(reinterpret_cast<std::uintptr_t>(&scratchFile)) + ".pak");
    return path;
}
std::string readAll(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
} // namespace

void fuzzSeeds(std::vector<std::string>& out) {
    std::string error;
    const std::vector<PakWriter::Entry> entries = {
        { "Scenes/Main.json", {}, "{\"entities\":[]}" },
        { "img/a.png", {}, std::string("\x89PNG\r\n\x1a\n", 8) },
        { "bos.txt", {}, "" },
    };
    if (PakWriter::write(scratchFile(), entries, error)) out.push_back(readAll(scratchFile()));
    // Sonuna eklenmiş paket (Windows .exe düzeni): önünde başka baytlar.
    if (!out.empty()) out.push_back(std::string(37, 'X') + out.back());
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    {
        std::ofstream file(scratchFile(), std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    }
    std::string error;
    if (!VirtualFS::mount(scratchFile(), error)) return 0;
    std::string contents;
    for (const std::string& path : VirtualFS::list(""))   // list diskteki dosyaları da katar
        if (VirtualFS::inPack(path)) VirtualFS::readFile(path, contents);
    VirtualFS::readFile("game_boot.json", contents);
    VirtualFS::unmount();
    return 0;
}
