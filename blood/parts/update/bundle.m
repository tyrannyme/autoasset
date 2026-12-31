// Download an archive, never mount the disk image or install a helper.
#import <Foundation/Foundation.h>
#import <Security/Security.h>
#include <spawn.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
extern char **environ;

int au_bundle_open(char *path, size_t cap, char *channel, size_t limit) {
    @autoreleasepool {
        NSBundle *app = NSBundle.mainBundle;
        NSString *root = app.bundlePath;
        if (![root hasSuffix:@".app"] || !root.isAbsolutePath ||
            ![app.executablePath isEqual:[root stringByAppendingString:@"/Contents/MacOS/window"]]) return 0;
        NSString *config = [root stringByAppendingString:@"/Contents/Resources/channel.json"];
        return [root getFileSystemRepresentation:path maxLength:cap] &&
               [config getFileSystemRepresentation:channel maxLength:limit];
    }
}

int au_bundle_hash(const unsigned char *sum, const char *expected) {
    @autoreleasepool {
        NSString *hash = [[NSData dataWithBytes:sum length:64] base64EncodedStringWithOptions:0];
        return !memcmp(hash.UTF8String,expected,88);
    }
}

static BOOL extract(const char *archive, NSString *dir) {
    // bsdtar's default path checks reject .. and writes through symlinks.
    char *args[] = {"/usr/bin/tar","-xf",(char *)archive,"-C",(char *)dir.fileSystemRepresentation,
                    "--no-same-owner","--no-same-permissions","--no-xattrs",NULL};
    pid_t pid;
    if (posix_spawn(&pid,args[0],NULL,NULL,args,environ)) return NO;
    int status;
    while (waitpid(pid,&status,0)<0) if (errno!=EINTR) return NO;
    return WIFEXITED(status) && WEXITSTATUS(status)==0;
}

static BOOL valid_code(NSString *path) {
    SecStaticCodeRef old = NULL, next = NULL;
    SecRequirementRef requirement = NULL;
    CFDictionaryRef info = NULL;
    BOOL ok = NO;
    if (SecStaticCodeCreateWithPath((__bridge CFURLRef)NSBundle.mainBundle.bundleURL,0,&old) ||
        SecStaticCodeCreateWithPath((__bridge CFURLRef)[NSURL fileURLWithPath:path],0,&next) ||
        SecCodeCopySigningInformation(old,kSecCSSigningInformation,&info)) goto done;
    // Ad hoc builds have no persistent signing identity. A Developer ID
    // install must also satisfy the installed app's designated requirement.
    if (!([((__bridge NSDictionary *)info)[(__bridge NSString *)kSecCodeInfoFlags] unsignedIntValue] & kSecCodeSignatureAdhoc)
        && SecCodeCopyDesignatedRequirement(old,0,&requirement)) goto done;
    ok = SecStaticCodeCheckValidity(next,kSecCSStrictValidate | kSecCSCheckNestedCode |
        kSecCSCheckAllArchitectures,requirement)==errSecSuccess;
done:
    if (info) CFRelease(info);
    if (requirement) CFRelease(requirement);
    if (next) CFRelease(next);
    if (old) CFRelease(old);
    return ok;
}

static NSDictionary *config(NSString *path) {
    NSData *data = [NSData dataWithContentsOfFile:[path stringByAppendingString:@"/Contents/Resources/channel.json"]];
    id value = data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
    return [value isKindOfClass:NSDictionary.class] ? value : nil;
}

static BOOL install(NSString *root, NSString *dir, NSString *url, const char *token, int restart,
                    int (*current)(void), BOOL *keepBackup) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSArray *items = [fm contentsOfDirectoryAtPath:dir error:nil];
    if (items.count!=1 || ![items.firstObject hasSuffix:@".app"]) return NO;
    NSString *next = [dir stringByAppendingPathComponent:items.firstObject];
    for (NSString *relative in [fm enumeratorAtPath:dir]) {
        NSString *file = [dir stringByAppendingPathComponent:relative];
        struct stat st;
        if (lstat(file.fileSystemRepresentation,&st) ||
            !(S_ISDIR(st.st_mode) || (S_ISREG(st.st_mode) && st.st_nlink==1))) return NO;
    }
    NSDictionary *old = config(root), *channel = config(next);
    NSDictionary *plist = [NSDictionary dictionaryWithContentsOfFile:
        [next stringByAppendingString:@"/Contents/Info.plist"]];
    NSString *version = channel[@"version"];
    if (![version isKindOfClass:NSString.class] || ![channel[@"id"] isEqual:old[@"id"]] ||
        ![channel[@"base"] isEqual:old[@"base"]] || ![plist[@"CFBundleIdentifier"] isEqual:old[@"id"]] ||
        ![plist[@"CFBundleExecutable"] isEqual:@"window"] ||
        ![plist[@"CFBundleShortVersionString"] isEqual:version] ||
        ![url isEqual:
           [NSString stringWithFormat:@"%@/download/v%@/%@",old[@"base"],version,url.lastPathComponent]] ||
        ![fm isExecutableFileAtPath:[next stringByAppendingString:@"/Contents/MacOS/window"]] ||
        !valid_code(next) || !current()) return NO;
    if (restart && setenv("AUTO_REOPEN",token,1)) return NO;
    if (renamex_np(next.fileSystemRepresentation,root.fileSystemRepresentation,RENAME_SWAP)) return NO;
    if (restart) {
        const char *exe = [root stringByAppendingString:@"/Contents/MacOS/window"].fileSystemRepresentation;
        char *args[] = {(char *)exe,NULL};
        pid_t child;
        if (posix_spawn(&child,exe,NULL,NULL,args,environ)) {
            if (renamex_np(next.fileSystemRepresentation,root.fileSystemRepresentation,RENAME_SWAP))
                *keepBackup = YES;
            return NO;
        }
    }
    return YES;
}

int au_bundle_install(const char *path, const char *archive, const char *url, const char *token,
                      int restart, int (*current)(void)) {
    @autoreleasepool {
        char scratch[PATH_MAX];
        if (snprintf(scratch,sizeof scratch,"%s.stage-XXXXXX",path)>=sizeof scratch || !mkdtemp(scratch)) return 0;
        NSString *dir = [NSString stringWithUTF8String:scratch];
        BOOL keepBackup = NO;
        BOOL ok = extract(archive,dir) && install(@(path),dir,@(url),token,restart,current,&keepBackup);
        if (!keepBackup) [NSFileManager.defaultManager removeItemAtPath:dir error:nil];
        return keepBackup ? 3 : ok;
    }
}
