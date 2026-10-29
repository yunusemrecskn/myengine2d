#include "TestHarness.h"
#include "Core/FileUtil.h"
#include "Platform/PlatformPaths.h"
#include "Platform/Process.h"
#include "Scene/GameData.h"
#include "Scene/ValueStore.h"
#include "Scene/Timers.h"
#include "Scene/EventBus.h"
#include "Renderer/Renderer2D.h"
#include "stb/stb_image.h"
#include <atomic>
#include <thread>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <future>
#include <limits>
#include <string>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace fs = std::filesystem;

int main(int argc, char** argv) {
    if (argc == 4 && std::string(argv[1]) == "--writer") {
        const std::string data(256 * 1024, argv[3][0]);
        for (int i = 0; i < 24; ++i) {
            std::string error;
            if (!FileUtil::writeFileAtomically(fs::u8path(argv[2]), data, &error)) {
                std::fprintf(stderr, "writer %s iteration %d: %s\n", argv[3], i, error.c_str());
                return 1;
            }
        }
        return 0;
    }
    const TestHarness::Init harness("Reliability");
    const auto root = fs::temp_directory_path() / fs::u8path("myengine_kalite_ışık_" +
        std::to_string(Process::currentId()));
    fs::create_directories(root);
    const auto file = root / fs::u8path("kayıt.json");
    fs::path stale = file;
    stale += ".tmp0";
    { std::ofstream out(stale); out << "unrelated existing file"; }
    CHECK(FileUtil::writeFileAtomically(file, "new data"), "Unicode atomic save succeeds");
    std::string text;
    CHECK(FileUtil::readFile(stale, text) && text == "unrelated existing file",
          "atomic save never truncates an existing temporary file");
    std::vector<std::future<int>> writers;
    for (char c = 'A'; c <= 'F'; ++c)
        writers.push_back(std::async(std::launch::async, [file, c] {
            return Process::run({PlatformPaths::executablePath().u8string(), "--writer", file.u8string(), std::string(1, c)});
        }));
    bool allWritten = true;
    for (auto& writer : writers) allWritten = writer.get() == 0 && allWritten;
    CHECK(allWritten, "six processes can atomically overwrite the same file without temporary-name collisions");
    CHECK(FileUtil::readFile(file, text) && text.size() == 256 * 1024 &&
          text == std::string(text.size(), text.front()), "concurrent saves leave one complete writer's data");
    fs::create_directory(root / "directory");
    CHECK(!FileUtil::writeFileAtomically(root / "directory", "bad") && fs::is_directory(root / "directory"),
          "failed replacement preserves the destination directory");
    CHECK(!FileUtil::writeFileAtomically(root / "missing" / "save.json", "bad"),
          "missing parent is reported as a save failure");
#if defined(_WIN32)
    HANDLE locked = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(locked != INVALID_HANDLE_VALUE, "Windows target is opened without delete sharing");
    if (locked != INVALID_HANDLE_VALUE) {
        std::promise<void> started;
        auto ready = started.get_future();
        auto saving = std::async(std::launch::async, [&] {
            started.set_value();
            return FileUtil::writeFileAtomically(file, "after transient lock");
        });
        ready.wait();
        CHECK(saving.wait_for(std::chrono::milliseconds(50)) == std::future_status::timeout,
              "atomic save waits for a transient Windows sharing lock");
        CloseHandle(locked);
        CHECK(saving.get() && FileUtil::readFile(file, text) && text == "after transient lock",
              "atomic save succeeds once the sharing lock is released");
    }
    locked = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(locked != INVALID_HANDLE_VALUE, "persistent sharing lock fixture opens");
    if (locked != INVALID_HANDLE_VALUE) {
        CHECK(!FileUtil::writeFileAtomically(file, "must not replace locked target"),
              "persistent Windows sharing lock returns failure within the retry bound");
        CloseHandle(locked);
        CHECK(FileUtil::readFile(file, text) && text == "after transient lock",
              "persistent sharing failure preserves the last committed contents");
    }
#endif

    ValueStore values;
    for (float v : {1e30f, -1e30f, std::numeric_limits<float>::infinity(),
                    std::numeric_limits<float>::quiet_NaN()}) {
        values.values["value"] = v;
        CHECK(values.getInt("value", 37) == 37, "unrepresentable float-to-int returns the fallback");
    }
    const auto loaded = ValueStore::fromJson(nlohmann::json::parse(
        R"({"huge":{"i":18446744073709551615},"negative":{"i":-2147483649},"float":{"f":1e300},"ok":{"i":2147483647}})"));
    CHECK(!loaded.find("huge") && !loaded.find("negative") && !loaded.find("float") &&
          loaded.getInt("ok", 0) == std::numeric_limits<int>::max(), "corrupt numeric save values are ignored without wrapping or becoming infinite");
    GameData::setInt("limit", std::numeric_limits<int>::max());
    CHECK(GameData::addInt("limit", 1) == std::numeric_limits<int>::max(), "counter addition saturates at INT_MAX");
    GameData::setInt("limit", std::numeric_limits<int>::min());
    CHECK(GameData::addInt("limit", -1) == std::numeric_limits<int>::min(), "counter subtraction saturates at INT_MIN");
    GameData::clear();
    TimerManager timers;
    timers.after(.01f, [&] {
        const auto pending = timers.after(1.f, [] {});
        timers.cancel(pending);
        CHECK(timers.activeCount() == 0, "cancelled pending timers are not reported active inside a callback");
    });
    timers.update(.1f);
    EventBus events;
    int staleCalls = 0, freshCalls = 0;
    events.on<int>([&](const int&) {
        events.clear();
        events.on<int>([&](const int&) { ++freshCalls; });
    });
    events.on<int>([&](const int&) { ++staleCalls; });
    events.emit(1);
    CHECK(staleCalls == 0 && freshCalls == 0, "clearing the event bus inside a listener safely cancels the old broadcast");
    events.emit(2);
    CHECK(freshCalls == 1 && events.listenerCount<int>() == 1, "a listener registered after clearing receives the next broadcast");
    const unsigned char png[] = {137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,2,8,6,0,0,0,153,129,182,39,0,0,0,17,73,68,65,84,120,156,99,248,207,192,0,68,12,255,255,3,0,17,248,3,253,117,2,46,72,0,0,0,0,73,69,78,68,174,66,96,130};
    const auto imagePath = root / "orientation.png";
    { std::ofstream out(imagePath, std::ios::binary); out.write(reinterpret_cast<const char*>(png), sizeof(png)); }
    std::atomic<bool> changing{true};
    std::thread foreignDecoder([&] { while (changing.load()) stbi_set_flip_vertically_on_load(false); });
    std::vector<std::future<bool>> decoders;
    for (int worker = 0; worker < 2; ++worker) decoders.push_back(std::async(std::launch::async, [&] {
        bool correct = true;
        for (int i = 0; i < 150; ++i) {
            int w = 0, h = 0, ch = 0;
            auto* pixels = Renderer2D::decodeImageFile(imagePath.u8string(), w, h, ch);
            correct = pixels && w == 1 && h == 2 && ch == 4 && pixels[0] == 0 && pixels[2] == 255 && correct;
            Renderer2D::freeDecodedImage(pixels);
        }
        return correct;
    }));
    bool orientation = true;
    for (auto& decoder : decoders) orientation = decoder.get() && orientation;
    changing = false;
    foreignDecoder.join();
    CHECK(orientation, "parallel image loading keeps engine orientation isolated from another decoder's flip setting");
    std::error_code ec;
    fs::remove_all(root, ec);
    return TestHarness::finish("Reliability");
}
