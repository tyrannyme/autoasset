#include <stdio.h>
void studio_report(const char *line, size_t len) {
    if (len) fwrite(line, 1, len, stderr);
    fputc('\n', stderr);
}
