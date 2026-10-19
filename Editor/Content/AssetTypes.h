#pragma once
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  AssetTypes — editörün tanıdığı dosya türleri (tek liste)
//
//  Proje paneli, Inspector'ın dosya seçicisi, sahneye sürükle-bırak ve dışa
//  aktarıcı aynı listeyi kullanır: editörde çalışan bir dosya dışa aktarılan
//  oyunda da bulunur (eskiden .tga seçilebiliyor ama pakete girmiyordu).
//  Uzantılar küçük harfle ve noktasıyla verilir (".png").
// ══════════════════════════════════════════════════════════════════════════════
namespace AssetTypes {

inline std::string lowerExtension(const std::filesystem::path& path) {
    std::string ext = path.extension().u8string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

// stb_image: GIF'in ilk karesi okunur.
inline bool isImage(const std::string& ext) {
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" ||
           ext == ".tga" || ext == ".gif";
}

// miniaudio (+ stb_vorbis).
inline bool isAudio(const std::string& ext) {
    return ext == ".wav" || ext == ".mp3" || ext == ".ogg" || ext == ".flac";
}

inline bool isFont(const std::string& ext) { return ext == ".ttf" || ext == ".otf"; }

inline bool isShader(const std::string& ext) {
    return ext == ".shader" || ext == ".glsl" || ext == ".metal" || ext == ".vert" ||
           ext == ".frag";
}

inline bool isScriptSource(const std::string& ext) {
    return ext == ".cpp" || ext == ".cc" || ext == ".cxx" || ext == ".c";
}

inline bool isScriptHeader(const std::string& ext) {
    return ext == ".h" || ext == ".hpp" || ext == ".hh";
}

// Kod editöründe açılabilen metin dosyaları.
inline bool isText(const std::string& ext) {
    return isScriptSource(ext) || isScriptHeader(ext) || isShader(ext) ||
           ext == ".json" || ext == ".tmj" || ext == ".tsj" || ext == ".tmx" || ext == ".tsx" ||
           ext == ".csv" || ext == ".txt" || ext == ".md" || ext == ".ini" || ext == ".cfg" ||
           ext == ".xml" || ext == ".yaml" || ext == ".yml" || ext == ".toml" || ext == ".log";
}

// Dışa aktarılan oyunun paketine giren varlıklar (scriptler modüle derlenir,
// paket içine girmez).
inline bool isGameAsset(const std::string& ext) {
    return isImage(ext) || isAudio(ext) || isFont(ext) || isShader(ext) ||
           ext == ".json" || ext == ".tmj" || ext == ".tsj" || ext == ".metallib" ||
           ext == ".spv" || ext == ".txt" || ext == ".csv" ||
           ext == ".meta";   // içe aktarma ayarı (Assets/AssetMeta): oyunla gider
}

} // namespace AssetTypes
