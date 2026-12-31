#include <unistd.h>
#import <AppKit/AppKit.h>
#import <objc/runtime.h>

__attribute__((weak)) NSView *studio_mac_view(uint64_t h) { return nil; }
static NSView *view(uint64_t host) {
    return host ? studio_mac_view(host) : nil;
}

@protocol AutoSource <NSDraggingSource>
@property(strong) NSEvent *autoPress;
@end

int studio_still(void) {
    return NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion;
}
int studio_window(uint64_t host, int action) {
    NSView<AutoSource> *v = (id)view(host);
    NSWindow *w = v.window;
    if (!w) return 0;
    switch (action) {
    case 1:
        if (!v.autoPress) return 0;
        [w performWindowDragWithEvent:v.autoPress];
        break;
    case 3: [w miniaturize:nil]; break;
    case 4: [w zoom:nil]; break;
    case 5: [w performClose:nil]; break;
    case 6: [w toggleFullScreen:nil]; break;
    case 20: return w.isZoomed;
    default: return 0; // macOS owns the resize edges.
    }
    return 1;
}

static int path_bytes(NSString *path, void *out, size_t cap) {
    NSData *bytes = [path dataUsingEncoding:NSUTF8StringEncoding];
    if (!bytes.length || bytes.length > cap || !out) return -2;
    memcpy(out, bytes.bytes, bytes.length);
    return (int)bytes.length;
}

static NSSavePanel *panel;
#ifdef AUTO_CONSOLE_TEST
int studio_cancel_panel(void) {
    if (!panel) return 0;
    [panel cancel:nil];
    return 1;
}
#endif
static NSString *selection;
static int status;

int studio_portal(int mode, const char *name, size_t n) {
    if (panel || status || mode < 0 || mode > 2) return 0;
    if (mode == 1) {
        panel = [NSSavePanel savePanel];
        if (n) panel.nameFieldStringValue = [[NSString alloc] initWithBytes:name length:n
            encoding:NSUTF8StringEncoding] ?: @"";
    } else {
        NSOpenPanel *open = [NSOpenPanel openPanel];
        open.canChooseDirectories = mode == 2;
        open.canChooseFiles = mode == 0;
        open.allowsMultipleSelection = NO;
        panel = open;
    }
    void (^finish)(NSModalResponse) = ^(NSModalResponse response) {
        selection = response == NSModalResponseOK ? panel.URL.path : nil;
        status = response == NSModalResponseCancel ? -1 : (selection ? 1 : -2);
        panel = nil;
    };
    if (NSApp.keyWindow) [panel beginSheetModalForWindow:NSApp.keyWindow completionHandler:finish];
    else [panel beginWithCompletionHandler:finish];
    return 1;
}

int studio_result(void *out, size_t cap) {
    int result = status == 1 ? path_bytes(selection, out, cap) : status;
    status = 0;
    selection = nil;
    return result;
}

int studio_files_over(uint64_t host) {
    NSView *v = view(host);
    return v ? [objc_getAssociatedObject(v, @selector(draggingEntered:)) intValue] : 0;
}
int studio_file_over(uint64_t host) { return studio_files_over(host) > 0; }

static int take_drop(uint64_t host, void *out, size_t cap, BOOL many) {
    NSView *v = view(host);
    if (!v) return 0;
    NSMutableArray *queue = objc_getAssociatedObject(v, @selector(performDragOperation:));
    NSData *group = queue.firstObject;
    if (!group) return 0;
    size_t size = many ? group.length : strlen(group.bytes);
    if (!out || size > cap) return -(int)size;
    memcpy(out, group.bytes, size);
    [queue removeObjectAtIndex:0];
    return (int)size;
}
int studio_take(uint64_t host, void *out, size_t cap) { return take_drop(host, out, cap, NO); }
int studio_take_many(uint64_t host, void *out, size_t cap) { return take_drop(host, out, cap, YES); }

int studio_drag_many(uint64_t host, const char *data, size_t size) {
    NSView<AutoSource> *v = (id)view(host);
    NSEvent *event = v.autoPress;
    if (!event || !data || !size || size > 256000 || data[size-1]) return 0;
    NSMutableArray *items = [NSMutableArray array];
    NSPoint origin = [v convertPoint:event.locationInWindow fromView:nil];
    for (size_t pos = 0; pos < size;) {
        size_t len = strlen(data + pos);
        if (!len || data[pos] != '/') return 0;
        NSString *path = [[NSString alloc] initWithBytes:data + pos length:len encoding:NSUTF8StringEncoding];
        if (!path) return 0;
        NSURL *url = [NSURL fileURLWithPath:path];
        NSDraggingItem *item = [[NSDraggingItem alloc] initWithPasteboardWriter:url];
        [item setDraggingFrame:NSMakeRect(origin.x - 16, origin.y - 16, 32, 32)
            contents:[NSWorkspace.sharedWorkspace iconForFile:path]];
        [items addObject:item];
        pos += len + 1;
    }
    v.autoPress = nil;
    return [v beginDraggingSessionWithItems:items event:event source:v] != nil;
}

int studio_drag(uint64_t host, const char *file, size_t len) {
    if (!file || !len || len > 131068 || memchr(file, 0, len)) return 0;
    char *copy = strndup(file, len);
    int result = studio_drag_many(host, copy, len + 1);
    free(copy);
    return result;
}

// Finder dispatches open documents to the app delegate. Command-line starts
// use the same main-thread queue, with a separate port per profile.
static NSMutableArray<NSData *> *inbox;
static CFMessagePortRef owner;

int studio_mac_enqueue(NSData *data) {
    if (data.length >= 65536 || inbox.count >= 64) return 0;
    const char *bytes = data.bytes;
    if (data.length && (*bytes != '/' || memchr(bytes, 0, data.length) ||
        ![[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding])) return 0;
    if (!inbox) inbox = [NSMutableArray array];
    [inbox addObject:[data copy]];
    return 1;
}
static CFDataRef deliver(CFMessagePortRef port, SInt32 tag, CFDataRef message, void *unused) {
    UInt8 ok = studio_mac_enqueue((__bridge NSData *)message);
    return CFDataCreate(NULL, &ok, 1);
}
int studio_launch(const char *key, size_t n, const char *file, size_t len) {
    if (owner || !n || n > 64 || len >= 65536 || (len && (!file || *file != '/' ||
        memchr(file, 0, len)))) return 0;
    for (size_t i = 0; i < n; i++)
        if (!key[i] || !strchr("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-",key[i])) return 0;
    NSString *name = [NSString stringWithFormat:@"auto.desktop.%u.%.*s",getuid(),(int)n,key];
    CFStringRef channel = (__bridge CFStringRef)name;
    owner = CFMessagePortCreateLocal(NULL, channel, deliver, NULL, NULL);
    if (owner) {
        CFRunLoopSourceRef src = CFMessagePortCreateRunLoopSource(NULL, owner, 0);
        if (!src) { CFRelease(owner); owner = NULL; return 0; }
        CFRunLoopAddSource(CFRunLoopGetMain(), src, kCFRunLoopCommonModes);
        CFRelease(src);
        return 1;
    }
    CFMessagePortRef peer = CFMessagePortCreateRemote(NULL, channel);
    if (!peer) return 0;
    CFDataRef data = CFDataCreate(NULL, (const UInt8 *)file, len), reply = NULL;
    SInt32 result = CFMessagePortSendRequest(peer, 1, data, 2, 2, kCFRunLoopDefaultMode, &reply);
    int ok = !result && reply && CFDataGetLength(reply)==1 && CFDataGetBytePtr(reply)[0];
    if (reply) CFRelease(reply);
    CFRelease(data);
    CFRelease(peer);
    return ok ? 2 : 0;
}
int studio_next_open(void *out, size_t cap) {
    NSData *head = inbox.firstObject;
    if (!head || !out || head.length >= cap) return 0;
    if (head.length) memcpy(out, head.bytes, head.length);
    ((char *)out)[head.length] = 0;
    [inbox removeObjectAtIndex:0];
    return (int)head.length + 1;
}
int studio_activate(uint64_t host, int check) {
    NSWindow *w = view(host).window;
    if (!w) return 0;
    if (w.keyWindow && NSApp.active) return 1;
    if (check) return 0;
    if (w.miniaturized) [w deminiaturize:nil];
    [w makeKeyAndOrderFront:nil];
    [NSApp activate];
    return w.keyWindow && NSApp.active ? 1 : 2;
}

static NSPasteboard *copy_board(void) {
#ifdef AUTO_PRIVATE_BOARD
    static NSPasteboard *test;
    if (!test) test=NSPasteboard.pasteboardWithUniqueName;
    return test;
#else
    return NSPasteboard.generalPasteboard;
#endif
}
uint64_t studio_stamp(uint64_t host) {
    return view(host) ? (uint64_t)copy_board().changeCount+1 : 0;
}
int studio_forms(uint64_t host,uint64_t stamp,const uint8_t *text,size_t len,
                 const uint8_t *svg,size_t ns,const uint8_t *png,size_t np) {
    if (!stamp || !len) return 0;
    NSPasteboardItem *item=[NSPasteboardItem new];
    if (![item setData:[NSData dataWithBytes:text length:len] forType:NSPasteboardTypeString] ||
        (ns && ![item setData:[NSData dataWithBytes:svg length:ns] forType:@"public.svg-image"]) ||
        (np && ![item setData:[NSData dataWithBytes:png length:np] forType:NSPasteboardTypePNG])) return 0;
    NSPasteboard *board=copy_board();
    if (studio_stamp(host)!=stamp) return 0;
    [board clearContents];
    return [board writeObjects:@[item]];
}
#ifdef AUTO_PRIVATE_BOARD
NSPasteboard *studio_test_board(void) { return copy_board(); }
#endif
