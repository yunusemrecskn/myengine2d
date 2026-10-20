#pragma once
#include "Platform/Socket.h"
#include "nlohmann/json.hpp"
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  DebugLink — hata ayıklama kanalının mesaj çerçevesi (C2.8)
//
//  Her mesaj tek satırlık bir JSON nesnesidir ("t" alanı türüdür). Gönderilen
//  mesajlar kuyruğa girer ve flush ile soket aldıkça yazılır; okunan baytlar
//  satır tamamlanınca mesaja dönüşür. Hiçbir çağrı beklemez. Kuyruk sınırı
//  aşılırsa (karşı uç okumuyor) yeni mesajlar atılır: oyun asla tıkanmaz.
// ══════════════════════════════════════════════════════════════════════════════
class DebugLink {
public:
    DebugLink() = default;
    explicit DebugLink(LocalSocket socket) : m_socket(std::move(socket)) {}

    bool connected() const { return m_socket.valid(); }
    // false: kuyruk dolu, mesaj atıldı.
    bool send(const nlohmann::json& message);
    // Kuyruğu soket aldığı kadar yazar.
    void flush();
    // Gelen mesajları out'a ekler; bağlantı koptuysa false (soket kapanır).
    bool poll(std::vector<nlohmann::json>& out);
    void close();
    std::size_t queued() const { return m_outbox.size() - m_sent; }

    static constexpr std::size_t kMaxQueue = 4u * 1024u * 1024u;

private:
    LocalSocket m_socket;
    std::string m_outbox;      // gönderilecek baytlar
    std::size_t m_sent = 0;    // m_outbox'ın gönderilmiş başı
    std::string m_inbox;       // tamamlanmamış satır
};
