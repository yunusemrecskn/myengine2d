#include "TestHarness.h"
#include <cstdlib>
#include <unordered_map>

namespace {
std::unordered_map<void*, std::size_t> live;
int attempts = 0, failAt = 0;
void* allocate(std::size_t size) {
    if (++attempts == failAt) return nullptr;
    void* result = std::malloc(size);
    if (result) live[result] = size;
    return result;
}
void release(void* pointer) {
    if (pointer) live.erase(pointer);
    std::free(pointer);
}
void* resize(void* pointer, std::size_t size) {
    if (++attempts == failAt) return nullptr;
    void* result = std::realloc(pointer, size);
    if (result) { live.erase(pointer); live[result] = size; }
    return result;
}
}
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_PNM
#define STBI_NO_STDIO
#define STBI_MALLOC(size) allocate(size)
#define STBI_REALLOC(pointer, size) resize(pointer, size)
#define STBI_FREE(pointer) release(pointer)
#include "stb/stb_image.h"

int main() {
    const TestHarness::Init harness("Image allocation failures");
    // 1x1, 16-bit grayscale PNG. The final 16 -> 8 conversion allocates again.
    const unsigned char png[] = {137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,16,0,0,0,0,106,238,71,22,0,0,0,11,73,68,65,84,120,156,99,248,255,31,0,3,0,1,255,252,37,220,81,0,0,0,0,73,69,78,68,174,66,96,130};
    int width = 0, height = 0, channels = 0;
    auto* image = stbi_load_from_memory(png, sizeof(png), &width, &height, &channels, 0);
    CHECK(image && width == 1 && height == 1 && image[0] == 255, "16-bit image decodes normally");
    const int count = attempts;
    stbi_image_free(image);
    CHECK(live.empty(), "successful image decoding releases every allocation");
    for (int failure = 1; failure <= count; ++failure) {
        attempts = 0; failAt = failure;
        image = stbi_load_from_memory(png, sizeof(png), &width, &height, &channels, 0);
        stbi_image_free(image);
        CHECK(live.empty(), "every decoder allocation failure releases its input and scratch buffers");
        // Keep the negative test itself bounded even against the buggy decoder.
        for (const auto& entry : live) std::free(entry.first);
        live.clear();
    }
    failAt = 0;
    auto* byte = static_cast<stbi_uc*>(allocate(1));
    if (byte) *byte = 255;
    failAt = attempts + 1;
    auto* converted = stbi__convert_8_to_16(byte, 1, 1, 1);
    CHECK(!converted && live.empty(), "failed 8-to-16 conversion releases its decoded input");
    for (const auto& entry : live) std::free(entry.first);
    live.clear();

    // The static analyzer's remaining path is the real 16-bit PNM decoder.
    const unsigned char pnm[] = {'P','5','\n','1',' ','1','\n','6','5','5','3','5','\n',255,255};
    attempts = 0; failAt = 0;
    image = stbi_load_from_memory(pnm, sizeof(pnm), &width, &height, &channels, 0);
    CHECK(image && width == 1 && height == 1 && channels == 1 && image[0] == 255, "16-bit PNM static-analysis path decodes correctly");
    const int pnmAttempts = attempts;
    stbi_image_free(image);
    CHECK(live.empty(), "PNM success frees every allocation");
    for (int failure = 1; failure <= pnmAttempts; ++failure) {
        attempts = 0; failAt = failure;
        image = stbi_load_from_memory(pnm, sizeof(pnm), &width, &height, &channels, 0);
        stbi_image_free(image);
        CHECK(live.empty(), "every PNM allocation failure frees decoded input");
        for (const auto& entry : live) std::free(entry.first);
        live.clear();
    }
    return TestHarness::finish("Image allocation failures including PNM");
}
