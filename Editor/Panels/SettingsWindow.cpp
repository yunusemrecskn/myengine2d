#include "Editor/Panels/SettingsWindow.h"
#include "Editor/App/EditorActions.h"
#include "Editor/UI/EditorTheme.h"
#include "Editor/UI/EditorWidgets.h"
#include "Platform/Input.h"
#include "Core/Localization.h"
#include "RHI/GraphicsDevice.h"
#include <imgui.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

namespace fs = std::filesystem;
using EditorUI::Icon;
using EditorUI::Property;

namespace {

constexpr float kNavWidth = 232.f;
constexpr float kFooterHeight = 56.f;

std::string languageName(const std::string& code) {
    if (code == "auto") return "Otomatik (oyuncunun sistem dili)";
    if (code == "tr") return "Türkçe";
    if (code == "en") return "English";
    if (code == "de") return "Deutsch";
    if (code == "fr") return "Français";
    if (code == "es") return "Español";
    std::string upper = code;
    for (char& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return upper;
}

bool inputString(const char* id, std::string& value, const char* hint = nullptr) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%s", value.c_str());
    ImGui::SetNextItemWidth(-FLT_MIN);
    const bool changed = hint ? ImGui::InputTextWithHint(id, hint, buf, sizeof(buf))
                              : ImGui::InputText(id, buf, sizeof(buf));
    if (changed) value = buf;
    return changed;
}

// Küçük yuvarlak etiket (rozet) — çizim listesine; genişliğini döndürür.
float drawPill(ImDrawList* dl, ImVec2 pos, const char* text, ImU32 bg, ImU32 fg) {
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const ImVec2 size(ts.x + 14.f, ts.y + 4.f);
    dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), bg, size.y * 0.5f);
    dl->AddText(ImVec2(pos.x + 7.f, pos.y + 2.f), fg, text);
    return size.x;
}

// Kart: sayfa zemininden bir kat yüksek, kenarlıklı yüzey (derinlik 2).
bool beginCard(const char* id, const char* title, const char* hint = nullptr) {
    const auto& pal = EditorTheme::pal();
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10.f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.f, 16.f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, pal.bg2);
    ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::mix(pal.bg3, pal.text, 0.08f));
    const bool open = ImGui::BeginChild(id, ImVec2(-FLT_MIN, 0.f),
                                        ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders |
                                            ImGuiChildFlags_AlwaysUseWindowPadding);
    if (open && title) {
        ImGui::PushFont(nullptr, 15.f);
        ImGui::TextUnformatted(title);
        ImGui::PopFont();
        if (hint) {
            ImGui::PushStyleColor(ImGuiCol_Text, pal.textDim);
            ImGui::PushTextWrapPos(0.f);
            ImGui::TextUnformatted(hint);
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
        }
        ImGui::Dummy(ImVec2(0.f, 6.f));
    }
    return open;
}

void endCard() {
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
    ImGui::Dummy(ImVec2(0.f, 10.f));
}

bool accentButton(const char* label, ImVec2 size, bool enabled = true) {
    const auto& pal = EditorTheme::pal();
    if (!enabled) ImGui::BeginDisabled();
    ImGui::PushStyleColor(ImGuiCol_Button, pal.accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accentHi);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal.accentLo);
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::onAccent());
    const bool clicked = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    if (!enabled) ImGui::EndDisabled();
    return clicked;
}

const char* bindingKindLabel(InputMap::Binding::Kind kind) {
    switch (kind) {
    case InputMap::Binding::Kind::Key:         return "Klavye";
    case InputMap::Binding::Kind::MouseButton: return "Fare";
    case InputMap::Binding::Kind::PadButton:   return "Oyun kolu";
    case InputMap::Binding::Kind::PadAxis:     return "Çubuk / tetik";
    }
    return "";
}

ImVec4 bindingColor(InputMap::Binding::Kind kind) {
    const auto& pal = EditorTheme::pal();
    switch (kind) {
    case InputMap::Binding::Kind::Key:         return pal.accent;
    case InputMap::Binding::Kind::MouseButton: return pal.accent2;
    case InputMap::Binding::Kind::PadButton:
    case InputMap::Binding::Kind::PadAxis:     return ImVec4(0.66f, 0.55f, 0.98f, 1.f);
    }
    return pal.accent;
}

bool validActionName(const std::string& name) {
    if (name.empty() || name.size() > 48) return false;
    return std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '_' || c == '-' || c == '.';
    });
}

} // namespace

// ════════════════════════════════════════════════════════════════════════════
void SettingsWindow::open(const std::string& projectRoot, Page page) {
    m_root = projectRoot;
    m_hasProject = !projectRoot.empty() && ProjectSettings::isProject(projectRoot);
    m_page = m_hasProject ? page : Page::EditorRendering;
    m_requestOpen = true;
    m_message.clear();
    m_captureAction = -1;
    loadProject();
}

void SettingsWindow::loadProject() {
    m_info = ProjectInfo{};
    if (m_hasProject) ProjectSettings::load(m_root, m_info);
    m_actions = currentActions();
    m_dirty = false;
    // Ses sayfası efektli ilk yolla açılır (yoksa Efekt yolu).
    m_audioBus = static_cast<int>(AudioBus::SFX);
    for (int i = 0; i < kAudioBusCount; ++i)
        if (const AudioBusSettings& b = m_info.audio[static_cast<std::size_t>(i)];
            b.lowPassHz > 0.f || b.echoAmount > 0.f || b.reverbAmount > 0.f) {
            m_audioBus = i;
            break;
        }
}

SettingsWindow::ActionList SettingsWindow::currentActions() {
    ActionList list;
    for (const std::string& name : InputMap::actionNames()) {
        const auto* bindings = InputMap::bindingsOf(name);
        list.emplace_back(name, bindings ? *bindings : std::vector<InputMap::Binding>{});
    }
    std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return list;
}

void SettingsWindow::applyActions(const ActionList& actions) {
    InputMap::clearAll();
    for (const auto& [name, bindings] : actions) {
        InputMap::addAction(name);
        for (const InputMap::Binding& b : bindings) {
            switch (b.kind) {
            case InputMap::Binding::Kind::Key:         InputMap::bindKey(name, static_cast<SDL_Keycode>(b.code)); break;
            case InputMap::Binding::Kind::MouseButton: InputMap::bindMouseButton(name, b.code); break;
            case InputMap::Binding::Kind::PadButton:   InputMap::bindPadButton(name, b.code); break;
            case InputMap::Binding::Kind::PadAxis:
                InputMap::bindPadAxis(name, b.code, b.axisDirection, b.deadZone);
                break;
            }
        }
    }
}

bool SettingsWindow::saveProject() {
    if (!m_hasProject) return false;
    if (m_info.formatVersion == 0) m_info.formatVersion = ProjectSettings::kFormatVersion;
    std::string error;
    if (!ProjectSettings::save(m_root, m_info, &error)) {
        m_message = "project.json yazılamadı: " + error;
        m_messageError = true;
        return false;
    }
    applyActions(m_actions);
    const std::string inputPath = (fs::u8path(m_root) / "input.json").u8string();
    if (!InputMap::save(inputPath)) {
        m_message = "input.json yazılamadı.";
        m_messageError = true;
        return false;
    }
    if (onProjectSaved) onProjectSaved(m_info);
    m_dirty = false;
    m_message = "Proje ayarları kaydedildi.";
    m_messageError = false;
    return true;
}

// ════════════════════════════════════════════════════════════════════════════
void SettingsWindow::draw() {
    static const char* kPopup = "Ayarlar##settings_window";
    if (m_requestOpen) {
        ImGui::OpenPopup(kPopup);
        m_requestOpen = false;
        m_open = true;
    }
    if (!m_open) return;

    const auto& pal = EditorTheme::pal();
    const ImVec2 viewport = ImGui::GetMainViewport()->Size;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(1000.f, viewport.x - 80.f), std::min(680.f, viewport.y - 80.f)),
                             ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, pal.bg1);
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, ImVec4(0.f, 0.f, 0.f, 0.55f));
    const bool visible = ImGui::BeginPopupModal(kPopup, nullptr,
                                                ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings |
                                                    ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);
    if (!visible) {
        m_open = false;
        return;
    }

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    drawNavigation();
    ImGui::SameLine(0.f, 0.f);
    ImGui::BeginGroup();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(28.f, 22.f));
    ImGui::BeginChild("##settings_page", ImVec2(avail.x - kNavWidth, avail.y - kFooterHeight),
                      ImGuiChildFlags_AlwaysUseWindowPadding);
    drawPage();
    ImGui::EndChild();
    ImGui::PopStyleVar();
    drawFooter();
    ImGui::EndGroup();

    // Tuş beklenirken pencere kapanır ya da sayfa değişirse kısayollar kilitli kalmasın.
    if (!m_captureShortcut.empty() && (!m_open || m_page != Page::Shortcuts)) stopShortcutCapture();
    if (!m_open) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void SettingsWindow::drawNavigation() {
    const auto& pal = EditorTheme::pal();
    struct Item { Page page; Icon icon; const char* title; const char* sub; bool project; };
    static const Item kItems[] = {
        { Page::General,         Icon::Gear,     "Genel",            "Ad, sürüm, başlangıç",  true },
        { Page::Display,         Icon::Monitor,  "Görüntü",          "Pencere ve çizim",      true },
        { Page::Input,           Icon::Keyboard, "Girdi",            "Eylemler ve tuşlar",    true },
        { Page::Physics,         Icon::Layers,   "Fizik katmanları", "Çarpışma katmanları",   true },
        { Page::Audio,           Icon::Sound,    "Ses",              "Veri yolları, efektler", true },
        { Page::EditorRendering, Icon::Chip,     "Çizim",            "Editörün arka ucu",     false },
        { Page::Shortcuts,       Icon::Keyboard, "Kısayollar",       "Editörün tuşları",      false },
    };

    // Kenar çubuğu: pencerenin en derin katmanı (bg0), sağında ince ayraç.
    ImGui::PushStyleColor(ImGuiCol_ChildBg, pal.bg0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.f, 20.f));
    ImGui::BeginChild("##settings_nav", ImVec2(kNavWidth, 0.f), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wpos = ImGui::GetWindowPos();
    const ImVec2 wsize = ImGui::GetWindowSize();
    dl->AddLine(ImVec2(wpos.x + wsize.x - 0.5f, wpos.y), ImVec2(wpos.x + wsize.x - 0.5f, wpos.y + wsize.y),
                EditorTheme::U32(pal.border));

    ImGui::PushFont(nullptr, 19.f);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 6.f);
    ImGui::TextUnformatted("Ayarlar");
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0.f, 10.f));

    auto section = [&](const char* text) {
        ImGui::Dummy(ImVec2(0.f, 6.f));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 8.f);
        ImGui::PushFont(nullptr, 11.5f);
        ImGui::TextColored(pal.textDim, "%s", text);
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(0.f, 2.f));
    };

    section("PROJE");
    for (const Item& item : kItems) {
        if (!item.project && item.page == Page::EditorRendering) section("EDİTÖR");
        const bool enabled = !item.project || m_hasProject;
        const bool selected = m_page == item.page;
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const ImVec2 size(ImGui::GetContentRegionAvail().x, 50.f);
        ImGui::PushID(item.title);
        if (!enabled) ImGui::BeginDisabled();
        const bool clicked = ImGui::InvisibleButton("##nav", size);
        const bool hovered = ImGui::IsItemHovered();
        if (!enabled) ImGui::EndDisabled();
        ImGui::PopID();
        if (clicked && enabled) m_page = item.page;

        const ImVec2 max(pos.x + size.x, pos.y + size.y);
        if (selected) {
            dl->AddRectFilled(pos, max, EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.15f)), 9.f);
            dl->AddRectFilled(ImVec2(pos.x, pos.y + 12.f), ImVec2(pos.x + 3.f, max.y - 12.f),
                              EditorTheme::U32(pal.accent), 2.f);
        } else if (hovered && enabled) {
            dl->AddRectFilled(pos, max, EditorTheme::U32(pal.bg1), 9.f);
        }
        const float alpha = enabled ? 1.f : 0.4f;
        const ImVec4 iconCol = selected ? pal.accent : pal.textDim;
        dl->AddCircleFilled(ImVec2(pos.x + 26.f, pos.y + size.y * 0.5f), 15.f,
                            EditorTheme::U32(EditorTheme::alpha(selected ? pal.accent : pal.bg2,
                                                                (selected ? 0.18f : 1.f) * alpha)));
        EditorUI::DrawIcon(dl, item.icon, ImVec2(pos.x + 26.f, pos.y + size.y * 0.5f), 7.f,
                           EditorTheme::U32(EditorTheme::alpha(iconCol, alpha)), 1.6f);
        dl->AddText(ImVec2(pos.x + 50.f, pos.y + 8.f),
                    EditorTheme::U32(EditorTheme::alpha(selected ? pal.text : EditorTheme::mix(pal.text, pal.textDim, 0.2f), alpha)),
                    item.title);
        ImGui::PushFont(nullptr, 12.f);
        dl->AddText(ImVec2(pos.x + 50.f, pos.y + 28.f),
                    EditorTheme::U32(EditorTheme::alpha(pal.textDim, alpha)), item.sub);
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(0.f, 2.f));
    }
    if (!m_hasProject) {
        ImGui::Dummy(ImVec2(0.f, 10.f));
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextColored(pal.textDim, "Proje ayarları için önce bir proje açın.");
        ImGui::PopTextWrapPos();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void SettingsWindow::drawPage() {
    const auto& pal = EditorTheme::pal();
    struct Head { Icon icon; const char* title; const char* desc; };
    Head head{};
    switch (m_page) {
    case Page::General:
        head = { Icon::Gear, "Genel", "Oyunun adı, sürümü ve hangi sahneyle başlayacağı." };
        break;
    case Page::Display:
        head = { Icon::Monitor, "Görüntü", "Oyun penceresinin boyutu ve oyunun hangi grafik arayüzüyle çizileceği." };
        break;
    case Page::Input:
        head = { Icon::Keyboard, "Girdi", "Oyun kodu tuşlara değil eylemlere bakar: tuşu buradan değiştirmek kodu değiştirmez." };
        break;
    case Page::Physics:
        head = { Icon::Layers, "Fizik katmanları", "Çarpıştırıcıların hangi katmanda olduğu ve hangileriyle çarpıştığı." };
        break;
    case Page::Audio:
        head = { Icon::Sound, "Ses", "Seslerin aktığı veri yolları, yolların ses düzeyi ve efektleri." };
        break;
    case Page::EditorRendering:
        head = { Icon::Chip, "Çizim", "Editörün kendisinin kullandığı grafik arayüzü. Oyunun ayarı Görüntü sayfasındadır." };
        break;
    case Page::Shortcuts:
        head = { Icon::Keyboard, "Kısayollar", "Editör eylemlerinin tuşları. Menüler, komut paleti ve Hakkında'daki tablo da bunları gösterir." };
        break;
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    dl->AddRectFilled(p, ImVec2(p.x + 40.f, p.y + 40.f), EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.16f)), 11.f);
    EditorUI::DrawIcon(dl, head.icon, ImVec2(p.x + 20.f, p.y + 20.f), 9.f, EditorTheme::U32(pal.accent), 1.8f);
    ImGui::SetCursorScreenPos(ImVec2(p.x + 54.f, p.y - 1.f));
    ImGui::BeginGroup();
    ImGui::PushFont(nullptr, 21.f);
    ImGui::TextUnformatted(head.title);
    ImGui::PopFont();
    ImGui::PushStyleColor(ImGuiCol_Text, pal.textDim);
    ImGui::PushTextWrapPos(0.f);
    ImGui::TextUnformatted(head.desc);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::EndGroup();
    ImGui::Dummy(ImVec2(0.f, 14.f));

    switch (m_page) {
    case Page::General:         drawGeneral(); break;
    case Page::Display:         drawDisplay(); break;
    case Page::Input:           drawInput(); break;
    case Page::Physics:         drawPhysics(); break;
    case Page::Audio:           drawAudio(); break;
    case Page::EditorRendering: drawEditorRendering(); break;
    case Page::Shortcuts:       drawShortcuts(); break;
    }
}

void SettingsWindow::drawFooter() {
    const auto& pal = EditorTheme::pal();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    dl->AddLine(p, ImVec2(p.x + width, p.y), EditorTheme::U32(pal.border));
    const float buttonH = 32.f;
    const float y = (kFooterHeight - buttonH) * 0.5f;
    ImGui::SetCursorScreenPos(ImVec2(p.x + 24.f, p.y + y + (buttonH - ImGui::GetTextLineHeight()) * 0.5f));
    const bool projectPage = m_page != Page::EditorRendering && m_page != Page::Shortcuts;
    if (projectPage && m_dirty) {
        const ImVec2 dot = ImGui::GetCursorScreenPos();
        dl->AddCircleFilled(ImVec2(dot.x + 4.f, dot.y + ImGui::GetTextLineHeight() * 0.5f), 4.f,
                            EditorTheme::U32(pal.accent2));
        ImGui::SetCursorScreenPos(ImVec2(dot.x + 14.f, dot.y));
        ImGui::TextColored(pal.text, "Kaydedilmemiş değişiklikler");
    } else if (!m_message.empty()) {
        ImGui::TextColored(m_messageError ? ImVec4(0.95f, 0.42f, 0.38f, 1.f) : pal.textDim, "%s",
                           m_message.c_str());
    } else {
        ImGui::TextColored(pal.textDim, "%s", projectPage ? "Değişiklikler Kaydet'e basınca project.json'a yazılır."
                                                          : "Editör ayarları hemen kaydedilir.");
    }

    const float bw = 120.f;
    const bool dirty = m_dirty && m_hasProject;
    float x = p.x + width - 24.f - bw;
    ImGui::SetCursorScreenPos(ImVec2(x, p.y + y));
    if (dirty) {
        if (accentButton("Kaydet", ImVec2(bw, buttonH))) saveProject();
        x -= bw + 8.f;
        ImGui::SetCursorScreenPos(ImVec2(x, p.y + y));
        if (ImGui::Button("Vazgeç", ImVec2(bw, buttonH))) {
            loadProject();
            m_message = "Değişiklikler geri alındı.";
            m_messageError = false;
        }
        x -= bw + 8.f;
        ImGui::SetCursorScreenPos(ImVec2(x, p.y + y));
        if (ImGui::Button("Kaydet ve kapat", ImVec2(bw, buttonH)) && saveProject()) m_open = false;
    } else {
        if (accentButton("Kapat", ImVec2(bw, buttonH))) m_open = false;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape) && m_captureAction < 0 && m_captureShortcut.empty() &&
            m_captureShortcutEnd != ImGui::GetFrameCount())
            m_open = false;
    }
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(width, kFooterHeight));
}

// ── Genel ───────────────────────────────────────────────────────────────────
void SettingsWindow::drawGeneral() {
    if (beginCard("##gen_identity", "Kimlik", "Dışa aktarılan oyunun adı ve sürümü.")) {
        if (EditorUI::BeginProperties("##gen_props")) {
            Property("Proje adı", "Proje Yöneticisi'nde ve editörün başlığında görünür.");
            m_dirty |= inputString("##name", m_info.name);
            Property("Oyun başlığı", "Oyun penceresinin başlığı. Boşsa proje adı kullanılır.");
            m_dirty |= inputString("##title", m_info.game.title, m_info.name.c_str());
            Property("Sürüm", "Oyununuzun sürümü (ör. 1.2.0).");
            m_dirty |= inputString("##version", m_info.game.version, "1.0.0");
            Property("Paket kimliği", "macOS'ta uygulamayı tanıtır (com.şirket.oyun). Boşsa proje adından türetilir.");
            const std::string fallback = "com.myengine." + ProjectSettings::slug(m_info.name);
            m_dirty |= inputString("##bundle", m_info.game.bundleId, fallback.c_str());
            Property("Simge", "Kare bir PNG (en az 256×256). Boşsa motorun simgesi kullanılır.");
            m_dirty |= EditorUI::AssetField("##icon", m_info.game.icon, EditorUI::AssetKind::Image,
                                            "Motorun simgesi");
            EditorUI::EndProperties();
        }
        endCard();
    }

    if (beginCard("##gen_start", "Başlangıç", "Oyun açıldığında ilk görünen sahne ve oyunun dili.")) {
        if (EditorUI::BeginProperties("##start_props")) {
            Property("Başlangıç sahnesi", "Dışa aktarılan oyun ve Oynat bu sahneyle başlar.");
            const std::vector<std::string> scenes = sceneList ? sceneList() : std::vector<std::string>{};
            if (EditorUI::BeginCombo("##start", m_info.startScene.empty() ? "İlk bulunan sahne"
                                                                           : m_info.startScene.c_str())) {
                if (ImGui::Selectable("İlk bulunan sahne", m_info.startScene.empty())) {
                    m_info.startScene.clear();
                    m_dirty = true;
                }
                for (const std::string& scene : scenes)
                    if (ImGui::Selectable(scene.c_str(), scene == m_info.startScene)) {
                        m_info.startScene = scene;
                        m_dirty = true;
                    }
                ImGui::EndCombo();
            }
            Property("Oyun dili", "translations.csv içindeki dillerden biri. Otomatik: oyuncunun sistem dili.");
            const std::string current = m_info.game.language.empty() ? "auto" : m_info.game.language;
            if (EditorUI::BeginCombo("##lang", languageName(current).c_str())) {
                std::vector<std::string> codes{ "auto" };
                for (const std::string& code : Localization::languages()) codes.push_back(code);
                for (const std::string& code : codes)
                    if (ImGui::Selectable(languageName(code).c_str(), code == current)) {
                        m_info.game.language = code;
                        m_dirty = true;
                    }
                ImGui::EndCombo();
            }
            EditorUI::EndProperties();
        }
        endCard();
    }
}

// ── Görüntü ─────────────────────────────────────────────────────────────────
void SettingsWindow::drawDisplay() {
    if (beginCard("##disp_window", "Oyun penceresi",
                  "Taban çözünürlük: arayüz (UI) bu boyuta göre tasarlanır, oyun penceresi bu boyutta açılır. "
                  "Pencere farklı boyuttayken ne olacağı aşağıdaki Ekran ölçekleme kartında.")) {
        if (EditorUI::BeginProperties("##disp_props")) {
            Property("Hazır boyutlar");
            static const char* const kLabels[] = { "640×360", "1280×720", "1920×1080", "800×600" };
            static const int kSizes[][2] = { { 640, 360 }, { 1280, 720 }, { 1920, 1080 }, { 800, 600 } };
            int selected = -1;
            for (int i = 0; i < 4; ++i)
                if (m_info.game.width == kSizes[i][0] && m_info.game.height == kSizes[i][1]) selected = i;
            if (const int picked = EditorUI::Segmented("##sizes", kLabels, 4, selected); picked >= 0) {
                m_info.game.width = kSizes[picked][0];
                m_info.game.height = kSizes[picked][1];
                m_dirty = true;
            }
            Property("Genişlik");
            ImGui::SetNextItemWidth(-FLT_MIN);
            m_dirty |= ImGui::DragInt("##w", &m_info.game.width, 4.f, kMinGameSize, 7680, "%d px");
            Property("Yükseklik");
            ImGui::SetNextItemWidth(-FLT_MIN);
            m_dirty |= ImGui::DragInt("##h", &m_info.game.height, 4.f, kMinGameSize, 4320, "%d px");
            Property("Tam ekran", "Oyun ekranın tamamını kaplayarak açılır (masaüstü çözünürlüğü).");
            m_dirty |= ImGui::Checkbox("##full", &m_info.game.fullscreen);
            EditorUI::EndProperties();
        }
        endCard();
    }
    drawScreenScaling();
    if (beginCard("##disp_renderer", "Oyunun çizim arka ucu",
                  "Dışa aktarılan oyun ve \"Ayrı pencerede oyna\" bunu kullanır. Oyuncunun bilgisayarında "
                  "açılamazsa oyun kendiliğinden diğerini dener.")) {
        m_dirty |= rendererCards("##game_renderer", m_info.game.renderer, /*editor=*/false);
        endCard();
    }
}

// Ekran ölçekleme (C1.6): taban çözünürlük pencereye nasıl oturur.
void SettingsWindow::drawScreenScaling() {
    const auto& pal = EditorTheme::pal();
    if (!beginCard("##disp_scaling", "Ekran ölçekleme",
                   "Pencere taban çözünürlükten (yukarıdaki genişlik × yükseklik) farklıyken oyun nasıl "
                   "görünsün. Kapalı: pencere büyüyünce dünyanın daha çoğu görünür. Tuval: her şey pencereye "
                   "ölçeklenir, keskin çizilir. Görüntü alanı: oyun taban çözünürlükte çizilip büyütülür "
                   "(pixel-art: pikseller kare kalır).")) {
        endCard();
        return;
    }
    GameSettings& g = m_info.game;
    static const char* const kModes[] = { "Kapalı", "Tuval", "Görüntü alanı" };
    const int mode = static_cast<int>(g.stretch);
    if (const int picked = EditorUI::Segmented("##stretch", kModes, 3, mode); picked >= 0 && picked != mode) {
        g.stretch = static_cast<StretchMode>(picked);
        m_dirty = true;
    }
    if (g.stretch != StretchMode::Disabled) {
        ImGui::Dummy(ImVec2(0.f, 6.f));
        if (EditorUI::BeginProperties("##scale_props")) {
            Property("En-boy oranı", "Koru: oran korunur, artan yer siyah bant olur.\n"
                                     "Genişlet: kısa kenar tabana oturur, uzun kenarda daha çok dünya görünür.\n"
                                     "Ger: pencereye gerilir (oran bozulabilir).");
            static const char* const kAspects[] = { "Koru", "Genişlet", "Ger" };
            const int aspect = static_cast<int>(g.aspect);
            if (const int picked = EditorUI::Segmented("##aspect", kAspects, 3, aspect); picked >= 0 && picked != aspect) {
                g.aspect = static_cast<StretchAspect>(picked);
                m_dirty = true;
            }
            Property("Tam sayı ölçek", "Yalnız 2×, 3×... büyütür: her oyun pikseli eşit boyda kalır\n"
                                       "(kenarda biraz daha geniş bant kalabilir).");
            m_dirty |= ImGui::Checkbox("##intscale", &g.integerScale);
            Property("Piksele oturt", "Kamera konumu ekran pikseline yuvarlanır: yavaş kayan pixel-art\n"
                                      "sahnede titreşme olmaz.");
            m_dirty |= ImGui::Checkbox("##pixsnap", &g.pixelSnap);
            Property("Açılış penceresi", "Oyun penceresinin açılış boyutu. 0 = taban çözünürlük.\n"
                                         "Küçük bir pixel-art tabanını (ör. 320×180) büyük pencerede açmak için.");
            int win[2] = { g.windowWidth, g.windowHeight };
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::DragInt2("##winsize", win, 4.f, 0, 7680, "%d px")) {
                g.windowWidth = win[0] > 0 ? std::max(win[0], kMinGameSize) : 0;
                g.windowHeight = win[1] > 0 ? std::max(win[1], kMinGameSize) : 0;
                m_dirty = true;
            }
            EditorUI::EndProperties();
        }
    }

    // Önizleme: 16:10 bir pencerede oyunun kapladığı alan ve görünen dünya.
    ImGui::Dummy(ImVec2(0.f, 8.f));
    const float boxW = 220.f, boxH = 137.5f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ScreenLayout L = ScreenFit::fit(g.screenScaling(), 1440.f, 900.f, 1.f);
    const float k = boxW / 1440.f;
    dl->AddRectFilled(p, ImVec2(p.x + boxW, p.y + boxH), IM_COL32(0, 0, 0, 255), 6.f);
    const ImVec2 a(p.x + L.x * k, p.y + L.y * k), b(p.x + (L.x + L.w) * k, p.y + (L.y + L.h) * k);
    dl->AddRectFilled(a, b, EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.35f)), 3.f);
    dl->AddRect(a, b, EditorTheme::U32(pal.accent), 3.f, 0, 1.5f);
    ImGui::Dummy(ImVec2(boxW, boxH));
    ImGui::SameLine(0.f, 14.f);
    ImGui::BeginGroup();
    ImGui::TextColored(pal.textDim, "1440 × 900 pencerede:");
    ImGui::Text("Görünen dünya: %.0f × %.0f", L.viewW, L.viewH);
    if (g.stretch == StretchMode::Viewport)
        ImGui::Text("Çizim: %d × %d, %.2f× büyütülür", L.targetW, L.targetH, L.w / std::max(1.f, L.viewW));
    else if (g.stretch == StretchMode::Canvas)
        ImGui::Text("Ölçek: %.2f×", L.w / std::max(1.f, L.viewW));
    else
        ImGui::TextUnformatted("Ölçek yok (1 dünya birimi = 1 nokta)");
    ImGui::EndGroup();
    endCard();
}

bool SettingsWindow::rendererCards(const char* id, std::string& value, bool editor) {
    const auto& pal = EditorTheme::pal();
    struct Option { std::string key; std::string title; std::string desc; bool available; };
    std::vector<Option> options;
    const RenderBackend best = RHI::defaultBackend();
    options.push_back({ "auto", "Otomatik",
                        std::string("Bu bilgisayarda en uygunu seçilir (şu an ") + RHI::backendName(best) + ").",
                        true });
    for (RenderBackend b : { RenderBackend::Metal, RenderBackend::OpenGL, RenderBackend::Vulkan }) {
        const bool available = RHI::isBackendAvailable(b);
        if (editor && !available) continue;
        options.push_back({ RHI::backendKey(b), RHI::backendName(b), RHI::backendDescription(b), available });
    }
    if (value.empty()) value = "auto";

    bool changed = false;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float width = ImGui::GetContentRegionAvail().x;
    ImGui::PushID(id);
    for (const Option& o : options) {
        const bool selected = value == o.key;
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const float wrap = width - 44.f - 16.f;
        const float descH = ImGui::CalcTextSize(o.desc.c_str(), nullptr, false, wrap).y;
        const ImVec2 size(width, 34.f + descH + 10.f);
        ImGui::PushID(o.key.c_str());
        if (!o.available) ImGui::BeginDisabled();
        const bool clicked = ImGui::InvisibleButton("##opt", size);
        const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
        if (!o.available) ImGui::EndDisabled();
        ImGui::PopID();
        if (clicked && o.available && !selected) {
            value = o.key;
            changed = true;
        }
        const ImVec2 max(pos.x + size.x, pos.y + size.y);
        // Seçenek kutusu kartın içinde bir kat aşağıda (bg1): seçilince aksanla dolar.
        const ImVec4 fill = selected ? EditorTheme::alpha(pal.accent, 0.13f)
                                     : (hovered && o.available ? pal.bg3 : pal.bg1);
        dl->AddRectFilled(pos, max, EditorTheme::U32(fill), 9.f);
        dl->AddRect(pos, max, EditorTheme::U32(selected ? pal.accent : EditorTheme::alpha(pal.border, 1.f)),
                    9.f, 0, selected ? 1.6f : 1.f);
        const float alpha = o.available ? 1.f : 0.45f;
        // Radyo düğmesi
        const ImVec2 rc(pos.x + 22.f, pos.y + 18.f);
        dl->AddCircle(rc, 7.5f, EditorTheme::U32(EditorTheme::alpha(selected ? pal.accent : pal.textDim, alpha)), 0, 1.6f);
        if (selected) dl->AddCircleFilled(rc, 4.f, EditorTheme::U32(pal.accent));
        dl->AddText(ImVec2(pos.x + 44.f, pos.y + 9.f), EditorTheme::U32(EditorTheme::alpha(pal.text, alpha)),
                    o.title.c_str());
        float bx = pos.x + 44.f + ImGui::CalcTextSize(o.title.c_str()).x + 10.f;
        const float by = pos.y + 8.f;
        if (o.key == RHI::backendKey(best))
            bx += drawPill(dl, ImVec2(bx, by), "Önerilen", EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.2f)),
                           EditorTheme::U32(pal.accentHi)) + 6.f;
        if (editor && !runningRenderer.empty() && o.key == runningRenderer)
            bx += drawPill(dl, ImVec2(bx, by), "Şu an çalışıyor",
                           EditorTheme::U32(EditorTheme::alpha(pal.accent2, 0.2f)),
                           EditorTheme::U32(pal.accent2)) + 6.f;
        if (!o.available)
            drawPill(dl, ImVec2(bx, by), "Bu sürümde yok", EditorTheme::U32(pal.bg3), EditorTheme::U32(pal.textDim));
        dl->AddText(nullptr, 0.f, ImVec2(pos.x + 44.f, pos.y + 31.f),
                    EditorTheme::U32(EditorTheme::alpha(pal.textDim, alpha)), o.desc.c_str(), nullptr, wrap);
        ImGui::Dummy(ImVec2(0.f, 4.f));
    }
    ImGui::PopID();
    return changed;
}

// ── Girdi ───────────────────────────────────────────────────────────────────
void SettingsWindow::captureBinding() {
    if (m_captureAction < 0 || m_captureAction >= static_cast<int>(m_actions.size())) {
        m_captureAction = -1;
        return;
    }
    // Düğmeye basan tıklama/tuş bu karede sayılmasın.
    if (m_captureFrames++ < 2) return;
    InputMap::Binding b;
    if (m_captureKind == 1) {
        const SDL_Keycode key = Input::anyKeyPressed();
        if (key == SDLK_UNKNOWN) return;
        b.kind = InputMap::Binding::Kind::Key;
        b.code = static_cast<int>(key);
    } else {
        const int button = Input::anyPadButtonPressed();
        if (button < 0) return;
        b.kind = InputMap::Binding::Kind::PadButton;
        b.code = button;
    }
    auto& list = m_actions[static_cast<std::size_t>(m_captureAction)].second;
    const bool exists = std::any_of(list.begin(), list.end(), [&](const InputMap::Binding& x) {
        return x.kind == b.kind && x.code == b.code;
    });
    if (!exists) {
        list.push_back(b);
        m_dirty = true;
    }
    m_captureAction = -1;
}

void SettingsWindow::drawInput() {
    const auto& pal = EditorTheme::pal();
    captureBinding();

    if (beginCard("##input_help", nullptr)) {
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextColored(pal.textDim, "Script'te kullanım:");
        ImGui::SameLine();
        ImGui::TextColored(pal.accent, "if (action(\"jump\").pressed()) ...");
        ImGui::TextColored(pal.textDim, "Yön için:");
        ImGui::SameLine();
        ImGui::TextColored(pal.accent, "axis(\"move_left\", \"move_right\")");
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0.f, 6.f));
        ImGui::SetNextItemWidth(260.f);
        const bool enter = ImGui::InputTextWithHint("##new_action", "yeni eylem adı (ör. ates_et)", m_newAction,
                                                    sizeof(m_newAction), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if (ImGui::Button("+ Eylem ekle") || enter) {
            const std::string name = m_newAction;
            const bool taken = std::any_of(m_actions.begin(), m_actions.end(),
                                           [&](const auto& a) { return a.first == name; });
            if (!validActionName(name)) {
                m_message = "Eylem adı harf, rakam ve _ - . içerebilir (boşluksuz).";
                m_messageError = true;
            } else if (taken) {
                m_message = "Bu adda bir eylem zaten var.";
                m_messageError = true;
            } else {
                m_actions.emplace_back(name, std::vector<InputMap::Binding>{});
                m_newAction[0] = '\0';
                m_dirty = true;
                m_message = "\"" + name + "\" eklendi; şimdi ona bir tuş atayın.";
                m_messageError = false;
            }
        }
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, ImGui::GetContentRegionAvail().x - 170.f));
        if (ImGui::Button("Varsayılanlara dön", ImVec2(170.f, 0.f))) {
            InputMap::clearAll();
            InputMap::setupDefaults();
            m_actions = currentActions();
            m_dirty = true;
        }
        endCard();
    }

    if (m_captureAction >= 0) {
        // Atama bandı: hangi eylem için ne beklendiği açıkça yazılır.
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        dl->AddRectFilled(p, ImVec2(p.x + w, p.y + 46.f), EditorTheme::U32(EditorTheme::alpha(pal.accent2, 0.16f)), 10.f);
        dl->AddRect(p, ImVec2(p.x + w, p.y + 46.f), EditorTheme::U32(pal.accent2), 10.f);
        const std::string text = std::string(m_captureKind == 1 ? "Bir tuşa basın" : "Oyun kolunda bir düğmeye basın") +
                                 " — \"" + m_actions[static_cast<std::size_t>(m_captureAction)].first + "\"";
        dl->AddText(ImVec2(p.x + 16.f, p.y + 14.f), EditorTheme::U32(pal.text), text.c_str());
        ImGui::SetCursorScreenPos(ImVec2(p.x + w - 110.f, p.y + 8.f));
        if (ImGui::Button("Vazgeç", ImVec2(96.f, 30.f))) m_captureAction = -1;
        ImGui::SetCursorScreenPos(p);
        ImGui::Dummy(ImVec2(w, 56.f));
    }

    if (!beginCard("##input_actions", "Eylemler")) { endCard(); return; }
    int removeAction = -1;
    if (ImGui::BeginTable("##actions", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                              ImGuiTableFlags_PadOuterX)) {
        ImGui::TableSetupColumn("Eylem", ImGuiTableColumnFlags_WidthFixed, 150.f);
        ImGui::TableSetupColumn("Bağlantılar", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("##ops", ImGuiTableColumnFlags_WidthFixed, 74.f);
        ImGui::TableHeadersRow();
        for (int i = 0; i < static_cast<int>(m_actions.size()); ++i) {
            auto& entry = m_actions[static_cast<std::size_t>(i)];
            const std::string& name = entry.first;
            std::vector<InputMap::Binding>& bindings = entry.second;
            ImGui::PushID(i);
            ImGui::TableNextRow(ImGuiTableRowFlags_None, 40.f);
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 5.f);
            ImGui::TextUnformatted(name.c_str());

            ImGui::TableSetColumnIndex(1);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 5.f);
            int removeBinding = -1;
            if (bindings.empty()) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(EditorTheme::mix(pal.textDim, pal.accent2, 0.5f), "bağlı değil");
            }
            for (int b = 0; b < static_cast<int>(bindings.size()); ++b) {
                const InputMap::Binding& binding = bindings[static_cast<std::size_t>(b)];
                const std::string label = InputMap::describe(binding) + "  ×";
                const ImVec4 col = bindingColor(binding.kind);
                ImGui::PushID(b);
                ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::alpha(col, 0.16f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::alpha(col, 0.30f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorTheme::alpha(col, 0.42f));
                ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 12.f);
                const float chipW = ImGui::CalcTextSize(label.c_str()).x + 18.f;
                if (ImGui::GetContentRegionAvail().x < chipW && b > 0) ImGui::NewLine();
                if (ImGui::Button(label.c_str())) removeBinding = b;
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s — tıklayınca kaldırılır", bindingKindLabel(binding.kind));
                ImGui::PopStyleVar();
                ImGui::PopStyleColor(3);
                ImGui::PopID();
                ImGui::SameLine(0.f, 6.f);
            }
            if (removeBinding >= 0) {
                bindings.erase(bindings.begin() + removeBinding);
                m_dirty = true;
            }
            ImGui::NewLine();

            ImGui::TableSetColumnIndex(2);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 5.f);
            const float h = ImGui::GetFrameHeight();
            if (EditorUI::ToolButton("##add", Icon::Plus, false, true, "Bağlantı ekle", ImVec2(h, h)))
                ImGui::OpenPopup("##bind_menu");
            ImGui::SameLine(0.f, 6.f);
            if (EditorUI::ToolButton("##del", Icon::Trash, false, true, "Eylemi sil", ImVec2(h, h)))
                removeAction = i;
            if (ImGui::BeginPopup("##bind_menu")) {
                ImGui::TextDisabled("\"%s\" için", name.c_str());
                ImGui::Separator();
                if (ImGui::MenuItem("Tuşa basarak ata...")) { m_captureAction = i; m_captureKind = 1; m_captureFrames = 0; }
                if (ImGui::MenuItem("Oyun kolu düğmesine basarak ata...")) {
                    m_captureAction = i; m_captureKind = 2; m_captureFrames = 0;
                }
                auto add = [&](InputMap::Binding::Kind kind, int code, float dir = 1.f) {
                    InputMap::Binding nb;
                    nb.kind = kind; nb.code = code; nb.axisDirection = dir;
                    bindings.push_back(nb);
                    m_dirty = true;
                };
                if (ImGui::BeginMenu("Fare")) {
                    if (ImGui::MenuItem("Sol düğme"))  add(InputMap::Binding::Kind::MouseButton, SDL_BUTTON_LEFT);
                    if (ImGui::MenuItem("Sağ düğme"))  add(InputMap::Binding::Kind::MouseButton, SDL_BUTTON_RIGHT);
                    if (ImGui::MenuItem("Orta düğme")) add(InputMap::Binding::Kind::MouseButton, SDL_BUTTON_MIDDLE);
                    ImGui::EndMenu();
                }
                if (ImGui::BeginMenu("Oyun kolu çubuğu / tetik")) {
                    using K = InputMap::Binding::Kind;
                    if (ImGui::MenuItem("Sol çubuk sola"))  add(K::PadAxis, SDL_CONTROLLER_AXIS_LEFTX, -1.f);
                    if (ImGui::MenuItem("Sol çubuk sağa"))  add(K::PadAxis, SDL_CONTROLLER_AXIS_LEFTX, 1.f);
                    if (ImGui::MenuItem("Sol çubuk yukarı")) add(K::PadAxis, SDL_CONTROLLER_AXIS_LEFTY, -1.f);
                    if (ImGui::MenuItem("Sol çubuk aşağı")) add(K::PadAxis, SDL_CONTROLLER_AXIS_LEFTY, 1.f);
                    if (ImGui::MenuItem("Sağ çubuk sola"))  add(K::PadAxis, SDL_CONTROLLER_AXIS_RIGHTX, -1.f);
                    if (ImGui::MenuItem("Sağ çubuk sağa"))  add(K::PadAxis, SDL_CONTROLLER_AXIS_RIGHTX, 1.f);
                    if (ImGui::MenuItem("Sağ çubuk yukarı")) add(K::PadAxis, SDL_CONTROLLER_AXIS_RIGHTY, -1.f);
                    if (ImGui::MenuItem("Sağ çubuk aşağı")) add(K::PadAxis, SDL_CONTROLLER_AXIS_RIGHTY, 1.f);
                    if (ImGui::MenuItem("Sol tetik"))       add(K::PadAxis, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 1.f);
                    if (ImGui::MenuItem("Sağ tetik"))       add(K::PadAxis, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 1.f);
                    ImGui::EndMenu();
                }
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (removeAction >= 0) {
        m_actions.erase(m_actions.begin() + removeAction);
        if (m_captureAction == removeAction) m_captureAction = -1;
        m_dirty = true;
    }
    endCard();
}

// ── Fizik katmanları ────────────────────────────────────────────────────────
void SettingsWindow::drawPhysics() {
    const auto& pal = EditorTheme::pal();
    if (beginCard("##units", "Script hız birimi",
                  "setVelocity, velocity() ve applyImpulse'un birimi. Piksel, editördeki bütün alanlarla "
                  "(yerçekimi, hızlar) aynıdır. Metre, bu ayardan önce oluşturulmuş projelerin davranışını "
                  "korur (1 metre = 32 piksel); Karakter Gövdesi her zaman pikseldir.")) {
        static const char* const kUnits[] = { "Piksel / sn (önerilen)", "Metre / sn (eski projeler)" };
        const int current = m_info.layers.scriptUnits == "meters" ? 1 : 0;
        if (const int picked = EditorUI::Segmented("##units_seg", kUnits, 2, current); picked >= 0 && picked != current) {
            m_info.layers.scriptUnits = picked == 1 ? "meters" : "pixels";
            m_dirty = true;
        }
        if (current == 1) {
            ImGui::Dummy(ImVec2(0.f, 4.f));
            ImGui::PushTextWrapPos(0.f);
            ImGui::TextColored(pal.accent2, "Piksele geçerken script'lerdeki hız ve itme sayılarını 32 ile çarpın "
                                            "(ör. setVelocityX(6) → setVelocityX(192)).");
            ImGui::PopTextWrapPos();
        }
        endCard();
    }
    if (beginCard("##interp", "Fizik interpolasyonu",
                  "Fizik saniyede 60 sabit adım atar. Açıkken dinamik gövdeler çizimde son iki adımın "
                  "arasında gösterilir: 120/144 Hz ekranda hareket akıcı olur, takılma görünmez. "
                  "Oyun kodu her zaman gerçek fizik konumunu görür.")) {
        if (ImGui::Checkbox("Dinamik gövdeleri aradeğerle (önerilen)", &m_info.layers.interpolation)) m_dirty = true;
        endCard();
    }
    if (!beginCard("##layers", "Katman adları",
                   "Her çarpıştırıcı bir katmandadır ve hangi katmanlarla çarpışacağını seçer "
                   "(Inspector > çarpıştırıcı > Çarpışma katmanları). Script'te bit olarak: 1 << (no - 1).")) {
        endCard();
        return;
    }
    if (ImGui::BeginTable("##layer_table", 4, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("##n1", ImGuiTableColumnFlags_WidthFixed, 34.f);
        ImGui::TableSetupColumn("##v1", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("##n2", ImGuiTableColumnFlags_WidthFixed, 44.f);
        ImGui::TableSetupColumn("##v2", ImGuiTableColumnFlags_WidthStretch);
        const int half = kCollisionLayerCount / 2;
        for (int row = 0; row < half; ++row) {
            ImGui::TableNextRow(ImGuiTableRowFlags_None, 34.f);
            for (int col = 0; col < 2; ++col) {
                const int index = row + col * half;
                ImGui::TableSetColumnIndex(col * 2);
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const float h = ImGui::GetFrameHeight();
                char num[8];
                std::snprintf(num, sizeof(num), "%d", index + 1);
                const ImVec2 ts = ImGui::CalcTextSize(num);
                const float x = col == 0 ? p.x : p.x + 10.f;
                dl->AddRectFilled(ImVec2(x, p.y), ImVec2(x + 28.f, p.y + h),
                                  EditorTheme::U32(EditorTheme::alpha(pal.accent, index < 7 ? 0.20f : 0.10f)), 7.f);
                dl->AddText(ImVec2(x + (28.f - ts.x) * 0.5f, p.y + (h - ts.y) * 0.5f), EditorTheme::U32(pal.text), num);
                ImGui::Dummy(ImVec2(28.f, h));
                ImGui::TableSetColumnIndex(col * 2 + 1);
                ImGui::PushID(index);
                std::string& name = m_info.layers.names[static_cast<std::size_t>(index)];
                const std::string hint = "Katman " + std::to_string(index + 1);
                m_dirty |= inputString("##layer", name, hint.c_str());
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }
    endCard();
}

// ── Ses ─────────────────────────────────────────────────────────────────────
void SettingsWindow::drawAudio() {
    const auto& pal = EditorTheme::pal();
    // Küçük aç/kapa düğmesi (M sessiz, S solo): açıkken renkli.
    auto toggle = [&](const char* id, const char* text, bool& value, const ImVec4& color, const char* tip) {
        const float h = ImGui::GetFrameHeight();
        if (value) {
            ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::alpha(color, 0.85f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, color);
            ImGui::PushStyleColor(ImGuiCol_Text, pal.bg0);
        }
        ImGui::PushID(id);
        const bool clicked = ImGui::Button(text, ImVec2(h * 1.2f, h));
        ImGui::PopID();
        if (value) ImGui::PopStyleColor(3);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
        if (clicked) {
            value = !value;
            m_dirty = true;
        }
    };

    if (beginCard("##mixer", "Karıştırıcı",
                  "Her ses bir yoldan geçer: müzik Müzik yolundan, playSound Efekt'ten, düğme tıklamaları "
                  "Arayüz'den; ses kaynağı Inspector'da seçilen yoldan. Bütün yollar Ana yola akar. "
                  "Solo (S) açık bir yol varken solo olmayan yollar susar.")) {
        if (ImGui::BeginTable("##mix_table", 4, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("##name", ImGuiTableColumnFlags_WidthFixed, 86.f);
            ImGui::TableSetupColumn("##vol", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("##mute", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight() * 1.2f);
            ImGui::TableSetupColumn("##solo", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight() * 1.2f);
            for (int i = 0; i < kAudioBusCount; ++i) {
                const AudioBus bus = static_cast<AudioBus>(i);
                AudioBusSettings& s = m_info.audio[static_cast<std::size_t>(i)];
                const bool audible = AudioBuses::effectiveVolume(m_info.audio, bus) > 0.f;
                ImGui::PushID(i);
                ImGui::TableNextRow(ImGuiTableRowFlags_None, 34.f);
                ImGui::TableSetColumnIndex(0);
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(audible ? pal.text : pal.textDim, "%s", AudioBuses::label(bus));
                if (s.lowPassHz > 0.f || s.echoAmount > 0.f || s.reverbAmount > 0.f) {
                    ImGui::SameLine(0.f, 4.f);
                    ImGui::TextColored(pal.accent, "%s", "fx");
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Bu yolda efekt açık (aşağıdaki Efektler kartı).");
                }
                ImGui::TableSetColumnIndex(1);
                float percent = s.volume * 100.f;
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (EditorUI::SliderFloat("##v", &percent, 0.f, 200.f, "%.0f %%")) {
                    s.volume = percent / 100.f;
                    m_dirty = true;
                }
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    s.volume = 1.f;   // çift tık: %100
                    m_dirty = true;
                }
                ImGui::TableSetColumnIndex(2);
                toggle("m", "M", s.muted, pal.accent2, "Sessiz");
                ImGui::TableSetColumnIndex(3);
                if (bus != AudioBus::Master) toggle("s", "S", s.solo, pal.accent, "Solo: yalnız solo yollar duyulur");
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        endCard();
    }

    if (beginCard("##bus_fx", "Efektler",
                  "Seçilen yoldan geçen bütün seslere uygulanır. Alçak geçiren süzgeç tizleri keser "
                  "(su altı, duvar arkası); yankı sesi gecikmeyle tekrarlar (mağara, koridor); "
                  "oda yankısı duvarlardan yansıyan sönümlü bir kuyruk ekler (salon, kilise). "
                  "Oyun içinde: AudioEngine::setBusLowPass / setBusEcho / setBusReverb.")) {
        const char* labels[kAudioBusCount];
        for (int i = 0; i < kAudioBusCount; ++i) labels[i] = AudioBuses::label(static_cast<AudioBus>(i));
        if (const int picked = EditorUI::Segmented("##fx_bus", labels, kAudioBusCount, m_audioBus); picked >= 0)
            m_audioBus = picked;
        m_audioBus = std::clamp(m_audioBus, 0, kAudioBusCount - 1);
        AudioBusSettings& s = m_info.audio[static_cast<std::size_t>(m_audioBus)];
        ImGui::Dummy(ImVec2(0.f, 6.f));
        if (EditorUI::BeginProperties("##fx_props")) {
            bool lowPass = s.lowPassHz > 0.f;
            Property("Alçak geçiren süzgeç");
            if (ImGui::Checkbox("##lp_on", &lowPass)) {
                s.lowPassHz = lowPass ? 1000.f : 0.f;
                m_dirty = true;
            }
            if (lowPass) {
                Property("Kesim frekansı", "Bunun üstündeki frekanslar kısılır. 500–1000 Hz belirgin boğukluk verir.");
                m_dirty |= EditorUI::SliderFloat("##lp_hz", &s.lowPassHz, 100.f, 20000.f, "%.0f Hz",
                                                 ImGuiSliderFlags_Logarithmic);
            }
            bool echo = s.echoAmount > 0.f;
            Property("Yankı");
            if (ImGui::Checkbox("##echo_on", &echo)) {
                s.echoAmount = echo ? 0.35f : 0.f;
                m_dirty = true;
            }
            if (echo) {
                Property("Gecikme", "Tekrarlar arasındaki süre.");
                m_dirty |= EditorUI::SliderFloat("##echo_delay", &s.echoDelay, 0.02f, 2.f, "%.2f sn");
                Property("Geri besleme", "Her tekrarın bir öncekine göre gücü (büyüdükçe yankı uzar).");
                m_dirty |= EditorUI::SliderFloat("##echo_amount", &s.echoAmount, 0.05f, 0.9f, "%.2f");
            }
            bool reverb = s.reverbAmount > 0.f;
            Property("Oda yankısı (reverb)");
            if (ImGui::Checkbox("##reverb_on", &reverb)) {
                s.reverbAmount = reverb ? 0.3f : 0.f;
                m_dirty = true;
            }
            if (reverb) {
                Property("Oda boyu", "Küçük oda kısa, salon/kilise/mağara uzun bir kuyruk bırakır.");
                m_dirty |= EditorUI::SliderFloat("##reverb_room", &s.reverbRoom, 0.f, 1.f, "%.2f");
                Property("Miktar", "Yankının kuru sese göre düzeyi.");
                m_dirty |= EditorUI::SliderFloat("##reverb_amount", &s.reverbAmount, 0.02f, 1.f, "%.2f");
            }
            EditorUI::EndProperties();
        }
        s = AudioBuses::sanitized(s);
        endCard();
    }
}

// ── Editör: çizim ───────────────────────────────────────────────────────────
void SettingsWindow::drawEditorRendering() {
    const auto& pal = EditorTheme::pal();
    if (beginCard("##editor_gpu", "Bu bilgisayar")) {
        if (GraphicsDevice* dev = RHI::device()) {
            ImGui::TextColored(pal.textDim, "Çalışan arka uç:");
            ImGui::SameLine();
            ImGui::TextUnformatted(RHI::backendName(dev->backend()));
            ImGui::TextColored(pal.textDim, "Ekran kartı:");
            ImGui::SameLine();
            ImGui::TextUnformatted(dev->deviceName());
        }
        if (const char* forced = std::getenv("MYENGINE_RHI"); forced && *forced) {
            ImGui::Dummy(ImVec2(0.f, 4.f));
            ImGui::PushTextWrapPos(0.f);
            ImGui::TextColored(pal.accent2, "MYENGINE_RHI=%s ortam değişkeni tanımlı: aşağıdaki seçim "
                                            "değişken kaldırılana dek yok sayılır.", forced);
            ImGui::PopTextWrapPos();
        }
        endCard();
    }
    if (beginCard("##editor_renderer", "Editörün çizim arka ucu",
                  "Seçim editör yeniden başlatılınca geçerli olur. Seçilen açılamazsa editör diğerini dener.")) {
        std::string value = editorRenderer;
        if (rendererCards("##editor_renderer_cards", value, /*editor=*/true)) {
            editorRenderer = value;
            if (onEditorRendererChanged) onEditorRendererChanged(value);
            const std::string target = value == "auto" ? RHI::backendKey(RHI::defaultBackend()) : value;
            m_restartPending = target != runningRenderer;
        }
        if (m_restartPending) {
            ImGui::Dummy(ImVec2(0.f, 4.f));
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float w = ImGui::GetContentRegionAvail().x;
            dl->AddRectFilled(p, ImVec2(p.x + w, p.y + 48.f), EditorTheme::U32(EditorTheme::alpha(pal.accent2, 0.14f)), 9.f);
            EditorUI::DrawIcon(dl, Icon::Info, ImVec2(p.x + 22.f, p.y + 24.f), 8.f, EditorTheme::U32(pal.accent2), 1.6f);
            dl->AddText(ImVec2(p.x + 42.f, p.y + 15.f), EditorTheme::U32(pal.text),
                        "Yeni arka uç editör yeniden açılınca kullanılacak.");
            ImGui::SetCursorScreenPos(ImVec2(p.x + w - 196.f, p.y + 8.f));
            if (accentButton("Şimdi yeniden başlat", ImVec2(184.f, 32.f)) && onRestart) onRestart();
            ImGui::SetCursorScreenPos(p);
            ImGui::Dummy(ImVec2(w, 52.f));
        }
        endCard();
    }
}

// ── Editör: kısayollar (C2.10) ──────────────────────────────────────────────
namespace {

const char* shortcutGroup(const std::string& id) {
    const std::string prefix = id.substr(0, id.find('.'));
    static const std::pair<const char*, const char*> kGroups[] = {
        { "play", "Oynatma" }, { "scene", "Sahne" }, { "edit", "Düzenleme" }, { "asset", "Dosyalar" },
        { "view", "Görünüm" }, { "project", "Proje" }, { "file", "Dosya" }, { "scripts", "Script'ler" },
        { "help", "Yardım" }, { "palette", "Yardım" }, { "gizmo", "Sahne araçları" }, { "game", "Proje" },
        { "app", "Uygulama" },
    };
    for (const auto& [key, title] : kGroups)
        if (prefix == key) return title;
    return "Diğer";
}

std::string lowerText(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool ignoredCaptureKey(ImGuiKey key) {
    switch (key) {
    case ImGuiKey_LeftCtrl: case ImGuiKey_RightCtrl: case ImGuiKey_LeftShift: case ImGuiKey_RightShift:
    case ImGuiKey_LeftAlt: case ImGuiKey_RightAlt: case ImGuiKey_LeftSuper: case ImGuiKey_RightSuper:
    case ImGuiKey_ReservedForModCtrl: case ImGuiKey_ReservedForModShift: case ImGuiKey_ReservedForModAlt:
    case ImGuiKey_ReservedForModSuper:
        return true;
    default:
        return (key >= ImGuiKey_GamepadStart && key <= ImGuiKey_GamepadRStickDown) ||
               (key >= ImGuiKey_MouseLeft && key <= ImGuiKey_MouseWheelY);
    }
}

} // namespace

void SettingsWindow::stopShortcutCapture() {
    m_captureShortcut.clear();
    m_captureShortcutEnd = ImGui::GetFrameCount();
    if (actions) actions->setCapturing(false);
}

void SettingsWindow::captureShortcut() {
    const ImGuiIO& io = ImGui::GetIO();
    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k) {
        const ImGuiKey key = static_cast<ImGuiKey>(k);
        if (ignoredCaptureKey(key) || !ImGui::IsKeyPressed(key, false)) continue;
        const bool primary = io.KeyCtrl || io.KeySuper;
        if (key == ImGuiKey_Escape && !primary && !io.KeyShift) {   // vazgeç
            stopShortcutCapture();
            return;
        }
        const std::string taken = actions->setShortcut(m_captureShortcut, Shortcut(key, primary, io.KeyShift));
        m_shortcutNote.clear();
        if (!taken.empty())
            if (const EditorAction* other = actions->find(taken))
                m_shortcutNote = "Bu kısayol \"" + other->title + "\" eyleminden alındı (o artık kısayolsuz).";
        stopShortcutCapture();
        if (onShortcutsChanged) onShortcutsChanged();
        return;
    }
}

void SettingsWindow::drawShortcuts() {
    const auto& pal = EditorTheme::pal();
    if (!actions) return;
    if (!m_captureShortcut.empty()) captureShortcut();

    ImGui::SetNextItemWidth(260.f);
    ImGui::InputTextWithHint("##shortcut_filter", "Eylem ya da tuş ara...", m_shortcutFilter, sizeof(m_shortcutFilter));
    ImGui::SameLine();
    if (ImGui::Button("Hepsini varsayılana döndür")) {
        for (const EditorAction& action : actions->all()) actions->resetShortcuts(action.id);
        m_shortcutNote.clear();
        if (onShortcutsChanged) onShortcutsChanged();
    }
    if (!m_shortcutNote.empty()) ImGui::TextColored(pal.accent2, "%s", m_shortcutNote.c_str());
    ImGui::Dummy(ImVec2(0.f, 4.f));

    // Gruplara göre (önekten), grup içinde kayıt sırasıyla.
    const std::string needle = lowerText(m_shortcutFilter);
    std::vector<const EditorAction*> rows;
    for (const EditorAction& action : actions->all()) {
        const std::string keys = lowerText(EditorActions::formatShortcut(action.shortcuts.empty() ? Shortcut{} : action.shortcuts.front()));
        if (!needle.empty() && lowerText(action.title).find(needle) == std::string::npos &&
            lowerText(action.keywords).find(needle) == std::string::npos && keys.find(needle) == std::string::npos)
            continue;
        rows.push_back(&action);
    }
    std::stable_sort(rows.begin(), rows.end(), [](const EditorAction* a, const EditorAction* b) {
        return std::string(shortcutGroup(a->id)) < std::string(shortcutGroup(b->id));
    });

    if (!ImGui::BeginTable("##shortcuts", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) return;
    ImGui::TableSetupColumn("Eylem", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Kısayol", ImGuiTableColumnFlags_WidthFixed, 190.f);
    ImGui::TableSetupColumn("##actions", ImGuiTableColumnFlags_WidthFixed, 190.f);
    const char* lastGroup = nullptr;
    for (const EditorAction* action : rows) {
        const char* group = shortcutGroup(action->id);
        if (!lastGroup || std::string(group) != lastGroup) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextColored(pal.textDim, "%s", group);
            lastGroup = group;
        }
        ImGui::PushID(action->id.c_str());
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(action->title.c_str());
        const bool changed = !actions->isDefault(*action);
        if (changed) {
            ImGui::SameLine();
            ImGui::TextColored(pal.accent2, "•");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Varsayılandan farklı");
        }
        ImGui::TableNextColumn();
        if (m_captureShortcut == action->id) {
            ImGui::TextColored(pal.accent, "Tuşlara bas... (Esc: vazgeç)");
        } else {
            std::string keys;
            for (const Shortcut& s : action->shortcuts) {
                if (!keys.empty()) keys += "  /  ";
                keys += EditorActions::formatShortcut(s);
            }
            if (keys.empty()) ImGui::TextDisabled("—");
            else ImGui::TextUnformatted(keys.c_str());
        }
        ImGui::TableNextColumn();
        if (!EditorActions::editable(*action)) {
            ImGui::TextDisabled("oyun tuşu (sabit)");
        } else {
            if (ImGui::SmallButton("Değiştir")) {
                m_captureShortcut = action->id;
                m_shortcutNote.clear();
                actions->setCapturing(true);
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(action->shortcuts.empty());
            if (ImGui::SmallButton("Kaldır")) {
                actions->clearShortcuts(action->id);
                if (onShortcutsChanged) onShortcutsChanged();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(!changed);
            if (ImGui::SmallButton("Sıfırla")) {
                actions->resetShortcuts(action->id);
                if (onShortcutsChanged) onShortcutsChanged();
            }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("Varsayılan kısayola döndür");
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
}
