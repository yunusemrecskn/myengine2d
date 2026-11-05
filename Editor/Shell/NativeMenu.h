#pragma once
#include <functional>

// macOS handles the native Window > Close shortcut before SDL sees a key.
// Route that menu action through the editor's document-close policy.
namespace EditorNativeMenu {
#if defined(__APPLE__)
void setCloseHandler(std::function<void()> handler);
#else
inline void setCloseHandler(std::function<void()>) {}
#endif
}
