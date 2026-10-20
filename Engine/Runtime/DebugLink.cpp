#include "Runtime/DebugLink.h"

bool DebugLink::send(const nlohmann::json& message) {
    if (!connected()) return false;
    const std::string line = message.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    if (queued() + line.size() + 1 > kMaxQueue) return false;
    m_outbox += line;
    m_outbox += '\n';
    return true;
}

void DebugLink::flush() {
    while (connected() && m_sent < m_outbox.size()) {
        const long n = m_socket.send(m_outbox.data() + m_sent, m_outbox.size() - m_sent);
        if (n < 0) {
            close();
            return;
        }
        if (n == 0) break;   // soket tamponu dolu: sonraki karede
        m_sent += static_cast<std::size_t>(n);
    }
    if (m_sent == m_outbox.size()) {
        m_outbox.clear();
        m_sent = 0;
    } else if (m_sent > 64u * 1024u) {
        m_outbox.erase(0, m_sent);
        m_sent = 0;
    }
}

bool DebugLink::poll(std::vector<nlohmann::json>& out) {
    if (!connected()) return false;
    char buffer[16384];
    bool closed = false;
    for (;;) {
        const long n = m_socket.receive(buffer, sizeof(buffer));
        if (n < 0) {
            closed = true;   // önce gelmiş satırlar yine okunur (oyunun son günlükleri)
            break;
        }
        if (n == 0) break;
        m_inbox.append(buffer, static_cast<std::size_t>(n));
        if (m_inbox.size() > kMaxQueue) {   // satırsız çöp: kanal bozuk
            close();
            return false;
        }
    }
    std::size_t start = 0;
    for (std::size_t end; (end = m_inbox.find('\n', start)) != std::string::npos; start = end + 1) {
        nlohmann::json message = nlohmann::json::parse(m_inbox.begin() + static_cast<long>(start),
                                                       m_inbox.begin() + static_cast<long>(end), nullptr, false);
        if (message.is_object()) out.push_back(std::move(message));
    }
    m_inbox.erase(0, start);
    if (closed) close();
    return connected();
}

void DebugLink::close() {
    m_socket.close();
    m_outbox.clear();
    m_sent = 0;
    m_inbox.clear();
}
