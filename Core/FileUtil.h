#pragma once
#include <filesystem>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  FileUtil — küçük dosya yardımcıları
//
//  writeFileAtomically: önce yanına geçici dosya yazar, sonra tek adımda yerine
//  koyar. Yazma yarıda kalırsa (disk dolu, uygulama kapandı) eski dosya
//  bozulmadan durur. Windows'ta rename var olan dosyanın üstüne yazmadığı için
//  MoveFileEx(REPLACE_EXISTING) kullanılır.
// ══════════════════════════════════════════════════════════════════════════════
namespace FileUtil {

bool readFile(const std::filesystem::path& path, std::string& out);

// Başarısızsa false; error (verilirse) kısa bir açıklama alır.
bool writeFileAtomically(const std::filesystem::path& path, const std::string& contents,
                         std::string* error = nullptr);

// child, parent'ın kendisi ya da içinde mi? (Sözcüksel; ".." çıkışı içeride sayılmaz.)
bool isInside(const std::filesystem::path& child, const std::filesystem::path& parent);

} // namespace FileUtil
