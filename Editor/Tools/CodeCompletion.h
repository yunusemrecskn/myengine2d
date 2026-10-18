#pragma once
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  CodeCompletion — kod editörünün öneri listesi
//
//  Öneriler motorun kendi başlıklarından okunur (script SDK'sı): Script'in
//  bütün yöntemleri imzası ve açıklama yorumuyla, GameData:: / Input:: /
//  Math:: / Random:: / AudioEngine:: / SceneManager:: / Physics:: kapsamları,
//  Tween::Ease:: gibi sayımlar. Böylece liste API ile hep aynıdır. Bunlara
//  belgedeki adlar ve C++ anahtar sözcükleri eklenir.
//
//  Tırnak içinde bağlama göre öneri: action("…") girdi eylemleri,
//  playSound("…") ses dosyaları, spawn("…") prefab'lar, loadScene("…")
//  sahneler, find("…") nesne adları, inGroup(…, "…") gruplar.
// ══════════════════════════════════════════════════════════════════════════════
namespace CodeCompletion {

enum class Kind { Method, Function, Scope, Keyword, Type, Word, Value, File };

struct Item {
    std::string label;      // listede görünen
    std::string insert;     // yazılacak metin
    std::string detail;     // imza ya da tür ("float velocity() const")
    std::string doc;        // açıklama (başlıktaki yorum)
    Kind        kind = Kind::Word;
    int         cursorBack = 0;   // eklemeden sonra imleç kaç bayt geri gelir ("()" içine)
};

// Bağlamdaki adlar (editör verir; boş bırakılabilir).
struct Providers {
    std::function<std::vector<std::string>()> actions;      // girdi eylemleri
    std::function<std::vector<std::string>()> audioFiles;   // proje köküne göreli
    std::function<std::vector<std::string>()> prefabFiles;
    std::function<std::vector<std::string>()> sceneFiles;
    std::function<std::vector<std::string>()> entityNames;  // açık sahnedeki nesneler
    std::function<std::vector<std::string>()> groupNames;
    std::function<std::vector<std::string>()> animationNames;
};
void setProviders(Providers providers);

// Öneriler. explicitRequest: Ctrl+Boşluk (kelime boşken de liste açılır).
// replaceStart: kabul edilince [replaceStart, cursor) aralığı insert ile değişir.
// Öneri yoksa false.
bool suggest(const std::string& text, std::size_t cursor, bool explicitRequest,
             std::size_t& replaceStart, std::vector<Item>& out);

// Testler için: başlık metninden çıkarılan sembol sayısı (Script üyeleri).
std::size_t scriptMemberCount();

} // namespace CodeCompletion
