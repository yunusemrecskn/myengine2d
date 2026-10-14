#pragma once
#include <filesystem>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  ScriptTemplates — yeni C++ script dosyası ve kayıtlı script'in kaynağı
//
//  Proje panelindeki "Yeni > Script" ve Inspector'daki "Yeni script" aynı
//  şablonu kullanır. Dosya Scripts/ altına yazılır; motor kaydedince kendisi
//  derler ve script Inspector listesine gelir.
// ══════════════════════════════════════════════════════════════════════════════
namespace ScriptTemplates {

// "oyuncu kontrolü" → "OyuncuKontroluScript" (C++ sınıf adı; Türkçe harfler
// sadeleşir, sondaki "Script" yoksa eklenir).
std::string className(const std::string& name);
// "OyuncuKontroluScript" → "OyuncuKontrolu" (Inspector'daki ad).
std::string registryName(const std::string& className);
// Şablonun metni.
std::string source(const std::string& className, const std::string& registryName);

// Scripts/<Sınıf>.cpp oluşturur (ad doluysa numara eklenir). registryName ve
// dosya yolu döner; başarısızsa boş yol ve error.
std::filesystem::path create(const std::filesystem::path& projectRoot, const std::string& name,
                             std::string& registryNameOut, std::string& error);

// Kayıtlı adın kaynak dosyası (Scripts/ içinde MYENGINE_REGISTER_SCRIPT(…, "ad")).
// Bulunamazsa boş.
std::filesystem::path findSource(const std::filesystem::path& projectRoot,
                                 const std::string& registryName);

} // namespace ScriptTemplates
