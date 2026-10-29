// ScriptBuilder testi: SDK tanımı, kaynak bulma ve (script host
// platformlarında) gerçek derleme — artımlı derleme, başlık bağımlılığı,
// hata satırlarının proje köküne göre yazılması.
#include "Editor/Tools/ScriptBuilder.h"
#include "TestHarness.h"
#include "Runtime/DefaultSystems.h"
#include "Core/FileUtil.h"
#include "Core/BackgroundTasks.h"
#include "Scene/Components/Components.h"
#include "Gameplay/ModuleAbi.h"
#include "Gameplay/ScriptModule.h"
#include "Gameplay/ScriptRegistry.h"
#include "Platform/Process.h"
#include "Scene/GameData.h"
#include "Scene/ProjectSettings.h"
#include "Scene/Scene.h"
#include "nlohmann/json.hpp"
#include "Runtime/SceneManager.h"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {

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
    Runtime::useDefaultSystems();   // sahneler uygulamadaki sistem sırasıyla çalışır
    const TestHarness::Init harness("Script builder");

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

    // Debug and sanitizer suites may run concurrently; neither may overwrite
    // the other's source files or remove its in-progress compiler outputs.
    const fs::path root = fs::temp_directory_path() /
        ("myengine_script_builder_test_" + std::to_string(Process::currentId()));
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

    std::puts("\n[3] Hata konumları");
    {
        const fs::path proje = fs::temp_directory_path() / "proje";
        ScriptBuilder::Diagnostic d;
        CHECK(ScriptBuilder::parseDiagnostic("Scripts/Oyuncu.cpp:12:5: error: use of undeclared identifier 'x'",
                                             proje, d) &&
              d.file == (proje / "Scripts" / "Oyuncu.cpp").lexically_normal() && d.line == 12 &&
              d.column == 5 && d.severity == ScriptBuilder::Diagnostic::Severity::Error &&
              d.message == "use of undeclared identifier 'x'",
              "clang satırı: dosya, satır, sütun, ileti");
        CHECK(ScriptBuilder::parseDiagnostic("Scripts/Oyuncu.cpp:7:1: error C2065: 'x': undeclared identifier",
                                             proje, d) &&
              d.line == 7 && d.column == 1 && d.message == "'x': undeclared identifier (C2065)",
              "MSVC satırı (ortak biçime çevrilmiş): kod iletinin sonunda");
        CHECK(ScriptBuilder::parseDiagnostic("C:/Oyunlar/Proje/Scripts/A.cpp:3:9: warning: unused variable 'y' [-Wunused-variable]",
                                             proje, d) &&
              d.line == 3 && d.column == 9 && d.severity == ScriptBuilder::Diagnostic::Severity::Warning &&
              d.file.generic_string().find("Scripts/A.cpp") != std::string::npos,
              "sürücü harfli Windows yolu ve uyarı");
        CHECK(ScriptBuilder::parseDiagnostic("Scripts/B.cpp:4: error: expected ';' after expression", proje, d) &&
              d.line == 4 && d.column == 0, "sütunsuz konum");
        CHECK(!ScriptBuilder::parseDiagnostic("ld: symbol(s) not found for architecture arm64", proje, d) &&
              !ScriptBuilder::parseDiagnostic("GameScripts.dll : fatal error LNK1120: 1 unresolved externals", proje, d) &&
              !ScriptBuilder::parseDiagnostic("2 errors generated.", proje, d),
              "konumsuz bağlayıcı/özet satırları konum sayılmaz");
        const auto list = ScriptBuilder::parseDiagnostics({
            "In file included from Scripts/Oyuncu.cpp:2:",
            "Scripts/Yardimci.h:5:12: error: unknown type name 'Vektor'",
            "Scripts/Dusman.cpp:9:3: error: no matching function for call to 'f'",
            "Scripts/Dusman.cpp:4:6: note: candidate function not viable",
        }, proje);
        CHECK(list.size() == 2 && list[0].originFile == (proje / "Scripts" / "Oyuncu.cpp").lexically_normal() &&
              list[0].originLine == 2 && list[1].originFile.empty() &&
              list[1].message.find("candidate function not viable") != std::string::npos,
              "başlıktaki hata #include satırına bağlanır, notlar iletiye eklenir");
    }

    std::puts("\n[3b] Modül ABI kimliği (B9d)");
    {
        std::string why;
        const MyEngineModuleAbi same = ModuleAbi::current();
        CHECK(ModuleAbi::compatible(&same, why, true), "aynı motorun kimliği uyuşur");
        MyEngineModuleAbi stale = same;
        stale.layout ^= 1;
        CHECK(!ModuleAbi::compatible(&stale, why, true), "eski başlıklarla derlenmiş modül reddedilir");
        MyEngineModuleAbi embedded = same;
        embedded.probe = &why;
        CHECK(!ModuleAbi::compatible(&embedded, why, true) && ModuleAbi::compatible(&embedded, why, false),
              "motor kodunun kopyasını içeren modül reddedilir (adres denetimi kapalıyken geçer)");
        CHECK(!ModuleAbi::compatible(nullptr, why, true), "ABI kimliği olmayan modül reddedilir");
    }

    std::puts("\n[4] Derleme");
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
            {
                // C0-11: harici IDE için derleme veritabanı ve .clangd.
                std::string db;
                FileUtil::readFile(root / ".myengine" / "compile_commands.json", db);
                const auto entries = nlohmann::json::parse(db, nullptr, false);
                bool hasOyuncu = false, hasIncludes = false, noDepFlags = true;
                if (entries.is_array())
                    for (const auto& entry : entries) {
                        const std::string file = entry.value("file", "");
                        if (file.find("Oyuncu.cpp") != std::string::npos) hasOyuncu = true;
                        for (const auto& arg : entry["arguments"]) {
                            const std::string a = arg.get<std::string>();
                            if (a.rfind("-I", 0) == 0 || a.rfind("/I", 0) == 0) hasIncludes = true;
                            if (a == "-MF" || a == "/sourceDependencies") noDepFlags = false;
                        }
                    }
                CHECK(entries.is_array() && entries.size() >= 2 && hasOyuncu && hasIncludes && noDepFlags,
                      "derleme veritabanı gerçek komutlarla yazılır (.myengine/compile_commands.json)");
                std::string clangd;
                CHECK(FileUtil::readFile(root / ".clangd", clangd) && clangd.find("CompilationDatabase: .myengine") != std::string::npos,
                      "kökte .clangd veritabanını gösterir");
                // Kullanıcının dosyası: aşağıdaki ikinci derleme dokunmamalı (ayrı
                // bir derleme çağrısı Windows'ta MSVC ortamı yüzünden pahalı).
                writeFile(root / ".clangd", "# kullanıcının\n");
            }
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
            {
                std::string clangd;
                FileUtil::readFile(root / ".clangd", clangd);
                CHECK(clangd == "# kullanıcının\n", "kullanıcının .clangd dosyasına dokunulmaz");
            }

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

            // Yazarken denetim: kaydedilmemiş metin, diskteki dosyaya dokunmadan.
            const fs::path oyuncu = root / "Scripts" / "Oyuncu.cpp";
            std::string onDisk;
            {
                std::ifstream in(oyuncu, std::ios::binary);
                onDisk.assign(std::istreambuf_iterator<char>(in), {});
            }
            const ScriptBuilder::CheckResult bad = ScriptBuilder::checkSyntax(root, oyuncu,
                "#include <Engine.h>\n#include \"Yardimci.h\"\nstruct Oyuncu : Script {\n"
                "    void onUpdate(float) override {\n        tanimsiz = 1;\n        int a = carp(2)\n    }\n};\n");
            bool missingSemicolon = false, undeclared = false;
            for (const auto& d : bad.diagnostics) {
                if (!(d.file.lexically_normal() == oyuncu.lexically_normal())) continue;
                undeclared |= d.line == 5 && d.message.find("tanimsiz") != std::string::npos;
                // clang eksik ';'i aynı satırda, MSVC sonraki simgenin satırında bildirir.
                missingSemicolon |= (d.line == 6 || d.line == 7) &&
                                    d.severity == ScriptBuilder::Diagnostic::Severity::Error;
            }
            if (!missingSemicolon || !undeclared)
                for (const auto& d : bad.diagnostics)
                    std::printf("    | %s:%d:%d %s\n", d.file.string().c_str(), d.line, d.column, d.message.c_str());
            CHECK(bad.ran && missingSemicolon && undeclared,
                  "kaydedilmemiş metindeki hatalar asıl dosyanın satırlarıyla bulunur");
            std::string afterCheck;
            {
                std::ifstream in(oyuncu, std::ios::binary);
                afterCheck.assign(std::istreambuf_iterator<char>(in), {});
            }
            CHECK(afterCheck == onDisk, "denetim diskteki dosyayı değiştirmez");
            const ScriptBuilder::CheckResult good = ScriptBuilder::checkSyntax(root, oyuncu,
                "#include <Engine.h>\n#include \"Yardimci.h\"\nstruct Oyuncu : Script {\n"
                "    int deger = carp(3);\n};\n");
            CHECK(good.ran && good.diagnostics.empty(), "hatasız metinde işaret yok");
            writeFile(root / "Scripts" / "Bozuk.h", "#pragma once\ninline Vektor yap() { return {}; }\n");
            const ScriptBuilder::CheckResult viaHeader = ScriptBuilder::checkSyntax(root, oyuncu,
                "#include <Engine.h>\n\n#include \"Bozuk.h\"\nstruct Oyuncu : Script {};\n");
            bool mapped = false;
            for (const auto& d : viaHeader.diagnostics)
                mapped |= d.file.filename() == "Bozuk.h" &&
                          (d.originLine == 3 || d.originFile.empty());   // MSVC zincir yazmaz
            CHECK(viaHeader.ran && mapped, "başlıktaki hata bulunur (#include satırına bağlanır)");

            // ── [5] SDK'nın geniş kesiti: derlenir, oyun gibi yüklenir, çalışır ──
            std::puts("\n[5] Her şey script'i (tests/sdk/KitchenSink.cpp)");
            const fs::path sinkRoot = fs::temp_directory_path() /
                ("myengine_kitchen_sink_" + std::to_string(Process::currentId()));
            fs::remove_all(sinkRoot);
            std::string source;
            FileUtil::readFile(fs::path(MYENGINE_TEST_SOURCE_DIR) / "tests" / "sdk" / "KitchenSink.cpp", source);
            writeFile(sinkRoot / "Scripts" / "KitchenSink.cpp", source);
            ScriptBuilder::Request sinkRequest;
            sinkRequest.projectRoot = sinkRoot;
            lines.clear();
            const ScriptBuilder::Result built = ScriptBuilder::build(sinkRequest, sink);
            if (!built.ok)
                for (const std::string& l : lines) std::printf("    | %s\n", l.c_str());
            CHECK(built.ok && fs::is_regular_file(built.module),
                  "üretilen SDK'ya karşı derlenir ve bağlanır");
            if (built.ok) {
                const fs::path foreignCopy = fs::temp_directory_path() / "myengine_scripts" /
                    ("foreign-process-" + std::to_string(Process::currentId()) + ".dylib");
                writeFile(foreignCopy, "owned by a different process");
                std::string loadError;
                ScriptModule::setModulePath(built.module);
                const bool loaded = ScriptModule::load(loadError);   // RTLD_NOW: her sembol çözülmeli
                if (!loaded) std::printf("    | %s\n", loadError.c_str());
                CHECK(loaded && ScriptRegistry::has("KitchenSink"),
                      "modül yüklenir (motor sembollerinin hepsi bulunur), script kaydolur");
                CHECK(fs::is_regular_file(foreignCopy), "modül temizliği başka sürecin kopyasını silmez");
                fs::remove(foreignCopy);
                if (loaded) {
                    GameData::clear();
                    {
                        Scene scene("Mutfak");
                        Entity target = scene.createEntity("KitchenTarget");
                        target.getComponent<TransformComponent>().position = { 40.f, 0.f, 0.f };
                        target.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
                        target.addComponent<BoxColliderComponent>().size = { 10.f, 10.f };
                        Entity actor = scene.createEntity("Kitchen");
                        actor.addComponent<RigidBodyComponent>().gravityScale = 0.f;
                        actor.addComponent<BoxColliderComponent>().size = { 8.f, 8.f };
                        scene.enablePhysics({ 0.f, 0.f });
                        ScriptRegistry::bindTo(scene.getRegistry(), actor.getHandle(), "KitchenSink");
                        for (int i = 0; i < 5; ++i) scene.onUpdate(1.f / 60.f);
                        CHECK(GameData::getInt("kitchen_sink") == 1 && GameData::getInt("kitchen_coins") == 4,
                              "script API çağrıları çalışır (zamanlayıcı, olay, veri, fizik, arama)");
                        ScriptRegistry::releaseBindings(scene.getRegistry());
                    }
                    CHECK(GameData::getInt("kitchen_sink_destroyed") == 1, "onDestroy modül kapanmadan çalışır");
                    SceneManager::clear();
                    SceneManager::processPending();
                    ScriptModule::unload();
                    CHECK(!ScriptRegistry::has("KitchenSink"), "modül kapanınca kaydı silinir");
                    CHECK(BackgroundTasks::pending() == 0 && !GameData::getBool("kitchen_async_callback"),
                          "module unload joins active work and discards native callbacks before closing the library");
                }
            }
            fs::remove_all(sinkRoot);
        }
    }
    fs::remove_all(root);

    return TestHarness::finish("Script builder");
}
