// A scripted window owns the file picker on its UI thread. Keep scripted
// replies out of the native queue, even if the app polls before a step.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
static _Thread_local int scripted, picking, cancelled;
static _Thread_local char *paths;
static _Thread_local size_t length;

void studio_script_mode(int on) {
    free(paths);
    paths = NULL;
    length = picking = cancelled = 0;
    scripted = on;
}
int studio_scripted(void) { return scripted; }
int studio_script_choose(void) {
    if (!scripted || picking || paths) return 0;
    return picking = 1;
}
int studio_script_file(const char *data, size_t n) {
    if (!scripted || paths || cancelled) return 0;
    if (!n) return cancelled = picking;
    if (n > 256000 || data[n-1] || (picking && memchr(data, 0, n-1))) return 0;
    paths = malloc(n);
    if (!paths) return 0;
    memcpy(paths, data, n);
    length = n;
    return 1;
}
int studio_script_take(int picker, int many, char *out, size_t cap) {
    if (!scripted || picker != picking) return 0;
    if (cancelled) {
        cancelled = picking = 0;
        return -1;
    }
    if (!paths) return 0;
    size_t size = many ? length : strlen(paths);
    if (size > cap && !picker) return -(int)size;
    if (size <= cap) memcpy(out, paths, size);
    studio_script_mode(1);
    return size > cap ? -2 : (int)size;
}
