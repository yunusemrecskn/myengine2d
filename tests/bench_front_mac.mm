// Ölçüm penceresini, uygulama etkin olmasa da öne getirir (Godot'nun kendi
// penceresine yaptığı gibi). Arkada kalan pencereyi macOS örtülü sayar ve
// sunumu ekran hızına (60 Hz) kısar: ölçüm motoru değil masaüstünü ölçerdi.
#import <AppKit/AppKit.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>

void benchBringWindowToFront(SDL_Window* window) {
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(window, &info) || info.subsystem != SDL_SYSWM_COCOA) return;
    NSWindow* ns = info.info.cocoa.window;
    [NSApp activateIgnoringOtherApps:YES];
    [ns setLevel:NSFloatingWindowLevel];   // ölçüm boyunca diğer pencerelerin üstünde
    [ns orderFrontRegardless];
}
