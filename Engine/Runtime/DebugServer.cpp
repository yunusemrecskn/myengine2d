#include "Runtime/DebugServer.h"
#include "Core/Log.h"
#include "Platform/Process.h"
#include "Scene/Components/Components.h"
#include "Scene/Hierarchy.h"
#include "Scene/Scene.h"
#include "Scene/SceneSerializer.h"
#include <mutex>
#include <utility>
#include <vector>

using json = nlohmann::json;

struct DebugServer::LogQueue {
    std::mutex mutex;
    std::vector<std::pair<int, std::string>> lines;
    std::size_t dropped = 0;
};

namespace {
constexpr float kTreeInterval = 0.5f;
constexpr float kWatchInterval = 0.2f;
constexpr float kPerfInterval = 0.5f;
constexpr std::size_t kMaxTreeItems = 20000;
constexpr std::size_t kMaxLogLines = 2000;   // gönderilmeyi bekleyen
} // namespace

DebugServer::DebugServer() : m_logs(std::make_shared<LogQueue>()) {}

DebugServer::~DebugServer() { shutdown(); }

bool DebugServer::connect(int port, const std::string& title) {
    LocalSocket socket;
    if (!socket.connect(port)) {
        LOG_WARN("Hata ayıklayıcıya bağlanılamadı (port " << port << ")");
        return false;
    }
    m_link = DebugLink(std::move(socket));
    m_link.send({ { "t", "hello" }, { "pid", Process::currentId() }, { "title", title } });
    m_link.flush();
    std::shared_ptr<LogQueue> logs = m_logs;
    Log::setSink([logs](Log::Level level, const std::string& text) {
        std::lock_guard<std::mutex> lock(logs->mutex);
        if (logs->lines.size() >= kMaxLogLines) {
            ++logs->dropped;
            return;
        }
        logs->lines.emplace_back(static_cast<int>(level), text);
    });
    LOG_INFO("Hata ayıklayıcıya bağlandı (port " << port << ")");
    return true;
}

void DebugServer::shutdown() {
    if (!m_link.connected()) return;
    Log::setSink(nullptr);
    flushLogs();
    m_link.flush();
    m_link.close();
}

void DebugServer::update(Scene* scene, const Stats& stats, float dt, bool& paused) {
    if (!m_link.connected()) return;
    std::vector<json> incoming;
    if (!m_link.poll(incoming)) {
        Log::setSink(nullptr);   // editör kapandı: oyun kendi başına sürer
        return;
    }
    for (const json& message : incoming) handle(message, scene, paused);

    m_treeTimer += dt;
    m_watchTimer += dt;
    m_perfTimer += dt;
    if (scene && m_treeTimer >= kTreeInterval) {
        m_treeTimer = 0.f;
        sendTree(*scene);
    }
    if (scene && m_watched >= 0 && m_watchTimer >= kWatchInterval) {
        m_watchTimer = 0.f;
        sendWatched(*scene);
    }
    if (m_perfTimer >= kPerfInterval) {
        m_perfTimer = 0.f;
        sendPerf(scene, stats);
    }
    flushLogs();
    m_link.flush();
}

void DebugServer::handle(const json& message, Scene* scene, bool& paused) {
    const std::string type = message.value("t", std::string());
    if (type == "watch") {
        m_watched = message.value("id", -1LL);
        m_lastWatched.clear();
        m_watchTimer = kWatchInterval;   // hemen gönder
    } else if (type == "tree") {
        m_lastTree.clear();
        m_treeTimer = kTreeInterval;
    } else if (type == "pause") {
        paused = message.value("on", false);
    } else if (type == "set" && scene) {
        const long long id = message.value("id", -1LL);
        const std::string key = message.value("component", std::string());
        const auto value = message.find("value");
        std::string error;
        const bool ok = id >= 0 && value != message.end() &&
                        SceneSerializer::applyComponent(*scene, static_cast<entt::entity>(id), key, value->dump(), &error);
        m_link.send({ { "t", "setResult" }, { "ok", ok }, { "component", key }, { "error", error } });
        m_lastWatched.clear();
        m_watchTimer = kWatchInterval;
    }
}

void DebugServer::sendTree(Scene& scene) {
    const auto& reg = scene.getRegistry();
    json items = json::array();
    // Hiyerarşi sırasıyla (ebeveyn çocuklarından önce): [kimlik, ebeveyn, ad, bayraklar]
    std::vector<std::pair<entt::entity, long long>> stack;
    const std::vector<entt::entity> roots = Hierarchy::roots(reg);
    for (auto it = roots.rbegin(); it != roots.rend(); ++it) stack.emplace_back(*it, -1LL);
    while (!stack.empty() && items.size() < kMaxTreeItems) {
        const auto [e, parent] = stack.back();
        stack.pop_back();
        if (!reg.valid(e)) continue;
        const auto* tag = reg.try_get<TagComponent>(e);
        const int flags = (reg.all_of<DisabledTag>(e) ? 0 : 1) | (reg.all_of<HiddenTag>(e) ? 0 : 2);
        items.push_back(json::array({ static_cast<long long>(entt::to_integral(e)), parent,
                                      tag ? tag->name : std::string("Nesne"), flags }));
        const auto& kids = Hierarchy::children(reg, e);
        for (auto kid = kids.rbegin(); kid != kids.rend(); ++kid)
            stack.emplace_back(*kid, static_cast<long long>(entt::to_integral(e)));
    }
    std::string dumped = items.dump();
    if (dumped == m_lastTree) return;   // değişmedi
    m_lastTree = std::move(dumped);
    m_link.send({ { "t", "tree" }, { "scene", scene.getName() }, { "items", std::move(items) } });
}

void DebugServer::sendWatched(Scene& scene) {
    const auto e = static_cast<entt::entity>(m_watched);
    if (!scene.getRegistry().valid(e)) {
        if (m_lastWatched != "gone") m_link.send({ { "t", "entity" }, { "id", m_watched }, { "gone", true } });
        m_lastWatched = "gone";
        return;
    }
    std::string text = SceneSerializer::entityComponents(scene, e);
    if (text == m_lastWatched) return;
    json components = json::parse(text, nullptr, false);
    if (!components.is_object()) return;
    m_lastWatched = std::move(text);
    m_link.send({ { "t", "entity" }, { "id", m_watched }, { "json", std::move(components) } });
}

void DebugServer::sendPerf(Scene* scene, const Stats& stats) {
    json systems = json::array();
    if (scene)
        for (const auto& stage : scene->systems().stages()) systems.push_back(json::array({ stage.name, stage.lastMs }));
    m_link.send({ { "t", "perf" }, { "fps", stats.fps }, { "ms", stats.frameMs }, { "draws", stats.drawCalls },
                  { "entities", stats.entities }, { "systems", std::move(systems) } });
}

void DebugServer::flushLogs() {
    std::vector<std::pair<int, std::string>> lines;
    std::size_t dropped = 0;
    {
        std::lock_guard<std::mutex> lock(m_logs->mutex);
        lines.swap(m_logs->lines);
        std::swap(dropped, m_logs->dropped);
    }
    for (auto& [level, text] : lines) m_link.send({ { "t", "log" }, { "l", level }, { "m", std::move(text) } });
    if (dropped)
        m_link.send({ { "t", "log" }, { "l", 1 }, { "m", std::to_string(dropped) + " günlük satırı atlandı" } });
}
