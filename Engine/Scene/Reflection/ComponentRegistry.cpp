#include "Scene/Reflection/ComponentRegistry.h"
#include <algorithm>
#include <mutex>

namespace ComponentRegistry {
namespace {
std::vector<ComponentInfo>& list() {
    static std::vector<ComponentInfo> entries;
    return entries;
}

void insert(ComponentInfo info) {
    auto& list = ComponentRegistry::list();
    const auto it = std::find_if(list.begin(), list.end(),
                                 [&](const ComponentInfo& c) { return c.key == info.key; });
    if (it != list.end()) *it = std::move(info);
    else list.push_back(std::move(info));
    std::stable_sort(list.begin(), list.end(),
                     [](const ComponentInfo& a, const ComponentInfo& b) { return a.order < b.order; });
}

// Yerleşik bileşenler ilk kullanımda bir kez eklenir (BuiltinComponents.cpp).
std::vector<ComponentInfo>& entries() {
    static std::once_flag once;
    std::call_once(once, [] {
        for (ComponentInfo& info : builtins()) insert(std::move(info));
    });
    return list();
}
}

void add(ComponentInfo info) {
    entries();   // yerleşikler önce: aynı anahtarı veren ekleme onların yerine geçer
    insert(std::move(info));
}

const std::vector<ComponentInfo>& all() { return entries(); }

const ComponentInfo* find(const std::string& key) {
    for (const ComponentInfo& c : entries())
        if (c.key == key) return &c;
    return nullptr;
}

const ComponentInfo* findType(entt::id_type type) {
    for (const ComponentInfo& c : entries())
        if (c.type == type) return &c;
    return nullptr;
}

} // namespace ComponentRegistry
