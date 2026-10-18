#include "Editor/Tools/UpdateChecker.h"
#include "Core/Log.h"
#include "Platform/Process.h"
#include "Scene/ProjectSettings.h"
#include "nlohmann/json.hpp"

#ifndef MYENGINE_UPDATE_URL
  #define MYENGINE_UPDATE_URL ""
#endif

UpdateChecker::~UpdateChecker() {
    if (m_thread.joinable()) m_thread.join();
}

const char* UpdateChecker::url() { return MYENGINE_UPDATE_URL; }

void UpdateChecker::setKnown(const std::string& version, const std::string& page) {
    if (version.empty() ||
        ProjectSettings::compareVersions(version, ProjectSettings::engineVersion()) <= 0)
        return;
    m_latest = version;
    m_page = page;
}

bool UpdateChecker::parse(const std::string& text, const std::string& currentVersion,
                          std::string& latest, std::string& page, std::string& notes) {
    try {
        const nlohmann::json j = nlohmann::json::parse(text);
        if (!j.is_object()) return false;
        if (j.value("draft", false) || j.value("prerelease", false)) return false;
        std::string tag = j.value("tag_name", std::string{});
        if (!tag.empty() && (tag[0] == 'v' || tag[0] == 'V')) tag.erase(0, 1);
        if (tag.empty() || ProjectSettings::compareVersions(tag, currentVersion) <= 0) return false;
        latest = tag;
        page = j.value("html_url", std::string{});
        notes = j.value("body", std::string{});
        return true;
    } catch (...) {
        return false;
    }
}

void UpdateChecker::start() {
    if (!enabled() || m_running) return;
    if (m_thread.joinable()) m_thread.join();
    m_running = true;
    m_done = false;
    m_thread = std::thread([this] {
#if defined(_WIN32)
        const std::string curl = "curl.exe";      // Windows 10 1803+ ile gelir
#elif defined(__APPLE__)
        const std::string curl = "/usr/bin/curl";
#else
        const std::string curl = "curl";
#endif
        std::string out;
        const int code = Process::capture({ curl, "-fsSL", "--max-time", "8",
                                            "-H", "Accept: application/vnd.github+json",
                                            "-H", "User-Agent: MyEngine2D", url() }, out);
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_response = std::move(out);
            m_exitCode = code;
        }
        m_done = true;
    });
}

void UpdateChecker::poll() {
    if (!m_running || !m_done.load()) return;
    if (m_thread.joinable()) m_thread.join();
    m_running = false;
    std::string response;
    int code = -1;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        response.swap(m_response);
        code = m_exitCode;
    }
    if (code != 0) return;   // ağ yok / erişim yok: sessiz
    std::string latest, page, notes;
    if (parse(response, ProjectSettings::engineVersion(), latest, page, notes)) {
        m_latest = latest;
        m_page = page;
        m_notes = notes;
        LOG_INFO("Yeni MyEngine sürümü var: " << latest << " — " << page);
    }
}
