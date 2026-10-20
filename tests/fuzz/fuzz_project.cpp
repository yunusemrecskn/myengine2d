// Fuzz: proje dosyası (project.json; C5.2) ve oyunun açılış ayarlarındaki ses bölümü.
#include "FuzzTarget.h"
#include "Scene/ProjectSettings.h"
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

void fuzzSeeds(std::vector<std::string>& out) {
    out.push_back(R"({"name":"Oyun","formatVersion":1,"startScene":"Main.json",
        "game":{"title":"T","width":1280,"height":720,"stretch":"canvas","aspect":"expand"},
        "audio":{"buses":{"Music":{"volume":0.5,"mute":true}}},"layers":{"names":["a","b"]}})");
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static const fs::path dir = fs::temp_directory_path() /
        ("myengine_fuzz_project_" + std::to_string(reinterpret_cast<std::uintptr_t>(&dir)));
    static const bool made = [] { std::error_code ec; fs::create_directories(dir, ec); return true; }();
    (void)made;
    const std::string text(reinterpret_cast<const char*>(data), size);
    std::ofstream(dir / "project.json", std::ios::binary | std::ios::trunc) << text;
    ProjectInfo info;
    ProjectSettings::load(dir.u8string(), info);
    ProjectSettings::resolveStartScene(dir.u8string());
    AudioMix mix;
    ProjectSettings::parseAudioMix(text, mix);
    return 0;
}
