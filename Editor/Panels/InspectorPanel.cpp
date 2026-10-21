#include "Editor/Panels/InspectorPanel.h"
#include "Editor/Tools/TextSearch.h"
#include "Editor/ImGuiBackend/ImGuiBackend.h"
#include "Editor/Content/EntityTemplates.h"
#include "Editor/Content/ShaderGallery.h"
#include "Systems/UITheme.h"
#include "Systems/SpriteAnimationSystem.h"
#include "Core/FileUtil.h"
#include "Editor/UI/ComponentIcons.h"
#include "Scene/Reflection/ComponentRegistry.h"
#include "Editor/UI/EditorWidgets.h"
#include "Editor/UI/EditorTheme.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Scene/PathMath.h"
#include "Scene/SceneSerializer.h"
#include "Scene/Components/Components.h"
#include "Gameplay/ScriptRegistry.h"
#include "Platform/InputMap.h"
#include "Assets/AssetManager.h"
#include "Audio/AudioEngine.h"
#include "Core/Localization.h"
#include "Renderer/Renderer2D.h"
#include "Renderer/Font.h"
#include "Renderer/ShaderLibrary.h"
#include "Systems/ParticleSystem.h"
#include "SceneRender/SubViewports.h"
#include "Systems/Persist.h"
#include "Editor/App/Selection.h"
#include "Scene/Reflection/JsonFields.h"
#include <imgui_internal.h>   // ImGuiItemFlags_MixedValue (çoklu seçim)
#include <imgui.h>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>

using EditorUI::Icon;
using EditorUI::Property;

namespace {

bool InputTextStd(const char* label, std::string& s, size_t cap = 256) {
    static char buf[512];
    const size_t n = s.size() < cap - 1 ? s.size() : cap - 1;
    std::memcpy(buf, s.c_str(), n); buf[n] = '\0';
    if (ImGui::InputText(label, buf, cap)) { s = buf; return true; }
    return false;
}

bool InputTextMultilineStd(const char* label, std::string& s, ImVec2 size, size_t cap = 2048) {
    static char buf[2048];
    const size_t n = s.size() < cap - 1 ? s.size() : cap - 1;
    std::memcpy(buf, s.c_str(), n); buf[n] = '\0';
    if (ImGui::InputTextMultiline(label, buf, cap, size)) { s = buf; return true; }
    return false;
}

// Çizim katmanı maskesi (0..15): iki sıra küçük düğme; açık olan renkli.
bool layerMaskField(const char* id, std::uint16_t& mask) {
    bool changed = false;
    ImGui::PushID(id);
    const float w = (ImGui::GetContentRegionAvail().x - 7.f * 3.f) / 8.f;
    // Dar yongada iki basamaklı numara ("10".."15") yatay iç boşluğa kırpılıyordu.
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.f, ImGui::GetStyle().FramePadding.y));
    for (int i = 0; i < 16; ++i) {
        if (i % 8 != 0) ImGui::SameLine(0.f, 3.f);
        bool on = (mask >> i) & 1u;
        char label[8];
        std::snprintf(label, sizeof(label), "%d", i);
        ImGui::PushID(i);
        if (EditorUI::ToggleChip(label, &on, w)) {
            mask = static_cast<std::uint16_t>(on ? (mask | (1u << i)) : (mask & ~(1u << i)));
            changed = true;
        }
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
    ImGui::PopID();
    return changed;
}

void drawEmptyState(Icon icon, const char* title, const char* line1, const char* line2) {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    if (avail.x <= 1.f || avail.y <= 1.f) return;
    const auto& pal = EditorTheme::pal();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float top = origin.y + std::max(10.f, (avail.y - 116.f) * 0.40f);
    const ImVec2 center(origin.x + avail.x * 0.5f, top + 27.f);
    dl->AddCircleFilled(center, 25.f, EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.12f)));
    EditorUI::DrawIcon(dl, icon, center, 10.5f, EditorTheme::U32(pal.accent), 1.8f);
    auto centered = [&](const char* text, float y, ImU32 color) {
        const ImVec2 size = ImGui::CalcTextSize(text);
        dl->AddText(ImVec2(origin.x + std::max(0.f, (avail.x - size.x) * 0.5f), y), color, text);
    };
    centered(title, top + 61.f, EditorTheme::U32(pal.text));
    centered(line1, top + 83.f, EditorTheme::U32(pal.textDim));
    centered(line2, top + 101.f, EditorTheme::U32(pal.textDim));
}

// Görsel yolu değişince dokuyu yükler; yol boşsa (Yok) beyaz dokuya döner.
void reloadTexture(const std::string& path, unsigned int& texID, bool whiteWhenEmpty) {
    if (path.empty()) {
        texID = whiteWhenEmpty ? Renderer2D::getWhiteTextureID() : 0u;
        return;
    }
    const unsigned int id = AssetManager::hasTexture(path) ? AssetManager::getTexture(path)
                                                           : AssetManager::loadTexture(path);
    if (id) texID = id;
}

void reloadFont(TextComponent& tx) {
    if (tx.fontPath.empty()) { tx.font = nullptr; return; }
    Font* f = AssetManager::getFont(tx.fontPath, tx.fontSize);
    if (!f) f = AssetManager::loadFont(tx.fontPath, tx.fontSize);
    tx.font = f;
}

// ── Çarpışma katmanları ─────────────────────────────────────────────────────
// category = "ben hangi katmandayım", mask = "hangi katmanlarla çarpışırım".
// 16 katmanın hepsi, projenin verdiği adlarla (Ayarlar > Fizik katmanları).
void drawCollisionLayers(const PhysicsLayerSettings& names, std::uint16_t& category,
                         std::uint16_t& mask, const std::function<void()>& onEditLayers) {
    if (!ImGui::TreeNodeEx("Çarpışma katmanları", ImGuiTreeNodeFlags_SpanAvailWidth)) return;
    const auto& pal = EditorTheme::pal();
    auto grid = [&](const char* title, const char* hint, std::uint16_t& bits, int idBase) {
        ImGui::TextUnformatted(title);
        ImGui::SameLine();
        ImGui::TextColored(pal.textDim, "%s", hint);
        constexpr int kColumns = 4;
        const float gap = 4.f;
        const float cell = (ImGui::GetContentRegionAvail().x - gap * (kColumns - 1)) / kColumns;
        for (int i = 0; i < kCollisionLayerCount; ++i) {
            const std::uint16_t bit = static_cast<std::uint16_t>(1u << i);
            bool on = (bits & bit) != 0;
            ImGui::PushID(idBase + i);
            const std::string label = names.displayName(i);
            if (EditorUI::ToggleChip(label.c_str(), &on, cell))
                bits = on ? static_cast<std::uint16_t>(bits | bit)
                          : static_cast<std::uint16_t>(bits & ~bit);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                ImGui::SetTooltip("Katman %d: %s", i + 1, label.c_str());
            ImGui::PopID();
            if ((i % kColumns) != kColumns - 1) ImGui::SameLine(0.f, gap);
        }
    };
    grid("Katmanı", "(bu nesne hangi katmanda)", category, 0);
    ImGui::Spacing();
    grid("Çarpışır", "(hangi katmanlara çarpar)", mask, 100);
    ImGui::Spacing();
    const float third = (ImGui::GetContentRegionAvail().x - 8.f) / 3.f;
    if (ImGui::Button("Hepsiyle", ImVec2(third, 0.f))) mask = CollisionLayer::All;
    ImGui::SameLine(0.f, 4.f);
    if (ImGui::Button("Hiçbiriyle", ImVec2(third, 0.f))) mask = 0;
    ImGui::SameLine(0.f, 4.f);
    if (ImGui::Button("Adlandır...", ImVec2(third, 0.f)) && onEditLayers) onEditLayers();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
        ImGui::SetTooltip("Katman adları projeye aittir: Ayarlar > Fizik katmanları.");
    ImGui::TreePop();
}

// ── Arayüz (UI) kart yardımcıları ───────────────────────────────────────────
bool alignCombo(const char* id, UIAlign& a, const char* begin, const char* center, const char* end) {
    const char* names[3] = { begin, center, end };
    bool changed = false;
    if (EditorUI::BeginCombo(id, names[static_cast<int>(a)])) {
        for (int i = 0; i < 3; ++i)
            if (ImGui::Selectable(names[i], static_cast<int>(a) == i)) {
                a = static_cast<UIAlign>(i);
                changed = true;
            }
        ImGui::EndCombo();
    }
    return changed;
}

void styleFields(const char* id, UIStyle& st) {
    ImGui::PushID(id);
    Property("Renk");          EditorUI::ColorField("##c", &st.color.x);
    Property("Çerçeve rengi"); EditorUI::ColorField("##bc", &st.borderColor.x);
    Property("Çerçeve");       ImGui::DragFloat("##bw", &st.borderWidth, 0.1f, 0.f, 32.f, "%.1f px");
    Property("Köşe");          ImGui::DragFloat("##cr", &st.cornerRadius, 0.25f, 0.f, 200.f, "%.0f px");
    Property("Resim", "Seçilirse zemin bu resimdir (renkle çarpılır).\n"
                      "9 dilim payları köşelerin gerilmeden kalmasını sağlar.");
    if (EditorUI::AssetField("##tex", st.texturePath, EditorUI::AssetKind::Image, "Yok"))
        st.textureID = 0;   // çizici yeniden yükler
    if (!st.texturePath.empty()) {
        Property("9 dilim", "Paylar resim pikseli: sol, alt, sağ, üst.");
        ImGui::DragFloat4("##slice", &st.slice.x, 0.5f, 0.f, 4096.f, "%.0f");
    }
    ImGui::PopID();
}

void fontFields(std::string& path, float& size, glm::vec4& color) {
    Property("Font");
    EditorUI::AssetField("##font", path, EditorUI::AssetKind::Font, "Font seç");
    Property("Punto");
    ImGui::DragFloat("##fsize", &size, 0.5f, 6.f, 256.f, "%.0f");
    Property("Yazı rengi");
    EditorUI::ColorField("##tcol", &color.x);
}

// Hazır yerleşim (Godot "Layout"): boyut korunur, kutu ekran kenarından 16 birim içeride.
// Konum seçici karosu: küçük bir ekran çerçevesi ve içinde kutunun yeri
// (area: 0..1, sol alt köken). Hazır konum listeleri bu karolardan ızgaradır.
bool anchorTile(const char* id, const glm::vec4& area, bool selected, const char* tip) {
    const auto& pal = EditorTheme::pal();
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(46.f, 34.f));
    const bool hovered = ImGui::IsItemHovered();
    const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(mn, mx, EditorTheme::U32(selected ? EditorTheme::alpha(pal.accent, 0.18f)
                                                        : (hovered ? pal.bg3 : pal.bg1)), 5.f);
    if (selected) dl->AddRect(mn, mx, EditorTheme::U32(pal.accent), 5.f, 0, 1.5f);
    const ImVec2 a(mn.x + 8.f, mn.y + 7.f), b(mx.x - 8.f, mx.y - 7.f);
    dl->AddRect(a, b, EditorTheme::U32(hovered || selected ? pal.text : pal.textDim), 2.f);
    const float fw = b.x - a.x, fh = b.y - a.y;
    dl->AddRectFilled(ImVec2(a.x + area.x * fw, b.y - area.w * fh), ImVec2(a.x + area.z * fw, b.y - area.y * fh),
                      EditorTheme::U32(pal.accent), 1.5f);
    if (hovered) ImGui::SetTooltip("%s", tip);
    return clicked;
}

// Ekranın bir noktasına tutunan kutunun karodaki yeri.
glm::vec4 pointArea(glm::vec2 at) {
    constexpr float k = 0.38f;
    const glm::vec2 lo = at * (1.f - k);
    return { lo.x, lo.y, lo.x + k, lo.y + k };
}

void applyUIPreset(UIRectComponent& r, int preset) {
    glm::vec2 size = r.rectMax - r.rectMin;
    if (size.x <= 0.f || size.y <= 0.f) size = glm::max(r.offsetMax - r.offsetMin, glm::vec2(40.f));
    constexpr float m = 16.f;
    const glm::vec2 points[9] = { { 0.f, 1.f }, { 0.5f, 1.f }, { 1.f, 1.f },
                                  { 0.f, 0.5f }, { 0.5f, 0.5f }, { 1.f, 0.5f },
                                  { 0.f, 0.f }, { 0.5f, 0.f }, { 1.f, 0.f } };
    if (preset < 9) {
        const glm::vec2 a = points[preset];
        auto off = [&](float an, float half) { return an == 0.f ? m + half : (an == 1.f ? -m - half : 0.f); };
        r.setAnchored(a, size, { off(a.x, size.x * 0.5f), off(a.y, size.y * 0.5f) });
        return;
    }
    switch (preset) {
    case 9:  r.setFullRect(); break;
    case 10: r.anchorMin = { 0.f, 1.f }; r.anchorMax = { 1.f, 1.f };
             r.offsetMin = { 0.f, -size.y }; r.offsetMax = { 0.f, 0.f }; break;
    case 11: r.anchorMin = { 0.f, 0.f }; r.anchorMax = { 1.f, 0.f };
             r.offsetMin = { 0.f, 0.f }; r.offsetMax = { 0.f, size.y }; break;
    case 12: r.anchorMin = { 0.f, 0.f }; r.anchorMax = { 0.f, 1.f };
             r.offsetMin = { 0.f, 0.f }; r.offsetMax = { size.x, 0.f }; break;
    case 13: r.anchorMin = { 1.f, 0.f }; r.anchorMax = { 1.f, 1.f };
             r.offsetMin = { -size.x, 0.f }; r.offsetMax = { 0.f, 0.f }; break;
    default: break;
    }
}

// Arayüz bileşeni eklenince kutusu da olsun (yoksa verilen boyutta, ortada).
UIRectComponent& ensureUIRect(entt::registry& r, entt::entity x, glm::vec2 size,
                              UIMouseFilter filter = UIMouseFilter::Stop) {
    if (auto* existing = r.try_get<UIRectComponent>(x)) return *existing;
    auto& rect = r.emplace<UIRectComponent>(x);
    rect.setAnchored({ 0.5f, 0.5f }, size);
    rect.mouseFilter = filter;
    return rect;
}

// Bileşen kartı: başlık + (açıksa) özellik ızgarası. Kaldırma istenirse
// bileşen, kart çizildikten SONRA silinir.
struct NoFooter { template <typename T> void operator()(T&) const {} };

// footer: özellik ızgarasının ALTINDA, kartın tam genişliğinde çizilen ek
// içerik (ör. çarpışma katmanları).
template <typename T, typename Body, typename Footer = NoFooter>
void componentCard(entt::registry& reg, entt::entity e, const char* id, Icon icon,
                   const char* title, bool removable, Body&& body, Footer footer = {}) {
    if (!reg.all_of<T>(e)) return;
    bool remove = false;
    if (EditorUI::ComponentHeader(id, icon, title, removable ? &remove : nullptr)) {
        ImGui::PushID(id);
        if (EditorUI::BeginProperties("##props")) {
            body(reg.get<T>(e));
            EditorUI::EndProperties();
        }
        footer(reg.get<T>(e));
        ImGui::PopID();
        ImGui::Spacing();
    }
    if (remove) reg.remove<T>(e);
}

// Kayıtlı bileşenin kartı: başlık ve simge bileşen kaydından (ComponentInfo).
template <typename T, typename Body, typename Footer = NoFooter>
void componentCard(entt::registry& reg, entt::entity e, const char* id, bool removable,
                   Body&& body, Footer footer = {}) {
    if (!reg.all_of<T>(e)) return;
    const ComponentInfo* info = ComponentRegistry::find<T>();
    componentCard<T>(reg, e, id, info ? ComponentIcons::of(*info) : Icon::Box,
                     info ? info->name.c_str() : id, removable, std::forward<Body>(body), footer);
}

} // namespace

// ════════════════════════════════════════════════════════════════════════════

namespace {
// ── Sprite klipleri (C0-2): adlı kare dizileri ve ızgara üstünden kare seçici ──
// Karenin palet görselindeki UV'si: dokular dikey çevrik yüklenir, widget'ın
// üstünde görselin üstü görünsün diye v ters verilir (tilemap paleti gibi).
void frameImageUV(const SpriteAnimationComponent& an, int frame, ImVec2& uv0, ImVec2& uv1,
                  const SpriteComponent* sprite = nullptr) {
    glm::vec2 offset, size;
    SpriteAnimationComponent sized = an;   // boşluklu sayfada piksel boyu gerekir
    if (sprite) SpriteAnimationSystem::syncSheetSize(sized, *sprite);
    sized.frameUV(frame, offset, size);
    uv0 = ImVec2(offset.x, offset.y + size.y);
    uv1 = ImVec2(offset.x + size.x, offset.y);
}

std::string uniqueClipName(const SpriteAnimationComponent& an) {
    for (int i = 1;; ++i) {
        const std::string name = i == 1 ? "klip" : "klip" + std::to_string(i);
        if (!an.findClip(name)) return name;
    }
}

// Kartın altında: klip çipleri, seçili klibin ayarları, önizleme ve kare ızgarası.
// Tık kareyi ekler/çıkarır, Shift+tık son kareden tıklanana kadar aralık ekler.
void spriteClipsEditor(entt::registry& reg, entt::entity e, SpriteAnimationComponent& an) {
    static entt::entity s_entity = entt::null;
    static int s_selected = -1;
    if (s_entity != e) { s_entity = e; s_selected = an.clips.empty() ? -1 : 0; }
    if (s_selected >= static_cast<int>(an.clips.size())) s_selected = static_cast<int>(an.clips.size()) - 1;

    ImGui::Spacing();
    ImGui::TextDisabled("Klipler");
    for (int i = 0; i < static_cast<int>(an.clips.size()); ++i) {
        ImGui::PushID(i);
        bool on = i == s_selected;
        const std::string label = an.clips[i].name.empty() ? "(adsız)" : an.clips[i].name;
        if (i > 0) ImGui::SameLine(0.f, 4.f);
        if (EditorUI::ToggleChip(label.c_str(), &on, ImGui::CalcTextSize(label.c_str()).x + 24.f))
            s_selected = on ? i : -1;
        ImGui::PopID();
    }
    if (!an.clips.empty()) ImGui::SameLine(0.f, 4.f);
    if (ImGui::Button("+ Klip")) {
        SpriteClip clip;
        clip.name = uniqueClipName(an);
        clip.fps = an.fps;
        an.clips.push_back(clip);
        if (an.clip.empty()) an.clip = clip.name;   // ilk klip başlangıç klibi olur
        s_selected = static_cast<int>(an.clips.size()) - 1;
    }
    if (an.clips.empty()) {
        ImGui::TextWrapped("Bekleme, koşu, zıplama gibi kare dizilerine ad verin; script'ten "
                           "playFrames(\"kos\") ile oynatılır.");
        return;
    }
    if (s_selected < 0) return;

    SpriteClip& clip = an.clips[static_cast<std::size_t>(s_selected)];
    bool removeClip = false;
    if (EditorUI::BeginProperties("##clipprops")) {
        EditorUI::Property("Ad");
        char name[64];
        std::snprintf(name, sizeof(name), "%s", clip.name.c_str());
        if (ImGui::InputText("##clipname", name, sizeof(name)) && name[0] && !an.findClip(name)) {
            if (an.clip == clip.name) an.clip = name;
            clip.name = name;
        }
        EditorUI::Property("Hız");
        ImGui::DragFloat("##clipfps", &clip.fps, 0.5f, 0.f, 120.f, "%.0f kare/sn");
        EditorUI::Property("Döngü");
        ImGui::Checkbox("##cliploop", &clip.loop);
        EditorUI::Property("Kareler", "Aşağıdaki ızgarada tık: ekle/çıkar, Shift+tık: aralık ekle.");
        std::string list;
        for (std::size_t i = 0; i < clip.frames.size() && i < 12; ++i)
            list += (i ? ", " : "") + std::to_string(clip.frames[i]);
        if (clip.frames.size() > 12) list += ", …";
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(clip.frames.empty() ? "yok" : list.c_str());
        // Önizleme: klip editörde kendi hızıyla döner.
        const SpriteComponent* sprite = reg.try_get<SpriteComponent>(e);
        if (sprite && sprite->textureID && !clip.frames.empty()) {
            EditorUI::Property("Önizleme");
            const std::size_t n = clip.frames.size();
            std::size_t i = clip.fps > 0.f ? static_cast<std::size_t>(ImGui::GetTime() * clip.fps) : 0;
            i = clip.loop ? i % n : std::min(i % (n + 6), n - 1);   // döngüsüzde sonda bekler
            ImVec2 uv0, uv1;
            frameImageUV(an, clip.frames[i], uv0, uv1, sprite);
            ImGui::Image((ImTextureID)ImGuiBackend::textureId(sprite->textureID), ImVec2(56.f, 56.f), uv0, uv1);
        }
        EditorUI::Property("");
        if (ImGui::Button("Kareleri temizle")) clip.frames.clear();
        ImGui::SameLine();
        if (ImGui::Button("Klibi sil")) removeClip = true;
        EditorUI::EndProperties();
    }
    if (removeClip) {
        if (an.clip == clip.name) an.clip.clear();
        an.clips.erase(an.clips.begin() + s_selected);
        s_selected = an.clips.empty() ? -1 : 0;
        if (an.clip.empty() && !an.clips.empty()) an.clip = an.clips.front().name;
        return;
    }

    // ── Kare ızgarası ──
    const SpriteComponent* sprite = reg.try_get<SpriteComponent>(e);
    if (!sprite || !sprite->textureID) {
        ImGui::TextDisabled("Kare seçmek için Sprite'a sayfa görseli verin.");
        return;
    }
    const int cols = std::max(1, an.columns), total = std::min(256, cols * std::max(1, an.rows));
    const float gap = ImGui::GetStyle().ItemSpacing.x * 0.5f;
    const float avail = ImGui::GetContentRegionAvail().x;
    // Sayfanın sütunları sığıyorsa sayfa düzeni korunur, sığmıyorsa satır kayar.
    const float cell = std::clamp((avail - gap * (cols - 1)) / cols, 32.f, 72.f);
    const int perRow = std::max(1, std::min(cols, static_cast<int>((avail + gap) / (cell + gap))));
    const ImTextureID tex = (ImTextureID)ImGuiBackend::textureId(sprite->textureID);
    const auto& pal = EditorTheme::pal();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(1.f, 1.f));
    for (int f = 0; f < total; ++f) {
        if (f % perRow) ImGui::SameLine();
        ImGui::PushID(f);
        ImVec2 uv0, uv1;
        frameImageUV(an, f, uv0, uv1, sprite);
        const auto at = std::find(clip.frames.begin(), clip.frames.end(), f);
        const bool used = at != clip.frames.end();
        if (ImGui::ImageButton("##frame", tex, ImVec2(cell, cell), uv0, uv1)) {
            if (ImGui::GetIO().KeyShift && !clip.frames.empty()) {
                const int from = clip.frames.back();
                for (int k = from; k != f;) {
                    k += f > from ? 1 : -1;
                    clip.frames.push_back(k);
                }
            } else if (used) {
                clip.frames.erase(std::remove(clip.frames.begin(), clip.frames.end(), f), clip.frames.end());
            } else {
                clip.frames.push_back(f);
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Kare %d", f);
        if (used) {
            // Sıra numarası (ilk geçtiği yer) ve vurgulu çerçeve.
            const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
            dl->AddRect(mn, mx, EditorTheme::U32(pal.accent), 3.f, 0, 2.f);
            char order[8];
            std::snprintf(order, sizeof(order), "%d", static_cast<int>(at - clip.frames.begin()) + 1);
            const ImVec2 ts = ImGui::CalcTextSize(order);
            dl->AddRectFilled(mn, ImVec2(mn.x + ts.x + 6.f, mn.y + ts.y + 2.f), EditorTheme::U32(pal.accent), 3.f);
            dl->AddText(ImVec2(mn.x + 3.f, mn.y + 1.f), EditorTheme::U32(pal.bg0), order);
        }
        ImGui::PopID();
    }
    ImGui::PopStyleVar(2);
}

// ── Malzeme alanları (Sprite, Parçacık, Tilemap ortak) ─────────────────────
void BlendField(const char* id, BlendMode& mode) {
    static const char* const kNames[] = { "Normal", "Toplama (ışık, ateş)", "Çıkarma (karartma)",
                                          "Çarpma (gölge, renk)" };
    const int current = std::clamp(static_cast<int>(mode), 0, 3);
    if (EditorUI::BeginCombo(id, kNames[current])) {
        for (int i = 0; i < 4; ++i)
            if (ImGui::Selectable(kNames[i], i == current))
                mode = static_cast<BlendMode>(i);
        ImGui::EndCombo();
    }
}

void FilterField(const char* id, SamplerFilter& filter) {
    static const char* const kNames[] = { "Doku", "Keskin", "Yumuşak" };
    const int picked = EditorUI::Segmented(id, kNames, 3, static_cast<int>(filter));
    if (picked >= 0) filter = static_cast<SamplerFilter>(picked);
}

// RGB renk (saydamlıksız) — ColorField RGBA çalışır; alfa 1'de tutulur.
void ColorField3(const char* id, glm::vec3& rgb) {
    float c[4] = { rgb.r, rgb.g, rgb.b, 1.f };
    if (EditorUI::ColorField(id, c)) rgb = { c[0], c[1], c[2] };
}

// Yerel nokta listesi (çokgen, çizgi, engelleyici): satır başına X/Y + sil;
// altta "Nokta ekle". minPoints'in altına inilemez.
void PointsField(std::vector<glm::vec2>& points, size_t minPoints) {
    int removeAt = -1;
    const float h = ImGui::GetFrameHeight();
    for (std::size_t i = 0; i < points.size(); ++i) {
        char label[24];
        std::snprintf(label, sizeof(label), "Nokta %zu", i + 1);
        Property(label);
        ImGui::PushID(static_cast<int>(i));
        ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x - h - 4.f);
        EditorUI::DragVec2("##pt", &points[i].x, 1.f);
        ImGui::PopItemWidth();
        ImGui::SameLine(0.f, 4.f);
        if (EditorUI::ToolButton("##del", Icon::Trash, false, points.size() > minPoints,
                                 "Noktayı sil", ImVec2(h, h)))
            removeAt = static_cast<int>(i);
        ImGui::PopID();
    }
    if (removeAt >= 0) points.erase(points.begin() + removeAt);
    Property("");
    if (ImGui::Button("+  Nokta ekle", ImVec2(-FLT_MIN, 0.f))) {
        const glm::vec2 last = points.empty() ? glm::vec2(0.f) : points.back();
        points.push_back(last + glm::vec2(16.f, 0.f));
    }
}

// ── Shader materyali ───────────────────────────────────────────────────────
// "hiz_carpani" → "Hiz carpani": uniform adları etiket olarak okunur kalsın.
// "moveSpeed" → "Move speed", "hiz_carpani" → "Hiz carpani".
std::string paramLabel(const std::string& name) {
    std::string label;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (c == '_') { label += ' '; continue; }
        const bool upper = c >= 'A' && c <= 'Z';
        if (upper && i > 0 && name[i - 1] >= 'a' && name[i - 1] <= 'z') {
            label += ' ';
            label += static_cast<char>(c - 'A' + 'a');
            continue;
        }
        label += c;
    }
    if (!label.empty() && label[0] >= 'a' && label[0] <= 'z')
        label[0] = static_cast<char>(label[0] - 'a' + 'A');
    return label;
}

const char* paramTypeName(ShaderParamType type) {
    switch (type) {
    case ShaderParamType::Vec2:    return "vec2";
    case ShaderParamType::Vec3:    return "vec3";
    case ShaderParamType::Vec4:    return "vec4";
    case ShaderParamType::Int:     return "int";
    case ShaderParamType::Bool:    return "bool";
    case ShaderParamType::Sampler: return "sampler2D";
    default:                       return "float";
    }
}

// Proje kökünde shaders/ altına şablondan yeni bir .shader yazar (ad çakışmaz).
std::string createShaderFile() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories("shaders", ec);
    for (int i = 1; i < 1000; ++i) {
        const std::string name = i == 1 ? "shaders/yeni_shader.shader"
                                        : "shaders/yeni_shader_" + std::to_string(i) + ".shader";
        if (fs::exists(name, ec)) continue;
        std::ofstream file(name, std::ios::binary);
        file << ShaderCompiler::newShaderTemplate();
        return file ? name : std::string();
    }
    return {};
}

// Uniform satırının sonundaki açıklama ("uniform float hiz = 2.0;  // sn başına")
// ipucunda gösterilir (C2.11). Shader yeniden derlendikçe dosyadan okunur.
const std::unordered_map<std::string, std::string>& uniformNotes(const ShaderLibrary::Shader& sh) {
    struct Cached { std::uint64_t version = ~0ull; std::unordered_map<std::string, std::string> notes; };
    static std::unordered_map<std::string, Cached> cache;
    Cached& entry = cache[sh.path];
    if (entry.version == sh.version) return entry.notes;
    entry.version = sh.version;
    entry.notes.clear();
    std::string text;
    if (!FileUtil::readFile(std::filesystem::u8path(sh.path), text)) return entry.notes;
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(start, end - start);
        start = end + 1;
        const std::size_t first = line.find_first_not_of(" \t");
        const std::size_t comment = line.find("//");
        if (first == std::string::npos || line.compare(first, 8, "uniform ") != 0 || comment == std::string::npos) continue;
        // "uniform <tür> <ad> [: ipucu] [= değer];" → ad, türden sonraki ilk sözcük
        std::size_t p = line.find_first_not_of(' ', first + 8);
        p = line.find(' ', p);
        if (p == std::string::npos || p > comment) continue;
        p = line.find_first_not_of(' ', p);
        const std::size_t nameEnd = line.find_first_of(" :=;", p);
        if (nameEnd == std::string::npos || nameEnd > comment) continue;
        std::string note = line.substr(comment + 2);
        note.erase(0, note.find_first_not_of(' '));
        if (!note.empty()) entry.notes[line.substr(p, nameEnd - p)] = note;
    }
    return entry.notes;
}

// Hazır efekt galerisi (C2.11): kategoriler ve iki sütunlu kartlar. Seçilen
// efektin kimliği picked'e yazılır.
bool ShaderGalleryGrid(std::string& picked) {
    const auto& pal = EditorTheme::pal();
    const float width = 520.f;
    const float cardW = (width - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    const float lineH = ImGui::GetTextLineHeight();
    const float cardH = lineH * 2.f + 18.f;
    bool clicked = false;
    std::string category;
    int column = 0;
    for (const ShaderGallery::Effect& e : ShaderGallery::effects()) {
        if (category != e.category) {
            category = e.category;
            column = 0;
            ImGui::Dummy(ImVec2(0.f, 2.f));
            ImGui::TextColored(pal.textDim, "%s", e.category);
        }
        if (column == 1) ImGui::SameLine();
        ImGui::PushID(e.id);
        if (ImGui::Selectable("##fx", false, 0, ImVec2(cardW, cardH))) {
            picked = e.id;
            clicked = true;
        }
        const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRect(mn, mx, EditorTheme::U32(ImGui::IsItemHovered() ? pal.accent : pal.border), 6.f);
        dl->AddText(ImVec2(mn.x + 10.f, mn.y + 7.f), EditorTheme::U32(pal.text), e.title);
        if (e.noise) {
            const char* tag = "gürültü";
            const ImVec2 ts = ImGui::CalcTextSize(tag);
            dl->AddText(ImVec2(mx.x - ts.x - 10.f, mn.y + 7.f), EditorTheme::U32(pal.textDim), tag);
        }
        dl->PushClipRect(ImVec2(mn.x + 10.f, mn.y), ImVec2(mx.x - 8.f, mx.y), true);
        dl->AddText(ImVec2(mn.x + 10.f, mn.y + 9.f + lineH), EditorTheme::U32(pal.textDim), e.description);
        dl->PopClipRect();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", e.description);
        ImGui::PopID();
        column = 1 - column;
    }
    return clicked;
}

// Seçilen hazır efekti projeye yazıp materyale bağlar.
void applyGalleryEffect(ShaderMaterialComponent& m, const std::string& id) {
    const ShaderGallery::Effect* effect = ShaderGallery::find(id);
    if (!effect) return;
    std::error_code ec;
    ShaderGallery::Installed installed;
    std::string error;
    if (!ShaderGallery::install(std::filesystem::current_path(ec), *effect, installed, &error)) {
        LOG_WARN("Hazır efekt eklenemedi: " << error);
        return;
    }
    m.setShader(installed.shaderPath);
    if (!installed.noisePath.empty()) m.setTexture("gurultu", installed.noisePath);
}

// Shader'ın uniform'larından otomatik alanlar: ipucuna göre kaydırıcı, renk
// seçici, onay kutusu ya da doku seçici. Sağdaki düğme varsayılana döndürür.
void ShaderParamsField(ShaderMaterialComponent& m, const ShaderLibrary::Shader& sh) {
    const float h = ImGui::GetFrameHeight();
    const auto& notes = uniformNotes(sh);
    bool anyOverridden = false;
    for (const ShaderParam& p : sh.info.params) {
        ImGui::PushID(p.name.c_str());
        const bool isTexture = p.type == ShaderParamType::Sampler;
        const auto it = m.params.find(p.name);
        const bool overridden = isTexture ? m.textures.count(p.name) > 0 : it != m.params.end();
        anyOverridden |= overridden;
        std::string tip;
        if (const auto note = notes.find(p.name); note != notes.end()) tip = note->second + "\n\n";
        tip += std::string(paramTypeName(p.type)) + " " + p.name;
        if (p.hint == ShaderParamHint::Range) {
            char range[64];
            std::snprintf(range, sizeof(range), "\naralık %g … %g", p.rangeMin, p.rangeMax);
            tip += range;
        }
        const std::string label = paramLabel(p.name);
        EditorUI::Property(label.c_str(), tip.c_str());

        const float rowX = ImGui::GetCursorPosX();
        const float avail = ImGui::GetContentRegionAvail().x;
        const float fieldW = avail - h - 4.f;
        // Property() alanı satırın tamamına yayar; düğmeye yer bırak.
        ImGui::SetNextItemWidth(fieldW);
        glm::vec4 v = it != m.params.end() ? it->second : p.defaultValue;
        bool changed = false;
        switch (p.type) {
        case ShaderParamType::Float:
            if (p.hint == ShaderParamHint::Range) {
                changed = EditorUI::SliderFloat("##v", &v.x, p.rangeMin, p.rangeMax, "%.3f");
                if (changed && p.rangeStep > 0.f)
                    v.x = p.rangeMin + std::round((v.x - p.rangeMin) / p.rangeStep) * p.rangeStep;
            } else {
                changed = ImGui::DragFloat("##v", &v.x, 0.01f, 0.f, 0.f, "%.3f");
            }
            break;
        case ShaderParamType::Int: {
            int i = static_cast<int>(std::lround(v.x));
            changed = p.hint == ShaderParamHint::Range
                          ? EditorUI::SliderInt("##v", &i, static_cast<int>(p.rangeMin),
                                                static_cast<int>(p.rangeMax))
                          : ImGui::DragInt("##v", &i, 0.2f);
            v.x = static_cast<float>(i);
            break;
        }
        case ShaderParamType::Bool: {
            bool b = v.x > 0.5f;
            if (ImGui::Checkbox("##v", &b)) {
                v.x = b ? 1.f : 0.f;
                changed = true;
            }
            break;
        }
        case ShaderParamType::Vec2:
            changed = EditorUI::DragVec2("##v", &v.x, 0.01f, 0.f, 0.f, "%.2f");
            break;
        case ShaderParamType::Vec3:
            if (p.hint == ShaderParamHint::Color) {
                float c[4] = { v.x, v.y, v.z, 1.f };
                if (EditorUI::ColorField("##v", c, fieldW)) {
                    v = { c[0], c[1], c[2], 0.f };
                    changed = true;
                }
            } else {
                changed = ImGui::DragFloat3("##v", &v.x, 0.01f, 0.f, 0.f, "%.2f");
            }
            break;
        case ShaderParamType::Vec4:
            changed = p.hint == ShaderParamHint::Color
                          ? EditorUI::ColorField("##v", &v.x, fieldW)
                          : ImGui::DragFloat4("##v", &v.x, 0.01f, 0.f, 0.f, "%.2f");
            break;
        case ShaderParamType::Sampler: {
            if (p.screen) {   // hint_screen_texture: motor doldurur
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("Ekranın kopyası (otomatik)");
                break;
            }
            const auto tex = m.textures.find(p.name);
            std::string path = tex != m.textures.end() ? tex->second : std::string();
            const char* empty = p.defaultTexel == glm::vec4(1.f) ? "Beyaz (varsayılan)"
                              : p.defaultTexel.a == 0.f          ? "Saydam (varsayılan)"
                              : p.defaultTexel.b > 0.9f          ? "Düz normal (varsayılan)"
                                                                 : "Siyah (varsayılan)";
            if (EditorUI::AssetField("##v", path, EditorUI::AssetKind::Image, empty))
                m.setTexture(p.name, path);
            break;
        }
        }
        const float itemH = ImGui::GetItemRectSize().y;
        ImGui::SameLine(0.f, 0.f);
        ImGui::SetCursorPosX(rowX + avail - h);
        if (itemH > h) ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (itemH - h) * 0.5f);
        if (EditorUI::ToolButton("##reset", Icon::Undo, false, overridden, "Varsayılana döndür",
                                 ImVec2(h, h)))
            m.resetParam(p.name);
        else if (changed)
            m.setParam(p.name, v);
        ImGui::PopID();
    }
    if (anyOverridden) {
        EditorUI::Property("");
        if (ImGui::SmallButton("Tümünü varsayılana döndür"))
            for (const ShaderParam& p : sh.info.params) m.resetParam(p.name);
    }
}

void WrapField(const char* id, TextureWrap& wrap) {
    static const char* const kNames[] = { "Kapalı", "Tekrarla", "Aynala" };
    const int picked = EditorUI::Segmented(id, kNames, 3, static_cast<int>(wrap));
    if (picked >= 0) wrap = static_cast<TextureWrap>(picked);
}
} // namespace

void InspectorPanel::draw(Scene* scene, entt::entity& selected,
                          const SceneInspectorInfo* sceneInfo, const Selection* selection) {
    ImGui::Begin("Inspector");

    if (!scene) {
        drawEmptyState(Icon::Monitor, "Sahne hazır değil",
                       "Bir sahne açıldığında seçimin", "özellikleri burada görünecek.");
        ImGui::End();
        return;
    }
    auto& reg = scene->getRegistry();
    if (selected == entt::null || !reg.valid(selected)) {
        drawScene(*scene, sceneInfo);
        ImGui::End();
        return;
    }
    if (selection && selection->multiple()) {
        drawMulti(*scene, selected, selection->items());
        ImGui::End();
        return;
    }
    const entt::entity e = selected;
    const auto& pal = EditorTheme::pal();

    // ── Başlık: tür ikonu + ad ──────────────────────────────────────────
    if (auto* tag = reg.try_get<TagComponent>(e)) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float h = ImGui::GetFrameHeight();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p, ImVec2(p.x + h, p.y + h),
                          EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.16f)), 7.f);
        EditorUI::DrawIcon(dl, ComponentIcons::forEntity(reg, e), ImVec2(p.x + h * 0.5f, p.y + h * 0.5f),
                           h * 0.26f, EditorTheme::U32(pal.accent), 1.6f);
        ImGui::Dummy(ImVec2(h, h));
        ImGui::SameLine();
        // Etkin (C1.1): kapalı nesne çizilmez, script'i ve fiziği durur.
        bool enabled = !reg.all_of<EntityStateComponent>(e) || reg.get<EntityStateComponent>(e).enabled;
        if (ImGui::Checkbox("##enabled", &enabled)) scene->setEnabled(e, enabled);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("Etkin: kapalı nesne (ve çocukları) çizilmez, script'i güncellenmez,\n"
                              "fizik gövdesi devre dışı kalır. Script'ten setEnabled().");
        ImGui::SameLine();
        const bool visibleSelf = !reg.all_of<EntityStateComponent>(e) || reg.get<EntityStateComponent>(e).visible;
        const float eyeW = h * 1.2f;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - eyeW - ImGui::GetStyle().ItemSpacing.x);
        InputTextStd("##name", tag->name);
        const bool nameDone = ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SameLine();
        if (EditorUI::ToolButton("##visible", visibleSelf ? Icon::Eye : Icon::EyeOff, !visibleSelf, true,
                                 visibleSelf ? "Gizle (yalnız çizim; çalışmaya devam eder)" : "Göster",
                                 ImVec2(eyeW, h)))
            scene->setVisible(e, !visibleSelf);
        // Yazma bitince: kardeşte aynı ad varsa numaralanır ("Coin" → "Coin 2").
        if (nameDone) Hierarchy::makeNameUnique(reg, e);
        if (!scene->isEnabledInTree(e) && enabled)
            ImGui::TextDisabled("Bir atası kapalı: bu nesne de çalışmaz.");
        if (Hierarchy::hasDuplicateName(reg, e)) {
            ImGui::PushTextWrapPos(0.f);
            ImGui::TextColored(pal.accent2, "Aynı ebeveynde bu adda başka nesne var: find(\"%s\") hangisini "
                                            "bulacağını bilemez. Hiyerarşi > \"Aynı adları numaralandır\".",
                               tag->name.c_str());
            ImGui::PopTextWrapPos();
        }

        // Gruplar: çipler + ekleme alanı. Script'ten findAllInGroup("ad").
        auto* groups = reg.try_get<GroupComponent>(e);
        std::string removeGroup;
        if (groups) {
            for (const std::string& g : groups->groups) {
                ImGui::PushID(g.c_str());
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.f, 3.f));
                ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::alpha(pal.accent, 0.18f));
                if (ImGui::Button((g + "  ×").c_str())) removeGroup = g;
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Gruptan çıkar");
                ImGui::PopStyleColor();
                ImGui::PopStyleVar();
                ImGui::SameLine();
                ImGui::PopID();
            }
        }
        if (!removeGroup.empty()) groups->remove(removeGroup);
        ImGui::SetNextItemWidth(std::max(90.f, ImGui::GetContentRegionAvail().x));
        if (ImGui::InputTextWithHint("##group", "+ grup ekle (Enter)", m_newGroup,
                                     sizeof(m_newGroup), ImGuiInputTextFlags_EnterReturnsTrue) &&
            m_newGroup[0] != '\0') {
            reg.get_or_emplace<GroupComponent>(e).add(m_newGroup);
            m_newGroup[0] = '\0';
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
            ImGui::SetTooltip("Gruplar, script'lerin nesneleri kümeler hâlinde bulmasını\n"
                              "sağlar: findAllInGroup(\"dusman\"). Kamera takibi de grup kabul eder.");

        // İşleme modu (C1.1): oyun duraklatılınca (pauseGame) kim çalışır.
        static const char* const kModes[] = { "Miras (ebeveyninki)", "Duraklatılabilir", "Her zaman",
                                              "Yalnız duraklatılınca", "Kapalı (işlemez, görünür)" };
        const auto* st = reg.try_get<EntityStateComponent>(e);
        const int mode = st ? static_cast<int>(st->processMode) : 0;
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("İşleme");
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("Oyun pauseGame() ile duraklatılınca bu nesne çalışsın mı:\n"
                              "duraklatma menüsü \"Her zaman\" ya da \"Yalnız duraklatılınca\" olur.");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (EditorUI::BeginCombo("##procmode", kModes[std::clamp(mode, 0, 4)])) {
            for (int i = 0; i < 5; ++i)
                if (ImGui::Selectable(kModes[i], i == mode)) scene->setProcessMode(e, static_cast<ProcessMode>(i));
            ImGui::EndCombo();
        }
        ImGui::Spacing();
    }

    // ── Prefab örneği ───────────────────────────────────────────────────
    // Örneğin içi prefab dosyasından gelir. Kökün bileşenleri burada
    // değiştirilebilir (geçersiz kılma: sahneye yalnız fark yazılır); iç
    // nesneler prefab açılarak düzenlenir.
    const PrefabInstanceComponent* instance = reg.try_get<PrefabInstanceComponent>(e);
    if (instance) {
        const std::string source = instance->source;
        const bool missing = instance->missing;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->ChannelsSplit(2);
        dl->ChannelsSetCurrent(1);
        const float pad = 10.f;
        ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + pad, ImGui::GetCursorPosY() + pad));
        ImGui::BeginGroup();
        const float inner = ImGui::GetContentRegionAvail().x - pad;
        const ImVec2 ic = ImGui::GetCursorScreenPos();
        EditorUI::DrawIcon(dl, Icon::Copy, ImVec2(ic.x + 8.f, ic.y + ImGui::GetTextLineHeight() * 0.5f),
                           6.5f, EditorTheme::U32(missing ? ImVec4(0.93f, 0.38f, 0.35f, 1.f) : pal.accent2),
                           1.6f);
        ImGui::SetCursorScreenPos(ImVec2(ic.x + 22.f, ic.y));
        ImGui::TextUnformatted("Prefab örneği");
        ImGui::PushStyleColor(ImGuiCol_Text, missing ? ImVec4(0.93f, 0.38f, 0.35f, 1.f) : pal.textDim);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + inner);
        ImGui::TextUnformatted(missing ? ("Kaynak dosya bulunamadı: " + source).c_str() : source.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        const float half = (inner - 6.f) * 0.5f;
        if (missing) ImGui::BeginDisabled();
        if (ImGui::Button("Prefab'ı aç", ImVec2(half, 0.f)) && onOpenPrefab) onOpenPrefab(source);
        if (missing) ImGui::EndDisabled();
        ImGui::SameLine(0.f, 6.f);
        bool unpack = ImGui::Button("Bağlantıyı kopar", ImVec2(half, 0.f));
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
            ImGui::SetTooltip("Örnek sıradan nesnelere döner: içi burada düzenlenebilir,\n"
                              "ama prefab'daki değişiklikler artık gelmez.");
        // Bu örnekte prefab'dan farklı bileşenler: çipe tık o bileşeni döndürür.
        const std::vector<std::string> overrides =
            missing ? std::vector<std::string>{} : SceneSerializer::prefabOverrides(*scene, e);
        if (overrides.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, pal.textDim);
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + inner);
            ImGui::TextUnformatted(missing ? "" : "Prefab ile aynı. Aşağıdaki bileşenlerde yapılan "
                                                  "değişiklik yalnız bu örneğe yazılır.");
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
        } else {
            ImGui::TextDisabled("Bu örnekte değişen:");
            std::string revert;
            for (const std::string& key : overrides) {
                const ComponentInfo* info = ComponentRegistry::find(key);
                const std::string label = (info ? info->name : key) + "  ↺";
                ImGui::SameLine(0.f, 4.f);
                if (ImGui::GetCursorPosX() + ImGui::CalcTextSize(label.c_str()).x + 16.f > inner + pad) ImGui::NewLine();
                ImGui::PushID(key.c_str());
                ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::alpha(pal.accent2, 0.22f));
                if (ImGui::SmallButton(label.c_str())) revert = key;
                ImGui::PopStyleColor();
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Prefab'daki haline döndür");
                ImGui::PopID();
            }
            if (ImGui::Button("Tümünü prefab'a döndür", ImVec2(inner, 0.f)))
                SceneSerializer::revertPrefabOverride(*scene, e);
            else if (!revert.empty())
                SceneSerializer::revertPrefabOverride(*scene, e, revert);
        }
        ImGui::EndGroup();
        const ImVec2 gmin = ImGui::GetItemRectMin(), gmax = ImGui::GetItemRectMax();
        const ImVec2 cmin(gmin.x - pad, gmin.y - pad), cmax(gmin.x + inner + pad, gmax.y + pad);
        dl->ChannelsSetCurrent(0);
        dl->AddRectFilled(cmin, cmax, EditorTheme::U32(EditorTheme::alpha(pal.accent2, 0.08f)), 10.f);
        dl->AddRect(cmin, cmax, EditorTheme::U32(EditorTheme::alpha(pal.accent2, 0.35f)), 10.f);
        dl->ChannelsMerge();
        ImGui::SetCursorScreenPos(ImVec2(gmin.x - pad, cmax.y + 8.f));
        ImGui::Dummy(ImVec2(0.f, 0.f));
        if (unpack && onUnpackPrefab) {
            onUnpackPrefab(e);
            instance = reg.try_get<PrefabInstanceComponent>(e);
        }
    }

    // ── Dönüşüm ─────────────────────────────────────────────────────────
    // Ağaçtaki nesnede değerler ebeveyne göredir (Godot'taki gibi); kart bunu söyler.
    std::string parentName;
    if (const entt::entity parent = Hierarchy::parent(reg, e); parent != entt::null)
        if (const auto* pt = reg.try_get<TagComponent>(parent)) parentName = pt->name;
    // Arayüz nesnesinin yeri Arayüz Yerleşimi'ndedir; dönüşüm kullanılmaz.
    if (!reg.all_of<UIRectComponent>(e))
    componentCard<TransformComponent>(reg, e, "tr", Icon::Move, "Dönüşüm", false,
        [&parentName](TransformComponent& t) {
            if (!parentName.empty()) {
                Property("Göre", "Konum, açı ve ölçek bu ebeveyne göredir; ebeveyn "
                                 "hareket edince nesne onunla birlikte gider.");
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("%s (ebeveyn)", parentName.c_str());
            }
            Property("Konum");  EditorUI::DragVec2("##pos", &t.position.x, 1.f);
            Property("Açı");    ImGui::DragFloat("##rot", &t.rotation.z, 0.5f, 0.f, 0.f, "%.1f°");
            Property("Ölçek");  EditorUI::DragVec2("##scale", &t.scale.x, 0.01f, 0.f, 0.f, "%.2f");
        });

    // Kaynağı bulunamayan örnekte bileşenler salt okunurdur (fark hesaplanamaz).
    const bool readOnly = instance != nullptr && instance->missing;
    if (readOnly) ImGui::BeginDisabled();

    // ── Sprite ──────────────────────────────────────────────────────────
    componentCard<SpriteComponent>(reg, e, "sp", true,
        [](SpriteComponent& s) {
            Property("Görsel", "Projeden bir resim seç ya da Proje panelinden sürükle.");
            if (EditorUI::AssetField("##tex", s.texturePath, EditorUI::AssetKind::Image,
                                     "Dokusuz (düz renk)"))
                reloadTexture(s.texturePath, s.textureID, /*whiteWhenEmpty=*/true);
            Property("Renk");
            EditorUI::ColorField("##color", &s.color.x);
            Property("Boyut");  EditorUI::DragVec2("##size", &s.size.x, 1.f, 1.f, 8192.f);
            int w = 0, h = 0;
            if (!s.texturePath.empty() && AssetManager::getTextureSize(s.textureID, w, h)) {
                Property("");
                char lbl[64];
                std::snprintf(lbl, sizeof(lbl), "Görsele eşitle  %d×%d", w, h);
                if (ImGui::Button(lbl, ImVec2(-FLT_MIN, 0.f)))
                    s.size = { static_cast<float>(w) * s.uvSize.x, static_cast<float>(h) * s.uvSize.y };
            }
            Property("Katman", "Büyük katman üstte çizilir.");
            EditorUI::SliderInt("##layer", &s.layer, 0, 15);
            Property("Sıralama noktası", "Y sıralı katmanda (Sahne > Görüntü) önde/arkada olmayı belirleyen\n"
                                         "noktanın merkezden dikey kayması. Ör. ayaklar: -boy/2.");
            ImGui::DragFloat("##sortoff", &s.sortOffset, 0.5f, -4096.f, 4096.f, "%.0f px");
            Property("Aynala");
            {
                const float half = (ImGui::GetContentRegionAvail().x - 4.f) * 0.5f;
                EditorUI::ToggleChip("Yatay", &s.flipX, half);
                ImGui::SameLine(0.f, 4.f);
                EditorUI::ToggleChip("Dikey", &s.flipY, half);
            }
            Property("Sayfa parçası", "Sprite sayfasında gösterilecek bölge (0..1).");
            EditorUI::DragVec2("##uvoff", &s.uvOffset.x, 0.01f, 0.f, 1.f, "%.3f");
            Property("Parça boyutu");
            EditorUI::DragVec2("##uvsize", &s.uvSize.x, 0.01f, -1.f, 1.f, "%.3f");
            Property("Karışım", "Normal: saydamlık.\nToplama: ışık, ateş, parıltı (üst üste bindikçe parlar).\n"
                                "Çıkarma: altındakini karartır.\nÇarpma: gölge ve renklendirme.");
            BlendField("##blend", s.blend);
            Property("Filtre", "Doku: dokunun kendi ayarı.\nKeskin: pixel-art (büyütünce pikseller kare kalır).\n"
                               "Yumuşak: büyütünce de pürüzsüz (HD çizimler).");
            FilterField("##filter", s.filter);
            Property("Tekrar", "Tekrarla/Aynala açıkken doku, Döşeme kadar tekrarlanır\n"
                               "(zemin, duvar, kayan arka plan).");
            WrapField("##wrap", s.wrap);
            if (s.wrap != TextureWrap::Clamp) {
                Property("Döşeme", "Doku sprite üzerinde kaç kez tekrarlansın (x, y).");
                EditorUI::DragVec2("##tiling", &s.tiling.x, 0.05f, 0.01f, 1000.f, "%.2f");
            }
            Property("9 dilim", "Köşeler boyutunu korur, kenarlar ve orta uzar\n"
                                "(panel, çerçeve, buton). Kenar payları doku pikseli.");
            ImGui::Checkbox("##nine", &s.nineSlice);
            if (s.nineSlice) {
                Property("Pay: sol, sağ");
                EditorUI::DragVec2("##nlr", &s.sliceMargins.x, 0.5f, 0.f, 4096.f, "%.0f");
                Property("Pay: alt, üst");
                EditorUI::DragVec2("##nbt", &s.sliceMargins.z, 0.5f, 0.f, 4096.f, "%.0f");
            }
            Property("Normal map", "Işıkların yüzeydeki girinti/çıkıntıları göstermesi için\n"
                                   "(mor-mavi tonlu normal haritası).");
            if (EditorUI::AssetField("##nmap", s.normalMapPath, EditorUI::AssetKind::Image,
                                     "Yok (düz yüzey)"))
                reloadTexture(s.normalMapPath, s.normalMapID, /*whiteWhenEmpty=*/false);
            Property("Işıktan etkilenmez", "Ortam ışığı ve 2D ışıklar bu sprite'ı değiştirmez\n"
                                           "(arayüz, ateş, parlayan nesneler).");
            ImGui::Checkbox("##unshaded", &s.unshaded);
        });

    // ── Metin ───────────────────────────────────────────────────────────
    componentCard<TextComponent>(reg, e, "tx", true,
        [](TextComponent& tx) {
            Property("Yazı", "Çeviri tablosundaki (translations.csv) bir anahtar\n"
                             "yazılırsa oyunda seçili dildeki karşılığı görünür.");
            InputTextStd("##text", tx.text, 512);
            if (Localization::has(tx.text)) {
                Property("Çeviri", "Etkin dildeki karşılık (Oynat > Oyun dili).");
                ImGui::PushTextWrapPos(0.f);
                ImGui::TextDisabled("%s: %s", Localization::language().c_str(),
                                    Localization::translate(tx.text).c_str());
                ImGui::PopTextWrapPos();
            }
            Property("Font");
            if (EditorUI::AssetField("##font", tx.fontPath, EditorUI::AssetKind::Font,
                                     "Font seç"))
                reloadFont(tx);
            Property("Punto");
            ImGui::DragFloat("##fsize", &tx.fontSize, 0.5f, 6.f, 256.f, "%.0f pt");
            if (ImGui::IsItemDeactivatedAfterEdit()) reloadFont(tx);   // sürükleme bitince
            Property("Renk");   EditorUI::ColorField("##tcolor", &tx.color.x);
            Property("Ölçek");  ImGui::DragFloat("##tscale", &tx.scale, 0.01f, 0.05f, 10.f);
            Property("Hizalama");
            ImGui::Checkbox("Ortala", &tx.centered);
            Property("Zengin metin", "[color=#ffcc00]altın[/color], [color=red]…[/color]\n[b]kalın[/b]\n[img]ui/coin.png[/img] satır boyunda simge\nKöşeli parantezin kendisi: [[");
            ImGui::Checkbox("##trich", &tx.rich);
            Property("Satır genişliği", "Bu genişlikte (px) kelime sınırından alt satıra geçer. 0 = kapalı.");
            ImGui::DragFloat("##twrap", &tx.wrapWidth, 2.f, 0.f, 10000.f, tx.wrapWidth > 0.f ? "%.0f px" : "kapalı");
            tx.wrapWidth = std::max(0.f, tx.wrapWidth);
            if (!tx.screenSpace) {
                Property("Katman", "Aynı katmandaki sprite'ların üstünde, daha yüksek katmanların\n"
                                   "altında çizilir (0-15).");
                tx.layer = std::clamp(tx.layer, 0, 15);
                EditorUI::SliderInt("##tlayer", &tx.layer, 0, 15);
                Property("Işıktan etkilenmez", "Karanlık sahnede de kendi renginde görünür\n"
                                               "(başlık, tabela, ipucu).");
                ImGui::Checkbox("##tunshaded", &tx.unshaded);
            }
            Property("Ekrana sabit", "Kamera hareket etse de ekranda aynı yerde durur\n"
                                     "(skor, can, süre). Konum, seçilen köşeden piksel kaymadır.");
            ImGui::Checkbox("##hud", &tx.screenSpace);
            if (tx.screenSpace) {
                struct Anchor { const char* name; glm::vec2 at; };
                static const Anchor kAnchors[] = {
                    { "Sol üst",  { 0.f, 1.f } },   { "Üst orta", { 0.5f, 1.f } },
                    { "Sağ üst",  { 1.f, 1.f } },   { "Sol orta", { 0.f, 0.5f } },
                    { "Orta",     { 0.5f, 0.5f } }, { "Sağ orta", { 1.f, 0.5f } },
                    { "Sol alt",  { 0.f, 0.f } },   { "Alt orta", { 0.5f, 0.f } },
                    { "Sağ alt",  { 1.f, 0.f } },
                };
                const char* current = "Özel";
                for (const Anchor& a : kAnchors) if (a.at == tx.anchor) current = a.name;
                Property("Ekran köşesi");
                ImGui::SetNextWindowSizeConstraints(ImVec2(0.f, 0.f), ImVec2(FLT_MAX, FLT_MAX));   // ızgara sığsın
                if (EditorUI::BeginCombo("##anchor", current)) {
                    // 3 × 3 ızgara: karo, ekranın o noktasını gösterir.
                    for (int i = 0; i < 9; ++i) {
                        if (i % 3) ImGui::SameLine(0.f, 4.f);
                        if (anchorTile(kAnchors[i].name, pointArea(kAnchors[i].at), kAnchors[i].at == tx.anchor,
                                       kAnchors[i].name)) {
                            tx.anchor = kAnchors[i].at;
                            ImGui::CloseCurrentPopup();
                        }
                    }
                    ImGui::EndCombo();
                }
            }
        });

    componentCard<AnimationPlayerComponent>(reg, e, "animp", true,
        [](AnimationPlayerComponent& ap) {
            Property("Animasyonlar", "Zaman çizelgesinde (Animasyon paneli) düzenlenir.");
            std::string names;
            for (const AnimationClip& c : ap.animations) names += (names.empty() ? "" : ", ") + c.name;
            ImGui::PushTextWrapPos(0.f);
            ImGui::TextDisabled("%s", names.empty() ? "yok" : names.c_str());
            ImGui::PopTextWrapPos();
            Property("Açılışta çal", "Sahne açılınca kendiliğinden başlayan animasyon.");
            if (EditorUI::BeginCombo("##autoplay", ap.autoplay.empty() ? "Yok" : ap.autoplay.c_str())) {
                if (ImGui::Selectable("Yok", ap.autoplay.empty())) ap.autoplay.clear();
                for (const AnimationClip& c : ap.animations)
                    if (ImGui::Selectable(c.name.c_str(), ap.autoplay == c.name)) ap.autoplay = c.name;
                ImGui::EndCombo();
            }
            Property("Hız", "1 = normal, 2 = iki kat hızlı, -1 = geriye.");
            ImGui::DragFloat("##aspeed", &ap.speed, 0.01f, -10.f, 10.f, "%.2f");
        },
        [this](AnimationPlayerComponent&) {
            if (ImGui::Button("Zaman çizelgesini aç", ImVec2(-FLT_MIN, 0.f)) && onOpenAnimation)
                onOpenAnimation();
        });

    // Animasyon durum makinesi (C3.2): ayrıntı Durum Makinesi panelinde.
    componentCard<AnimationTreeComponent>(reg, e, "animtree", true,
        [&](AnimationTreeComponent& tree) {
            Property("Etkin", "Kapalıyken durum makinesi animasyonlara karışmaz.");
            ImGui::Checkbox("##treeactive", &tree.active);
            Property("Başlangıç", "Sahne açılınca girilen durum.");
            if (EditorUI::BeginCombo("##treestart", tree.start.empty() ? "İlk durum" : tree.start.c_str())) {
                for (const AnimState& s : tree.states)
                    if (ImGui::Selectable(s.name.c_str(), tree.start == s.name)) tree.start = s.name;
                ImGui::EndCombo();
            }
            Property("Durumlar");
            std::string names;
            for (const AnimState& s : tree.states) names += (names.empty() ? "" : ", ") + s.name;
            ImGui::PushTextWrapPos(0.f);
            ImGui::TextDisabled("%s", names.empty() ? "yok" : names.c_str());
            ImGui::PopTextWrapPos();
            if (!tree.params.empty()) {
                Property("Parametreler", "Script'ler yazar: setAnimParam, setAnimFlag, fireAnimTrigger.");
                std::string params;
                for (size_t i = 0; i < tree.params.size(); ++i) {
                    const float v = i < tree.values.size() ? tree.values[i] : tree.params[i].value;
                    char item[96];
                    if (tree.params[i].type == AnimParamType::Float)
                        std::snprintf(item, sizeof(item), "%s = %.2f", tree.params[i].name.c_str(), v);
                    else
                        std::snprintf(item, sizeof(item), "%s = %s", tree.params[i].name.c_str(), v > 0.5f ? "açık" : "kapalı");
                    params += (params.empty() ? "" : ", ") + std::string(item);
                }
                ImGui::PushTextWrapPos(0.f);
                ImGui::TextDisabled("%s", params.c_str());
                ImGui::PopTextWrapPos();
            }
            if (const AnimState* s = tree.currentState(); s && tree.started) {
                Property("Şu an");
                ImGui::TextUnformatted(s->name.c_str());
            }
        },
        [this](AnimationTreeComponent&) {
            if (ImGui::Button("Durum makinesini aç", ImVec2(-FLT_MIN, 0.f)) && onOpenAnimationTree)
                onOpenAnimationTree();
        });

    // ── Arayüz (UI) ─────────────────────────────────────────────────────
    componentCard<UIRectComponent>(reg, e, "uir", true,
        [&](UIRectComponent& r) {
            const entt::entity parent = Hierarchy::parent(reg, e);
            const bool managed = parent != entt::null && reg.all_of<UIContainerComponent>(parent);
            if (managed) {
                Property("Konum", "Kapsayıcının içindeki nesneyi kapsayıcı dizer;\n"
                                  "boyutu en küçük boyuttan ve Genişle'den gelir.");
                ImGui::TextDisabled("Kapsayıcı yerleştiriyor");
            } else {
                static const char* kPresets[] = {
                    "Sol üst", "Üst orta", "Sağ üst", "Sol orta", "Ortada", "Sağ orta",
                    "Sol alt", "Alt orta", "Sağ alt", "Tam ekran", "Üst şerit", "Alt şerit",
                    "Sol şerit", "Sağ şerit" };
                Property("Hazır konum", "Kutuyu ekranın (ya da ebeveyn kutunun) bir yerine\n"
                                        "tutturur; pencere büyüse de orada kalır.");
                ImGui::SetNextWindowSizeConstraints(ImVec2(0.f, 0.f), ImVec2(FLT_MAX, FLT_MAX));   // ızgara sığsın
                if (EditorUI::BeginCombo("##preset", "Seç...")) {
                    // İki grup: ekranın dokuz noktası (3 × 3) ve kenar boyu şeritler.
                    static const glm::vec2 kPoints[9] = { { 0.f, 1.f }, { 0.5f, 1.f }, { 1.f, 1.f },
                                                          { 0.f, 0.5f }, { 0.5f, 0.5f }, { 1.f, 0.5f },
                                                          { 0.f, 0.f }, { 0.5f, 0.f }, { 1.f, 0.f } };
                    static const glm::vec4 kStrips[5] = { { 0.f, 0.f, 1.f, 1.f }, { 0.f, 0.7f, 1.f, 1.f },
                                                          { 0.f, 0.f, 1.f, 0.3f }, { 0.f, 0.f, 0.3f, 1.f },
                                                          { 0.7f, 0.f, 1.f, 1.f } };
                    auto tile = [&](int i, const glm::vec4& area) {
                        if (anchorTile(kPresets[i], area, false, kPresets[i])) {
                            applyUIPreset(r, i);
                            ImGui::CloseCurrentPopup();
                        }
                    };
                    ImGui::TextDisabled("Nokta");
                    for (int i = 0; i < 9; ++i) {
                        if (i % 3) ImGui::SameLine(0.f, 4.f);
                        tile(i, pointArea(kPoints[i]));
                    }
                    ImGui::Spacing();
                    ImGui::TextDisabled("Şerit ve tam ekran");
                    for (int i = 0; i < 5; ++i) {
                        if (i % 3) ImGui::SameLine(0.f, 4.f);
                        tile(9 + i, kStrips[i]);
                    }
                    ImGui::EndCombo();
                }
                Property("Çapa (sol alt)", "Ebeveyn kutusunda 0..1: (0,0) sol alt, (1,1) sağ üst.");
                ImGui::DragFloat2("##amin", &r.anchorMin.x, 0.01f, 0.f, 1.f, "%.2f");
                Property("Çapa (sağ üst)");
                ImGui::DragFloat2("##amax", &r.anchorMax.x, 0.01f, 0.f, 1.f, "%.2f");
                Property("Sol alt kayma", "Köşelerin çapa noktalarından uzaklığı (UI birimi).");
                ImGui::DragFloat2("##omin", &r.offsetMin.x, 1.f, 0.f, 0.f, "%.0f");
                Property("Sağ üst kayma");
                ImGui::DragFloat2("##omax", &r.offsetMax.x, 1.f, 0.f, 0.f, "%.0f");
            }
            Property("En küçük boyut");
            ImGui::DragFloat2("##minsize", &r.minSize.x, 1.f, 0.f, 8192.f, "%.0f");
            Property("Genişle", "Kapsayıcıda artan yeri paylaşır (yatay / dikey).");
            ImGui::Checkbox("Yatay##ex", &r.expandX);
            ImGui::SameLine();
            ImGui::Checkbox("Dikey##ey", &r.expandY);
            Property("Görünür", "Gizliyken kendisi ve içindekiler çizilmez, tıklanmaz.");
            ImGui::Checkbox("##visible", &r.visible);
            static const char* kFilters[] = { "Yakala", "Geçir", "Yok say" };
            Property("Fare", "Yakala: altındakiler (ve oyun) tıklamayı almaz.\n"
                             "Geçir: kendisi de alttakiler de alır.\n"
                             "Yok say: fareyi görmez (etiket, kapsayıcı).");
            if (EditorUI::BeginCombo("##mfilter", kFilters[static_cast<int>(r.mouseFilter)])) {
                for (int i = 0; i < 3; ++i)
                    if (ImGui::Selectable(kFilters[i], static_cast<int>(r.mouseFilter) == i))
                        r.mouseFilter = static_cast<UIMouseFilter>(i);
                ImGui::EndCombo();
            }
            Property("Açılınca odaklan", "Görünür olunca klavye/gamepad odağını alır:\n"
                                         "menünün ilk düğmesi (ok tuşları + Enter hemen çalışır).");
            ImGui::Checkbox("##autofocus", &r.autoFocus);
            Property("İpucu", "Fare üstünde yarım saniye bekleyince çıkan açıklama.\n"
                              "Çeviri anahtarı da olabilir. Boşsa yok.");
            InputTextStd("##tooltip", r.tooltip, 256);
        });

    componentCard<UILineEditComponent>(reg, e, "uiedit", true,
        [](UILineEditComponent& le) {
            Property("Yazı", "Başlangıç yazısı. Oyunda script uiText(\"ad\") ile okur.");
            InputTextStd("##etext", le.text, 512);
            Property("Boşken", "Yazı yokken soluk görünen ipucu (çeviri anahtarı olabilir).");
            InputTextStd("##eph", le.placeholder, 256);
            fontFields(le.fontPath, le.fontSize, le.textColor);
            Property("Boşken rengi"); EditorUI::ColorField("##ephc", &le.placeholderColor.x);
            Property("Zemin");        EditorUI::ColorField("##ebox", &le.boxColor.x);
            Property("Çerçeve");      EditorUI::ColorField("##eborder", &le.borderColor.x);
            Property("Yazarken çerçeve"); EditorUI::ColorField("##efocus", &le.focusColor.x);
            Property("Köşe yarıçapı"); ImGui::DragFloat("##erad", &le.cornerRadius, 0.25f, 0.f, 60.f, "%.1f");
            Property("En çok harf", "0 = sınırsız.");
            ImGui::DragInt("##emax", &le.maxLength, 1.f, 0, 10000);
            le.maxLength = std::max(0, le.maxLength);
            Property("Parola", "Harfler • olarak görünür (kopyalanamaz).");
            ImGui::Checkbox("##esecret", &le.secret);
            Property("Devre dışı"); ImGui::Checkbox("##edis", &le.disabled);
        });

    componentCard<UIThemeComponent>(reg, e, "uitheme", true,
        [](UIThemeComponent& tc) {
            Property("Tema dosyası", "Bu nesneye ve bütün alt arayüz nesnelerine uygulanır. Kontrolde\n"
                                     "değiştirilmiş alanlar temayı ezer; varsayılanda kalanlar temadan gelir.");
            if (EditorUI::AssetField("##theme", tc.themePath, EditorUI::AssetKind::Theme, "Tema seç"))
                UIThemes::forget(tc.themePath);
            Property("");
            if (ImGui::Button("Yeni tema dosyası")) {
                // Varsayılan görünümle doldurulmuş bir tema: alanları buradan değiştirilir.
                namespace fs = std::filesystem;
                std::string path = "arayuz.theme.json";
                for (int i = 2; fs::exists(fs::u8path(path)); ++i) path = "arayuz" + std::to_string(i) + ".theme.json";
                UITheme t;
                t.font = EntityTemplates::defaultFontPath();
                t.fontSize = 24.f;
                t.hasTextColor = t.hasAccent = t.hasPanel = t.hasButton = t.hasButtonText = t.hasField = true;
                t.panel = UIPanelComponent{}.style;
                const UIButtonComponent b;
                t.buttonNormal = b.normal;
                t.buttonHover = b.hover;
                t.buttonPressed = b.pressed;
                if (FileUtil::writeFileAtomically(fs::u8path(path), UIThemes::toJson(t))) tc.themePath = path;
            }
            const UITheme* loaded = UIThemes::load(tc.themePath);
            if (!loaded) return;
            // Temanın temel alanları yerinde düzenlenir; her değişiklik dosyaya yazılır.
            UITheme t = *loaded;
            bool changed = false;
            Property("Yazı tipi");
            changed |= EditorUI::AssetField("##thfont", t.font, EditorUI::AssetKind::Font, "Yok");
            Property("Punto");
            changed |= ImGui::DragFloat("##thsize", &t.fontSize, 0.5f, 0.f, 200.f, t.fontSize > 0.f ? "%.0f" : "kontrolünki");
            Property("Yazı rengi");   if (EditorUI::ColorField("##thtext", &t.textColor.x)) { t.hasTextColor = true; changed = true; }
            Property("Vurgu", "Odak çerçevesi, onay işareti, kaydırıcı dolgusu, seçili sekme.");
            if (EditorUI::ColorField("##thaccent", &t.accent.x)) { t.hasAccent = true; changed = true; }
            Property("Panel");        if (EditorUI::ColorField("##thpanel", &t.panel.color.x)) { t.hasPanel = true; changed = true; }
            Property("Panel köşesi"); if (ImGui::DragFloat("##thprad", &t.panel.cornerRadius, 0.25f, 0.f, 60.f, "%.1f")) { t.hasPanel = true; changed = true; }
            Property("Düğme");        if (EditorUI::ColorField("##thbn", &t.buttonNormal.color.x)) { t.hasButton = true; changed = true; }
            Property("Düğme (üzeri)"); if (EditorUI::ColorField("##thbh", &t.buttonHover.color.x)) { t.hasButton = true; changed = true; }
            Property("Düğme (basılı)"); if (EditorUI::ColorField("##thbp", &t.buttonPressed.color.x)) { t.hasButton = true; changed = true; }
            Property("Düğme köşesi");
            if (ImGui::DragFloat("##thbrad", &t.buttonNormal.cornerRadius, 0.25f, 0.f, 60.f, "%.1f")) {
                t.buttonHover.cornerRadius = t.buttonPressed.cornerRadius = t.buttonNormal.cornerRadius;
                t.hasButton = true;
                changed = true;
            }
            Property("Düğme yazısı"); if (EditorUI::ColorField("##thbt", &t.buttonText.x)) { t.hasButtonText = true; changed = true; }
            Property("Kutu", "Metin kutusu, onay kutusu ve kaydırıcı yolu, açık liste zemini.");
            if (EditorUI::ColorField("##thfield", &t.fieldColor.x)) { t.hasField = true; changed = true; }
            Property("Kutu çerçevesi"); if (EditorUI::ColorField("##thfb", &t.fieldBorder.x)) { t.hasField = true; changed = true; }
            if (changed && FileUtil::writeFileAtomically(std::filesystem::u8path(tc.themePath), UIThemes::toJson(t)))
                UIThemes::forget(tc.themePath);
        });

    componentCard<UIDropdownComponent>(reg, e, "uidrop", true,
        [](UIDropdownComponent& d) {
            Property("Seçenekler", "Satır başına bir seçenek (çeviri anahtarı olabilir).");
            InputTextMultilineStd("##ditems", d.items, ImVec2(-FLT_MIN, ImGui::GetTextLineHeight() * 5.f));
            const int count = static_cast<int>(d.itemList().size());
            Property("Seçili", "Başlangıçta seçili seçeneğin sırası (0'dan).");
            ImGui::DragInt("##dsel", &d.selected, 0.1f, 0, std::max(0, count - 1));
            d.selected = std::clamp(d.selected, 0, std::max(0, count - 1));
            fontFields(d.fontPath, d.fontSize, d.textColor);
            Property("Zemin");          EditorUI::ColorField("##dbox", &d.boxColor.x);
            Property("Üzerindeyken");   EditorUI::ColorField("##dhover", &d.hoverColor.x);
            Property("Liste zemini");   EditorUI::ColorField("##dlist", &d.listColor.x);
            Property("Vurgu");          EditorUI::ColorField("##dhl", &d.highlightColor.x);
            Property("Köşe yarıçapı");  ImGui::DragFloat("##drad", &d.cornerRadius, 0.25f, 0.f, 60.f, "%.1f");
            Property("Devre dışı");     ImGui::Checkbox("##ddis", &d.disabled);
        });

    componentCard<UITabsComponent>(reg, e, "uitabs", true,
        [](UITabsComponent& t) {
            Property("Sayfalar", "Bu nesnenin arayüz çocuklarının her biri bir sayfadır;\n"
                                 "sekme başlığı çocuğun adıdır (çeviri anahtarı olabilir).");
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%d sayfa", static_cast<int>(t.titles.size()));
            Property("Seçili", "Başlangıçta açık sayfanın sırası (0'dan).");
            ImGui::DragInt("##tcur", &t.current, 0.1f, 0, std::max(0, static_cast<int>(t.titles.size()) - 1));
            t.current = std::max(0, t.current);
            fontFields(t.fontPath, t.fontSize, t.textColor);
            Property("Sekme");          EditorUI::ColorField("##ttab", &t.tabColor.x);
            Property("Seçili sekme");   EditorUI::ColorField("##tact", &t.activeColor.x);
            Property("Üzerindeyken");   EditorUI::ColorField("##thov", &t.hoverColor.x);
            Property("Çubuk yüksekliği"); ImGui::DragFloat("##th", &t.tabHeight, 0.5f, 8.f, 200.f, "%.0f");
        });

    componentCard<UIScrollComponent>(reg, e, "uiscroll", true,
        [](UIScrollComponent& sc) {
            Property("Yönler", "İçerik bu yönde kutudan büyükse kaydırılır. İçine tam kaplayan\n"
                               "bir dikey kutu koyun; uzun listeler, ayar sayfaları, günlük.");
            ImGui::Checkbox("Dikey##sv", &sc.vertical);
            ImGui::SameLine();
            ImGui::Checkbox("Yatay##sh", &sc.horizontal);
            Property("Tekerlek adımı");
            ImGui::DragFloat("##swheel", &sc.wheelStep, 1.f, 1.f, 1000.f, "%.0f");
            Property("Çubuk kalınlığı", "0 = çubuk görünmez (tekerlek ve odak yine kaydırır).");
            ImGui::DragFloat("##sbar", &sc.barWidth, 0.25f, 0.f, 40.f, "%.1f");
            Property("Çubuk rengi"); EditorUI::ColorField("##sbarc", &sc.barColor.x);
            Property("Odağı izle", "Klavye/gamepad odağı görünmeyen bir kontrole geçince oraya kaydırır.");
            ImGui::Checkbox("##sfollow", &sc.followFocus);
        });

    componentCard<UIContainerComponent>(reg, e, "uic", true,
        [](UIContainerComponent& c) {
            static const char* kTypes[] = { "Dikey kutu", "Yatay kutu", "Izgara", "Ortala", "Kenar boşluğu" };
            Property("Tür", "İçine konan arayüz nesnelerini dizer.");
            if (EditorUI::BeginCombo("##ctype", kTypes[static_cast<int>(c.type)])) {
                for (int i = 0; i < 5; ++i)
                    if (ImGui::Selectable(kTypes[i], static_cast<int>(c.type) == i))
                        c.type = static_cast<UIContainerComponent::Type>(i);
                ImGui::EndCombo();
            }
            Property("Aralık");
            ImGui::DragFloat("##spacing", &c.spacing, 0.5f, 0.f, 512.f, "%.0f");
            Property("İç boşluk", "Sol, üst, sağ, alt.");
            ImGui::DragFloat4("##pad", &c.padding.x, 0.5f, 0.f, 1024.f, "%.0f");
            if (c.type == UIContainerComponent::Type::Grid) {
                Property("Sütun");
                ImGui::DragInt("##cols", &c.columns, 0.1f, 1, 64);
            }
            if (c.type == UIContainerComponent::Type::VBox)
                { Property("Hizalama"); alignCombo("##calign", c.align, "Üstten", "Ortadan", "Alttan"); }
            else if (c.type == UIContainerComponent::Type::HBox)
                { Property("Hizalama"); alignCombo("##calign", c.align, "Soldan", "Ortadan", "Sağdan"); }
        });

    componentCard<UIPanelComponent>(reg, e, "uip", true,
        [](UIPanelComponent& p) { styleFields("##panel", p.style); });

    componentCard<UILabelComponent>(reg, e, "uil", true,
        [](UILabelComponent& l) {
            Property("Yazı", "Çeviri anahtarı da olabilir (translations.csv).");
            InputTextStd("##ltext", l.text, 512);
            if (Localization::has(l.text)) {
                Property("Çeviri");
                ImGui::TextDisabled("%s: %s", Localization::language().c_str(),
                                    Localization::translate(l.text).c_str());
            }
            fontFields(l.fontPath, l.fontSize, l.color);
            Property("Yatay");  alignCombo("##lh", l.hAlign, "Sol", "Orta", "Sağ");
            Property("Dikey");  alignCombo("##lv", l.vAlign, "Alt", "Orta", "Üst");
            Property("Satır kaydır", "Kutuya sığmayan yazı kelime sınırından alt satıra geçer.");
            ImGui::Checkbox("##wrap", &l.wrap);
            Property("Kutuya sığdır", "Sığmayan yazı küçültülür; kutu yazıya göre büyümez.");
            ImGui::Checkbox("##lfit", &l.fit);
            Property("Zengin metin", "[color=#ffcc00]altın[/color], [color=red]…[/color]\n[b]kalın[/b]\n[img]ui/coin.png[/img] satır boyunda simge\nKöşeli parantezin kendisi: [[");
            ImGui::Checkbox("##lrich", &l.rich);
        });

    componentCard<UIImageComponent>(reg, e, "uii", true,
        [](UIImageComponent& im) {
            Property("Resim");
            if (EditorUI::AssetField("##img", im.texturePath, EditorUI::AssetKind::Image, "Resim seç"))
                im.textureID = 0;
            Property("Renk");             EditorUI::ColorField("##icol", &im.color.x);
            Property("En-boy oranını koru"); ImGui::Checkbox("##aspect", &im.keepAspect);
        });

    componentCard<UIButtonComponent>(reg, e, "uib", true,
        [](UIButtonComponent& b) {
            Property("Yazı", "Script: onClick(\"Nesne adı\", ...) ya da buttonPressed(...).");
            InputTextStd("##btext", b.text, 256);
            fontFields(b.fontPath, b.fontSize, b.textColor);
            Property("Devre dışı");     ImGui::Checkbox("##bdis", &b.disabled);
            Property("Aç / kapa", "Basınca açık kalır, yeniden basınca kapanır.");
            ImGui::Checkbox("##btoggle", &b.toggleMode);
            if (b.toggleMode) { ImGui::SameLine(); ImGui::Checkbox("Açık##btoggled", &b.toggled); }
            Property("Tıklama sesi");
            EditorUI::AssetField("##bsound", b.clickSound, EditorUI::AssetKind::Audio, "Sessiz");
            Property("Girdi eylemi", "Ekran düğmesi: fare ya da bir parmak üstündeyken bu eylem basılı\n"
                                     "sayılır (dokunmatik kontroller). Birden çok parmak birden çok düğmeye basar.");
            if (EditorUI::BeginCombo("##baction", b.action.empty() ? "(yok)" : b.action.c_str())) {
                if (ImGui::Selectable("(yok)", b.action.empty())) b.action.clear();
                // İki grup: oyunun eylemleri ve arayüz gezinme eylemleri (ui_*).
                const std::vector<std::string> names = InputMap::actionNames();
                for (const bool ui : { false, true }) {
                    bool header = false;
                    for (const std::string& name : names) {
                        if ((name.rfind("ui_", 0) == 0) != ui) continue;
                        if (!header) {
                            ImGui::SeparatorText(ui ? "Arayüz gezinme" : "Oyun");
                            header = true;
                        }
                        if (ImGui::Selectable(name.c_str(), name == b.action)) b.action = name;
                    }
                }
                ImGui::EndCombo();
            }
            Property("Odak çerçevesi", "Klavye/gamepad ile seçiliyken çevresindeki çizgi.");
            EditorUI::ColorField("##bfocus", &b.focusColor.x);
            static int state = 0;
            static const char* kStates[] = { "Normal", "Üzerinde", "Basılı", "Devre dışı" };
            Property("Görünüm", "Düzenlenecek durum.");
            if (EditorUI::BeginCombo("##bstate", kStates[state])) {
                for (int i = 0; i < 4; ++i)
                    if (ImGui::Selectable(kStates[i], state == i)) state = i;
                ImGui::EndCombo();
            }
            UIStyle* styles[4] = { &b.normal, &b.hover, &b.pressed, &b.disabledStyle };
            styleFields("##bstyle", *styles[state]);
        });

    componentCard<UIProgressBarComponent>(reg, e, "uipb", true,
        [](UIProgressBarComponent& p) {
            Property("Değer");
            ImGui::SliderFloat("##pval", &p.value, std::min(p.minValue, p.maxValue),
                               std::max(p.minValue, p.maxValue), "%.1f");
            Property("En az");   ImGui::DragFloat("##pmin", &p.minValue, 0.5f);
            Property("En çok");  ImGui::DragFloat("##pmax", &p.maxValue, 0.5f);
            Property("Dolgu rengi"); EditorUI::ColorField("##pfill", &p.fillColor.x);
            Property("Dikey");   ImGui::Checkbox("##pvert", &p.vertical);
            Property("Yüzde yaz"); ImGui::Checkbox("##ppct", &p.showPercent);
            if (p.showPercent) fontFields(p.fontPath, p.fontSize, p.textColor);
            styleFields("##pbg", p.background);
        });

    componentCard<UISliderComponent>(reg, e, "uis", true,
        [](UISliderComponent& sl) {
            Property("Değer");
            ImGui::SliderFloat("##sval", &sl.value, std::min(sl.minValue, sl.maxValue),
                               std::max(sl.minValue, sl.maxValue), "%.2f");
            Property("En az");  ImGui::DragFloat("##smin", &sl.minValue, 0.5f);
            Property("En çok"); ImGui::DragFloat("##smax", &sl.maxValue, 0.5f);
            Property("Adım", "0 = sürekli.");
            ImGui::DragFloat("##sstep", &sl.step, 0.05f, 0.f, 1000.f, "%.2f");
            Property("Ray rengi");      EditorUI::ColorField("##strack", &sl.trackColor.x);
            Property("Dolgu rengi");    EditorUI::ColorField("##sfill", &sl.fillColor.x);
            Property("Tutamak rengi");  EditorUI::ColorField("##sknob", &sl.knobColor.x);
            Property("Devre dışı");     ImGui::Checkbox("##sdis", &sl.disabled);
        });

    componentCard<UICheckBoxComponent>(reg, e, "uicb", true,
        [](UICheckBoxComponent& c) {
            Property("Yazı");        InputTextStd("##ctext", c.text, 256);
            fontFields(c.fontPath, c.fontSize, c.textColor);
            Property("İşaretli");    ImGui::Checkbox("##cchk", &c.checked);
            Property("Devre dışı");  ImGui::Checkbox("##cdis", &c.disabled);
            Property("Kutu rengi");  EditorUI::ColorField("##cbox", &c.boxColor.x);
            Property("İşaret rengi"); EditorUI::ColorField("##cmark", &c.checkColor.x);
        });

    // ── Kamera ──────────────────────────────────────────────────────────
    componentCard<CameraComponent>(reg, e, "cam", true,
        [](CameraComponent& c) {
            Property("Ana kamera", "Oyun bu kameradan görünür.");
            ImGui::Checkbox("##primary", &c.primary);
            Property("Yakınlaştırma"); ImGui::DragFloat("##zoom", &c.zoom, 0.01f, 0.05f, 16.f, "%.2f×");
            Property("Takip et", "Bir nesnenin ADI ya da GRUP adı. Boşsa kamera sabit durur.");
            InputTextStd("##follow", c.followTag);
            if (!c.followTag.empty()) {
                Property("Takip kayması"); EditorUI::DragVec2("##foff", &c.followOffset.x, 1.f);
                Property("Yumuşaklık", "0 = anında. Büyüdükçe daha yumuşak (saniye).");
                ImGui::DragFloat("##smooth", &c.followSmoothing, 0.01f, 0.f, 2.f, "%.2f sn");
                Property("Öne bakma", "Hedefin gittiği yönde bu kadar ilerisi gösterilir (px; x ve y ayrı).\n"
                                      "Hızlı platform oyununda önünü görmek için. 0 = kapalı.");
                EditorUI::DragVec2("##look", &c.lookAhead.x, 1.f, 0.f, 2000.f);
                if (c.lookAhead.x != 0.f || c.lookAhead.y != 0.f) {
                    Property("Bakış hızı", "Hedef bu hıza varınca öne bakma tam değerine ulaşır.");
                    ImGui::DragFloat("##lookspd", &c.lookAheadSpeed, 1.f, 1.f, 5000.f, "%.0f px/sn");
                    Property("Bakış süresi", "Öne bakmanın yeni yöne geçme süresi (yumuşatma).");
                    ImGui::DragFloat("##looksm", &c.lookAheadSmoothing, 0.01f, 0.f, 3.f, "%.2f sn");
                }
                Property("Ölü bölge", "Hedef kamera merkezinden bu yarı boyut içinde kaldıkça kamera\n"
                                      "kımıldamaz (px; x ve y ayrı). Küçük zıplamalarda ekran sallanmaz.");
                EditorUI::DragVec2("##dead", &c.deadZone.x, 1.f, 0.f, 2000.f);
            }
            Property("Sınırlar", "Seviyenin sınırları: kameranın gördüğü alan bu dikdörtgenin dışına taşmaz.");
            ImGui::Checkbox("##limits", &c.useLimits);
            if (c.useLimits) {
                Property("En az (x, y)"); EditorUI::DragVec2("##lmin", &c.limits.x, 4.f);
                Property("En çok (x, y)"); EditorUI::DragVec2("##lmax", &c.limits.z, 4.f);
            }
        });

    // ── Işık 2D ─────────────────────────────────────────────────────────
    componentCard<CanvasLayerComponent>(reg, e, "canvas", true,
        [](CanvasLayerComponent& c) {
            Property("Sıra", "Birden çok tuval katmanında küçük olan önce çizilir. Hepsi dünyanın\n"
                             "ve ekran efektlerinin üstünde, arayüzün altındadır.");
            ImGui::DragInt("##clorder", &c.layer, 0.1f, -100, 100);
            Property("Kamerayla kay", "Kapalı: çocuklar ekranın piksel uzayında (sol alt köken) sabit durur.\n"
                                      "Açık: dünyada kamerayla kayar ama dünyanın üstünde ayrı çizilir.");
            ImGui::Checkbox("##clfollow", &c.followCamera);
            ImGui::TextDisabled("Çocuklar: Sprite, Çokgen, Çizgi, Metin (ışıksız).");
        });

    // ── Alt görüntü ─────────────────────────────────────────────────────
    const std::string viewName = reg.all_of<TagComponent>(e) ? reg.get<TagComponent>(e).name : std::string();
    componentCard<SubViewportComponent>(reg, e, "subviewport", true,
        [&reg](SubViewportComponent& v) {
            Property("Boyut (px)", "Dokunun genişliği ve yüksekliği.");
            int size[2] = { v.width, v.height };
            if (ImGui::DragInt2("##svsize", size, 1.f, 1, 4096)) {
                v.width = std::clamp(size[0], 1, 4096);
                v.height = std::clamp(size[1], 1, 4096);
            }
            Property("Kamera", "Boş: bu nesnenin konumundan, aşağıdaki yakınlıkla bakar (nesneyi\n"
                               "oyuncunun çocuğu yaparsan onu izler). Bir kameranın adı: o kameranın gözünden.");
            if (EditorUI::BeginCombo("##svcam", v.camera.empty() ? "(bu nesne)" : v.camera.c_str())) {
                if (ImGui::Selectable("(bu nesne)", v.camera.empty())) v.camera.clear();
                reg.view<const CameraComponent, const TagComponent>().each(
                    [&](const CameraComponent&, const TagComponent& tag) {
                        if (ImGui::Selectable(tag.name.c_str(), tag.name == v.camera)) v.camera = tag.name;
                    });
                ImGui::EndCombo();
            }
            if (v.camera.empty()) {
                Property("Yakınlık", "Küçük değer daha geniş alan gösterir (mini harita ~0.2).");
                ImGui::DragFloat("##svzoom", &v.zoom, 0.005f, 0.01f, 10.f, "%.3f");
            }
            static const char* kUpdates[] = { "Her kare", "Bir kez", "Kapalı" };
            Property("Güncelleme", "Bir kez: ilk karede çizilir, script refresh() ile yeniden çizdirir.");
            if (const int k = EditorUI::Segmented("##svupd", kUpdates, 3, static_cast<int>(v.update)); k >= 0) {
                v.update = static_cast<SubViewportComponent::Update>(k);
                v.refresh();
            }
            static const char* kBackgrounds[] = { "Sahne", "Saydam", "Renk" };
            Property("Arka plan");
            if (const int k = EditorUI::Segmented("##svbg", kBackgrounds, 3, static_cast<int>(v.background)); k >= 0)
                v.background = static_cast<SubViewportComponent::Background>(k);
            if (v.background == SubViewportComponent::Background::Color) {
                Property("Renk");
                ImGui::ColorEdit4("##svclear", &v.clearColor.x, ImGuiColorEditFlags_NoInputs);
            }
            Property("Ekran efektleri", "Sahnenin parlama, renk ayarı ve vinyeti bu görüntüye de uygulanır.");
            ImGui::Checkbox("##svpost", &v.postEffects);
            Property("Arayüzü çiz", "Sahnenin arayüzü bu görüntüye de çizilir (mini haritada kapalı).");
            ImGui::Checkbox("##svui", &v.drawUI);
        },
        [&viewName](SubViewportComponent& v) {
            const std::string path = std::string(SubViewports::kPrefix) + viewName;
            if (const unsigned tex = AssetManager::loadTexture(path)) {
                const float w = ImGui::GetContentRegionAvail().x;
                const float h = w * static_cast<float>(v.height) / static_cast<float>(std::max(1, v.width));
                // Hedef dokular alt-sol kökenli: V ters.
                ImGui::Image((ImTextureID)ImGuiBackend::textureId(tex), ImVec2(w, std::min(h, w)), ImVec2(0, 1), ImVec2(1, 0));
            }
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped("Göstermek için sprite, çokgen, arayüz resmi ya da materyal dokusunun görseli:");
            ImGui::PopStyleColor();
            ImGui::TextUnformatted(path.c_str());
            if (v.update == SubViewportComponent::Update::Once && ImGui::SmallButton("Yeniden çiz")) v.refresh();
        });

    componentCard<Light2DComponent>(reg, e, "light", true,
        [](Light2DComponent& l) {
            Property("Açık");     ImGui::Checkbox("##lon", &l.enabled);
            Property("Renk");     ColorField3("##lcol", l.color);
            Property("Enerji");   EditorUI::SliderFloat("##len", &l.energy, 0.f, 8.f, "%.2f");
            Property("Yarıçap", "Işığın ulaştığı uzaklık.");
            ImGui::DragFloat("##lrad", &l.radius, 2.f, 1.f, 8192.f, "%.0f px");
            Property("Zayıflama", "1 = doğrusal; büyüdükçe ışık merkezde toplanır.");
            EditorUI::SliderFloat("##lfall", &l.falloff, 0.25f, 4.f, "%.2f");
            Property("Yükseklik", "Normal map'li yüzeylerde ışığın açısı:\n"
                                  "alçak ışık kabartmaları daha çok gösterir.");
            ImGui::DragFloat("##lh", &l.height, 1.f, 1.f, 2048.f, "%.0f px");
            Property("Gölge", "Işık Engelleyici'ler ve gölge düşüren tilemap'ler gölge yapar.");
            ImGui::Checkbox("##lsh", &l.shadows);
            if (l.shadows) {
                Property("Gölge yumuşaklığı");
                EditorUI::SliderFloat("##lsoft", &l.shadowSoftness, 0.f, 8.f, "%.1f");
            }
            Property("Aydınlattığı katmanlar", "Yalnız işaretli çizim katmanları bu ışıktan etkilenir\n"
                                               "(ör. fener uzak arka planı aydınlatmasın).");
            layerMaskField("##lmask", l.layerMask);
        });

    // ── Işık engelleyici ────────────────────────────────────────────────
    {
        const SpriteComponent* sp = reg.try_get<SpriteComponent>(e);
        componentCard<LightOccluder2DComponent>(reg, e, "occ", true,
            [sp](LightOccluder2DComponent& o) {
                Property("Kapalı", "Son nokta ilkine bağlanır (çokgen).");
                ImGui::Checkbox("##oclosed", &o.closed);
                Property("Önü aydınlık", "Işığa bakan yüz aydınlık kalır, gölge nesnenin\n"
                                         "ARKASINDAN başlar (kasa, duvar). Kapalıyken\n"
                                         "çokgenin içi de gölgede kalır.");
                ImGui::Checkbox("##ofront", &o.frontLit);
                if (sp) {
                    Property("");
                    if (ImGui::Button("Görsele sığdır", ImVec2(-FLT_MIN, 0.f))) {
                        const glm::vec2 h = sp->size * 0.5f;
                        o.points = { { -h.x, -h.y }, { h.x, -h.y }, { h.x, h.y }, { -h.x, h.y } };
                    }
                }
                PointsField(o.points, 2);
            });
    }

    // ── Shader materyali ────────────────────────────────────────────────
    componentCard<ShaderMaterialComponent>(reg, e, "shadermat", true,
        [this](ShaderMaterialComponent& m) {
            Property("Shader", "Godot benzeri .shader dosyası (Proje panelinden\n"
                               "sürükleyip bırakabilirsin). Kaydettiğinde motor\n"
                               "yeniden derler; sahnede hemen görünür.");
            std::string path = m.shaderPath;
            if (EditorUI::AssetField("##shpath", path, EditorUI::AssetKind::Shader, "Shader seç"))
                m.setShader(path);
            Property("");
            const float third = (ImGui::GetContentRegionAvail().x - 8.f) / 3.f;
            // Hazır efektler (C2.11): boş materyalde öne çıkar.
            const bool emptyMaterial = m.shaderPath.empty();
            if (emptyMaterial) {
                ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::pal().accentLo);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::pal().accent);
            }
            if (ImGui::Button("Hazır efekt...", ImVec2(third, 0.f))) ImGui::OpenPopup("##shader_gallery");
            if (emptyMaterial) ImGui::PopStyleColor(2);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
                ImGui::SetTooltip("Dalga, kontur, çözülme, su, şok dalgası...: projeye kopyalanır,\n"
                                  "sonra istediğin gibi düzenleyebilirsin.");
            if (std::exchange(m_requestShaderGallery, false)) ImGui::OpenPopup("##shader_gallery");
            if (ImGui::BeginPopup("##shader_gallery")) {
                ImGui::TextUnformatted("Hazır efektler");
                ImGui::TextDisabled("Seçilen efekt shaders/ klasörüne yazılır ve bu materyale bağlanır.");
                ImGui::Separator();
                std::string picked;
                if (ShaderGalleryGrid(picked)) {
                    applyGalleryEffect(m, picked);
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::SameLine(0.f, 4.f);
            const float half = third;
            if (ImGui::Button("Yeni shader", ImVec2(half, 0.f))) {
                const std::string created = createShaderFile();
                if (!created.empty()) {
                    m.setShader(created);
                    if (onOpenText) onOpenText(created);
                }
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
                ImGui::SetTooltip("shaders/ klasörüne şablondan yeni bir shader yazar,\n"
                                  "bu materyale bağlar ve kod panelinde açar.");
            ImGui::SameLine(0.f, 4.f);
            ImGui::BeginDisabled(m.shaderPath.empty() || !onOpenText);
            if (ImGui::Button("Düzenle", ImVec2(-FLT_MIN, 0.f)) && onOpenText)
                onOpenText(m.shaderPath);
            ImGui::EndDisabled();
            if (const ShaderLibrary::Shader* sh = ShaderLibrary::load(m.shaderPath))
                if (sh->compiled) ShaderParamsField(m, *sh);
        },
        [](ShaderMaterialComponent& m) {
            const ShaderLibrary::Shader* sh = ShaderLibrary::load(m.shaderPath);
            if (!sh) return;
            const auto& pal = EditorTheme::pal();
            if (!sh->error.empty()) {
                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.93f, 0.38f, 0.35f, 1.f));
                ImGui::PushTextWrapPos(0.f);
                ImGui::TextUnformatted(sh->compiled ? "Derleme hatası — son çalışan sürüm çiziliyor:"
                                                    : "Derleme hatası:");
                ImGui::TextUnformatted(sh->error.c_str());
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
                return;
            }
            std::string notes;
            if (sh->info.unshaded) notes += "Işıktan etkilenmez";
            if (sh->info.hasBlend) {
                static const char* const kBlend[] = { "Normal karışım", "Toplamalı", "Çıkarmalı",
                                                      "Çarpmalı" };
                if (!notes.empty()) notes += "  ·  ";
                notes += sh->info.premulAlpha ? "Ön-çarpılmış alfa"
                                              : kBlend[static_cast<int>(sh->info.blend) & 3];
            }
            if (sh->info.params.empty()) {
                if (!notes.empty()) notes += "  ·  ";
                notes += "Ayarlanabilir uniform yok";
            }
            if (notes.empty()) return;
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Text, pal.textDim);
            ImGui::TextUnformatted(notes.c_str());
            ImGui::PopStyleColor();
        });

    // ── Parallax ────────────────────────────────────────────────────────
    componentCard<ParallaxComponent>(reg, e, "parallax", true,
        [](ParallaxComponent& p) {
            Property("Kaydırma oranı", "0 = ekranda sabit (gökyüzü), 1 = dünyayla birlikte,\n"
                                       "0.5 = yarı hızda (uzak dağlar). Alt ağaç da kayar.\n"
                                       "Düzenleme görünümünde Görünüm ▾ > Parallax önizlemesi ile,\n"
                                       "Oyun panelinde ve oynarken görünür.");
            EditorUI::DragVec2("##pxs", &p.scrollScale.x, 0.01f, -4.f, 4.f, "%.2f");
            static const char* const kOrigins[] = { "Dünya kökeni", "Kendi konumu" };
            Property("Kayma kökü", "Kendi konumu: kamera bu nesnenin üstündeyken nesne editörde\n"
                                   "konduğu yerde görünür (önerilen). Dünya kökeni: kamera (0,0)'dayken.");
            if (const int k = EditorUI::Segmented("##pxo", kOrigins, 2, p.relative ? 1 : 0); k >= 0)
                p.relative = k == 1;
            Property("Tekrar aralığı", "0'dan büyük eksende nesne bu aralıkla sonsuz döşenir\n"
                                       "(genellikle görselin genişliği).");
            EditorUI::DragVec2("##pxr", &p.repeatSize.x, 1.f, 0.f, 100000.f, "%.0f");
            Property("Kendiliğinden kayma", "px/sn (bulutlar, akan arka plan).");
            EditorUI::DragVec2("##pxa", &p.autoScroll.x, 1.f, -10000.f, 10000.f, "%.0f");
        });

    // ── Çokgen ──────────────────────────────────────────────────────────
    componentCard<Polygon2DComponent>(reg, e, "poly", true,
        [](Polygon2DComponent& p) {
            Property("Renk");    EditorUI::ColorField("##pcol", &p.color.x);
            Property("Görsel", "Verilirse çokgenin içi bu dokuyla döşenir.");
            if (EditorUI::AssetField("##ptex2", p.texturePath, EditorUI::AssetKind::Image,
                                     "Dokusuz (düz renk)"))
                reloadTexture(p.texturePath, p.textureID, /*whiteWhenEmpty=*/false);
            if (!p.texturePath.empty()) {
                Property("Doku kaydırma", "Doku pikseli.");
                EditorUI::DragVec2("##poff", &p.textureOffset.x, 1.f);
                Property("Doku ölçeği");
                EditorUI::DragVec2("##pscale", &p.textureScale.x, 0.01f, 0.01f, 100.f, "%.2f");
                Property("Doku açısı");
                ImGui::DragFloat("##prot", &p.textureRotation, 0.5f, -360.f, 360.f, "%.1f°");
                Property("Filtre"); FilterField("##pfilter", p.filter);
                Property("Tekrar"); WrapField("##pwrap", p.wrap);
            }
            Property("Katman", "Büyük katman üstte çizilir.");
            EditorUI::SliderInt("##player2", &p.layer, 0, 15);
            Property("Karışım"); BlendField("##pblend2", p.blend);
            Property("Işıktan etkilenmez"); ImGui::Checkbox("##punsh", &p.unshaded);
            PointsField(p.points, 3);
        });

    // ── Çizgi ───────────────────────────────────────────────────────────
    componentCard<Line2DComponent>(reg, e, "line", true,
        [](Line2DComponent& l) {
            static const char* const kJoints[] = { "Sivri", "Kesik", "Yuvarlak" };
            static const char* const kCaps[]   = { "Yok", "Kare", "Yuvarlak" };
            Property("Kalınlık");
            ImGui::DragFloat("##lw", &l.width, 0.25f, 0.f, 1024.f, "%.1f px");
            Property("Renk");   EditorUI::ColorField("##lc", &l.color.x);
            Property("Renk geçişi", "Başlangıçtan bitişe renk geçişi.");
            ImGui::Checkbox("##lgrad", &l.gradient);
            if (l.gradient) { Property("Bitiş rengi"); EditorUI::ColorField("##lc2", &l.endColor.x); }
            Property("Birleşim", "Köşelerin biçimi.");
            if (const int k = EditorUI::Segmented("##ljoint", kJoints, 3, static_cast<int>(l.joint)); k >= 0)
                l.joint = static_cast<Line2DComponent::Joint>(k);
            if (l.joint == Line2DComponent::Joint::Sharp) {
                Property("Sivrilik sınırı", "Dar açılı köşe en çok kalınlığın bu katı kadar uzar;\n"
                                            "aşarsa kesik (eğik) çizilir.");
                ImGui::DragFloat("##lsharp", &l.sharpLimit, 0.05f, 1.f, 20.f, "%.1f×");
            }
            Property("Başlangıç ucu");
            if (const int k = EditorUI::Segmented("##lcap0", kCaps, 3, static_cast<int>(l.beginCap)); k >= 0)
                l.beginCap = static_cast<Line2DComponent::Cap>(k);
            Property("Bitiş ucu");
            if (const int k = EditorUI::Segmented("##lcap1", kCaps, 3, static_cast<int>(l.endCap)); k >= 0)
                l.endCap = static_cast<Line2DComponent::Cap>(k);
            Property("Kapalı", "Son nokta ilkine bağlanır.");
            ImGui::Checkbox("##lclosed", &l.closed);
            Property("Görsel");
            if (EditorUI::AssetField("##ltex", l.texturePath, EditorUI::AssetKind::Image, "Dokusuz"))
                reloadTexture(l.texturePath, l.textureID, /*whiteWhenEmpty=*/false);
            if (!l.texturePath.empty()) {
                static const char* const kModes[] = { "Ger", "Döşe" };
                Property("Doku", "Ger: çizgi boyunca bir kez. Döşe: kalınlığa göre tekrar.");
                if (const int k = EditorUI::Segmented("##lmode", kModes, 2, static_cast<int>(l.textureMode)); k >= 0)
                    l.textureMode = static_cast<Line2DComponent::TextureMode>(k);
            }
            Property("Katman"); EditorUI::SliderInt("##llayer", &l.layer, 0, 15);
            Property("Karışım"); BlendField("##lblend", l.blend);
            Property("Işıktan etkilenmez"); ImGui::Checkbox("##lunsh", &l.unshaded);
            PointsField(l.points, 2);
        });

    // ── Fizik gövdesi ───────────────────────────────────────────────────
    componentCard<RigidBodyComponent>(reg, e, "rb", true,
        [](RigidBodyComponent& rb) {
            static const char* kTypes[] = { "Sabit (hareket etmez)", "Dinamik (fizikle hareket)",
                                            "Kinematik (kodla hareket)" };
            int ti = static_cast<int>(rb.type);
            Property("Tür");
            if (EditorUI::BeginCombo("##type", kTypes[std::clamp(ti, 0, 2)])) {
                for (int i = 0; i < 3; ++i)
                    if (ImGui::Selectable(kTypes[i], i == ti))
                        rb.type = static_cast<RigidBodyComponent::BodyType>(i);
                ImGui::EndCombo();
            }
            Property("Yerçekimi çarpanı");
            ImGui::DragFloat("##gs", &rb.gravityScale, 0.05f, -10.f, 10.f, "%.2f×");
            Property("Dönmeyi kilitle", "Karakterler için: çarpınca devrilmez.");
            ImGui::Checkbox("##fixrot", &rb.fixedRotation);
            Property("Hava direnci", "Hareketi yavaşlatır (0 = hiç).");
            ImGui::DragFloat("##damp", &rb.linearDamping, 0.05f, 0.f, 50.f);
            if (!rb.fixedRotation) {
                Property("Dönme direnci", "Dönüşü yavaşlatır: yuvarlanan nesne sonunda durur (0 = hiç).");
                ImGui::DragFloat("##adamp", &rb.angularDamping, 0.05f, 0.f, 50.f);
            }
            Property("Hızlı nesne", "Çok hızlı nesnelerin ince duvarlardan geçmesini önler.");
            ImGui::Checkbox("##bullet", &rb.bullet);
            Property("Uyuyabilir", "Duran gövde hesaplanmaz (büyük sahnelerde çok hızlandırır). "
                                   "Bir şey çarpınca kendiliğinden uyanır.");
            ImGui::Checkbox("##sleep", &rb.canSleep);
        });

    // ── Kutu çarpıştırıcı ───────────────────────────────────────────────
    {
        const SpriteComponent* sp = reg.try_get<SpriteComponent>(e);
        componentCard<BoxColliderComponent>(reg, e, "box", true,
            [sp](BoxColliderComponent& bc) {
                Property("Boyut");  EditorUI::DragVec2("##bsize", &bc.size.x, 1.f, 1.f, 8192.f);
                if (sp) {
                    Property("");
                    if (ImGui::Button("Görsele sığdır", ImVec2(-FLT_MIN, 0.f))) {
                        bc.size = sp->size;
                        bc.offset = { 0.f, 0.f };
                    }
                }
                Property("Kaydırma"); EditorUI::DragVec2("##boff", &bc.offset.x, 1.f);
                Property("Tetik", "İçinden geçilir; yalnız temas algılanır.");
                ImGui::Checkbox("##bsensor", &bc.isSensor);
                Property("Tek yönlü platform", "Yalnız üstten çarpışır: alttan zıplayan\n"
                                               "geçer, üstüne düşen durur.");
                ImGui::Checkbox("##boneway", &bc.oneWay);
                Property("Sürtünme");  ImGui::DragFloat("##bfr", &bc.friction, 0.01f, 0.f, 5.f);
                Property("Esneklik", "0 = sekmez, 1 = tam seker.");
                ImGui::DragFloat("##brs", &bc.restitution, 0.01f, 0.f, 1.f);
                Property("Yoğunluk");  ImGui::DragFloat("##bde", &bc.density, 0.05f, 0.f, 100.f);
            },
            [this](BoxColliderComponent& bc) { drawCollisionLayers(m_layers, bc.categoryBits, bc.maskBits, onEditLayers); });
    }

    // ── Daire çarpıştırıcı ──────────────────────────────────────────────
    componentCard<CircleColliderComponent>(reg, e, "circle", true, [](CircleColliderComponent& cc) {
            Property("Yarıçap");  ImGui::DragFloat("##rad", &cc.radius, 1.f, 1.f, 4096.f);
            Property("Kaydırma"); EditorUI::DragVec2("##coff", &cc.offset.x, 1.f);
            Property("Tetik");    ImGui::Checkbox("##csensor", &cc.isSensor);
            Property("Sürtünme"); ImGui::DragFloat("##cfr", &cc.friction, 0.01f, 0.f, 5.f);
            Property("Esneklik"); ImGui::DragFloat("##crs", &cc.restitution, 0.01f, 0.f, 1.f);
            Property("Yoğunluk"); ImGui::DragFloat("##cde", &cc.density, 0.05f, 0.f, 100.f);
        },
        [this](CircleColliderComponent& cc) { drawCollisionLayers(m_layers, cc.categoryBits, cc.maskBits, onEditLayers); });

    // ── Kapsül çarpıştırıcı ─────────────────────────────────────────────
    componentCard<CapsuleColliderComponent>(reg, e, "capsule", true, [](CapsuleColliderComponent& c) {
            Property("Yarıçap"); ImGui::DragFloat("##kr", &c.radius, 0.5f, 1.f, 4096.f, "%.0f px");
            Property("Boy", "Toplam boy (iki yarım daire dahil).");
            ImGui::DragFloat("##kh", &c.height, 0.5f, 1.f, 8192.f, "%.0f px");
            Property("Yön");
            static const char* const kDirs[] = { "Dikey", "Yatay" };
            if (const int k = EditorUI::Segmented("##kdir", kDirs, 2, c.horizontal ? 1 : 0); k >= 0)
                c.horizontal = k == 1;
            Property("Kaydırma"); EditorUI::DragVec2("##koff", &c.offset.x, 1.f);
            Property("Tetik");    ImGui::Checkbox("##ksensor", &c.isSensor);
            Property("Sürtünme"); ImGui::DragFloat("##kfr", &c.friction, 0.01f, 0.f, 5.f);
            Property("Esneklik"); ImGui::DragFloat("##krs", &c.restitution, 0.01f, 0.f, 1.f);
            Property("Yoğunluk"); ImGui::DragFloat("##kde", &c.density, 0.05f, 0.f, 100.f);
        },
        [this](CapsuleColliderComponent& c) { drawCollisionLayers(m_layers, c.categoryBits, c.maskBits, onEditLayers); });

    // ── Çokgen çarpıştırıcı ─────────────────────────────────────────────
    {
        const Polygon2DComponent* visual = reg.try_get<Polygon2DComponent>(e);
        componentCard<PolygonColliderComponent>(reg, e, "polycol", true, [visual](PolygonColliderComponent& c) {
                if (visual) {
                    Property("");
                    if (ImGui::Button("Çokgen görseli kopyala", ImVec2(-FLT_MIN, 0.f)))
                        c.points = visual->points;
                }
                Property("Tetik"); ImGui::Checkbox("##pcsensor", &c.isSensor);
                Property("Tek yönlü platform", "Yalnız üstten çarpışır.");
                ImGui::Checkbox("##pconeway", &c.oneWay);
                Property("Sürtünme"); ImGui::DragFloat("##pcfr", &c.friction, 0.01f, 0.f, 5.f);
                Property("Esneklik"); ImGui::DragFloat("##pcrs", &c.restitution, 0.01f, 0.f, 1.f);
                Property("Yoğunluk"); ImGui::DragFloat("##pcde", &c.density, 0.05f, 0.f, 100.f);
                PointsField(c.points, 3);
            },
            [this](PolygonColliderComponent& c) { drawCollisionLayers(m_layers, c.categoryBits, c.maskBits, onEditLayers); });
    }

    // ── Kenar çarpıştırıcı ──────────────────────────────────────────────
    {
        const Line2DComponent* visual = reg.try_get<Line2DComponent>(e);
        componentCard<ChainColliderComponent>(reg, e, "chaincol", true, [visual](ChainColliderComponent& c) {
                if (visual) {
                    Property("");
                    if (ImGui::Button("Çizgi görseli kopyala", ImVec2(-FLT_MIN, 0.f))) {
                        c.points = visual->points;
                        c.closed = visual->closed;
                    }
                }
                Property("Kapalı", "Son nokta ilkine bağlanır.");
                ImGui::Checkbox("##chclosed", &c.closed);
                Property("Tek yönlü platform", "Yalnız üstten çarpışır.");
                ImGui::Checkbox("##choneway", &c.oneWay);
                Property("Sürtünme"); ImGui::DragFloat("##chfr", &c.friction, 0.01f, 0.f, 5.f);
                Property("Esneklik"); ImGui::DragFloat("##chrs", &c.restitution, 0.01f, 0.f, 1.f);
                PointsField(c.points, 2);
            },
            [this](ChainColliderComponent& c) { drawCollisionLayers(m_layers, c.categoryBits, c.maskBits, onEditLayers); });
    }

    // ── Yol bulma ajanı ─────────────────────────────────────────────────
    componentCard<NavigationAgentComponent>(reg, e, "navagent", true,
        [](NavigationAgentComponent& a) {
            Property("Hız"); ImGui::DragFloat("##nspeed", &a.speed, 1.f, 0.f, 10000.f, "%.0f px/sn");
            Property("Takip et", "Bu adlı ya da gruptaki nesneyi engellerin etrafından\n"
                                 "kovalar. Boşsa script navigateTo(hedef) ile yönlendirir.");
            InputTextStd("##nfollow", a.followTarget);
            Property("Varış payı", "Hedefe bu kadar yaklaşınca varılmış sayılır.");
            ImGui::DragFloat("##narrive", &a.arriveDistance, 0.5f, 0.f, 512.f, "%.0f px");
            Property("Yol tazeleme", "Takip ederken yolun yeniden hesaplanma aralığı.");
            ImGui::DragFloat("##nrepath", &a.repathInterval, 0.05f, 0.05f, 10.f, "%.2f sn");
            Property("Kendisi yürüsün", "Açıkken ajan nesneyi kendisi yürütür (Karakter Gövdesi\n"
                                        "varsa moveAndSlide ile). Kapalıyken script nextPoint'e yürür.");
            ImGui::Checkbox("##nauto", &a.autoMove);
            Property("Kaçınma", "Öteki ajanlara çarpmadan, onları dolanarak yürür (kalabalık,\n"
                                "sürü). Yerçekimli platform karakterinde kullanılmaz.");
            ImGui::Checkbox("##navoid", &a.avoidance);
            if (a.avoidance) {
                Property("Gövde yarıçapı", "Kaçınmada ajanın kapladığı daire.");
                ImGui::DragFloat("##nrad", &a.radius, 0.5f, 1.f, 512.f, "%.0f px");
            }
        });

    componentCard<NavigationObstacleComponent>(reg, e, "navobstacle", true,
        [](NavigationObstacleComponent& o) {
            Property("Etkin"); ImGui::Checkbox("##oen", &o.enabled);
            Property("Daire yarıçapı", "0 = dikdörtgen (aşağıdaki boyut).");
            ImGui::DragFloat("##orad", &o.radius, 0.5f, 0.f, 4096.f, o.radius > 0.f ? "%.0f px" : "dikdörtgen");
            if (o.radius <= 0.f) {
                Property("Boyut", "Nesnenin ölçeğiyle çarpılır.");
                EditorUI::DragVec2("##osize", &o.size.x, 1.f);
                o.size = glm::max(o.size, glm::vec2(0.f));
            }
        });

    // ── Yol ve yol takipçisi ────────────────────────────────────────────
    // ── Kalıcı nesne (kayıt) ────────────────────────────────────────────
    componentCard<PersistComponent>(reg, e, "persist", true,
        [&reg, e](PersistComponent& p) {
            Property("Kimlik", "Kayıttaki adı. Boş: sahne ağacındaki yolu. Aynı yolda iki nesne\n"
                               "varsa ya da nesne taşınacaksa elle ver.");
            const std::string path = Persist::entityId(reg, e);
            InputTextStd("##pid", p.id);
            if (p.id.empty()) ImGui::TextDisabled("%s", path.c_str());
            Property("Konum", "Konum, açı ve ölçek kayda girer (itilen sandık).");
            ImGui::Checkbox("##ptr", &p.transform);
            Property("Yok edilince", "Oyunda yok edilirse kayıtta da yok kalır (toplanan altın).");
            ImGui::Checkbox("##prm", &p.removal);
        },
        [&reg, e](PersistComponent& p) {
            // Ayrıca saklanacak bileşenler: nesnenin kayıtlı bileşenleri arasından.
            ImGui::TextDisabled("Ayrıca kayda girenler:");
            std::vector<std::string> chosen;
            {
                std::string item;
                for (char c : p.components + ",") {
                    if (c == ',') { if (!item.empty()) chosen.push_back(item); item.clear(); }
                    else if (c != ' ') item += c;
                }
            }
            bool changed = false;
            for (const ComponentInfo& info : ComponentRegistry::all()) {
                if (!info.has || !info.has(reg, e) || info.key == "Persist" || info.key == "State") continue;
                bool on = std::find(chosen.begin(), chosen.end(), info.key) != chosen.end();
                const std::string label = (info.name.empty() ? info.key : info.name) + "##pc" + info.key;
                if (ImGui::Checkbox(label.c_str(), &on)) {
                    if (on) chosen.push_back(info.key);
                    else chosen.erase(std::remove(chosen.begin(), chosen.end(), info.key), chosen.end());
                    changed = true;
                }
            }
            if (changed) {
                p.components.clear();
                for (const std::string& key : chosen) p.components += (p.components.empty() ? "" : ",") + key;
            }
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped("Script seçilirse ayarlarının oyundaki değerleri saklanır.");
            ImGui::PopStyleColor();
        });

    componentCard<Path2DComponent>(reg, e, "path", true,
        [](Path2DComponent& p) {
            Property("Kapalı", "Son nokta ilkine bağlanır: tur atan rota.");
            ImGui::Checkbox("##pclosed", &p.closed);
            Property("Yumuşak", "Noktalardan geçen yumuşak eğri (Catmull-Rom); kapalıyken düz çizgiler.\n"
                                "Bezier tutamaçları varken tutamaçlar geçerlidir.");
            ImGui::BeginDisabled(p.hasHandles());
            ImGui::Checkbox("##psmooth", &p.smooth);
            ImGui::EndDisabled();
            Property("Tutamaçlar", "Bezier tutamaçları: her noktanın giriş ve çıkış yönü.\n"
                                   "Sahnede noktayı Alt+sürükle ya da sağ tık > Yumuşat.");
            if (p.hasHandles()) {
                if (ImGui::SmallButton("Hepsini yumuşat"))
                    for (int i = 0; i < static_cast<int>(p.points.size()); ++i) PathMath::smoothPoint(p, i);
                ImGui::SameLine();
                if (ImGui::SmallButton("Kaldır")) p.handles.clear();
            } else if (ImGui::SmallButton("Ekle")) {
                PathMath::ensureHandles(p);
            }
            Property("Uzunluk");
            ImGui::TextDisabled("%.0f px", PathMath::bake(p));
            const size_t before = p.points.size();
            PointsField(p.points, 2);
            if (!p.handles.empty() && p.points.size() != before)
                p.handles.resize(p.points.size(), glm::vec4(0.f));   // eklenen nokta köşe
            ImGui::PushTextWrapPos(0.f);
            ImGui::TextDisabled("Sahnede: noktayı sürükle, eğriye çift tık nokta ekler, sağ tık siler. "
                                "Yol Takipçisi olan çocuklar bu yolda ilerler.");
            ImGui::PopTextWrapPos();
        });

    componentCard<PathFollow2DComponent>(reg, e, "pathfollow", true,
        [](PathFollow2DComponent& f) {
            Property("Yol", "Boş: Yol bileşeni olan ebeveynin yolu (yerel uzay).\n"
                            "Bir yol nesnesinin adı: o yol (dünya uzayı).");
            InputTextStd("##pfpath", f.path);
            Property("İlerleme", "Yolun başından uzaklık (px). Animasyonla da sürülebilir.");
            ImGui::DragFloat("##pfprog", &f.progress, 1.f, 0.f, 100000.f, "%.0f px");
            Property("Hız", "px/sn. 0 = kendisi yürümez, script ya da animasyon ilerlemeyi yazar.\n"
                            "Kinematik gövdeli bir platform yolu izlerken üstündekini taşır.");
            ImGui::DragFloat("##pfspeed", &f.speed, 1.f, -10000.f, 10000.f, "%.0f px/sn");
            static const char* kEnds[] = { "Başa dön", "Gidip gel", "Dur" };
            Property("Sonda", "Başa dön: tur atar. Gidip gel: uçlarda geri döner. Dur: sonda bekler.");
            if (const int k = EditorUI::Segmented("##pfend", kEnds, 3, static_cast<int>(f.endMode)); k >= 0)
                f.endMode = static_cast<PathFollow2DComponent::EndMode>(k);
            Property("Yöne dön", "Nesne gidiş yönüne döner.");
            ImGui::Checkbox("##pfrot", &f.rotate);
            Property("Kayma (x, y)", "x: yol boyunca ileri, y: yola dik (sol) kayma (px).");
            EditorUI::DragVec2("##pfoff", &f.offset.x, 1.f);
            if (f.length > 0.f) ImGui::TextDisabled("Yol uzunluğu: %.0f px", f.length);
        });

    // ── Karakter gövdesi ────────────────────────────────────────────────
    componentCard<CharacterBodyComponent>(reg, e, "character", true,
        [](CharacterBodyComponent& c) {
            Property("Yerçekimi çarpanı", "Havadayken sahnenin yerçekimi × bu değer.\n0 = yerçekimi yok (kuşbakışı oyun).");
            ImGui::DragFloat("##cgrav", &c.gravityScale, 0.05f, -10.f, 10.f, "%.2f");
            Property("En dik zemin", "Bu açıdan dik yüzey duvar sayılır.");
            ImGui::DragFloat("##cfloor", &c.floorMaxAngle, 0.5f, 0.f, 89.f, "%.0f°");
            Property("Zemine yapışma", "Yokuş aşağı inerken zeminden kopmama payı.");
            ImGui::DragFloat("##csnap", &c.floorSnap, 0.5f, 0.f, 64.f, "%.0f px");
            Property("Eğimde kayma", "Kapalıyken eğimde duran karakter aşağı kaymaz.");
            bool slide = !c.stopOnSlope;
            if (ImGui::Checkbox("##cslide", &slide)) c.stopOnSlope = !slide;
            Property("İtme gücü", "Çarptığı dinamik nesneleri iter (0 = itemez).");
            ImGui::DragFloat("##cpush", &c.pushForce, 0.05f, 0.f, 20.f, "%.2f");
        });

    // ── Eklem ───────────────────────────────────────────────────────────
    componentCard<JointComponent>(reg, e, "joint", true,
        [](JointComponent& j) {
            static const char* const kTypes[] = { "Menteşe", "Yay", "İp", "Ray", "Kaynak", "Tekerlek" };
            static const char* const kHelp[] = {
                "Bağlantı noktası etrafında döner (kapı, sarkaç).",
                "Dinlenme boyuna doğru çeker (amortisör, lastik).",
                "En çok boy kadar uzaklaşabilir, gevşeyebilir.",
                "Yalnız eksen boyunca kayar (asansör, piston).",
                "Birlikte hareket eder (birleşik parçalar).",
                "Yaylı süspansiyon ve dönme motoru (araç tekerleği).",
            };
            int type = static_cast<int>(j.type);
            Property("Tür", kHelp[std::clamp(type, 0, 5)]);
            if (EditorUI::BeginCombo("##jtype", kTypes[std::clamp(type, 0, 5)])) {
                for (int i = 0; i < 6; ++i)
                    if (ImGui::Selectable(kTypes[i], i == type)) j.type = static_cast<JointComponent::Type>(i);
                ImGui::EndCombo();
            }
            Property("Bağlı nesne", "Adı ya da grubu. Boş bırakılırsa dünyaya sabitlenir.\n"
                                    "Bağlı nesnede de Fizik Gövdesi olmalı.");
            InputTextStd("##jconn", j.connectedTo);
            Property("Bağlantı noktası", "Bu nesnede, yerel piksel.");
            EditorUI::DragVec2("##janc", &j.anchor.x, 1.f);
            if (!j.connectedTo.empty()) {
                Property("Karşı nokta", "Bağlı nesnede, yerel piksel.");
                EditorUI::DragVec2("##jcanc", &j.connectedAnchor.x, 1.f);
                Property("Birbirine çarpsın"); ImGui::Checkbox("##jcoll", &j.collideConnected);
            }
            using T = JointComponent::Type;
            if (j.type == T::Spring || j.type == T::Rope) {
                Property("Boy", "0 = başlangıçtaki uzaklık.");
                ImGui::DragFloat("##jlen", &j.length, 1.f, 0.f, 100000.f, "%.0f px");
            }
            if (j.type == T::Spring || j.type == T::Wheel) {
                Property("Sertlik", "Hz. Büyüdükçe yay sertleşir.");
                ImGui::DragFloat("##jhz", &j.stiffness, 0.1f, 0.f, 60.f, "%.1f Hz");
                Property("Sönüm", "0 = sürekli salınır, 1 = salınmadan durur.");
                ImGui::DragFloat("##jdamp", &j.damping, 0.01f, 0.f, 2.f, "%.2f");
            }
            if (j.type == T::Slider || j.type == T::Wheel) {
                Property("Eksen", "Kayma yönü (bu nesnenin yerel uzayında).");
                EditorUI::DragVec2("##jaxis", &j.axis.x, 0.01f, -1.f, 1.f, "%.2f");
            }
            if (j.type == T::Pin || j.type == T::Slider || j.type == T::Wheel) {
                const bool angular = j.type == T::Pin;
                Property("Sınır", angular ? "Dönme açısı sınırı (derece)." : "Kayma sınırı (piksel).");
                ImGui::Checkbox("##jlim", &j.useLimits);
                if (j.useLimits) {
                    Property("Alt / üst");
                    EditorUI::DragVec2("##jlimv", &j.lower, angular ? 1.f : 1.f, -100000.f, 100000.f,
                                       angular ? "%.0f°" : "%.0f px");
                }
                Property("Motor", "Sabit hızla döndürür ya da kaydırır.");
                ImGui::Checkbox("##jmot", &j.motor);
                if (j.motor) {
                    Property("Hız");
                    ImGui::DragFloat("##jms", &j.motorSpeed, 1.f, -100000.f, 100000.f,
                                     j.type == T::Slider ? "%.0f px/sn" : "%.0f °/sn");
                    Property("Güç", "En büyük tork ya da kuvvet.");
                    ImGui::DragFloat("##jmf", &j.maxMotorForce, 10.f, 0.f, 1e7f, "%.0f");
                }
            }
        });

    // ── Zincir / ip köprü ───────────────────────────────────────────────
    componentCard<JointChainComponent>(reg, e, "chain", true,
        [](JointChainComponent& c) {
            Property("Bitiş", "Bitiş noktası, bu nesneye göre (px). Nesnenin kendisi başlangıçtır;\n"
                              "sahnede zincirin önizlemesi görünür, halkalar oyun başlarken kurulur.");
            EditorUI::DragVec2("##cend", &c.end.x, 1.f);
            Property("Halka sayısı"); ImGui::DragInt("##clinks", &c.links, 0.2f, 1, 200);
            Property("Gevşeklik", "Fazladan boy oranı: 0 gergin, 0,3 belirgin sarkık.");
            EditorUI::SliderFloat("##cslack", &c.slack, 0.f, 1.f, "%.2f");
            Property("Kalınlık", "Halkanın çarpışma ve görsel kalınlığı.");
            ImGui::DragFloat("##cthick", &c.thickness, 0.5f, 1.f, 256.f, "%.0f px");
            Property("Yoğunluk"); ImGui::DragFloat("##cdens", &c.density, 0.05f, 0.f, 100.f, "%.2f");
            Property("Başlangıç bağlı", "Boş: dünyaya sabit. Bir nesnenin adı ya da grubu: ona bağlı\n"
                                        "(hareketli platformla birlikte gider).");
            InputTextStd("##cstart", c.startAttach);
            static const char* const kEnds[] = { "Sabit", "Serbest" };
            Property("Bitiş ucu", "Serbest: sarkan zincir, sallanan ip.");
            if (const int k = EditorUI::Segmented("##cendmode", kEnds, 2, c.endFree ? 1 : 0); k >= 0)
                c.endFree = k == 1;
            if (!c.endFree) {
                Property("Bitiş bağlı", "Boş: dünyaya sabit. Bir nesnenin adı ya da grubu: ona bağlı.");
                InputTextStd("##cendatt", c.endAttach);
            }
            Property("Halka görseli", "Her halkaya gerilir (tahta, halka). Boşsa halkalar görünmez.");
            EditorUI::AssetField("##ctex", c.linkTexture, EditorUI::AssetKind::Image, "Görünmez");
            Property("Halka prefab'ı", "Görsel yerine her halka için kurulur (ör. prefabs/tahta.prefab.json).\n"
                                       "Fizik gövdesi ya da çarpıştırıcısı yoksa eklenir.");
            InputTextStd("##cprefab", c.linkPrefab);
            Property("Çizgi", "Halkalar boyunca ip çizgisi.");
            ImGui::Checkbox("##cline", &c.line);
            if (c.line) {
                Property("Çizgi kalınlığı"); ImGui::DragFloat("##clw", &c.lineWidth, 0.2f, 0.f, 64.f, "%.1f px");
                Property("Çizgi rengi"); EditorUI::ColorField("##clc", &c.lineColor.x);
            }
            Property("Katman"); ImGui::DragInt("##clayer", &c.layer, 0.1f, 0, 15);
        });

    // ── Animasyon ───────────────────────────────────────────────────────
    componentCard<SpriteAnimationComponent>(reg, e, "anim", true,
        [](SpriteAnimationComponent& an) {
            Property("Sütun × satır", "Sprite sayfasındaki kare ızgarası.");
            int grid[2] = { an.columns, an.rows };
            if (ImGui::DragInt2("##grid", grid, 1, 1, 64)) { an.columns = grid[0]; an.rows = grid[1]; }
            if (!an.clips.empty()) {
                Property("Başlangıç klibi", "Sahne açılınca oynayan klip. Klipsiz: 0'dan kare sayısına kadar.");
                if (EditorUI::BeginCombo("##startclip", an.clip.empty() ? "(klipsiz: tüm kareler)" : an.clip.c_str())) {
                    if (ImGui::Selectable("(klipsiz: tüm kareler)", an.clip.empty())) an.clip.clear();
                    for (const SpriteClip& c : an.clips)
                        if (ImGui::Selectable(c.name.c_str(), c.name == an.clip)) an.clip = c.name;
                    ImGui::EndCombo();
                }
            }
            if (!an.activeClip()) {
                Property("Kare sayısı"); ImGui::DragInt("##frames", &an.frameCount, 1, 1, 256);
                if (an.frameCount > 1) {
                    Property("Gösterilen kare", "Başlangıç karesi; Oynat kapalıysa nesne bu kareyi gösterir.");
                    const int last = std::max(0, std::min(an.frameCount, an.columns * an.rows) - 1);
                    an.currentFrame = std::clamp(an.currentFrame, 0, last);
                    EditorUI::SliderInt("##curframe", &an.currentFrame, 0, last);
                }
                Property("Hız");         ImGui::DragFloat("##fps", &an.fps, 0.5f, 0.f, 120.f, "%.0f kare/sn");
                Property("Döngü");       ImGui::Checkbox("##loop", &an.loop);
            }
            Property("Oynat");       ImGui::Checkbox("##playing", &an.playing);
        },
        [&](SpriteAnimationComponent& an) {
            if (ImGui::Button("Dilimleyici...", ImVec2(-FLT_MIN, 0.f)) && onOpenSlicer) onOpenSlicer(e);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                ImGui::SetTooltip("Sayfayı ızgaraya böl (kenar boşluğu, aralık, otomatik bul),\nkarelerden klip kur, her satırı klip yap.");
            spriteClipsEditor(reg, e, an);
        });

    // ── Ses kaynağı ─────────────────────────────────────────────────────
    componentCard<AudioSourceComponent>(reg, e, "audio", true,
        [](AudioSourceComponent& a) {
            Property("Ses");        EditorUI::AssetField("##clip", a.filePath, EditorUI::AssetKind::Audio);
            if (!a.filePath.empty()) {
                // Dosya denetimi: süre ya da "çözülemiyor" (değişiklik zamanıyla önbellekte).
                struct Probe { std::filesystem::file_time_type stamp{}; float seconds = -1.f; };
                static std::unordered_map<std::string, Probe> probes;
                std::error_code ec;
                const auto stamp = std::filesystem::last_write_time(std::filesystem::u8path(a.filePath), ec);
                auto it = probes.find(a.filePath);
                if (it == probes.end() || it->second.stamp != stamp)
                    it = probes.insert_or_assign(a.filePath, Probe{ stamp, AudioEngine::duration(a.filePath) }).first;
                const float seconds = it->second.seconds;

                // Editörde dinleme: oyunu başlatmadan sesi duymak için.
                const bool playing = EditorUI::IsAudioPreviewPlaying(a.filePath);
                Property("Dinle");
                const float h = ImGui::GetFrameHeight();
                if (EditorUI::ToolButton("##aprev", playing ? Icon::Stop : Icon::Play, playing, seconds >= 0.f,
                                         playing ? "Durdur" : "Bu ses düzeyiyle bir kez çal", ImVec2(h * 1.4f, h))) {
                    if (playing) EditorUI::StopAudioPreview();
                    else EditorUI::PlayAudioPreview(a.filePath, a.volume);
                }
                ImGui::SameLine();
                ImGui::AlignTextToFramePadding();
                if (seconds >= 0.f) {
                    ImGui::TextDisabled("%.2f sn", seconds);
                } else {
                    ImGui::TextColored(EditorTheme::pal().accent2, "Dosya açılamıyor");
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Dosya yok ya da çözülemiyor. Desteklenen biçimler: WAV, MP3, FLAC, OGG (Vorbis).");
                }
            }
            Property("Ses düzeyi"); EditorUI::SliderFloat("##vol", &a.volume, 0.f, 1.f, "%.2f");
            Property("Döngü");      ImGui::Checkbox("##aloop", &a.loop);
            Property("Başta çal", "Sahne açılınca kendiliğinden çalar.");
            ImGui::Checkbox("##auto", &a.playOnStart);
            Property("Veri yolu", "Sesin aktığı yol: ses düzeyi ve efektleri\nAyarlar > Ses'ten (ör. Ortam yoluna yankı).");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (EditorUI::BeginCombo("##abus", AudioBuses::label(a.bus))) {
                for (int i = 0; i < kAudioBusCount; ++i) {
                    const AudioBus bus = static_cast<AudioBus>(i);
                    if (ImGui::Selectable(AudioBuses::label(bus), bus == a.bus)) a.bus = bus;
                }
                ImGui::EndCombo();
            }
            Property("Konumsal", "Kameraya uzaklığına göre kısılır ve sağa/sola kayar\n(görüntü alanında duyulma çemberleri).");
            ImGui::Checkbox("##apos", &a.positional);
            if (a.positional) {
                Property("İç yarıçap", "Bu uzaklığa kadar ses kısılmaz (tam düzey).");
                ImGui::DragFloat("##amin", &a.minDistance, 2.f, 0.f, 100000.f, "%.0f px");
                Property("Duyulma uzaklığı", "Bu uzaklıkta ve ötesinde ses duyulmaz.");
                ImGui::DragFloat("##amax", &a.maxDistance, 4.f, 0.f, 100000.f, "%.0f px");
                a.minDistance = std::max(0.f, a.minDistance);
                a.maxDistance = std::max(a.minDistance, a.maxDistance);
            }
        });

    // ── Tilemap ─────────────────────────────────────────────────────────
    componentCard<TilemapComponent>(reg, e, "tm", true,
        [](TilemapComponent& tm) {
            Property("Harita");
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%d × %d hücre", tm.width, tm.height);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Boyut ve boyama: Tile Paleti paneli");
            Property("Karo seti");
            if (EditorUI::AssetField("##tileset", tm.tilesetPath, EditorUI::AssetKind::Image))
                reloadTexture(tm.tilesetPath, tm.tilesetTexture, /*whiteWhenEmpty=*/false);
            Property("Set: sütun × satır");
            int grid[2] = { tm.tilesetColumns, tm.tilesetRows };
            if (ImGui::DragInt2("##tsgrid", grid, 1, 1, 128)) {
                tm.tilesetColumns = grid[0]; tm.tilesetRows = grid[1];
            }
            Property("Hücre boyutu"); ImGui::DragFloat("##cell", &tm.cellSize, 1.f, 4.f, 512.f, "%.0f px");
            Property("Katman");       EditorUI::SliderInt("##tlayer", &tm.layer, 0, 15);
            Property("Renk tonu");    EditorUI::ColorField("##tint", &tm.tint.x);
            Property("Filtre", "Keskin: pixel-art karo setleri (karo kenarından komşu\n"
                               "karonun rengi de sızmaz). Yumuşak: HD karolar.");
            FilterField("##tfilter", tm.filter);
            Property("Gölge düşürür", "Dolu karoların dış kenarları gölgeli 2D ışıkları keser.");
            ImGui::Checkbox("##tshadow", &tm.castShadows);
            Property("Çarpışma üret", "Oynarken dolu hücreler az sayıda sabit kutuya dönüşür.");
            ImGui::Checkbox("##gencol", &tm.generateColliders);
        });

    // ── Parçacık yayıcı ─────────────────────────────────────────────────
    {
        const TransformComponent* tr = reg.try_get<TransformComponent>(e);
        componentCard<ParticleEmitterComponent>(reg, e, "pe", true,
            [tr](ParticleEmitterComponent& p) {
                Property("Yay");             ImGui::Checkbox("##emit", &p.emitting);
                Property("Bitince sil", "Oyunda yayma kapalıyken son parçacık da sönünce nesne\n"
                                        "silinir (tek seferlik patlama, toz bulutu).");
                ImGui::Checkbox("##pautod", &p.autoDestroy);
                Property("Düzenlerken göster"); ImGui::Checkbox("##preview", &p.preview);
                Property("Sıklık");  ImGui::DragFloat("##rate", &p.emissionRate, 1.f, 0.f, 2000.f, "%.0f /sn");
                Property("En çok");  ImGui::DragInt("##max", &p.maxParticles, 8, 8, 20000);
                Property("Ömür");
                ImGui::DragFloatRange2("##life", &p.lifeMin, &p.lifeMax, 0.02f, 0.05f, 20.f,
                                       "%.2f sn", "%.2f sn");
                Property("Boyut");
                ImGui::DragFloatRange2("##psize", &p.sizeStart, &p.sizeEnd, 0.5f, 0.f, 512.f,
                                       "baş %.0f", "son %.0f");
                Property("Renk (baş)"); EditorUI::ColorField("##c0", &p.colorStart.x);
                Property("Renk (son)"); EditorUI::ColorField("##c1", &p.colorEnd.x);
                Property("Hız en az");  EditorUI::DragVec2("##vmin", &p.velMin.x, 2.f);
                Property("Hız en çok"); EditorUI::DragVec2("##vmax", &p.velMax.x, 2.f);
                Property("Yerçekimi");  ImGui::DragFloat("##pgrav", &p.gravity, 5.f);
                Property("Çıkış yarıçapı"); ImGui::DragFloat("##spawn", &p.spawnRadius, 0.5f, 0.f, 256.f);
                Property("Katman");     EditorUI::SliderInt("##player", &p.layer, 0, 15);
                Property("Karışım", "Toplama: ateş, kıvılcım, büyü (üst üste bindikçe parlar).");
                BlendField("##pblend", p.blend);
                Property("Işıktan etkilenmez", "Karanlık sahnede de kendi renginde parlar (ateş, büyü).");
                ImGui::Checkbox("##punshaded", &p.unshaded);
                Property("Görsel");
                if (EditorUI::AssetField("##ptex", p.texturePath, EditorUI::AssetKind::Image,
                                         "Düz kare"))
                    reloadTexture(p.texturePath, p.textureID, /*whiteWhenEmpty=*/false);
                Property("");
                if (ImGui::Button("Önizleme patlaması", ImVec2(-FLT_MIN, 0.f)) && tr)
                    ParticleSystem::burstInto(p, { tr->position.x, tr->position.y }, 40);
            });
    }

    // ── GPU parçacıkları ────────────────────────────────────────────────
    componentCard<GPUParticlesComponent>(reg, e, "gpup", true,
        [](GPUParticlesComponent& p) {
            Property("Yay", "Kapanınca yeni parçacık doğmaz, yaşayanlar ömrünü tamamlar.");
            ImGui::Checkbox("##gemit", &p.emitting);
            ImGui::SameLine();
            if (ImGui::SmallButton("Baştan")) p.restart();
            Property("Düzenlerken göster");  ImGui::Checkbox("##gprev", &p.preview);
            Property("Adet", "Aynı anda en çok parçacık (GPU'da; on binler sorun değil).");
            ImGui::DragInt("##gamount", &p.amount, 10.f, 1, 200000);
            Property("Ömür");      ImGui::DragFloat("##glife", &p.lifetime, 0.02f, 0.05f, 60.f, "%.2f sn");
            Property("Patlama", "0: sürekli akış · 1: hepsi aynı anda doğar.");
            ImGui::SliderFloat("##gexpl", &p.explosiveness, 0.f, 1.f, "%.2f");
            Property("Tek tur", "Bir kez yayar ve durur (patlama, toz bulutu).");
            ImGui::Checkbox("##goneshot", &p.oneShot);
            Property("Ön ısıtma", "Açılışta bu kadar saniye ileri sarılır: dolu başlar (yağmur, kar).");
            ImGui::DragFloat("##gpre", &p.preprocess, 0.05f, 0.f, 60.f, "%.2f sn");
            static const char* kShapes[] = { "Nokta", "Daire", "Kutu" };
            Property("Çıkış şekli");
            if (EditorUI::BeginCombo("##gshape", kShapes[static_cast<int>(p.shape)])) {
                for (int i = 0; i < 3; ++i)
                    if (ImGui::Selectable(kShapes[i], static_cast<int>(p.shape) == i))
                        p.shape = static_cast<GPUParticlesComponent::Shape>(i);
                ImGui::EndCombo();
            }
            if (p.shape == GPUParticlesComponent::Shape::Circle) {
                Property("Yarıçap"); ImGui::DragFloat("##grad", &p.extents.x, 0.5f, 0.f, 4096.f);
            } else if (p.shape == GPUParticlesComponent::Shape::Box) {
                Property("Yarı boyut"); EditorUI::DragVec2("##gext", &p.extents.x, 0.5f);
            }
            Property("Yön", "Derece: 0 sağ, 90 yukarı.");
            ImGui::DragFloat("##gdir", &p.direction, 0.5f, -360.f, 360.f, "%.0f°");
            Property("Yayılım", "Yönün iki yanına ± derece (180: her yöne).");
            ImGui::DragFloat("##gspread", &p.spread, 0.5f, 0.f, 180.f, "± %.0f°");
            Property("Hız");
            ImGui::DragFloatRange2("##gspeed", &p.speedMin, &p.speedMax, 1.f, 0.f, 10000.f,
                                   "en az %.0f", "en çok %.0f");
            Property("Yerçekimi"); EditorUI::DragVec2("##ggrav", &p.gravity.x, 2.f);
            Property("Sönüm", "Hız zamanla azalır (duman, toz).");
            ImGui::DragFloat("##gdamp", &p.damping, 0.02f, 0.f, 50.f, "%.2f");
            Property("Dönüş");
            ImGui::DragFloatRange2("##gspin", &p.spinMin, &p.spinMax, 2.f, -3600.f, 3600.f,
                                   "%.0f°/sn", "%.0f°/sn");
            Property("Hıza hizala", "Doku gidiş yönüne döner (kıvılcım, yağmur damlası).");
            ImGui::Checkbox("##galign", &p.alignToVelocity);
            Property("Boyut");
            ImGui::DragFloatRange2("##gsize", &p.sizeStart, &p.sizeEnd, 0.2f, 0.f, 1024.f,
                                   "baş %.1f", "son %.1f");
            Property("Boyut çeşitliliği"); ImGui::SliderFloat("##gsrand", &p.sizeRandom, 0.f, 1.f, "%.2f");
            Property("En-boy", "Genişlik / yükseklik. Hıza hizalıyken gidiş yönünde uzar\n"
                               "(yağmur çizgisi, kıvılcım izi).");
            ImGui::DragFloat("##gaspect", &p.aspect, 0.05f, 0.05f, 50.f, "%.2f");
            Property("Renk (baş)"); EditorUI::ColorField("##gc0", &p.colorStart.x);
            Property("Renk (son)"); EditorUI::ColorField("##gc1", &p.colorEnd.x);
            Property("Görsel");
            if (EditorUI::AssetField("##gtex", p.texturePath, EditorUI::AssetKind::Image, "Yumuşak daire"))
                p.textureID = 0;
            Property("Katman");  EditorUI::SliderInt("##glayer", &p.layer, 0, 15);
            Property("Karışım"); BlendField("##gblend", p.blend);
            Property("Işıktan etkilenmez"); ImGui::Checkbox("##gunshaded", &p.unshaded);
            Property("Hız çarpanı"); ImGui::DragFloat("##gscale", &p.speedScale, 0.01f, 0.f, 10.f, "%.2f");
            Property("Tohum", "Aynı ayarlarla farklı bir rastgele desen.");
            ImGui::DragInt("##gseed", &p.seed, 1.f, 0, 1000000);
        });

    // ── Script ──────────────────────────────────────────────────────────
    {
        std::string bindTo;
        componentCard<NativeScriptComponent>(reg, e, "script", true,
            [this, &bindTo](NativeScriptComponent& ns) {
                const std::vector<std::string> names = ScriptRegistry::getNames();
                const bool registered = !ns.scriptName.empty() && ScriptRegistry::has(ns.scriptName);
                Property("Davranış", "Scripts/ klasöründeki C++ script'leri. Kaydedince\n"
                                     "derlenir ve buradaki listeye gelir.");
                const std::string preview = !ns.scriptName.empty() ? ns.scriptName
                                          : names.empty()          ? "Henüz script yok"
                                                                   : "Seç...";
                if (EditorUI::BeginCombo("##script", preview.c_str())) {
                    if (names.empty())
                        ImGui::TextDisabled("Kayıtlı script yok: \"Yeni script\" ile oluştur.");
                    for (const std::string& n : names)
                        if (ImGui::Selectable(n.c_str(), n == ns.scriptName)) bindTo = n;
                    ImGui::EndCombo();
                }
                if (!ns.scriptName.empty() && !registered) {
                    Property("");
                    ImGui::PushTextWrapPos(0.f);
                    ImGui::TextColored(EditorTheme::pal().accent2,
                                       "Derlenmeyi bekliyor ya da derleme hatası var (Konsol).");
                    ImGui::PopTextWrapPos();
                }
                Property("");
                const float half = (ImGui::GetContentRegionAvail().x - 4.f) * 0.5f;
                ImGui::BeginDisabled(!onNewScript);
                if (ImGui::Button("+  Yeni script", ImVec2(half, 0.f)) && onNewScript) onNewScript();
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("Bu nesnenin adıyla Scripts/ altına yeni bir script\n"
                                      "yazar, nesneye bağlar ve kod panelinde açar.");
                ImGui::SameLine(0.f, 4.f);
                ImGui::BeginDisabled(ns.scriptName.empty() || !onOpenScript);
                if (ImGui::Button("Kodu aç", ImVec2(-FLT_MIN, 0.f)) && onOpenScript)
                    onOpenScript(ns.scriptName);
                ImGui::EndDisabled();
            },
            [this, &bindTo](NativeScriptComponent& ns) {
                if (bindTo.empty()) drawScriptProperties(ns);
            });
        if (!bindTo.empty() && reg.valid(e)) ScriptRegistry::bindTo(reg, e, bindTo);
    }

    if (readOnly) {
        ImGui::EndDisabled();
        ImGui::End();
        return;
    }
    ImGui::Spacing();
    if (const entt::entity next = drawAddComponent(*scene, e); next != entt::null) selected = next;
    // Görsel doğrulama (_FOCUS=inspector-end): son kartlar görünsün diye en alta kayar.
    static const bool scrollToEnd = [] {
        const char* focus = std::getenv("MYENGINE_EDITOR_FOCUS");
        return focus && std::string(focus) == "inspector-end";
    }();
    if (scrollToEnd) ImGui::SetScrollY(ImGui::GetScrollMaxY());
    ImGui::End();
}

// ── Script ayarları ─────────────────────────────────────────────────────────
// Script'in properties() içinde bildirdiği değişkenler. Düzenlemede değer
// nesneye özel kaydedilir; oynarken çalışan script'in o anki değeri görünür
// ve değişiklik ona hemen uygulanır. Sağdaki düğme varsayılana döndürür.
// ════════════════════════════════════════════════════════════════════════════
//  Çoklu düzenleme (C2.1): yansımaya dayalı genel alan çizici
// ════════════════════════════════════════════════════════════════════════════
namespace {

// Alanın Inspector etiketi: animasyon adı, sık anahtarların Türkçesi ya da anahtar.
const char* fieldLabel(const FieldInfo& f) {
    if (f.animLabel) return f.animLabel;
    static const std::pair<const char*, const char*> kNames[] = {
        { "texturePath", "Görsel" }, { "texture", "Görsel" }, { "size", "Boyut" }, { "layer", "Katman" },
        { "color", "Renk" }, { "offset", "Kayma" }, { "radius", "Yarıçap" }, { "speed", "Hız" },
        { "enabled", "Etkin" }, { "text", "Yazı" }, { "fontPath", "Font" }, { "fontSize", "Punto" },
        { "density", "Yoğunluk" }, { "friction", "Sürtünme" }, { "restitution", "Sekme" },
        { "isSensor", "Algılayıcı" }, { "gravityScale", "Yerçekimi çarpanı" }, { "volume", "Ses düzeyi" },
        { "loop", "Döngü" }, { "zoom", "Yakınlık" }, { "points", "Noktalar" }, { "width", "Genişlik" },
        { "height", "Yükseklik" }, { "mask", "Çarpışma maskesi" }, { "category", "Çarpışma katmanı" },
        { "type", "Tür" }, { "uvOffset", "Sayfa parçası" }, { "uvSize", "Parça boyutu" },
        { "flipX", "Yatay çevir" }, { "flipY", "Dikey çevir" }, { "blend", "Karışım" }, { "filter", "Filtre" },
        { "unshaded", "Işıktan etkilenmez" }, { "energy", "Güç" }, { "shadows", "Gölge" },
        { "closed", "Kapalı" }, { "smooth", "Yumuşak" }, { "progress", "İlerleme" }, { "rotate", "Yöne dön" },
        { "path", "Yol" }, { "fixedRotation", "Dönmesin" }, { "linearDamping", "Hız sönümü" },
        { "angularDamping", "Dönüş sönümü" }, { "bullet", "Hızlı nesne" }, { "canSleep", "Uyuyabilir" },
    };
    for (const auto& [key, name] : kNames)
        if (std::strcmp(f.key, key) == 0) return name;
    return f.key;
}

// Farklı değerli alan "—" gösterir; sürüklenince birincilin değerinden başlar.
const char* mixedFormat(bool mixed, const char* format) { return mixed ? "—" : format; }

// Alanın düzenleyicisi; değişince true. Bilinmeyen/çok değerli alanlar salt okunur.
bool reflectedField(const FieldInfo& f, void* component, bool mixed) {
    void* p = f.access(component);
    const float lo = std::isfinite(f.loadMin) ? f.loadMin : 0.f;
    const float hi = std::isfinite(f.loadMax) ? f.loadMax : 0.f;
    const std::string key = f.key;
    switch (f.type) {
    case FieldType::Bool: {
        ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixed);
        const bool changed = ImGui::Checkbox("##v", static_cast<bool*>(p));
        ImGui::PopItemFlag();
        return changed;
    }
    case FieldType::Int:
        return ImGui::DragInt("##v", static_cast<int*>(p), 0.2f, static_cast<int>(lo), static_cast<int>(hi),
                              mixedFormat(mixed, "%d"));
    case FieldType::UInt16: {
        int v = *static_cast<std::uint16_t*>(p);
        if (!ImGui::DragInt("##v", &v, 1.f, 0, 65535, mixedFormat(mixed, "%d"))) return false;
        *static_cast<std::uint16_t*>(p) = static_cast<std::uint16_t>(std::clamp(v, 0, 65535));
        return true;
    }
    case FieldType::Float:
        return ImGui::DragFloat("##v", static_cast<float*>(p), 0.05f, lo, hi, mixedFormat(mixed, "%.3g"));
    case FieldType::Vec2:
        return ImGui::DragFloat2("##v", &static_cast<glm::vec2*>(p)->x, 0.1f, lo, hi, mixedFormat(mixed, "%.2f"));
    case FieldType::Vec3:
        return ImGui::DragFloat3("##v", &static_cast<glm::vec3*>(p)->x, 0.1f, lo, hi, mixedFormat(mixed, "%.2f"));
    case FieldType::Vec4: {
        const bool color = key.find("olor") != std::string::npos || key == "tint";
        if (color && !mixed) return EditorUI::ColorField("##v", &static_cast<glm::vec4*>(p)->x);
        return ImGui::DragFloat4("##v", &static_cast<glm::vec4*>(p)->x, 0.01f, lo, hi, mixedFormat(mixed, "%.2f"));
    }
    case FieldType::String:
        if (mixed) ImGui::TextDisabled("— (farklı)");
        return InputTextStd("##v", *static_cast<std::string*>(p));
    case FieldType::Enum: {
        const int current = f.getEnum(component);
        const char* preview = mixed ? "—" : "?";
        for (const EnumName& n : f.enums)
            if (!mixed && n.value == current) preview = n.name;
        bool changed = false;
        if (EditorUI::BeginCombo("##v", preview)) {
            for (const EnumName& n : f.enums)
                if (ImGui::Selectable(n.name, !mixed && n.value == current)) {
                    f.setEnum(component, n.value);
                    changed = true;
                }
            ImGui::EndCombo();
        }
        return changed;
    }
    case FieldType::Points:
        ImGui::TextDisabled(mixed ? "farklı noktalar" : "%zu nokta", static_cast<const std::vector<glm::vec2>*>(p)->size());
        return false;
    }
    return false;
}

} // namespace

void InspectorPanel::drawMulti(Scene& scene, entt::entity primary, const std::vector<entt::entity>& items) {
    auto& reg = scene.getRegistry();
    const auto& pal = EditorTheme::pal();
    std::vector<entt::entity> others;
    for (const entt::entity e : items)
        if (e != primary && reg.valid(e)) others.push_back(e);

    // ── Başlık: kaç nesne, adları ───────────────────────────────────────
    ImGui::TextColored(pal.accent, "%zu nesne seçili", others.size() + 1);
    {
        std::string names;
        int listed = 0;
        for (const entt::entity e : items) {
            if (!reg.valid(e)) continue;
            if (listed++ == 5) { names += ", …"; break; }
            if (!names.empty()) names += ", ";
            names += reg.all_of<TagComponent>(e) ? reg.get<TagComponent>(e).name : "?";
        }
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextColored(pal.textDim, "%s", names.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::PushTextWrapPos(0.f);
    ImGui::TextColored(pal.textDim, "Farklı değerler \"—\" görünür; değiştirilen alan hepsine yazılır.");
    ImGui::PopTextWrapPos();
    ImGui::Spacing();

    // ── Etkin / görünür ─────────────────────────────────────────────────
    auto state = [&](entt::entity e) {
        const auto* s = reg.try_get<EntityStateComponent>(e);
        return std::pair<bool, bool>(!s || s->enabled, !s || s->visible);
    };
    if (EditorUI::BeginProperties("##multi_state")) {
        const auto [en, vis] = state(primary);
        bool mixedEn = false, mixedVis = false;
        for (const entt::entity e : others) {
            mixedEn = mixedEn || state(e).first != en;
            mixedVis = mixedVis || state(e).second != vis;
        }
        Property("Etkin");
        bool enabled = en;
        ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixedEn);
        if (ImGui::Checkbox("##men", &enabled))
            for (const entt::entity e : items) scene.setEnabled(e, enabled);
        ImGui::PopItemFlag();
        Property("Görünür");
        bool visible = vis;
        ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixedVis);
        if (ImGui::Checkbox("##mvis", &visible))
            for (const entt::entity e : items) scene.setVisible(e, visible);
        ImGui::PopItemFlag();
        EditorUI::EndProperties();
    }

    // ── Dönüşüm (yerel): eksen başına; değişen eksen hepsine ────────────
    if (reg.all_of<TransformComponent>(primary) &&
        EditorUI::ComponentHeader("multi_transform", Icon::Move, "Dönüşüm")) {
        if (EditorUI::BeginProperties("##multi_tr")) {
            auto axisRow = [&](const char* label, const char* id, auto member, int n, float speed, const char* fmt) {
                Property(label);
                float* pv = &(reg.get<TransformComponent>(primary).*member).x;
                bool mixed = false;
                for (const entt::entity e : others)
                    if (const auto* t = reg.try_get<TransformComponent>(e))
                        for (int i = 0; i < n; ++i) mixed = mixed || (&(t->*member).x)[i] != pv[i];
                float v[3] = { pv[0], pv[1], pv[2] };
                if (ImGui::DragScalarN(id, ImGuiDataType_Float, v, n, speed, nullptr, nullptr, mixedFormat(mixed, fmt)))
                    for (int i = 0; i < n; ++i)
                        if (v[i] != pv[i])
                            for (const entt::entity e : items)
                                if (auto* t = reg.try_get<TransformComponent>(e)) (&(t->*member).x)[i] = v[i];
            };
            axisRow("Konum", "##mpos", &TransformComponent::position, 2, 1.f, "%.1f");
            // Açı: yalnız Z.
            Property("Açı");
            float& rz = reg.get<TransformComponent>(primary).rotation.z;
            bool mixedRot = false;
            for (const entt::entity e : others)
                if (const auto* t = reg.try_get<TransformComponent>(e)) mixedRot = mixedRot || t->rotation.z != rz;
            float angle = rz;
            if (ImGui::DragFloat("##mrot", &angle, 0.5f, 0.f, 0.f, mixedFormat(mixedRot, "%.1f°")))
                for (const entt::entity e : items)
                    if (auto* t = reg.try_get<TransformComponent>(e)) t->rotation.z = angle;
            axisRow("Ölçek", "##mscale", &TransformComponent::scale, 2, 0.01f, "%.2f");
            EditorUI::EndProperties();
        }
    }

    // ── Hepsinde olan bileşenler: yansıma alanları ──────────────────────
    std::string partial;
    for (const ComponentInfo& info : ComponentRegistry::all()) {
        if (!info.has || info.key == "State") continue;
        int count = 0;
        for (const entt::entity e : items) count += info.has(reg, e) ? 1 : 0;
        if (count == 0) continue;
        const std::string name = info.name.empty() ? info.key : info.name;
        if (count < static_cast<int>(items.size())) {
            partial += (partial.empty() ? "" : ", ") + name + " (" + std::to_string(count) + "/" +
                       std::to_string(items.size()) + ")";
            continue;
        }
        bool remove = false;
        const std::string id = "multi_" + info.key;
        if (!EditorUI::ComponentHeader(id.c_str(), ComponentIcons::of(info), name.c_str(), &remove)) {
            if (remove) for (const entt::entity e : items) info.remove(reg, e);
            continue;
        }
        if (info.fields.empty() || !info.find) {
            ImGui::TextDisabled("Bu bileşen birlikte düzenlenemez; nesneleri tek tek seç.");
        } else if (EditorUI::BeginProperties(("##" + id).c_str())) {
            void* mine = info.find(reg, primary);
            for (const FieldInfo& f : info.fields) {
                ImGui::PushID(f.key);
                bool mixed = false;
                for (const entt::entity e : others)
                    if (const void* theirs = info.find(reg, e)) mixed = mixed || !SceneJson::fieldEquals(f, mine, theirs);
                Property(fieldLabel(f));
                if (reflectedField(f, mine, mixed))
                    for (const entt::entity e : others)
                        if (void* theirs = info.find(reg, e)) SceneJson::copyField(f, theirs, mine);
                ImGui::PopID();
            }
            EditorUI::EndProperties();
        }
        if (remove) for (const entt::entity e : items) info.remove(reg, e);
        ImGui::Spacing();
    }
    if (!partial.empty()) {
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextColored(pal.textDim, "Yalnız bazılarında: %s", partial.c_str());
        ImGui::PopTextWrapPos();
    }
}

void InspectorPanel::drawScriptProperties(NativeScriptComponent& ns) {
    if (ns.scriptName.empty() || !ScriptRegistry::has(ns.scriptName)) return;
    const auto& declared = ScriptRegistry::describe(ns.scriptName);
    const auto& pal = EditorTheme::pal();
    ImGui::Spacing();
    if (declared.empty()) {
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextColored(pal.textDim, "Bu script Inspector'a ayar açmıyor. Değişkenlerini burada "
                                        "ayarlamak için script'e properties() ekle (şablonda örnek var).");
        ImGui::PopTextWrapPos();
        return;
    }
    const bool live = ns.instance != nullptr;
    const std::vector<ScriptProperties::Info> current =
        live ? ScriptRegistry::readProperties(ns) : std::vector<ScriptProperties::Info>{};
    ImGui::TextColored(pal.textDim, "%s", live ? "AYARLAR  ·  oyundaki değerler" : "AYARLAR");
    if (!EditorUI::BeginProperties("##script_props")) return;
    const float h = ImGui::GetFrameHeight();
    for (std::size_t i = 0; i < declared.size(); ++i) {
        const ScriptProperties::Info& p = declared[i];
        ImGui::PushID(p.name.c_str());
        const auto stored = ns.propertyValues.find(p.name);
        const bool overridden = stored != ns.propertyValues.end();
        // Gösterilen değer: oyunda canlı değer, değilse kayıtlı ya da varsayılan.
        ScriptValue shown = p.value;
        if (live && i < current.size() && current[i].name == p.name) shown = current[i].value;
        else if (overridden && stored->second.kind == p.value.kind) shown = stored->second;
        else if (overridden && p.type == ScriptProperties::Type::Bool &&
                 stored->second.kind == ScriptValue::Kind::Number) shown.number.x = stored->second.number.x;
        std::string tip = p.tip;
        if (!tip.empty()) tip += "\n";
        tip += overridden ? "Bu nesneye özel değer." : "Script'teki varsayılan.";
        const std::string label = paramLabel(p.name);
        Property(label.c_str(), tip.c_str());
        const float rowX = ImGui::GetCursorPosX();
        const float avail = ImGui::GetContentRegionAvail().x;
        ImGui::SetNextItemWidth(avail - h - 4.f);
        bool changed = false;
        const bool ranged = p.max > p.min;
        switch (p.type) {
        case ScriptProperties::Type::Float:
            changed = ranged ? EditorUI::SliderFloat("##v", &shown.number.x, p.min, p.max, "%.2f")
                             : ImGui::DragFloat("##v", &shown.number.x, 0.1f, 0.f, 0.f, "%.2f");
            break;
        case ScriptProperties::Type::Int: {
            int v = static_cast<int>(std::lround(shown.number.x));
            changed = ranged ? EditorUI::SliderInt("##v", &v, static_cast<int>(p.min), static_cast<int>(p.max))
                             : ImGui::DragInt("##v", &v, 0.2f);
            shown.number.x = static_cast<float>(v);
            break;
        }
        case ScriptProperties::Type::Bool: {
            bool b = shown.number.x > 0.5f;
            if (ImGui::Checkbox("##v", &b)) { shown.number.x = b ? 1.f : 0.f; changed = true; }
            break;
        }
        case ScriptProperties::Type::String: {
            std::string text = shown.text;
            ImGui::SetNextItemWidth(avail - h - 4.f);
            if (InputTextStd("##v", text, 256)) { shown.text = text; changed = true; }
            break;
        }
        case ScriptProperties::Type::Vec2:
            changed = EditorUI::DragVec2("##v", &shown.number.x, 0.5f);
            break;
        case ScriptProperties::Type::Color:
            changed = EditorUI::ColorField("##v", &shown.number.x, avail - h - 4.f);
            break;
        }
        const float itemH = ImGui::GetItemRectSize().y;
        ImGui::SameLine(0.f, 0.f);
        ImGui::SetCursorPosX(rowX + avail - h);
        if (itemH > h) ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (itemH - h) * 0.5f);
        if (EditorUI::ToolButton("##reset", Icon::Undo, false, overridden, "Varsayılana döndür", ImVec2(h, h))) {
            ns.propertyValues.erase(p.name);
            if (live) {   // çalışan script'e varsayılanı geri yaz
                ScriptValueMap defaults{ { p.name, p.value } };
                std::swap(defaults, ns.propertyValues);
                ScriptRegistry::applyProperties(ns);
                std::swap(defaults, ns.propertyValues);
            }
        } else if (changed) {
            shown.kind = p.value.kind;
            ns.propertyValues[p.name] = shown;
            if (live) ScriptRegistry::applyProperties(ns);
        }
        ImGui::PopID();
    }
    EditorUI::EndProperties();
}

// ── Bileşen ekle ────────────────────────────────────────────────────────────
entt::entity InspectorPanel::drawAddComponent(Scene& scene, entt::entity e) {
    auto& reg = scene.getRegistry();
    const auto& pal = EditorTheme::pal();
    ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::alpha(pal.accent, 0.14f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::alpha(pal.accent, 0.26f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorTheme::alpha(pal.accent, 0.36f));
    ImGui::PushStyleColor(ImGuiCol_Text, pal.accentHi);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    if (ImGui::Button("+  Bileşen ekle", ImVec2(-FLT_MIN, 34.f)) || m_openAddMenu) {
        m_openAddMenu = false;
        std::snprintf(m_addFilter, sizeof(m_addFilter), "%s", m_openAddFilter.c_str());
        m_openAddFilter.clear();
        ImGui::SetNextWindowPos(ImVec2(pos.x, pos.y + 38.f));
        ImGui::OpenPopup("##addcomp");
    }
    ImGui::PopStyleColor(4);

    if (!ImGui::BeginPopup("##addcomp")) return entt::null;
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(260.f);
    ImGui::InputTextWithHint("##filter", "Bileşen ara...", m_addFilter, sizeof(m_addFilter));

    // Editörden eklenince ilk ayar (görsele sığdır, varsayılan font, arayüz kutusu).
    // Listede olmayan bileşen varsayılan değerleriyle eklenir.
    struct Setup { const char* key; void (*add)(entt::registry&, entt::entity); };
    static const Setup kSetups[] = {
        { "Sprite",
          [](entt::registry& r, entt::entity x) {
              auto& s = r.emplace<SpriteComponent>(x);
              s.textureID = Renderer2D::getWhiteTextureID(); s.size = { 64.f, 64.f }; } },
        { "Text",
          [](entt::registry& r, entt::entity x) {
              auto& t = r.emplace<TextComponent>(x);
              t.text = "Metin";
              t.fontPath = EntityTemplates::defaultFontPath();   // fontsuz metin görünmezdi
          } },
        { "AnimationPlayer",
          [](entt::registry& r, entt::entity x) {
              auto& ap = r.emplace<AnimationPlayerComponent>(x);
              AnimationClip clip;
              clip.name = "animasyon";
              ap.animations.push_back(clip); } },
        { "AnimationTree",
          [](entt::registry& r, entt::entity x) {
              // Nesnenin animasyonlarından birer durum (Oynatıcı'nınkiler, yoksa sprite klipleri).
              auto& tree = r.emplace<AnimationTreeComponent>(x);
              std::vector<std::string> names;
              if (const auto* ap = r.try_get<AnimationPlayerComponent>(x))
                  for (const AnimationClip& c : ap->animations) names.push_back(c.name);
              if (names.empty())
                  if (const auto* sa = r.try_get<SpriteAnimationComponent>(x))
                      for (const SpriteClip& c : sa->clips) names.push_back(c.name);
              if (names.empty()) names.push_back("");
              for (size_t i = 0; i < names.size(); ++i) {
                  AnimState s;
                  s.name = names[i].empty() ? "Bekle" : names[i];
                  s.name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s.name[0])));
                  if (tree.findState(s.name) >= 0) s.name += " " + std::to_string(i + 1);
                  s.animation = names[i];
                  s.position = { static_cast<float>(i % 3) * 220.f, static_cast<float>(i / 3) * 110.f };
                  tree.states.push_back(s);
              }
              tree.start = tree.states.front().name; } },
        { "BoxCollider",
          [](entt::registry& r, entt::entity x) {
              auto& b = r.emplace<BoxColliderComponent>(x);
              if (auto* s = r.try_get<SpriteComponent>(x)) b.size = s->size; else b.size = { 48.f, 48.f }; } },
        { "CircleCollider",
          [](entt::registry& r, entt::entity x) { r.emplace<CircleColliderComponent>(x).radius = 24.f; } },
        { "CapsuleCollider",
          [](entt::registry& r, entt::entity x) {
              auto& c = r.emplace<CapsuleColliderComponent>(x);
              if (const auto* s = r.try_get<SpriteComponent>(x)) {   // görsele sığdır
                  c.radius = std::max(1.f, std::abs(s->size.x) * 0.5f);
                  c.height = std::max(c.radius * 2.f, std::abs(s->size.y));
              } } },
        { "PolygonCollider",
          [](entt::registry& r, entt::entity x) {
              auto& c = r.emplace<PolygonColliderComponent>(x);
              if (const auto* p = r.try_get<Polygon2DComponent>(x)) c.points = p->points;
              else if (const auto* s = r.try_get<SpriteComponent>(x)) {
                  const glm::vec2 h = s->size * 0.5f;
                  c.points = { { -h.x, -h.y }, { h.x, -h.y }, { h.x, h.y }, { -h.x, h.y } };
              } } },
        { "ChainCollider",
          [](entt::registry& r, entt::entity x) {
              auto& c = r.emplace<ChainColliderComponent>(x);
              if (const auto* l = r.try_get<Line2DComponent>(x)) { c.points = l->points; c.closed = l->closed; }
          } },
        { "CharacterBody",
          [](entt::registry& r, entt::entity x) {
              r.emplace<CharacterBodyComponent>(x);
              // Karakter kinematik bir gövde ve bir şekil ister: yoksa eklenir.
              auto& rb = r.get_or_emplace<RigidBodyComponent>(x);
              rb.type = RigidBodyComponent::BodyType::Kinematic;
              rb.fixedRotation = true;
              if (!r.any_of<CapsuleColliderComponent, BoxColliderComponent, CircleColliderComponent>(x)) {
                  auto& c = r.emplace<CapsuleColliderComponent>(x);
                  if (const auto* s = r.try_get<SpriteComponent>(x)) {
                      c.radius = std::max(1.f, std::abs(s->size.x) * 0.4f);
                      c.height = std::max(c.radius * 2.f, std::abs(s->size.y) * 0.95f);
                  }
              } } },
        { "LightOccluder2D",
          [](entt::registry& r, entt::entity x) {
              auto& o = r.emplace<LightOccluder2DComponent>(x);
              if (auto* s = r.try_get<SpriteComponent>(x)) {   // görselin kenarlarına
                  const glm::vec2 h = s->size * 0.5f;
                  o.points = { { -h.x, -h.y }, { h.x, -h.y }, { h.x, h.y }, { -h.x, h.y } };
              } } },
        { "Parallax",
          [](entt::registry& r, entt::entity x) {
              auto& p = r.emplace<ParallaxComponent>(x);
              p.relative = true;   // editörde konduğu yerde görünür
              if (const auto* s = r.try_get<SpriteComponent>(x)) p.repeatSize = { std::abs(s->size.x), 0.f };
          } },
        { "Tilemap",
          [](entt::registry& r, entt::entity x) {
              auto& t = r.emplace<TilemapComponent>(x);
              t.width = 16; t.height = 8; t.cellSize = 32.f; t.ensureSize(); } },
        { "UIRect",
          [](entt::registry& r, entt::entity x) { ensureUIRect(r, x, { 200.f, 60.f }); } },
        { "UIPanel",
          [](entt::registry& r, entt::entity x) {
              ensureUIRect(r, x, { 360.f, 240.f }); r.emplace<UIPanelComponent>(x); } },
        { "UILabel",
          [](entt::registry& r, entt::entity x) {
              ensureUIRect(r, x, { 240.f, 40.f }, UIMouseFilter::Ignore);
              r.emplace<UILabelComponent>(x).fontPath = EntityTemplates::defaultFontPath(); } },
        { "UIImage",
          [](entt::registry& r, entt::entity x) {
              ensureUIRect(r, x, { 128.f, 128.f }, UIMouseFilter::Ignore); r.emplace<UIImageComponent>(x); } },
        { "UIButton",
          [](entt::registry& r, entt::entity x) {
              ensureUIRect(r, x, { 220.f, 52.f });
              r.emplace<UIButtonComponent>(x).fontPath = EntityTemplates::defaultFontPath(); } },
        { "UIProgressBar",
          [](entt::registry& r, entt::entity x) {
              ensureUIRect(r, x, { 280.f, 22.f }, UIMouseFilter::Ignore); r.emplace<UIProgressBarComponent>(x); } },
        { "UISlider",
          [](entt::registry& r, entt::entity x) {
              ensureUIRect(r, x, { 280.f, 30.f }); r.emplace<UISliderComponent>(x); } },
        { "UICheckBox",
          [](entt::registry& r, entt::entity x) {
              ensureUIRect(r, x, { 240.f, 34.f });
              r.emplace<UICheckBoxComponent>(x).fontPath = EntityTemplates::defaultFontPath(); } },
        { "UIContainer",
          [](entt::registry& r, entt::entity x) {
              ensureUIRect(r, x, { 260.f, 200.f }, UIMouseFilter::Ignore); r.emplace<UIContainerComponent>(x); } },
    };
    auto addComponent = [&](const ComponentInfo& info) {
        for (const Setup& setup : kSetups)
            if (info.key == setup.key) return setup.add(reg, e);
        info.emplace(reg, e);
    };

    // Menü kayıttan üretilir (ComponentInfo::name/category/icon/keywords);
    // kategoriler bu sırayla, bilinmeyenler sonda.
    static const char* const kCategories[] = { "Görünüm", "Fizik", "Işık", "Ses",
                                               "Efekt ve harita", "Davranış", "Arayüz" };
    auto rank = [](const std::string& category) {
        const auto it = std::find(std::begin(kCategories), std::end(kCategories), category);
        return static_cast<int>(it - std::begin(kCategories));
    };
    std::vector<const ComponentInfo*> entries;
    for (const ComponentInfo& info : ComponentRegistry::all())
        if (!info.name.empty() && info.has && info.emplace) entries.push_back(&info);
    std::stable_sort(entries.begin(), entries.end(), [&](const ComponentInfo* a, const ComponentInfo* b) {
        const int ra = rank(a->category), rb = rank(b->category);
        return ra != rb ? ra < rb : a->category < b->category;   // bilinmeyenler de kendi aralarında öbeklenir
    });

    entt::entity select = entt::null;
    // Nesne başına tek script (Godot gibi): ikinci davranış bir çocuk
    // nesnede çalışır. Script'i olan nesnede öğe gizlenmez, bunu önerir.
    auto secondScript = [&](const ComponentInfo* entry) { return entry->key == "Script" && entry->has(reg, e); };
    auto available = [&](const ComponentInfo* entry) { return !entry->has(reg, e) || secondScript(entry); };
    // Bileşen satırı: simge + ad; aramada kategorisi sağda soluk yazılır.
    auto row = [&](const ComponentInfo* entry, bool showCategory) {
        const bool second = secondScript(entry);
        ImGui::PushID(entry->key.c_str());
        if (ImGui::Selectable("##add", false, 0, ImVec2(260.f, 26.f))) {
            if (second) {
                const std::string owner = reg.all_of<TagComponent>(e) ? reg.get<TagComponent>(e).name : "Nesne";
                Entity child = scene.createChild(e, Hierarchy::uniqueName(reg, e, owner + " Davranış"));
                child.addComponent<NativeScriptComponent>();
                select = child.getHandle();
            } else {
                addComponent(*entry);
            }
            ImGui::CloseCurrentPopup();
        }
        if (second && ImGui::IsItemHovered())
            ImGui::SetTooltip("Bir nesnede tek script olur. İkinci davranış bu nesnenin altına\n"
                              "kurulan çocuk nesnede çalışır; çocuk ebeveyniyle birlikte hareket eder\n"
                              "ve script'i parent() ile ebeveyne ulaşır.");
        const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float cy = (mn.y + mx.y) * 0.5f;
        EditorUI::DrawIcon(dl, ComponentIcons::of(*entry), ImVec2(mn.x + 12.f, cy), 6.5f,
                           EditorTheme::U32(pal.accent), 1.6f);
        const std::string label = second ? entry->name + " (çocuk nesneye)" : entry->name;
        const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
        dl->AddText(ImVec2(mn.x + 28.f, cy - ts.y * 0.5f), EditorTheme::U32(pal.text), label.c_str());
        if (showCategory) {
            const ImVec2 cs = ImGui::CalcTextSize(entry->category.c_str());
            dl->AddText(ImVec2(mx.x - cs.x - 8.f, cy - cs.y * 0.5f), EditorTheme::U32(pal.textDim),
                        entry->category.c_str());
        }
        ImGui::PopID();
    };

    bool any = false;
    if (m_addFilter[0]) {
        // Arama: bütün kategorilerden düz liste (Türkçe harf duyarsız).
        for (const ComponentInfo* entry : entries) {
            if (!available(entry) ||
                !TextSearch::containsQuery(entry->name + " " + entry->keywords + " " + entry->category, m_addFilter))
                continue;
            any = true;
            row(entry, true);
        }
        if (!any) ImGui::TextDisabled("Eşleşen bileşen yok.");
    } else {
        // Kategoriler alt menüdür: üzerine gelince sağda kendi listesi açılır.
        auto categoryIcon = [](const std::string& category) {
            if (category == "Görünüm") return Icon::Scene;
            if (category == "Fizik") return Icon::Capsule;
            if (category == "Işık") return Icon::Light;
            if (category == "Ses") return Icon::Sound;
            if (category == "Efekt ve harita") return Icon::Spark;
            if (category == "Davranış") return Icon::Code;
            if (category == "Arayüz") return Icon::UIPanel;
            return Icon::Box;
        };
        for (std::size_t i = 0; i < entries.size();) {
            const std::string& category = entries[i]->category;
            std::size_t end = i;
            bool hasAny = false;
            while (end < entries.size() && entries[end]->category == category) hasAny |= available(entries[end++]);
            if (hasAny) {
                any = true;
                if (EditorUI::BeginIconMenu(category.c_str(), categoryIcon(category))) {
                    for (std::size_t k = i; k < end; ++k)
                        if (available(entries[k])) row(entries[k], false);
                    ImGui::EndMenu();
                }
            }
            i = end;
        }
        if (!any) ImGui::TextDisabled("Eklenecek bileşen yok.");
    }
    ImGui::EndPopup();
    return select;
}

// ── Seçim yokken: sahnenin kendisi ─────────────────────────────────────────
void InspectorPanel::drawScene(Scene& scene, const SceneInspectorInfo* info) {
    const auto& pal = EditorTheme::pal();
    auto& reg = scene.getRegistry();
    const std::string file = info ? info->file : std::string{};
    const std::string title = file.empty() ? scene.getName()
                                           : std::filesystem::path(file).stem().string();

    // Başlık kartı
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        const float h = 58.f;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), EditorTheme::U32(pal.bg1), 10.f);
        dl->AddRectFilled(p, ImVec2(p.x + 4.f, p.y + h), EditorTheme::U32(pal.accent), 2.f);
        EditorUI::DrawIcon(dl, Icon::Scene, ImVec2(p.x + 26.f, p.y + h * 0.5f), 8.f,
                           EditorTheme::U32(pal.accent), 1.7f);
        dl->AddText(ImVec2(p.x + 46.f, p.y + 10.f), EditorTheme::U32(pal.text), title.c_str());
        std::string sub = file.empty() ? "kaydedilmemiş sahne" : file;
        if (info && info->dirty) sub += "  ·  kaydedilmedi";
        dl->AddText(ImVec2(p.x + 46.f, p.y + 31.f), EditorTheme::U32(pal.textDim), sub.c_str());
        ImGui::Dummy(ImVec2(w, h));
    }
    ImGui::Spacing();

    if (info) {
        if (info->isStartScene) {
            ImGui::PushStyleColor(ImGuiCol_Text, pal.accent2);
            ImGui::TextUnformatted("●  Oyun bu sahneyle başlar");
            ImGui::PopStyleColor();
        } else if (info->makeStartScene) {
            if (!info->editable) ImGui::BeginDisabled();
            if (ImGui::Button("Başlangıç sahnesi yap", ImVec2(-FLT_MIN, 0.f)))
                info->makeStartScene();
            if (!info->editable) ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("Oyun (dışa aktarılan paket dahil) bu sahneyle açılır.");
        }
    }
    ImGui::Spacing();

    const bool editable = !info || info->editable;
    if (!editable) ImGui::BeginDisabled();
    SceneSettings& st = scene.settings();

    if (EditorUI::ComponentHeader("scene_physics", Icon::Box, "Fizik") &&
        EditorUI::BeginProperties("##sphys")) {
        Property("Yerçekimi", "px/sn². Platform oyunları için aşağı doğru, kuşbakışı için 0.");
        EditorUI::DragVec2("##grav", &st.gravity.x, 5.f, -10000.f, 10000.f, "%.0f");
        // Hazır değerler: alanın genişliğini paylaşan parçalı düğme; geçerli
        // değere denk gelen parça vurgulanır.
        Property("Hazır", "Platform: -800 · Ay: -260 · Yok: kuşbakışı oyunlar");
        static const char* kPresetNames[] = { "Platform", "Ay", "Yok" };
        static const float kPresetY[] = { -800.f, -260.f, 0.f };
        int current = -1;
        for (int i = 0; i < 3; ++i)
            if (st.gravity.x == 0.f && st.gravity.y == kPresetY[i]) current = i;
        if (const int picked = EditorUI::Segmented("##grav_presets", kPresetNames, 3, current);
            picked >= 0)
            st.gravity = { 0.f, kPresetY[picked] };
        EditorUI::EndProperties();
    }
    ImGui::Spacing();
    if (EditorUI::ComponentHeader("scene_nav", Icon::Move, "Yol bulma") &&
        EditorUI::BeginProperties("##snav")) {
        NavigationSettings& nav = st.navigation;
        Property("Hücre boyu", "Yol bulma ızgarasının hücresi. Küçük hücre dar\n"
                               "geçitleri bulur ama hesaplama yavaşlar.");
        ImGui::DragFloat("##ncell", &nav.cellSize, 0.5f, 4.f, 256.f, "%.0f px");
        Property("Ajan yarıçapı", "Yollar engellerden en az bu kadar uzak geçer.");
        ImGui::DragFloat("##nrad", &nav.agentRadius, 0.5f, 0.f, 512.f, "%.0f px");
        Property("Çapraz yürüyüş"); ImGui::Checkbox("##ndiag", &nav.diagonal);
        EditorUI::EndProperties();
    }
    ImGui::Spacing();
    if (EditorUI::ComponentHeader("scene_music", Icon::Sound, "Müzik") &&
        EditorUI::BeginProperties("##smusic")) {
        Property("Parça", "Sahne açılınca çalar. Boşsa açılınca müzik susar.");
        EditorUI::AssetField("##music", st.music, EditorUI::AssetKind::Audio, "Müzik yok");
        Property("Ses düzeyi");
        EditorUI::SliderFloat("##mvol", &st.musicVolume, 0.f, 1.f, "%.2f");
        EditorUI::EndProperties();
    }
    ImGui::Spacing();
    // Görüntü ortamı (Godot'taki WorldEnvironment): arka plan ve ekran efektleri.
    if (EditorUI::ComponentHeader("scene_env", Icon::Monitor, "Görüntü") &&
        EditorUI::BeginProperties("##senv")) {
        EnvironmentSettings& env = st.environment;
        Property("Üst katman", "Bu sahne başka bir sahnenin üstüne açılınca (pushScene) alttaki\n"
                               "sahne donuk olarak görünmeye devam eder: yarı saydam duraklatma\n"
                               "menüsü, envanter. Arka plan ve ekran efektleri alttakinden gelir.");
        ImGui::Checkbox("##overlay", &st.overlay);
        Property("Y sıralı katmanlar", "İşaretli çizim katmanlarında aşağıdaki (y'si küçük) nesne önde\n"
                                       "çizilir: kuşbakışı oyunda karakter ağacın önünden ve arkasından\n"
                                       "geçer. Sprite'ın Sıralama noktası ayakları gösterebilir.");
        layerMaskField("##ysort", st.ySortLayers);
        Property("Arka plan", "Ekranın temizlendiği renk (oyunda ve Oyun panelinde).");
        if (EditorUI::ColorField("##bg", &env.background.x)) env.background.a = 1.f;
        Property("Ortam ışığı", "Işıksız yerlerin rengi (Godot CanvasModulate).\n"
                                "Beyaz = sahne olduğu gibi; koyulaştırınca 2D ışıklar öne çıkar.");
        ColorField3("##ambient", env.ambientLight);
        Property("Parlama", "Parlak yerler çevresine taşar (bloom).\n"
                            "Toplamalı (Add) çizilen ateş, ışık ve büyüler en çok parlar.");
        ImGui::Checkbox("##glow", &env.glow);
        if (env.glow) {
            Property("Şiddet");
            EditorUI::SliderFloat("##gint", &env.glowIntensity, 0.f, 4.f, "%.2f");
            Property("Eşik", "Bu parlaklığın üstü parlar (0 = her şey).");
            EditorUI::SliderFloat("##gth", &env.glowThreshold, 0.f, 2.f, "%.2f");
            Property("Yayılma");
            EditorUI::SliderFloat("##gsp", &env.glowSpread, 0.5f, 2.f, "%.2f");
        }
        Property("Renk ayarı", "Parlaklık, kontrast, doygunluk ve renk tonu.");
        ImGui::Checkbox("##adj", &env.adjust);
        if (env.adjust) {
            Property("Parlaklık");
            EditorUI::SliderFloat("##bri", &env.brightness, 0.f, 2.f, "%.2f");
            Property("Kontrast");
            EditorUI::SliderFloat("##con", &env.contrast, 0.f, 2.f, "%.2f");
            Property("Doygunluk", "0 = siyah beyaz.");
            EditorUI::SliderFloat("##sat", &env.saturation, 0.f, 2.f, "%.2f");
            Property("Renk tonu");
            ColorField3("##tint", env.tint);
        }
        Property("Vinyet", "Ekranın kenarlarını karartır (ya da renklendirir).");
        ImGui::Checkbox("##vig", &env.vignette);
        if (env.vignette) {
            Property("Şiddet");
            EditorUI::SliderFloat("##vint", &env.vignetteIntensity, 0.f, 1.f, "%.2f");
            Property("Yumuşaklık");
            EditorUI::SliderFloat("##vsm", &env.vignetteSmoothness, 0.f, 1.f, "%.2f");
            Property("Renk");
            ColorField3("##vcol", env.vignetteColor);
        }
        EditorUI::EndProperties();
    }
    if (!editable) ImGui::EndDisabled();
    ImGui::Spacing();

    // İçerik özeti + kamera uyarısı
    const int count = static_cast<int>(reg.view<TagComponent>().size());
    ImGui::TextDisabled("%d nesne", count);
    if (scene.getPrimaryCamera() == entt::null) {
        ImGui::PushStyleColor(ImGuiCol_Text, pal.accent2);
        ImGui::TextWrapped("Sahnede ana kamera yok: oynarken hiçbir şey görünmez.");
        ImGui::PopStyleColor();
        if (info && info->addCamera && editable &&
            ImGui::Button("Kamera ekle", ImVec2(-FLT_MIN, 0.f)))
            info->addCamera();
    }
    ImGui::Spacing();
    ImGui::TextDisabled("Bir nesneyi düzenlemek için sahnede\nya da Hiyerarşi'de seç.");
}
