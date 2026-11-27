// miniaudio Windows'ta windows.h'yi içerir: min/max makroları std::max'ı bozmasın.
#if defined(_WIN32) && !defined(NOMINMAX)
#  define NOMINMAX
#endif
#include <cstdlib>
#include "Audio/AudioEngine.h"
#include "Core/SessionScope.h"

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
#include "Audio/Reverb.h"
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

// ── Veri yolları ─────────────────────────────────────────────────────────────
// Her yol bir ses grubudur: grup → [alçak geçiren] → [yankı] → Ana yol; Ana
// yol aygıta akar. Efekt düğümleri yalnız açıkken kurulur ve zincire girer
// (kapalı bir süzgeç de işlemci harcar, kapatılan yankının eski kuyruğu da
// yeniden açılınca duyulmamalı).
// Oda yankısı (Audio/Reverb.h) özel bir miniaudio düğümü olarak: ma_node_base
// ilk alan olmalı (miniaudio düğümü ma_node* olarak kullanır).
struct ReverbNode {
    ma_node_base            base{};
    std::unique_ptr<Reverb> fx;
};

static void reverbProcess(ma_node* node, const float** framesIn, ma_uint32* frameCountIn,
                          float** framesOut, ma_uint32* frameCountOut) {
    auto* self = reinterpret_cast<ReverbNode*>(node);
    const ma_uint32 frames = std::min(*frameCountIn, *frameCountOut);
    if (self->fx) self->fx->process(framesIn[0], framesOut[0], frames);
    *frameCountIn = frames;
    *frameCountOut = frames;
}

static ma_node_vtable s_reverbVtable = { reverbProcess, nullptr, 1, 1, 0 };

static bool initReverbNode(ma_node_graph* graph, ma_uint32 channels, ma_uint32 rate, ReverbNode& out) {
    out.fx = std::make_unique<Reverb>(rate, channels);
    ma_node_config cfg = ma_node_config_init();
    cfg.vtable = &s_reverbVtable;
    cfg.pInputChannels = &channels;
    cfg.pOutputChannels = &channels;
    if (ma_node_init(graph, &cfg, nullptr, &out.base) != MA_SUCCESS) {
        out.fx.reset();
        return false;
    }
    return true;
}

static void uninitReverbNode(ReverbNode& node) {
    ma_node_uninit(&node.base, nullptr);
    node.fx.reset();
}

struct BusNodes {
    ma_sound_group group{};
    ma_lpf_node    lowPass{};
    bool           lowPassReady = false;
    float          lowPassHz = 0.f;          // kurulu süzgecin kesimi
    ma_delay_node  echo{};
    bool           echoReady = false;
    float          echoDelay = 0.f;          // kurulu yankının gecikmesi (yalnız kurulurken verilir)
    ReverbNode     reverb{};
    bool           reverbReady = false;
};
static AudioMix s_mix{};                     // istenen ayarlar (aygıt yokken de saklanır)
static BusNodes s_buses[kAudioBusCount];
static bool     s_busesReady = false;

static int busIndex(AudioBus bus) {
    const int i = static_cast<int>(bus);
    return i >= 0 && i < kAudioBusCount ? i : static_cast<int>(AudioBus::SFX);
}

// Sesin bağlanacağı grup; yollar kurulamadıysa nullptr (doğrudan aygıta).
static ma_sound_group* busGroup(AudioBus bus) {
    return s_busesReady ? &s_buses[busIndex(bus)].group : nullptr;
}

static void applyBusVolumes() {
    if (!s_busesReady) return;
    for (int i = 0; i < kAudioBusCount; ++i)
        ma_sound_group_set_volume(&s_buses[i].group, AudioBuses::effectiveVolume(s_mix, static_cast<AudioBus>(i)));
}

static void applyBusEffects(int i) {
    if (!s_busesReady) return;
    BusNodes& b = s_buses[i];
    const AudioBusSettings& s = s_mix[static_cast<std::size_t>(i)];
    const ma_uint32 channels = ma_engine_get_channels(&s_engine);
    const ma_uint32 rate = ma_engine_get_sample_rate(&s_engine);
    ma_node_graph* graph = ma_engine_get_node_graph(&s_engine);
    const bool lowPassOn = s.lowPassHz > 0.f;
    const bool echoOn = s.echoAmount > 0.f;

    // 1) Açık efektler kurulur ya da ayarlanır.
    if (lowPassOn) {
        const double cutoff = std::min<double>(s.lowPassHz, rate * 0.45);
        if (!b.lowPassReady) {
            const ma_lpf_node_config cfg = ma_lpf_node_config_init(channels, rate, cutoff, 2);
            b.lowPassReady = ma_lpf_node_init(graph, &cfg, nullptr, &b.lowPass) == MA_SUCCESS;
        } else if (b.lowPassHz != s.lowPassHz) {
            const ma_lpf_config cfg = ma_lpf_config_init(ma_format_f32, channels, rate, cutoff, 2);
            ma_lpf_node_reinit(&cfg, &b.lowPass);
        }
        b.lowPassHz = s.lowPassHz;
    }
    if (echoOn && b.echoReady && b.echoDelay != s.echoDelay) {
        ma_delay_node_uninit(&b.echo, nullptr);
        b.echoReady = false;
    }
    if (echoOn && !b.echoReady) {
        const ma_uint32 frames = std::max<ma_uint32>(1, static_cast<ma_uint32>(s.echoDelay * static_cast<float>(rate)));
        ma_delay_node_config cfg = ma_delay_node_config_init(channels, rate, frames, s.echoAmount);
        cfg.delay.delayStart = MA_FALSE;   // kuru ses + gecikmeli tekrarlar (yalnız tekrar değil)
        b.echoReady = ma_delay_node_init(graph, &cfg, nullptr, &b.echo) == MA_SUCCESS;
        b.echoDelay = s.echoDelay;
    }
    if (echoOn && b.echoReady) ma_delay_node_set_decay(&b.echo, s.echoAmount);
    const bool reverbOn = s.reverbAmount > 0.f;
    if (reverbOn && !b.reverbReady) b.reverbReady = initReverbNode(graph, channels, rate, b.reverb);
    if (reverbOn && b.reverbReady) b.reverb.fx->setParams(s.reverbRoom, 0.5f, s.reverbAmount);

    // 2) Zincir: grup → açık efektler → üst yol (Ana yol aygıta). Oda yankısı
    // en sonda: yankının tekrarları da odada yansır.
    ma_node* chain[4];
    int count = 0;
    chain[count++] = &b.group;
    if (lowPassOn && b.lowPassReady) chain[count++] = &b.lowPass;
    if (echoOn && b.echoReady) chain[count++] = &b.echo;
    if (reverbOn && b.reverbReady) chain[count++] = &b.reverb.base;
    ma_node* target = i == 0 ? ma_engine_get_endpoint(&s_engine) : static_cast<ma_node*>(&s_buses[0].group);
    for (int k = 0; k < count; ++k)
        ma_node_attach_output_bus(chain[k], 0, k + 1 < count ? chain[k + 1] : target, 0);

    // 3) Kapanan efektler zincirden çıktı; bırakılır.
    if (!lowPassOn && b.lowPassReady) {
        ma_lpf_node_uninit(&b.lowPass, nullptr);
        b.lowPassReady = false;
        b.lowPassHz = 0.f;
    }
    if (!echoOn && b.echoReady) {
        ma_delay_node_uninit(&b.echo, nullptr);
        b.echoReady = false;
    }
    if (!reverbOn && b.reverbReady) {
        uninitReverbNode(b.reverb);
        b.reverbReady = false;
    }
}

static void shutdownBuses() {
    if (!s_busesReady) return;
    for (int i = kAudioBusCount - 1; i >= 0; --i) {   // alt yollar Ana yoldan önce
        BusNodes& b = s_buses[i];
        ma_sound_group_uninit(&b.group);
        if (b.lowPassReady) ma_lpf_node_uninit(&b.lowPass, nullptr);
        if (b.echoReady) ma_delay_node_uninit(&b.echo, nullptr);
        if (b.reverbReady) uninitReverbNode(b.reverb);
        b.lowPassReady = b.echoReady = b.reverbReady = false;
        b.lowPassHz = b.echoDelay = 0.f;
    }
    s_busesReady = false;
}

static void initBuses() {
    const ma_uint32 flags = MA_SOUND_FLAG_NO_SPATIALIZATION | MA_SOUND_FLAG_NO_PITCH;
    for (int i = 0; i < kAudioBusCount; ++i) {
        ma_sound_group* parent = i == 0 ? nullptr : &s_buses[0].group;
        if (ma_sound_group_init(&s_engine, flags, parent, &s_buses[i].group) != MA_SUCCESS) {
            LOG_WARN("Ses veri yolu kurulamadı (" << AudioBuses::key(static_cast<AudioBus>(i))
                     << "); sesler doğrudan aygıta gider.");
            for (int k = i - 1; k >= 0; --k) ma_sound_group_uninit(&s_buses[k].group);
            return;
        }
    }
    s_busesReady = true;
    for (int i = 0; i < kAudioBusCount; ++i) applyBusEffects(i);
    applyBusVolumes();
}

// ── 2D dinleyici ve konumsal sesler ─────────────────────────────────────────
static bool      s_hasListener = false;
static glm::vec2 s_listener{ 0.f, 0.f };
static float     s_listenerHalfWidth = 640.f;

struct Spatial {
    bool      positional = false;
    glm::vec2 position{ 0.f, 0.f };
    float     minDistance = 100.f;
    float     maxDistance = 1000.f;
};

// Konumsuz ya da dinleyicisiz: tam düzey, ortada.
static void spatialize(const Spatial& sp, float& gain, float& pan) {
    gain = 1.f;
    pan = 0.f;
    if (!sp.positional || !s_hasListener) return;
    const glm::vec2 d = sp.position - s_listener;
    gain = Audio2D::attenuation(std::sqrt(d.x * d.x + d.y * d.y), sp.minDistance, sp.maxDistance);
    pan = Audio2D::pan(d.x, s_listenerHalfWidth);
}

// Tek seferlik sesler. Hepsi burada izlenir (miniaudio'nun kendi izlenmeyen
// tek seferlik yolu kullanılmaz): editör Durdur'da susturabilsin, duraklatma
// donurabilsin. Biten sesler sonraki çağrılarda toplanır.
struct OneShot {
    ma_sound sound{};
    bool     pausedBySystem = false;          // setPaused(true) durdurdu
    float    baseVolume = 1.f;
    Spatial  spatial;
};
static std::vector<std::unique_ptr<OneShot>> s_oneShots;
constexpr std::size_t kMaxOneShots = 64;

static void applySpatial(ma_sound& sound, float baseVolume, const Spatial& spatial) {
    float gain = 1.f, pan = 0.f;
    spatialize(spatial, gain, pan);
    ma_sound_set_volume(&sound, baseVolume * gain);
    ma_sound_set_pan(&sound, pan);
}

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

// Ses kanalı (AudioVoice). Sahibi (ses kaynağı bileşeni) silinince son
// sahibi bırakır ve ses durur. Motor kapanırken hâlâ yaşayanlar kapatılır.
struct AudioSourceRuntime {
    ma_sound    sound{};
    bool        initialized = false;
    std::string path;
    AudioBus    bus = AudioBus::SFX;
    bool        pausedBySystem = false;   // setPaused(true) durdurdu, sürdürülecek
    bool        paused = false;           // AudioVoice::pause durdurdu
    float       baseVolume = 1.f;         // bileşenin ses düzeyi (uzaklık kazancından önce)
    Spatial     spatial;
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
    initBuses();
    // Otomasyon (ekran görüntüsü, CI): ses aygıtı açık kalır ama hiçbir şey
    // duyulmaz; oyunun kendi ses ayarı (Ana yol) bunu ezmez.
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
    shutdownBuses();
    ma_engine_uninit(&s_engine);
    s_initialized = false;
    LOG_INFO("AudioEngine shut down.");
}

// ──────────────────────────────────────────────────────────────────────────────
static void startOneShot(const std::string& path, float volume, AudioBus bus, const Spatial& spatial) {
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
    const ma_result r = ma_sound_init_from_file(&s_engine, path.c_str(), flags, busGroup(bus), nullptr,
                                                &shot->sound);
    if (r != MA_SUCCESS) {
        LOG_WARN("playSound failed: " << path << " (error " << r << ")");
        return;
    }
    shot->baseVolume = volume;
    shot->spatial = spatial;
    applySpatial(shot->sound, volume, spatial);
    ma_sound_start(&shot->sound);
    s_oneShots.push_back(std::move(shot));
}

void AudioEngine::playSound(const std::string& path, float volume, AudioBus bus) {
    startOneShot(path, volume, bus, Spatial{});
}

void AudioEngine::playSoundAt(const std::string& path, glm::vec2 position, float volume, AudioBus bus,
                              float minDistance, float maxDistance) {
    const Spatial spatial{ true, position, minDistance, maxDistance };
    float gain = 1.f, pan = 0.f;
    spatialize(spatial, gain, pan);
    if (gain <= 0.f) return;   // duyulma menzilinin dışında: hiç başlamaz (ses yuvası harcanmaz)
    startOneShot(path, volume, bus, spatial);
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

SessionScope AudioEngine::beginSession() {
    const AudioMix mixBefore = s_mix;
    const bool paused = s_paused;
    const bool hadListener = s_hasListener;
    const glm::vec2 listener = s_listener;
    const float halfWidth = s_listenerHalfWidth;
    setPaused(false);
    return SessionScope([mixBefore, paused, hadListener, listener, halfWidth] {
        stopAllSounds();
        setPaused(false);
        applyMix(mixBefore);
        if (hadListener) setListener(listener, halfWidth);
        else clearListener();
        setPaused(paused);
    });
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

// ── Ses kanalları ────────────────────────────────────────────────────────────
namespace AudioVoice {

std::shared_ptr<AudioSourceRuntime> open(const std::string& path, AudioBus bus) {
    if (!s_initialized || path.empty()) return nullptr;
    auto fresh = std::make_shared<AudioSourceRuntime>();
    const ma_result r = ma_sound_init_from_file(&s_engine, path.c_str(),
                                                MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_NO_SPATIALIZATION,
                                                busGroup(bus), nullptr, &fresh->sound);
    if (r != MA_SUCCESS) {
        LOG_WARN("Ses kaynağı açılamadı: " << path << " (error " << r << ")");
        return nullptr;
    }
    fresh->initialized = true;
    fresh->path = path;
    fresh->bus = bus;
    s_sources.insert(fresh.get());
    return fresh;
}

const std::string& path(const AudioSourceRuntime& voice) { return voice.path; }

void setBus(AudioSourceRuntime& rt, AudioBus bus) {
    if (!rt.initialized || rt.bus == bus) return;
    rt.bus = bus;
    ma_node* target = busGroup(bus) ? static_cast<ma_node*>(busGroup(bus)) : ma_engine_get_endpoint(&s_engine);
    ma_node_attach_output_bus(&rt.sound, 0, target, 0);
}

void play(AudioSourceRuntime& rt, bool loop, float volume) {
    if (!rt.initialized) return;
    ma_sound_set_looping(&rt.sound, loop ? MA_TRUE : MA_FALSE);
    rt.baseVolume = std::max(0.f, volume);
    applySpatial(rt.sound, rt.baseVolume, rt.spatial);
    ma_sound_seek_to_pcm_frame(&rt.sound, 0);
    rt.paused = false;
    rt.pausedBySystem = false;
    ma_sound_start(&rt.sound);
}

void stop(AudioSourceRuntime& rt) {
    if (!rt.initialized) return;
    ma_sound_stop(&rt.sound);
    rt.paused = false;
    rt.pausedBySystem = false;
}

void pause(AudioSourceRuntime& rt) {
    if (!rt.initialized || rt.paused) return;
    if (!rt.pausedBySystem && !ma_sound_is_playing(&rt.sound)) return;   // çalmıyor
    ma_sound_stop(&rt.sound);
    rt.pausedBySystem = false;
    rt.paused = true;
}

void resume(AudioSourceRuntime& rt) {
    if (!rt.initialized || !rt.paused) return;
    rt.paused = false;
    ma_sound_start(&rt.sound);
}

bool isPaused(const AudioSourceRuntime& rt) { return rt.initialized && rt.paused; }

// Motorun duraklatması mantıksal olarak çalmayı sürdürür: duraklatılmış
// oyunda tek kare ilerletilince "çalmıyorsa başlat" diyen script sesi baştan
// başlatmasın.
bool isPlaying(const AudioSourceRuntime& rt) {
    return rt.initialized && (rt.pausedBySystem || ma_sound_is_playing(&rt.sound));
}

void setParams(AudioSourceRuntime& rt, bool loop, float volume) {
    if (!rt.initialized) return;
    rt.baseVolume = std::max(0.f, volume);
    applySpatial(rt.sound, rt.baseVolume, rt.spatial);
    ma_sound_set_looping(&rt.sound, loop ? MA_TRUE : MA_FALSE);
}

void setPosition(AudioSourceRuntime& rt, glm::vec2 position, float minDistance, float maxDistance) {
    rt.spatial = Spatial{ true, position, minDistance, maxDistance };
    if (rt.initialized) applySpatial(rt.sound, rt.baseVolume, rt.spatial);
}

void clearPosition(AudioSourceRuntime& rt) {
    if (!rt.spatial.positional) return;
    rt.spatial.positional = false;
    if (rt.initialized) applySpatial(rt.sound, rt.baseVolume, rt.spatial);
}

float spatialGain(const AudioSourceRuntime& rt) {
    float gain = 1.f, pan = 0.f;
    spatialize(rt.spatial, gain, pan);
    return gain;
}

} // namespace AudioVoice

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
        MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_NO_SPATIALIZATION,   // akış: büyük müzik belleği şişirmesin
        busGroup(AudioBus::Music), nullptr, &s_music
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
void AudioEngine::setMasterVolume(float v) { setBusVolume(AudioBus::Master, v); }
float AudioEngine::getMasterVolume() { return busVolume(AudioBus::Master); }

// ── Veri yolları ─────────────────────────────────────────────────────────────
AudioBusSettings AudioEngine::busSettings(AudioBus bus) { return s_mix[static_cast<std::size_t>(busIndex(bus))]; }

void AudioEngine::setBusSettings(AudioBus bus, const AudioBusSettings& settings) {
    const int i = busIndex(bus);
    const AudioBusSettings next = AudioBuses::sanitized(settings);
    if (next == s_mix[static_cast<std::size_t>(i)]) return;
    s_mix[static_cast<std::size_t>(i)] = next;
    applyBusEffects(i);
    applyBusVolumes();   // solo öbür yolları da etkiler
}

AudioMix AudioEngine::mix() { return s_mix; }

void AudioEngine::applyMix(const AudioMix& mix) {
    for (int i = 0; i < kAudioBusCount; ++i) {
        const AudioBusSettings next = AudioBuses::sanitized(mix[static_cast<std::size_t>(i)]);
        if (next == s_mix[static_cast<std::size_t>(i)]) continue;
        s_mix[static_cast<std::size_t>(i)] = next;
        applyBusEffects(i);
    }
    applyBusVolumes();
}

void AudioEngine::setBusVolume(AudioBus bus, float volume) {
    AudioBusSettings s = busSettings(bus);
    s.volume = volume;
    setBusSettings(bus, s);
}
float AudioEngine::busVolume(AudioBus bus) { return busSettings(bus).volume; }

void AudioEngine::setBusMuted(AudioBus bus, bool muted) {
    AudioBusSettings s = busSettings(bus);
    s.muted = muted;
    setBusSettings(bus, s);
}
bool AudioEngine::isBusMuted(AudioBus bus) { return busSettings(bus).muted; }

void AudioEngine::setBusSolo(AudioBus bus, bool solo) {
    AudioBusSettings s = busSettings(bus);
    s.solo = solo;
    setBusSettings(bus, s);
}
bool AudioEngine::isBusSolo(AudioBus bus) { return busSettings(bus).solo; }

void AudioEngine::setBusLowPass(AudioBus bus, float cutoffHz) {
    AudioBusSettings s = busSettings(bus);
    s.lowPassHz = cutoffHz;
    setBusSettings(bus, s);
}

void AudioEngine::setBusEcho(AudioBus bus, float delaySeconds, float amount) {
    AudioBusSettings s = busSettings(bus);
    s.echoDelay = delaySeconds;
    s.echoAmount = amount;
    setBusSettings(bus, s);
}

void AudioEngine::setBusReverb(AudioBus bus, float room, float amount) {
    AudioBusSettings s = busSettings(bus);
    s.reverbRoom = room;
    s.reverbAmount = amount;
    setBusSettings(bus, s);
}

// ── 2D dinleyici ─────────────────────────────────────────────────────────────
void AudioEngine::setListener(glm::vec2 position, float halfWidth) {
    if (!std::isfinite(position.x) || !std::isfinite(position.y)) return;
    s_hasListener = true;
    s_listener = position;
    s_listenerHalfWidth = halfWidth > 0.f && std::isfinite(halfWidth) ? halfWidth : 640.f;
    if (!s_initialized) return;
    for (auto& shot : s_oneShots)
        if (shot->spatial.positional) applySpatial(shot->sound, shot->baseVolume, shot->spatial);
    for (AudioSourceRuntime* source : s_sources)
        if (source->spatial.positional) applySpatial(source->sound, source->baseVolume, source->spatial);
}

void AudioEngine::clearListener() {
    if (!s_hasListener) return;
    s_hasListener = false;
    if (!s_initialized) return;
    for (auto& shot : s_oneShots)
        if (shot->spatial.positional) applySpatial(shot->sound, shot->baseVolume, shot->spatial);
    for (AudioSourceRuntime* source : s_sources)
        if (source->spatial.positional) applySpatial(source->sound, source->baseVolume, source->spatial);
}

bool AudioEngine::hasListener() { return s_hasListener; }
