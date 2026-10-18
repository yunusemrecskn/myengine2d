#include "Editor/Tools/CodeCompletion.h"
#include "Editor/Tools/ScriptBuilder.h"
#include "Platform/PlatformPaths.h"
#include "Core/FileUtil.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace fs = std::filesystem;

namespace CodeCompletion {
namespace {

Providers g_providers;

bool isIdentStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool isIdent(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::string trim(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// ── Başlık ayrıştırma ──────────────────────────────────────────────────────
struct Symbol {
    std::string name;
    std::string signature;
    std::string doc;
    bool        hasParams = false;
    Kind        kind = Kind::Method;
};

// Satırın süslü parantez dengesi (yorum ve dizgi dışı).
int braceDelta(const std::string& line) {
    int delta = 0;
    char quote = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quote) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
            continue;
        }
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') break;
        if (c == '"' || c == '\'') quote = c;
        else if (c == '{') ++delta;
        else if (c == '}') --delta;
    }
    return delta;
}

// "    bool isOnFloor(float probe = 4.f) const {" → isOnFloor, imza.
bool parseFunction(const std::string& rawLine, Symbol& out) {
    std::string line = rawLine;
    if (const size_t comment = line.find("//"); comment != std::string::npos) line.resize(comment);
    const size_t open = line.find('(');
    if (open == std::string::npos || open == 0) return false;
    size_t nameEnd = open;
    while (nameEnd > 0 && line[nameEnd - 1] == ' ') --nameEnd;
    size_t nameBegin = nameEnd;
    while (nameBegin > 0 && isIdent(line[nameBegin - 1])) --nameBegin;
    if (nameBegin == nameEnd) return false;
    const std::string name = line.substr(nameBegin, nameEnd - nameBegin);
    if (!std::islower(static_cast<unsigned char>(name[0])) || name == "operator") return false;
    std::string ret = trim(line.substr(0, nameBegin));
    if (ret.empty() || ret.find('=') != std::string::npos || ret.back() == ',' || ret.back() == '(' ||
        ret == "return" || ret == "else" || ret.find("using ") == 0 || ret.find('#') == 0)
        return false;
    // Dengeli parantez: std::function<void(Entity)> gibi iç içe olanlar dahil.
    int depth = 0;
    size_t close = std::string::npos;
    for (size_t i = open; i < line.size(); ++i) {
        if (line[i] == '(') ++depth;
        else if (line[i] == ')' && --depth == 0) { close = i; break; }
    }
    if (close == std::string::npos) return false;
    std::string params = trim(line.substr(open + 1, close - open - 1));
    const std::string after = trim(line.substr(close + 1));
    // Gösterimde gereksiz önekler atılır.
    for (const char* prefix : { "static ", "inline ", "virtual ", "constexpr ", "explicit " }) {
        const std::string p(prefix);
        while (ret.compare(0, p.size(), p) == 0) ret = trim(ret.substr(p.size()));
    }
    if (ret.compare(0, 8, "template") == 0) {
        const size_t gt = ret.find('>');
        if (gt != std::string::npos) ret = trim(ret.substr(gt + 1));
    }
    if (ret.empty()) return false;
    out.name = name;
    out.hasParams = !params.empty() && params != "void";
    out.signature = ret + " " + name + "(" + params + ")" + (after.rfind("const", 0) == 0 ? " const" : "");
    return true;
}

// "int frameCount = 1;   // açıklama" → üye değişken.
bool parseField(const std::string& rawLine, Symbol& out) {
    std::string line = rawLine;
    std::string tail;
    if (const size_t comment = line.find("//"); comment != std::string::npos) {
        tail = trim(line.substr(comment + 2));
        line.resize(comment);
    }
    line = trim(line);
    if (line.empty() || line.back() != ';' || line.find('(') != std::string::npos ||
        line.rfind("using", 0) == 0 || line.rfind("friend", 0) == 0 || line.rfind("static", 0) == 0)
        return false;
    line.pop_back();
    if (const size_t eq = line.find('='); eq != std::string::npos) line = trim(line.substr(0, eq));
    if (const size_t brace = line.find('{'); brace != std::string::npos) line = trim(line.substr(0, brace));
    size_t nameEnd = line.size();
    size_t nameBegin = nameEnd;
    while (nameBegin > 0 && isIdent(line[nameBegin - 1])) --nameBegin;
    if (nameBegin == nameEnd || nameBegin == 0) return false;
    const std::string type = trim(line.substr(0, nameBegin));
    if (type.empty() || type.find(',') != std::string::npos) return false;
    out.name = line.substr(nameBegin);
    out.signature = type + " " + out.name;
    out.kind = Kind::Value;
    if (out.doc.empty()) out.doc = tail;
    return true;
}

struct ScopeOptions {
    bool staticOnly = false;      // sınıfta yalnız statik üyeler (GameData::)
    bool defaultPrivate = false;  // class: public: görülene dek gizli
    bool fields = false;          // bileşenler: üye değişkenler de
};

// opener satırından başlayan kapsamın (struct/class/namespace) üyeleri.
std::vector<Symbol> parseScope(const std::vector<std::string>& lines, size_t openerLine,
                               const ScopeOptions& options) {
    std::vector<Symbol> out;
    int depth = 0;
    bool entered = false;
    bool visible = !options.defaultPrivate;
    std::string doc;
    for (size_t i = openerLine; i < lines.size(); ++i) {
        const std::string& line = lines[i];
        const std::string t = trim(line);
        if (entered && depth == 1) {
            if (t.rfind("//", 0) == 0) {
                const std::string text = trim(t.substr(2));
                if (text.find("\xe2\x94\x80") != std::string::npos ||   // ─ bölüm başlığı
                    text.find("\xe2\x95\x90") != std::string::npos)     // ═
                    doc.clear();
                else
                    doc += (doc.empty() ? "" : "\n") + text;
            } else if (t.empty()) {
                doc.clear();
            } else if (t == "public:") {
                visible = true;
                doc.clear();
            } else if (t == "private:" || t == "protected:") {
                visible = false;
                doc.clear();
            } else {
                Symbol s;
                s.doc = doc;
                if (visible && (!options.staticOnly || t.find("static ") != std::string::npos) &&
                    parseFunction(line, s)) {
                    out.push_back(std::move(s));
                } else if (visible && options.fields && parseField(line, s)) {
                    out.push_back(std::move(s));
                }
                doc.clear();
            }
        }
        const int delta = braceDelta(line);
        if (!entered && delta > 0) entered = true;
        depth += delta;
        if (entered && depth <= 0) break;
    }
    return out;
}

std::vector<std::string> enumValues(const std::vector<std::string>& lines, size_t openerLine) {
    std::vector<std::string> out;
    std::string body;
    int depth = 0;
    bool entered = false;
    for (size_t i = openerLine; i < lines.size(); ++i) {
        std::string line = lines[i];
        if (const size_t c = line.find("//"); c != std::string::npos) line.resize(c);
        for (char ch : line) {
            if (ch == '{') { ++depth; entered = true; continue; }
            if (ch == '}') { --depth; continue; }
            if (entered && depth == 1) body += ch;
        }
        body += ' ';
        if (entered && depth <= 0) break;
    }
    std::stringstream ss(body);
    std::string item;
    while (std::getline(ss, item, ',')) {
        item = trim(item.substr(0, item.find('=')));
        if (!item.empty() && isIdentStart(item[0])) out.push_back(item);
    }
    return out;
}

std::vector<std::string> readLines(const fs::path& file) {
    std::string text;
    std::vector<std::string> lines;
    if (!FileUtil::readFile(file, text)) return lines;
    std::stringstream ss(text);
    std::string line;
    while (std::getline(ss, line)) lines.push_back(line);
    return lines;
}

size_t findLine(const std::vector<std::string>& lines, const std::string& needle, size_t from = 0) {
    for (size_t i = from; i < lines.size(); ++i)
        if (lines[i].find(needle) != std::string::npos) return i;
    return std::string::npos;
}

// ── Dizin ──────────────────────────────────────────────────────────────────
struct Index {
    std::vector<Symbol> script;                                  // niteliksiz (Script üyeleri)
    std::map<std::string, std::vector<Symbol>> scopes;           // "GameData" → statikler
    std::map<std::string, std::vector<Symbol>> components;       // "TransformComponent" → alanlar
    std::vector<std::string> types;
};

fs::path findHeaderRoot() {
    std::vector<fs::path> roots;
    ScriptBuilder::Sdk sdk;
    std::string error;
    if (ScriptBuilder::loadSdk(sdk, error))
        for (const std::string& dir : sdk.includeDirs) roots.push_back(fs::u8path(dir));
    if (const fs::path data = PlatformPaths::engineDataDirectory(); !data.empty()) {
        roots.push_back(data / "Engine");                 // geliştirme: kaynak ağacı
        roots.push_back(data / "sdk" / "include" / "engine");   // paketlenmiş SDK
    }
    std::error_code ec;
    for (const fs::path& root : roots)
        if (fs::is_regular_file(root / "Gameplay" / "Script.h", ec)) return root;
    return {};
}

Symbol makeSymbol(const char* name, const char* signature, const char* doc, bool params) {
    Symbol s;
    s.name = name;
    s.signature = signature;
    s.doc = doc;
    s.hasParams = params;
    return s;
}

const Index& index() {
    static Index idx;
    static std::once_flag once;
    std::call_once(once, [] {
        const fs::path root = findHeaderRoot();
        if (root.empty()) return;
        auto addScope = [&](const char* header, const std::string& scope, const std::string& opener,
                            ScopeOptions options) {
            const std::vector<std::string> lines = readLines(root / header);
            const size_t at = findLine(lines, opener);
            if (at == std::string::npos) return;
            std::vector<Symbol> symbols = parseScope(lines, at, options);
            auto& target = scope.empty() ? idx.script : idx.scopes[scope];
            target.insert(target.end(), symbols.begin(), symbols.end());
        };
        addScope("Gameplay/Script.h", "", "struct Script : ", {});
        ScopeOptions statics; statics.staticOnly = true; statics.defaultPrivate = true;
        addScope("Scene/GameData.h", "GameData", "class GameData", statics);
        addScope("Platform/Input.h", "Input", "class MYENGINE_API Input", statics);
        addScope("Audio/AudioEngine.h", "AudioEngine", "class AudioEngine", statics);
        addScope("Runtime/SceneManager.h", "SceneManager", "class MYENGINE_API SceneManager", statics);
        addScope("Core/MathUtils.h", "Math", "namespace Math", {});
        addScope("Core/Random.h", "Random", "namespace Random", {});
        addScope("Core/Localization.h", "Localization", "namespace Localization", {});
        addScope("Physics/PhysicsQuery.h", "Physics", "namespace Physics", {});
        addScope("Physics/PhysicsHelpers.h", "Physics", "namespace Physics", {});
        addScope("Systems/UISystem.h", "UI", "namespace UI", {});
        // Sayımlar.
        {
            const std::vector<std::string> tween = readLines(root / "Core" / "Tween.h");
            if (const size_t at = findLine(tween, "enum class Ease"); at != std::string::npos)
                for (const std::string& v : enumValues(tween, at))
                    idx.scopes["Tween::Ease"].push_back(makeSymbol(v.c_str(), ("Tween::Ease::" + v).c_str(), "", false));
            const std::vector<std::string> comps = readLines(root / "Scene" / "Components" / "PhysicsComponents.h");
            if (const size_t ns = findLine(comps, "namespace CollisionLayer"); ns != std::string::npos)
                if (const size_t at = findLine(comps, "enum", ns); at != std::string::npos)
                    for (const std::string& v : enumValues(comps, at))
                        idx.scopes["CollisionLayer"].push_back(
                            makeSymbol(v.c_str(), ("CollisionLayer::" + v).c_str(), "Çarpışma katmanı biti", false));
        }
        for (auto& [scope, symbols] : idx.scopes)
            for (Symbol& s : symbols) s.kind = scope == "Tween::Ease" || scope == "CollisionLayer"
                                                   ? Kind::Value : Kind::Function;
        // Bileşenler: alanları ve yöntemleri (transform().position, get<SpriteComponent>().color).
        ScopeOptions fields; fields.fields = true;
        // Her bileşen alanı kendi başlığında (Scene/Components/*.h); klasör taranır.
        std::vector<fs::path> componentHeaders;
        {
            std::error_code dirEc;
            for (const auto& entry : fs::directory_iterator(root / "Scene" / "Components", dirEc))
                if (entry.path().extension() == ".h") componentHeaders.push_back(entry.path());
            std::sort(componentHeaders.begin(), componentHeaders.end());
        }
        for (const fs::path& header : componentHeaders) {
            const std::vector<std::string> lines = readLines(header);
            for (size_t i = 0; i < lines.size(); ++i) {
                const std::string t = trim(lines[i]);
                if (t.rfind("struct ", 0) != 0) continue;
                size_t b = 7, e = b;
                while (e < t.size() && isIdent(t[e])) ++e;
                const std::string name = t.substr(b, e - b);
                if (name.size() < 10 || name.compare(name.size() - 9, 9, "Component") != 0) continue;
                if (t.find(';') != std::string::npos && t.find('{') == std::string::npos) continue;   // ileri bildirim
                idx.components[name] = parseScope(lines, i, fields);
                idx.types.push_back(name);
            }
        }
        // ScriptBase'den gelenler.
        idx.script.push_back(makeSymbol("onCreate", "void onCreate() override", "Sahne başlarken bir kez çalışır.", false));
        idx.script.push_back(makeSymbol("onUpdate", "void onUpdate(float dt) override",
                                        "Her karede çalışır; dt önceki kareden bu yana geçen süre (saniye).", true));
        idx.script.push_back(makeSymbol("onDestroy", "void onDestroy() override", "Nesne silinirken çalışır.", false));
        idx.script.push_back(makeSymbol("properties", "void properties(ScriptProperties& p) override",
                                        "Inspector'da nesne başına ayarlanan değişkenler: p.add(\"hiz\", hiz, 0.f, 600.f);", true));
        for (Symbol& s : idx.script) s.kind = Kind::Method;
        Symbol entity = makeSymbol("entity", "entt::entity entity", "Bu script'in nesnesi (self() Entity olarak verir).", false);
        entity.kind = Kind::Value;
        idx.script.push_back(entity);
    });
    return idx;
}

const std::vector<std::string>& keywords() {
    static const std::vector<std::string> list = {
        "auto", "bool", "break", "case", "class", "const", "constexpr", "continue", "default",
        "delete", "do", "double", "else", "enum", "false", "float", "for", "if", "int", "nullptr",
        "override", "private", "public", "return", "static", "std::string", "std::vector", "struct",
        "switch", "this", "true", "unsigned", "void", "while", "glm::vec2", "glm::vec4", "Entity",
        "Script", "TimerHandle", "MYENGINE_REGISTER_SCRIPT",
    };
    return list;
}

// Puan: büyük/küçük harf duyarlı önek 0, duyarsız önek 1, içerir 2; eşleşmezse -1.
int matchScore(const std::string& label, const std::string& prefix, const std::string& lowerPrefix) {
    if (prefix.empty()) return 0;
    if (label.compare(0, prefix.size(), prefix) == 0) return 0;
    const std::string l = lower(label);
    if (l.compare(0, lowerPrefix.size(), lowerPrefix) == 0) return 1;
    if (lowerPrefix.size() >= 2 && l.find(lowerPrefix) != std::string::npos) return 2;
    return -1;
}

int kindRank(Kind k) {
    switch (k) {
    case Kind::Method: case Kind::Function: case Kind::Value: case Kind::File: return 0;
    case Kind::Scope: case Kind::Type: return 1;
    case Kind::Word: return 2;
    case Kind::Keyword: return 3;
    }
    return 4;
}

// Fonksiyon önerisi: parantezleri de yazar (imleç parantezin içinde).
Item functionItem(const Symbol& s, bool parenFollows) {
    Item it;
    it.label = s.name;
    it.detail = s.signature;
    it.doc = s.doc;
    it.kind = s.kind;
    if (s.kind == Kind::Value || parenFollows) {
        it.insert = s.name;
    } else {
        it.insert = s.name + "()";
        it.cursorBack = s.hasParams ? 1 : 0;
    }
    return it;
}

// Tırnak içindeki değer için sağlayıcı: çağrının adına göre.
std::function<std::vector<std::string>()> providerFor(const std::string& call, Kind& kind) {
    static const std::set<std::string> actionCalls = { "action", "axis", "isActionHeld", "isActionPressed",
                                                       "isActionReleased", "actionStrength", "vector" };
    static const std::set<std::string> audioCalls = { "playSound", "playMusic" };
    static const std::set<std::string> prefabCalls = { "spawn", "instantiatePrefab" };
    static const std::set<std::string> sceneCalls = { "loadScene", "pushScene", "pushSceneFile" };
    static const std::set<std::string> entityCalls = {
        "find", "findAll", "findChild", "buttonPressed", "onClick", "uiValue", "setUIValue", "setUIText",
        "showUI", "hideUI", "focusUI", "overlaps", "findByTag", "findAllByTag" };
    static const std::set<std::string> groupCalls = { "addToGroup", "removeFromGroup", "inGroup",
                                                      "findInGroup", "findAllInGroup", "forEachInGroup",
                                                      "isInGroup", "findFirstInGroup" };
    kind = Kind::Value;
    if (actionCalls.count(call)) return g_providers.actions;
    if (audioCalls.count(call)) { kind = Kind::File; return g_providers.audioFiles; }
    if (prefabCalls.count(call)) { kind = Kind::File; return g_providers.prefabFiles; }
    if (sceneCalls.count(call)) { kind = Kind::File; return g_providers.sceneFiles; }
    if (entityCalls.count(call)) return g_providers.entityNames;
    if (groupCalls.count(call)) return g_providers.groupNames;
    if (call == "playAnimation" || call == "isAnimationPlaying") return g_providers.animationNames;
    return {};
}

} // namespace

void setProviders(Providers providers) { g_providers = std::move(providers); }

std::size_t scriptMemberCount() { return index().script.size(); }

bool suggest(const std::string& text, std::size_t cursor, bool explicitRequest,
             std::size_t& replaceStart, std::vector<Item>& out) {
    out.clear();
    cursor = std::min(cursor, text.size());
    size_t lineStart = cursor;
    while (lineStart > 0 && text[lineStart - 1] != '\n') --lineStart;

    // Satırın imlece kadarki kısmı: dizgi ve yorum durumu.
    bool inString = false;
    size_t stringStart = 0;
    for (size_t i = lineStart; i < cursor; ++i) {
        const char c = text[i];
        if (inString) {
            if (c == '\\') { ++i; continue; }
            if (c == '"') inString = false;
            continue;
        }
        if (c == '/' && i + 1 < cursor && text[i + 1] == '/') return false;   // yorum
        if (c == '"') { inString = true; stringStart = i + 1; }
    }

    if (inString) {
        // Çağrının adı: tırnaktan geriye "(" ya da ", " — iç içe parantez sayılır.
        size_t p = stringStart - 1;   // tırnak
        int depth = 0;
        size_t open = std::string::npos;
        while (p > lineStart) {
            --p;
            const char c = text[p];
            if (c == ')') ++depth;
            else if (c == '(') {
                if (depth == 0) { open = p; break; }
                --depth;
            } else if (c == ';' || c == '{' || c == '}') break;
        }
        if (open == std::string::npos) return false;
        size_t nameEnd = open;
        while (nameEnd > lineStart && text[nameEnd - 1] == ' ') --nameEnd;
        size_t nameBegin = nameEnd;
        while (nameBegin > lineStart && isIdent(text[nameBegin - 1])) --nameBegin;
        Kind kind = Kind::Value;
        const auto provider = providerFor(text.substr(nameBegin, nameEnd - nameBegin), kind);
        if (!provider) return false;
        const std::string prefix = text.substr(stringStart, cursor - stringStart);
        const std::string lowerPrefix = lower(prefix);
        std::vector<std::pair<int, std::string>> matches;
        for (const std::string& value : provider()) {
            const int score = matchScore(value, prefix, lowerPrefix);
            if (score >= 0 && value != prefix) matches.push_back({ score, value });
        }
        std::stable_sort(matches.begin(), matches.end());
        for (const auto& [score, value] : matches) {
            Item it;
            it.label = value;
            it.insert = value;
            it.kind = kind;
            it.detail = kind == Kind::File ? "dosya" : "ad";
            out.push_back(std::move(it));
            if (out.size() >= 60) break;
        }
        replaceStart = stringStart;
        return !out.empty();
    }

    size_t wordStart = cursor;
    while (wordStart > lineStart && isIdent(text[wordStart - 1])) --wordStart;
    const std::string prefix = text.substr(wordStart, cursor - wordStart);
    if (!prefix.empty() && std::isdigit(static_cast<unsigned char>(prefix[0]))) return false;
    replaceStart = wordStart;
    const bool parenFollows = cursor < text.size() && text[cursor] == '(';
    const std::string lowerPrefix = lower(prefix);
    const Index& idx = index();

    struct Ranked { int score; int rank; Item item; };
    std::vector<Ranked> ranked;
    std::unordered_set<std::string> seen;
    auto add = [&](Item item) {
        if (item.label == prefix && item.kind == Kind::Word) return;
        const int score = matchScore(item.label, prefix, lowerPrefix);
        if (score < 0 || !seen.insert(item.label).second) return;
        ranked.push_back({ score, kindRank(item.kind), std::move(item) });
    };
    // Aşırı yüklemeler tek satır: ilk imza, belgesi olan ilk açıklama.
    auto addSymbols = [&](const std::vector<Symbol>& symbols) {
        std::map<std::string, std::vector<const Symbol*>> byName;
        std::vector<std::string> order;
        for (const Symbol& s : symbols) {
            if (byName[s.name].empty()) order.push_back(s.name);
            byName[s.name].push_back(&s);
        }
        for (const std::string& name : order) {
            const auto& list = byName[name];
            Item it = functionItem(*list.front(), parenFollows);
            for (const Symbol* s : list) if (it.doc.empty()) it.doc = s->doc;
            if (list.size() > 1) {
                bool anyParams = false;
                for (const Symbol* s : list) anyParams = anyParams || s->hasParams;
                if (anyParams && !parenFollows && it.kind != Kind::Value) it.cursorBack = 1;
                for (size_t k = 1; k < list.size() && k < 4; ++k) it.detail += "\n" + list[k]->signature;
            }
            add(std::move(it));
        }
    };

    // Nitelikli ad: "GameData::get", "Tween::Ease::Out".
    std::string qualifier;
    {
        size_t q = wordStart;
        while (q >= lineStart + 2 && text[q - 1] == ':' && text[q - 2] == ':') {
            size_t b = q - 2;
            while (b > lineStart && isIdent(text[b - 1])) --b;
            if (b == q - 2) break;
            qualifier = text.substr(b, q - 2 - b) + (qualifier.empty() ? "" : "::" + qualifier);
            q = b;
        }
    }
    if (!qualifier.empty()) {
        const auto it = idx.scopes.find(qualifier);
        if (it == idx.scopes.end()) return false;
        addSymbols(it->second);
    } else if (wordStart > lineStart && (text[wordStart - 1] == '.' ||
               (wordStart > lineStart + 1 && text[wordStart - 1] == '>' && text[wordStart - 2] == '-'))) {
        // Üye erişimi: bileşen türü bilinen ifadeler (transform()., get<SpriteComponent>()->).
        const size_t dot = text[wordStart - 1] == '.' ? wordStart - 1 : wordStart - 2;
        const std::string before = text.substr(lineStart, dot - lineStart);
        std::string type;
        static const std::pair<const char*, const char*> accessors[] = {
            { "transform()", "TransformComponent" }, { "sprite()", "SpriteComponent" },
            { "body()", "RigidBodyComponent" }, { "character()", "CharacterBodyComponent" },
        };
        for (const auto& [call, comp] : accessors) {
            const std::string c(call);
            if (before.size() >= c.size() && before.compare(before.size() - c.size(), c.size(), c) == 0) type = comp;
        }
        if (type.empty() && !before.empty() && before.back() == ')') {
            // get<X>() / tryGet<X>() / add<X>() / getComponent<X>()
            const size_t lt = before.rfind('<');
            const size_t gt = before.rfind('>');
            if (lt != std::string::npos && gt != std::string::npos && gt > lt) type = trim(before.substr(lt + 1, gt - lt - 1));
        }
        if (const auto it = idx.components.find(type); it != idx.components.end()) {
            addSymbols(it->second);
        } else {
            // Bilinmeyen tür: belgedeki adlar.
            if (!explicitRequest && prefix.size() < 2) return false;
        }
    } else {
        if (!explicitRequest && prefix.size() < 2) return false;
        addSymbols(idx.script);
        for (const char* scope : { "GameData", "Input", "AudioEngine", "SceneManager", "Math", "Random",
                                   "Localization", "Physics", "Tween", "CollisionLayer", "UI" }) {
            Item it;
            it.label = scope;
            it.insert = scope;
            it.kind = Kind::Scope;
            it.detail = "kapsam — ardından :: yazın";
            add(std::move(it));
        }
        for (const std::string& type : idx.types) {
            Item it;
            it.label = type;
            it.insert = type;
            it.kind = Kind::Type;
            it.detail = "bileşen";
            add(std::move(it));
        }
        for (const std::string& k : keywords()) {
            Item it;
            it.label = k;
            it.insert = k;
            it.kind = Kind::Keyword;
            add(std::move(it));
        }
    }

    // Belgedeki adlar (değişkenler, kendi yöntemlerin).
    if (qualifier.empty()) {
        size_t i = 0;
        int collected = 0;
        while (i < text.size() && collected < 4000) {
            if (isIdentStart(text[i]) && (i == 0 || !isIdent(text[i - 1]))) {
                size_t e = i;
                while (e < text.size() && isIdent(text[e])) ++e;
                if (e - i >= 3 && !(i == wordStart && e == cursor)) {
                    Item it;
                    it.label = text.substr(i, e - i);
                    it.insert = it.label;
                    it.kind = Kind::Word;
                    add(std::move(it));
                    ++collected;
                }
                i = e;
            } else {
                ++i;
            }
        }
    }

    std::stable_sort(ranked.begin(), ranked.end(), [](const Ranked& a, const Ranked& b) {
        if (a.score != b.score) return a.score < b.score;
        if (a.rank != b.rank) return a.rank < b.rank;
        return a.item.label < b.item.label;
    });
    for (Ranked& r : ranked) {
        out.push_back(std::move(r.item));
        if (out.size() >= 60) break;
    }
    return !out.empty();
}

} // namespace CodeCompletion
