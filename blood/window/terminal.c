// On Windows this is a program with a window, so a terminal gives it none of its own words or keys. When it is called
// with a command it joins the terminal it was called from. What already goes to a file or another program stays so.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

void window_terminal(void) {
    static const DWORD way[3] = {STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};
    HANDLE was[3];
    int lost = 0;
    for (int i = 0; i < 3; i++) {
        was[i] = GetStdHandle(way[i]);
        DWORD kind = was[i] && was[i] != INVALID_HANDLE_VALUE ? GetFileType(was[i]) : FILE_TYPE_UNKNOWN;
        if (kind != FILE_TYPE_DISK && kind != FILE_TYPE_PIPE) lost = 1;
        if (kind == FILE_TYPE_UNKNOWN) was[i] = NULL;
    }
    if (!lost || !AttachConsole(ATTACH_PARENT_PROCESS)) return;
    for (int i = 0; i < 3; i++) {
        HANDLE h = was[i];
        if (!h) h = CreateFileW(i ? L"CONOUT$" : L"CONIN$", GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE) SetStdHandle(way[i], h);
    }
}
#else
void window_terminal(void) {}
#endif
