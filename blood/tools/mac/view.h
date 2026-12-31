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
    BOOL file = [info draggingSource] != self &&
        [[info draggingPasteboard] availableTypeFromArray:@[NSPasteboardTypeFileURL]];
    objc_setAssociatedObject(self, @selector(draggingEntered:), file ? @YES : nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    [self autoRefresh:nil];
    return file ? NSDragOperationCopy : NSDragOperationNone;
}
- (void)draggingExited:(id<NSDraggingInfo>)info {
    objc_setAssociatedObject(self, @selector(draggingEntered:), nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    [self autoRefresh:nil];
}
- (BOOL)performDragOperation:(id<NSDraggingInfo>)info {
    [self draggingExited:info];
    NSArray *files = [info.draggingPasteboard readObjectsForClasses:@[NSURL.class]
        options:@{NSPasteboardURLReadingFileURLsOnlyKey:@YES}];
    NSURL *file = files.firstObject;
    if (!file.isFileURL || !file.path.length) return NO;
    objc_setAssociatedObject(self, @selector(performDragOperation:), file.path, OBJC_ASSOCIATION_COPY_NONATOMIC);
    [self autoRefresh:nil];
    return YES;
}
@end
