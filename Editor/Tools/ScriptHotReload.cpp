#include "Editor/Tools/ScriptHotReload.h"
#include "Gameplay/ScriptModule.h"
#include "Core/Log.h"
#include <system_error>

namespace fs = std::filesystem;

namespace {
bool isScriptSource(const fs::path& p) {
    const std::string ext = p.extension().string();
    return ext == ".cpp" || ext == ".cc" || ext == ".cxx" || ext == ".h" || ext == ".hpp" ||
           ext == ".inl";
}

// Derleyici çıktısından okunur satırlar: hata/uyarı ve bağlayıcı hataları.
enum class LineKind { Plain, Info, Warning, Error };
LineKind classify(const std::string& line) {
    if (line.find(" error:") != std::string::npos || line.rfind("error:", 0) == 0 ||
        line.find("fatal error:") != std::string::npos ||
        line.find("Undefined symbols") != std::string::npos || line.rfind("ld: ", 0) == 0)
        return LineKind::Error;
    if (line.find(" warning:") != std::string::npos) return LineKind::Warning;
    if (line.find("note:") != std::string::npos) return LineKind::Info;
    return LineKind::Plain;
}
} // namespace

ScriptHotReload::~ScriptHotReload() { wait(); }

bool ScriptHotReload::enabled() const { return ScriptBuilder::supported(); }

void ScriptHotReload::wait() {
    if (m_worker.joinable()) m_worker.join();
    if (m_probe.joinable()) m_probe.join();
    if (m_state == State::Building) finishBuild();
}

void ScriptHotReload::probeToolchain(Clock::time_point now) {
    if (m_probe.joinable()) {
        if (!m_probeDone.load()) return;
        m_probe.join();
        if (m_probeFound.load()) {
            LOG_INFO("C++ derleyicisi bulundu; script'ler derleniyor.");
            m_noCompilerReported = false;
            requestBuild();
            return;
        }
    }
    if (now - m_lastProbe < std::chrono::seconds(5)) return;
    m_lastProbe = now;
    m_probeDone = false;
    m_probeFound = false;
    m_probe = std::thread([this] {
        ScriptBuilder::Toolchain toolchain;
        std::string error;
        m_probeFound = ScriptBuilder::findToolchain(toolchain, error);
        m_probeDone = true;
    });
}

void ScriptHotReload::setProject(const fs::path& root) {
    wait();
    m_root = root;
    m_snapshot.clear();
    m_scanned = false;
    m_state = State::Idle;
    m_lastError.clear();
    m_noCompilerReported = false;
    m_hasScripts = !root.empty() && !ScriptBuilder::findSources(root).empty();
    if (!root.empty()) requestBuild();
}

fs::path ScriptHotReload::moduleFile() const {
    return m_root.empty() ? fs::path{}
                          : ScriptBuilder::defaultModulePath(m_root, ScriptBuilder::Config::Debug);
}

float ScriptHotReload::buildingSeconds() const {
    if (m_state != State::Building) return 0.f;
    return std::chrono::duration<float>(Clock::now() - m_buildStart).count();
}

void ScriptHotReload::requestBuild() {
    if (!enabled() || m_root.empty()) return;
    m_pending = true;
    m_changeSeen = Clock::now() - std::chrono::seconds(1);   // beklemeden
}

bool ScriptHotReload::scanChanged() {
    std::map<std::string, fs::file_time_type> now;
    std::error_code ec;
    const fs::path dir = m_root / "Scripts";
    if (fs::is_directory(dir, ec)) {
        for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec) || !isScriptSource(it->path())) continue;
            now[it->path().string()] = it->last_write_time(ec);
        }
    }
    const bool changed = m_scanned && now != m_snapshot;
    m_snapshot = std::move(now);
    m_scanned = true;
    return changed;
}

void ScriptHotReload::update() {
    if (!enabled() || m_root.empty()) return;
    const auto now = Clock::now();

    if (m_state == State::Building) {
        if (m_done.load()) finishBuild();
        else return;
    }

    if (m_state == State::NoCompiler && !m_pending) probeToolchain(now);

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
    if (m_worker.joinable()) m_worker.join();
    m_state = State::Building;
    m_done = false;
    m_buildStart = Clock::now();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_lines.clear();
    }
    ScriptBuilder::Request request;
    request.projectRoot = m_root;
    request.config = ScriptBuilder::Config::Debug;
    m_worker = std::thread([this, request] {
        ScriptBuilder::Result result = ScriptBuilder::build(request, [this](const std::string& line) {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_lines.push_back(line);
        });
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_result = std::move(result);
        }
        m_done = true;
    });
}

void ScriptHotReload::finishBuild() {
    if (m_worker.joinable()) m_worker.join();
    m_lastSeconds = std::chrono::duration<float>(Clock::now() - m_buildStart).count();

    std::vector<std::string> lines;
    ScriptBuilder::Result result;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        lines.swap(m_lines);
        result = m_result;
    }
    for (const std::string& line : lines) {
        switch (classify(line)) {
            case LineKind::Error:   LOG_ERROR(line); break;
            case LineKind::Warning: LOG_WARN(line); break;
            case LineKind::Info:
            case LineKind::Plain:   if (!line.empty()) LOG_INFO(line); break;
        }
    }
    m_hasScripts = !result.noScripts;
    if (!result.toolchainMissing) {
        m_diagnostics = ScriptBuilder::parseDiagnostics(lines, m_root);
        m_compiledSources = result.compiledSources;
        ++m_diagnosticsSerial;
    }

    if (result.ok) {
        m_state = State::Idle;
        m_noCompilerReported = false;
        m_lastError.clear();
        if (result.noScripts) {
            if (onNoScripts) onNoScripts();
            return;
        }
        if (result.compiled > 0 || result.linked)
            LOG_INFO("Script'ler derlendi: " << result.compiled << "/" << result.sourceCount
                     << " dosya (" << static_cast<int>(m_lastSeconds * 10.f) / 10.f << " sn)");
        if (onBuildSucceeded) onBuildSucceeded(result.linked);
        return;
    }
    if (result.toolchainMissing) {
        // Her kayıtta tekrar tekrar yazılmasın: yalnız durum değişince.
        if (!m_noCompilerReported) LOG_ERROR(result.error);
        m_noCompilerReported = true;
        m_state = State::NoCompiler;
        m_lastError = result.error;
        return;
    }
    m_state = State::Failed;
    m_lastError = result.error.empty() ? "Derleme başarısız" : result.error;
    LOG_ERROR("Script derlemesi başarısız; eski kod çalışmaya devam ediyor.");
}
