// A disk that takes its time, for Linux: LD_PRELOAD=slow-disk.so SLOW_MS=8000 SLOW_AT=3 program. Waits in the third flush,
// or in each one without SLOW_AT. Writes to SLOW_LOG which file it was.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
static atomic_int count;
static void wait_for(int fd) {
    int n = ++count;
    const char *ms = getenv("SLOW_MS"), *at = getenv("SLOW_AT"), *log = getenv("SLOW_LOG");
    char link[64], name[512];
    snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    ssize_t k = readlink(link, name, sizeof name - 1);
    name[k < 0 ? 0 : k] = 0;
    int held = ms && (!at || atoi(at) == n);
    FILE *f = log ? fopen(log, "a") : NULL;
    if (f) { fprintf(f, "%d%s %s\n", n, held ? " held" : "", name); fclose(f); }
    if (held) { long t = atol(ms); struct timespec w = {t / 1000, t % 1000 * 1000000}; nanosleep(&w, NULL); }
}
int fsync(int fd) { wait_for(fd); return ((int (*)(int))dlsym(RTLD_NEXT, "fsync"))(fd); }
int fdatasync(int fd) { wait_for(fd); return ((int (*)(int))dlsym(RTLD_NEXT, "fdatasync"))(fd); }
