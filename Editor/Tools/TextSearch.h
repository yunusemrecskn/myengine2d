#pragma once
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  TextSearch — editörün arama çekirdeği (C2.4; ImGui'siz, test edilir)
//
//  • findAll / replaceAll: kod editöründe Bul / Değiştir
//  • fuzzyScore: Hızlı Aç'ta dosya adı eşleştirme ("plyr" → "Player.cpp")
//  • listProjectFiles / searchFiles: Hızlı Aç dizini ve Dosyalarda Ara
// ══════════════════════════════════════════════════════════════════════════════
namespace TextSearch {

struct Match {
    std::size_t begin = 0;
    std::size_t length = 0;
    int line = 1;     // 1'den
    int column = 1;   // 1'den (bayt)
};
std::vector<Match> findAll(const std::string& text, const std::string& needle, bool matchCase,
                           bool wholeWord = false);
// İmleçten sonraki (forward) ya da önceki eşleşmenin sırası; yoksa -1 (başa/sona sarar).
int nearest(const std::vector<Match>& matches, std::size_t cursor, bool forward);
std::string replaceAll(const std::string& text, const std::string& needle, const std::string& replacement,
                       bool matchCase, bool wholeWord = false, int* count = nullptr);

// Menü aramalarının anahtarı: küçük harf, Türkçe harfler katlanır (ı İ → i,
// ş → s, ğ → g, ü → u, ö → o, ç → c). "isik" de "IŞIK" da "Işık"ı bulur.
std::string searchKey(const std::string& text);
// query (searchKey'den geçmiş olsun ya da olmasın) metinde geçiyor mu? Boş sorgu her şeyi bulur.
bool containsQuery(const std::string& text, const std::string& query);

// Sıralı harf eşleşmesi puanı; eşleşmezse < 0. Ardışık harfler, ad başı ve
// sözcük başları (büyük harf, '_', '/') ödüllenir; kısa yol hafifçe öne geçer.
int fuzzyScore(const std::string& query, const std::string& candidate);

// Projedeki dosyalar (köke göreli, '/' ayraçlı): gizli klasörler, .myengine,
// build ve export atlanır.
std::vector<std::string> listProjectFiles(const std::filesystem::path& root, std::size_t maxFiles = 20000);
// Aranan / başvurusu güncellenen metin dosyası mı (kod, sahne, shader, çeviri, belge)?
bool isTextFile(const std::filesystem::path& path);

struct FileHit {
    std::string path;      // köke göreli
    int         line = 1;
    int         column = 1;
    std::string snippet;   // satırın kendisi (kırpılmış)
};
// Metin dosyalarında (kod, sahne, shader, çeviri, belge) arar.
std::vector<FileHit> searchFiles(const std::filesystem::path& root, const std::string& needle, bool matchCase,
                                 std::size_t maxHits = 500);

} // namespace TextSearch
