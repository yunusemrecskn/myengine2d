#pragma once
#include "Editor/App/HistoryLabel.h"
#include "Scene/Scene.h"
#include "Scene/SceneSerializer.h"
#include <cstdint>
#include <ctime>
#include <memory>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  EditorHistory — Anlık görüntü (snapshot) tabanlı UNDO / REDO
//
//  YAKLAŞIM: Her kayıt, sahnenin TAMAMININ JSON metni (SceneSerializer'ın
//  bellek API'si). Komut-deseni (command pattern) yerine snapshot seçildi çünkü:
//    • Serializer zaten var → geri alma kodu ~80 satır ve HER işlemi kapsar
//      (yeni bir editör özelliği eklerken undo desteği "bedava" gelir).
//    • Sahneler küçük (tipik 10-100 KB) → 64 adım bile birkaç MB.
//    • push() içerik karşılaştırması yapar → değişiklik yoksa kayıt atılmaz
//      (aynı yere tıklamak geçmişi kirletmez).
//
//  Her adımın etiketi (Geçmiş paneli, C2.6) bir önceki anlık görüntüyle farktan
//  üretilir (HistoryLabel); düzenleme kodunun etiket vermesi gerekmez.
//
//  Geri alma sahneyi SIFIRDAN kurar (yeni Scene + deserializeFromString), bu
//  yüzden entity handle'ları değişir — EditorApp seçim işaretini temizler.
// ══════════════════════════════════════════════════════════════════════════════
class EditorHistory {
public:
    static constexpr size_t MAX_STEPS = 64;

    struct Step {
        std::string   snap;
        std::string   label;      // "Eklendi: Coin 2"
        std::time_t   time = 0;
        std::uint64_t id = 0;     // kaydedilmiş adımı işaretlemek için
    };

    // Yüklenen/yeni sahneyi taban al; yığınları temizle. saved: taban diskteki
    // haliyle aynı mı (kurtarma kopyası değildir).
    void reset(Scene& s, bool saved = true) {
        m_undo.clear();
        m_redo.clear();
        m_current = Step{};
        m_hasBase = SceneSerializer::serializeToString(s, m_current.snap);
        m_current.label = saved ? "Açılış" : "Kurtarılan kopya";
        m_current.time = std::time(nullptr);
        m_current.id = ++m_nextId;
        m_hasSaved = saved && m_hasBase;
        if (m_hasSaved) m_saved = m_current.snap; else m_saved.clear();
        m_savedId = m_hasSaved ? m_current.id : 0;
    }

    // Sahne diske yazıldı: geri al/yinele bu hale dönünce sahne kirli sayılmaz.
    void markSaved(Scene& s) {
        m_hasSaved = SceneSerializer::serializeToString(s, m_saved);
        if (!m_hasSaved) m_saved.clear();
        m_savedId = m_hasSaved && m_hasBase && m_saved == m_current.snap ? m_current.id : 0;
    }
    // Geçmişin güncel adımı kaydedilmiş halle aynı mı?
    bool atSaved() const { return m_hasSaved && m_hasBase && m_current.snap == m_saved; }

    // Sahne mevcut kayıttan FARKLIYSA yeni adım ekler. true = değişiklik vardı.
    bool push(Scene& s) {
        Step next;
        if (!SceneSerializer::serializeToString(s, next.snap)) return false;
        if (m_hasBase && next.snap == m_current.snap) return false;   // dedupe

        // Dev sahnede (stres testi) fark çıkarmak takılma yaratırdı.
        const bool small = next.snap.size() + m_current.snap.size() < 4u * 1024u * 1024u;
        next.label = !m_hasBase ? "Açılış" : small ? HistoryLabel::describe(m_current.snap, next.snap) : "Değişiklik";
        next.time = std::time(nullptr);
        next.id = ++m_nextId;
        if (m_hasBase) {
            m_undo.push_back(std::move(m_current));
            if (m_undo.size() > MAX_STEPS)
                m_undo.erase(m_undo.begin());
        }
        m_current = std::move(next);
        m_hasBase = true;
        m_redo.clear();                                     // yeni dal → redo geçersiz
        return true;
    }

    // Varlık taşındı (C2.5): bütün anlık görüntülerdeki yollar yeni yere
    // yazılır; geri almak kırık başvuru getirmesin.
    template <class Fn> void rewriteAll(Fn&& fn) {
        for (Step& step : m_undo) fn(step.snap);
        for (Step& step : m_redo) fn(step.snap);
        if (m_hasBase) fn(m_current.snap);
        if (m_hasSaved) fn(m_saved);
    }

    bool canUndo() const { return !m_undo.empty(); }
    bool canRedo() const { return !m_redo.empty(); }
    size_t undoDepth() const { return m_undo.size(); }
    size_t redoDepth() const { return m_redo.size(); }

    // Geçmiş paneli: adımlar en eskiden en yeniye; geri alınanlar sonda.
    size_t stepCount() const { return m_hasBase ? m_undo.size() + 1 + m_redo.size() : 0; }
    size_t currentStep() const { return m_undo.size(); }
    const Step& step(size_t index) const {
        if (index < m_undo.size()) return m_undo[index];
        if (index == m_undo.size()) return m_current;
        return m_redo[m_redo.size() - 1 - (index - m_undo.size() - 1)];
    }
    bool isSavedStep(size_t index) const { return m_savedId != 0 && step(index).id == m_savedId; }

    // scene işaretçisini GERİ ALINMIŞ yeni sahneyle DEĞİŞTİRİR.
    bool undo(std::shared_ptr<Scene>& scene) { return canUndo() && jump(scene, currentStep() - 1); }
    bool redo(std::shared_ptr<Scene>& scene) { return canRedo() && jump(scene, currentStep() + 1); }

    // İstenen adıma gider: aradaki adımlar tek seferde geri alınır / yinelenir.
    // NOT: yığınlar ancak hedef sahne BAŞARIYLA kurulduktan sonra döner. Aksi
    // halde bozuk bir snapshot bir geri-alma adımını yutar ve redo yığınına
    // mevcut durumun kopyasını bırakırdı.
    bool jump(std::shared_ptr<Scene>& scene, size_t index) {
        if (!m_hasBase || index >= stepCount() || index == currentStep()) return false;
        auto ns = std::make_shared<Scene>(scene ? scene->getName() : "Editor");
        if (!SceneSerializer::deserializeFromString(*ns, step(index).snap)) return false;
        while (currentStep() > index) {
            m_redo.push_back(std::move(m_current));
            m_current = std::move(m_undo.back());
            m_undo.pop_back();
        }
        while (currentStep() < index) {
            m_undo.push_back(std::move(m_current));
            m_current = std::move(m_redo.back());
            m_redo.pop_back();
        }
        scene = std::move(ns);
        return true;
    }

private:
    std::vector<Step> m_undo, m_redo;
    Step          m_current;
    std::string   m_saved;            // son kaydın anlık görüntüsü
    std::uint64_t m_savedId = 0;      // kaydedilmiş hale denk gelen adım (panel işareti)
    std::uint64_t m_nextId = 0;
    bool m_hasBase = false;
    bool m_hasSaved = false;
};
