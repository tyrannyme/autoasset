// A single cache name is compiled in. Never follow a junction or recurse
// into an unfamiliar subfolder, even if an updater left it behind.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

static WCHAR path[32768];

static HANDLE directory(void) {
    HANDLE h = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ, NULL,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    BY_HANDLE_FILE_INFORMATION info;
    if (h != INVALID_HANDLE_VALUE && (!GetFileInformationByHandle(h, &info) ||
        !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))) {
        CloseHandle(h);
        return INVALID_HANDLE_VALUE;
    }
    return h;
}

static void files(void) {
    int n = lstrlenW(path);
    lstrcpyW(path+n, L"\\*");
    WIN32_FIND_DATAW item;
    HANDLE search = FindFirstFileW(path, &item);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            if (item.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            lstrcpyW(path+n+1, item.cFileName);
            DeleteFileW(path);
        } while (FindNextFileW(search, &item));
        FindClose(search);
    }
    path[n] = 0;
}

static void clean(void) {
    HANDLE root = directory();
    if (root == INVALID_HANDLE_VALUE) return;
    int n = lstrlenW(path);
    lstrcpyW(path+n, L"\\pending");
    HANDLE pending = directory();
    if (pending != INVALID_HANDLE_VALUE) {
        files();
        CloseHandle(pending);
        RemoveDirectoryW(path);
    }
    path[n] = 0;
    files();
    CloseHandle(root);
    RemoveDirectoryW(path);
}

void entry(void) {
    int argc;
    WCHAR **args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!args || argc != 2) ExitProcess(1);
    DWORD pid = 0;
    for (WCHAR *p = args[1]; *p; p++) {
        if (*p < L'0' || *p > L'9') ExitProcess(1);
        pid = 10 * pid + (*p - L'0');
    }
    if (!pid) ExitProcess(1);
    HANDLE setup = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (setup) {
        DWORD code;
        if (WaitForSingleObject(setup, 60000) != WAIT_OBJECT_0 ||
            !GetExitCodeProcess(setup, &code) || code != 0) ExitProcess(1);
        CloseHandle(setup);
    } else if (GetLastError() != ERROR_INVALID_PARAMETER) ExitProcess(1);
    // Setup may have exited before this process got its first time slice.
#ifdef LAB
    DWORD n = GetEnvironmentVariableW(L"AUTO_TEST_ROOT", path, 32000);
    if (!n || n >= 32000) ExitProcess(1);
    lstrcatW(path, L"\\local");
#else
    if (SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, SHGFP_TYPE_CURRENT, path) != S_OK) ExitProcess(1);
#endif
    lstrcatW(path, L"\\" UPDATER);
    clean();
    ExitProcess(0);
}
