// İkonları ekran/pencere olmadan rasterize edip PNG'ye yazar.
// Amaç: yeniden çizilen ikon setini gözle doğrulamak.
#include <imgui.h>
#include <imgui_internal.h>
#include "Editor/UI/EditorWidgets.h"
#include <cstdio>
#include <cstring>
#include <vector>
#include <algorithm>
#include <cmath>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"

static int W = 0, H = 0;
static std::vector<unsigned char> g_px;   // RGBA
static std::vector<float> g_cov;          // tek geçişte birleşen kapsama

static void addCoverage(int x, int y, float a) {
    if (x < 0 || y < 0 || x >= W || y >= H || a <= 0.f) return;
    float& c = g_cov[(size_t)(y * W + x)];
    c = std::min(1.f, c + a);
}

// Üçgeni 2x2 örneklemeyle doldur (ImGui kenar yumuşatmayı köşe alfasıyla yapar).
static void tri(const ImDrawVert& a, const ImDrawVert& b, const ImDrawVert& c) {
    const float minx = std::floor(std::min({a.pos.x, b.pos.x, c.pos.x}));
    const float maxx = std::ceil (std::max({a.pos.x, b.pos.x, c.pos.x}));
    const float miny = std::floor(std::min({a.pos.y, b.pos.y, c.pos.y}));
    const float maxy = std::ceil (std::max({a.pos.y, b.pos.y, c.pos.y}));
    const float d = (b.pos.y - c.pos.y) * (a.pos.x - c.pos.x) +
                    (c.pos.x - b.pos.x) * (a.pos.y - c.pos.y);
    if (std::fabs(d) < 1e-9f) return;
    auto chan = [](ImU32 col, int shift) { return ((col >> shift) & 0xFF) / 255.f; };
    for (int y = (int)miny; y <= (int)maxy; ++y)
    for (int x = (int)minx; x <= (int)maxx; ++x) {
        float acc[4] = {0,0,0,0}; int hits = 0;
        for (int sy = 0; sy < 4; ++sy) for (int sx = 0; sx < 4; ++sx) {
            const float px = x + 0.125f + sx * 0.25f, py = y + 0.125f + sy * 0.25f;
            float w0 = ((b.pos.y - c.pos.y) * (px - c.pos.x) + (c.pos.x - b.pos.x) * (py - c.pos.y)) / d;
            float w1 = ((c.pos.y - a.pos.y) * (px - c.pos.x) + (a.pos.x - c.pos.x) * (py - c.pos.y)) / d;
            float w2 = 1.f - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            for (int ch = 0; ch < 4; ++ch) {
                const int sh = ch * 8;
                acc[ch] += w0 * chan(a.col, sh) + w1 * chan(b.col, sh) + w2 * chan(c.col, sh);
            }
            ++hits;
        }
        if (!hits) continue;
        (void)acc;
        addCoverage(x, y, hits / 16.f);
    }
}

int main() {
    using EditorUI::Icon;
    const char* names[] = {
        "Cursor","Move","Rotate","Scale","Magnet","Grid","Box","Camera","Monitor",
        "Crosshair","Folder","Play","Pause","Stop","Step","Undo","Redo","Save",
        "Export","Copy","Trash","Back","Home","Refresh","Plus","Import","File","Code"
    };
    const Icon icons[] = {
        Icon::Cursor,Icon::Move,Icon::Rotate,Icon::Scale,Icon::Magnet,Icon::Grid,
        Icon::Box,Icon::Camera,Icon::Monitor,Icon::Crosshair,Icon::Folder,
        Icon::Play,Icon::Pause,Icon::Stop,Icon::Step,Icon::Undo,Icon::Redo,
        Icon::Save,Icon::Export,Icon::Copy,Icon::Trash,Icon::Back,Icon::Home,
        Icon::Refresh,Icon::Plus,Icon::Import,Icon::File,Icon::Code
    };
    const int count = (int)(sizeof(icons)/sizeof(icons[0]));
    const int cols = 5, cell = 150;
    const int rows = (count + cols - 1) / cols;
    W = cols * cell; H = rows * cell;
    g_px.assign((size_t)W * H * 4, 0);
    g_cov.assign((size_t)W * H, 0.f);
    for (size_t i = 0; i < g_px.size(); i += 4) {
        g_px[i] = 24; g_px[i+1] = 25; g_px[i+2] = 28; g_px[i+3] = 255;
    }

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)W, (float)H);
    // Font atlasına gerek yok: yalnız geometri çiziyoruz (ikonlar metin
    // içermez), ImGui dolu şekiller için beyaz teksel kullanır.

    ImDrawListSharedData* shared = ImGui::GetDrawListSharedData();
    shared->ClipRectFullscreen = ImVec4(0, 0, (float)W, (float)H);
    shared->InitialFlags = 0;   // AA kapalı: pürüzsüzlüğü aşırı örneklemeyle biz veriyoruz
    shared->SetCircleTessellationMaxError(0.20f);

    ImDrawList dl(shared);
    dl._ResetForNewFrame();
    dl.PushClipRectFullScreen();

    // Gerçek araç çubuğundaki ölçüler: 34x26 düğme -> half = 26*0.30 = 7.8
    for (int i = 0; i < count; ++i) {
        const int cx = (i % cols) * cell + cell / 2;
        const int cy = (i / cols) * cell + cell / 2;
        // 5x büyütülmüş çizim: geometri hatalarını görebilmek için.
        EditorUI::DrawIcon(&dl, icons[i], ImVec2((float)cx, (float)cy),
                           7.8f * 5.f, IM_COL32(226, 231, 238, 255), 1.7f * 5.f);
    }

    for (const ImDrawCmd& cmd : dl.CmdBuffer) {
        for (unsigned int n = 0; n < cmd.ElemCount; n += 3) {
            const ImDrawIdx* idx = dl.IdxBuffer.Data + cmd.IdxOffset + n;
            tri(dl.VtxBuffer[idx[0]], dl.VtxBuffer[idx[1]], dl.VtxBuffer[idx[2]]);
        }
    }

    // Kapsamayı tek seferde ikon rengiyle bas.
    for (int i = 0; i < W * H; ++i) {
        const float a = g_cov[(size_t)i];
        if (a <= 0.f) continue;
        unsigned char* p = &g_px[(size_t)i * 4];
        for (int ch = 0; ch < 3; ++ch)
            p[ch] = (unsigned char)(p[ch] * (1.f - a) + 232.f * a);
    }
    stbi_write_png("icons_preview.png", W, H, 4, g_px.data(), W * 4);
    std::printf("yazildi: icons_preview.png (%dx%d, %d ikon)\n", W, H, count);
    for (int i = 0; i < count; ++i)
        std::printf("%s%s", names[i], ((i % cols) == cols - 1) ? "\n" : "  ");
    std::printf("\n");
    return 0;
}
