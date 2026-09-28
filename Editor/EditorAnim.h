#pragma once
#include <imgui.h>

// ══════════════════════════════════════════════════════════════════════════════
//  EditorAnim — Immediate-mode arayüzde YUMUŞAK geçişler
//
//  ImGui her kareyi sıfırdan çizer ve widget'ların hafızası yoktur; bu yüzden
//  "üzerine gelince rengi yumuşakça değişsin" gibi bir geçiş kendiliğinden
//  olmaz. Burada her widget için ImGuiID anahtarlı küçük bir durum tutulur ve
//  değer hedefe ÜSTEL SÖNÜMLE yaklaştırılır.
//
//  Üstel sönüm seçilmesinin sebebi: sabit adımlı bir geçiş (v += 0.1f) kare
//  hızına göre farklı hızda akar — 144 Hz'de fırlar, 30 Hz'de sürünür.
//  1 - exp(-speed*dt) ise her kare hızında AYNI süreyi verir.
//
//      // Bir widget çizdikten hemen sonra:
//      const float h = EditorAnim::itemHover();          // 0 → 1 yumuşak
//      dl->AddRectFilled(mn, mx, mixU32(bg, hoverBg, h), 6.f);
//
//  Kullanılmayan durumlar birkaç saniye sonra otomatik atılır; sızıntı olmaz.
// ══════════════════════════════════════════════════════════════════════════════
namespace EditorAnim {

// EditorApp her karede bir kez çağırır (ImGui::NewFrame sonrası).
void newFrame();

// `id` için `target` değerine yumuşakça yaklaşan sayı. speed büyüdükçe hızlı;
// 14 ≈ 0.15 sn'lik hoş bir geçiş.
float approach(ImGuiID id, float target, float speed = 14.f);

// Son çizilen item'ın hover/basılı durumunun animasyonlu hâli (0..1).
// ImGui::InvisibleButton / Selectable gibi bir çağrının HEMEN ardından kullan.
float itemHover(float speed = 16.f);
float itemActive(float speed = 26.f);

// Verilen id için bir bayrağın (seçili, aktif ...) animasyonlu hâli.
float toggle(ImGuiID id, bool on, float speed = 16.f);

// 0..1 arası yumuşak giriş-çıkış eğrisi (doğrusal geçişten daha organik).
float smoothstep(float t);

// Sonsuz nabız — 0..1 arasında gider gelir (PLAY rozeti gibi durumlar için).
float pulse(float periodSeconds = 1.4f);

ImVec4 mix(const ImVec4& a, const ImVec4& b, float t);
ImU32  mixU32(ImU32 a, ImU32 b, float t);

// Kaç canlı animasyon durumu var (Profiler/hata ayıklama).
int activeCount();

}  // namespace EditorAnim
