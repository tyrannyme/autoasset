// Only for a migrated installation. Follow the current per-user install,
// retaining the caller's working directory, inherited handles and raw arguments.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

static WCHAR program[32768], script[32768], actual[32768], line[32768];
static STARTUPINFOW si;
static PROCESS_INFORMATION pi;

// The two paths preceding the user's arguments cannot contain literal quotes.
static WCHAR *after_path(WCHAR *s) {
    int quoted=0;
    while (*s && (quoted || (*s!=' ' && *s!='\t'))) {
        if (*s=='"') quoted=!quoted;
        ++s;
    }
    while (*s==' ' || *s=='\t') ++s;
    return s;
}

void entry(void) {
    DWORD bytes=sizeof(program);
    if (RegGetValueW(HKEY_CURRENT_USER,INSTALL_KEY,L"InstallLocation",RRF_RT_REG_SZ,
                     NULL,program,&bytes) || !program[0] || bytes>sizeof(program)-512) ExitProcess(2);
    lstrcatW(program,L"\\" COMMAND L".exe");
    WCHAR *tail=after_path(GetCommandLineW());
    int argc=0;
    WCHAR **args=CommandLineToArgvW(GetCommandLineW(),&argc);
    if (!args) ExitProcess(3);
    DWORD n=GetModuleFileNameW(NULL,script,32768);
    if (!n || n>=32000) ExitProcess(4);
    while (n && script[n-1]!=L'\\') --n;
    lstrcpyW(script+n,L"resources\\cli\\" ALIAS L".mjs");
    DWORD len=argc>1 ? GetFullPathNameW(args[1],32768,actual,NULL) : 0;
    if (len && len<32768 && !lstrcmpiW(actual,script)) tail=after_path(tail);
    LocalFree(args);
    SetEnvironmentVariableW(L"ELECTRON_RUN_AS_NODE",NULL);
    if (lstrlenW(program)+lstrlenW(tail)+4>32767) ExitProcess(5);
    lstrcpyW(line,L"\"");
    lstrcatW(line,program);
    lstrcatW(line,L"\" ");
    lstrcatW(line,tail);
    si.cb=sizeof si;
    si.dwFlags=STARTF_USESTDHANDLES;
    si.hStdInput=GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput=GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError=GetStdHandle(STD_ERROR_HANDLE);
    if (!CreateProcessW(program,line,NULL,NULL,TRUE,CREATE_NO_WINDOW,NULL,NULL,&si,&pi)) ExitProcess(6);
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess,INFINITE);
    DWORD code=1;
    GetExitCodeProcess(pi.hProcess,&code);
    CloseHandle(pi.hProcess);
    ExitProcess(code);
}
