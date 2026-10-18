#pragma once
#include <functional>
#include <utility>

// ══════════════════════════════════════════════════════════════════════════════
//  SessionScope — bir modülün oyun oturumu boyunca değişen durumunun geri
//  yüklemesi (Faz B9b)
//
//  Oturuma ait durumu olan her modül (rastgele üreteç, GameData, girdi, dil,
//  ses, sahne yığını) bir beginSession() verir: güncel durumu saklar, oturumun
//  başlangıç durumunu kurar ve bu nesneyi döndürür. Nesne yıkılınca (ya da
//  end() çağrılınca) saklanan durum geri gelir. Runtime/GameSession bunları
//  sırayla kurar ve ters sırayla bitirir.
//
//  Modüller durumlarını kendi .cpp'lerinde tutmaya devam eder: oturum
//  değiştirmek sık çağrılan koda (Random::range, Input::isActionPressed)
//  dolaylılık eklemez.
// ══════════════════════════════════════════════════════════════════════════════
class SessionScope {
public:
    SessionScope() = default;
    explicit SessionScope(std::function<void()> restore) : m_restore(std::move(restore)) {}
    SessionScope(SessionScope&& other) noexcept : m_restore(std::exchange(other.m_restore, nullptr)) {}
    SessionScope& operator=(SessionScope&& other) noexcept {
        if (this != &other) {
            end();
            m_restore = std::exchange(other.m_restore, nullptr);
        }
        return *this;
    }
    SessionScope(const SessionScope&) = delete;
    SessionScope& operator=(const SessionScope&) = delete;
    ~SessionScope() { end(); }

    // Saklanan durumu geri yükler (bir kez).
    void end() {
        if (auto restore = std::exchange(m_restore, nullptr)) restore();
    }

private:
    std::function<void()> m_restore;
};
