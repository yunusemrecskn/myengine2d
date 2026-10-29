#include "Editor/Shell/NativeMenu.h"
#import <AppKit/AppKit.h>
#include <utility>

namespace {
std::function<void()> closeHandler;
NSMenuItem* closeItem = nil;
id originalTarget = nil;
SEL originalAction = nullptr;

NSMenuItem* findCloseItem(NSMenu* menu) {
    for (NSMenuItem* item in menu.itemArray) {
        if (item.action == @selector(performClose:)) return item;
        if (item.submenu)
            if (NSMenuItem* found = findCloseItem(item.submenu)) return found;
    }
    return nil;
}
}

@interface MyEngineEditorCloseTarget : NSObject
- (void)closeDocument:(id)sender;
@end
@implementation MyEngineEditorCloseTarget
- (void)closeDocument:(id)sender {
    (void)sender;
    if (closeHandler) closeHandler();
}
@end

namespace EditorNativeMenu {
void setCloseHandler(std::function<void()> handler) {
    static MyEngineEditorCloseTarget* target = nil;
    @autoreleasepool {
        if (closeItem) {
            if (closeItem.target == target) {
                closeItem.target = originalTarget;
                closeItem.action = originalAction;
            }
            closeItem = nil;
            originalTarget = nil;
            target = nil;
        }
        closeHandler = std::move(handler);
        if (!closeHandler) return;
        NSMenuItem* item = findCloseItem(NSApp.mainMenu);
        if (!item) return;
        closeItem = item;
        originalTarget = item.target;
        originalAction = item.action;
        target = [MyEngineEditorCloseTarget new];
        item.target = target;
        item.action = @selector(closeDocument:);
    }
}
}
