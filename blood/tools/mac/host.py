"""Changes to Blood 0.0.30's staged native host only. Fail on upstream drift."""
from pathlib import Path
import shutil

def change(path, before, after):
    content = path.read_text()
    if content.count(before) != 1:
        raise SystemExit(f"Unexpected {path.name} near {before}")
    path.write_text(content.replace(before, after))

shell, = Path("native").glob("p*/mac/shell_mac.m")
metal = shell.with_name("metal_mac.m")
shutil.copyfile(Path(__file__).with_name("view.h"), shell.with_name("auto_view.h"))
change(shell, "@implementation UiMetalView\n", '''#include "auto_view.h"
@implementation UiMetalView
''')
change(shell, "mv.shellHandle = handle;", '''mv.shellHandle = handle;
        [mv autoAttach:win];''')
change(shell, "uint32_t btn = (t == NSEventTypeLeftMouseDown)", '''if (t == NSEventTypeLeftMouseDown)
                            ((UiMetalView *)dst->metal_view).autoPress = e;
                        uint32_t btn = (t == NSEventTypeLeftMouseDown)''')
change(shell, "} else if (t == NSEventTypeScrollWheel) {", '''} else if (t == NSEventTypeMagnify) {
                        inbox_push(dst, (HostEvent){.kind = UI_INBOX_EV_SCROLL,
                            .mods = UI_WHEEL_PRECISE | UI_MOD_CMD | translate_mods(e.modifierFlags),
                            .b = (int32_t)lround(log1p(fmax(-0.99, e.magnification)) * 1600.0), .t_ns = ts});
                    } else if (t == NSEventTypeScrollWheel) {''')
change(metal, "    if (!m || face < FACE_USER || face >= FACE_SLOTS || !spec || spec_len == 0 || spec_len > 4096) return false;", '''
    if (!m || face < FACE_USER || face >= FACE_SLOTS || !spec || !spec_len) return false;
    if (spec_len > 4096 || memchr(spec, 0, (size_t)spec_len)) {
        CFDataRef data = CFDataCreate(NULL, spec, spec_len);
        if (!data) return false;
        CTFontDescriptorRef desc = CTFontManagerCreateFontDescriptorFromData(data);
        CFRelease(data);
        if (!desc) return false;
        replace_face(m, (uint8_t)face, desc);
        return true;
    }''')

# A separate binary, so a missing test argument can never order a window front.
if __import__('os').environ.get("AUTO_MAC_CHECK") == "1":
    change(shell, "if (!start_hidden) blood_ui_set_visible(handle, 1);",
           Path(__file__).with_name("probe.h").read_text())
    change(shell, "initial_activation_policy(bundle.infoDictionary);",
           "NSApplicationActivationPolicyAccessory;")

change(shell, "@implementation UiAppDelegate\n", """__attribute__((weak)) int studio_mac_enqueue(NSData *data) { return 0; }
@implementation UiAppDelegate
- (void)application:(NSApplication *)app openFiles:(NSArray<NSString *> *)names {
    BOOL ok = YES;
    for (NSString *name in names)
        if (ok) ok = studio_mac_enqueue([name dataUsingEncoding:NSUTF8StringEncoding]);
    [app replyToOpenOrPrint:ok ? NSApplicationDelegateReplySuccess : NSApplicationDelegateReplyFailure];
}
""")

if __import__("os").environ.get("AUTO_MAC_CHECK") == "console":
    change(shell, '#include "auto_view.h"', '#include "auto_view.h"\n' +
           Path(__file__).with_name("console.h").read_text())
    change(shell, "if (!start_hidden) blood_ui_set_visible(handle, 1);", """
    if (!getenv("AUTO_TEST_CONSOLE")) _exit(40);
    NSDictionary *session = CFBridgingRelease(CGSessionCopyCurrentDictionary());
    if (![session[@"kCGSSessionUserIDKey"] isEqual:@(getuid())] ||
        [session[@"kCGSSessionOnConsoleKey"] boolValue] ||
        [session[@"CGSSessionScreenIsLocked"] boolValue]) _exit(40);
    blood_ui_set_visible(handle, 1);
    UiMetalView *target = (UiMetalView *)s->metal_view;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC),dispatch_get_main_queue(),^{
        test_console(target,handle);
    });""")
    change(shell, "[NSPasteboard.generalPasteboard stringForType:", "[test_board stringForType:")
    change(shell, "NSPasteboard *pb = NSPasteboard.generalPasteboard;", "NSPasteboard *pb = test_board;")

if __import__("os").environ.get("AUTO_MAC_CHECK") == "names":
    change(shell, "initial_activation_policy(bundle.infoDictionary);",
           "NSApplicationActivationPolicyAccessory;")
    change(shell, "if (!visible) {\n            shell_clear_pointer_latch(s);",
           "if (visible) return 1;\n        if (!visible) {\n            shell_clear_pointer_latch(s);")
    anchor = "    return ok;\n}\n\nuint64_t blood_ui_a11y_announce("
    change(shell, anchor, Path(__file__).with_name("button-names.h").read_text() + anchor)

change(shell, "} else if (is_extra_mouse) {", """} else if (is_extra_mouse && (e.buttonNumber == 3 || e.buttonNumber == 4)) {
                        if (t == NSEventTypeOtherMouseDown)
                            inbox_push(dst, (HostEvent){ .kind = 0x4155u, .a = e.buttonNumber == 3 ? -1 : 1, .t_ns = ts });
                    } else if (is_extra_mouse) {""")

if __import__("os").environ.get("AUTO_MAC_CHECK") == "travel":
    change(shell, "initial_activation_policy(bundle.infoDictionary);",
           "NSApplicationActivationPolicyAccessory;")
    change(shell, "if (!visible) {\n            shell_clear_pointer_latch(s);",
           "if (visible) return 1;\n        if (!visible) {\n            shell_clear_pointer_latch(s);")
    change(shell, "if (!start_hidden) blood_ui_set_visible(handle, 1);", """
    // Post into this application's queue only. A hidden window cannot be hit-tested.
    NSWindow *testWindow = s->window;
    for (int i = 0; i < 2; i++) {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (2+i)*NSEC_PER_SEC),dispatch_get_main_queue(),^{
            CGEventRef wheel = CGEventCreateScrollWheelEvent(NULL, i ? kCGScrollEventUnitPixel : kCGScrollEventUnitLine,
                1, i ? 24 : -2);
            CGEventSetLocation(wheel, CGPointMake(380, NSMaxY(NSScreen.screens.firstObject.frame)-260));
            NSEvent *e = [NSEvent eventWithCGEvent:wheel];
            CFRelease(wheel);
            fprintf(stderr,"wheel precise=%d dy=%g\\n",e.hasPreciseScrollingDeltas,e.scrollingDeltaY);
            [NSApp postEvent:e atStart:NO];
        });
    }
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC),dispatch_get_main_queue(),^{
        for (NSNumber *button in @[@3,@3,@4]) {
            for (int i = 0; i < 2; i++) {
                CGEventRef event = CGEventCreateMouseEvent(NULL, i ? kCGEventOtherMouseUp : kCGEventOtherMouseDown,
                    CGPointMake(12,12), (CGMouseButton)button.intValue);
                NSEvent *e = [NSEvent eventWithCGEvent:event];
                CFRelease(event);
                [NSApp postEvent:e atStart:NO];
            }
        }
        for (NSString *key in @[@"[",@"]"]) {
            [NSApp postEvent:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint
                modifierFlags:NSEventModifierFlagCommand timestamp:NSProcessInfo.processInfo.systemUptime
                windowNumber:testWindow.windowNumber context:nil characters:key charactersIgnoringModifiers:key
                isARepeat:NO keyCode:[key isEqual:@"["] ? 33 : 30] atStart:NO];
        }
    });""")
    change(shell, "borrow_shell_for_nswindow(e.window, &dst_handle);",
           """borrow_shell_for_nswindow((t == NSEventTypeOtherMouseDown || t == NSEventTypeOtherMouseUp || t == NSEventTypeScrollWheel)
                        ? NSApp.windows.firstObject : e.window, &dst_handle);""")
