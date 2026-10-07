#pragma once
#include <atomic>
#include <mutex>
#include <string>
#include <thread>

// ══════════════════════════════════════════════════════════════════════════════
//  UpdateChecker — yeni MyEngine sürümü var mı? (arka planda, sessiz)
//
//  Yayın sayfasının JSON'unu (GitHub "releases/latest" biçimi: tag_name,
//  html_url, body) bir kez indirir ve sürümü bu derlemeyle karşılaştırır.
//  Ağ yoksa, adres erişilemezse ya da yanıt bozuksa hiçbir şey göstermez;
//  editörü asla bekletmez. Güncelleme elle yapılır: kullanıcı yeni sürümü
//  indirip uygulamayı değiştirir — projeler uygulamanın dışında durduğu için
//  etkilenmez.
//
//  Adres derlemede verilir (CMake: MYENGINE_UPDATE_URL); boşsa denetim kapalı.
// ══════════════════════════════════════════════════════════════════════════════
class UpdateChecker {
public:
    ~UpdateChecker();

    // Denetimi arka planda başlatır (zaten sürüyorsa yok sayılır).
    void start();
    // Ana iş parçacığında her kare: biten denetimin sonucunu alır.
    void poll();

    static const char* url();      // boşsa denetim kapalı
    bool enabled() const { return url()[0] != '\0'; }
    bool running() const { return m_running; }
    bool available() const { return !m_latest.empty(); }
    const std::string& latestVersion() const { return m_latest; }
    const std::string& releasePage() const { return m_page; }
    const std::string& notes() const { return m_notes; }
    // Önceki denetimden bilinen sonuç (çevrimdışı açılışta da gösterilsin).
    void setKnown(const std::string& version, const std::string& page);

    // Yanıtı çözümler (test için ayrı): yeni sürüm varsa true.
    static bool parse(const std::string& json, const std::string& currentVersion,
                      std::string& latest, std::string& page, std::string& notes);

private:
    std::thread       m_thread;
    std::atomic<bool> m_done{ false };
    bool              m_running = false;
    std::mutex        m_mutex;
    std::string       m_response;
    int               m_exitCode = -1;
    std::string       m_latest, m_page, m_notes;
};
