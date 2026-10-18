#include "Editor/Tools/NativeFileDialog.h"

#import <AppKit/AppKit.h>

namespace {

std::optional<std::filesystem::path> choose(const std::string& title,
                                             const std::filesystem::path& initial,
                                             bool foldersOnly) {
    @autoreleasepool {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.title = [NSString stringWithUTF8String:title.c_str()];
        panel.canChooseDirectories = foldersOnly ? YES : NO;
        panel.canChooseFiles = foldersOnly ? NO : YES;
        panel.allowsMultipleSelection = NO;
        panel.resolvesAliases = YES;
        panel.treatsFilePackagesAsDirectories = NO;
        panel.prompt = foldersOnly ? @"Projeyi Aç" : @"Projeye Ekle";

        if (!initial.empty()) {
            NSString* path = [NSString stringWithUTF8String:initial.string().c_str()];
            if (path) panel.directoryURL = [NSURL fileURLWithPath:path isDirectory:YES];
        }

        [NSApp activateIgnoringOtherApps:YES];
        if ([panel runModal] != NSModalResponseOK || panel.URL == nil)
            return std::nullopt;

        const char* utf8 = panel.URL.path.fileSystemRepresentation;
        return utf8 ? std::optional<std::filesystem::path>(utf8) : std::nullopt;
    }
}

} // namespace

namespace NativeFileDialog {
std::optional<std::filesystem::path> chooseFolder(
    const std::string& title, const std::filesystem::path& initialDirectory) {
    return choose(title, initialDirectory, true);
}
std::optional<std::filesystem::path> chooseFile(
    const std::string& title, const std::filesystem::path& initialDirectory) {
    return choose(title, initialDirectory, false);
}
} // namespace NativeFileDialog
