#pragma once
#include <filesystem>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  ShaderGallery — hazır shader efektleri (C2.11)
//
//  Editörün içinde gelen, her projede kullanılabilen canvas_item efektleri:
//  renk (gri ton, vuruş parlaması, hologram, kontur), hareket (dalga, sallanma),
//  geçiş (çözülme), yüzey (su, lav, kara su) ve ekran (buzlu cam, ısı
//  titremesi, şok dalgası). Seçilen efekt projenin shaders/ klasörüne yazılır
//  (sonra özgürce düzenlenir); gürültü isteyenler için döşenebilir bir
//  shaders/gurultu.png da üretilir.
// ══════════════════════════════════════════════════════════════════════════════
namespace ShaderGallery {

struct Effect {
    const char* id;            // dosya adı ("dalga" → shaders/dalga.shader)
    const char* title;         // "Dalgalanma"
    const char* category;      // "Renk", "Hareket", "Geçiş", "Yüzey", "Ekran"
    const char* description;   // tek satır: ne için
    const char* source;        // shader metni
    bool        noise = false; // "gurultu" doku parametresi ister
};

const std::vector<Effect>& effects();
const Effect* find(const std::string& id);

struct Installed {
    std::string shaderPath;    // köke göreli ("shaders/dalga.shader")
    std::string noisePath;     // gürültü istiyorsa ("shaders/gurultu.png"), değilse boş
};
// Efekti projeye yazar. Aynı adlı dosya aynı içerikteyse o kullanılır; farklıysa
// dalga_2.shader gibi yeni bir ad alır (kullanıcının düzenlediği dosyaya dokunulmaz).
bool install(const std::filesystem::path& projectRoot, const Effect& effect, Installed& out,
             std::string* error = nullptr);
// Döşenebilir (kenarları birleşen) gri değer gürültüsü, RGBA.
std::vector<unsigned char> noiseTexture(int size);

} // namespace ShaderGallery
