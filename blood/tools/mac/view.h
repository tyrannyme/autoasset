// Compiled in the staged AppKit host to use the host's checked window handles.
#import <objc/runtime.h>

NSView *studio_mac_view(uint64_t handle) {
    BORROW_SHELL(s, handle);
    return s ? s->metal_view : nil;
}

@interface UiMetalView (AutoDesktop) <NSDraggingSource>
@property(strong) NSEvent *autoPress;
- (void)autoAttach:(NSWindow *)window;
@end

@implementation UiMetalView (AutoDesktop)
- (NSEvent *)autoPress { return objc_getAssociatedObject(self, @selector(autoPress)); }
- (void)setAutoPress:(NSEvent *)event {
    objc_setAssociatedObject(self, @selector(autoPress), event, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}
- (void)autoAttach:(NSWindow *)window {
    [self registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
    [NSWorkspace.sharedWorkspace.notificationCenter addObserver:self selector:@selector(autoRefresh:)
        name:NSWorkspaceDidWakeNotification object:nil];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(autoRefresh:)
        name:NSWindowDidChangeScreenNotification object:window];
}
- (void)autoRefresh:(NSNotification *)note {
    BORROW_SHELL(s, self.shellHandle);
    if (s && s->metal) on_icon_ready(s);
}
- (NSDragOperation)draggingSession:(NSDraggingSession *)session
    sourceOperationMaskForDraggingContext:(NSDraggingContext)context {
    return NSDragOperationCopy;
}
- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)info {
    NSArray *queue = objc_getAssociatedObject(self, @selector(performDragOperation:));
    NSArray *items = info.draggingPasteboard.pasteboardItems;
    BOOL file = info.draggingSource != self && queue.count < 8 && items.count > 0;
    for (NSPasteboardItem *item in items)
        if (![item.types containsObject:NSPasteboardTypeFileURL]) { file = NO; break; }
    objc_setAssociatedObject(self, @selector(draggingEntered:), file ? @(items.count) : nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    [self autoRefresh:nil];
    return file ? NSDragOperationCopy : NSDragOperationNone;
}
- (void)draggingExited:(id<NSDraggingInfo>)info {
    objc_setAssociatedObject(self, @selector(draggingEntered:), nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    [self autoRefresh:nil];
}
- (BOOL)performDragOperation:(id<NSDraggingInfo>)info {
    [self draggingExited:info];
    SEL key = @selector(performDragOperation:);
    NSMutableArray *queue = objc_getAssociatedObject(self, key);
    if (info.draggingSource == self || queue.count >= 8) return NO;
    NSMutableData *group = [NSMutableData data];
    for (NSPasteboardItem *item in info.draggingPasteboard.pasteboardItems) {
        NSString *name = [item stringForType:NSPasteboardTypeFileURL];
        NSURL *file = name ? [NSURL URLWithString:name] : nil;
        NSData *bytes = [file.path dataUsingEncoding:NSUTF8StringEncoding];
        if (!file.isFileURL || !file.path.isAbsolutePath || !bytes.length ||
            (file.host.length && [file.host caseInsensitiveCompare:@"localhost"] != NSOrderedSame) ||
            bytes.length > 131068 || group.length + bytes.length + 1 > 256000 ||
            memchr(bytes.bytes, 0, bytes.length)) return NO;
        [group appendData:bytes];
        [group appendBytes:"" length:1];
    }
    if (!group.length) return NO;
    if (!queue) {
        queue = [NSMutableArray array];
        objc_setAssociatedObject(self, key, queue, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    }
    [queue addObject:group];
    [self autoRefresh:nil];
    return YES;
}
@end
