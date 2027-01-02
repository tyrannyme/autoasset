// The person's own trash, and the way back from it. Everything goes or nothing does: when one can't, those before it return.
// Each system has the same few steps below: put one there, and move one without ever writing over another.
// AUTO_TRASH_FOLDER names a folder that stands in for the trash, so that a test never touches a real one. A window script
// without it moves nothing.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int studio_scripted(void);
// Where it went, for the caller to free, or NULL when it's still in its place.
char *studio_trash_one(const char *path, const char *folder);
// 1 when it moved. 0 also when something is in the way.
int studio_trash_move(const char *from, const char *to);
// Forget what the trash noted about one that has returned.
void studio_trash_forget(const char *place);
int studio_trash_exists(const char *path);
// Whether a program may take something out of its folder, as far as that can be told beforehand.
int studio_trash_may(const char *path);
// When it was changed, and how large a file is. 1 said, 0 it isn't there, -1 the system doesn't let us look.
int studio_trash_about(const char *path, long long *changed, long long *size);
// What AUTO_TRASH_FOLDER says, for the caller to free, or NULL.
char *studio_trash_stand_in(void);

// How many strings, each with its zero, or 0 if that isn't what it holds.
static size_t count(const char *list, size_t n) {
    if (!n || list[n-1]) return 0;
    size_t all = 0;
    for (size_t i = 0; i < n; i += strlen(list+i)+1) {
        if (!list[i]) return 0;
        all++;
    }
    return all;
}
static const char **split(const char *list, size_t n) {
    size_t all = count(list, n);
    const char **paths = all ? calloc(all, sizeof *paths) : NULL;
    for (size_t i = 0; paths && i < all; i++) {
        paths[i] = list;
        list += strlen(list)+1;
    }
    return paths;
}

// Every place is written as CHANGED.SIZE:PATH. Somebody may come back another day, and by then something else can have that name in
// the trash. What is noted is taken before it goes: a Mac can forbid a program to look at what it has just put there.
typedef struct { long long when, size; } About;
static char *marked(const char *place, About a) {
    char *text = malloc(strlen(place)+64);
    if (text) sprintf(text, "%lld.%lld:%s", a.when, a.size, place);
    return text;
}
static const char *unmarked(const char *text) {
    const char *at = strchr(text, ':');
    return at ? at+1 : "";
}
// Where nobody may look, moving it will show.
static int still_there(const char *text) {
    About a;
    int told = studio_trash_about(unmarked(text), &a.when, &a.size);
    if (told <= 0) return told < 0;
    char *now = marked(unmarked(text), a);
    int same = now && !strcmp(now, text);
    free(now);
    return same;
}

static _Thread_local char *places;
static _Thread_local size_t length;
// Returns how many bytes studio_trashed has to say, or 0 when nothing moved.
int studio_trash(const char *list, size_t n) {
    free(places);
    places = NULL;
    length = 0;
    size_t all = count(list, n);
    const char **paths = split(list, n);
    char **went = paths ? calloc(all, sizeof *went) : NULL;
    About *about = paths ? calloc(all, sizeof *about) : NULL;
    char *folder = studio_trash_stand_in();
    size_t done = 0;
    int ready = went && about && (folder || !studio_scripted());
    // Anything that can be seen to fail is found before the first one goes.
    for (size_t i = 0; ready && i < all; i++) ready = studio_trash_about(paths[i], &about[i].when, &about[i].size) == 1 && studio_trash_may(paths[i]);
    for (; ready && done < all; done++) {
        // Again, for a folder changes when something in it goes before it.
        if (studio_trash_about(paths[done], &about[done].when, &about[done].size) != 1) break;
        char *place = studio_trash_one(paths[done], folder);
        if (!place) break;
        went[done] = marked(place, about[done]);
        if (!went[done]) {
            if (studio_trash_move(place, paths[done])) studio_trash_forget(place);
            free(place);
            break;
        }
        free(place);
        length += strlen(went[done])+1;
    }
    places = done && done == all && length < INT32_MAX ? malloc(length) : NULL;
    if (places) {
        char *p = places;
        for (size_t i = 0; i < all; i++) {
            strcpy(p, went[i]);
            p += strlen(p)+1;
        }
    } else {
        length = 0;
        for (size_t i = done; i--;)
            if (studio_trash_move(unmarked(went[i]), paths[i])) studio_trash_forget(unmarked(went[i]));
    }
    free(folder);
    free(about);
    for (size_t i = 0; i < done; i++) free(went[i]);
    free(went);
    free(paths);
    return (int)length;
}
int studio_trashed(char *out, size_t cap) {
    if (!places || length > cap) return 0;
    memcpy(out, places, length);
    return (int)length;
}
// Why the last studio_put_back moved nothing: 1 something has that name again, 2 it isn't in the trash any more, 3 the system refuses.
static _Thread_local int refusal;
int studio_put_back_why(void) { return refusal; }
// The last one first: a folder that went after something in it is there again before that returns.
int studio_put_back(const char *from, size_t n, const char *at, size_t m) {
    size_t all = count(from, n);
    const char **paths = split(from, n), **went = split(at, m);
    int ok = paths && went && all == count(at, m);
    refusal = 2;
    for (size_t i = 0; ok && i < all; i++) {
        if (studio_trash_exists(paths[i])) ok = 0, refusal = 1;
        else ok = still_there(went[i]);
    }
    if (ok) refusal = 3;
    size_t left = all;
    while (ok && left) {
        ok = studio_trash_move(unmarked(went[left-1]), paths[left-1]);
        left -= ok;
    }
    if (ok) refusal = 0;
    if (ok) for (size_t i = 0; i < all; i++) studio_trash_forget(unmarked(went[i]));
    else if (paths && went && left < all) for (size_t i = left; i < all; i++) studio_trash_move(paths[i], unmarked(went[i]));
    free(paths);
    free(went);
    return ok;
}

#ifdef _WIN32
int studio_trash_may(const char *path) { (void)path; return 1; }
#else
#include <errno.h>
#include <unistd.h>
int studio_trash_may(const char *path) {
    char *dir = strdup(path), *slash = dir ? strrchr(dir, '/') : NULL;
    if (slash) slash[slash == dir] = 0;
    int ok = slash && !access(dir, W_OK | X_OK);
    free(dir);
    return ok;
}
char *studio_trash_stand_in(void) {
    const char *folder = getenv("AUTO_TRASH_FOLDER");
    return folder && *folder ? strdup(folder) : NULL;
}
#endif
#ifdef _WIN32
#define COBJMACROS
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#ifndef FOFX_RECYCLEONDELETE
#define FOFX_RECYCLEONDELETE 0x00080000
#endif
#ifndef FOFX_EARLYFAILURE
#define FOFX_EARLYFAILURE 0x00100000
#endif
enum { RECYCLED = 0x80 };                 // TSF_DELETE_RECYCLE_IF_POSSIBLE
static WCHAR *wide(const char *path) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    WCHAR *w = n ? calloc(n, sizeof *w) : NULL;
    if (!w) return NULL;
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, w, n);
    for (WCHAR *p = w; *p; p++) if (*p == L'/') *p = L'\\';
    // The shell takes no \\?\ in front.
    size_t skip = !wcsncmp(w, L"\\\\?\\UNC\\", 8) ? 6 : !wcsncmp(w, L"\\\\?\\", 4) ? 4 : 0;
    if (skip) memmove(w, w+skip, (wcslen(w)+1-skip)*sizeof *w);
    if (skip == 6) w[0] = L'\\';
    n = (int)wcslen(w);
    while (n > 3 && w[n-1] == L'\\') w[--n] = 0;
    return w;
}
static char *narrow(const WCHAR *w) {
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w, -1, NULL, 0, NULL, NULL);
    char *s = n ? malloc(n) : NULL;
    if (s) WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w, -1, s, n, NULL, NULL);
    return s;
}
char *studio_trash_stand_in(void) {
    const WCHAR *folder = _wgetenv(L"AUTO_TRASH_FOLDER");
    return folder && *folder ? narrow(folder) : NULL;
}
static void changed(const WCHAR *path, LONG what) {
    SHChangeNotify(what, SHCNF_PATHW, path, NULL);
}
int studio_trash_exists(const char *path) {
    WCHAR *w = wide(path);
    int there = !w || GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES;
    free(w);
    return there;
}
int studio_trash_about(const char *path, long long *when, long long *size) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    WCHAR *w = wide(path);
    int ok = w && GetFileAttributesExW(w, GetFileExInfoStandard, &d);
    DWORD why = GetLastError();
    free(w);
    if (!ok) return why == ERROR_ACCESS_DENIED || why == ERROR_SHARING_VIOLATION ? -1 : 0;
    *when = (long long)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime;
    *size = d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? 0 : (long long)d.nFileSizeHigh << 32 | d.nFileSizeLow;
    return 1;
}
int studio_trash_move(const char *from, const char *to) {
    WCHAR *a = wide(from), *b = wide(to);
    // Without leave to replace or to copy: the trash is on the same disk.
    int ok = a && b && MoveFileExW(a, b, MOVEFILE_WRITE_THROUGH);
    if (ok) changed(b, GetFileAttributesW(b) & FILE_ATTRIBUTE_DIRECTORY ? SHCNE_MKDIR : SHCNE_CREATE);
    free(a);
    free(b);
    return ok;
}
// Beside $R… the bin keeps $I…, which says where it was.
void studio_trash_forget(const char *place) {
    WCHAR *w = wide(place);
    WCHAR *name = w ? wcsrchr(w, L'\\') : NULL;
    if (name && wcslen(w) > 3 && !_wcsnicmp(w+3, L"$Recycle.Bin\\", 13) && name[1] == L'$' && name[2] == L'R') {
        name[2] = L'I';
        DeleteFileW(w);
        changed(w, SHCNE_DELETE);
    }
    free(w);
}

typedef struct { IFileOperationProgressSink base; WCHAR *place; } Sink;
static HRESULT STDMETHODCALLTYPE sink_query(IFileOperationProgressSink *s, REFIID id, void **out) {
    *out = IsEqualIID(id, &IID_IUnknown) || IsEqualIID(id, &IID_IFileOperationProgressSink) ? s : NULL;
    return *out ? S_OK : E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE sink_keep(IFileOperationProgressSink *s) { (void)s; return 1; }    // it lives on the stack
static HRESULT STDMETHODCALLTYPE sink_ok(IFileOperationProgressSink *s) { (void)s; return S_OK; }
static HRESULT STDMETHODCALLTYPE sink_finish(IFileOperationProgressSink *s, HRESULT r) { (void)s; (void)r; return S_OK; }
static HRESULT STDMETHODCALLTYPE sink_rename(IFileOperationProgressSink *s, DWORD f, IShellItem *i, LPCWSTR n) { (void)s; (void)f; (void)i; (void)n; return S_OK; }
static HRESULT STDMETHODCALLTYPE sink_renamed(IFileOperationProgressSink *s, DWORD f, IShellItem *i, LPCWSTR n, HRESULT r, IShellItem *o) { (void)s; (void)f; (void)i; (void)n; (void)r; (void)o; return S_OK; }
static HRESULT STDMETHODCALLTYPE sink_move(IFileOperationProgressSink *s, DWORD f, IShellItem *i, IShellItem *d, LPCWSTR n) { (void)s; (void)f; (void)i; (void)d; (void)n; return S_OK; }
static HRESULT STDMETHODCALLTYPE sink_moved(IFileOperationProgressSink *s, DWORD f, IShellItem *i, IShellItem *d, LPCWSTR n, HRESULT r, IShellItem *o) { (void)s; (void)f; (void)i; (void)d; (void)n; (void)r; (void)o; return S_OK; }
// A disk without a bin would delete it for good. It says so here, before it does.
static HRESULT STDMETHODCALLTYPE sink_delete(IFileOperationProgressSink *s, DWORD flags, IShellItem *i) {
    (void)s; (void)i;
    return flags & RECYCLED ? S_OK : E_ABORT;
}
static HRESULT STDMETHODCALLTYPE sink_deleted(IFileOperationProgressSink *s, DWORD f, IShellItem *i, HRESULT r, IShellItem *now) {
    (void)f; (void)i;
    PWSTR path = NULL;
    Sink *sink = (Sink *)s;
    if (SUCCEEDED(r) && now && !sink->place && SUCCEEDED(IShellItem_GetDisplayName(now, SIGDN_DESKTOPABSOLUTEPARSING, &path)))
        sink->place = _wcsdup(path);
    CoTaskMemFree(path);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sink_new(IFileOperationProgressSink *s, DWORD f, IShellItem *d, LPCWSTR n) { (void)s; (void)f; (void)d; (void)n; return S_OK; }
static HRESULT STDMETHODCALLTYPE sink_newed(IFileOperationProgressSink *s, DWORD f, IShellItem *d, LPCWSTR n, LPCWSTR t, DWORD a, HRESULT r, IShellItem *o) { (void)s; (void)f; (void)d; (void)n; (void)t; (void)a; (void)r; (void)o; return S_OK; }
static HRESULT STDMETHODCALLTYPE sink_progress(IFileOperationProgressSink *s, UINT all, UINT done) { (void)s; (void)all; (void)done; return S_OK; }
static IFileOperationProgressSinkVtbl sink_table = {
    sink_query, sink_keep, sink_keep, sink_ok, sink_finish, sink_rename, sink_renamed, sink_move, sink_moved, sink_move, sink_moved,
    sink_delete, sink_deleted, sink_new, sink_newed, sink_progress, sink_ok, sink_ok, sink_ok,
};
static WCHAR *recycle(const WCHAR *path) {
    HRESULT open = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (FAILED(open)) return NULL;
    Sink sink = {{&sink_table}, NULL};
    IFileOperation *op = NULL;
    IShellItem *item = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_FileOperation, NULL, CLSCTX_ALL, &IID_IFileOperation, (void **)&op);
    if (SUCCEEDED(hr)) hr = IFileOperation_SetOperationFlags(op, FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOFX_RECYCLEONDELETE | FOFX_EARLYFAILURE);
    if (SUCCEEDED(hr)) hr = SHCreateItemFromParsingName(path, NULL, &IID_IShellItem, (void **)&item);
    if (SUCCEEDED(hr)) hr = IFileOperation_DeleteItem(op, item, &sink.base);
    if (SUCCEEDED(hr)) hr = IFileOperation_PerformOperations(op);
    if (item) IShellItem_Release(item);
    if (op) IFileOperation_Release(op);
    CoUninitialize();
    return sink.place;
}
static int whole_path(const WCHAR *w) { return w && ((w[0] && w[1] == L':' && w[2] == L'\\' && w[3]) || (w[0] == L'\\' && w[1] == L'\\')); }
char *studio_trash_one(const char *path, const char *folder) {
    WCHAR *w = wide(path), *place = NULL;
    char *out = NULL;
    if (whole_path(w) && GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES) {
        if (folder) {
            const WCHAR *name = wcsrchr(w, L'\\')+1;
            WCHAR *to = wide(folder);
            size_t room = to ? wcslen(to)+wcslen(name)+16 : 0;
            place = to ? calloc(room, sizeof *place) : NULL;
            if (to) CreateDirectoryW(to, NULL);
            int moved = 0;
            for (int i = 1; place && !moved && i < 10000; i++) {
                if (i == 1) _snwprintf(place, room-1, L"%ls\\%ls", to, name);
                else _snwprintf(place, room-1, L"%ls\\%d %ls", to, i, name);
                moved = MoveFileExW(w, place, MOVEFILE_WRITE_THROUGH);
                if (!moved && GetLastError() != ERROR_ALREADY_EXISTS && GetLastError() != ERROR_FILE_EXISTS) break;
            }
            if (!moved) { free(place); place = NULL; }
            free(to);
        } else place = recycle(w);
    }
    if (place) out = narrow(place);
    free(w);
    free(place);
    return out;
}

int studio_show(const char *path, size_t n) {
    char *text = n && !memchr(path, 0, n) ? calloc(n+1, 1) : NULL;
    if (text) memcpy(text, path, n);
    WCHAR *w = text ? wide(text) : NULL;
    free(text);
    int ok = 0;
    if (whole_path(w) && GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES && SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED))) {
        PIDLIST_ABSOLUTE id = NULL;
        if (SUCCEEDED(SHParseDisplayName(w, NULL, &id, 0, NULL))) ok = SUCCEEDED(SHOpenFolderAndSelectItems(id, 0, NULL, 0));
        CoTaskMemFree(id);
        CoUninitialize();
    }
    free(w);
    return ok;
}
#elif defined(__linux__)
// https://specifications.freedesktop.org/trash-spec/latest
#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE 1
#endif
// In libgio, but their headers can need a package of their own.
extern GUnixFDList *g_unix_fd_list_new(void);
extern gint g_unix_fd_list_append(GUnixFDList *list, gint fd, GError **error);
typedef struct _GUnixMountEntry GUnixMountEntry;
extern GUnixMountEntry *g_unix_mount_for(const char *path, guint64 *read);
extern const char *g_unix_mount_get_mount_path(GUnixMountEntry *mount);
extern gboolean g_unix_mount_is_system_internal(GUnixMountEntry *mount);
extern void g_unix_mount_free(GUnixMountEntry *mount);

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
    if (!renameat2(AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE)) return 1;
    // Some file systems can't promise it.
    if (errno != EINVAL) return 0;
    if (studio_trash_exists(to)) {
        errno = EEXIST;
        return 0;
    }
    return !rename(from, to);
}
static char *info_of(const char *place) {
    char *files = g_path_get_dirname(place), *base = g_path_get_dirname(files), *name = g_path_get_basename(place);
    char *info = g_strdup_printf("%s/info/%s.trashinfo", base, name);
    g_free(files);
    g_free(base);
    g_free(name);
    return info;
}
void studio_trash_forget(const char *place) {
    char *info = info_of(place);
    unlink(info);
    g_free(info);
}
// A folder of their own that nobody else can have put there as a way to somewhere else.
static int own_folder(const char *path) {
    struct stat s;
    return (!mkdir(path, 0700) || errno == EEXIST) && !lstat(path, &s) && S_ISDIR(s.st_mode) && s.st_uid == getuid();
}
static int has_places(const char *trash) {
    char *files = g_build_filename(trash, "files", NULL), *info = g_build_filename(trash, "info", NULL);
    int ok = own_folder(files) && own_folder(info);
    g_free(files);
    g_free(info);
    return ok;
}
// The trash for something on this device: the person's own, or the one at the top of another disk. `top` is that disk's.
static char *trash_for(const char *path, dev_t device, const char *folder, char **top) {
    struct stat s;
    *top = NULL;
    char *home = folder ? g_strdup(folder) : g_build_filename(g_get_user_data_dir(), "Trash", NULL);
    if (!g_mkdir_with_parents(home, 0700) && !stat(home, &s) && s.st_dev == device && has_places(home)) return home;
    g_free(home);
    if (folder) return NULL;
    GUnixMountEntry *mount = g_unix_mount_for(path, NULL);
    // File managers don't look for a trash on the system's own, such as /tmp: nobody would find it there.
    if (!mount || g_unix_mount_is_system_internal(mount)) {
        if (mount) g_unix_mount_free(mount);
        return NULL;
    }
    *top = g_strdup(g_unix_mount_get_mount_path(mount));
    g_unix_mount_free(mount);
    char *shared = g_build_filename(*top, ".Trash", NULL), *trash = NULL;
    if (!lstat(shared, &s) && S_ISDIR(s.st_mode) && s.st_mode & S_ISVTX) {
        trash = g_strdup_printf("%s/%u", shared, (unsigned)getuid());
        if (!own_folder(trash) || !has_places(trash)) g_clear_pointer(&trash, g_free);
    }
    g_free(shared);
    if (!trash) {
        trash = g_strdup_printf("%s/.Trash-%u", *top, (unsigned)getuid());
        if (!own_folder(trash) || !has_places(trash)) g_clear_pointer(&trash, g_free);
    }
    if (!trash) g_clear_pointer(top, g_free);
    return trash;
}
// Takes the name by writing what belongs to it. 1 written, 0 that name is taken, -1 trouble.
static int note(const char *info, const char *path) {
    int fd = open(info, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return errno == EEXIST ? 0 : -1;
    time_t now = time(NULL);
    struct tm day;
    char when[32] = "";
    if (localtime_r(&now, &day)) strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S", &day);
    char *coded = g_uri_escape_string(path, "/", FALSE);
    char *text = g_strdup_printf("[Trash Info]\nPath=%s\nDeletionDate=%s\n", coded, when);
    size_t n = strlen(text);
    int ok = write(fd, text, n) == (ssize_t)n;
    ok = !close(fd) && ok;
    if (!ok) unlink(info);
    g_free(text);
    g_free(coded);
    return ok ? 1 : -1;
}
char *studio_trash_one(const char *given, const char *folder) {
    struct stat s, around;
    size_t n = strlen(given);
    while (n > 1 && given[n-1] == '/') n--;
    char *path = g_strndup(given, n), *dir = g_path_get_dirname(path), *name = g_path_get_basename(path), *top = NULL, *trash = NULL, *out = NULL;
    // What another disk hangs on can't go.
    if (*path == '/' && n > 1 && strcmp(name, ".") && strcmp(name, "..") && !lstat(path, &s) && !stat(dir, &around) && s.st_dev == around.st_dev)
        trash = trash_for(dir, s.st_dev, folder, &top);
    const char *noted = path;
    if (top && g_str_has_prefix(path, top)) {
        noted += strlen(top);
        while (*noted == '/') noted++;
    }
    // Room for a number and for .trashinfo in the 255 bytes of a name.
    const char *end = strrchr(name, '.');
    size_t stem = end && end != name ? (size_t)(end-name) : strlen(name);
    if (!end || end == name || strlen(end) > 40) end = "";
    size_t most = 255-10-6-strlen(end);
    if (*end == 0) stem = strlen(name);
    if (stem > most) for (stem = most; stem && ((unsigned char)name[stem] & 0xC0) == 0x80;) stem--;
    for (int i = 1; trash && !out && i < 10000; i++) {
        char *as = i == 1 ? g_strdup_printf("%.*s%s", (int)stem, name, end) : g_strdup_printf("%.*s.%d%s", (int)stem, name, i, end);
        char *place = g_build_filename(trash, "files", as, NULL), *info = info_of(place);
        int took = note(info, noted), moved = 0, why = 0;
        if (took == 1) {
            moved = studio_trash_move(path, place);
            why = errno;
            if (moved) out = strdup(place);
            else unlink(info);
        }
        g_free(as);
        g_free(place);
        g_free(info);
        if (took < 0 || (took == 1 && !moved && why != EEXIST)) break;
    }
    g_free(path);
    g_free(dir);
    g_free(name);
    g_free(top);
    g_free(trash);
    return out;
}

static GVariant *ask(GDBusConnection *bus, const char *name, const char *path, const char *iface, const char *method, GVariant *args,
                     const char *gives, int ms) {
    return g_dbus_connection_call_sync(bus, name, path, iface, method, args, gives ? G_VARIANT_TYPE(gives) : NULL, G_DBUS_CALL_FLAGS_NONE, ms, NULL, NULL);
}
// Whether this name is there, or starts when somebody asks for it.
static int known(GDBusConnection *bus, const char *name) {
    for (int i = 0; i < 2; i++) {
        GVariant *reply = ask(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", i ? "ListActivatableNames" : "ListNames", NULL, "(as)", 1000);
        if (!reply) return 0;
        const char **names;
        g_variant_get(reply, "(^a&s)", &names);
        int there = g_strv_contains(names, name);
        g_free(names);
        g_variant_unref(reply);
        if (there) return 1;
    }
    return 0;
}
int studio_show(const char *given, size_t n) {
    if (!n || *given != '/' || memchr(given, 0, n)) return 0;
    char *path = g_strndup(given, n);
    GDBusConnection *bus = studio_trash_exists(path) ? g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL) : NULL;
    int ok = 0;
    if (bus && known(bus, "org.freedesktop.FileManager1")) {
        char *uri = g_filename_to_uri(path, NULL, NULL);
        const char *uris[] = {uri, NULL};
        GVariant *reply = uri ? ask(bus, "org.freedesktop.FileManager1", "/org/freedesktop/FileManager1", "org.freedesktop.FileManager1", "ShowItems",
                                    g_variant_new("(^ass)", uris, ""), NULL, 4000) : NULL;
        if (reply) {
            ok = 1;
            g_variant_unref(reply);
        }
        g_free(uri);
    }
    // The portal opens the folder with the file marked where it can.
    int fd = bus && !ok ? open(path, O_PATH | O_CLOEXEC) : -1;
    if (fd >= 0) {
        GUnixFDList *fds = g_unix_fd_list_new();
        int at = g_unix_fd_list_append(fds, fd, NULL);
        GVariant *reply = at < 0 ? NULL : g_dbus_connection_call_with_unix_fd_list_sync(
            bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.OpenURI", "OpenDirectory",
            g_variant_new("(sha{sv})", "", at, NULL), G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, 4000, fds, NULL, NULL, NULL);
        if (reply) {
            ok = 1;
            g_variant_unref(reply);
        }
        g_object_unref(fds);
        close(fd);
    }
    if (bus) g_object_unref(bus);
    g_free(path);
    return ok;
}
#endif
