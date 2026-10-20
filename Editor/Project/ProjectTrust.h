#pragma once
#include <filesystem>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  ProjectTrust — güvenilen projeler listesi (C2.12; ImGui'siz, test edilir)
//
//  Bir projenin C++ script'leri derlenip editörün içinde, kullanıcının
//  yetkisiyle çalışır. İnternetten indirilmiş bir proje açılır açılmaz kod
//  çalıştırmasın diye editör, listede olmayan bir projeyi açmadan önce sorar:
//  güvenilirse script'ler derlenir; kısıtlı modda sahneler ve dosyalar
//  incelenebilir ama hiçbir proje kodu derlenmez ya da yüklenmez.
//
//  Liste editör tercihlerinin yanında (trusted_projects.json) durur; proje
//  klasöründe değil, yani proje kendini güvenilir ilan edemez. Dosya ilk kez
//  oluşturulurken son açılan projeler güvenilir sayılır (bu sürümden önce
//  zaten açılıp derlenmişlerdi). Dosya yolu boşsa liste yalnız bellektedir
//  (MYENGINE_EDITOR_NO_PERSIST).
// ══════════════════════════════════════════════════════════════════════════════
class ProjectTrust {
public:
    // Listeyi okur. Dosya yoksa önceki projeler (migrate) güvenilir yazılır.
    void init(const std::filesystem::path& file, const std::vector<std::string>& migrate = {});

    bool trusted(const std::string& root) const;
    // Listeye ekler (ya da çıkarır) ve kaydeder.
    void trust(const std::string& root);
    void revoke(const std::string& root);
    const std::vector<std::string>& items() const { return m_items; }

    // Projede çalıştırılabilecek kod var mı: Scripts/ altında kaynak ya da
    // hazır derlenmiş modül (.myengine/build). Kodsuz proje sorulmadan açılır.
    static bool hasCode(const std::filesystem::path& root);
    // Karşılaştırma anahtarı: mutlak, kanonik yol (Windows'ta küçük harf).
    static std::string key(const std::string& root);

private:
    void save() const;

    std::filesystem::path    m_file;
    std::vector<std::string> m_items;
};
