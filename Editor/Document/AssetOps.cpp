#include "Editor/App/EditorApp.h"
#include "Core/FileUtil.h"
#include "Scene/SceneSerializer.h"
#include <filesystem>
#include <unordered_set>
#include <utility>
#include "Editor/App/EditorAppInternal.h"

// ════════════════════════════════════════════════════════════════════════════
//  EditorApp — varlık işlemleri (C2.5): Proje panelinde yeniden adlandırılan,
//  taşınan ya da silinen dosyanın açık sahnelere, geri alma geçmişine ve kod
//  editörüne yansıması. Diskteki işi AssetRefactor yapar.
// ════════════════════════════════════════════════════════════════════════════
using namespace EditorAppInternal;

namespace {
// path, target'ın kendisi ya da (klasörse) içinde mi?
bool isUnder(const std::string& path, const std::filesystem::path& target) {
    if (path.empty()) return false;
    std::error_code ec;
    const auto canonicalPath = std::filesystem::weakly_canonical(std::filesystem::u8path(path), ec);
    const auto canonicalTarget = std::filesystem::weakly_canonical(target, ec);
    return FileUtil::isInside(canonicalPath, canonicalTarget);
}
} // namespace

bool EditorApp::canModifyAsset(const std::filesystem::path& path, bool deleting, std::string& reason) {
    if (m_playing) {
        reason = "Oyun çalışırken dosyalar taşınamaz ya da silinemez; önce durdurun.";
        return false;
    }
    if (!deleting) return true;
    bool sceneOpen = isUnder(m_scenePath, path);
    for (std::size_t i = 0; i < m_tabs.size(); ++i)
        if (static_cast<int>(i) != m_activeTab && isUnder(m_tabs[i].path, path)) sceneOpen = true;
    if (sceneOpen) {
        reason = "Bu dosya bir sahne sekmesinde açık; önce sekmeyi kapatın.";
        return false;
    }
    if (m_code.anyDirtyWhere([&](const std::string& p) { return isUnder(p, path); })) {
        reason = "Kod editöründe kaydedilmemiş değişikliği var; önce kaydedin ya da kapatın.";
        return false;
    }
    return true;
}

void EditorApp::afterAssetMove(const AssetRefactor::Move& move, const AssetRefactor::Result& result,
                               bool referencesUpdated) {
    namespace fs = std::filesystem;
    const fs::path root(m_projectRoot);
    // Mutlak yolun yeni yeri (yan dosyalar dahil); taşınmadıysa boş.
    const auto remapPath = [&](const std::string& path) -> std::string {
        if (path.empty()) return {};
        const std::string rel = relativeToProject(path);
        for (const auto& [from, to] : result.moved) {
            const AssetRefactor::Move m{ from, to, from == move.from && move.directory };
            if (const std::string now = AssetRefactor::remap(rel, m); !now.empty())
                return (root / fs::u8path(now)).string();
        }
        return {};
    };
    const auto rewrite = [&](std::string& text) {
        return referencesUpdated ? AssetRefactor::rewrite(text, move) : 0;
    };
    // Sahne yeni yoluna geçer; başvurular diskte güncellendiyse bellekteki sahne
    // ve bütün geçmişi de güncellenir (kirli/temiz durumu değişmez: disk de aynı
    // değişikliği aldı). İçerik değiştiyse true (nesne tanıtıcıları yenilendi).
    const auto patchScene = [&](std::shared_ptr<Scene>& scene, EditorHistory& history, std::string& path) {
        const std::string oldPath = path;
        if (const std::string now = remapPath(path); !now.empty()) {
            path = now;
            std::error_code ec;
            if (const fs::path autosave = autosavePath(oldPath); !autosave.empty()) fs::remove(autosave, ec);
        }
        if (!referencesUpdated || !scene) return false;
        history.rewriteAll(rewrite);
        std::string json;
        if (!SceneSerializer::serializeToString(*scene, json) || rewrite(json) == 0) return false;
        auto replaced = std::make_shared<Scene>(scene->getName());
        if (!SceneSerializer::deserializeFromString(*replaced, json)) return false;
        scene = std::move(replaced);
        return true;
    };

    m_animation.endPreview(m_editScene.get());
    if (patchScene(m_editScene, m_history, m_scenePath)) {
        m_animation.reset();
        m_selection.clear(m_selected);
    }
    for (std::size_t i = 0; i < m_tabs.size(); ++i) {
        if (static_cast<int>(i) == m_activeTab) continue;   // etkin sekme üyelerde
        SceneTab& t = m_tabs[i];
        if (patchScene(t.scene, t.history, t.path)) t.selection.clear(t.selected);
    }

    std::unordered_set<std::string> rewritten(result.rewritten.begin(), result.rewritten.end());
    m_code.applyAssetMove(remapPath, rewrite,
                          [&](const std::string& p) { return rewritten.count(relativeToProject(p)) != 0; });
    m_sceneListDirty = true;   // sahne listesi ve başlangıç sahnesi (project.json)
}

void EditorApp::afterAssetDelete(const std::filesystem::path& path) {
    // Kaydedilmemiş belge varsa silme başlamazdı (canModifyAsset); kalanlar temiz.
    m_code.closeWhere([&](const std::string& p) { return isUnder(p, path); });
    m_sceneListDirty = true;
}
