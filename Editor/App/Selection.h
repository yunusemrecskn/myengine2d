#pragma once
#include <entt/entt.hpp>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Selection — editörde çoklu seçim (C2.1)
//
//  Birincil seçim (EditorApp::m_selected) Inspector'ın ve gizmo'nun nesnesidir;
//  diğer kod onu tek başına değiştirmeye devam eder. sync her karede listeyi
//  ona uydurur: listede olmayan bir nesne birincil yapıldıysa seçim tekli
//  olur, birincil boşaldıysa seçim temizlenir. Ctrl/⌘/Shift ile ekleme
//  toggle/add ile, kutu ve aralık seçimi set ile yapılır.
// ══════════════════════════════════════════════════════════════════════════════
class Selection {
public:
    void sync(entt::entity& primary, const entt::registry& reg);
    bool contains(entt::entity e) const;
    // Seçiliyse çıkarır (birincilse sonuncusu birincil olur), değilse ekler ve birincil yapar.
    void toggle(entt::entity& primary, entt::entity e);
    void add(entt::entity& primary, entt::entity e);
    // Listeyi değiştirir; birincil listedeyse kalır, değilse sonuncusu olur.
    void set(entt::entity& primary, const std::vector<entt::entity>& items);
    void clear(entt::entity& primary);

    const std::vector<entt::entity>& items() const { return m_items; }
    std::size_t size() const { return m_items.size(); }
    bool multiple() const { return m_items.size() > 1; }
    // Seçilenlerden ataları seçili olmayanlar (taşı/sil/çoğalt bir kez uygulansın).
    std::vector<entt::entity> roots(const entt::registry& reg) const;

private:
    std::vector<entt::entity> m_items;
    entt::entity m_last = entt::null;   // son bilinen birincil (silindi mi, boşaltıldı mı?)
    const entt::registry* m_registry = nullptr;
};
