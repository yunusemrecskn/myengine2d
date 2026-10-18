#include "Editor/ImGuiBackend/ImGuiBackend.h"
#include "Editor/Panels/TilePalettePanel.h"
#include "Editor/UI/EditorWidgets.h"
#include "Editor/UI/EditorTheme.h"
#include "RHI/GraphicsDevice.h"
#include "Scene/Scene.h"
#include "Scene/Components/Components.h"
#include <imgui.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {

// Karonun palet görselindeki UV'si. stbi flip-on-load: widget'ın üstünde
// görselin üstü görünsün diye V ekseni ters verilir (yüksek v = görsel üst).
void tileUV(const TilemapComponent& tm, int gid, ImVec2& uv0, ImVec2& uv1) {
    const int cols = std::max(1, tm.tilesetColumns);
    const int rows = std::max(1, tm.tilesetRows);
    const int i = std::max(0, gid - 1);
    const int pr = i / cols, pc = i % cols;
    uv0 = ImVec2(pc / (float)cols, (rows - pr) / (float)rows);
    uv1 = ImVec2(uv0.x + 1.f / cols, (rows - 1 - pr) / (float)rows);
}

// Maskenin 3x3 deseni: ortası hücrenin kendisi, çevresi terrain olan komşular.
void drawMaskPattern(ImDrawList* dl, ImVec2 mn, float size, int mask, Autotile::Mode mode) {
    const auto& pal = EditorTheme::pal();
    const ImU32 on = EditorTheme::U32(pal.accent);
    const ImU32 off = EditorTheme::U32(EditorTheme::alpha(pal.text, 0.10f));
    const float cell = size / 3.f;
    auto box = [&](int x, int y, bool filled) {
        const ImVec2 a(mn.x + x * cell + 1.f, mn.y + y * cell + 1.f);
        dl->AddRectFilled(a, ImVec2(a.x + cell - 2.f, a.y + cell - 2.f), filled ? on : off, 2.f);
    };
    box(1, 1, true);
    if (mode == Autotile::Mode::Sides) {
        box(1, 0, mask & 1); box(2, 1, mask & 2); box(1, 2, mask & 4); box(0, 1, mask & 8);
        box(0, 0, false); box(2, 0, false); box(0, 2, false); box(2, 2, false);
    } else {
        box(1, 0, mask & 1);  box(2, 0, mask & 2);  box(2, 1, mask & 4);  box(2, 2, mask & 8);
        box(1, 2, mask & 16); box(0, 2, mask & 32); box(0, 1, mask & 64); box(0, 0, mask & 128);
    }
}

} // namespace

void TilePalettePanel::syncTileset(const TilemapComponent& map) {
    if (map.tilesetPath == m_tilesetPath) return;
    m_tilesetPath = map.tilesetPath;
    m_error.clear();
    Autotile::load(m_tilesetPath, m_tileset, &m_error);
    m_slot = -1;
    if (!terrain.empty() && !m_tileset.find(terrain)) terrain.clear();
}

const Autotile::Terrain* TilePalettePanel::activeTerrain(const TilemapComponent& map) {
    if (terrain.empty()) return nullptr;
    syncTileset(map);
    const Autotile::Terrain* t = m_tileset.find(terrain);
    return t && !t->empty() ? t : nullptr;
}

bool TilePalettePanel::saveTileset(TilemapComponent& map) {
    m_error.clear();
    if (!Autotile::save(map.tilesetPath, m_tileset, &m_error)) return false;
    // Terrain değişti: bu haritadaki hücreleri yeni kurallarla yeniden seç.
    if (const Autotile::Terrain* t = m_tileset.find(terrain)) Autotile::refresh(map, *t);
    return true;
}

bool TilePalettePanel::drawTerrains(TilemapComponent& map) {
    syncTileset(map);
    bool changed = false;
    if (!EditorUI::ComponentHeader("tile_terrain", EditorUI::Icon::Grid, "Terrain (otomatik karo)")) return false;

    // Fırça seçimi: karo ya da terrain'lerden biri.
    bool tileBrush = terrain.empty();
    if (EditorUI::ToggleChip("Karo fırçası", &tileBrush, ImGui::CalcTextSize("Karo fırçası").x + 24.f) && tileBrush) {
        terrain.clear();
        m_editTerrain = false;
    }
    for (const Autotile::Terrain& t : m_tileset.terrains) {
        ImGui::SameLine(0.f, 4.f);
        bool on = terrain == t.name;
        if (EditorUI::ToggleChip(t.name.c_str(), &on, ImGui::CalcTextSize(t.name.c_str()).x + 24.f)) {
            terrain = on ? t.name : std::string();
            m_slot = -1;
            if (on) paintMode = true;   // terrain seçmek boyamaya niyettir
        }
    }
    ImGui::SameLine(0.f, 4.f);
    if (ImGui::Button("+ Terrain")) ImGui::OpenPopup("##new_terrain");
    if (ImGui::BeginPopup("##new_terrain")) {
        ImGui::SetNextItemWidth(200.f);
        ImGui::InputText("Ad", m_newName, sizeof(m_newName));
        static const char* kModes[] = { "Kenar 16 (4 komşu)", "Blob 47 (köşeler dahil)" };
        ImGui::SetNextItemWidth(200.f);
        ImGui::Combo("Kural", &m_newMode, kModes, 2);
        if (m_newMode == 0) {
            char label[96];
            std::snprintf(label, sizeof(label), "Sıralı 16 karo: seçili karodan (%d) başlar", std::max(1, gid));
            ImGui::Checkbox(label, &m_newSequential);
            ImGui::TextDisabled("Karo m = maske (K=1, D=2, G=4, B=8). Kapalıysa yuvalar elle doldurulur.");
        }
        const bool nameFree = m_newName[0] && !m_tileset.find(m_newName);
        if (!nameFree) ImGui::TextDisabled(m_newName[0] ? "Bu adda bir terrain var." : "Bir ad girin.");
        ImGui::BeginDisabled(!nameFree);
        if (ImGui::Button("Oluştur", ImVec2(120.f, 0.f))) {
            Autotile::Terrain t;
            if (m_newMode == 0 && m_newSequential) {
                t = Autotile::sidesSequential(m_newName, std::max(1, gid));
            } else {
                t.name = m_newName;
                t.mode = m_newMode == 0 ? Autotile::Mode::Sides : Autotile::Mode::Blob;
            }
            m_tileset.terrains.push_back(std::move(t));
            terrain = m_newName;
            m_editTerrain = true;
            m_slot = -1;
            changed |= saveTileset(map);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }
    if (!m_error.empty()) ImGui::TextColored(ImVec4(1.f, 0.45f, 0.4f, 1.f), "%s", m_error.c_str());
    if (m_tileset.terrains.empty()) {
        ImGui::TextDisabled("Bu karo seti için terrain yok. + Terrain ile kenar kuralı tanımlayın:");
        ImGui::TextDisabled("boyarken kenar ve köşe karoları kendiliğinden seçilir.");
        return changed;
    }

    Autotile::Terrain* active = m_tileset.find(terrain);
    if (!active) return changed;
    ImGui::Checkbox("Yuvaları düzenle", &m_editTerrain);
    ImGui::SameLine();
    if (ImGui::Checkbox("Harita dışı dolu", &active->outsideIsTerrain)) changed |= saveTileset(map);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
        ImGui::SetTooltip("Haritanın kenarındaki hücreler dışarıyı zemin sayar (kenar karosu çıkmaz).");
    ImGui::SameLine();
    if (ImGui::Button("Sil")) {
        m_tileset.terrains.erase(std::remove_if(m_tileset.terrains.begin(), m_tileset.terrains.end(),
                                                [&](const Autotile::Terrain& t) { return t.name == terrain; }),
                                 m_tileset.terrains.end());
        terrain.clear();
        m_editTerrain = false;
        Autotile::save(map.tilesetPath, m_tileset, &m_error);
        return changed;
    }
    if (!m_editTerrain) return changed;

    ImGui::TextDisabled("Yuva seç → paletten karo tıkla (Shift: çeşit ekle). Sağ tık: yuvayı boşalt.");
    const ImTextureID tex = (ImTextureID)ImGuiBackend::textureId(map.tilesetTexture);
    const float slot = 34.f;
    const int perRow = std::max(1, (int)(ImGui::GetContentRegionAvail().x / (slot + 6.f)));
    const std::vector<int>& slots = Autotile::masks(active->mode);
    for (int i = 0; i < (int)slots.size(); ++i) {
        const int mask = slots[i];
        if (i % perRow != 0) ImGui::SameLine(0.f, 6.f);
        ImGui::PushID(mask);
        const auto it = active->tiles.find(mask);
        const bool assigned = it != active->tiles.end() && !it->second.empty();
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##slot", ImVec2(slot, slot))) m_slot = mask;
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && assigned) {
            active->tiles.erase(mask);
            changed |= saveTileset(map);
        }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const auto& pal = EditorTheme::pal();
        dl->AddRectFilled(pos, ImVec2(pos.x + slot, pos.y + slot), EditorTheme::U32(pal.bg1), 4.f);
        if (assigned) {
            ImVec2 uv0, uv1;
            tileUV(map, it->second.front(), uv0, uv1);
            dl->AddImage(tex, pos, ImVec2(pos.x + slot, pos.y + slot), uv0, uv1);
            if (it->second.size() > 1) {
                char n[8];
                std::snprintf(n, sizeof(n), "+%d", (int)it->second.size() - 1);
                dl->AddText(ImVec2(pos.x + 2.f, pos.y + slot - 14.f), IM_COL32(255, 255, 255, 230), n);
            }
        } else {
            drawMaskPattern(dl, ImVec2(pos.x + 4.f, pos.y + 4.f), slot - 8.f, mask, active->mode);
        }
        if (m_slot == mask)
            dl->AddRect(pos, ImVec2(pos.x + slot, pos.y + slot), EditorTheme::U32(pal.accentHi), 4.f, 0, 2.f);
        if (ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();
            drawMaskPattern(ImGui::GetWindowDrawList(), ImGui::GetCursorScreenPos(), 48.f, mask, active->mode);
            ImGui::Dummy(ImVec2(48.f, 48.f));
            ImGui::TextDisabled("maske %d%s", mask, assigned ? "" : " — boş (en yakın yuvaya düşer)");
            ImGui::EndTooltip();
        }
        ImGui::PopID();
    }
    return changed;
}

bool TilePalettePanel::draw(Scene* scene, entt::entity selected, bool* open) {
    if (open && !*open) return false;
    EditorUI::BeginPanel("Tile Paleti", open);

    TilemapComponent* tm = nullptr;
    if (scene && selected != entt::null && scene->getRegistry().valid(selected))
        tm = scene->getRegistry().try_get<TilemapComponent>(selected);

    if (!tm) {
        ImGui::TextWrapped("Tilemap bileşeni olan bir nesne seç.");
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("Yenisi için sahnede + Ekle > Tilemap. Tiled'da hazırlanmış "
                           "bir harita için Dosya > Tiled haritası içe aktar.");
        ImGui::PopStyleColor();
        ImGui::End();
        return false;
    }

    bool structural = false;

    // ── Araçlar ─────────────────────────────────────────────────────────
    EditorUI::ToggleChip("Boyama modu", &paintMode, ImGui::CalcTextSize("Boyama modu").x + 24.f);
    ImGui::SameLine(0.f, 4.f);
    EditorUI::ToggleChip("Silgi", &eraser, ImGui::CalcTextSize("Silgi").x + 24.f);
    static const char* const kTools[] = { "Fırça", "Çizgi", "Dikdörtgen", "Dolgu" };
    if (const int t = EditorUI::Segmented("##tiletool", kTools, 4, static_cast<int>(tool)); t >= 0) {
        tool = static_cast<Tool>(t);
        paintMode = true;   // araç seçmek boyamaya niyettir
    }
    if (tool == Tool::Brush || tool == Tool::Line) {
        ImGui::SetNextItemWidth(-FLT_MIN);
        EditorUI::SliderInt("##brush", &brush, 1, 4, "Kalınlık: %d hücre");
    }
    if (paintMode) {
        static const char* const kHints[] = {
            "Sahnede: sürükle = boya, Shift = sil",
            "Sahnede: sürükleyip bırak = çizgi, Shift = sil",
            "Sahnede: sürükleyip bırak = dikdörtgen, Shift = sil",
            "Sahnede: tıkla = bitişik aynı karoları doldur, Shift = boşalt",
        };
        ImGui::TextDisabled("%s%s", kHints[static_cast<int>(tool)],
                            terrain.empty() ? "" : "  (terrain: kenarlar kendiliğinden)");
    }

    ImGui::Separator();

    // ── Harita boyutu ───────────────────────────────────────────────────
    static int w = 0, h = 0;
    static entt::entity lastSel = entt::null;
    if (lastSel != selected) { w = tm->width; h = tm->height; lastSel = selected; }

    ImGui::SetNextItemWidth(70.f);  ImGui::DragInt("##mw", &w, 1, 1, 512);
    ImGui::SameLine(); ImGui::Text("x"); ImGui::SameLine();
    ImGui::SetNextItemWidth(70.f);  ImGui::DragInt("##mh", &h, 1, 1, 512);
    ImGui::SameLine();
    if (ImGui::Button("Boyutlandır")) {
        tm->resize(w, h);
        structural = true;
    }
    // Dar panelde alt satıra iner.
    const float clearWidth = ImGui::CalcTextSize("Temizle").x + ImGui::GetStyle().FramePadding.x * 2.f;
    const float rightEdge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + clearWidth <= rightEdge)
        ImGui::SameLine();
    if (ImGui::Button("Temizle")) {
        std::fill(tm->tiles.begin(), tm->tiles.end(), 0);
        structural = true;
    }
    ImGui::TextDisabled("Harita: %dx%d hücre  |  hücre %.0f px",
                        tm->width, tm->height, tm->cellSize);

    ImGui::Separator();

    // ── Palet ───────────────────────────────────────────────────────────
    if (!tm->tilesetTexture) {
        ImGui::TextWrapped("Tileset dokusu yok. Inspector > Tilemap >\n"
                           "'Tileset yolu' alanına bir görsel sürükle ya da\n"
                           "yolu yazıp Yükle'ye bas.");
        ImGui::End();
        return structural;
    }

    // ── Terrain ─────────────────────────────────────────────────────────
    structural |= drawTerrains(*tm);
    Autotile::Terrain* editing = m_editTerrain ? m_tileset.find(terrain) : nullptr;

    const int cols = std::max(1, tm->tilesetColumns);
    const int rows = std::max(1, tm->tilesetRows);
    const float btn = 36.f;
    int perRow = std::max(1, (int)(ImGui::GetContentRegionAvail().x / (btn + 8.f)));

    // Silgi (gid=0)
    {
        bool sel0 = (gid == 0);
        if (sel0) ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(200, 90, 80, 255));
        if (ImGui::Button("X##erase", ImVec2(btn, btn))) { gid = 0; eraser = true; terrain.clear(); }
        if (sel0) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Silgi (boş hücre)");
    }

    ImGui::BeginChild("##palette", ImVec2(0, 0), false);
    const ImTextureID tilesetId = (ImTextureID)ImGuiBackend::textureId(tm->tilesetTexture);
    for (int i = 0; i < cols * rows; i++) {
        if (i % perRow != 0) ImGui::SameLine();
        ImVec2 uv0, uv1;
        tileUV(*tm, i + 1, uv0, uv1);

        // Terrain düzenlenirken karonun yuvada olup olmadığı çerçeveyle gösterilir.
        const bool inTerrain = editing && editing->contains(i + 1);
        bool isSel = !editing && (gid == i + 1);
        ImGui::PushID(i);
        if (isSel) ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(88, 156, 255, 255));
        else if (inTerrain) ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(70, 170, 120, 255));
        if (ImGui::ImageButton("##t", tilesetId, ImVec2(btn, btn), uv0, uv1)) {
            if (editing && m_slot >= 0) {
                // Yuvaya ata (Shift: çeşit olarak ekle).
                std::vector<int>& gids = editing->tiles[m_slot];
                if (ImGui::GetIO().KeyShift) {
                    if (std::find(gids.begin(), gids.end(), i + 1) == gids.end()) gids.push_back(i + 1);
                } else {
                    gids = { i + 1 };
                }
                structural |= saveTileset(*tm);
            } else {
                gid = i + 1;
                eraser = false;
                terrain.clear();     // karo seçmek karo fırçasına döner
                paintMode = true;    // kare seçmek boyamaya niyettir
            }
        }
        if (isSel || inTerrain) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("gid %d", i + 1);
        ImGui::PopID();
    }
    ImGui::EndChild();

    ImGui::End();
    return structural;
}
