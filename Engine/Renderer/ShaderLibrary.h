#pragma once
#include "Renderer/Renderer2D.h"
#include "Renderer/ShaderCompiler.h"
#include <cstdint>
#include <string>

struct ShaderMaterial;

// ══════════════════════════════════════════════════════════════════════════════
//  ShaderLibrary — .shader dosyaları (önbellek, cihaz shader'ları, sıcak yükleme)
//
//  Aynı dosya bir kez derlenir; bütün materyaller aynı cihaz shader'ını
//  paylaşır. Dosya değişince pollChanges yeniden derler: başarılıysa sürüm
//  artar ve materyaller yeni shader'la çizilir; hatalıysa eski sürüm çizilmeye
//  devam eder, hata error alanında (editör gösterir).
// ══════════════════════════════════════════════════════════════════════════════
namespace ShaderLibrary {

struct Shader {
    std::string   path;
    ShaderInfo    info;                      // son BAŞARILI derlemenin bilgisi
    ShaderHandle  handle = kDefaultShader;   // cihaz shader'ı (0 = yok)
    std::string   error;                     // son derlemenin hatası (boş = sorunsuz)
    std::uint64_t version = 0;               // her başarılı (yeniden) derlemede artar
    bool          compiled = false;          // en az bir kez derlendi mi (info geçerli)
};

// Çizime hazır materyal: Renderer2D durumu ve render_mode karışımı.
struct Resolved {
    Renderer2D::ShaderState state;
    bool      hasBlend = false;
    BlendMode blend = BlendMode::Mix;
    // hint_screen_texture parametresinin state.textures içindeki sırası (-1 =
    // ekran okunmuyor). Çizen, oraya ekranın kopyasını koyar (PostProcess).
    int       screenTexture = -1;
};

// Dosyayı yükler/derler (önbellekli). Boş yol → nullptr. Dosya yoksa ya da
// derlenemiyorsa da kayıt döner (error dolu, handle 0); dosya düzelince
// pollChanges yeniden dener.
const Shader* load(const std::string& path);

// Motorun kendi shader'ı (dosyasız): path ile kaydedilir, load(path) bu kaynağı
// derler. Örn. "builtin:gpu_particles.shader" (Systems/GPUParticles).
void registerSource(const std::string& path, const std::string& source);

// Materyali çizim durumuna çevirir; sonuç bileşenin önbelleğindedir. Shader
// yoksa, hiç derlenmediyse ya da cihaz yoksa nullptr (varsayılan çizim).
const Resolved* resolve(const ShaderMaterial& material);

// Materyalin sampler2D dokularını dosyadan yükleyen işlev (varlık katmanı,
// AssetManager::init verir). Verilmemişse dokular varsayılan renkle çizilir.
using TextureLoader = TextureHandle (*)(const std::string& path);
void setTextureLoader(TextureLoader loader);
// Değişen .shader dosyalarını yeniden derler (editör düzenli çağırır).
// Dönen değer: yeniden derlenen dosya sayısı.
int pollChanges();

// Kullanıcı shader'larının TIME saati (saniye, 3600'de başa sarar).
float clockSeconds();

// Cihaz shader'larını ve yedek dokuları bırakır (Renderer2D::shutdown çağırır).
void shutdown();

}  // namespace ShaderLibrary
