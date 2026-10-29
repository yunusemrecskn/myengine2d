#include "TestHarness.h"
#include "Editor/Shell/NativeMenu.h"
#import <AppKit/AppKit.h>

@interface OriginalCloseTarget : NSObject
@property(nonatomic) int calls;
- (void)performClose:(id)sender;
@end
@implementation OriginalCloseTarget
- (void)performClose:(id)sender { (void)sender; ++_calls; }
@end

int main() {
    const TestHarness::Init harness("Native editor close menu");
    @autoreleasepool {
        [NSApplication sharedApplication];
        NSMenu* originalMenu = NSApp.mainMenu;
        NSMenu* mainMenu = [[NSMenu alloc] initWithTitle:@"Test"];
        NSMenuItem* window = [[NSMenuItem alloc] initWithTitle:@"Window" action:nil keyEquivalent:@""];
        NSMenu* submenu = [[NSMenu alloc] initWithTitle:@"Window"];
        OriginalCloseTarget* original = [OriginalCloseTarget new];
        NSMenuItem* close = [[NSMenuItem alloc] initWithTitle:@"Close" action:@selector(performClose:) keyEquivalent:@"w"];
        close.target = original;
        close.keyEquivalentModifierMask = NSEventModifierFlagCommand;
        [submenu addItem:close]; window.submenu = submenu; [mainMenu addItem:window];
        NSApp.mainMenu = mainMenu;
        int first = 0, second = 0;
        EditorNativeMenu::setCloseHandler([&] { ++first; });
        CHECK(close.target != original && close.action != @selector(performClose:), "native Close uses editor document handler");
        CHECK([close.keyEquivalent isEqualToString:@"w"] && close.keyEquivalentModifierMask == NSEventModifierFlagCommand, "Cmd-W shortcut is preserved");
        [submenu performActionForItemAtIndex:0];
        CHECK(first == 1 && original.calls == 0, "native menu dispatches to editor without closing the window");
        EditorNativeMenu::setCloseHandler([&] { ++second; });
        [submenu performActionForItemAtIndex:0];
        CHECK(first == 1 && second == 1, "replacing the editor handler never invokes a stale callback");
        EditorNativeMenu::setCloseHandler({});
        CHECK(close.target == original && close.action == @selector(performClose:), "shutdown restores native action and target");
        [submenu performActionForItemAtIndex:0];
        CHECK(original.calls == 1 && second == 1, "shutdown detaches the editor callback");
        EditorNativeMenu::setCloseHandler({});
        CHECK(close.target == original, "repeated shutdown is safe");
        NSApp.mainMenu = [[NSMenu alloc] initWithTitle:@"No close item"];
        EditorNativeMenu::setCloseHandler([&] { ++second; });
        EditorNativeMenu::setCloseHandler({});
        CHECK(second == 1, "missing native Close menu is handled safely");
        NSApp.mainMenu = originalMenu;
    }
    return TestHarness::finish("Native editor close menu");
}
