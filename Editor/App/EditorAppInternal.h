#pragma once
#include "Editor/App/EditorPreferences.h"
#include "Editor/Panels/CodeEditorPanel.h"
#include "Editor/Tools/ScriptBuilder.h"
#include <imgui.h>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  EditorApp'in dosyaları arasında paylaşılan küçük yardımcılar (Faz B10c).
//  Tanımları Editor/App/EditorApp.cpp'dedir (languageLabel: Project/Project.cpp).
// ══════════════════════════════════════════════════════════════════════════════
namespace EditorAppInternal {

// Oyun görünümü penceresi. Görünen ad kısadır ("Oyun"); ### sonrası kimliktir.
inline constexpr const char* kGameViewWindow = "Oyun###GameView";
// Arayüz fontunun mantıksal puntosu (Retina yoğunluğunu ImGui uygular).
inline constexpr float kUiFontSize = 15.f;

// Ayarlar > Çizim > "Şimdi yeniden başlat": editör kapanınca main yeniden açar.
extern bool g_restartRequested;
// Yüklenen arayüz fontunun yolu (kod fontlarına yedek olarak birleştirilir).
extern std::string s_uiFontPath;

bool sameFile(const std::filesystem::path& a, const std::filesystem::path& b);
bool isScriptSourceFile(const std::filesystem::path& p);
bool pathIsInside(const std::filesystem::path& child, const std::filesystem::path& parent);
// Proje içindeki yol köke göreli (taşınabilir) yazılır; dışarıdaysa olduğu gibi.
std::string portableProjectPath(const std::string& path, const std::string& projectRoot);
// Derleyicinin hataları → bir dosyanın satır işaretleri.
std::vector<CodeDiagnostic> diagnosticsForFile(const std::vector<ScriptBuilder::Diagnostic>& all,
                                               const std::filesystem::path& file);
// Menü ve açılır listelerde grup başlığı: küçük ve soluk.
void MenuSection(const char* label);
// Proje klasöründeki dosyalar (köke göreli; gizli klasörler ve derleme çıktısı hariç).
std::vector<std::string> projectFiles(const std::string& root,
                                      const std::function<bool(const std::string&)>& match);
// Dosya yoksa nullptr (ImGui eksik dosyada assert atardı).
ImFont* tryLoadFont(ImFontAtlas* atlas, const char* path, float size,
                    const ImFontConfig* cfg = nullptr, const ImWchar* ranges = nullptr);
// Aynı font dosyası atlasa bir kez eklenir.
ImFont* loadCachedFont(ImFontAtlas* atlas, const std::string& path, unsigned int face, float baseSize);
// Menülerde dilin adı ("en" → "İngilizce (en)").
std::string languageLabel(const std::string& code);

} // namespace EditorAppInternal
