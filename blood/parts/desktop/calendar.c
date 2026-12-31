#include <stdint.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

// The local date on the clock at this instant, counted from 1970-01-01.
// Out-of-range timestamps fall back to their UTC day.
int64_t studio_day_of(int64_t ms) {
#ifdef _WIN32
    const int64_t epoch = 11644473600000LL; // Windows starts at 1601-01-01.
    if (ms >= -epoch && ms <= INT64_MAX / 10000 - epoch) {
        ULARGE_INTEGER n;
        n.QuadPart = (ms + epoch) * 10000;
        FILETIME file = { n.LowPart, n.HighPart };
        SYSTEMTIME utc, local;
        if (FileTimeToSystemTime(&file, &utc)
            && SystemTimeToTzSpecificLocalTimeEx(NULL, &utc, &local)
            && SystemTimeToFileTime(&local, &file)) {
            n.LowPart = file.dwLowDateTime;
            n.HighPart = file.dwHighDateTime;
            return (int64_t)(n.QuadPart / 864000000000ULL) - epoch / 86400000;
        }
    }
#else
    time_t seconds = ms / 1000 - (ms % 1000 < 0);
    struct tm local;
    if (localtime_r(&seconds, &local)) {
        int64_t y = (int64_t)local.tm_year + 1899;
        if (y >= 0)
            return 365 * (y - 1969) + y/4 - y/100 + y/400 - (1969/4 - 1969/100 + 1969/400) + local.tm_yday;
    }
#endif
    return ms / 86400000 - (ms % 86400000 < 0);
}
