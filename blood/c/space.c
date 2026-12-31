#include <stdint.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

uint64_t aa_free_bytes(const char *path) {
    WCHAR wide[32768];
    ULARGE_INTEGER available;
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, 32768)
        || !GetDiskFreeSpaceExW(wide, &available, NULL, NULL))
        return UINT64_MAX;
    return available.QuadPart;
}
#else
#include <sys/statvfs.h>

uint64_t aa_free_bytes(const char *path) {
    struct statvfs info;
    if (statvfs(path, &info) != 0)
        return UINT64_MAX;
    return (uint64_t)info.f_bavail * info.f_frsize;
}
#endif
