// Interpose the extension loader in this test process. A real SDL GL context
// exists, but no modern entry points have been loaded: exactly the boundary
// an old/incomplete driver must reject without calling a null GL function.
#include <GL/glew.h>
#include "TestHarness.h"
#include "Platform/Window.h"

static int loaderCalls = 0;
extern "C" GLenum GLEWAPIENTRY glewInit(void) {
    ++loaderCalls;
    __GLEW_VERSION_3_3 = GL_FALSE;
    return GLEW_OK;
}

int main() {
    const TestHarness::Init harness("Incomplete OpenGL initialization");
    for (int attempt = 0; attempt < 2; ++attempt) {
        Window window;
        const bool initialized = window.init("Incomplete GL startup", 64, 64, false, false,
                                             RenderBackend::OpenGL, false);
        CHECK(loaderCalls == attempt + 1, "real GL context reaches the interposed extension loader");
        CHECK(!initialized && !window.isOpen() && window.getDevice() == nullptr,
              "unsupported GL functions are rejected before modern GL resource creation");
        window.shutdown();
        window.shutdown();
        CHECK(window.getSDLWindow() == nullptr, "partial GL shutdown is safe and idempotent");
    }
    return TestHarness::finish("Incomplete OpenGL initialization");
}
