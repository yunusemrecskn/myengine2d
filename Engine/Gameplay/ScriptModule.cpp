#include "Gameplay/ScriptModule.h"
#include "Gameplay/ScriptRegistry.h"
#include "Gameplay/ModuleAbi.h"
#include "Core/Log.h"
#include "Core/BackgroundTasks.h"
#include <system_error>

#if defined(MYENGINE_SCRIPT_HOST) && MYENGINE_SCRIPT_HOST
  #if defined(_WIN32)
    #ifndef NOMINMAX
      #define NOMINMAX
    #endif
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
  #else
    #include <dlfcn.h>
    #include <unistd.h>
  #endif
#endif

namespace fs = std::filesystem;

namespace ScriptModule {

const char* defaultFileName() {
#if defined(_WIN32)
    return "GameScripts.dll";
#elif defined(__APPLE__)
    return "GameScripts.dylib";
#else
    return "GameScripts.so";
#endif
}

#if defined(MYENGINE_SCRIPT_HOST) && MYENGINE_SCRIPT_HOST
namespace {

void* s_handle = nullptr;
int   s_generation = 0;
fs::path s_loadedCopy;
long processId();

fs::path copyDirectory() {
    std::error_code ec;
    // Unix permits unlinking another process's loaded library. Keep cleanup
    // inside this process's directory, including the copy-to-dlopen interval.
    return fs::temp_directory_path(ec) / "myengine_scripts" / std::to_string(processId());
}

// Önceki oturumlardan kalan kopyalar temizlenir (açık olanlara dokunulmaz).
void removeStaleCopies() {
    std::error_code ec;
    const fs::path dir = copyDirectory();
    if (!fs::is_directory(dir, ec)) return;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (entry.path() == s_loadedCopy) continue;
        std::error_code rm;
        fs::remove(entry.path(), rm);
    }
}

void* openLibrary(const fs::path& path, std::string& error) {
#if defined(_WIN32)
    HMODULE h = LoadLibraryW(path.wstring().c_str());
    if (!h) error = "LoadLibrary hata kodu " + std::to_string(GetLastError());
    return reinterpret_cast<void*>(h);
#else
    void* h = dlopen(path.string().c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        const char* reason = dlerror();
        error = reason ? reason : "dlopen başarısız";
    }
    return h;
#endif
}

void* findSymbol(void* handle, const char* name) {
#if defined(_WIN32)
    return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(handle), name));
#else
    return dlsym(handle, name);
#endif
}

// Modülün ABI kimliği motorunkiyle uyuşuyor mu (Gameplay/ModuleAbi.h)?
bool checkAbi(void* handle, std::string& error) {
    using AbiFn = const MyEngineModuleAbi* (*)();
    const auto abi = reinterpret_cast<AbiFn>(findSymbol(handle, ModuleAbi::kSymbol));
#if defined(_WIN32)
    const bool checkProbe = false;   // içe aktarılan işlevin adresi modülde farklı görünebilir
#else
    const bool checkProbe = true;
#endif
    return ModuleAbi::compatible(abi ? abi() : nullptr, error, checkProbe);
}

void closeLibrary(void* handle) {
#if defined(_WIN32)
    FreeLibrary(reinterpret_cast<HMODULE>(handle));
#else
    dlclose(handle);
#endif
}

long processId() {
#if defined(_WIN32)
    return static_cast<long>(GetCurrentProcessId());
#else
    return static_cast<long>(getpid());
#endif
}

} // namespace

fs::path s_modulePath;

bool enabled() { return true; }

void setModulePath(const fs::path& path) { s_modulePath = path; }

fs::path modulePath() { return s_modulePath; }

bool load(std::string& error) {
    if (s_handle) unload();
    const fs::path source = modulePath();
    if (source.empty()) {
        error = "Script modülü belirtilmedi.";
        return false;
    }
    std::error_code ec;
    if (!fs::is_regular_file(source, ec)) {
        error = "Script modülü bulunamadı: " + source.string();
        return false;
    }

    // Benzersiz kopya: derleme asıl dosyanın üstüne yazabilir, eski kod
    // önbellekten gelmez.
    const fs::path dir = copyDirectory();
    fs::create_directories(dir, ec);
    const int next = s_generation + 1;
    const fs::path copy = dir / (source.stem().string() + "." + std::to_string(processId()) +
                                 "." + std::to_string(next) + source.extension().string());
    fs::copy_file(source, copy, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        error = "Script modülü kopyalanamadı: " + ec.message();
        return false;
    }

    const int moduleId = next;
    ScriptRegistry::beginModule(moduleId);
    void* handle = openLibrary(copy, error);
    ScriptRegistry::endModule();
    std::string abiError;
    if (handle && !checkAbi(handle, abiError)) {
        // Kayıtlar modülün koduna işaret eder: modül kapanmadan önce silinir.
        ScriptRegistry::unregisterModule(moduleId);
        closeLibrary(handle);
        handle = nullptr;
        error = abiError;
    }
    if (!handle) {
        ScriptRegistry::unregisterModule(moduleId);   // yarım kalmış kayıtlar
        std::error_code rm;
        fs::remove(copy, rm);
        return false;
    }
    s_handle = handle;
    s_generation = next;
    s_loadedCopy = copy;
    removeStaleCopies();
    return true;
}

void unload() {
    if (!s_handle) return;
    // Work and callback destructors can execute code from this library, even
    // after its last Script instance was destroyed. Join workers and discard
    // callbacks while the library is still mapped.
    BackgroundTasks::shutdown();
    ScriptRegistry::unregisterModule(s_generation);
    closeLibrary(s_handle);
    s_handle = nullptr;
    std::error_code ec;
    fs::remove(s_loadedCopy, ec);
    s_loadedCopy.clear();
    fs::remove(copyDirectory(), ec); // only removes our directory when empty
}

bool loaded() { return s_handle != nullptr; }
int generation() { return s_generation; }

#else   // hot reload kapalı: script'ler çalıştırılabilir dosyanın içinde

bool enabled() { return false; }
void setModulePath(const fs::path&) {}
fs::path modulePath() { return {}; }
bool load(std::string& error) { error.clear(); return true; }
void unload() {}
bool loaded() { return false; }
int generation() { return 0; }

#endif

} // namespace ScriptModule
