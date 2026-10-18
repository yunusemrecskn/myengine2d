#include <cstdlib>
#include "Audio/AudioEngine.h"

// miniaudio tek header — STB gibi bir TU'da implementation tanımlanır.
// OGG Vorbis çözücüsü stb_vorbis'tir (ThirdParty/stb, kamu malı): miniaudio
// belgelediği sırayla önce başlığı, sonra gövdesi eklenir.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4244 4245 4456 4457 4701 4100 4189 4127)   // üçüncü taraf kodu
#endif
#define STB_VORBIS_HEADER_ONLY
#include "stb/stb_vorbis.c"
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio/miniaudio.h"
#undef STB_VORBIS_HEADER_ONLY
#include "stb/stb_vorbis.c"
// stb_vorbis'in tek harfli kanal makroları geri alınır (glm şablonlarıyla çakışır).
#undef L
#undef C
#undef R
#undef PLAYBACK_MONO
#undef PLAYBACK_LEFT
#undef PLAYBACK_RIGHT
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include "Core/VirtualFS.h"
#include "Scene/Components/Components.h"
#include <string>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <unordered_set>
#include <vector>

// ── Paket dosya sistemi ──────────────────────────────────────────────────────
// Dışa aktarılan oyunda sesler game.pak içindedir. miniaudio dosyaları kendi
// VFS arayüzünden açar: paketteki dosya belleğe okunup oradan verilir (müzik
// akışı da), pakette olmayan her şey varsayılan disk VFS'ine gider.
namespace {

struct PackVfs {
    ma_vfs_callbacks cb;       // ilk alan olmalı (miniaudio ma_vfs* olarak kullanır)
    ma_default_vfs   disk;
};

struct VfsFile {
    bool        memory = false;
    std::string data;
    size_t      pos = 0;
    ma_vfs_file inner = nullptr;
};

PackVfs* self(ma_vfs* vfs) { return static_cast<PackVfs*>(vfs); }

ma_result vfsOpen(ma_vfs* vfs, const char* path, ma_uint32 mode, ma_vfs_file* out) {
    auto* f = new VfsFile();
    if (!(mode & MA_OPEN_MODE_WRITE) && path && VirtualFS::inPack(path)) {
        if (!VirtualFS::readFile(path, f->data)) { delete f; return MA_DOES_NOT_EXIST; }
        f->memory = true;
    } else {
        const ma_result r = ma_vfs_open(&self(vfs)->disk, path, mode, &f->inner);
        if (r != MA_SUCCESS) { delete f; return r; }
    }
    *out = f;
    return MA_SUCCESS;
}

ma_result vfsOpenW(ma_vfs* vfs, const wchar_t* path, ma_uint32 mode, ma_vfs_file* out) {
    auto* f = new VfsFile();
    const ma_result r = ma_vfs_open_w(&self(vfs)->disk, path, mode, &f->inner);
    if (r != MA_SUCCESS) { delete f; return r; }
    *out = f;
    return MA_SUCCESS;
}

ma_result vfsClose(ma_vfs* vfs, ma_vfs_file file) {
    auto* f = static_cast<VfsFile*>(file);
    ma_result r = MA_SUCCESS;
    if (!f->memory && f->inner) r = ma_vfs_close(&self(vfs)->disk, f->inner);
    delete f;
    return r;
}

ma_result vfsRead(ma_vfs* vfs, ma_vfs_file file, void* dst, size_t size, size_t* read) {
    auto* f = static_cast<VfsFile*>(file);
    if (!f->memory) return ma_vfs_read(&self(vfs)->disk, f->inner, dst, size, read);
    const size_t n = (std::min)(size, f->data.size() - (std::min)(f->pos, f->data.size()));   // windows.h min makrosu
    if (n) std::memcpy(dst, f->data.data() + f->pos, n);
    f->pos += n;
    if (read) *read = n;
    return (n == 0 && size > 0) ? MA_AT_END : MA_SUCCESS;
}

ma_result vfsWrite(ma_vfs* vfs, ma_vfs_file file, const void* src, size_t size, size_t* written) {
    auto* f = static_cast<VfsFile*>(file);
    if (f->memory) return MA_ACCESS_DENIED;
    return ma_vfs_write(&self(vfs)->disk, f->inner, src, size, written);
}

ma_result vfsSeek(ma_vfs* vfs, ma_vfs_file file, ma_int64 offset, ma_seek_origin origin) {
    auto* f = static_cast<VfsFile*>(file);
    if (!f->memory) return ma_vfs_seek(&self(vfs)->disk, f->inner, offset, origin);
    ma_int64 base = 0;
    if (origin == ma_seek_origin_current) base = static_cast<ma_int64>(f->pos);
    else if (origin == ma_seek_origin_end) base = static_cast<ma_int64>(f->data.size());
    const ma_int64 target = base + offset;
    if (target < 0 || target > static_cast<ma_int64>(f->data.size())) return MA_BAD_SEEK;
    f->pos = static_cast<size_t>(target);
    return MA_SUCCESS;
}

ma_result vfsTell(ma_vfs* vfs, ma_vfs_file file, ma_int64* cursor) {
    auto* f = static_cast<VfsFile*>(file);
    if (!f->memory) return ma_vfs_tell(&self(vfs)->disk, f->inner, cursor);
    *cursor = static_cast<ma_int64>(f->pos);
    return MA_SUCCESS;
}

ma_result vfsInfo(ma_vfs* vfs, ma_vfs_file file, ma_file_info* info) {
    auto* f = static_cast<VfsFile*>(file);
    if (!f->memory) return ma_vfs_info(&self(vfs)->disk, f->inner, info);
    info->sizeInBytes = f->data.size();
    return MA_SUCCESS;
}

PackVfs s_vfs;

} // namespace

// ── Statik state ───────────────────────────────────────────────────────────
static ma_engine s_engine;
static bool      s_initialized = false;
static ma_sound  s_music;
static bool      s_musicLoaded = false;
static bool      s_musicPausedBySystem = false;
static bool      s_paused = false;           // AudioEngine::setPaused
static bool      s_muted = false;            // MYENGINE_MUTE (otomasyon)
static float     s_masterVolume = 1.f;       // istenen ana ses (sessizdeyken de)

// Tek seferlik sesler. Hepsi burada izlenir (miniaudio'nun kendi izlenmeyen
// tek seferlik yolu kullanılmaz): editör Durdur'da susturabilsin, duraklatma
// donurabilsin. Biten sesler sonraki çağrılarda toplanır.
struct OneShot {
    ma_sound sound{};
    bool     pausedBySystem = false;          // setPaused(true) durdurdu
};
static std::vector<std::unique_ptr<OneShot>> s_oneShots;
constexpr std::size_t kMaxOneShots = 64;

static void reapOneShots() {
    for (auto it = s_oneShots.begin(); it != s_oneShots.end();) {
        OneShot& shot = **it;
        if (!shot.pausedBySystem && !ma_sound_is_playing(&shot.sound)) {
            ma_sound_uninit(&shot.sound);
            it = s_oneShots.erase(it);
        } else {
            ++it;
        }
    }
}

// Ses kaynağı bileşeninin sesi. Bileşen (ya da nesnesi) silinince son
// sahibi bırakır ve ses durur. Motor kapanırken hâlâ yaşayanlar kapatılır.
struct AudioSourceRuntime {
    ma_sound    sound{};
    bool        initialized = false;
    std::string path;
    bool        pausedBySystem = false;   // setPaused(true) durdurdu, sürdürülecek
    bool        paused = false;           // AudioSource::pause durdurdu
    ~AudioSourceRuntime();
};
static std::unordered_set<AudioSourceRuntime*> s_sources;

AudioSourceRuntime::~AudioSourceRuntime() {
    if (initialized && s_sources.erase(this)) ma_sound_uninit(&sound);
}

// ──────────────────────────────────────────────────────────────────────────────
bool AudioEngine::init() {
    if (s_initialized) return true;

    ma_default_vfs_init(&s_vfs.disk, nullptr);
    s_vfs.cb = { vfsOpen, vfsOpenW, vfsClose, vfsRead, vfsWrite, vfsSeek, vfsTell, vfsInfo };
    ma_engine_config cfg = ma_engine_config_init();
    cfg.pResourceManagerVFS = &s_vfs;
    ma_result r = ma_engine_init(&cfg, &s_engine);
    if (r != MA_SUCCESS) {
        LOG_ERROR("AudioEngine init failed: miniaudio error " << r);
        return false;
    }
    s_initialized = true;
    // Otomasyon (ekran görüntüsü, CI): ses aygıtı açık kalır ama hiçbir şey
    // duyulmaz; oyunun kendi ses ayarı bunu ezmez.
    if (const char* mute = std::getenv("MYENGINE_MUTE"); mute && mute[0] && mute[0] != '0') {
        s_muted = true;
        ma_engine_set_volume(&s_engine, 0.f);
    }
    LOG_INFO("AudioEngine initialized (miniaudio).");
    return true;
}

void AudioEngine::shutdown() {
    if (!s_initialized) return;
    for (auto& shot : s_oneShots) ma_sound_uninit(&shot->sound);
    s_oneShots.clear();
    for (AudioSourceRuntime* source : s_sources) {   // sahnesi henüz silinmemiş kaynaklar
        ma_sound_uninit(&source->sound);
        source->initialized = false;
    }
    s_sources.clear();
    if (s_musicLoaded) {
        ma_sound_uninit(&s_music);
        s_musicLoaded = false;
    }
    s_musicPausedBySystem = false;
    s_paused = false;
    ma_engine_uninit(&s_engine);
    s_initialized = false;
    LOG_INFO("AudioEngine shut down.");
}

// ──────────────────────────────────────────────────────────────────────────────
void AudioEngine::playSound(const std::string& path, float volume) {
    if (!s_initialized || path.empty()) return;
    volume = std::max(0.f, volume);
    if (volume <= 0.f) return;

    // Arka planda yüklenir (çözülmüş veri yol başına önbelleklenir), bitince toplanır.
    reapOneShots();
    if (s_oneShots.size() >= kMaxOneShots) {   // en eskisi susar
        ma_sound_uninit(&s_oneShots.front()->sound);
        s_oneShots.erase(s_oneShots.begin());
    }
    auto shot = std::make_unique<OneShot>();
    const ma_uint32 flags = MA_SOUND_FLAG_DECODE | MA_SOUND_FLAG_ASYNC |
                            MA_SOUND_FLAG_NO_PITCH | MA_SOUND_FLAG_NO_SPATIALIZATION;
    const ma_result r = ma_sound_init_from_file(&s_engine, path.c_str(), flags, nullptr, nullptr,
                                                &shot->sound);
    if (r != MA_SUCCESS) {
        LOG_WARN("playSound failed: " << path << " (error " << r << ")");
        return;
    }
    ma_sound_set_volume(&shot->sound, volume);
    ma_sound_start(&shot->sound);
    s_oneShots.push_back(std::move(shot));
}

void AudioEngine::stopAllSounds() {
    if (!s_initialized) return;
    for (auto& shot : s_oneShots) ma_sound_uninit(&shot->sound);
    s_oneShots.clear();
    stopMusic();
    for (AudioSourceRuntime* source : s_sources) {
        ma_sound_stop(&source->sound);
        source->pausedBySystem = false;
        source->paused = false;
    }
}

void AudioEngine::setPaused(bool paused) {
    if (!s_initialized || paused == s_paused) return;
    s_paused = paused;
    // Yalnız o an ÇALANLAR durdurulur ve işaretlenir; sürdürmede yalnız
    // onlar kaldıkları yerden devam eder (zaten susmuş olan başlamaz).
    if (paused) {
        if (s_musicLoaded && ma_sound_is_playing(&s_music)) {
            ma_sound_stop(&s_music);
            s_musicPausedBySystem = true;
        }
        for (auto& shot : s_oneShots)
            if (ma_sound_is_playing(&shot->sound)) {
                ma_sound_stop(&shot->sound);
                shot->pausedBySystem = true;
            }
        for (AudioSourceRuntime* source : s_sources)
            if (ma_sound_is_playing(&source->sound)) {
                ma_sound_stop(&source->sound);
                source->pausedBySystem = true;
            }
        return;
    }
    if (s_musicPausedBySystem && s_musicLoaded) ma_sound_start(&s_music);
    s_musicPausedBySystem = false;
    for (auto& shot : s_oneShots)
        if (shot->pausedBySystem) {
            shot->pausedBySystem = false;
            ma_sound_start(&shot->sound);
        }
    for (AudioSourceRuntime* source : s_sources)
        if (source->pausedBySystem) {
            source->pausedBySystem = false;
            ma_sound_start(&source->sound);
        }
}

bool AudioEngine::isPaused() { return s_paused; }

float AudioEngine::duration(const std::string& path) {
    std::string bytes;
    if (path.empty() || !VirtualFS::readFile(path, bytes) || bytes.empty()) return -1.f;
    ma_decoder decoder;
    const ma_decoder_config config = ma_decoder_config_init_default();
    if (ma_decoder_init_memory(bytes.data(), bytes.size(), &config, &decoder) != MA_SUCCESS) return -1.f;
    ma_uint64 frames = 0;
    const bool known = ma_decoder_get_length_in_pcm_frames(&decoder, &frames) == MA_SUCCESS;
    const float rate = static_cast<float>(decoder.outputSampleRate);
    ma_decoder_uninit(&decoder);
    return known && rate > 0.f ? static_cast<float>(frames) / rate : -1.f;
}

int AudioEngine::activeOneShots() {
    if (s_initialized) reapOneShots();
    return static_cast<int>(s_oneShots.size());
}

// ── Ses kaynakları ───────────────────────────────────────────────────────────
namespace AudioSource {

bool play(AudioSourceComponent& a) {
    if (!s_initialized || a.filePath.empty()) return false;
    auto& rt = a.runtime.ptr;
    if (!rt || !rt->initialized || rt->path != a.filePath) {
        rt.reset();
        auto fresh = std::make_shared<AudioSourceRuntime>();
        // Akış: uzun ortam sesleri belleğe tümüyle açılmaz.
        const ma_result r = ma_sound_init_from_file(&s_engine, a.filePath.c_str(),
                                                    MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_NO_SPATIALIZATION,
                                                    nullptr, nullptr, &fresh->sound);
        if (r != MA_SUCCESS) {
            LOG_WARN("Ses kaynağı açılamadı: " << a.filePath << " (error " << r << ")");
            return false;
        }
        fresh->initialized = true;
        fresh->path = a.filePath;
        s_sources.insert(fresh.get());
        rt = std::move(fresh);
    }
    ma_sound_set_looping(&rt->sound, a.loop ? MA_TRUE : MA_FALSE);
    ma_sound_set_volume(&rt->sound, std::max(0.f, a.volume));
    ma_sound_seek_to_pcm_frame(&rt->sound, 0);
    rt->paused = false;
    rt->pausedBySystem = false;
    ma_sound_start(&rt->sound);
    return true;
}

void stop(AudioSourceComponent& a) {
    if (!a.runtime.ptr || !a.runtime.ptr->initialized) return;
    ma_sound_stop(&a.runtime.ptr->sound);
    a.runtime.ptr->paused = false;
    a.runtime.ptr->pausedBySystem = false;
}

void pause(AudioSourceComponent& a) {
    AudioSourceRuntime* rt = a.runtime.ptr.get();
    if (!rt || !rt->initialized || rt->paused) return;
    if (!rt->pausedBySystem && !ma_sound_is_playing(&rt->sound)) return;   // çalmıyor
    ma_sound_stop(&rt->sound);
    rt->pausedBySystem = false;
    rt->paused = true;
}

void resume(AudioSourceComponent& a) {
    AudioSourceRuntime* rt = a.runtime.ptr.get();
    if (!rt || !rt->initialized || !rt->paused) return;
    rt->paused = false;
    ma_sound_start(&rt->sound);
}

bool isPaused(const AudioSourceComponent& a) {
    return a.runtime.ptr && a.runtime.ptr->initialized && a.runtime.ptr->paused;
}

// Motorun duraklatması mantıksal olarak çalmayı sürdürür: duraklatılmış
// oyunda tek kare ilerletilince "çalmıyorsa başlat" diyen script sesi baştan
// başlatmasın.
bool isPlaying(const AudioSourceComponent& a) {
    const AudioSourceRuntime* rt = a.runtime.ptr.get();
    return rt && rt->initialized && (rt->pausedBySystem || ma_sound_is_playing(&rt->sound));
}

void update(AudioSourceComponent& a) {
    if (!a.started) {
        a.started = true;
        if (a.playOnStart) play(a);
    }
    if (a.runtime.ptr && a.runtime.ptr->initialized) {
        ma_sound_set_volume(&a.runtime.ptr->sound, std::max(0.f, a.volume));
        ma_sound_set_looping(&a.runtime.ptr->sound, a.loop ? MA_TRUE : MA_FALSE);
    }
}

} // namespace AudioSource

// ──────────────────────────────────────────────────────────────────────────────
void AudioEngine::playMusic(const std::string& path, bool loop, float volume) {
    if (!s_initialized) return;

    // Eski müziği kapat
    if (s_musicLoaded) {
        ma_sound_uninit(&s_music);
        s_musicLoaded = false;
    }
    s_musicPausedBySystem = false;

    ma_result r = ma_sound_init_from_file(
        &s_engine, path.c_str(),
        MA_SOUND_FLAG_STREAM,    // Streaming — büyük müzik için bellek şişmesin
        nullptr, nullptr, &s_music
    );
    if (r != MA_SUCCESS) {
        LOG_WARN("playMusic failed: " << path << " (error " << r << ")");
        return;
    }

    ma_sound_set_looping(&s_music, loop ? MA_TRUE : MA_FALSE);
    ma_sound_set_volume (&s_music, volume);
    ma_sound_start(&s_music);
    s_musicLoaded = true;

    LOG_INFO("Playing music: " << path << (loop ? " (loop)" : ""));
}

void AudioEngine::stopMusic() {
    s_musicPausedBySystem = false;
    if (!s_musicLoaded) return;
    ma_sound_stop(&s_music);
    ma_sound_uninit(&s_music);
    s_musicLoaded = false;
}

void AudioEngine::setMusicVolume(float v) {
    if (s_musicLoaded) ma_sound_set_volume(&s_music, v);
}

bool AudioEngine::isMusicPlaying() {
    if (!s_musicLoaded) return false;
    return s_musicPausedBySystem || ma_sound_is_playing(&s_music);
}

// ──────────────────────────────────────────────────────────────────────────────
void AudioEngine::setMasterVolume(float v) {
    if (!s_initialized) return;
    s_masterVolume = v;
    ma_engine_set_volume(&s_engine, s_muted ? 0.f : v);
}

float AudioEngine::getMasterVolume() {
    if (!s_initialized) return 0.f;
    return s_masterVolume;
}
