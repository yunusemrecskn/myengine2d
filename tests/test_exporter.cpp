// GameExporter dosya-sistemi testi (GL'siz, kendi gecici projesini kurar)
#include "Editor/Tools/GameExporter.h"
#include "TestHarness.h"
#include "Editor/Tools/AtlasBuilder.h"
#include "Assets/AssetManager.h"
#include "Renderer/Renderer2D.h"
#include "Core/VirtualFS.h"
#include "Core/FileUtil.h"
#include "stb/stb_image.h"
#include "stb/stb_image_write.h"
#include "Platform/Process.h"
#include "Scene/ProjectSettings.h"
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

static void writeFile(const fs::path& path, const char* contents = "test") {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << contents;
}

// w×h düz renkli PNG; sol üst piksel ayrı renkte (yön denetimi için).
static void writePng(const fs::path& path, int w, int h, unsigned color, unsigned corner) {
    fs::create_directories(path.parent_path());
    std::vector<unsigned> px(static_cast<size_t>(w) * h, color);
    px[0] = corner;
    stbi_write_png(path.string().c_str(), w, h, 4, px.data(), w * 4);
}

int main(){
    const TestHarness::Init harness("Exporter");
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
    CHECK(ok, "disari aktarma basarili");
    fs::path out=project/"export/Denemem";
    fs::path runtime = out/"Denemem";
    fs::path pak = runtime;          // Windows/Linux: paket exe'nin sonunda
#if defined(_WIN32)
    runtime = out/"Denemem"/"Denemem.exe";
    pak = runtime;
    CHECK(fs::exists(out/"Denemem-Windows.zip"), "paylasim zip'i uretilir");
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
        CHECK(description == L"Deneme Oyunu" && version == L"2.1.0",
           "oyun exe'sinin surum bilgisi oyunun adi ve surumu");
    }
#elif !defined(__APPLE__)
    runtime = out/"Denemem"/"Denemem";
    pak = runtime;
#elif defined(__APPLE__)
    runtime += ".app";
    pak = runtime/"Contents/Resources/game.pak";
    CHECK(fs::exists(runtime/"Contents/MacOS/Denemem"), "calistirici uygulama adiyla");
    CHECK(fs::exists(out/"Denemem-macOS.zip"), "paylasim zip'i uretilir");
    {
        std::string plist;
        std::ifstream in(runtime/"Contents/Info.plist");
        plist.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        CHECK(plist.find("<string>Deneme Oyunu</string>") != std::string::npos &&
           plist.find("<string>2.1.0</string>") != std::string::npos &&
           plist.find("<string>com.ornek.deneme</string>") != std::string::npos &&
           plist.find("<string>Denemem</string>") != std::string::npos,
           "Info.plist: ad, surum, kimlik, calistirici");
    }
    CHECK(!fs::exists(runtime/"Contents/Frameworks/GameScripts.dylib"),
       "script'i olmayan projede modul eklenmez");
#endif
    CHECK(fs::exists(runtime), "uygulama uretildi");
    if (runtime.extension() != ".app") {
        auto pr = fs::status(runtime).permissions();
        CHECK((pr & fs::perms::owner_exec)!=fs::perms::none, "exe calistirma izni var");
    }
    std::string mountErr;
    CHECK(VirtualFS::mount(pak, mountErr), "paket baglanir");
    CHECK(VirtualFS::inPack("Scenes/Main.json"), "sahne pakette");
    CHECK(VirtualFS::inPack("assets/hero.png"), "alt klasor yapisi korunur");
    CHECK(VirtualFS::inPack("ornekler/harita.tmj"), "tmj pakette");
    CHECK(VirtualFS::inPack("Muzik.mp3"), "ses pakette");
    CHECK(!VirtualFS::inPack("decoy.png"), "process CWD varlik kaynagi olarak kullanilmaz");
    CHECK(!VirtualFS::inPack("build/should_not_ship.json"), "build/ ATLANIR");
    CHECK(!VirtualFS::inPack("kod.cpp"), "kaynak kod ATLANIR");
    CHECK(!VirtualFS::inPack(".myengine/yedek/x.json"), ".myengine ATLANIR");
    CHECK(!fs::exists(out/"export/Denemem"), "kendi ciktisina OZYINELEMEZ");
    CHECK(!fs::exists(foreignCwd/"export/Denemem"),
       "goreli hedef secili proje kokune gore cozulur");
    std::string text;
    CHECK(VirtualFS::readFile("Scenes/Main.json", text) && text == "{\"scene\":true}",
       "paketten okunan icerik ayni");
    // boot json icerigi
    std::string bootText;
    VirtualFS::readFile("game_boot.json", bootText);
    nlohmann::json j = nlohmann::json::parse(bootText);
    CHECK(j["scene"]=="Scenes/Main.json" && j["title"]=="Deneme Oyunu",
       "boot: mutlak sahne yolu proje-goreli yazilir");
    CHECK(!fs::path(j["scene"].get<std::string>()).is_absolute(),
       "boot: gelistirici makinesinin mutlak yolu sizmaz");
    CHECK(j["width"]==800 && j["height"]==600, "boot: cozunurluk");
    CHECK(j["fullscreen"]==true && !j.contains("skipMenu"), "boot: bayraklar (oyuna özgü alan yok)");
    VirtualFS::unmount();
    // ikinci calistirma (uzerine yazma) sorunsuz mu
    CHECK(GameExporter::run(o,sum,err), "ikinci aktarim (overwrite) sorunsuz");

    // An asset can disappear while the export is running. The last working
    // application and shareable zip must survive a failure after runtime copy.
    std::string previousPack;
    FileUtil::readFile(pak, previousPack);
    ExportOptions interrupted = o;
    interrupted.onLine = [&](const std::string& line) {
        if (line.find("Varlıklar paketleniyor") != std::string::npos)
            fs::remove(project / "ornekler/harita.tmj");
    };
    CHECK(!GameExporter::run(interrupted, sum, err), "disappearing asset fails the export");
    std::string retainedPack;
    CHECK(FileUtil::readFile(pak, retainedPack) && retainedPack == previousPack,
          "failed export preserves the previous working application's package");
    writeFile(project / "ornekler/harita.tmj", "{}");

    ExportOptions projectRootOutput = o;
    projectRootOutput.outDir = project.u8string();
    CHECK(!GameExporter::run(projectRootOutput, sum, err), "project root cannot be used as an export destination");
#if defined(__APPLE__) || defined(_WIN32)
    const fs::path zipFile = out / (o.exeName +
#if defined(__APPLE__)
        "-macOS.zip"
#else
        "-Windows.zip"
#endif
    );
    const fs::path zipBackup = sandbox / "original.zip";
    fs::rename(zipFile, zipBackup);
    writeFile(zipFile / "keep.txt", "unrelated directory");
    CHECK(!GameExporter::run(o, sum, err), "an incompatible zip destination fails publication");
    CHECK(FileUtil::readFile(pak, retainedPack) && retainedPack == previousPack && fs::exists(zipFile / "keep.txt"),
          "failed publication rolls back the application and preserves unrelated destination data");
    fs::remove_all(zipFile);
    fs::rename(zipBackup, zipFile);
#endif

    // Proje dışındaki mevcut bir sahnenin paketlenmesine izin verilmemeli.
    // Doğrulama runtime/çıktı oluşturmadan önce yapılır.
    ExportOptions outside = o;
    outside.outDir = "export/OutsideSceneMustFail";
    outside.exeName = "OutsideSceneMustFail";
    outside.scene = outsideScene.string();
    err.clear(); sum.clear();
    CHECK(!GameExporter::run(outside,sum,err), "proje disindaki sahne reddedilir");
    CHECK(!err.empty(), "proje disi sahne icin acik hata doner");
    CHECK(!fs::exists(project/outside.outDir),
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
        CHECK(wrote && fs::file_size(zip) > 100, "zip yazilir (Turkce karakterli yol)");
        // Sistem aracı ASCII yolla çağrılır (Windows tar.exe Unicode yolu açamaz).
        const fs::path ascii = fs::temp_directory_path() / "myengine_zip_check.zip";
        std::error_code cec;
        fs::copy_file(zip, ascii, fs::copy_options::overwrite_existing, cec);
#if defined(_WIN32)
        const std::string cmd = "tar.exe -tf \"" + ascii.string() + "\" > NUL 2>&1";
#else
        const std::string cmd = "unzip -tqq '" + ascii.string() + "' > /dev/null 2>&1";
#endif
        CHECK(!cec && std::system(cmd.c_str()) == 0, "sistemin zip aracı arsivi gecerli sayar (CRC dahil)");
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
        CHECK(!cec, "sahte programlar proje klasorune kondu");
        fs::current_path(planted);
        Process::hardenSearchPaths();
        std::string out;
        int code = Process::capture({ "curl.exe", "--version" }, out);
        CHECK(code == 0 && out.rfind("curl ", 0) == 0, "calisma klasorundeki sahte curl.exe calismaz");
        out.clear();
        code = Process::capture({ "cmd.exe", "/d", "/c", "echo", "gercek" }, out);
        CHECK(code == 0 && out == "gercek", "calisma klasorundeki sahte cmd.exe calismaz");
        out.clear();
        code = Process::capture({ "cmd.exe", "/d", "/c", "hostname" }, out);
        CHECK(code == 0 && !out.empty() && out.find("FINDSTR") == std::string::npos,
           "cmd'nin cagirdigi yalin ad da calisma klasorunde aranmaz");
        out.clear();
        code = Process::capture({ "yok_boyle_bir_program_123" }, out);
        CHECK(code == -1, "bulunamayan program -1 dondurur");
    }
#endif

    // ── C3.4b: sprite atlası ────────────────────────────────────────────
    {
        // Raf paketleme: çakışma yok, pay korunur, sayfadan büyük yerleşmez.
        const std::vector<glm::ivec2> sizes = { {100, 50}, {30, 80}, {60, 60}, {4000, 10}, {1000, 900}, {1000, 900} };
        int pages = 0;
        const auto placed = AtlasBuilder::pack(sizes, 1024, 2, pages);
        bool overlap = false, inside = true;
        for (size_t i = 0; i < placed.size(); ++i) {
            if (placed[i].page < 0) continue;
            const auto& a = placed[i].rect;
            inside = inside && a.x >= 2 && a.y >= 2 && a.x + a.w + 2 <= 1024 && a.y + a.h + 2 <= 1024;
            for (size_t j = i + 1; j < placed.size(); ++j) {
                const auto& b = placed[j].rect;
                if (placed[j].page == placed[i].page && a.x - 2 < b.x + b.w + 2 && b.x - 2 < a.x + a.w + 2 &&
                    a.y - 2 < b.y + b.h + 2 && b.y - 2 < a.y + a.h + 2) overlap = true;
            }
        }
        CHECK(!overlap && inside, "atlas: paketlenen dikdortgenler (pay dahil) cakismaz, sayfada kalir");
        CHECK(placed[3].page == -1, "atlas: sayfadan buyuk gorsel yerlesmez");
        CHECK(pages == 2 && placed[4].page != placed[5].page, "atlas: sigmayan yeni sayfaya gecer");

        // Uygunluk: yalnız düz Sprite dokusu olarak kullanılan küçük PNG'ler.
        const fs::path ap = sandbox/"atlas_project";
        writePng(ap/"img/a.png", 16, 8, 0xff0000ffu, 0xffff0000u);   // kırmızı, köşe mavi
        writePng(ap/"img/b.png", 10, 10, 0xff00ff00u, 0xff00ff00u);
        writePng(ap/"img/shader.png", 8, 8, 0xffffffffu, 0xffffffffu);
        writePng(ap/"img/ui.png", 8, 8, 0xffffffffu, 0xffffffffu);
        writePng(ap/"img/kod.png", 8, 8, 0xffffffffu, 0xffffffffu);
        writePng(ap/"img/buyuk.png", 600, 4, 0xffffffffu, 0xffffffffu);
        writePng(ap/"img/kullanilmayan.png", 8, 8, 0xffffffffu, 0xffffffffu);
        writeFile(ap/"project.json", "{\"name\":\"Atlas\"}");
        writeFile(ap/"Scenes/Main.json", R"({"Entities":[
            {"Sprite":{"texturePath":"img/a.png"}},
            {"Sprite":{"texturePath":"img/b.png","color":[1,1,1,1]}},
            {"Sprite":{"texturePath":"img/a.png"}},
            {"Sprite":{"texturePath":"img/shader.png"},"ShaderMaterial":{"shader":"x"}},
            {"Sprite":{"texturePath":"img/ui.png"}},{"UIImage":{"texture":"img/ui.png"}},
            {"Sprite":{"texturePath":"img/kod.png"}},
            {"Sprite":{"texturePath":"img/buyuk.png"}}]})");
        // Script kaynağı derlenirdi; Scripts/ altındaki her dosya taranır.
        writeFile(ap/"Scripts/notlar.txt", "auto t = loadTexture(\"img/kod.png\");");
        const auto assets = GameExporter::collectAssets(ap, ap/"export");
        std::vector<std::string> why;
        const auto ok = AtlasBuilder::eligible(ap, assets, 512, &why);
        CHECK(ok == std::vector<std::string>({ "img/a.png", "img/b.png" }),
           "atlas: yalniz duz Sprite kullanimli kucuk PNG'ler uygun (shader/UI/script/buyuk/kullanilmayan elenir)");
        CHECK(why.size() >= 4, "atlas: elenenlerin nedeni yazilir");

        AtlasBuilder::Result built;
        std::string aerr;
        CHECK(AtlasBuilder::build(ap, assets, built, aerr) && built.pages == 1 &&
           built.packed == std::vector<std::string>({ "img/a.png", "img/b.png" }) && built.entries.size() == 2,
           "atlas: bir sayfa + manifest kurulur");
        nlohmann::json manifest;
        std::string pagePng;
        for (const auto& e : built.entries) {
            if (e.name == "atlas/atlas.json") manifest = nlohmann::json::parse(e.data);
            if (e.name == "atlas/atlas0.png") pagePng = e.data;
        }
        const auto& ra = manifest["sprites"]["img/a.png"]["rect"];
        CHECK(manifest["format"] == 1 && manifest["pages"].size() == 1 && ra.size() == 4 && ra[2] == 16 && ra[3] == 8,
           "atlas: manifest sayfa ve dikdortgen yazar");
        // Sayfayı çöz: a.png'nin sol üst pikseli (mavi köşe) dikdörtgenin sol üstünde.
        int pw = 0, ph = 0, pn = 0;
        stbi_set_flip_vertically_on_load(true);   // motorun global ayarı: satırlar alttan
        unsigned char* page = stbi_load_from_memory(reinterpret_cast<const unsigned char*>(pagePng.data()),
                                                    static_cast<int>(pagePng.size()), &pw, &ph, &pn, 4);
        auto pixel = [&](int x, int yTop) {
            const unsigned char* p = page + (static_cast<size_t>(ph - 1 - yTop) * pw + x) * 4;
            return unsigned(p[0]) | unsigned(p[1]) << 8 | unsigned(p[2]) << 16 | unsigned(p[3]) << 24;
        };
        const int ax = ra[0], ay = ra[1];
        CHECK(page && pixel(ax, ay) == 0xffff0000u && pixel(ax + 1, ay) == 0xff0000ffu &&
           pixel(ax + 15, ay + 7) == 0xff0000ffu, "atlas: gorsel sayfada dogru yonde");
        CHECK(page && pixel(ax - 1, ay) == 0xffff0000u && pixel(ax + 16, ay + 8) == 0xff0000ffu,
           "atlas: kenar pikselleri paya uzatilir (suzme tasmaz)");
        if (page) stbi_image_free(page);

        // Oyun tarafı: manifest okunur; bölge UV'si (sayfa dikey çevrik yüklenir).
        const fs::path mf = sandbox/"atlas_manifest.json";
        writeFile(mf, manifest.dump().c_str());
        CHECK(AssetManager::loadAtlas(mf.string()) && AssetManager::inAtlas("img/a.png") &&
           !AssetManager::inAtlas("img/shader.png"), "atlas: oyun manifesti okur");
        AssetManager::clearAtlas();
        writeFile(mf, "{\"pages\":[{\"path\":1}]}");
        CHECK(!AssetManager::loadAtlas(mf.string()) && !AssetManager::inAtlas("img/a.png"),
           "atlas: bozuk manifest reddedilir");
        glm::vec2 uvOff{ 0.5f, 0.f }, uvSz{ 0.5f, 1.f };
        Renderer2D::remapToRegion({ 0.25f, 0.5f, 0.5f, 0.25f }, uvOff, uvSz);
        CHECK(std::abs(uvOff.x - 0.5f) < 1e-6f && std::abs(uvOff.y - 0.5f) < 1e-6f &&
           std::abs(uvSz.x - 0.25f) < 1e-6f && std::abs(uvSz.y - 0.25f) < 1e-6f,
           "atlas: sprite UV'si bolgeye cevrilir (kare/dilim)");

        // Dışa aktarma: atlasa girenler pakete ayrıca konmaz; kapalıyken olduğu gibi.
        ExportOptions ao;
        ao.projectRoot = ap.string();
        ao.outDir = "export/Atlas"; ao.exeName = "Atlas"; ao.scene = "Scenes/Main.json"; ao.zip = false;
        ExportReport arep;
        CHECK(GameExporter::run(ao, sum, err, &arep) && arep.atlasSprites == 2 && arep.atlasPages == 1,
           "atlas: disa aktarma atlas kurar");
        fs::path apak = ap/"export/Atlas/Atlas";
#if defined(__APPLE__)
        apak = ap/"export/Atlas/Atlas.app/Contents/Resources/game.pak";
#elif defined(_WIN32)
        apak = ap/"export/Atlas/Atlas/Atlas.exe";
#else
        apak = ap/"export/Atlas/Atlas/Atlas";
#endif
        CHECK(VirtualFS::mount(apak, mountErr) && VirtualFS::inPack("atlas/atlas.json") &&
           VirtualFS::inPack("atlas/atlas0.png") && !VirtualFS::inPack("img/a.png") &&
           VirtualFS::inPack("img/shader.png") && VirtualFS::inPack("img/buyuk.png"),
           "atlas: pakette sayfa + manifest, paketlenen orijinaller yok, digerleri yerinde");
        VirtualFS::unmount();
        CHECK(VirtualFS::mount(apak, mountErr) && VirtualFS::readFile("game_boot.json", bootText) &&
           !nlohmann::json::parse(bootText).contains("icon") && !VirtualFS::inPack("game_icon.png"),
           "simge: secilmemisse boot'ta simge yok");
        VirtualFS::unmount();
        ao.atlas = false;
        writePng(ap/"simge.png", 64, 64, 0xff00ffffu, 0xff00ffffu);
        ao.icon = "simge.png";
        CHECK(GameExporter::run(ao, sum, err, &arep) && arep.atlasSprites == 0 && VirtualFS::mount(apak, mountErr) &&
           VirtualFS::inPack("img/a.png") && !VirtualFS::inPack("atlas/atlas.json"),
           "atlas: kapaliyken gorseller oldugu gibi");
        // C4: çalışan pencerenin simgesi pakette ayrı bir girdi.
        CHECK(VirtualFS::readFile("game_boot.json", bootText) &&
           nlohmann::json::parse(bootText).value("icon", std::string()) == "game_icon.png" &&
           VirtualFS::inPack("game_icon.png"), "simge: pencere simgesi pakette, boot'ta yolu");
        VirtualFS::unmount();
    }

    {
        // Komut satırı (--export) ve dışa aktarma penceresi seçenekleri aynı
        // kaynaktan: proje ayarlarının hepsi (eskiden CLI arka ucu, script hız
        // birimini, ses yollarını ve ekran ölçeklemeyi aktarmıyordu).
        const fs::path configured = sandbox/"ayarli";
        fs::create_directories(configured);
        ProjectInfo info;
        info.name = "Ayarli";
        info.game.renderer = "opengl";
        info.game.stretch = StretchMode::Canvas;
        info.game.windowWidth = 960;
        info.game.windowHeight = 540;
        info.layers.scriptUnits = "meters";
        info.layers.interpolation = false;
        info.audio[static_cast<std::size_t>(AudioBus::Music)].volume = 0.25f;
        ProjectSettings::save(configured.string(), info);
        ProjectInfo loaded;
        ProjectSettings::load(configured.string(), loaded);
        const ExportOptions eo = GameExporter::optionsFromProject(configured.string(), loaded);
        CHECK(eo.renderer == "opengl" && eo.scriptUnits == "meters" && !eo.interpolation &&
              eo.screen.mode == StretchMode::Canvas && eo.windowWidth == 960 && eo.windowHeight == 540 &&
              eo.audio[static_cast<std::size_t>(AudioBus::Music)].volume == 0.25f && eo.exeName == "Ayarli",
              "disa aktarma secenekleri proje ayarlarinin hepsini tasir (CLI = pencere)");
    }

    fs::current_path(originalCwd);
    std::error_code ec;
    fs::remove_all(sandbox, ec);
    return TestHarness::finish("Exporter");
}
