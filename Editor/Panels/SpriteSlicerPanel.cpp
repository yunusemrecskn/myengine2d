#include "Editor/Panels/SpriteSlicerPanel.h"
#include "Editor/ImGuiBackend/ImGuiBackend.h"
#include "Editor/UI/EditorWidgets.h"
#include "Editor/UI/EditorTheme.h"
#include "Assets/AssetManager.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Scene/Components/Components.h"
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace {

glm::vec2 sheetOf(const SpriteSheet::Image& img) { return { static_cast<float>(img.width), static_cast<float>(img.height) }; }

std::string uniqueClip(const std::vector<SpriteClip>& clips, const std::string& base) {
    auto taken = [&](const std::string& n) {
        return std::any_of(clips.begin(), clips.end(), [&](const SpriteClip& c) { return c.name == n; });
    };
    if (!taken(base)) return base;
    for (int i = 2;; ++i)
        if (const std::string n = base + std::to_string(i); !taken(n)) return n;
}

} // namespace

void SpriteSlicerPanel::open(Scene& scene, const std::string& imagePath, entt::entity target) {
    m_open = m_focus = true;
    m_path = imagePath;
    m_target = target;
    m_frames.clear();
    m_lastFrame = -1;
    m_clips.clear();
    m_status.clear();
    m_image = {};
    m_empty.clear();
    if (!SpriteSheet::load(imagePath, m_image)) m_status = "Görsel okunamadı: " + imagePath;
    m_texture = AssetManager::loadTexture(imagePath);
    auto& reg = scene.getRegistry();
    const auto* anim = target != entt::null && reg.valid(target) ? reg.try_get<SpriteAnimationComponent>(target) : nullptr;
    if (anim && (anim->columns > 1 || anim->rows > 1 || !anim->clips.empty())) {
        m_grid.columns = anim->columns;
        m_grid.rows = anim->rows;
        m_grid.margin = anim->margin;
        m_grid.spacing = anim->spacing;
        m_clips = anim->clips;
    } else if (!SpriteSheet::detect(m_image, m_grid)) {
        m_grid = {};
    }
    m_mode = 0;
    m_cell = SpriteSheet::cellSize(m_grid, sheetOf(m_image));
}

bool SpriteSlicerPanel::emptyCell(int frame) {
    const int count = std::max(1, m_grid.columns) * std::max(1, m_grid.rows);
    const bool same = m_emptyFor.columns == m_grid.columns && m_emptyFor.rows == m_grid.rows &&
                      m_emptyFor.margin == m_grid.margin && m_emptyFor.spacing == m_grid.spacing;
    if (!same || static_cast<int>(m_empty.size()) != count) {
        m_emptyFor = m_grid;
        m_empty.assign(static_cast<size_t>(count), 0);
        for (int f = 0; f < count; ++f) m_empty[static_cast<size_t>(f)] = SpriteSheet::cellEmpty(m_image, m_grid, f) ? 1 : 0;
    }
    return frame >= 0 && frame < count && m_empty[static_cast<size_t>(frame)];
}

void SpriteSlicerPanel::toggleFrame(int frame, bool range) {
    if (range && m_lastFrame >= 0) {
        const int step = frame >= m_lastFrame ? 1 : -1;
        for (int f = m_lastFrame + step; f != frame + step; f += step)
            if (std::find(m_frames.begin(), m_frames.end(), f) == m_frames.end()) m_frames.push_back(f);
    } else if (const auto it = std::find(m_frames.begin(), m_frames.end(), frame); it != m_frames.end()) {
        m_frames.erase(it);
    } else {
        m_frames.push_back(frame);
    }
    m_lastFrame = frame;
}

void SpriteSlicerPanel::drawSheet(float width, float height) {
    const auto& pal = EditorTheme::pal();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    if (m_image.width <= 0 || !m_texture) {
        ImGui::TextDisabled("Görsel yok.");
        return;
    }
    const glm::vec2 sheet = sheetOf(m_image);
    const float scale = std::min({ (width - 16.f) / sheet.x, (height - 16.f) / sheet.y, 8.f });
    const ImVec2 size(sheet.x * scale, sheet.y * scale);
    const ImVec2 mn(origin.x + (width - size.x) * 0.5f, origin.y + (height - size.y) * 0.5f);
    const ImVec2 mx(mn.x + size.x, mn.y + size.y);
    // Saydamlık için damalı zemin.
    const float check = 8.f;
    for (float y = mn.y; y < mx.y; y += check)
        for (float x = mn.x; x < mx.x; x += check) {
            const bool dark = (static_cast<int>((x - mn.x) / check) + static_cast<int>((y - mn.y) / check)) % 2;
            dl->AddRectFilled(ImVec2(x, y), ImVec2(std::min(x + check, mx.x), std::min(y + check, mx.y)),
                              dark ? IM_COL32(60, 60, 66, 255) : IM_COL32(80, 80, 88, 255));
        }
    // Dokular çevrik yüklenir: görselin üstü v = 1.
    dl->AddImage((ImTextureID)ImGuiBackend::textureId(m_texture), mn, mx, ImVec2(0.f, 1.f), ImVec2(1.f, 0.f));

    ImGui::SetCursorScreenPos(mn);
    ImGui::InvisibleButton("##sheet", size);
    const bool hovered = ImGui::IsItemHovered();
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const int count = std::max(1, m_grid.columns) * std::max(1, m_grid.rows);
    const ImU32 line = EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.55f));
    for (int f = 0; f < count; ++f) {
        const glm::vec4 r = SpriteSheet::cellRect(m_grid, sheet, f);
        const ImVec2 a(mn.x + r.x * scale, mn.y + r.y * scale), b(a.x + r.z * scale, a.y + r.w * scale);
        const auto at = std::find(m_frames.begin(), m_frames.end(), f);
        const bool hot = hovered && mouse.x >= a.x && mouse.y >= a.y && mouse.x < b.x && mouse.y < b.y;
        if (emptyCell(f)) dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, 90));
        if (at != m_frames.end()) {
            dl->AddRectFilled(a, b, EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.35f)));
            char n[8];
            std::snprintf(n, sizeof(n), "%d", static_cast<int>(at - m_frames.begin()) + 1);
            dl->AddRectFilled(ImVec2(a.x + 2.f, a.y + 2.f), ImVec2(a.x + 6.f + ImGui::CalcTextSize(n).x, a.y + 4.f + ImGui::GetTextLineHeight()),
                              EditorTheme::U32(pal.accent), 3.f);
            dl->AddText(ImVec2(a.x + 4.f, a.y + 3.f), EditorTheme::U32(EditorTheme::onAccent()), n);
        }
        dl->AddRect(a, b, hot ? EditorTheme::U32(pal.accentHi) : line, 0.f, 0, hot ? 2.f : 1.f);
        if (hot) {
            ImGui::SetTooltip("Kare %d  (sütun %d, satır %d)", f, f % std::max(1, m_grid.columns) + 1,
                              f / std::max(1, m_grid.columns) + 1);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) toggleFrame(f, ImGui::GetIO().KeyShift);
        }
    }
}

bool SpriteSlicerPanel::apply(Scene& scene, glm::vec2 spawnAt, entt::entity* created) {
    auto& reg = scene.getRegistry();
    entt::entity e = m_target;
    const glm::vec2 sheet = sheetOf(m_image);
    const glm::vec2 cell = SpriteSheet::cellSize(m_grid, sheet);
    bool fresh = false;
    if (e == entt::null || !reg.valid(e)) {
        Entity ent = scene.createEntity(std::filesystem::u8path(m_path).stem().u8string());
        Hierarchy::makeNameUnique(reg, ent.getHandle());
        ent.getComponent<TransformComponent>().position = { spawnAt.x, spawnAt.y, 0.f };
        e = ent.getHandle();
        fresh = true;
        if (created) *created = e;
    }
    auto& sprite = reg.get_or_emplace<SpriteComponent>(e);
    if (sprite.texturePath != m_path || fresh) {
        sprite.texturePath = m_path;
        sprite.textureID = m_texture;
        sprite.size = cell;   // yeni görsel: bir karenin piksel boyu
    }
    auto& anim = reg.get_or_emplace<SpriteAnimationComponent>(e);
    anim.columns = std::max(1, m_grid.columns);
    anim.rows = std::max(1, m_grid.rows);
    anim.margin = m_grid.margin;
    anim.spacing = m_grid.spacing;
    anim.sheetSize = sheet;
    anim.frameCount = anim.columns * anim.rows;
    anim.clips = m_clips;
    if (!anim.findClip(anim.clip)) anim.clip = m_clips.empty() ? std::string() : m_clips.front().name;
    anim.clipIndex = 0;
    anim.currentFrame = anim.displayFrame();
    anim.frameUV(anim.currentFrame, sprite.uvOffset, sprite.uvSize);
    m_target = e;
    return true;
}

bool SpriteSlicerPanel::draw(Scene* scene, glm::vec2 spawnAt, entt::entity* created) {
    if (!m_open || !scene) return false;
    bool changed = false;
    ImGui::SetNextWindowSize(ImVec2(980.f, 620.f), ImGuiCond_FirstUseEver);
    if (m_focus) { ImGui::SetNextWindowFocus(); m_focus = false; }
    if (!ImGui::Begin("Sprite Dilimleyici", &m_open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking)) {
        ImGui::End();
        return false;
    }
    if (m_target != entt::null && !scene->getRegistry().valid(m_target)) m_target = entt::null;
    const auto& pal = EditorTheme::pal();
    const float sideW = 310.f;
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("##slicer_sheet", ImVec2(avail.x - sideW - 8.f, 0.f), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    drawSheet(ImGui::GetContentRegionAvail().x, ImGui::GetContentRegionAvail().y);
    ImGui::EndChild();
    ImGui::SameLine(0.f, 8.f);
    ImGui::BeginChild("##slicer_side", ImVec2(0.f, 0.f));
    const glm::vec2 sheet = sheetOf(m_image);
    ImGui::TextUnformatted(std::filesystem::u8path(m_path).filename().u8string().c_str());
    ImGui::TextDisabled("%d × %d px · %s", m_image.width, m_image.height,
                        m_target != entt::null ? "seçili nesneye uygulanır" : "yeni nesne kurulur");

    // ── Izgara ──
    if (EditorUI::ComponentHeader("slice_grid", EditorUI::Icon::Grid, "Izgara")) {
        static const char* const kModes[] = { "Sütun × satır", "Kare boyu" };
        if (const int m = EditorUI::Segmented("##slicemode", kModes, 2, m_mode); m >= 0) m_mode = m;
        bool regrid = false;
        if (EditorUI::BeginProperties("##sliceprops")) {
            if (m_mode == 0) {
                EditorUI::Property("Sütun × satır");
                int grid[2] = { m_grid.columns, m_grid.rows };
                if (ImGui::DragInt2("##cr", grid, 0.1f, 1, 256)) {
                    m_grid.columns = std::max(1, grid[0]);
                    m_grid.rows = std::max(1, grid[1]);
                }
            } else {
                EditorUI::Property("Kare boyu", "Bir karenin piksel boyu; sığan kadar kare.");
                regrid |= EditorUI::DragVec2("##cell", &m_cell.x, 0.25f, 1.f, 4096.f, "%.0f");
            }
            EditorUI::Property("Kenar boşluğu", "Sayfanın kenarındaki boşluk (piksel).");
            regrid |= EditorUI::DragVec2("##margin", &m_grid.margin.x, 0.25f, 0.f, 512.f, "%.0f");
            EditorUI::Property("Aralık", "Kareler arasındaki boşluk (piksel).");
            regrid |= EditorUI::DragVec2("##spacing", &m_grid.spacing.x, 0.25f, 0.f, 512.f, "%.0f");
            EditorUI::EndProperties();
        }
        if (regrid && m_mode == 1) {
            const glm::vec2 margin = m_grid.margin, spacing = m_grid.spacing;
            m_grid = SpriteSheet::fromCellSize(sheet, m_cell, margin, spacing);
        }
        if (ImGui::Button("Otomatik bul")) {
            SpriteSheet::Grid g;
            if (SpriteSheet::detect(m_image, g)) {
                m_grid = g;
                m_mode = 0;
                m_status = "Izgara bulundu: " + std::to_string(g.columns) + " × " + std::to_string(g.rows);
            } else {
                m_status = "Saydam ayraç bulunamadı; ızgarayı elle girin.";
            }
            m_frames.clear();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("Kareler arasındaki saydam şeritlerden ızgarayı tahmin eder.");
        const glm::vec2 cell = SpriteSheet::cellSize(m_grid, sheet);
        if (m_mode == 0) m_cell = cell;
        ImGui::SameLine();
        ImGui::TextDisabled("kare %.0f × %.0f px · %d kare", cell.x, cell.y, m_grid.columns * m_grid.rows);
    }

    // ── Klipler ──
    if (EditorUI::ComponentHeader("slice_clips", EditorUI::Icon::Play, "Klipler")) {
        ImGui::PushTextWrapPos(0.f);
        if (m_frames.empty()) ImGui::TextDisabled("Karelere tıklayın (Shift+tık: aralık); sıra tıklama sırasıdır.");
        else {
            std::string list;
            for (size_t i = 0; i < m_frames.size() && i < 16; ++i) list += (i ? ", " : "") + std::to_string(m_frames[i]);
            if (m_frames.size() > 16) list += ", …";
            ImGui::Text("Seçili: %s", list.c_str());
        }
        ImGui::PopTextWrapPos();
        if (EditorUI::BeginProperties("##clipnew")) {
            EditorUI::Property("Ad");
            ImGui::InputText("##clipname", m_clipName, sizeof(m_clipName));
            EditorUI::Property("Hız");
            ImGui::DragFloat("##clipfps", &m_fps, 0.25f, 0.f, 60.f, "%.0f kare/sn");
            EditorUI::Property("Döngü");
            ImGui::Checkbox("##cliploop", &m_loop);
            EditorUI::EndProperties();
        }
        ImGui::BeginDisabled(m_frames.empty() || !m_clipName[0]);
        if (ImGui::Button("Seçili kareleri klip yap")) {
            SpriteClip clip{ m_clipName, m_frames, m_fps, m_loop };
            const auto it = std::find_if(m_clips.begin(), m_clips.end(), [&](const SpriteClip& c) { return c.name == clip.name; });
            if (it != m_clips.end()) *it = clip;   // aynı ad: güncellenir
            else m_clips.push_back(clip);
            m_frames.clear();
            m_lastFrame = -1;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Her satırı klip yap")) {
            for (auto& [name, frames] : SpriteSheet::rowClips(m_image, m_grid))
                m_clips.push_back({ uniqueClip(m_clips, name), frames, m_fps, m_loop });
        }
        int remove = -1;
        for (size_t i = 0; i < m_clips.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            char label[96];
            std::snprintf(label, sizeof(label), "%s  (%zu kare, %.0f/sn)", m_clips[i].name.c_str(), m_clips[i].frames.size(), m_clips[i].fps);
            if (ImGui::Selectable(label, false, ImGuiSelectableFlags_AllowOverlap, ImVec2(ImGui::GetContentRegionAvail().x - 28.f, 0.f))) {
                // Klibi düzenlemek için seçime al.
                m_frames = m_clips[i].frames;
                std::snprintf(m_clipName, sizeof(m_clipName), "%s", m_clips[i].name.c_str());
                m_fps = m_clips[i].fps;
                m_loop = m_clips[i].loop;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("×")) remove = static_cast<int>(i);
            ImGui::PopID();
        }
        if (remove >= 0) m_clips.erase(m_clips.begin() + remove);
    }

    // ── Önizleme: seçim ya da ilk klip kendi hızıyla döner ──
    const std::vector<int>& show = !m_frames.empty() ? m_frames : (!m_clips.empty() ? m_clips.front().frames : m_frames);
    const float fps = !m_frames.empty() ? m_fps : (!m_clips.empty() ? m_clips.front().fps : m_fps);
    if (!show.empty() && m_texture && m_image.width > 0) {
        const size_t i = fps > 0.f ? static_cast<size_t>(ImGui::GetTime() * fps) % show.size() : 0;
        const glm::vec4 r = SpriteSheet::cellRect(m_grid, sheet, show[i]);
        const float s = std::min(96.f / std::max(r.z, r.w), 6.f);
        ImGui::TextDisabled("Önizleme");
        ImGui::Image((ImTextureID)ImGuiBackend::textureId(m_texture), ImVec2(r.z * s, r.w * s),
                     ImVec2(r.x / sheet.x, 1.f - r.y / sheet.y), ImVec2((r.x + r.z) / sheet.x, 1.f - (r.y + r.w) / sheet.y));
    }
    if (!m_status.empty()) {
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextColored(pal.textDim, "%s", m_status.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Button, pal.accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accentHi);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal.accentLo);
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::onAccent());
    if (ImGui::Button("Uygula", ImVec2(120.f, 0.f)) && m_image.width > 0) {
        changed = apply(*scene, spawnAt, created);
        m_status = "Uygulandı: " + std::to_string(m_grid.columns) + " × " + std::to_string(m_grid.rows) + ", " +
                   std::to_string(m_clips.size()) + " klip.";
    }
    ImGui::PopStyleColor(4);
    ImGui::SameLine();
    if (ImGui::Button("Kapat", ImVec2(100.f, 0.f))) m_open = false;
    ImGui::EndChild();
    ImGui::End();
    return changed;
}
