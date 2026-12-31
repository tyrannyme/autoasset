"""Changes to Blood 0.0.28's staged native host only. Fail on upstream drift."""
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
