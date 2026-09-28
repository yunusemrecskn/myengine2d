// GameExporter dosya-sistemi testi (GL'siz, kendi gecici projesini kurar)
#include "Editor/GameExporter.h"
#include "nlohmann/json.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <cstdio>
namespace fs = std::filesystem;
static int P=0,F=0;
#define CK(c,n) do{ if(c){P++;printf("  [PASS] %s\n",n);} else {F++;printf("  [FAIL] %s\n",n);} }while(0)

static void writeFile(const fs::path& path, const char* contents = "test") {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << contents;
}

int main(){
    const fs::path originalCwd = fs::current_path();
    const auto stamp = std::chrono::high_resolution_clock::now()
                           .time_since_epoch().count();
    const fs::path sandbox = fs::temp_directory_path() /
                             ("myengine_export_test_" + std::to_string(stamp));
    const fs::path project = sandbox/"selected_project";
    const fs::path foreignCwd = sandbox/"unrelated_working_directory";
    const fs::path outsideScene = sandbox/"outside.json";
    fs::create_directories(project/"Scenes");
    fs::create_directories(foreignCwd);
    writeFile(project/"Scenes/Main.json", "{\"scene\":true}");
    writeFile(project/"assets/hero.png");
    writeFile(project/"ornekler/harita.tmj", "{}");
    writeFile(project/"Muzik.mp3");
    writeFile(project/"build/should_not_ship.json");
    writeFile(project/"kod.cpp");
    writeFile(foreignCwd/"Scenes/Main.json", "{\"wrong_project\":true}");
    writeFile(foreignCwd/"decoy.png");
    writeFile(outsideScene, "{\"outside\":true}");

    // Editör başka bir süreç çalışma dizininden başlatılmış olsa bile dışa
    // aktarma yalnız açıkça seçilen proje kökünü kullanmalıdır.
    fs::current_path(foreignCwd);

    ExportOptions o;
    o.projectRoot=project.string();
    o.outDir="export/Denemem"; o.exeName="Denemem";
    // Editör paneli sahneyi mutlak yolla açar. Exporter bunu pakette taşınabilir,
    // proje-göreli bir yola çevirmelidir.
    o.scene=(project/"Scenes/Main.json").string(); o.title="Deneme Oyunu";
    o.width=800; o.height=600; o.fullscreen=true;
    std::string sum,err;
    bool ok = GameExporter::run(o,sum,err);
    printf("run: %d  sum='%s'  err='%s'\n",(int)ok,sum.c_str(),err.c_str());
    CK(ok, "disari aktarma basarili");
    fs::path out=project/"export/Denemem";
    fs::path runtime = out/"Denemem";
    fs::path assetRoot = out;
#if defined(_WIN32)
    runtime += ".exe";
#elif defined(__APPLE__)
    const fs::path self = GameExporter::selfExePath();
    const bool runningFromBundle = self.parent_path().filename() == "MacOS" &&
        self.parent_path().parent_path().filename() == "Contents";
    if (runningFromBundle) {
        runtime += ".app";
        assetRoot = runtime/"Contents/Resources";
    }
#endif
    CK(fs::exists(runtime), "runtime kopyalandi");
    if (runtime.extension() != ".app") {
        auto pr = fs::status(runtime).permissions();
        CK((pr & fs::perms::owner_exec)!=fs::perms::none, "exe calistirma izni var");
    }
    CK(fs::exists(assetRoot/"Scenes/Main.json"), "sahne dosyasi kopyalandi");
    CK(fs::exists(assetRoot/"assets/hero.png"), "alt klasor yapisi korunur");
    CK(fs::exists(assetRoot/"ornekler/harita.tmj"), "tmj kopyalanir");
    CK(fs::exists(assetRoot/"Muzik.mp3"), "ses kopyalanir");
    CK(!fs::exists(assetRoot/"decoy.png"), "process CWD varlik kaynagi olarak kullanilmaz");
    CK(!fs::exists(out/"build"), "build/ ATLANIR");
    CK(!fs::exists(out/"kod.cpp"), "kaynak kod ATLANIR");
    CK(!fs::exists(out/"export/Denemem"), "kendi ciktisina OZYINELEMEZ");
    CK(!fs::exists(foreignCwd/"export/Denemem"),
       "goreli hedef secili proje kokune gore cozulur");
    CK(fs::exists(out/"BENIOKU.txt"), "BENIOKU yazilir");
    // boot json icerigi
    nlohmann::json j; std::ifstream(assetRoot/"game_boot.json") >> j;
    CK(j["scene"]=="Scenes/Main.json" && j["title"]=="Deneme Oyunu",
       "boot: mutlak sahne yolu proje-goreli yazilir");
    CK(!fs::path(j["scene"].get<std::string>()).is_absolute(),
       "boot: gelistirici makinesinin mutlak yolu sizmaz");
    CK(j["width"]==800 && j["height"]==600, "boot: cozunurluk");
    CK(j["fullscreen"]==true && !j.contains("skipMenu"), "boot: bayraklar (oyuna özgü alan yok)");
    // ikinci calistirma (uzerine yazma) sorunsuz mu
    CK(GameExporter::run(o,sum,err), "ikinci aktarim (overwrite) sorunsuz");

    // Proje dışındaki mevcut bir sahnenin paketlenmesine izin verilmemeli.
    // Doğrulama runtime/çıktı oluşturmadan önce yapılır.
    ExportOptions outside = o;
    outside.outDir = "export/OutsideSceneMustFail";
    outside.exeName = "OutsideSceneMustFail";
    outside.scene = outsideScene.string();
    err.clear(); sum.clear();
    CK(!GameExporter::run(outside,sum,err), "proje disindaki sahne reddedilir");
    CK(!err.empty(), "proje disi sahne icin acik hata doner");
    CK(!fs::exists(project/outside.outDir),
       "gecersiz sahne cikti klasoru olusturmaz");

    fs::current_path(originalCwd);
    std::error_code ec;
    fs::remove_all(sandbox, ec);
    printf("\n=== EXPORTER: %d PASS / %d FAIL ===\n",P,F);
    return F?1:0;
}
