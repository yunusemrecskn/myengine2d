#include "Editor/App/Selection.h"
#include "Scene/Hierarchy.h"
#include <algorithm>

void Selection::sync(entt::entity& primary, const entt::registry& reg) {
    if (&reg != m_registry) {   // başka sahne (Oynat/Durdur, sahne değişti): eski numaralar geçersiz
        m_items.clear();
        m_last = entt::null;
        m_registry = &reg;
    }
    m_items.erase(std::remove_if(m_items.begin(), m_items.end(), [&](entt::entity e) { return !reg.valid(e); }),
                  m_items.end());
    if (primary != entt::null && !reg.valid(primary)) primary = entt::null;
    if (primary == entt::null) {
        // Birincil silindiyse kalanlardan biri birincil olur; elle boşaltıldıysa seçim temizlenir.
        const bool destroyed = m_last != entt::null && !reg.valid(m_last);
        if (destroyed && !m_items.empty()) primary = m_items.back();
        else m_items.clear();
        m_last = primary;
        return;
    }
    if (!contains(primary)) m_items.assign(1, primary);
    m_last = primary;
}

bool Selection::contains(entt::entity e) const {
    return e != entt::null && std::find(m_items.begin(), m_items.end(), e) != m_items.end();
}

void Selection::toggle(entt::entity& primary, entt::entity e) {
    if (e == entt::null) return;
    if (contains(e)) {
        m_items.erase(std::remove(m_items.begin(), m_items.end(), e), m_items.end());
        if (primary == e) primary = m_items.empty() ? entt::null : m_items.back();
        m_last = primary;
        return;
    }
    add(primary, e);
}

void Selection::add(entt::entity& primary, entt::entity e) {
    if (e == entt::null) return;
    if (primary != entt::null && !contains(primary)) m_items.assign(1, primary);
    if (!contains(e)) m_items.push_back(e);
    primary = m_last = e;
}

void Selection::set(entt::entity& primary, const std::vector<entt::entity>& items) {
    m_items.clear();
    for (const entt::entity e : items)
        if (e != entt::null && !contains(e)) m_items.push_back(e);
    if (!contains(primary)) primary = m_items.empty() ? entt::null : m_items.back();
    m_last = primary;
}

void Selection::clear(entt::entity& primary) {
    m_items.clear();
    primary = m_last = entt::null;
}

std::vector<entt::entity> Selection::roots(const entt::registry& reg) const {
    std::vector<entt::entity> out;
    for (const entt::entity e : m_items) {
        if (!reg.valid(e)) continue;
        bool covered = false;
        for (entt::entity p = Hierarchy::parent(reg, e); p != entt::null && !covered; p = Hierarchy::parent(reg, p))
            covered = contains(p);
        if (!covered) out.push_back(e);
    }
    return out;
}
