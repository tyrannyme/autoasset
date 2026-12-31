#include <stdlib.h>

// Keep large decoded images out of long-lived worker arenas. Otherwise a
// single large free raises glibc's dynamic mmap threshold for the process.
#ifdef __GLIBC__
#include <malloc.h>
#endif

void aa_configure_heap(void) {
#ifdef __GLIBC__
    mallopt(M_MMAP_THRESHOLD, 4 * 1024 * 1024);
    mallopt(M_TRIM_THRESHOLD, 2 * 1024 * 1024);
#endif
}
