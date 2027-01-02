// The Mac's share of trash.c.
#import <AppKit/AppKit.h>
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>

int studio_trash_exists(const char *path) {
    struct stat s;
    return !lstat(path, &s) || (errno != ENOENT && errno != ENOTDIR);
}
int studio_trash_about(const char *path, long long *when, long long *size) {
    struct stat s;
    if (lstat(path, &s)) return errno == EPERM || errno == EACCES ? -1 : 0;
    *when = s.st_mtime;
    *size = S_ISDIR(s.st_mode) ? 0 : s.st_size;
    return 1;
}
int studio_trash_move(const char *from, const char *to) {
    if (!renamex_np(from, to, RENAME_EXCL)) return 1;
    // Some file systems can't promise it.
    if (errno != ENOTSUP && errno != EINVAL) return 0;
    if (studio_trash_exists(to)) {
        errno = EEXIST;
        return 0;
    }
    return !rename(from, to);
}
void studio_trash_forget(const char *place) { (void)place; }
char *studio_trash_one(const char *path, const char *folder) {
    @autoreleasepool {
        NSString *from = [NSString stringWithUTF8String:path];
        if (!from.absolutePath || !studio_trash_exists(path)) return NULL;
        if (!folder) {
            // A disk without a trash gives an error here, and nothing is deleted.
            NSURL *now = nil;
            if (![NSFileManager.defaultManager trashItemAtURL:[NSURL fileURLWithPath:from] resultingItemURL:&now error:nil] || !now) return NULL;
            return strdup(now.fileSystemRepresentation);
        }
        NSString *to = [NSString stringWithUTF8String:folder], *name = from.lastPathComponent;
        [NSFileManager.defaultManager createDirectoryAtPath:to withIntermediateDirectories:YES attributes:nil error:nil];
        for (int i = 1; i < 10000; i++) {
            const char *place = [to stringByAppendingPathComponent:i == 1 ? name : [NSString stringWithFormat:@"%d %@", i, name]].fileSystemRepresentation;
            if (studio_trash_move(path, place)) return strdup(place);
            if (errno != EEXIST) break;
        }
        return NULL;
    }
}
int studio_show(const char *path, size_t n) {
    @autoreleasepool {
        NSString *file = n && !memchr(path, 0, n) ? [[NSString alloc] initWithBytes:path length:n encoding:NSUTF8StringEncoding] : nil;
        if (!file.absolutePath || !studio_trash_exists(file.fileSystemRepresentation)) return 0;
        [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[[NSURL fileURLWithPath:file]]];
        return 1;
    }
}
