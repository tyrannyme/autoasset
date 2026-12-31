    // This runs inside blood_ui_open in a disposable diagnostic binary.
    // Never order the window front, open a panel, or use the system clipboard.
    @autoreleasepool {
        UiMetalView *view = (UiMetalView *)s->metal_view;
        NSWindow *w = view.window;
        if (!w || w.visible || ![view.layer isKindOfClass:CAMetalLayer.class]) _exit(21);
        for (NSUInteger i = 0; i < 3; ++i)
            if (![w standardWindowButton:(NSWindowButton)i]) _exit(22);
        if (![g_edit_menu itemWithTitle:@"Copy"] || ![NSApp.windowsMenu itemWithTitle:@"Minimize"]) _exit(23);
        if (!(translate_mods(NSEventModifierFlagCommand) & UI_MOD_CMD)) _exit(24);
        if (![view.registeredDraggedTypes containsObject:NSPasteboardTypeFileURL]) _exit(25);
        if (![view conformsToProtocol:@protocol(NSTextInputClient)]) _exit(26);
        NSRange none = NSMakeRange(NSNotFound, 0);
        for (NSString *text in @[@"é", @"👩🏽‍🎨", @"日本語", @"한글", @"中文"]) {
            [view setMarkedText:@"x" selectedRange:NSMakeRange(1,0) replacementRange:none];
            if (!view.hasMarkedText) _exit(27);
            [view insertText:text replacementRange:none];
            uint8_t out[80];
            size_t n = ui_ime_commit_queue_pop(&s->ime_commits, out, sizeof out);
            if (view.hasMarkedText || n != strlen(text.UTF8String) ||
                memcmp(text.UTF8String,out,n)) _exit(28);
        }
        [view autoRefresh:nil];
        if (w.visible || !s->a11y) _exit(29);
        fprintf(stderr,"Hidden NSWindow, CAMetalLayer, scale %.1f, %ld menus, traffic lights, Command, drop registration, accessibility bridge and five IME commits passed\n",
            w.backingScaleFactor,(long)NSApp.mainMenu.numberOfItems);
        _exit(0);
    }
