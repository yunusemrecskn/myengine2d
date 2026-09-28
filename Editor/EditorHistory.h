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

    // Yüklenen/yeni sahneyi taban al; yığınları temizle.
    void reset(Scene& s) {
        m_undo.clear();
        m_redo.clear();
        m_hasBase = SceneSerializer::serializeToString(s, m_current);
    }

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
    bool m_hasBase = false;
};
