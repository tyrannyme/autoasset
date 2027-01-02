// NSIS strings are too short for a user's PATH. Work on full entries,
// preserve the registry value type and leave pre-existing entries alone.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
static WCHAR value[32768], next[32768];
// The commit pointer must never reach storage before the new payload.
// The staging directory is private, freshly extracted and bounded by NSIS.
static int flush_tree(int length) {
    WIN32_FIND_DATAW item;
    if (length > 32000) return 0;
    lstrcpyW(value+length,L"\\*");
    HANDLE h=FindFirstFileW(value,&item);
    if (h==INVALID_HANDLE_VALUE) return 0;
    int ok=1;
    do {
        if (!lstrcmpW(item.cFileName,L".") || !lstrcmpW(item.cFileName,L"..")) continue;
        if (item.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) { ok=0; break; }
        lstrcpyW(value+length+1,item.cFileName);
        if (item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            ok=flush_tree(lstrlenW(value));
        } else {
            HANDLE f=CreateFileW(value,GENERIC_WRITE,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
            ok=f!=INVALID_HANDLE_VALUE && FlushFileBuffers(f);
            if (f!=INVALID_HANDLE_VALUE) CloseHandle(f);
        }
        if (!ok) break;
    } while (FindNextFileW(h,&item));
    ok=ok && GetLastError()==ERROR_NO_MORE_FILES;
    FindClose(h);
    return ok;
}
static int same(const WCHAR *a, const WCHAR *b) {
    static BYTE left[65536], right[65536];
    DWORD n=0, m=0, share=FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE;
    HANDLE f=CreateFileW(a,GENERIC_READ,share,NULL,OPEN_EXISTING,0,NULL);
    HANDLE g=CreateFileW(b,GENERIC_READ,share,NULL,OPEN_EXISTING,0,NULL);
    int ok=f!=INVALID_HANDLE_VALUE && g!=INVALID_HANDLE_VALUE;
    do {
        ok=ok && ReadFile(f,left,sizeof left,&n,NULL) && ReadFile(g,right,sizeof right,&m,NULL) && n==m;
        for (DWORD i=0; ok && i<n; i++) ok=left[i]==right[i];
    } while (ok && n);
    if (f!=INVALID_HANDLE_VALUE) CloseHandle(f);
    if (g!=INVALID_HANDLE_VALUE) CloseHandle(g);
    return ok;
}
static void beside(const WCHAR *file, const WCHAR *end, int number) {
    WCHAR digit[2]={(WCHAR)(L'0'+number),0};
    lstrcpyW(value,file);
    lstrcatW(value,end);
    if (number) lstrcatW(value,digit);
}
// An update brings its icon to a launcher too. Every version's launcher starts
// every version, so one that can't be replaced just stays. A running program
// can't be overwritten, but it can be renamed. The next setup removes it.
static void launcher(const WCHAR *fresh, const WCHAR *file) {
    if (lstrlenW(file)>32000) return;
    for (int i=1; i<10; i++) { beside(file,L".old",i); DeleteFileW(value); }
    if (same(fresh,file)) return;
    beside(file,L".new",0);
    lstrcpyW(next,value);
    int ok=CopyFileW(fresh,next,FALSE);
    HANDLE f=ok ? CreateFileW(next,GENERIC_WRITE,0,NULL,OPEN_EXISTING,0,NULL) : INVALID_HANDLE_VALUE;
    ok=f!=INVALID_HANDLE_VALUE && FlushFileBuffers(f);
    if (f!=INVALID_HANDLE_VALUE) CloseHandle(f);
    if (ok && !MoveFileExW(next,file,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
        for (int i=1; i<10; i++) {
            beside(file,L".old",i);
            if (!MoveFileExW(file,value,0)) continue;
            if (!MoveFileExW(next,file,MOVEFILE_WRITE_THROUGH)) MoveFileExW(value,file,0);
            break;
        }
    }
    DeleteFileW(next);
    // Explorer remembers icons by their file's name.
    SHChangeNotify(SHCNE_UPDATEITEM,SHCNF_PATHW,file,NULL);
    SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,NULL,NULL);
}
static WCHAR from[32768], to[32768];
// Bring back every file that is missing or isn't as it was packed, one at a
// time, so that stopping half-way leaves nothing worse than before.
static int mend(int a, int b) {
    WIN32_FIND_DATAW item;
    if (a>31000 || b>31000) return 0;
    CreateDirectoryW(to,NULL);
    lstrcpyW(from+a,L"\\*");
    HANDLE h=FindFirstFileW(from,&item);
    if (h==INVALID_HANDLE_VALUE) return 0;
    int ok=1;
    do {
        if (!lstrcmpW(item.cFileName,L".") || !lstrcmpW(item.cFileName,L"..")) continue;
        from[a]=to[b]=L'\\';
        lstrcpyW(from+a+1,item.cFileName);
        lstrcpyW(to+b+1,item.cFileName);
        if (item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!mend(lstrlenW(from),lstrlenW(to))) ok=0;
        } else {
            launcher(from,to);
            if (!same(from,to)) ok=0;
        }
    } while (FindNextFileW(h,&item));
    if (GetLastError()!=ERROR_NO_MORE_FILES) ok=0;
    FindClose(h);
    return ok;
}
static DWORD change(int argc, WCHAR **argv) {
    if (argc==4 && !lstrcmpW(argv[1],L"mend")) {
        if (lstrlenW(argv[2])>31000 || lstrlenW(argv[3])>31000) return 8;
        lstrcpyW(from,argv[2]);
        lstrcpyW(to,argv[3]);
        return mend(lstrlenW(from),lstrlenW(to)) ? 0 : 8;
    }
    if (argc==4 && !lstrcmpW(argv[1],L"launcher")) { launcher(argv[2],argv[3]); return 0; }
    if (argc==3 && !lstrcmpW(argv[1],L"sync")) {
        lstrcpyW(value,argv[2]);
        return flush_tree(lstrlenW(value)) ? 0 : 7;
    }
    if (argc!=4 || !*argv[3]) return 2;
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER,argv[2],0,NULL,0,KEY_QUERY_VALUE|KEY_SET_VALUE,NULL,&key,NULL)) return 3;
    DWORD type=REG_EXPAND_SZ, bytes=sizeof(value)-sizeof(WCHAR);
    LONG r=RegQueryValueExW(key,L"Path",NULL,&type,(BYTE*)value,&bytes);
    if (r==ERROR_FILE_NOT_FOUND) { value[0]=0; type=REG_EXPAND_SZ; }
    else if (r || (type!=REG_SZ && type!=REG_EXPAND_SZ)) return 4;
    int add=!lstrcmpW(argv[1],L"add"), found=0, kept=0;
    for (WCHAR *p=value;;) {
        WCHAR *q=p;
        while (*q && *q!=L';') q++;
        int more=*q!=0;
        *q=0;
        if (!lstrcmpiW(p,argv[3])) found=1;
        else {
            if (kept++) lstrcatW(next,L";");
            lstrcatW(next,p);
        }
        if (!more) break;
        p=q+1;
    }
    if (found==add) return 0;
    if (add) {
        if (lstrlenW(next)+lstrlenW(argv[3])+2>32768) return 5;
        if (*next) lstrcatW(next,L";");
        lstrcatW(next,argv[3]);
    }
    return RegSetValueExW(key,L"Path",0,type,(BYTE*)next,(lstrlenW(next)+1)*sizeof(WCHAR)) ? 6 : 0;
}
void entry(void) {
    int argc;
    WCHAR **argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    ExitProcess(argv ? change(argc,argv) : 1);
}
