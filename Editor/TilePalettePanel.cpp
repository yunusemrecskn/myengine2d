#define _CRT_SECURE_NO_WARNINGS
#include "Editor/TilePalettePanel.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include "Scene/Scene.h"
#include "ECS/Components.h"
#include <imgui.h>
#include <algorithm>
#include <cstdio>

bool TilePalettePanel::draw(Scene* scene, entt::entity selected, bool* open) {
    if (open && !*open) return false;
    ImGui::Begin("Tile Paleti", open);

    TilemapComponent* tm = nullptr;
    if (scene && selected != entt::null && scene->getRegistry().valid(selected))
        tm = scene->getRegistry().try_get<TilemapComponent>(selected);

    if (!tm) {
        ImGui::TextWrapped("Tilemap bileşeni olan bir entity seç.");
        ImGui::TextDisabled("Hiyerarşi > sağ tık > Tilemap ile yenisini\n"
                            "oluşturabilir ya da Araçlar menüsünden bir\n"
                            "Tiled (.tmj) haritası içe aktarabilirsin.");
        ImGui::End();
        return false;
    }

    bool structural = false;

    // ── Araçlar ─────────────────────────────────────────────────────────
    ImGui::Checkbox("Boyama modu", &paintMode);
    ImGui::SameLine();
    ImGui::Checkbox("Silgi", &eraser);
    ImGui::SetNextItemWidth(120.f);
    ImGui::SliderInt("Fırça", &brush, 1, 4, "%d hücre");
    if (paintMode)
        ImGui::TextDisabled("Sahnede: sol tık = boya, Shift+sol = sil");

    ImGui::Separator();

    // ── Harita boyutu ───────────────────────────────────────────────────
    static int w = 0, h = 0;
    static entt::entity lastSel = entt::null;
    if (lastSel != selected) { w = tm->width; h = tm->height; lastSel = selected; }

    ImGui::SetNextItemWidth(70.f);  ImGui::DragInt("##mw", &w, 1, 1, 512);
    ImGui::SameLine(); ImGui::Text("x"); ImGui::SameLine();
    ImGui::SetNextItemWidth(70.f);  ImGui::DragInt("##mh", &h, 1, 1, 512);
    ImGui::SameLine();
    if (ImGui::SmallButton("Boyutlandır")) {
        tm->resize(w, h);
        structural = true;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Temizle")) {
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

    const int cols = std::max(1, tm->tilesetColumns);
    const int rows = std::max(1, tm->tilesetRows);
    const float btn = 36.f;
    int perRow = std::max(1, (int)(ImGui::GetContentRegionAvail().x / (btn + 8.f)));

    // Silgi (gid=0)
    {
        bool sel0 = (gid == 0);
        if (sel0) ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(200, 90, 80, 255));
        if (ImGui::Button("X##erase", ImVec2(btn, btn))) { gid = 0; eraser = true; }
        if (sel0) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Silgi (boş hücre)");
    }

    ImGui::BeginChild("##palette", ImVec2(0, 0), false);
    for (int i = 0; i < cols * rows; i++) {
        if (i % perRow != 0) ImGui::SameLine();

        // stbi flip-on-load: widget'ın üstünde görselin üstü görünsün diye
        // V ekseni ters verilir (yüksek v = görsel üst).
        int pr = i / cols, pc = i % cols;
        ImVec2 uv0(pc / (float)cols, (rows - pr)     / (float)rows);
        ImVec2 uv1(uv0.x + 1.f / cols, (rows - 1 - pr) / (float)rows);

        bool isSel = (gid == i + 1);
        ImGui::PushID(i);
        if (isSel)
            ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(88, 156, 255, 255));
        const ImTextureID tilesetId =
            RHI::device() ? RHI::device()->imguiTextureID(tm->tilesetTexture)
                          : (ImTextureID)0;
        if (ImGui::ImageButton("##t", tilesetId,
                               ImVec2(btn, btn), uv0, uv1)) {
            gid = i + 1;
            eraser = false;
            paintMode = true;   // kare seçmek boyamaya niyettir
        }
        if (isSel) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("gid %d", i + 1);
        ImGui::PopID();
    }
    ImGui::EndChild();

    ImGui::End();
    return structural;
}
