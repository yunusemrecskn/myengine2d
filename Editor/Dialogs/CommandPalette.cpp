#include "Editor/App/EditorApp.h"
#include "Editor/ImGuiBackend/ImGuiBackend.h"
#include "Editor/Tools/CodeCompletion.h"
#include "Editor/Content/AssetTypes.h"
#include "Editor/Content/ScriptTemplates.h"
#include "Platform/InputMap.h"
#include "Renderer/ShaderLibrary.h"
#include <chrono>
#include "Editor/Tools/NativeFileDialog.h"
#include "Editor/Content/EntityTemplates.h"
#include "Editor/UI/EditorAnim.h"
#include "Editor/UI/EditorTheme.h"
#include "Editor/UI/CodeTheme.h"
#include "Scene/Scene.h"
#include "Runtime/SceneManager.h"
#include "Scene/SceneSerializer.h"
#include "Scene/Hierarchy.h"
#include "Scene/Components/Components.h"
#include "Renderer/Renderer2D.h"
#include "SceneRender/DebugDraw.h"
#include "Renderer/Font.h"
#include "Platform/Input.h"
#include "Core/Log.h"
#include "Runtime/RuntimeScene.h"
#include "Audio/AudioEngine.h"
#include "Scene/ProjectSettings.h"
#include "Scene/GameData.h"
#include "SceneRender/SceneRenderer.h"
#include "Scene/Import/TiledImporter.h"
#include "Assets/AssetManager.h"
#include "Platform/PlatformPaths.h"
#include "Core/FileUtil.h"
#include "Core/Localization.h"
#include "Platform/Process.h"
#include "Systems/ParticleSystem.h"
#include "Systems/UISystem.h"
#include "Editor/UI/EditorWidgets.h"
#include "Gameplay/ScriptModule.h"
#include "Editor/Tools/ScriptBuilder.h"
#include "Gameplay/ScriptRegistry.h"
#include "Editor/Tools/GameExporter.h"
#include "nlohmann/json.hpp"
#include <imgui.h>
#include <imgui_internal.h>   // DockBuilder API
#include <imgui_impl_sdl2.h>
#include <SDL2/SDL.h>
#include "RHI/GraphicsDevice.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cstring>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <system_error>
#include <unordered_map>
#include <fstream>
#include <limits>
#include <iterator>
#include <utility>
#include <vector>
#include "Editor/App/EditorAppInternal.h"
#include "Editor/Viewport/Picking.h"

// ════════════════════════════════════════════════════════════════════════════
//  EditorApp — Hızlı Komut paleti (eylem kaydından).
//  (Faz B10c: EditorApp.cpp alanlarına bölündü; sınıf Editor/App/EditorApp.h.)
// ════════════════════════════════════════════════════════════════════════════
using namespace EditorAppInternal;
using namespace Picking;

// ════════════════════════════════════════════════════════════════════════════
//  HIZLI KOMUT — modern uygulamalardaki Ctrl/⌘+K iş akışı
//  Menülerde yol aramadan tüm önemli eylemler yazılarak bulunabilir.
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawCommandPalette() {
    if (m_openCommandPalette) {
        m_commandFilter[0] = '\0';
        m_commandSelection = 0;
        ImGui::OpenPopup("Hızlı Komut");
        m_openCommandPalette = false;
    }

    ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float popupWidth = std::min(580.f, viewport->WorkSize.x - 32.f);
    const float popupHeight = std::min(430.f, viewport->WorkSize.y - 32.f);
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.38f));
    ImGui::SetNextWindowSize(ImVec2(popupWidth, popupHeight),
                             ImGuiCond_Appearing);
    // Başlıktaki kapatma düğmesi (open=false olunca ImGui pencereyi kapatır).
    bool open = true;
    if (!ImGui::BeginPopupModal("Hızlı Komut", &open,
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings))
        return;

    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1.f);
    const bool changed = ImGui::InputTextWithHint(
        "##command_search", "Bir komut ara... (örn. FPS, proje, kaydet)",
        m_commandFilter, sizeof(m_commandFilter));
    if (changed) m_commandSelection = 0;

    auto folded = [](const std::string& value) {
        std::string result = value;
        std::transform(result.begin(), result.end(), result.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return result;
    };
    // Komutlar eylem kaydından (Editor/App/EditorAppActions.cpp).
    const std::string needle = folded(m_commandFilter);
    std::vector<const EditorAction*> matches;
    for (const EditorAction& action : m_actions.all()) {
        if (!action.inPalette) continue;
        const std::string haystack = folded(action.title) + " " + folded(action.keywords);
        if (needle.empty() || haystack.find(needle) != std::string::npos)
            matches.push_back(&action);
    }

    if (!matches.empty()) {
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, false))
            m_commandSelection = std::min(m_commandSelection + 1,
                                           static_cast<int>(matches.size()) - 1);
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, false))
            m_commandSelection = std::max(m_commandSelection - 1, 0);
    } else {
        m_commandSelection = 0;
    }

    ImGui::Spacing();
    ImGui::BeginChild("##command_results", ImVec2(0.f, -34.f), false);
    std::string execute;
    for (int row = 0; row < static_cast<int>(matches.size()); ++row) {
        const EditorAction& action = *matches[static_cast<std::size_t>(row)];
        const bool enabled = m_actions.enabled(action);
        ImGui::PushID(action.id.c_str());
        if (!enabled) ImGui::BeginDisabled();
        if (EditorUI::RowSelectable("##command", action.title.c_str(),
                                    row == m_commandSelection, &action.iconId))
            execute = action.id;
        if (ImGui::IsItemHovered()) m_commandSelection = row;
        EditorUI::RowTrailingText(m_actions.shortcutText(action.id).c_str());
        if (!enabled) ImGui::EndDisabled();
        ImGui::PopID();
    }
    if (matches.empty()) {
        ImGui::Spacing();
        ImGui::TextDisabled("Eşleşen komut yok.");
    }
    ImGui::EndChild();

    if (!matches.empty() && ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
        const EditorAction& action = *matches[static_cast<std::size_t>(m_commandSelection)];
        if (m_actions.enabled(action)) execute = action.id;
    }
    ImGui::TextDisabled("↑↓ seç  •  Enter çalıştır  •  Esc kapat");

    // Esc paleti kapatır (altta yazdığı gibi); arama kutusu Esc'yi yutsa da
    // tuşun bu karedeki basılışı okunur.
    if (!execute.empty() || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();

    // Popup kapandıktan sonra: eylem yeni bir popup açabilir (Farklı kaydet).
    if (!execute.empty()) m_actions.run(execute);
}
