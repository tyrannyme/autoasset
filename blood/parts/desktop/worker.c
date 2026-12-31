#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#endif
#endif

extern uint64_t blood_ui_post_event(uint64_t,uint64_t,uint64_t,int64_t,int64_t);
void studio_wake(uint64_t host) {
    if (host) blood_ui_post_event(host,200,0,0,0);
}

// On Windows this is a program with a window, so a terminal gives it none of its own words or keys. When it is called
// with a command it joins the terminal it was called from. What already goes to a file or another program stays so.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

void studio_terminal(void) {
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
void studio_terminal(void) {}
#endif

int32_t studio_hand_on(const char *path, size_t n) {
    if (!n || n>32767 || memchr(path,0,n)) return -1;
#ifdef _WIN32
    wchar_t file[32768],line[32768];
    int k=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path,(int)n,file,32767);
    if (!k) return -1;
    file[k]=0;
    const wchar_t *rest=GetCommandLineW();
    for (int quoted=0; *rest && (quoted || (*rest!=' ' && *rest!='\t')); ++rest)
        if (*rest=='"') quoted=!quoted;
    if (k+wcslen(rest)+3>32768) return -1;
    swprintf(line,32768,L"\"%ls\"%ls",file,rest);
    studio_terminal();
    STARTUPINFOW si={.cb=sizeof si,.dwFlags=STARTF_USESTDHANDLES};
    si.hStdInput=GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput=GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError=GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi;
    HANDLE job=CreateJobObjectW(NULL,NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits={0};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE|JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK;
    if (job) SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limits,sizeof limits);
    DWORD flags=CREATE_SUSPENDED | (GetConsoleCP()?0:CREATE_NO_WINDOW);
    if (!CreateProcessW(file,line,NULL,NULL,TRUE,flags,NULL,NULL,&si,&pi)) {
        if (job) CloseHandle(job);
        return -1;
    }
    if (job) AssignProcessToJobObject(job,pi.hProcess);
    if (ResumeThread(pi.hThread)==(DWORD)-1) {
        TerminateProcess(pi.hProcess,1);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess); if (job) CloseHandle(job);
        return -1;
    }
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess,INFINITE);
    DWORD code=1;
    GetExitCodeProcess(pi.hProcess,&code);
    ExitProcess(code);
#else
    char file[32768];
    memcpy(file,path,n); file[n]=0;
#ifdef __APPLE__
    int argc=*_NSGetArgc();
    if (argc<1) return -1;
    char **args=calloc((size_t)argc+1,sizeof *args);
    if (!args) return -1;
    memcpy(args,*_NSGetArgv(),argc*sizeof *args);
#else
    // proc preserves empty arguments and arbitrary byte strings.
    FILE *f=fopen("/proc/self/cmdline","re");
    if (!f) return -1;
    char **args=NULL; size_t argc=0,cap=0; char *arg=NULL;
    while (getdelim(&arg,&cap,0,f)>0) {
        char **more=realloc(args,(argc+2)*sizeof *args);
        if (!more) break;
        args=more; args[argc++]=arg; args[argc]=NULL; arg=NULL; cap=0;
    }
    int ok=argc && feof(f) && !ferror(f);
    free(arg); fclose(f);
    if (ok) { char *first=args[0]; args[0]=file; execv(file,args); args[0]=first; }
    // argv[0] is owned too. Leave the pointer intact on failure.
    for (size_t i=0;i<argc;i++) free(args[i]);
    free(args);
    return -1;
#endif
#ifdef __APPLE__
    args[0]=file; execv(file,args); free(args);
    return -1;
#endif
#endif
}

int32_t studio_says(const char *title,size_t m,const char *text,size_t n) {
    if (n>32767 || m>1023) return 0;
#ifdef _WIN32
    wchar_t label[1024]={0}, message[32768]={0};
    MultiByteToWideChar(CP_UTF8,0,title,(int)m,label,1023);
    MultiByteToWideChar(CP_UTF8,0,text,(int)n,message,32767);
    return MessageBoxW(NULL,message,label,MB_OK|MB_ICONERROR)!=0;
#else
    return fprintf(stderr,"%.*s: %.*s\n",(int)m,title,(int)n,text)>0;
#endif
}
// Without a terminal, a report of a crash is written where nobody sees it. It goes to the end of this file instead, which
// starts again when it is large. A stream someone sent to a file or another program stays theirs.
int32_t studio_keeps(const char *path, size_t n, const char *line, size_t m) {
  if (!n || n > 4096 || memchr(path,0,n)) return 0;
#ifdef _WIN32
  HANDLE now = GetStdHandle(STD_ERROR_HANDLE);
  DWORD mode;
  if (now && now != INVALID_HANDLE_VALUE && (GetFileType(now) != FILE_TYPE_CHAR || GetConsoleMode(now, &mode))) return 0;
  static wchar_t wide[4097];
  int k = MultiByteToWideChar(CP_UTF8, 0, path, (int)n, wide, 4096);
  if (k <= 0) return 0;
  wide[k] = 0;
  WIN32_FILE_ATTRIBUTE_DATA was;
  int large = GetFileAttributesExW(wide, GetFileExInfoStandard, &was) && (was.nFileSizeHigh || was.nFileSizeLow > 262144);
  HANDLE to = CreateFileW(wide, FILE_APPEND_DATA | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                          large ? CREATE_ALWAYS : OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
  if (to == INVALID_HANDLE_VALUE) return 0;
  SetStdHandle(STD_ERROR_HANDLE, to);
  int fd = _open_osfhandle((intptr_t)to, _O_APPEND | _O_BINARY);
  if (fd >= 0) _dup2(fd, 2);
  DWORD wrote;
  return WriteFile(to, line, (DWORD)m, &wrote, NULL) != 0;
#else
  struct stat s;
  if (isatty(2) || (!fstat(2, &s) && !S_ISCHR(s.st_mode) && !S_ISSOCK(s.st_mode))) return 0;
  char file[4097];
  memcpy(file, path, n);
  file[n] = 0;
  int to = open(file, O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW | O_CLOEXEC, 0600);
  if (to < 0) return 0;
  if (fstat(to, &s) || !S_ISREG(s.st_mode) || (s.st_size > 262144 && ftruncate(to, 0))) { close(to); return 0; }
  if (to != 2) {
    if (dup2(to, 2) < 0) { close(to); return 0; }
    close(to);
  }
  return write(2, line, m) == (ssize_t)m;
#endif
}
