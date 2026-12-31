// Installed once per command. Resolve one atomic version pointer and pass the
// original command line (including argv[0] for legacy aliases) through verbatim.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static WCHAR exe[32768], line[32768];
#ifdef CONSOLE_ENTRY
// The first token names the executable. Quotes can enclose just part of it.
// An explicit empty argument still counts as a command argument.
static BOOL window_only(const WCHAR *p) {
    BOOL quoted = FALSE;
    while (*p) {
        if (*p == L'"') quoted = !quoted;
        else if (!quoted && (*p == L' ' || *p == L'\t')) break;
        p++;
    }
    while (*p == L' ' || *p == L'\t') p++;
    return !*p;
}
#endif
void entry(void) {
    DWORD n = GetModuleFileNameW(NULL, exe, 32768);
    if (!n || n > 32500) ExitProcess(2);
    while (n && exe[n-1] != L'\\') n--;
    lstrcpyW(exe+n, L"current");
    HANDLE h = CreateFileW(exe, GENERIC_READ, FILE_SHARE_READ|FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD count;
    char v[96];
    if (h == INVALID_HANDLE_VALUE || !ReadFile(h,v,sizeof v,&count,NULL) ||
        count < 5 || count == sizeof v) ExitProcess(3);
    CloseHandle(h);
    exe[n++] = L'v';
    for (DWORD i=0; i<count; i++) {
        if ((v[i]<'0'||v[i]>'9') && v[i]!='.') ExitProcess(4);
        exe[n++] = v[i];
    }
    lstrcpyW(exe+n, L"\\window.exe");
    lstrcpyW(line, GetCommandLineW());
    static STARTUPINFOW si;
    static PROCESS_INFORMATION pi;
    si.cb = sizeof si;
#ifdef CONSOLE_ENTRY
    // A bare command opens a window. Let the shell resume and close its
    // pipes immediately. Preserve an explicitly selected desktop.
    if (window_only(line)) {
        STARTUPINFOW parent;
        GetStartupInfoW(&parent);
        si.lpDesktop = parent.lpDesktop;
        if (!CreateProcessW(exe,line,NULL,NULL,FALSE,CREATE_NO_WINDOW,NULL,NULL,&si,&pi)) ExitProcess(5);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        ExitProcess(0);
    }
#endif
    // Without explicit handles a console child of a GUI launcher may
    // read from a new console instead of the requesting agent's pipe.
    si.dwFlags=STARTF_USESTDHANDLES;
    si.hStdInput=GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput=GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError=GetStdHandle(STD_ERROR_HANDLE);
    if (!CreateProcessW(exe,line,NULL,NULL,TRUE,CREATE_NO_WINDOW,NULL,NULL,&si,&pi)) ExitProcess(5);
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD ret = 1;
    GetExitCodeProcess(pi.hProcess,&ret);
    CloseHandle(pi.hProcess);
    ExitProcess(ret);
}
