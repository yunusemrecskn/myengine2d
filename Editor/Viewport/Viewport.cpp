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
#include "Scene/PathMath.h"
#include "Systems/PathFollow.h"
#include "SceneRender/SubViewports.h"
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
//  EditorApp — Sahne görünümü: çizim alanı ve etkileşim, seçim, araç kutusu, görünüm
//  katmanı, sağ tık menüsü, boş sahne kartı, kamera dönüşümleri, sürükle-bırak
//  ve karo boyama.
//  (Faz B10c: EditorApp.cpp alanlarına bölündü; sınıf Editor/App/EditorApp.h.)
// ════════════════════════════════════════════════════════════════════════════
using namespace EditorAppInternal;
using namespace Picking;

// ════════════════════════════════════════════════════════════════════════════
//  Viewport — FBO dokusunu göster + etkileşim
//
//  Sahne görünümü doğrudan düzenlenir: nesnenin üstüne gelince çerçevesi
//  belirir, tıklayınca seçilir, sürükleyince taşınır. Sağ tık (sürüklemeden)
//  o noktaya nesne ekleme menüsünü açar; sağ/orta tuşla sürüklemek kaydırır.
//  Görünmeyen nesneler (kamera, boş nesne, ses, parçacık yayıcı) küçük bir
//  ikonla gösterilir ve ikonundan seçilir.
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawViewport() {
    // Bu karenin tıklama kontrolü, bir önceki karede çizilen katmanlara göre
    // yapılır (katmanlar görüntünün ÜSTÜNDE ve görüntüden SONRA çizilir).
    m_viewOverlayRects.swap(m_viewOverlayRectsNext);
    m_viewOverlayRectsNext.clear();

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    // Başlık sabittir; EDIT/PLAY durumu başlık ve durum çubuğunda görünür.
    // "###Viewport" kimliği eski kayıtlı yerleşimlerle uyumu korur.
    m_viewportVisible = ImGui::Begin("Sahne###Viewport");
    if (!m_viewportVisible) {
        m_viewportHovered = false;
        ImGui::End();
        ImGui::PopStyleVar();
        return;
    }
    drawSceneTabs();   // iki ya da daha çok sahne açıkken (C2.3)

    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (avail.x > 16 && avail.y > 16)
        m_viewportSize = { avail.x, avail.y };

    // FBO dokusu (OpenGL: alt-sol köken → V'yi ters çevir)
    ImGui::Image((ImTextureID)ImGuiBackend::textureId(m_fbo.getColorTexture()),
                 ImVec2(m_viewportSize.x, m_viewportSize.y),
                 ImVec2(0, 1), ImVec2(1, 0));

    const ImVec2 rmin = ImGui::GetItemRectMin();
    const ImVec2 rmax = ImGui::GetItemRectMax();
    m_viewportTopLeft = { rmin.x, rmin.y };
    m_viewportHovered = ImGui::IsItemHovered();
    // Oynarken fare bu görüntüye göre çevrilir (arayüz tıklamaları).
    // Ekran ölçeklemede (C1.6) yalnız oyunun dikdörtgeni; kamera mantıksal çözünürlüğü görür.
    if (m_playing)
        Input::setGameView({ rmin.x + m_playLayout.x, rmin.y + m_playLayout.y },
                           { m_playLayout.w, m_playLayout.h }, { m_playLayout.viewW, m_playLayout.viewH });
    else Input::clearGameView();
    // Katmanların (araç kutusu, görünüm, ipucu kartı) ve açık listelerin
    // altındaki tıklamalar sahneye geçmez.
    if (mouseOverViewOverlay() ||
        ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
        m_viewportHovered = false;

    ImGuiIO& io = ImGui::GetIO();
    const glm::vec2 mouseLocal = { io.MousePos.x - rmin.x, io.MousePos.y - rmin.y };
    entt::entity hovered = entt::null;
    // Cetvel ve kılavuzlar (C2.7): fare onlarla meşgulken sahne seçimi beklemede.
    if (guideInput(mouseLocal)) m_viewportHovered = false;

    // ── Etkileşim yalnız edit modunda ───────────────────────────────────
    // Sahnede başlayan sürükleme (taşıma, gizmo, boyama, kaydırma) imleç
    // görüntünün dışına çıksa da sürer; tuş bırakılınca biter.
    const bool dragFromView = (ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
                               (m_leftPressInView || m_gizmo.isDragging() || m_tileDrag)) ||
                              (ImGui::IsMouseDown(ImGuiMouseButton_Middle) && m_midPressInView) ||
                              ((m_tileDrag || m_boxSelecting) && ImGui::IsMouseReleased(ImGuiMouseButton_Left));
    if (!m_playing && (m_viewportHovered || dragFromView)) {
        // Tekerlek zoom (imleç altındaki nokta sabit kalacak şekilde)
        if (io.MouseWheel != 0.f && m_viewportHovered) {
            glm::vec2 before = screenToWorld(mouseLocal);
            m_zoom *= (io.MouseWheel > 0.f) ? 1.1f : (1.f / 1.1f);
            m_zoom = std::clamp(m_zoom, 0.1f, 8.f);
            m_lastEditVP = editorViewProj(m_viewportSize.x, m_viewportSize.y);
            glm::vec2 after = screenToWorld(mouseLocal);
            m_camPos += (before - after);
        }

        // Orta/sağ tuş ile kaydır — yalnız basış sahnede başladıysa (panelden
        // ya da bir katmandan sürüklenip gelen fare sahneyi kaydırmasın).
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) m_midPressInView = true;
        if ((m_midPressInView && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) ||
            (m_ctxPressed && ImGui::IsMouseDragging(ImGuiMouseButton_Right))) {
            ImVec2 d = io.MouseDelta;
            m_camPos.x -= d.x / m_zoom;
            m_camPos.y += d.y / m_zoom;   // ekran-Y ters
        }

        const glm::vec2 mouseWorld = screenToWorld(mouseLocal);
        auto& reg = m_editScene->getRegistry();

        // ── 0) NOKTA DÜZENLEME (yol, çokgen, çizgi; Editor/Viewport/PointEditing.cpp) ──
        const bool pointsUsed = pointEditInput(mouseWorld, mouseLocal);

        // ── 1) GIZMO (öncelik onun) ─────────────────────────────────────
        bool gizmoUsed = pointsUsed;
        if (!pointsUsed && m_selected != entt::null && reg.valid(m_selected) &&
            !isScreenSpace(reg, m_selected)) {
            if (auto* t = reg.try_get<TransformComponent>(m_selected)) {
                Gizmo::Ctx gc;
                gc.mouseWorld   = mouseWorld;
                gc.mouseDown    = ImGui::IsMouseDown(ImGuiMouseButton_Left);
                gc.mouseClicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
                gc.zoom      = m_zoom;
                gc.snap      = (m_snap != io.KeyCtrl);   // Ctrl geçici tersler
                gc.snapMove  = m_snapMove;
                gc.snapAngle = m_snapAngle;

                const Hierarchy::World before = Hierarchy::world(reg, m_selected);
                if (Hierarchy::hasParent(reg, m_selected)) {
                    TransformComponent proxy = worldProxy(reg, m_selected);
                    gizmoUsed = m_gizmo.update(proxy, gizmoHalfSize(reg, m_selected), gc);
                    if (gizmoUsed) applyWorldProxy(reg, m_selected, proxy);
                } else {
                    gizmoUsed = m_gizmo.update(*t, gizmoHalfSize(reg, m_selected), gc);
                }
                // Çoklu seçim: birincilin değişimi (taşıma, birincilin etrafında dönme
                // ve ölçek) diğer en üstteki seçililere de uygulanır.
                if (gizmoUsed && m_selection.multiple()) {
                    const Hierarchy::World after = Hierarchy::world(reg, m_selected);
                    const float dr = after.rotationDegrees() - before.rotationDegrees();
                    const glm::vec2 s0 = before.scale(), s1 = after.scale();
                    const glm::vec2 ratio{ std::abs(s0.x) > 1e-6f ? s1.x / s0.x : 1.f,
                                           std::abs(s0.y) > 1e-6f ? s1.y / s0.y : 1.f };
                    const float c = std::cos(glm::radians(dr)), sn = std::sin(glm::radians(dr));
                    for (const entt::entity o : m_selection.roots(reg)) {
                        if (o == m_selected || Hierarchy::isAncestorOrSelf(reg, m_selected, o) ||
                            isScreenSpace(reg, o) || !reg.all_of<TransformComponent>(o))
                            continue;
                        const Hierarchy::World w = Hierarchy::world(reg, o);
                        const glm::vec2 rel = (w.position - before.position) * ratio;
                        const glm::vec2 pos = after.position + glm::vec2(c * rel.x - sn * rel.y, sn * rel.x + c * rel.y);
                        Hierarchy::setWorldTransform(reg, o, pos, w.rotationDegrees() + dr, w.scale() * ratio);
                    }
                }
                if (m_gizmo.finishedDrag()) pushHistory();
            }
        }

        // ── 2) TILE BOYAMA (Tile Paleti > Boyama modu) ──────────────────
        bool painting = false;
        if (!gizmoUsed && m_tiles.paintMode &&
            m_selected != entt::null && reg.valid(m_selected) &&
            reg.all_of<TilemapComponent>(m_selected)) {
            painting = true;                        // boyarken seçim/taşıma kapalı
            updateTilePainting(mouseWorld, m_tiles.eraser || io.KeyShift || m_tiles.gid == 0);
        }

        // ── 3) SEÇİM + serbest taşıma (gizmo/boyama devrede değilse) ────
        if (!gizmoUsed && !painting) {
            const entt::entity under = pickEntityAt(mouseWorld);
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !m_gizmo.isDragging())
                hovered = under;
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && m_viewportHovered) {
                // Shift/⌘ + tık seçime ekler/çıkarır; boş alandan sürükleme kutu seçer (C2.1).
                const bool additive = io.KeyShift || io.KeySuper;
                m_dragMoved = false;
                m_leftPressInView = true;
                m_clickedSelected = false;
                m_groupStarts.clear();
                if (additive && under != entt::null) {
                    m_selection.toggle(m_selected, under);
                    m_leftPressInView = false;   // ekleme tıklaması taşımaz
                } else if (under == entt::null) {
                    if (!additive) m_selection.clear(m_selected);
                    m_boxSelecting = true;
                    m_boxAdd = additive;
                    m_boxStart = m_boxEnd = mouseWorld;
                } else {
                    m_clickedSelected = m_selection.multiple() && m_selection.contains(under);
                    m_selected = under;
                    m_selection.sync(m_selected, reg);
                    // Tutulan nokta: nesne imlecin altında aynı yerde kalır (mutlak
                    // konum; kenetleme adımlara yuvarlayabilsin diye kayma toplanmaz).
                    if (reg.all_of<TransformComponent>(under)) {
                        m_dragOrigin = Hierarchy::world(reg, under).position;
                        m_dragGrab = m_dragOrigin - mouseWorld;
                    }
                    for (const entt::entity e : m_selection.roots(reg))
                        if (e != under && reg.all_of<TransformComponent>(e) && !isScreenSpace(reg, e))
                            m_groupStarts.emplace_back(e, Hierarchy::world(reg, e).position);
                }
            }
            if (m_boxSelecting) {
                m_boxEnd = mouseWorld;
                if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    m_boxSelecting = false;
                    const glm::vec2 span = glm::abs(m_boxEnd - m_boxStart) * m_zoom;
                    if (span.x > 3.f || span.y > 3.f) {   // tıklama değil, kutu
                        const std::vector<entt::entity> inside = Picking::pickBox(reg, m_boxStart, m_boxEnd);
                        if (m_boxAdd) for (const entt::entity e : inside) m_selection.add(m_selected, e);
                        else m_selection.set(m_selected, inside);
                    }
                }
            }

            // Seçili nesneyi sol-sürükle ile taşı (gizmo'suz hızlı yol).
            // Ekran metni piksel uzayındadır: yakınlaştırmadan bağımsız kayar.
            if (m_leftPressInView && !m_boxSelecting && m_selected != entt::null && reg.valid(m_selected) &&
                ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                if (auto* t = reg.try_get<TransformComponent>(m_selected)) {
                    if (auto* ui = reg.try_get<UIRectComponent>(m_selected)) {
                        // Arayüz: kaymalar UI birimiyle (görüntü → kök ölçeği).
                        const UI::State* st = UI::tryState(reg);
                        if (st && !uiManaged(reg, m_selected) && m_viewportSize.x > 0.f &&
                            m_viewportSize.y > 0.f) {
                            const glm::vec2 d = glm::vec2(io.MouseDelta.x, -io.MouseDelta.y) *
                                                (st->rootSize / m_viewportSize);
                            ui->offsetMin += d;
                            ui->offsetMax += d;
                        }
                    } else if (isScreenSpace(reg, m_selected)) {
                        t->position.x += io.MouseDelta.x;
                        t->position.y -= io.MouseDelta.y;
                    } else {   // dünya uzayında taşı (çocukta yerele çevrilir)
                        glm::vec2 target = mouseWorld + m_dragGrab;
                        // Gizmo gibi: kenetleme açıksa adıma yuvarlanır (Ctrl geçici tersler).
                        if ((m_snap != io.KeyCtrl) && m_snapMove > 0.f)
                            target = glm::round(target / m_snapMove) * m_snapMove;
                        // Nesnelerin kenar/merkezlerine ve kılavuzlara hizala (C2.7).
                        if (!m_dragMoved) m_dragBox = selectionBox();
                        target += alignDrag(target - m_dragOrigin);
                        Hierarchy::setWorldPosition(reg, m_selected, target);
                        // Diğer seçililer birincilin kaydığı kadar, kendi başlangıçlarından.
                        for (const auto& [o, start] : m_groupStarts)
                            if (reg.valid(o)) Hierarchy::setWorldPosition(reg, o, start + (target - m_dragOrigin));
                    }
                    m_dragMoved = true;
                }
            }
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && m_dragMoved) {
                m_dragMoved = false;
                pushHistory();                      // sürükleme = tek undo adımı
            } else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && m_clickedSelected) {
                m_selection.set(m_selected, { m_selected });   // sürüklenmeyen tık: yalnız o
            }
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) m_clickedSelected = false;
        }

        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !pointsUsed) m_ctxPressed = true;
    }

    // Basış bilgisi tuş bırakılınca sıfırlanır.
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))   m_leftPressInView = false;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))   m_alignLines.clear();
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle)) m_midPressInView = false;

    // ── Sağ tık: sürüklenmeden bırakıldıysa bağlam menüsü ───────────────
    if (m_ctxPressed && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
        m_ctxPressed = false;
        const float th = io.MouseDragThreshold;
        if (!m_playing && m_viewportHovered &&
            io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Right] < th * th) {
            m_ctxWorld = screenToWorld(mouseLocal);
            m_ctxEntity = pickEntityAt(m_ctxWorld);
            if (m_ctxEntity != entt::null) m_selected = m_ctxEntity;
            ImGui::OpenPopup("##viewport_ctx");
        }
    }

    // ── v3: Proje panelinden sürükle-bırak hedefi ───────────────────────
    // (hover şartı aranmaz — ImGui drop hedefini kendi yönetir)
    if (!m_playing && ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("ASSET_PATH")) {
            std::string dropped((const char*)pl->Data);
            handleViewportDrop(dropped, screenToWorld(mouseLocal));
        }
        ImGui::EndDragDropTarget();
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const auto& pal = EditorTheme::pal();
    if (!m_playing && m_editScene) {
        // ── Seçim/üzerine gelme çerçeveleri ve görünmeyen nesne ikonları ──
        const auto& reg = m_editScene->getRegistry();
        dl->PushClipRect(rmin, rmax, true);

        auto outline = [&](entt::entity e, ImU32 col, float thickness) {
            VisualBounds b;
            ImVec2 pts[4];
            if (hudBounds(reg, e, m_viewportSize, b)) {
                const glm::vec2 h = b.size * 0.5f;
                const ImVec2 c(rmin.x + b.center.x, rmin.y + m_viewportSize.y - b.center.y);
                pts[0] = ImVec2(c.x - h.x, c.y - h.y); pts[1] = ImVec2(c.x + h.x, c.y - h.y);
                pts[2] = ImVec2(c.x + h.x, c.y + h.y); pts[3] = ImVec2(c.x - h.x, c.y + h.y);
            } else if (visualBounds(reg, e, b)) {
                const float r = glm::radians(b.rotationDeg);
                const glm::vec2 ax = glm::vec2(std::cos(r), std::sin(r)) * (b.size.x * 0.5f);
                const glm::vec2 ay = glm::vec2(-std::sin(r), std::cos(r)) * (b.size.y * 0.5f);
                const glm::vec2 corners[4] = { b.center - ax - ay, b.center + ax - ay,
                                               b.center + ax + ay, b.center - ax + ay };
                for (int i = 0; i < 4; ++i) {
                    const glm::vec2 s = worldToScreen(corners[i]);
                    pts[i] = ImVec2(s.x, s.y);
                }
            } else {
                return;   // işaretli nesne: halkası vurgulanır
            }
            dl->AddPolyline(pts, 4, col, ImDrawFlags_Closed, thickness);
        };

        const auto view = reg.view<const TransformComponent>();
        for (const entt::entity e : view) {
            VisualBounds b;
            if (isScreenSpace(reg, e) || visualBounds(reg, e, b)) continue;
            const auto& t = view.get<const TransformComponent>(e);
            const glm::vec2 s = worldToScreen(poseOf(reg, e, t).position);
            const ImVec2 c(s.x, s.y);
            const bool sel = e == m_selected || m_selection.contains(e), hov = e == hovered;
            dl->AddCircleFilled(c, 12.f, EditorTheme::U32(EditorTheme::alpha(pal.bg0, 0.88f)));
            dl->AddCircle(c, 12.f, EditorTheme::U32(sel ? pal.accent : (hov ? pal.text : pal.border)),
                          0, sel ? 2.f : 1.2f);
            EditorUI::DrawIcon(dl, markerIcon(reg, e), c, 6.f,
                               EditorTheme::U32(sel ? pal.accent : pal.text), 1.5f);
        }

        if (hovered != entt::null && hovered != m_selected && reg.valid(hovered))
            outline(hovered, EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.55f)), 1.5f);
        for (const entt::entity e : m_selection.items())   // çoklu seçimin diğerleri (C2.1)
            if (e != m_selected && reg.valid(e)) outline(e, EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.8f)), 1.5f);
        if (m_selected != entt::null && reg.valid(m_selected))
            outline(m_selected, EditorTheme::U32(pal.accent), 2.f);
        if (m_boxSelecting) {   // kutu seçimi
            const glm::vec2 a = worldToScreen(m_boxStart), b = worldToScreen(m_boxEnd);
            const ImVec2 mn(std::min(a.x, b.x), std::min(a.y, b.y)), mx(std::max(a.x, b.x), std::max(a.y, b.y));
            dl->AddRectFilled(mn, mx, EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.10f)));
            dl->AddRect(mn, mx, EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.85f)), 0.f, 0, 1.f);
        }

        // Zincirler: halkalar oyunda kurulur; burada planlanan halkalar ve uçlar.
        reg.view<const JointChainComponent>().each([&](entt::entity e, const JointChainComponent& c) {
            const std::vector<glm::vec2> pts = c.plannedPoints();
            if (pts.size() < 2) return;
            const Hierarchy::World w = Hierarchy::world(reg, e);
            const bool sel = e == m_selected;
            const ImU32 col = EditorTheme::U32(EditorTheme::alpha(sel ? pal.accent : pal.accent2, sel ? 0.95f : 0.6f));
            const float half = std::max(1.f, c.thickness) * 0.5f * m_zoom;
            for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
                const glm::vec2 a = worldToScreen(w.apply(pts[i])), b = worldToScreen(w.apply(pts[i + 1]));
                const glm::vec2 n = glm::length(b - a) > 1e-3f ? glm::normalize(glm::vec2(a.y - b.y, b.x - a.x)) * half
                                                              : glm::vec2(0.f);
                const ImVec2 quad[4] = { ImVec2(a.x + n.x, a.y + n.y), ImVec2(b.x + n.x, b.y + n.y),
                                         ImVec2(b.x - n.x, b.y - n.y), ImVec2(a.x - n.x, a.y - n.y) };
                dl->AddPolyline(quad, 4, col, ImDrawFlags_Closed, 1.2f);
            }
            auto endDot = [&](const glm::vec2& local, bool fixed) {
                const glm::vec2 p = worldToScreen(w.apply(local));
                if (fixed) dl->AddCircleFilled(ImVec2(p.x, p.y), 4.f, col);
                else dl->AddCircle(ImVec2(p.x, p.y), 4.f, col, 0, 1.5f);
            };
            endDot(pts.front(), true);
            endDot(pts.back(), !c.endFree);
        });
        // Alt görüntülerin baktığı bölge (seçiliyse belirgin).
        {
            auto& vreg = m_editScene->getRegistry();
            for (const entt::entity e : vreg.view<SubViewportComponent>()) {
                const glm::mat4 inv = glm::inverse(SubViewports::viewProjection(vreg, e));
                const bool sel = e == m_selected;
                ImVec2 quad[4];
                const glm::vec2 ndc[4] = { { -1.f, -1.f }, { 1.f, -1.f }, { 1.f, 1.f }, { -1.f, 1.f } };
                for (int i = 0; i < 4; ++i) {
                    const glm::vec4 w = inv * glm::vec4(ndc[i], 0.f, 1.f);
                    const glm::vec2 s = worldToScreen({ w.x, w.y });
                    quad[i] = ImVec2(s.x, s.y);
                }
                dl->AddPolyline(quad, 4, EditorTheme::U32(EditorTheme::alpha(pal.accent2, sel ? 0.9f : 0.35f)),
                                ImDrawFlags_Closed, sel ? 2.f : 1.f);
            }
        }
        // Yollar: düzleştirilmiş eğri, noktalar, yön oku; takipçilerin oyunda
        // duracağı yer küçük bir baklava.
        {
            auto& preg = m_editScene->getRegistry();
            preg.view<Path2DComponent>().each([&](entt::entity e, Path2DComponent& p) {
                const float length = PathMath::bake(p);
                if (p.baked.size() < 2) return;
                const Hierarchy::World w = Hierarchy::world(preg, e);
                const bool sel = e == m_selected;
                const ImU32 col = EditorTheme::U32(EditorTheme::alpha(sel ? pal.accent : pal.accent2, sel ? 0.95f : 0.65f));
                std::vector<ImVec2> line;
                line.reserve(p.baked.size());
                for (const glm::vec2& v : p.baked) {
                    const glm::vec2 s = worldToScreen(w.apply(v));
                    line.emplace_back(s.x, s.y);
                }
                dl->AddPolyline(line.data(), static_cast<int>(line.size()), col, ImDrawFlags_None, sel ? 2.f : 1.5f);
                for (std::size_t i = 0; i < p.points.size(); ++i) {
                    const glm::vec2 s = worldToScreen(w.apply(p.points[i]));
                    const float r = i == 0 ? 4.5f : 3.f;
                    dl->AddRectFilled(ImVec2(s.x - r, s.y - r), ImVec2(s.x + r, s.y + r), col);
                }
                if (length > 1.f) {
                    glm::vec2 mid, dir;
                    PathMath::sample(p, length * 0.5f, mid, dir);
                    const glm::vec2 a = worldToScreen(w.apply(mid));
                    glm::vec2 d = worldToScreen(w.apply(mid + dir)) - a;
                    if (glm::length(d) > 1e-4f) {
                        d = glm::normalize(d) * 7.f;
                        const glm::vec2 n(-d.y * 0.6f, d.x * 0.6f);
                        dl->AddTriangleFilled(ImVec2(a.x + d.x, a.y + d.y), ImVec2(a.x - d.x + n.x, a.y - d.y + n.y),
                                              ImVec2(a.x - d.x - n.x, a.y - d.y - n.y), col);
                    }
                }
            });
            preg.view<const PathFollow2DComponent>().each([&](entt::entity e, const PathFollow2DComponent& f) {
                const entt::entity pe = PathFollow::findPath(*m_editScene, e);
                if (pe == entt::null) return;
                glm::vec2 point, tangent;
                PathFollow::locate(preg.get<Path2DComponent>(pe), f, point, tangent);
                const glm::vec2 s = worldToScreen(Hierarchy::world(preg, pe).apply(point));
                const bool sel = e == m_selected;
                const ImU32 col = EditorTheme::U32(sel ? pal.accent : pal.text);
                const ImVec2 dia[4] = { ImVec2(s.x, s.y - 6.f), ImVec2(s.x + 6.f, s.y), ImVec2(s.x, s.y + 6.f),
                                        ImVec2(s.x - 6.f, s.y) };
                if (sel) dl->AddConvexPolyFilled(dia, 4, col);
                else dl->AddPolyline(dia, 4, col, ImDrawFlags_Closed, 1.5f);
            });
        }
        drawTilePreview(dl);
        drawPointHandles(dl);
        dl->PopClipRect();

        drawRulers();
        drawSceneTools();
        drawViewportOverlay();
        drawViewportEmptyHint();
        drawViewportContextMenu();
        drawPointMenu();

        // "Ekle" listesi: araç kutusundaki ve boş sahne kartındaki düğmeler
        // açar; nesne görünen alanın ortasına eklenir.
        if (ImGui::BeginPopup("##viewport_add")) {
            EntityTemplates::Kind kind{};
            if (EntityTemplates::drawMenu(kind)) spawnTemplate(kind, m_camPos);
            ImGui::EndPopup();
        }
    } else if (m_playing) {
        // Oynarken görüntünün çevresinde ince renkli çerçeve: burada yapılan
        // değişikliklerin kalıcı olmadığını bir bakışta hatırlatır.
        const ImU32 col = m_paused ? IM_COL32(226, 168, 58, 200) : IM_COL32(206, 66, 58, 200);
        dl->AddRect(ImVec2(rmin.x + 1.f, rmin.y + 1.f), ImVec2(rmax.x - 1.f, rmax.y - 1.f),
                    col, 0.f, 0, 2.f);
    }

    ImGui::End();
    ImGui::PopStyleVar();
}

// ════════════════════════════════════════════════════════════════════════════
//  Sahne seçimi — imlecin altındaki nesne
//
//  Öncelik: ekran metni (HUD, her şeyin üstünde) > görünmeyen nesnenin ikonu
//  (küçük hedef, bilinçli tıklama) > çizim katmanı yüksek olan. Eşitlikte
//  küçük olan kazanır: büyük bir zeminin üstündeki küçük nesne seçilebilsin.
// ════════════════════════════════════════════════════════════════════════════
entt::entity EditorApp::pickEntityAt(const glm::vec2& world) const {
    if (!m_editScene) return entt::null;
    const glm::vec2 screen = worldToScreen(world);
    const glm::vec2 hud{ screen.x - m_viewportTopLeft.x,
                         m_viewportSize.y - (screen.y - m_viewportTopLeft.y) };
    const float markerRadius = 12.f / std::max(m_zoom, 0.01f);
    return Picking::pick(m_editScene->getRegistry(), world, hud, m_viewportSize, markerRadius);
}

void EditorApp::addViewOverlayRect(ImVec2 mn, ImVec2 mx) {
    m_viewOverlayRectsNext.push_back({ mn.x, mn.y, mx.x, mx.y });
}

bool EditorApp::mouseOverViewOverlay() const {
    const ImVec2 mp = ImGui::GetIO().MousePos;
    for (const glm::vec4& r : m_viewOverlayRects)
        if (mp.x >= r.x && mp.x <= r.z && mp.y >= r.y && mp.y <= r.w) return true;
    return false;
}

void EditorApp::spawnTemplate(EntityTemplates::Kind kind, glm::vec2 at) {
    if (m_playing || !m_editScene) return;
    if (m_snap && m_snapMove > 0.f) at = glm::round(at / m_snapMove) * m_snapMove;
    m_selected = EntityTemplates::createFor(*m_editScene, kind, at, m_selected);
    pushHistory();
    if (const auto* tag = m_editScene->getRegistry().try_get<TagComponent>(m_selected))
        m_status = "Eklendi: " + tag->name;
}

// Katman zemini: yarı saydam, yuvarlatılmış "hap". İçerik önce çizilir
// (kanal 1), zemin boyutu içerikten öğrenilip arkasına (kanal 0) konur.
namespace {
struct OverlayPill {
    ImDrawList* dl;
    explicit OverlayPill(ImVec2 at) : dl(ImGui::GetWindowDrawList()) {
        dl->ChannelsSplit(2);
        dl->ChannelsSetCurrent(1);
        ImGui::SetCursorScreenPos(at);
        ImGui::BeginGroup();
    }
    // Zemini çizer, kanalları birleştirir ve kapladığı dikdörtgeni döndürür.
    ImRect finish(float pad) {
        ImGui::EndGroup();
        const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
        const ImRect r(ImVec2(mn.x - pad, mn.y - pad), ImVec2(mx.x + pad, mx.y + pad));
        const auto& pal = EditorTheme::pal();
        dl->ChannelsSetCurrent(0);
        // Sahne her renkte olabilir: hafif gölge + opak'a yakın, panelden bir
        // ton açık zemin katmanı her arka planda seçilir kılar.
        const ImVec4 bg = pal.light ? pal.bg1 : EditorTheme::mix(pal.bg1, pal.bg2, 0.6f);
        dl->AddRectFilled(ImVec2(r.Min.x, r.Min.y + 2.f), ImVec2(r.Max.x, r.Max.y + 3.f),
                          IM_COL32(0, 0, 0, pal.light ? 28 : 70), 12.f);
        dl->AddRectFilled(r.Min, r.Max, EditorTheme::U32(EditorTheme::alpha(bg, 0.96f)), 11.f);
        dl->AddRect(r.Min, r.Max, EditorTheme::U32(pal.border), 11.f);
        dl->ChannelsMerge();
        return r;
    }
};
} // namespace

// ════════════════════════════════════════════════════════════════════════════
//  Sahne araç kutusu — sol üstte: seç/taşı/döndür/ölçekle · kenetle · ekle
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawSceneTools() {
    using EditorUI::Icon;
    using EditorUI::ToolButton;
    const ImVec2 BTN(30.f, 28.f);
    const float pad = 5.f;

    OverlayPill pill(ImVec2(m_viewportTopLeft.x + 10.f + pad + rulerInset(),
                            m_viewportTopLeft.y + 10.f + pad + rulerInset()));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.f, 0.f));

    struct Tool { const char* id; Icon icon; Gizmo::Mode mode; const char* tip; };
    static const Tool tools[] = {
        { "st_sel", Icon::Cursor, Gizmo::Mode::None,   "Seç  (Q)\nTıkla seç, sürükle taşı." },
        { "st_mov", Icon::Move,   Gizmo::Mode::Move,   "Taşı  (W)\nOklarla tek eksende taşı." },
        { "st_rot", Icon::Rotate, Gizmo::Mode::Rotate, "Döndür  (E)" },
        { "st_scl", Icon::Scale,  Gizmo::Mode::Scale,  "Ölçekle  (R)" },
    };
    for (int i = 0; i < 4; ++i) {
        if (i) ImGui::SameLine();
        if (ToolButton(tools[i].id, tools[i].icon, m_gizmo.mode == tools[i].mode, true,
                       tools[i].tip, BTN))
            m_gizmo.mode = tools[i].mode;
    }

    EditorUI::VSep(16.f);
    // Kenetleme: simgenin yanında durumu yazar (açıkken adım, kapalıyken "Serbest").
    char tip[320];
    std::snprintf(tip, sizeof(tip),
        "Izgaraya kenetle: %s\n"
        "Açıkken taşınan nesneler %.0f px'lik ızgaraya, döndürülenler %.0f° adımlara oturur.\n"
        "Ctrl basılıyken geçici olarak tersine döner. Adımı ▾ menüsünden seç.",
        m_snap ? "AÇIK" : "kapalı", m_snapMove, m_snapAngle);
    char snapLabel[24];
    if (m_snap) std::snprintf(snapLabel, sizeof(snapLabel), "%.0f px", m_snapMove);
    else std::snprintf(snapLabel, sizeof(snapLabel), "Serbest");
    const float snapW = BTN.y + ImGui::CalcTextSize("000 px").x + 12.f;
    const float snapX = ImGui::GetCursorScreenPos().x;
    if (ToolButton("st_snap", Icon::Magnet, m_snap, true, tip, ImVec2(snapW, BTN.y), 0, snapLabel))
        m_snap = !m_snap;
    ImGui::SameLine(0.f, 1.f);
    EditorUI::DropdownArrow("st_snap_more", "##snap_opts", snapX, ImVec2(16.f, BTN.y),
                            true, "Kenetleme adımı");

    EditorUI::VSep(16.f);
    const float addX = ImGui::GetCursorScreenPos().x;
    const float addW = ImGui::CalcTextSize("Ekle").x + BTN.y + 12.f;
    if (ToolButton("st_add", Icon::Plus, ImGui::IsPopupOpen("##viewport_add"), true,
                   "Nesne ekle\nGörünen alanın ortasına eklenir.\n"
                   "İpucu: sahnede sağ tıklayıp tam o noktaya da ekleyebilirsin.",
                   ImVec2(addW, BTN.y), 0, "Ekle") ||
        (m_openAddMenu && ImGui::GetFrameCount() > 20 && std::exchange(m_openAddMenu, false))) {   // açılış odağı geçsin
        ImGui::SetNextWindowPos(ImVec2(addX, ImGui::GetItemRectMax().y + 8.f));
        ImGui::OpenPopup("##viewport_add");
    }

    ImGui::PopStyleVar();
    const ImRect r = pill.finish(pad);
    addViewOverlayRect(r.Min, r.Max);

    if (ImGui::BeginPopup("##snap_opts")) {
        ImGui::MenuItem("Izgaraya kenetle", nullptr, &m_snap);
        ImGui::MenuItem("Nesnelere ve kılavuzlara hizala", nullptr, &m_snapObjects);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("Sürüklenen nesne yakındaki nesnelerin kenarlarına, merkezlerine\n"
                              "ve kılavuz çizgilerine oturur; oturduğu hiza pembe çizgiyle görünür.");
        MenuSection("Taşıma adımı");
        for (float v : { 4.f, 8.f, 16.f, 32.f, 64.f }) {
            char lbl[16]; std::snprintf(lbl, sizeof(lbl), "%.0f px", v);
            if (ImGui::MenuItem(lbl, nullptr, m_snapMove == v)) { m_snapMove = v; m_snap = true; }
        }
        MenuSection("Dönme adımı");
        for (float v : { 5.f, 15.f, 30.f, 45.f, 90.f }) {
            char lbl[16]; std::snprintf(lbl, sizeof(lbl), "%.0f°", v);
            if (ImGui::MenuItem(lbl, nullptr, m_snapAngle == v)) { m_snapAngle = v; m_snap = true; }
        }
        ImGui::Separator();
        ImGui::SetNextItemWidth(110.f);
        ImGui::DragFloat("Özel adım", &m_snapMove, 1.f, 1.f, 256.f, "%.0f px");
        ImGui::EndPopup();
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  Görünüm katmanı — sağ altta yakınlaştırma + "Görünüm ▾" listesi
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawViewportOverlay() {
    using EditorUI::Icon;
    const auto& pal = EditorTheme::pal();
    const ImVec2 BTN(0.f, 28.f);
    const float pad = 5.f;

    char zoomLabel[16];
    std::snprintf(zoomLabel, sizeof(zoomLabel), "%%%d", (int)std::lround(m_zoom * 100.f));
    const float zoomW = ImGui::CalcTextSize("%100").x + 16.f;
    const float viewW = ImGui::CalcTextSize("Görünüm").x + BTN.y + 12.f, arrowW = 16.f;
    const float totalW = zoomW + viewW + arrowW + 2.f * 2.f;

    // Sağ ALT köşe: üst köşeler oyunun ekran yazılarına (skor, can) kalır.
    OverlayPill pill(ImVec2(m_viewportTopLeft.x + m_viewportSize.x - totalW - 10.f - pad,
                            m_viewportTopLeft.y + m_viewportSize.y - BTN.y - 10.f - pad));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.f, 0.f));

    // Yakınlaştırma göstergesi: tıklayınca %100'e döner.
    ImGui::PushStyleColor(ImGuiCol_Text, pal.textDim);
    ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.5f, 0.5f));
    if (ImGui::Selectable(zoomLabel, false, 0, ImVec2(zoomW, BTN.y)))
        m_zoom = 1.f;
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("Yakınlaştırma — tıkla: %%100\nFare tekerleği ile değiştir");

    ImGui::SameLine();
    const float anchorX = ImGui::GetCursorScreenPos().x;
    if (EditorUI::ToolButton("vp_view", Icon::Grid, false, true,
                             "Sahne görünümü seçenekleri", ImVec2(viewW, BTN.y), 0,
                             "Görünüm")) {
        // Liste düğmenin ÜSTÜNE açılır (sahnenin alt kenarındayız).
        ImGui::SetNextWindowPos(ImVec2(anchorX, ImGui::GetItemRectMin().y - 8.f),
                                ImGuiCond_Always, ImVec2(0.f, 1.f));
        ImGui::OpenPopup("##viewport_view");
    }
    ImGui::SameLine(0.f, 1.f);
    if (EditorUI::DropdownArrow("vp_view_more", "##viewport_view", anchorX,
                                ImVec2(arrowW, BTN.y))) {
        // DropdownArrow listeyi aşağı konumlar; burada yukarı açılsın.
        ImGui::SetNextWindowPos(ImVec2(anchorX, ImGui::GetItemRectMin().y - 8.f),
                                ImGuiCond_Always, ImVec2(0.f, 1.f));
    }
    ImGui::PopStyleVar();
    const ImRect r = pill.finish(pad);
    addViewOverlayRect(r.Min, r.Max);

    if (ImGui::BeginPopup("##viewport_view")) {
        MenuSection("Göster");
        ImGui::MenuItem("Izgara", nullptr, &m_showGrid);
        ImGui::MenuItem("Cetvel ve kılavuzlar", nullptr, &m_showRulers);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("Cetvelden sahneye sürükle: kılavuz çizgisi. Kılavuzu cetvele geri bırakınca silinir.");
        if (ImGui::MenuItem("Kılavuzları temizle", nullptr, false, !sceneGuides().empty())) {
            sceneGuides().clear();
            saveGuides();
        }
        if (bool show = Application::showColliders(); ImGui::MenuItem("Çarpıştırıcılar", "F1", &show))
            Application::setShowColliders(show);
        ImGui::MenuItem("Oyun kamerasının çerçevesi", nullptr, &m_showCamPreview);
        ImGui::MenuItem("Parçacık önizleme", nullptr, &m_particlePreview);
        ImGui::MenuItem("Parallax önizlemesi", nullptr, &m_previewParallax);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("Parallax katmanları, oyun kamerası bu görünümün ortasındaymış gibi kayar\n"
                              "(Oyun panelindeki gibi). Kapalıyken nesneler yazıldıkları yerde durur.");
        ImGui::MenuItem("Degrade arka plan", nullptr, &m_showGradient);
        MenuSection("Yakınlaştırma");
        const float presets[] = { 0.25f, 0.5f, 1.f, 2.f, 4.f };
        for (float z : presets) {
            char lbl[16];
            std::snprintf(lbl, sizeof(lbl), "%%%d", (int)(z * 100.f));
            if (ImGui::MenuItem(lbl, nullptr, std::fabs(m_zoom - z) < 0.001f)) m_zoom = z;
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Seçiliye odaklan", "F", false, m_selected != entt::null))
            focusSelected();
        if (ImGui::MenuItem("Başlangıca dön")) { m_camPos = { 0,0 }; m_zoom = 1.f; }
        ImGui::EndPopup();
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  Sağ tık menüsü — tıklanan nesnenin eylemleri ve "buraya ekle"
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawViewportContextMenu() {
    if (!ImGui::BeginPopup("##viewport_ctx")) return;
    auto& reg = m_editScene->getRegistry();
    const bool hasEntity = m_ctxEntity != entt::null && reg.valid(m_ctxEntity);

    auto addHere = [this] {
        EntityTemplates::Kind kind{};
        if (EntityTemplates::drawMenu(kind)) spawnTemplate(kind, m_ctxWorld);
    };

    if (hasEntity) {
        const auto* tag = reg.try_get<TagComponent>(m_ctxEntity);
        MenuSection(tag ? tag->name.c_str() : "Nesne");
        m_selected = m_ctxEntity;
        m_actions.menuItem("edit.cut");
        m_actions.menuItem("edit.copy");
        m_actions.menuItem("edit.duplicate");
        m_actions.menuItem("edit.focus");
        m_actions.menuItem("edit.savePrefab");
        ImGui::Separator();
        m_actions.menuItem("edit.delete");
        ImGui::Separator();
        if (ImGui::BeginMenu("Buraya ekle")) {
            addHere();
            ImGui::EndMenu();
        }
    } else {
        addHere();
        ImGui::Separator();
        const char* clip = ImGui::GetClipboardText();
        if (ImGui::MenuItem("Buraya yapıştır", nullptr, false, clip && SceneSerializer::isClipboardText(clip)))
            pasteClipboard(&m_ctxWorld);
        if (ImGui::MenuItem("Görünümü buraya ortala")) m_camPos = m_ctxWorld;
        m_actions.menuItem("scene.settings");
    }
    ImGui::EndPopup();
}

// ════════════════════════════════════════════════════════════════════════════
//  Boş sahne kartı — kamera dışında hiçbir şey yoksa ilk adımı gösterir
// ════════════════════════════════════════════════════════════════════════════
void EditorApp::drawViewportEmptyHint() {
    if (!m_editScene) return;
    const auto& reg = m_editScene->getRegistry();
    for (const entt::entity e : reg.view<const TransformComponent>())
        if (!reg.all_of<CameraComponent>(e)) return;

    const auto& pal = EditorTheme::pal();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 size(380.f, 170.f);
    const ImVec2 c(m_viewportTopLeft.x + m_viewportSize.x * 0.5f,
                   m_viewportTopLeft.y + m_viewportSize.y * 0.5f);
    const ImVec2 mn(c.x - size.x * 0.5f, c.y - size.y * 0.5f);
    const ImVec2 mx(mn.x + size.x, mn.y + size.y);
    if (m_viewportSize.x < size.x + 40.f || m_viewportSize.y < size.y + 120.f) return;

    dl->AddRectFilled(mn, mx, EditorTheme::U32(EditorTheme::alpha(pal.bg0, 0.94f)), 16.f);
    dl->AddRect(mn, mx, EditorTheme::U32(pal.border), 16.f);

    // Aksan daire içinde +
    const ImVec2 ic(c.x, mn.y + 36.f);
    dl->AddCircleFilled(ic, 17.f, EditorTheme::U32(EditorTheme::alpha(pal.accent, 0.18f)));
    EditorUI::DrawIcon(dl, EditorUI::Icon::Plus, ic, 8.f, EditorTheme::U32(pal.accent), 2.f);

    auto centered = [&](const char* text, float y, const ImVec4& col) {
        const ImVec2 ts = ImGui::CalcTextSize(text);
        dl->AddText(ImVec2(c.x - ts.x * 0.5f, y), EditorTheme::U32(col), text);
    };
    centered("Sahne henüz boş", mn.y + 62.f, pal.text);
    centered("Sahnede sağ tıkla ya da Proje panelinden", mn.y + 86.f, pal.textDim);
    centered("bir görseli buraya sürükle.", mn.y + 104.f, pal.textDim);

    const float bw = 150.f;
    ImGui::SetCursorScreenPos(ImVec2(c.x - bw * 0.5f, mx.y - 42.f));
    if (EditorUI::FilledButton("empty_add", EditorUI::Icon::Plus, "Nesne ekle",
                               EditorTheme::U32(pal.accent), ImVec2(bw, 30.f))) {
        ImGui::SetNextWindowPos(ImVec2(c.x - bw * 0.5f, ImGui::GetItemRectMax().y + 6.f));
        ImGui::OpenPopup("##viewport_add");
    }
    addViewOverlayRect(mn, mx);
}

// ════════════════════════════════════════════════════════════════════════════
//  Kamera / koordinat yardımcıları
// ════════════════════════════════════════════════════════════════════════════
glm::mat4 EditorApp::editorViewProj(float vpW, float vpH) const {
    CameraComponent cam; cam.zoom = m_zoom;
    glm::mat4 proj = cam.getProjection(vpW, vpH);
    glm::mat4 view = glm::translate(glm::mat4(1.f),
                       glm::vec3(-m_camPos.x, -m_camPos.y, 0.f));
    return proj * view;
}

// Viewport-içi piksel (sol-üst köken) → dünya koordinatı
glm::vec2 EditorApp::screenToWorld(const glm::vec2& localPx) const {
    float nx = (localPx.x / m_viewportSize.x) * 2.f - 1.f;
    float ny = 1.f - (localPx.y / m_viewportSize.y) * 2.f;   // Y ters
    glm::mat4 inv = glm::inverse(m_lastEditVP);
    glm::vec4 w = inv * glm::vec4(nx, ny, 0.f, 1.f);
    return { w.x, w.y };
}

// Dünya koordinatı → ekran (ImGui) koordinatı; sahne görüntüsünün üstüne
// çizilen işaret ve çerçeveler için.
glm::vec2 EditorApp::worldToScreen(const glm::vec2& world) const {
    const glm::vec4 clip = m_lastEditVP * glm::vec4(world.x, world.y, 0.f, 1.f);
    const float w = std::abs(clip.w) > 1e-6f ? clip.w : 1.f;
    return { m_viewportTopLeft.x + (clip.x / w * 0.5f + 0.5f) * m_viewportSize.x,
             m_viewportTopLeft.y + (0.5f - clip.y / w * 0.5f) * m_viewportSize.y };
}

// ════════════════════════════════════════════════════════════════════════════
//  v3 — Sürükle-bırak & tile boyama & Tiled içe aktarma
// ════════════════════════════════════════════════════════════════════════════
static std::string lowerExt(const std::string& path) {
    size_t dot = path.find_last_of('.');
    if (dot == std::string::npos) return "";
    std::string ext = path.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    return ext;
}
static bool hasSuffix(const std::string& s, const char* suf) {
    size_t n = std::strlen(suf);
    return s.size() >= n && s.compare(s.size() - n, n, suf) == 0;
}

static std::string portableProjectPath(const std::string& path,
                                       const std::string& projectRoot) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path absolute = fs::weakly_canonical(path, ec);
    const fs::path root = fs::weakly_canonical(projectRoot, ec);
    if (ec || absolute.empty() || root.empty()) return path;
    if (absolute == root) return ".";
    const fs::path relative = absolute.lexically_relative(root);
    if (relative.empty() || relative.is_absolute() ||
        relative.begin() == relative.end() || *relative.begin() == "..")
        return path;
    return relative.generic_string();
}

void EditorApp::handleViewportDrop(const std::string& path, const glm::vec2& world) {
    if (!m_editScene) return;
    std::string ext = lowerExt(path);

    // ── Görsel → gerçek boyutunda sprite entity ─────────────────────────
    if (AssetTypes::isImage(ext)) {
        unsigned int tex = AssetManager::loadTexture(path);
        if (!tex) { m_status = "Doku yüklenemedi: " + path; return; }

        namespace fs = std::filesystem;
        Entity e = m_editScene->createEntity(fs::path(path).stem().string());
        Hierarchy::makeNameUnique(m_editScene->getRegistry(), e.getHandle());
        auto& t = e.getComponent<TransformComponent>();
        t.position = { world.x, world.y, 0.f };
        auto& sp = e.addComponent<SpriteComponent>();
        sp.textureID   = tex;
        sp.texturePath = portableProjectPath(path, m_projectRoot);
        int w = 64, h = 64;
        if (AssetManager::getTextureSize(tex, w, h))
            sp.size = { (float)w, (float)h };
        m_selected = e.getHandle();
        pushHistory();
        m_status = "Sprite eklendi: " + path;
        return;
    }

    // ── Prefab → örnekle ve bırakılan noktaya taşı ──────────────────────
    if (hasSuffix(path, ".prefab.json")) {
        entt::entity h = SceneSerializer::instantiatePrefab(*m_editScene, path);
        if (h != entt::null) {
            Hierarchy::makeNameUnique(m_editScene->getRegistry(), h);
            if (auto* t = m_editScene->getRegistry().try_get<TransformComponent>(h))
                t->position = { world.x, world.y, 0.f };
            m_selected = h;
            pushHistory();
            m_status = "Prefab örneği: " + path;
        } else m_status = "Prefab açılamadı: " + path;
        return;
    }

    // ── Tiled haritası ──────────────────────────────────────────────────
    if (ext == ".tmj") {
        std::string err;
        int n = TiledImporter::importTMJ(*m_editScene, path, &err);
        if (n > 0) {
            pushHistory();
            m_status = std::to_string(n) + " katman aktarıldı" +
                       (err.empty() ? "" : ("  (" + err + ")"));
        } else m_status = "Tiled aktarılamadı: " + err;
        return;
    }

    // ── Sahne dosyası → aç ──────────────────────────────────────────────
    // Her .json sahne değildir (project.json, oyun verisi): içeriğe bakılır.
    if (ext == ".json") {
        if (AssetPanel::isSceneFile(path)) requestOpenScene(path);
        else m_status = "Sahne dosyası değil: " + std::filesystem::path(path).filename().u8string() +
                        " (kod editöründe açmak için Proje panelinde çift tıklayın)";
        return;
    }

    // ── Ses → AudioSource'lu entity ─────────────────────────────────────
    if (AssetTypes::isAudio(ext)) {
        namespace fs = std::filesystem;
        Entity e = m_editScene->createEntity(fs::path(path).stem().string());
        Hierarchy::makeNameUnique(m_editScene->getRegistry(), e.getHandle());
        e.getComponent<TransformComponent>().position = { world.x, world.y, 0.f };
        auto& a = e.addComponent<AudioSourceComponent>();
        a.filePath = portableProjectPath(path, m_projectRoot);
        a.playOnStart = true;
        m_selected = e.getHandle();
        pushHistory();
        m_status = "AudioSource eklendi: " + path;
        return;
    }

    m_status = "Bu dosya türü viewport'a bırakılamaz: " + ext;
}

// Karo boyama: fırça basılı tuttukça boyar; çizgi ve dikdörtgen bırakınca,
// dolgu tıklayınca uygulanır. Bir sürükleme tek geri alma adımıdır.
void EditorApp::updateTilePainting(const glm::vec2& mouseWorld, bool erase) {
    auto& reg = m_editScene->getRegistry();
    auto* tm = reg.try_get<TilemapComponent>(m_selected);
    if (!tm) return;
    m_tileAt = tm->cellAt(Hierarchy::world(reg, m_selected).position, mouseWorld);

    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && m_viewportHovered) {
        m_tileDrag = true;
        m_tileFrom = m_tileAt;
    }
    if (!m_tileDrag) return;

    using Tool = TilePalettePanel::Tool;
    const bool released = !ImGui::IsMouseDown(ImGuiMouseButton_Left);
    bool apply = released;                                  // çizgi, dikdörtgen
    if (m_tiles.tool == Tool::Brush) apply = !released;     // basılı tuttukça
    if (m_tiles.tool == Tool::Fill) apply = !m_paintedThisDrag;   // tıklayınca bir kez
    if (apply) {
        const std::vector<Autotile::Cell> cells = tileToolCells(*tm);
        // Terrain fırçası: kenar ve köşe karoları kendiliğinden seçilir (Scene/Autotile).
        if (const Autotile::Terrain* terrain = m_tiles.activeTerrain(*tm)) {
            if (erase) Autotile::eraseCells(*tm, cells, *terrain);
            else Autotile::paintCells(*tm, cells, *terrain);
        } else {
            for (const Autotile::Cell& c : cells) tm->set(c.col, c.row, erase ? 0 : m_tiles.gid);
        }
        m_paintedThisDrag = true;
    }
    if (released) {
        m_tileDrag = false;
        if (m_paintedThisDrag) {
            m_paintedThisDrag = false;
            pushHistory();
        }
    }
}

// Aracın şu an etkileyeceği hücreler; önizleme ve uygulama aynı listeyi kullanır.
// Sürükleme yokken çizgi ve dikdörtgen imlecin hücresidir.
std::vector<Autotile::Cell> EditorApp::tileToolCells(const TilemapComponent& map) {
    using Tool = TilePalettePanel::Tool;
    const glm::ivec2 from = m_tileDrag ? m_tileFrom : m_tileAt;
    std::vector<Autotile::Cell> cells;
    const int b = std::max(1, m_tiles.brush), off = b / 2;
    auto stamp = [&](int c, int r) {
        for (int dr = 0; dr < b; ++dr)
            for (int dc = 0; dc < b; ++dc) cells.push_back({ c + dc - off, r + dr - off });
    };
    switch (m_tiles.tool) {
    case Tool::Brush:
        stamp(m_tileAt.x, m_tileAt.y);
        break;
    case Tool::Line:
        for (const Autotile::Cell& c : Autotile::lineCells(from.x, from.y, m_tileAt.x, m_tileAt.y))
            stamp(c.col, c.row);
        break;
    case Tool::Rect: {
        // Harita dışı kısmı atılır: dev sürükleme dev liste üretmesin.
        const int c0 = std::max(0, std::min(from.x, m_tileAt.x));
        const int c1 = std::min(map.width - 1, std::max(from.x, m_tileAt.x));
        const int r0 = std::max(0, std::min(from.y, m_tileAt.y));
        const int r1 = std::min(map.height - 1, std::max(from.y, m_tileAt.y));
        for (int r = r0; r <= r1; ++r)
            for (int c = c0; c <= c1; ++c) cells.push_back({ c, r });
        break;
    }
    case Tool::Fill:
        cells = Autotile::floodRegion(map, m_tileAt.x, m_tileAt.y, m_tiles.activeTerrain(map));
        break;
    }
    return cells;
}

// Boyama önizlemesi: etkilenecek hücreler (silerken kırmızı). Dikdörtgen tek
// çerçeve, dolgu yalnız imlecin hücresi olarak gösterilir (bölge büyük olabilir).
void EditorApp::drawTilePreview(ImDrawList* dl) {
    if (!m_tiles.paintMode || !(m_viewportHovered || m_tileDrag) || m_selected == entt::null) return;
    auto& reg = m_editScene->getRegistry();
    if (!reg.valid(m_selected)) return;
    const auto* tm = reg.try_get<TilemapComponent>(m_selected);
    if (!tm) return;

    const glm::vec2 origin = Hierarchy::world(reg, m_selected).position;
    const float cell = std::max(1.f, tm->cellSize);
    const ImGuiIO& io = ImGui::GetIO();
    const bool erase = m_tiles.eraser || io.KeyShift || m_tiles.gid == 0;
    const ImVec4 tone = erase ? ImVec4(0.86f, 0.30f, 0.26f, 1.f) : EditorTheme::pal().accent;
    const ImU32 fill = EditorTheme::U32(EditorTheme::alpha(tone, 0.22f));
    const ImU32 edge = EditorTheme::U32(EditorTheme::alpha(tone, 0.9f));
    // Hücre aralığı (uçlar dahil) ekranda.
    auto cells = [&](int c0, int r0, int c1, int r1, bool filled) {
        const glm::vec2 a = worldToScreen({ origin.x + c0 * cell, origin.y - r0 * cell });
        const glm::vec2 b = worldToScreen({ origin.x + (c1 + 1) * cell, origin.y - (r1 + 1) * cell });
        const ImVec2 mn(std::min(a.x, b.x), std::min(a.y, b.y)), mx(std::max(a.x, b.x), std::max(a.y, b.y));
        if (filled) dl->AddRectFilled(mn, mx, fill);
        dl->AddRect(mn, mx, edge, 0.f, 0, 1.5f);
    };

    using Tool = TilePalettePanel::Tool;
    const glm::ivec2 from = m_tileDrag ? m_tileFrom : m_tileAt;
    if (m_tiles.tool == Tool::Fill) {
        cells(m_tileAt.x, m_tileAt.y, m_tileAt.x, m_tileAt.y, true);
    } else if (m_tiles.tool == Tool::Rect) {
        cells(std::min(from.x, m_tileAt.x), std::min(from.y, m_tileAt.y),
              std::max(from.x, m_tileAt.x), std::max(from.y, m_tileAt.y), true);
    } else {
        for (const Autotile::Cell& c : tileToolCells(*tm)) cells(c.col, c.row, c.col, c.row, true);
    }
}

// Görsel doğrulama (_FOCUS=tiles-paint, _SELECT=<tilemap>): görünümü haritanın
// sol üst bölgesine alır ve karo setinin ilk terrain'iyle dikdörtgen sürükler.
// Kare 31'deki görüntü öncesini, 45 sonrasını gösterir.
void EditorApp::driveTilePaintCheck() {
    static const bool enabled = [] {
        const char* focus = std::getenv("MYENGINE_EDITOR_FOCUS");
        return focus && std::string(focus) == "tiles-paint";
    }();
    const int f = ImGui::GetFrameCount();
    if (!enabled || f < 30 || f > 40 || m_playing || !m_editScene || m_selected == entt::null) return;
    auto& reg = m_editScene->getRegistry();
    auto* tm = reg.valid(m_selected) ? reg.try_get<TilemapComponent>(m_selected) : nullptr;
    if (!tm) return;
    if (f == 30) {
        const Autotile::Tileset& set = Autotile::tilesetFor(tm->tilesetPath);
        m_tiles.terrain = set.terrains.empty() ? std::string() : set.terrains.front().name;
        m_tiles.paintMode = true;
        m_tiles.tool = TilePalettePanel::Tool::Rect;
        const glm::vec2 origin = Hierarchy::world(reg, m_selected).position;
        m_camPos = origin + glm::vec2(16.f, -10.f) * tm->cellSize;
        m_zoom = 1.f;
        return;
    }
    // Görünümün ortasında, sol üstten sağ alta.
    const float t = std::clamp((f - 32) / 6.f, 0.f, 1.f);
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(m_viewportTopLeft.x + m_viewportSize.x * (0.36f + 0.28f * t),
                        m_viewportTopLeft.y + m_viewportSize.y * (0.38f + 0.22f * t));
    if (f == 32) io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    if (f == 40) io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
}

void EditorApp::drawImportTilemapPopup() {
    if (m_openImportPopup) {
        ImGui::OpenPopup("Tiled Haritası İçe Aktar");
        m_openImportPopup = false;
    }
    ImVec2 cn = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(cn, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

    if (ImGui::BeginPopupModal("Tiled Haritası İçe Aktar", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("Tiled'da 'Tile Layer Format: CSV' ve JSON (.tmj) "
                           "olarak kaydedilmiş bir harita seçin. Tileset gömülü "
                           "ya da .tsj olabilir.");
        ImGui::SetNextItemWidth(360.f);
        ImGui::InputText("##tmjpath", m_importBuf, sizeof(m_importBuf));
        ImGui::Separator();

        if (ImGui::Button("İçe Aktar", ImVec2(120, 0))) {
            std::string err;
            int n = TiledImporter::importTMJ(*m_editScene, m_importBuf, &err);
            if (n > 0) {
                pushHistory();
                m_status = std::to_string(n) + " katman aktarıldı" +
                           (err.empty() ? "" : ("  (" + err + ")"));
                ImGui::CloseCurrentPopup();
            } else {
                m_status = "Tiled aktarılamadı: " + err;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("İptal", ImVec2(90, 0)))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}
