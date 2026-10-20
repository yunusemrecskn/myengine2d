#pragma once
#include "Scene/Scene.h"
#include "Scene/SceneSerializer.h"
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
//  Geri alma sahneyi SIFIRDAN kurar (yeni Scene + deserializeFromString), bu
//  yüzden entity handle'ları değişir — EditorApp seçim işaretini temizler.
// ══════════════════════════════════════════════════════════════════════════════
class EditorHistory {
public:
    static constexpr size_t MAX_STEPS = 64;

    // Yüklenen/yeni sahneyi taban al; yığınları temizle. saved: taban diskteki
    // haliyle aynı mı (kurtarma kopyası değildir).
    void reset(Scene& s, bool saved = true) {
        m_undo.clear();
        m_redo.clear();
        m_hasBase = SceneSerializer::serializeToString(s, m_current);
        m_hasSaved = saved && m_hasBase;
        if (m_hasSaved) m_saved = m_current; else m_saved.clear();
    }

    // Sahne diske yazıldı: geri al/yinele bu hale dönünce sahne kirli sayılmaz.
    void markSaved(Scene& s) {
        m_hasSaved = SceneSerializer::serializeToString(s, m_saved);
        if (!m_hasSaved) m_saved.clear();
    }
    // Geçmişin güncel adımı kaydedilmiş halle aynı mı?
    bool atSaved() const { return m_hasSaved && m_hasBase && m_current == m_saved; }

    // Sahne mevcut kayıttan FARKLIYSA yeni adım ekler. true = değişiklik vardı.
    bool push(Scene& s) {
        std::string snap;
        if (!SceneSerializer::serializeToString(s, snap)) return false;
        if (m_hasBase && snap == m_current) return false;   // dedupe

        if (m_hasBase) {
            m_undo.push_back(std::move(m_current));
            if (m_undo.size() > MAX_STEPS)
                m_undo.erase(m_undo.begin());
        }
        m_current = std::move(snap);
        m_hasBase = true;
        m_redo.clear();                                     // yeni dal → redo geçersiz
        return true;
    }

    // Varlık taşındı (C2.5): bütün anlık görüntülerdeki yollar yeni yere
    // yazılır; geri almak kırık başvuru getirmesin.
    template <class Fn> void rewriteAll(Fn&& fn) {
        for (std::string& snap : m_undo) fn(snap);
        for (std::string& snap : m_redo) fn(snap);
        if (m_hasBase) fn(m_current);
        if (m_hasSaved) fn(m_saved);
    }

    bool canUndo() const { return !m_undo.empty(); }
    bool canRedo() const { return !m_redo.empty(); }
    size_t undoDepth() const { return m_undo.size(); }
    size_t redoDepth() const { return m_redo.size(); }

    // scene işaretçisini GERİ ALINMIŞ yeni sahneyle DEĞİŞTİRİR.
    // NOT: yiginlar ancak apply BASARILI olduktan sonra guncellenir. Aksi
    // halde bozuk bir snapshot bir geri-alma adimini yutar ve redo yiginina
    // mevcut durumun kopyasini birakirdi.
    bool undo(std::shared_ptr<Scene>& scene) {
        if (!canUndo()) return false;
        std::string previous = m_current;
        if (!apply(scene, m_undo.back())) return false;
        m_undo.pop_back();
        m_redo.push_back(std::move(previous));
        return true;
    }

    bool redo(std::shared_ptr<Scene>& scene) {
        if (!canRedo()) return false;
        std::string previous = m_current;
        if (!apply(scene, m_redo.back())) return false;
        m_redo.pop_back();
        m_undo.push_back(std::move(previous));
        return true;
    }

private:
    bool apply(std::shared_ptr<Scene>& scene, const std::string& snap) {
        auto ns = std::make_shared<Scene>(scene ? scene->getName() : "Editor");
        if (!SceneSerializer::deserializeFromString(*ns, snap)) return false;
        scene = std::move(ns);
        m_current = snap;
        return true;
    }

    std::vector<std::string> m_undo, m_redo;
    std::string m_current;
    std::string m_saved;            // son kaydın anlık görüntüsü
    bool m_hasBase = false;
    bool m_hasSaved = false;
};
