// Only for the disposable, opt-in console test. No global event posting.
extern uint64_t blood_ui_clipboard_read(uint64_t, uint8_t *, uint64_t);
extern uint64_t blood_ui_clipboard_write(uint64_t, const uint8_t *, uint64_t);
extern int studio_cancel_panel(void);
extern int studio_portal(int, const char *, size_t);
extern int studio_result(void *, size_t);
extern int studio_file_over(uint64_t);
extern int studio_take(uint64_t, void *, size_t);
static NSPasteboard *test_board;
@interface AutoDrop : NSObject
@end
@implementation AutoDrop
- (NSPasteboard *)draggingPasteboard { return test_board; }
- (id)draggingSource { return nil; }
@end

static void test_panel(NSWindow *win, int mode) {
    if (mode < 0) {
        [test_board releaseGlobally];
        [win orderOut:nil];
        fprintf(stderr,"Open, save and folder sheets cancelled, window hidden=%d\n", !win.visible);
        _exit(win.visible ? 54 : 0);
    }
    if (!studio_portal(mode,"example.txt",11)) _exit(50);
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC),dispatch_get_main_queue(),^{
        if (!studio_cancel_panel()) _exit(51);
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC),dispatch_get_main_queue(),^{
            char path[128];
            if (studio_result(path,sizeof path)!=-1) _exit(52);
            test_panel(win,mode-1);
        });
    });
}
static void test_console(UiMetalView *view, uint64_t handle) {
    NSWindow *w = view.window;
    if (!w.visible || !w.keyWindow || ![w standardWindowButton:NSWindowCloseButton].enabled) _exit(41);
    test_board = [NSPasteboard pasteboardWithUniqueName];
    const char *mark = "桜🌊";
    uint8_t bytes[256];
    blood_ui_clipboard_write(handle,(const uint8_t *)mark,strlen(mark));
    if (blood_ui_clipboard_read(handle,bytes,sizeof bytes)!=strlen(mark) ||
        memcmp(bytes,mark,strlen(mark))) _exit(42);
    [test_board clearContents];
    NSURL *url = [NSURL fileURLWithPath:[NSFileManager.defaultManager.currentDirectoryPath
        stringByAppendingPathComponent:@"build/console"]];
    [test_board writeObjects:@[url]];
    id drag = [AutoDrop new];
    if (![view draggingEntered:drag] || !studio_file_over(handle)) _exit(43);
    [view draggingExited:drag];
    if (studio_file_over(handle) || ![view draggingEntered:drag] ||
        ![view performDragOperation:drag] || studio_file_over(handle)) _exit(43);
    int n = studio_take(handle,bytes,sizeof bytes);
    if (n!=strlen(url.path.UTF8String) || memcmp(bytes,url.path.UTF8String,n)) _exit(44);
    for (int up=0; up<2; up++) {
        NSEvent *e = [NSEvent keyEventWithType:up?NSEventTypeKeyUp:NSEventTypeKeyDown
            location:NSZeroPoint modifierFlags:NSEventModifierFlagCommand
            timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:w.windowNumber
            context:nil characters:@"k" charactersIgnoringModifiers:@"k" isARepeat:NO keyCode:kVK_ANSI_K];
        [NSApp postEvent:e atStart:NO];
    }
    fprintf(stderr,"Visible key window, private clipboard and file drop passed, posted Command-K\n");
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC),dispatch_get_main_queue(),^{
        test_panel(w,2);
    });
}
