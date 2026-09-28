#pragma once

#include <filesystem>
#include <optional>
#include <string>

// Küçük, bağımlılıksız yerel dosya seçici. macOS ve Windows'ta sistemin
// kendi panelini kullanır; desteklenmeyen platformlarda nullopt döner ve
// çağıran uygulama metin-yolu yedeğini gösterebilir.
namespace NativeFileDialog {

std::optional<std::filesystem::path> chooseFolder(
    const std::string& title,
    const std::filesystem::path& initialDirectory = {});

std::optional<std::filesystem::path> chooseFile(
    const std::string& title,
    const std::filesystem::path& initialDirectory = {});

} // namespace NativeFileDialog
