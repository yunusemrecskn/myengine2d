// ScriptBuilder testi: SDK tanımı, kaynak bulma ve (script host
// platformlarında) gerçek derleme — artımlı derleme, başlık bağımlılığı,
// hata satırlarının proje köküne göre yazılması.
#include "Editor/ScriptBuilder.h"
#include "Core/FileUtil.h"
#include "Scene/ProjectSettings.h"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {
int passes = 0, failures = 0;
#define CHECK(c, label) do { if (c) { ++passes; std::printf("  [PASS] %s\n", label); } \
    else { ++failures; std::printf("  [FAIL] %s (line %d)\n", label, __LINE__); } } while (0)

void writeFile(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

// Dosya zamanları saniye altı çözünürlükte olsa da bazı dosya sistemlerinde
// kaba olabilir: değişikliğin "daha yeni" sayılması için kısa bekleme.
void touchLater(const fs::path& path, const std::string& text) {
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    writeFile(path, text);
}
} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::puts("=== Script builder tests ===");

    std::puts("\n[1] SDK tanımı");
    {
        ScriptBuilder::Sdk sdk;
        std::string error;
        // Platformun mutlak yolu (Windows'ta sürücü harfiyle).
        const fs::path base = fs::temp_directory_path() / "sdk";
        const fs::path absGlm = fs::temp_directory_path() / "abs" / "glm";
        const bool ok = ScriptBuilder::parseSdk(
            "# yorum\nversion 3.14.0\nstd c++17\ntarget 13.0\narch arm64\narch x86_64\n"
            "include include\nsystem " + absGlm.string() + "\ndefine A=1\ndefine B\noption \nlink -lfoo\n",
            base, sdk, error);
        CHECK(ok && sdk.version == "3.14.0" && sdk.deploymentTarget == "13.0" &&
              sdk.archs.size() == 2 && sdk.defines.size() == 2 && sdk.options.empty() &&
              sdk.linkOptions.size() == 1,
              "SDK satırları okunur, boş değerler atlanır");
        CHECK(ok && fs::path(sdk.includeDirs.at(0)) == (base / "include").lexically_normal() &&
              fs::path(sdk.systemDirs.at(0)) == absGlm.lexically_normal(),
              "göreli başlık klasörü SDK dosyasına göre çözülür");
        CHECK(!ScriptBuilder::parseSdk("include x\nbilinmeyen 1\n", "/", sdk, error) &&
              error.find("bilinmeyen") != std::string::npos,
              "bilinmeyen anahtar hata verir");
        CHECK(!ScriptBuilder::parseSdk("version 1\n", "/", sdk, error),
              "başlık klasörü olmayan SDK reddedilir");
    }

    const fs::path root = fs::temp_directory_path() / "myengine_script_builder_test";
    fs::remove_all(root);

    std::puts("\n[2] Kaynaklar");
    {
        writeFile(root / "Scripts" / "A.cpp", "");
        writeFile(root / "Scripts" / "alt" / "B.cpp", "");
        writeFile(root / "Scripts" / "C.h", "");
        writeFile(root / "Scripts" / ".gizli" / "D.cpp", "");
        const auto sources = ScriptBuilder::findSources(root);
        CHECK(sources.size() == 2 && sources[0].filename() == "A.cpp" &&
              sources[1].filename() == "B.cpp",
              "Scripts/ altındaki .cpp'ler bulunur, gizli klasörler atlanır");
        CHECK(ScriptBuilder::defaultModulePath(root, ScriptBuilder::Config::Debug).parent_path() ==
              root / ".myengine" / "build" / "debug",
              "modül projenin .myengine/build klasörüne yazılır");
        fs::remove_all(root);
    }

    std::puts("\n[3] Derleme");
    if (!ScriptBuilder::supported()) {
        std::puts("  (bu platformda script modülü yok — atlandı)");
    } else {
        ScriptBuilder::Toolchain tool;
        std::string error;
        if (!ScriptBuilder::findToolchain(tool, error)) {
            std::printf("  (derleyici yok — atlandı: %s)\n", error.c_str());
        } else {
            const std::string header = "#pragma once\ninline int carp(int x) { return x * 2; }\n";
            writeFile(root / "Scripts" / "Yardimci.h", header);
            writeFile(root / "Scripts" / "Oyuncu.cpp",
                      "#include <Engine.h>\n#include \"Yardimci.h\"\n"
                      "struct Oyuncu : Script {\n"
                      "    int deger = carp(21);\n"
                      "    void onUpdate(float) override { translate({ 1.f, 0.f }); }\n"
                      "};\nMYENGINE_REGISTER_SCRIPT(Oyuncu, \"Oyuncu\");\n");
            writeFile(root / "Scripts" / "Dusman.cpp",
                      "#include <Engine.h>\nstruct Dusman : Script {};\n"
                      "MYENGINE_REGISTER_SCRIPT(Dusman, \"Dusman\");\n");

            ScriptBuilder::Request request;
            request.projectRoot = root;
            std::vector<std::string> lines;
            auto sink = [&lines](const std::string& l) { lines.push_back(l); };
            ScriptBuilder::Result first = ScriptBuilder::build(request, sink);
            if (!first.ok)
                for (const std::string& l : lines) std::printf("    | %s\n", l.c_str());
            CHECK(first.ok && first.compiled == 2 && first.linked &&
                  fs::is_regular_file(first.module),
                  "iki script derlenir ve modül bağlanır");
            CHECK(ScriptBuilder::upToDate(request), "değişiklik yokken modül güncel sayılır");
            CHECK(ScriptBuilder::moduleCompatible(first.module) &&
                  ScriptBuilder::moduleEngineVersion(first.module) == ProjectSettings::engineVersion(),
                  "modül derlendiği motor sürümüyle damgalanır");
            {
                // Başka motor sürümünün modülü: yüklenmez, yeniden derlenir.
                writeFile(first.module.parent_path() / "engine.txt", "0.0.1\n");
                CHECK(!ScriptBuilder::moduleCompatible(first.module) && !ScriptBuilder::upToDate(request),
                      "başka motor sürümünün modülü uyumsuz sayılır");
                ScriptBuilder::writeModuleEngineVersion(first.module);
            }

            const ScriptBuilder::Result second = ScriptBuilder::build(request);
            CHECK(second.ok && second.compiled == 0 && !second.linked,
                  "ikinci derleme hiçbir şey derlemez");

            touchLater(root / "Scripts" / "Yardimci.h",
                       "#pragma once\ninline int carp(int x) { return x * 3; }\n");
            CHECK(!ScriptBuilder::upToDate(request), "başlık değişince modül güncel değil");
            const ScriptBuilder::Result third = ScriptBuilder::build(request);
            CHECK(third.ok && third.compiled == 1 && third.linked,
                  "yalnız başlığı include eden dosya yeniden derlenir");

            fs::remove(root / "Scripts" / "Dusman.cpp");
            const ScriptBuilder::Result fourth = ScriptBuilder::build(request);
            CHECK(fourth.ok && fourth.compiled == 0 && fourth.linked &&
                  !fs::exists(root / ".myengine" / "build" / "debug" / "obj" / "Dusman.cpp.o"),
                  "silinen script'in nesnesi atılır, modül yeniden bağlanır");

            touchLater(root / "Scripts" / "Oyuncu.cpp",
                       "#include <Engine.h>\nstruct Oyuncu : Script {\n"
                       "    void onUpdate(float) override { tanimsiz = 1; }\n};\n");
            lines.clear();
            const ScriptBuilder::Result broken = ScriptBuilder::build(request, sink);
            bool relative = false;
            for (const std::string& l : lines)
                relative |= l.rfind("Scripts/Oyuncu.cpp:3:", 0) == 0;
            CHECK(!broken.ok && relative &&
                  broken.error.find("Scripts/Oyuncu.cpp:3:") == 0 &&
                  broken.error.find("tanimsiz") != std::string::npos,
                  "hata satırı proje köküne göre yazılır, özet ilk hatadır");
            CHECK(fs::is_regular_file(first.module),
                  "başarısız derleme eski modülü silmez (eski kod çalışmaya devam eder)");

            ScriptBuilder::Request release = request;
            release.config = ScriptBuilder::Config::Release;
            touchLater(root / "Scripts" / "Oyuncu.cpp",
                       "#include <Engine.h>\nstruct Oyuncu : Script {};\n"
                       "MYENGINE_REGISTER_SCRIPT(Oyuncu, \"Oyuncu\");\n");
            const ScriptBuilder::Result rel = ScriptBuilder::build(release);
            CHECK(rel.ok && rel.module.parent_path().filename() == "release",
                  "Release yapısı ayrı klasörde derlenir");
        }
    }
    fs::remove_all(root);

    std::printf("\nResult: %d passed, %d failed\n", passes, failures);
    return failures == 0 ? 0 : 1;
}
