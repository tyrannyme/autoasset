// Diagnostic build of tests.feel only. Read the same objects VoiceOver queries.
    if (s->window.visible) _exit(31);
    if (ok && node_count) {
        NSMutableArray *todo = [[(UiMetalView *)s->metal_view accessibilityChildren] mutableCopy];
        NSMutableSet *found = [NSMutableSet set];
        while (todo.count) {
            id node = todo.lastObject;
            [todo removeLastObject];
            NSString *name = [node accessibilityTitle] ?: [node accessibilityLabel];
            if (name && [@[@"Menu",@"Undo",@"Redo"] containsObject:name]) {
                BOOL enabled = [node isAccessibilityEnabled];
                fprintf(stderr,"%s enabled=%d\n",name.UTF8String,enabled);
                if (![[node accessibilityRole] isEqual:NSAccessibilityButtonRole] ||
                    enabled == [name isEqual:@"Redo"] || [found containsObject:name]) _exit(32);
                [found addObject:name];
            }
            NSArray *children = [node accessibilityChildren];
            if (children) [todo addObjectsFromArray:children];
        }
        if (found.count==3) _exit(0);
    }
