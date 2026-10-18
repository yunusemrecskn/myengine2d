#include "Editor/Content/ScriptTemplates.h"
#include <cctype>
#include <fstream>
#include <regex>
#include <sstream>
#include <unordered_map>

namespace fs = std::filesystem;

namespace ScriptTemplates {

std::string className(const std::string& name) {
    static const std::unordered_map<std::string, char> turkish = {
        {"\xc3\xa7", 'c'}, {"\xc3\x87", 'C'},   // ç Ç
        {"\xc4\x9f", 'g'}, {"\xc4\x9e", 'G'},   // ğ Ğ
        {"\xc4\xb1", 'i'}, {"\xc4\xb0", 'I'},   // ı İ
        {"\xc3\xb6", 'o'}, {"\xc3\x96", 'O'},   // ö Ö
        {"\xc5\x9f", 's'}, {"\xc5\x9e", 'S'},   // ş Ş
        {"\xc3\xbc", 'u'}, {"\xc3\x9c", 'U'},   // ü Ü
    };
    // Sözcükler büyük harfle birleşir: "oyuncu kontrolü" → "OyuncuKontrolu".
    std::string out;
    bool startWord = true;
    for (std::size_t i = 0; i < name.size();) {
        char c = 0;
        if ((static_cast<unsigned char>(name[i]) & 0xE0u) == 0xC0u && i + 1 < name.size()) {
            const auto it = turkish.find(name.substr(i, 2));
            c = it != turkish.end() ? it->second : 0;
            i += 2;
        } else {
            c = name[i];
            ++i;
        }
        if (!c || !(std::isalnum(static_cast<unsigned char>(c)) || c == '_')) {
            startWord = true;
            continue;
        }
        out += startWord ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
        startWord = false;
    }
    if (out.empty()) out = "Yeni";
    if (std::isdigit(static_cast<unsigned char>(out.front()))) out.insert(out.begin(), 'S');
    static const std::string suffix = "Script";
    if (out.size() < suffix.size() || out.compare(out.size() - suffix.size(), suffix.size(), suffix) != 0)
        out += suffix;
    return out;
}

std::string registryName(const std::string& cls) {
    static const std::string suffix = "Script";
    if (cls.size() > suffix.size() && cls.compare(cls.size() - suffix.size(), suffix.size(), suffix) == 0)
        return cls.substr(0, cls.size() - suffix.size());
    return cls;
}

std::string source(const std::string& cls, const std::string& name) {
    std::ostringstream o;
    o << "#include <Engine.h>\n"
         "\n"
         "// ─────────────────────────────────────────────────────────────────────────\n"
         "//  " << cls << " — Inspector'daki Script listesinde \"" << name << "\" adıyla görünür.\n"
         "//\n"
         "//  Kaydettiğinde (Ctrl/⌘+S) motor bu dosyayı kendisi derler; derleme bitince\n"
         "//  yeni kod hemen çalışır. Hata olursa Konsol satırıyla gösterir, tıklayınca\n"
         "//  buraya gelir. Yazarken öneri listesi açılır (Ctrl+Boşluk her zaman açar).\n"
         "//  Birimler: konum ve hız piksel (px, px/sn), açı derece, süre saniye.\n"
         "// ─────────────────────────────────────────────────────────────────────────\n"
         "struct " << cls << " : Script {\n"
         "    // Değişkenler. properties() içinde bildirilenler Inspector'da her nesne\n"
         "    // için ayrı ayarlanır (kodu değiştirmeden).\n"
         "    float hiz = 200.f;   // px/sn\n"
         "\n"
         "    void properties(ScriptProperties& p) override {\n"
         "        p.add(\"hiz\", hiz, 0.f, 1000.f, \"Hareket hızı (px/sn)\");\n"
         "    }\n"
         "\n"
         "    // Sahne başlarken bir kez çalışır.\n"
         "    void onCreate() override {\n"
         "        // Bir şeye çarpınca:\n"
         "        // onCollision([this](Entity diger) {\n"
         "        //     if (inGroup(diger, \"dusman\")) destroy();\n"
         "        // });\n"
         "    }\n"
         "\n"
         "    // Her karede çalışır. dt: önceki kareden bu yana geçen süre (saniye).\n"
         "    void onUpdate(float dt) override {\n"
         "        (void)dt;\n"
         "        // Ok tuşları / A-D / oyun kolu ile yürüme (tuşlar: Ayarlar > Girdi):\n"
         "        //   translate({ axis(\"move_left\", \"move_right\") * hiz * dt, 0.f });\n"
         "        // Zıplama (Fizik Gövdesi gerekir):\n"
         "        //   if (action(\"jump\").pressed() && isOnFloor()) setVelocityY(420.f);\n"
         "        // Prefab'dan nesne üretme ve ses:\n"
         "        //   Entity mermi = spawn(\"prefabs/mermi.prefab.json\");\n"
         "        //   playSound(\"ses/ates.wav\");\n"
         "    }\n"
         "\n"
         "    // Nesne silinirken çalışır.\n"
         "    void onDestroy() override {}\n"
         "};\n"
         "\n"
         "// Bu satır script'i motora tanıtır (ikinci değer Inspector'daki ad).\n"
         "MYENGINE_REGISTER_SCRIPT(" << cls << ", \"" << name << "\");\n";
    return o.str();
}

fs::path create(const fs::path& projectRoot, const std::string& name, std::string& registryNameOut,
                std::string& error) {
    std::error_code ec;
    const fs::path dir = projectRoot / "Scripts";
    fs::create_directories(dir, ec);
    if (ec) {
        error = "Scripts klasörü oluşturulamadı: " + ec.message();
        return {};
    }
    const std::string base = className(name);
    for (int i = 1; i < 100; ++i) {
        std::string cls = base;
        if (i > 1) cls = registryName(base) + std::to_string(i) + "Script";
        const std::string reg = registryName(cls);
        const fs::path file = dir / (cls + ".cpp");
        if (fs::exists(file, ec) || !findSource(projectRoot, reg).empty()) continue;
        std::ofstream out(file, std::ios::binary);
        out << source(cls, reg);
        if (!out) {
            error = "Dosya yazılamadı: " + file.u8string();
            return {};
        }
        registryNameOut = reg;
        return file;
    }
    error = "Uygun bir dosya adı bulunamadı.";
    return {};
}

fs::path findSource(const fs::path& projectRoot, const std::string& name) {
    if (name.empty()) return {};
    std::error_code ec;
    const fs::path dir = projectRoot / "Scripts";
    if (!fs::is_directory(dir, ec)) return {};
    std::string escaped;
    for (char c : name) {
        if (std::string("\\^$.|?*+()[]{}").find(c) != std::string::npos) escaped += '\\';
        escaped += c;
    }
    const std::regex pattern("MYENGINE_REGISTER_SCRIPT\\s*\\(\\s*[A-Za-z_]\\w*\\s*,\\s*\"" + escaped + "\"\\s*\\)");
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        const fs::path p = it->path();
        const std::string ext = p.extension().string();
        if (!it->is_regular_file(ec) || (ext != ".cpp" && ext != ".cc" && ext != ".cxx")) continue;
        std::ifstream in(p, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (std::regex_search(text, pattern)) return p;
    }
    return {};
}

} // namespace ScriptTemplates
