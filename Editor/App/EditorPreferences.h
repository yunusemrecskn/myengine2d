#pragma once
#include "Editor/UI/CodeTheme.h"
#include "Editor/UI/EditorTheme.h"
#include <filesystem>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  Editörün kullanıcı tercihleri (son proje, tema, paneller, kod fontu,
//  güncelleme denetimi): SDL'nin tercih klasöründe editor_state.json.
//  MYENGINE_EDITOR_NO_PERSIST tanımlıysa (görsel doğrulama) hiç okunmaz/yazılmaz.
// ══════════════════════════════════════════════════════════════════════════════
namespace EditorAppInternal {

// Varsayılan dock yerleşimi değiştiğinde artırılır. Kayıtlı sürüm daha eskiyse
// kullanıcının eski imgui.ini düzeni bir kez yeni varsayılanla değiştirilir;
// aksi halde eski düzen yeni yerleşimi hep ezerdi.
inline constexpr int kLayoutVersion = 3;

struct EditorPreferences {
    int layoutVersion = 0;
    std::string projectRoot;
    std::string scenePath;
    int theme = static_cast<int>(EditorTheme::Id::Grafit);
    bool gradient = true;
    bool showConsole = true;
    bool showProfiler = false;
    bool showTiles = false;
    bool showHistory = false;
    bool showAnimTree = false;
    // Sahne görünümü (C2.7): ızgara, kenetleme, cetvel ve hizalama.
    bool  snap = false;
    float snapMove = 16.f;
    float snapAngle = 15.f;
    bool  showGrid = true;
    bool  showRulers = true;
    bool  snapObjects = true;
    bool showCode = false;
    bool showGameView = true;
    // Kod editörü görünümü. Font ADIYLA saklanır (indeks değil): kullanıcı
    // fontu kaldırırsa ya da projeyi başka makineye taşırsa liste kayar,
    // ad ise anlamını korur.
    int         codeTheme = static_cast<int>(CodeTheme::Id::OneDark);
    std::string codeFontName;
    float       codeFontSize = 14.f;
    // Güncelleme denetimi
    bool        checkUpdates = true;
    std::string renderer = "auto";        // editörün çizim arka ucu (Ayarlar > Çizim)
    long long   lastUpdateCheck = 0;      // Unix saniyesi
    std::string knownVersion, knownPage;  // bilinen en yeni sürüm (çevrimdışı da göster)
};

// Boş yol: kalıcılık kapalı (MYENGINE_EDITOR_NO_PERSIST).
std::filesystem::path editorPreferencesPath();
bool loadEditorPreferences(EditorPreferences& preferences);
void saveEditorPreferences(const EditorPreferences& preferences);

} // namespace EditorAppInternal
