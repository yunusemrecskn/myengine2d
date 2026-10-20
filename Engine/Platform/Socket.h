#pragma once
#include <cstddef>
#include <cstdint>

// ══════════════════════════════════════════════════════════════════════════════
//  LocalSocket — yalnız bu bilgisayar içi (127.0.0.1) TCP (C2.8)
//
//  Editör ile ayrı pencerede çalışan oyun arasındaki hata ayıklama kanalı.
//  Dinleyici yalnız geri döngü adresine bağlanır: ağdan erişilemez. Bağlantı
//  kurulduktan sonra engellemesizdir; send/receive hiç beklemez (kare döngüsü
//  içinde çağrılır). Mesaj çerçevesi DebugLink'tedir.
// ══════════════════════════════════════════════════════════════════════════════
class LocalSocket {
public:
    LocalSocket() = default;
    ~LocalSocket();
    LocalSocket(LocalSocket&& other) noexcept;
    LocalSocket& operator=(LocalSocket&& other) noexcept;
    LocalSocket(const LocalSocket&) = delete;
    LocalSocket& operator=(const LocalSocket&) = delete;

    // 127.0.0.1:port'ta dinler; port 0 ise sistem boş bir port seçer (port()).
    bool listen(int port = 0);
    // Bekleyen bağlantıyı alır; yoksa geçersiz soket döner (beklemez).
    LocalSocket accept();
    // 127.0.0.1:port'a bağlanır (yerel bağlantı anında kurulur ya da reddedilir).
    bool connect(int port);

    bool valid() const { return m_handle != kInvalid; }
    int  port() const { return m_port; }
    // Gönderilen bayt (tampon doluysa 0 ya da eksik); -1 = bağlantı koptu.
    long send(const char* data, std::size_t size);
    // Okunan bayt; 0 = şimdilik veri yok; -1 = bağlantı kapandı.
    long receive(char* buffer, std::size_t size);
    void close();

private:
    static constexpr std::intptr_t kInvalid = -1;
    explicit LocalSocket(std::intptr_t handle) : m_handle(handle) {}
    std::intptr_t m_handle = kInvalid;
    int m_port = 0;
};
