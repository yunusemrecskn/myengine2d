// GameExporter dosya-sistemi testi (GL'siz, kendi gecici projesini kurar)
#include "Editor/Tools/GameExporter.h"
#include "Core/VirtualFS.h"
#include "Platform/Process.h"
#include <iterator>
#include <string>
#include <vector>
#include "nlohmann/json.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <cstdlib>
#if defined(_WIN32)
#include <windows.h>
#pragma comment(lib, "version.lib")
#endif
namespace fs = std::filesystem;
static int P=0,F=0;
#define CK(c,n) do{ if(c){P++;printf("  [PASS] %s\n",n);} else {F++;printf("  [FAIL] %s\n",n);} }while(0)

static void writeFile(const fs::path& path, const char* contents = "test") {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << contents;
}

int main(){
    std::setvbuf(stdout, nullptr, _IONBF, 0);   // takılan test CI günlüğünde görünsün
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
    writeFile(project/".myengine/yedek/x.json", "{}");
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
    o.version="2.1.0"; o.bundleId="com.ornek.deneme";
    std::string sum,err;
    bool ok = GameExporter::run(o,sum,err);
    printf("run: %d  sum='%s'  err='%s'\n",(int)ok,sum.c_str(),err.c_str());
    CK(ok, "disari aktarma basarili");
    fs::path out=project/"export/Denemem";
    fs::path runtime = out/"Denemem";
    fs::path pak = runtime;          // Windows/Linux: paket exe'nin sonunda
#if defined(_WIN32)
    runtime = out/"Denemem"/"Denemem.exe";
    pak = runtime;
    CK(fs::exists(out/"Denemem-Windows.zip"), "paylasim zip'i uretilir");
    {
        // Gezgin > Özellikler > Ayrıntılar: oyunun adı ve sürümü.
        std::wstring description, version;
        const std::wstring exe = runtime.wstring();
        DWORD handle = 0;
        const DWORD size = GetFileVersionInfoSizeW(exe.c_str(), &handle);
        std::vector<unsigned char> info(size);
        if (size && GetFileVersionInfoW(exe.c_str(), 0, size, info.data())) {
            wchar_t* value = nullptr;
            UINT length = 0;
            if (VerQueryValueW(info.data(), L"\\StringFileInfo\\040904B0\\FileDescription",
                               reinterpret_cast<void**>(&value), &length) && length)
                description = value;
            if (VerQueryValueW(info.data(), L"\\StringFileInfo\\040904B0\\ProductVersion",
                               reinterpret_cast<void**>(&value), &length) && length)
                version = value;
        }
        CK(description == L"Deneme Oyunu" && version == L"2.1.0",
           "oyun exe'sinin surum bilgisi oyunun adi ve surumu");
    }
#elif !defined(__APPLE__)
    runtime = out/"Denemem"/"Denemem";
    pak = runtime;
#elif defined(__APPLE__)
    runtime += ".app";
    pak = runtime/"Contents/Resources/game.pak";
    CK(fs::exists(runtime/"Contents/MacOS/Denemem"), "calistirici uygulama adiyla");
    CK(fs::exists(out/"Denemem-macOS.zip"), "paylasim zip'i uretilir");
    {
        std::string plist;
        std::ifstream in(runtime/"Contents/Info.plist");
        plist.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        CK(plist.find("<string>Deneme Oyunu</string>") != std::string::npos &&
           plist.find("<string>2.1.0</string>") != std::string::npos &&
           plist.find("<string>com.ornek.deneme</string>") != std::string::npos &&
           plist.find("<string>Denemem</string>") != std::string::npos,
           "Info.plist: ad, surum, kimlik, calistirici");
    }
    CK(!fs::exists(runtime/"Contents/Frameworks/GameScripts.dylib"),
       "script'i olmayan projede modul eklenmez");
#endif
    CK(fs::exists(runtime), "uygulama uretildi");
    if (runtime.extension() != ".app") {
        auto pr = fs::status(runtime).permissions();
        CK((pr & fs::perms::owner_exec)!=fs::perms::none, "exe calistirma izni var");
    }
    std::string mountErr;
    CK(VirtualFS::mount(pak, mountErr), "paket baglanir");
    CK(VirtualFS::inPack("Scenes/Main.json"), "sahne pakette");
    CK(VirtualFS::inPack("assets/hero.png"), "alt klasor yapisi korunur");
    CK(VirtualFS::inPack("ornekler/harita.tmj"), "tmj pakette");
    CK(VirtualFS::inPack("Muzik.mp3"), "ses pakette");
    CK(!VirtualFS::inPack("decoy.png"), "process CWD varlik kaynagi olarak kullanilmaz");
    CK(!VirtualFS::inPack("build/should_not_ship.json"), "build/ ATLANIR");
    CK(!VirtualFS::inPack("kod.cpp"), "kaynak kod ATLANIR");
    CK(!VirtualFS::inPack(".myengine/yedek/x.json"), ".myengine ATLANIR");
    CK(!fs::exists(out/"export/Denemem"), "kendi ciktisina OZYINELEMEZ");
    CK(!fs::exists(foreignCwd/"export/Denemem"),
       "goreli hedef secili proje kokune gore cozulur");
    std::string text;
    CK(VirtualFS::readFile("Scenes/Main.json", text) && text == "{\"scene\":true}",
       "paketten okunan icerik ayni");
    // boot json icerigi
    std::string bootText;
    VirtualFS::readFile("game_boot.json", bootText);
    nlohmann::json j = nlohmann::json::parse(bootText);
    CK(j["scene"]=="Scenes/Main.json" && j["title"]=="Deneme Oyunu",
       "boot: mutlak sahne yolu proje-goreli yazilir");
    CK(!fs::path(j["scene"].get<std::string>()).is_absolute(),
       "boot: gelistirici makinesinin mutlak yolu sizmaz");
    CK(j["width"]==800 && j["height"]==600, "boot: cozunurluk");
    CK(j["fullscreen"]==true && !j.contains("skipMenu"), "boot: bayraklar (oyuna özgü alan yok)");
    VirtualFS::unmount();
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

    // Zip yazıcısı: Türkçe karakterli klasör ve dosya adları, sıkışan ve
    // sıkışmayan içerik; sistemin zip açıcısı doğrular.
    {
        const fs::path zdir = sandbox / u8"Çıktı Klasörü" / u8"Uzay Macerası";
        writeFile(zdir / u8"oyun.txt", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
        writeFile(zdir / u8"alt" / u8"şarkı.bin", "\x01\x7f");
        writeFile(zdir / u8"boş.dat", "");
        const fs::path zip = sandbox / u8"Çıktı Klasörü" / u8"Uzay Macerası-Windows.zip";
        std::string zerr;
        const bool wrote = GameExporter::writeZip(zip, zdir, zerr);
        CK(wrote && fs::file_size(zip) > 100, "zip yazilir (Turkce karakterli yol)");
        // Sistem aracı ASCII yolla çağrılır (Windows tar.exe Unicode yolu açamaz).
        const fs::path ascii = fs::temp_directory_path() / "myengine_zip_check.zip";
        std::error_code cec;
        fs::copy_file(zip, ascii, fs::copy_options::overwrite_existing, cec);
#if defined(_WIN32)
        const std::string cmd = "tar.exe -tf \"" + ascii.string() + "\" > NUL 2>&1";
#else
        const std::string cmd = "unzip -tqq '" + ascii.string() + "' > /dev/null 2>&1";
#endif
        CK(!cec && std::system(cmd.c_str()) == 0, "sistemin zip aracı arsivi gecerli sayar (CRC dahil)");
        fs::remove(ascii, cec);
    }

#if defined(_WIN32)
    // Editörün çalışma klasörü açık projedir. Projeye konmuş sahte bir
    // "curl.exe" ya da "cmd.exe" çalışmamalı; cmd'nin başlattığı yalın adlı
    // komutlar da çalışma klasöründe aranmamalı. (Sahteler findstr'nin
    // kopyası: çalışırsa çıktıları ve çıkış kodları belli olur.)
    {
        const fs::path planted = sandbox/"sahte_proje";
        fs::create_directories(planted);
        wchar_t sys[MAX_PATH];
        const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
        const fs::path findstr = fs::path(std::wstring(sys, n))/"findstr.exe";
        std::error_code cec;
        for (const char* name : { "curl.exe", "cmd.exe", "hostname.exe" })
            fs::copy_file(findstr, planted/name, fs::copy_options::overwrite_existing, cec);
        CK(!cec, "sahte programlar proje klasorune kondu");
        fs::current_path(planted);
        Process::hardenSearchPaths();
        std::string out;
        int code = Process::capture({ "curl.exe", "--version" }, out);
        CK(code == 0 && out.rfind("curl ", 0) == 0, "calisma klasorundeki sahte curl.exe calismaz");
        out.clear();
        code = Process::capture({ "cmd.exe", "/d", "/c", "echo", "gercek" }, out);
        CK(code == 0 && out == "gercek", "calisma klasorundeki sahte cmd.exe calismaz");
        out.clear();
        code = Process::capture({ "cmd.exe", "/d", "/c", "hostname" }, out);
        CK(code == 0 && !out.empty() && out.find("FINDSTR") == std::string::npos,
           "cmd'nin cagirdigi yalin ad da calisma klasorunde aranmaz");
        out.clear();
        code = Process::capture({ "yok_boyle_bir_program_123" }, out);
        CK(code == -1, "bulunamayan program -1 dondurur");
    }
#endif

    fs::current_path(originalCwd);
    std::error_code ec;
    fs::remove_all(sandbox, ec);
    printf("\n=== EXPORTER: %d PASS / %d FAIL ===\n",P,F);
    return F?1:0;
}
