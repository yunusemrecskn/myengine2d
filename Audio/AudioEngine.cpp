#include "Audio/AudioEngine.h"

// miniaudio tek header — STB gibi bir TU'da implementation tanımlanır.
// NOT: miniaudio.h dosyasını stb_image.h'nin yanına koy (include path'te).
#define MINIAUDIO_IMPLEMENTATION
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4244)   // üçüncü taraf: miniaudio'nun kendi tür daraltmaları
#endif
#include "miniaudio.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include "Core/VirtualFS.h"
#include <string>
#include <algorithm>
#include <cstring>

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
    LOG_INFO("AudioEngine initialized (miniaudio).");
    return true;
}

void AudioEngine::shutdown() {
    if (!s_initialized) return;
    if (s_musicLoaded) {
        ma_sound_uninit(&s_music);
        s_musicLoaded = false;
    }
    ma_engine_uninit(&s_engine);
    s_initialized = false;
    LOG_INFO("AudioEngine shut down.");
}

// ──────────────────────────────────────────────────────────────────────────────
void AudioEngine::playSound(const std::string& path, float volume) {
    if (!s_initialized) return;

    // ma_engine_play_sound kopyasını alır ve bitince otomatik temizler
    // Volume parametresi yok, geçici çözüm: sadece çal, default volume.
    // Volume için manuel ma_sound oluşturup play edebiliriz ama o zaman
    // cleanup manuel. "Fire and forget" için bu yeterli.
    ma_result r = ma_engine_play_sound(&s_engine, path.c_str(), nullptr);
    if (r != MA_SUCCESS) {
        LOG_WARN("playSound failed: " << path << " (error " << r << ")");
    }
    (void)volume; // ma_engine_play_sound volume desteklemiyor
}

// ──────────────────────────────────────────────────────────────────────────────
void AudioEngine::playMusic(const std::string& path, bool loop, float volume) {
    if (!s_initialized) return;

    // Eski müziği kapat
    if (s_musicLoaded) {
        ma_sound_uninit(&s_music);
        s_musicLoaded = false;
    }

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
    return ma_sound_is_playing(&s_music);
}

// ──────────────────────────────────────────────────────────────────────────────
void AudioEngine::setMasterVolume(float v) {
    if (!s_initialized) return;
    ma_engine_set_volume(&s_engine, v);
}

float AudioEngine::getMasterVolume() {
    if (!s_initialized) return 0.f;
    return ma_engine_get_volume(&s_engine);
}
