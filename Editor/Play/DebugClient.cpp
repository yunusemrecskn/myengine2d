#include "Editor/Play/DebugClient.h"
#include <unordered_map>

using json = nlohmann::json;

bool DebugClient::listen() {
    return m_listener.valid() || m_listener.listen(0);
}

void DebugClient::update() {
    if (LocalSocket incoming = m_listener.accept(); incoming.valid()) {
        // Yeni oyun oturumu: önceki bağlantı ve durum bırakılır.
        m_link = DebugLink(std::move(incoming));
        pid = 0;
        title.clear();
        sceneName.clear();
        items.clear();
        watched = -1;
        watchedJson = json();
        watchedGone = false;
        perf = Perf{};
        paused = false;
        lastSetError.clear();
        everConnected = true;
    }
    if (!m_link.connected()) return;
    std::vector<json> messages;
    m_link.poll(messages);
    for (const json& message : messages) {
        try {
            handle(message);
        } catch (const std::exception&) {
            // Beklenmedik biçimli mesaj atlanır; kanal açık kalır.
        }
    }
    m_link.flush();
}

void DebugClient::watch(long long id) {
    watched = id;
    watchedJson = json();
    watchedGone = false;
    m_link.send({ { "t", "watch" }, { "id", id } });
}

void DebugClient::set(long long id, const std::string& component, const json& value) {
    m_link.send({ { "t", "set" }, { "id", id }, { "component", component }, { "value", value } });
}

void DebugClient::pause(bool on) {
    paused = on;
    m_link.send({ { "t", "pause" }, { "on", on } });
}

void DebugClient::requestTree() { m_link.send({ { "t", "tree" } }); }

void DebugClient::handle(const json& message) {
    const std::string type = message.value("t", std::string());
    if (type == "hello") {
        pid = message.value("pid", 0LL);
        title = message.value("title", std::string());
    } else if (type == "tree") {
        sceneName = message.value("scene", std::string());
        items.clear();
        std::unordered_map<long long, int> depth;
        for (const json& row : message.value("items", json::array())) {
            if (!row.is_array() || row.size() < 4) continue;
            Item item;
            item.id = row[0].get<long long>();
            item.parent = row[1].get<long long>();
            item.name = row[2].is_string() ? row[2].get<std::string>() : std::string();
            const int flags = row[3].get<int>();
            item.enabled = (flags & 1) != 0;
            item.visible = (flags & 2) != 0;
            const auto it = depth.find(item.parent);
            item.depth = it == depth.end() ? 0 : it->second + 1;
            depth[item.id] = item.depth;
            items.push_back(std::move(item));
        }
    } else if (type == "entity") {
        if (message.value("id", -1LL) != watched) return;   // eski izleme
        watchedGone = message.value("gone", false);
        watchedJson = watchedGone ? json() : message.value("json", json::object());
    } else if (type == "perf") {
        perf.fps = message.value("fps", 0.f);
        perf.ms = message.value("ms", 0.f);
        perf.draws = message.value("draws", 0);
        perf.entities = message.value("entities", 0);
        perf.systems.clear();
        for (const json& row : message.value("systems", json::array()))
            if (row.is_array() && row.size() == 2 && row[0].is_string() && row[1].is_number())
                perf.systems.emplace_back(row[0].get<std::string>(), row[1].get<float>());
    } else if (type == "log") {
        if (onLog) onLog(message.value("l", 0), message.value("m", std::string()));
    } else if (type == "setResult") {
        lastSetError = message.value("ok", false) ? std::string()
                                                  : message.value("component", std::string()) + ": " +
                                                        message.value("error", std::string());
    }
}
