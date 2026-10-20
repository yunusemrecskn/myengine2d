#include "Editor/ImGuiBackend/ImGuiBackend.h"
#include "Editor/Panels/TilePalettePanel.h"
#include "Editor/UI/EditorWidgets.h"
#include "Editor/UI/EditorTheme.h"
#include "RHI/GraphicsDevice.h"
#include "Scene/Scene.h"
#include "Scene/Components/Components.h"
#include <imgui.h>
#include <algorithm>
#include <cmath>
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

constexpr const char* kShapeLabels[] = { "Dolu", "Yok (içinden geçilir)", "Tek yönlü platform",
                                         "Üst yarı", "Alt yarı", "Rampa: sağa yükselir",
                                         "Rampa: sola yükselir" };
static_assert(sizeof(kShapeLabels) / sizeof(kShapeLabels[0]) == static_cast<size_t>(Autotile::TileShape::COUNT));

// Çarpışma şeklinin küçük resmi (kare içinde dolu bölge).
void drawShapeGlyph(ImDrawList* dl, ImVec2 mn, float size, Autotile::TileShape shape, ImU32 col) {
    using Autotile::TileShape;
    const ImVec2 mx(mn.x + size, mn.y + size), mid(mn.x + size * 0.5f, mn.y + size * 0.5f);
    switch (shape) {
        case TileShape::Full:       dl->AddRectFilled(mn, mx, col, 1.f); break;
        case TileShape::None:       dl->AddRect(mn, mx, col, 1.f, 0, 1.f); dl->AddLine(ImVec2(mn.x, mx.y), ImVec2(mx.x, mn.y), col); break;
        case TileShape::OneWay:     dl->AddRectFilled(mn, ImVec2(mx.x, mn.y + std::max(2.f, size * 0.25f)), col, 1.f); break;
        case TileShape::HalfTop:    dl->AddRectFilled(mn, ImVec2(mx.x, mid.y), col, 1.f); break;
        case TileShape::HalfBottom: dl->AddRectFilled(ImVec2(mn.x, mid.y), mx, col, 1.f); break;
        case TileShape::SlopeRight: dl->AddTriangleFilled(ImVec2(mn.x, mx.y), mx, ImVec2(mx.x, mn.y), col); break;
        case TileShape::SlopeLeft:  dl->AddTriangleFilled(ImVec2(mn.x, mx.y), mx, mn, col); break;
        default: break;
    }
}

void copyText(char* dst, size_t size, const std::string& text) { std::snprintf(dst, size, "%s", text.c_str()); }

} // namespace

void TilePalettePanel::saveTileSettings(const TilemapComponent& map) {
    m_tileset.prune();
    m_error.clear();
    Autotile::save(map.tilesetPath, m_tileset, &m_error);
}

void TilePalettePanel::drawTileSettings(TilemapComponent& map) {
    using Autotile::TileShape;
    const int maxGid = std::max(1, map.tilesetColumns) * std::max(1, map.tilesetRows);
    if (gid <= 0 || gid > maxGid) return;
    char title[64];
    std::snprintf(title, sizeof(title), "Karo ayarları (karo %d)", gid);
    if (!EditorUI::ComponentHeader("tile_settings", EditorUI::Icon::Box, title)) return;

    Autotile::TileInfo& info = m_tileset.tiles[gid];   // varsayılansa kayıtta atılır
    const auto& pal = EditorTheme::pal();
    if (EditorUI::BeginProperties("##tileprops")) {
        EditorUI::Property("Çarpışma", "Haritada \"Çarpıştırıcı üret\" açıksa bu karonun şekli.\n"
                                       "Tek yönlü platform yalnız üstten basılır; alttan zıplanıp geçilir.");
        const float glyph = ImGui::GetFrameHeight();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddRectFilled(at, ImVec2(at.x + glyph, at.y + glyph), EditorTheme::U32(pal.well), 3.f);
        drawShapeGlyph(ImGui::GetWindowDrawList(), ImVec2(at.x + 4.f, at.y + 4.f), glyph - 8.f, info.shape,
                       EditorTheme::U32(pal.accent));
        ImGui::Dummy(ImVec2(glyph, glyph));
        ImGui::SameLine(0.f, 6.f);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (EditorUI::BeginCombo("##shape", kShapeLabels[static_cast<int>(info.shape)])) {
            for (int i = 0; i < static_cast<int>(TileShape::COUNT); ++i) {
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const float h = ImGui::GetTextLineHeight();
                if (ImGui::Selectable((std::string("      ") + kShapeLabels[i]).c_str(), i == static_cast<int>(info.shape))) {
                    info.shape = static_cast<TileShape>(i);
                    saveTileSettings(map);
                }
                drawShapeGlyph(ImGui::GetWindowDrawList(), ImVec2(p.x + 2.f, p.y + 1.f), h - 2.f,
                               static_cast<TileShape>(i), EditorTheme::U32(pal.accent));
            }
            ImGui::EndCombo();
        }

        EditorUI::Property("Gölge düşürür", "Haritada \"Gölge düşürür\" açıksa bu karo ışığı keser.\n"
                                            "Çimen, süs ve arka plan karolarında kapatın.");
        if (ImGui::Checkbox("##shadow", &info.shadow)) saveTileSettings(map);

        // Animasyon: karo ve sağındaki karolar sırayla (karo setinde yan yana).
        const bool sequential = [&] {
            for (size_t i = 0; i < info.frames.size(); ++i)
                if (info.frames[i] != gid + static_cast<int>(i)) return false;
            return true;
        }();
        EditorUI::Property("Animasyon karesi", "Karo ve karo setinde sağındaki karolar sırayla oynar.\n"
                                               "1 = durağan. Haritada yalnız bu karo konunca oynar.");
        int count = std::max(1, static_cast<int>(info.frames.size()));
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::InputInt("##frames", &count)) {
            count = std::clamp(count, 1, std::min(64, maxGid - gid + 1));
            info.frames.clear();
            if (count > 1)
                for (int i = 0; i < count; ++i) info.frames.push_back(gid + i);
            saveTileSettings(map);
        }
        if (!sequential && info.animated()) {
            std::string order;
            for (size_t i = 0; i < info.frames.size() && i < 8; ++i) order += (i ? ", " : "") + std::to_string(info.frames[i]);
            ImGui::TextDisabled("Özel sıra: %s%s", order.c_str(), info.frames.size() > 8 ? "…" : "");
        }
        if (info.animated()) {
            EditorUI::Property("Hız", "Saniyedeki kare sayısı.");
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::DragFloat("##fps", &info.fps, 0.1f, 0.5f, 60.f, "%.1f kare/sn");
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                info.fps = std::clamp(info.fps, 0.5f, 60.f);
                saveTileSettings(map);
            }
        }
        EditorUI::EndProperties();
    }

    // Özellikler: script'ler Autotile::tileProperty / tileNumber ile okur.
    if (m_propGid != gid) {
        m_propGid = gid;
        m_propRows.clear();
        for (const auto& [key, value] : info.props) {
            PropRow row;
            copyText(row.key, sizeof(row.key), key);
            copyText(row.value, sizeof(row.value), value);
            m_propRows.push_back(row);
        }
    }
    ImGui::TextDisabled("Özellikler (?)");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
        ImGui::SetTooltip("Script'ler okur:\n  Autotile::tileProperty(harita, sütun, satır, \"ad\")\n"
                          "  Autotile::tileNumber(harita, sütun, satır, \"hasar\")");
    bool commit = false;
    int removeRow = -1;
    const float x = ImGui::GetFrameHeight();
    const float keyW = (ImGui::GetContentRegionAvail().x - x - 8.f) * 0.4f;
    for (int i = 0; i < static_cast<int>(m_propRows.size()); ++i) {
        ImGui::PushID(i);
        ImGui::SetNextItemWidth(keyW);
        ImGui::InputTextWithHint("##k", "ad", m_propRows[i].key, sizeof(m_propRows[i].key));
        commit |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SameLine(0.f, 4.f);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - x - 4.f);
        ImGui::InputTextWithHint("##v", "değer", m_propRows[i].value, sizeof(m_propRows[i].value));
        commit |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SameLine(0.f, 4.f);
        if (ImGui::Button("×", ImVec2(x, 0.f))) removeRow = i;
        ImGui::PopID();
    }
    if (removeRow >= 0) {
        m_propRows.erase(m_propRows.begin() + removeRow);
        commit = true;
    }
    if (ImGui::Button("+ Özellik")) m_propRows.push_back(PropRow{});
    if (commit) {
        info.props.clear();
        for (const PropRow& row : m_propRows)
            if (row.key[0]) info.props[row.key] = row.value;
        saveTileSettings(map);
    }
    if (!m_error.empty()) ImGui::TextColored(ImVec4(1.f, 0.45f, 0.4f, 1.f), "%s", m_error.c_str());
}

void TilePalettePanel::syncTileset(const TilemapComponent& map) {
    if (map.tilesetPath == m_tilesetPath) return;
    m_tilesetPath = map.tilesetPath;
    m_error.clear();
    Autotile::load(m_tilesetPath, m_tileset, &m_error);
    m_slot = -1;
    m_propGid = -1;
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

    // Karo ayarları paletin altındadır: palet en çok kalan yüksekliğin yarısını alır
    // (terrain yuvaları düzenlenirken tamamını).
    const ImGuiStyle& style = ImGui::GetStyle();
    const float rowH = btn + style.FramePadding.y * 2.f + style.ItemSpacing.y;
    const float needed = std::ceil((cols * rows) / static_cast<float>(perRow)) * rowH;
    const float avail = ImGui::GetContentRegionAvail().y;
    const float paletteH = editing ? 0.f : std::min(needed, std::max(avail * 0.5f, rowH * 2.f));
    ImGui::BeginChild("##palette", ImVec2(0, paletteH), false);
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
        // Ayarı olan karo: sol altta çarpışma şekli, sağ altta animasyon, sağ üstte özellik.
        if (const auto it = m_tileset.tiles.find(i + 1); it != m_tileset.tiles.end() && !it->second.isDefault()) {
            const Autotile::TileInfo& ti = it->second;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
            const ImU32 mark = IM_COL32(255, 214, 90, 255), shade = IM_COL32(0, 0, 0, 170);
            if (ti.shape != Autotile::TileShape::Full) {
                dl->AddRectFilled(ImVec2(mn.x + 1.f, mx.y - 13.f), ImVec2(mn.x + 13.f, mx.y - 1.f), shade, 2.f);
                drawShapeGlyph(dl, ImVec2(mn.x + 3.f, mx.y - 11.f), 8.f, ti.shape, mark);
            }
            if (ti.animated()) {
                dl->AddRectFilled(ImVec2(mx.x - 13.f, mx.y - 13.f), ImVec2(mx.x - 1.f, mx.y - 1.f), shade, 2.f);
                dl->AddTriangleFilled(ImVec2(mx.x - 10.f, mx.y - 11.f), ImVec2(mx.x - 10.f, mx.y - 3.f),
                                      ImVec2(mx.x - 3.f, mx.y - 7.f), mark);
            }
            if (!ti.props.empty()) dl->AddCircleFilled(ImVec2(mx.x - 6.f, mn.y + 6.f), 3.5f, mark);
            if (!ti.shadow) dl->AddLine(ImVec2(mn.x + 3.f, mn.y + 3.f), ImVec2(mn.x + 11.f, mn.y + 11.f), mark, 2.f);
        }
        if (ImGui::IsItemHovered()) {
            const Autotile::TileInfo& ti = m_tileset.info(i + 1);
            ImGui::SetTooltip("karo %d%s%s%s%s", i + 1,
                              ti.shape != Autotile::TileShape::Full ? (std::string("\nçarpışma: ") + kShapeLabels[static_cast<int>(ti.shape)]).c_str() : "",
                              ti.animated() ? "\nanimasyonlu" : "", ti.shadow ? "" : "\ngölge düşürmez",
                              ti.props.empty() ? "" : "\nözellikleri var");
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (!editing) drawTileSettings(*tm);

    ImGui::End();
    return structural;
}
