#include "Scene/Reflection/ComponentRegistry.h"
#include <algorithm>

namespace ComponentRegistry {
namespace {
std::vector<ComponentInfo>& entries() {
    static std::vector<ComponentInfo> list;
    return list;
}
}

void add(ComponentInfo info) {
    auto& list = entries();
    const auto it = std::find_if(list.begin(), list.end(),
                                 [&](const ComponentInfo& c) { return c.key == info.key; });
    if (it != list.end()) *it = std::move(info);
    else list.push_back(std::move(info));
    std::stable_sort(list.begin(), list.end(),
                     [](const ComponentInfo& a, const ComponentInfo& b) { return a.order < b.order; });
}

const std::vector<ComponentInfo>& all() { return entries(); }

const ComponentInfo* find(const std::string& key) {
    for (const ComponentInfo& c : entries())
        if (c.key == key) return &c;
    return nullptr;
}

} // namespace ComponentRegistry
