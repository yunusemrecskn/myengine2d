#pragma once

#include <filesystem>
#include <optional>
#include <string>

// Küçük, bağımlılıksız yerel dosya seçici. macOS ve Windows'ta sistemin
// kendi panelini kullanır; desteklenmeyen platformlarda nullopt döner ve
// çağıran uygulama metin-yolu yedeğini gösterebilir. Silme de sistemin
// Çöp Sepeti'ne gider (geri alınabilir).
namespace NativeFileDialog {

std::optional<std::filesystem::path> chooseFolder(
    const std::string& title,
    const std::filesystem::path& initialDirectory = {});

std::optional<std::filesystem::path> chooseFile(
    const std::string& title,
    const std::filesystem::path& initialDirectory = {});

// Dosyayı ya da klasörü Çöp Sepeti'ne (Geri Dönüşüm Kutusu) taşır. Çöp
// Sepeti olmayan platformda hiçbir şey silmez, false döner.
bool moveToTrash(const std::filesystem::path& path, std::string* error = nullptr);

} // namespace NativeFileDialog
