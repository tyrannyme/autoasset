#include <stdio.h>
void studio_report(const char *line, size_t len) {
    if (len) fwrite(line, 1, len, stderr);
    fputc('\n', stderr);
}

#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

// Let the caller close the window and join its workers first. A failed
// scripted run must still fail even if its main returns success.
static void failed_run(void) { fflush(NULL); _Exit(1); }
void studio_script_failed(void) {
    if (atexit(failed_run) != 0) failed_run();
}
void studio_script_pause(void) {
#ifdef _WIN32
    Sleep(4);
#else
    const struct timespec t = {0, 4000000};
    nanosleep(&t, NULL);
#endif
}
