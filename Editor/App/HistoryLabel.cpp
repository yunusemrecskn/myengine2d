#include "Editor/App/HistoryLabel.h"
#include "Scene/Reflection/ComponentRegistry.h"
#include "nlohmann/json.hpp"
#include <algorithm>
#include <map>
#include <set>
#include <vector>

namespace HistoryLabel {

namespace {

using json = nlohmann::json;

struct Node {
    std::string name;
    json body;   // nesnenin JSON'u, çocukları olmadan
};
using Nodes = std::map<std::string, Node>;

// Ad yolu → nesne. Aynı adlı kardeşler "#2", "#3" alır (sıralarıyla).
void flatten(const json& list, const std::string& parent, Nodes& out) {
    if (!list.is_array()) return;
    for (const json& entity : list) {
        if (!entity.is_object()) continue;
        std::string name = "Nesne";
        if (const auto tag = entity.find("Tag"); tag != entity.end() && tag->is_object())
            if (const auto n = tag->find("name"); n != tag->end() && n->is_string()) name = n->get<std::string>();
        const std::string path = parent.empty() ? name : parent + "/" + name;
        std::string key = path;
        for (int n = 2; out.count(key); ++n) key = path + "#" + std::to_string(n);
        json body = entity;
        body.erase("Children");
        out[key] = { name, std::move(body) };
        if (const auto children = entity.find("Children"); children != entity.end())
            flatten(*children, key, out);
    }
}

Nodes nodesOf(const json& scene) {
    Nodes out;
    if (scene.is_object())
        if (const auto it = scene.find("entities"); it != scene.end()) flatten(*it, "", out);
    return out;
}

std::string parentOf(const std::string& key) {
    const std::size_t slash = key.rfind('/');
    return slash == std::string::npos ? std::string() : key.substr(0, slash);
}

// Atalarından biri de kümede mi? (Eklenen/silinen alt ağaç tek nesne sayılır.)
bool ancestorIn(const std::string& key, const std::set<std::string>& set) {
    for (std::string p = parentOf(key); !p.empty(); p = parentOf(p))
        if (set.count(p)) return true;
    return false;
}

std::string componentName(const std::string& key) {
    if (key == "Tag") return "Ad";
    if (key == "Groups") return "Gruplar";
    if (const ComponentInfo* info = ComponentRegistry::find(key); info && !info->name.empty()) return info->name;
    if (key == "Transform") return "Dönüşüm";
    return key;
}

// İki nesne arasında farklı olan bileşen anahtarları (eklenen ve çıkarılan dahil).
std::vector<std::string> changedKeys(const json& a, const json& b) {
    std::vector<std::string> keys;
    for (auto it = a.begin(); it != a.end(); ++it)
        if (const auto other = b.find(it.key()); other == b.end() || *other != it.value()) keys.push_back(it.key());
    for (auto it = b.begin(); it != b.end(); ++it)
        if (!a.contains(it.key())) keys.push_back(it.key());
    return keys;
}

std::string count(std::size_t n, const char* what) { return std::to_string(n) + " nesne " + what; }

} // namespace

std::string describe(const std::string& before, const std::string& after) {
    json a, b;
    try {
        a = json::parse(before);
        b = json::parse(after);
    } catch (...) {
        return "Değişiklik";
    }
    const Nodes oldNodes = nodesOf(a), newNodes = nodesOf(b);
    std::set<std::string> added, removed;
    std::vector<std::string> changed;
    for (const auto& [key, node] : newNodes) {
        const auto it = oldNodes.find(key);
        if (it == oldNodes.end()) added.insert(key);
        else if (it->second.body != node.body) changed.push_back(key);
    }
    for (const auto& [key, node] : oldNodes)
        if (!newNodes.count(key)) removed.insert(key);
    std::vector<std::string> topAdded, topRemoved;
    for (const std::string& key : added) if (!ancestorIn(key, added)) topAdded.push_back(key);
    for (const std::string& key : removed) if (!ancestorIn(key, removed)) topRemoved.push_back(key);

    if (topAdded.size() == 1 && topRemoved.size() == 1) {
        const Node& from = oldNodes.at(topRemoved[0]);
        const Node& to = newNodes.at(topAdded[0]);
        if (parentOf(topRemoved[0]) == parentOf(topAdded[0]) && from.name != to.name)
            return "Yeniden adlandırıldı: " + from.name + " → " + to.name;
        return "Taşındı: " + to.name;   // ebeveyni değişti
    }
    if (!topAdded.empty() && topRemoved.empty())
        return topAdded.size() == 1 ? "Eklendi: " + newNodes.at(topAdded[0]).name : count(topAdded.size(), "eklendi");
    if (!topRemoved.empty() && topAdded.empty())
        return topRemoved.size() == 1 ? "Silindi: " + oldNodes.at(topRemoved[0]).name : count(topRemoved.size(), "silindi");
    if (!topAdded.empty()) return "Hiyerarşi değişti";

    if (!changed.empty()) {
        const std::vector<std::string> keys = changedKeys(oldNodes.at(changed[0]).body, newNodes.at(changed[0]).body);
        if (changed.size() == 1) {
            std::string label = newNodes.at(changed[0]).name + " ·";
            for (std::size_t i = 0; i < keys.size() && i < 2; ++i) label += (i ? ", " : " ") + componentName(keys[i]);
            if (keys.size() > 2) label += " +" + std::to_string(keys.size() - 2);
            return label;
        }
        const bool sameKeys = keys.size() == 1 && std::all_of(changed.begin(), changed.end(), [&](const std::string& key) {
            return changedKeys(oldNodes.at(key).body, newNodes.at(key).body) == keys;
        });
        return sameKeys ? count(changed.size(), "· ") + componentName(keys[0]) : count(changed.size(), "değişti");
    }
    if (!a.is_object() || !b.is_object() || a.value("settings", json()) != b.value("settings", json()) ||
        a.value("name", json()) != b.value("name", json()))
        return "Sahne ayarları";
    return "Sıra değişti";
}

} // namespace HistoryLabel
