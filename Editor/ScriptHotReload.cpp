#include "Editor/ScriptHotReload.h"
#include "ECS/ScriptModule.h"
#include "Core/Log.h"
#include <cstdio>
#include <system_error>

#if defined(MYENGINE_HOT_RELOAD) && MYENGINE_HOT_RELOAD && !defined(_WIN32)
  #include <sys/wait.h>
  #define MYENGINE_HOT_RELOAD_BUILD 1
#else
  #define MYENGINE_HOT_RELOAD_BUILD 0
#endif

namespace fs = std::filesystem;

namespace {
bool isScriptSource(const fs::path& p) {
    const std::string ext = p.extension().string();
    return ext == ".cpp" || ext == ".h" || ext == ".hpp" || ext == ".inl";
}

// Derleme çıktısından okunur satırlar: derleyici hata/uyarıları ve bağlayıcı
// hataları. Ninja'nın ilerleme satırları ve komut dökümleri gösterilmez.
enum class LineKind { Skip, Info, Warning, Error };
LineKind classify(const std::string& line) {
    if (line.find(" error:") != std::string::npos || line.find("error:") == 0 ||
        line.find("Undefined symbols") != std::string::npos ||
        line.find("ld: ") == 0 || line.find("FAILED:") == 0)
        return LineKind::Error;
    if (line.find(" warning:") != std::string::npos) return LineKind::Warning;
    if (line.find("note:") != std::string::npos) return LineKind::Info;
    return LineKind::Skip;
}
} // namespace

ScriptHotReload::~ScriptHotReload() {
    if (m_worker.joinable()) m_worker.join();
}

bool ScriptHotReload::enabled() const {
    return MYENGINE_HOT_RELOAD_BUILD && ScriptModule::enabled();
}

float ScriptHotReload::buildingSeconds() const {
    if (m_state != State::Building) return 0.f;
    return std::chrono::duration<float>(Clock::now() - m_buildStart).count();
}

void ScriptHotReload::requestBuild() {
    if (!enabled()) return;
    m_pending = true;
    m_changeSeen = Clock::now() - std::chrono::seconds(1);   // beklemeden
}

bool ScriptHotReload::scanChanged() {
#if MYENGINE_HOT_RELOAD_BUILD
    std::map<std::string, fs::file_time_type> now;
    std::error_code ec;
    const fs::path dir(MYENGINE_SCRIPTS_DIR);
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || !isScriptSource(it->path())) continue;
        now[it->path().string()] = it->last_write_time(ec);
    }
    const bool changed = m_scanned && now != m_snapshot;
    m_snapshot = std::move(now);
    m_scanned = true;
    return changed;
#else
    return false;
#endif
}

void ScriptHotReload::update() {
    if (!enabled()) return;
    const auto now = Clock::now();

    if (m_state == State::Building) {
        if (m_done.load()) finishBuild();
        else return;
    }

    if (now - m_lastScan > std::chrono::milliseconds(500)) {
        m_lastScan = now;
        if (scanChanged()) {
            m_pending = true;
            m_changeSeen = now;
        }
    }
    // Kısa bekleme: editörler dosyayı birkaç adımda yazabilir.
    if (m_pending && now - m_changeSeen > std::chrono::milliseconds(300)) {
        m_pending = false;
        startBuild();
    }
}

void ScriptHotReload::startBuild() {
#if MYENGINE_HOT_RELOAD_BUILD
    if (m_worker.joinable()) m_worker.join();
    m_state = State::Building;
    m_done = false;
    m_exitCode = 0;
    m_buildStart = Clock::now();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_lines.clear();
    }
    LOG_INFO("Script'ler derleniyor...");
    const std::string command = std::string("\"") + MYENGINE_CMAKE_COMMAND + "\" --build \"" +
                                MYENGINE_BUILD_DIR + "\" --target GameScripts 2>&1";
    m_worker = std::thread([this, command] {
        FILE* pipe = popen(command.c_str(), "r");
        int code = -1;
        if (pipe) {
            char buffer[1024];
            std::string partial;
            while (std::fgets(buffer, sizeof(buffer), pipe)) {
                partial += buffer;
                if (!partial.empty() && partial.back() == '\n') {
                    partial.pop_back();
                    std::lock_guard<std::mutex> lock(m_mutex);
                    m_lines.push_back(std::move(partial));
                    partial.clear();
                }
            }
            if (!partial.empty()) {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_lines.push_back(std::move(partial));
            }
            const int status = pclose(pipe);
            code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        }
        m_exitCode = code;
        m_done = true;
    });
#endif
}

void ScriptHotReload::finishBuild() {
    if (m_worker.joinable()) m_worker.join();
    m_lastSeconds = std::chrono::duration<float>(Clock::now() - m_buildStart).count();

    std::vector<std::string> lines;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        lines.swap(m_lines);
    }
    std::string firstError;
    for (const std::string& line : lines) {
        switch (classify(line)) {
            case LineKind::Error:
                LOG_ERROR(line);
                if (firstError.empty()) firstError = line;
                break;
            case LineKind::Warning: LOG_WARN(line); break;
            case LineKind::Info:    LOG_INFO(line); break;
            case LineKind::Skip:    break;
        }
    }

    if (m_exitCode == 0) {
        m_state = State::Idle;
        m_lastError.clear();
        if (onBuildSucceeded) onBuildSucceeded();
    } else {
        m_state = State::Failed;
        m_lastError = firstError.empty() ? "Derleme başarısız (çıkış kodu " +
                                               std::to_string(m_exitCode) + ")"
                                         : firstError;
        LOG_ERROR("Script derlemesi başarısız; eski kod çalışmaya devam ediyor.");
    }
}
