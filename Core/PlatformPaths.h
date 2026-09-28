#pragma once

#include <filesystem>

// Platform-specific process and bundle paths.  Keeping these queries in one
// place prevents Linux-only paths such as /proc/self/exe from leaking into
// editor/runtime code.
namespace PlatformPaths {

// Absolute, normalized path of the currently running executable.  Returns an
// empty path only when the operating system query fails.
std::filesystem::path executablePath();

// Parent directory of executablePath(), or an empty path on failure.
std::filesystem::path executableDirectory();

// macOS .app: Contents/Resources when present.  Other layouts/platforms:
// executableDirectory().
std::filesystem::path resourceDirectory();

} // namespace PlatformPaths
