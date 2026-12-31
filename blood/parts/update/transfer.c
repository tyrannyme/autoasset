// One worker per application. The owner polls from the event loop. Only the
// worker writes a download. No path is supplied by a remote manifest.
#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <winhttp.h>
#include <io.h>
#include <process.h>
#define PATH_CHARS 32768
static wchar_t root[PATH_CHARS], part[PATH_CHARS], channel[PATH_CHARS], active[PATH_CHARS];
#define discard() DeleteFileW(part)
#define open_part() _wfopen(part,L"rb")
#else
#include <curl/curl.h>
#ifdef __APPLE__
#include <CommonCrypto/CommonDigest.h>
extern int au_bundle_open(char *, size_t, char *, size_t);
extern int au_bundle_hash(const unsigned char *, const char *);
extern int au_bundle_install(const char *, const char *, const char *, const char *, int, int (*)(void));
#else
#include <dlfcn.h>
#include <openssl/evp.h>
#endif
#include <sys/stat.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <unistd.h>
static char image[PATH_MAX], part[PATH_MAX], folder[PATH_MAX];
static struct stat original;
#define discard() unlink(part)
#define open_part() fopen(part,"rb")
#endif

static atomic_int state, stopped;
static atomic_uint_fast64_t received;
static uint64_t size;
static char url[2048], digest[89];
static unsigned char info[65536];
static FILE *output;
static int opened;

#ifdef _WIN32
static int current(void) {
    wchar_t file[PATH_CHARS];
    swprintf(file,PATH_CHARS,L"%ls\\current",root);
    FILE *fp = _wfopen(file,L"rb");
    if (!fp) return 0;
    char v[96] = {0};
    size_t n = fread(v,1,sizeof v-1,fp);
    fclose(fp);
    if (!n || n>=sizeof v-1 || strspn(v,"0123456789.")!=n) return 0;
    swprintf(file,PATH_CHARS,L"%ls\\v%hs\\window.exe",root,v);
    return !_wcsicmp(file,active);
}
#else
static int current(void) {
    struct stat now;
#ifdef __APPLE__
    return !lstat(image,&now) && S_ISDIR(now.st_mode) &&
        now.st_dev == original.st_dev && now.st_ino == original.st_ino;
#else
    return !lstat(image,&now) && S_ISREG(now.st_mode) &&
        now.st_dev == original.st_dev && now.st_ino == original.st_ino;
#endif
}
#endif

int32_t au_failed(void) {
#ifdef _WIN32
    wchar_t flag[2];
    if (GetEnvironmentVariableW(L"AUTO_UPDATE_FAILED",flag,2)==1 && flag[0]==L'1') {
        SetEnvironmentVariableW(L"AUTO_UPDATE_FAILED",NULL);
        return 1;
    }
#endif
    return 0;
}

int32_t au_open(uint8_t *buf, size_t cap) {
    if (opened || cap < 2) return 0;
#ifdef _WIN32
    DWORD len=GetModuleFileNameW(NULL,active,PATH_CHARS);
    if (!len || len>=PATH_CHARS-150) return 0;
    wcscpy(root,active);
    wchar_t *p = wcsrchr(root,L'\\');
    if (!p) return 0;
    *p=0;
    swprintf(channel,PATH_CHARS,L"%ls\\channel.json",root);
    p=wcsrchr(root,L'\\');
    if (!p) return 0;
    *p=0;
    if (!current()) return 0;
    swprintf(part,PATH_CHARS,L"%ls\\update-%lu.exe",root,GetCurrentProcessId());
    FILE *fp = _wfopen(channel,L"rb");
#elif defined(__APPLE__)
    char channel[PATH_MAX];
    if (!au_bundle_open(image,sizeof image,channel,sizeof channel) ||
        strlen(image)>PATH_MAX-50 || lstat(image,&original) || !current()) return 0;
    strcpy(folder,image);
    *strrchr(folder,'/')=0;
    if (access(folder,W_OK)) return 0;
    FILE *fp=fopen(channel,"rb");
#else
    const char *app = getenv("APPIMAGE"), *mount = getenv("APPDIR");
    char expected[PATH_MAX], actual[PATH_MAX];
    if (!app || *app!='/' || !mount || *mount!='/' || strlen(app)>PATH_MAX-50 ||
        strlen(mount)>PATH_MAX-50 || !realpath("/proc/self/exe",actual)) return 0;
    snprintf(expected,sizeof expected,"%s/usr/bin/window",mount);
    if (strcmp(expected,actual)) return 0;
    strcpy(image,app); strcpy(folder,app);
    char *p=strrchr(folder,'/');
    if (!p) return 0;
    *p=0;
    if (access(folder,W_OK) || lstat(image,&original) || !current()) return 0;
    snprintf(expected,sizeof expected,"%s/usr/bin/channel.json",mount);
    FILE *fp=fopen(expected,"rb");
#endif
    if (!fp) return 0;
    size_t n=fread(buf,1,cap,fp);
    fclose(fp);
    if (!n || n==cap) return 0;
    opened=1;
    return (int32_t)n;
}

static size_t write_bytes(void *b,size_t width,size_t n,void *unused) {
    (void)unused;
    uint64_t off=atomic_load(&received);
    size_t count=n*width;
    if (atomic_load(&stopped) || count>(size ? size : sizeof info)-off) return 0;
    if (size) {
        if (fwrite(b,1,count,output)!=count) return 0;
    } else memcpy(info+off,b,count);
    atomic_store(&received,off+count);
    return count;
}

// Hash the file on disk, including at apply time. A modified pending file
// must not become executable merely because a previous download verified.
static int verified(void) {
    FILE *fp=open_part();
    if (!fp) return 0;
    unsigned char block[32768], sum[64];
#ifndef __APPLE__
    char encoded[92];
#endif
    uint64_t total=0;
#ifdef _WIN32
    BCRYPT_ALG_HANDLE alg=NULL;
    BCRYPT_HASH_HANDLE ctx=NULL;
    int ok=BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA512_ALGORITHM,NULL,0)==0 &&
        BCryptCreateHash(alg,&ctx,NULL,0,NULL,0,0)==0;
#elif defined(__APPLE__)
    CC_SHA512_CTX ctx;
    int ok=CC_SHA512_Init(&ctx);
#else
    EVP_MD_CTX *ctx=EVP_MD_CTX_new();
    int ok=ctx && EVP_DigestInit_ex(ctx,EVP_sha512(),NULL)==1;
#endif
    while (ok && total<=size) {
        size_t n=fread(block,1,sizeof block,fp);
        if (!n) break;
        total+=n;
#ifdef _WIN32
        ok=BCryptHashData(ctx,block,(ULONG)n,0)==0;
#elif defined(__APPLE__)
        ok=CC_SHA512_Update(&ctx,block,(CC_LONG)n);
#else
        ok=EVP_DigestUpdate(ctx,block,n)==1;
#endif
    }
    ok=ok && total==size && !ferror(fp);
    fclose(fp);
#ifdef _WIN32
    DWORD count=sizeof encoded;
    ok=ok && BCryptFinishHash(ctx,sum,sizeof sum,0)==0 &&
        CryptBinaryToStringA(sum,64,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,encoded,&count);
    if (ctx) BCryptDestroyHash(ctx);
    if (alg) BCryptCloseAlgorithmProvider(alg,0);
#elif defined(__APPLE__)
    return ok && CC_SHA512_Final(sum,&ctx) && au_bundle_hash(sum,digest);
#else
    ok=ok && EVP_DigestFinal_ex(ctx,sum,NULL)==1 && EVP_EncodeBlock((unsigned char *)encoded,sum,64)==88;
    EVP_MD_CTX_free(ctx);
#endif
#ifndef __APPLE__
    return ok && !memcmp(encoded,digest,88);
#endif
}

#ifdef _WIN32
static int get(void) {
    wchar_t address[2048],host[256],path[2048];
    URL_COMPONENTS u={0};
    u.dwStructSize=sizeof u;
    u.lpszHostName=host; u.dwHostNameLength=256;
    u.lpszUrlPath=path; u.dwUrlPathLength=2048;
    if (!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,url,-1,address,2048) ||
        !WinHttpCrackUrl(address,0,0,&u)) return 0;
    HINTERNET session=WinHttpOpen(L"AutoParts/1",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,NULL,NULL,0);
    if (!session) return 0;
    WinHttpSetTimeouts(session,5000,5000,10000,30000);
    HINTERNET conn=WinHttpConnect(session,host,u.nPort,0);
    HINTERNET req=conn ? WinHttpOpenRequest(conn,L"GET",path,NULL,NULL,NULL,
        u.nScheme==INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : NULL;
    DWORD code=0, len=sizeof code;
    int ok=req && WinHttpSendRequest(req,NULL,0,NULL,0,0,0) &&
        WinHttpReceiveResponse(req,NULL) &&
        WinHttpQueryHeaders(req,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,NULL,&code,&len,NULL) && code==200;
    while (ok) {
        unsigned char data[32768];
        DWORD got=0;
        ok=WinHttpReadData(req,data,sizeof data,&got) != 0;
        if (!got) break;
        ok=ok && write_bytes(data,1,got,NULL)==got;
    }
    if (req) WinHttpCloseHandle(req);
    if (conn) WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session);
    return ok;
}
#else
static int progress(void *p,curl_off_t a,curl_off_t b,curl_off_t c,curl_off_t d) {
    (void)p; (void)a; (void)b; (void)c; (void)d;
    return atomic_load(&stopped);
}
static int get(void) {
#ifdef __linux__
    // Ubuntu versions these symbols as CURL_OPENSSL_4. Fedora exports the
    // same API unversioned. Resolve it once the update worker needs it so
    // even commands using stderr never get a loader warning at startup.
    static void *lib;
    if (!lib) lib=dlopen("libcurl.so.4",RTLD_NOW|RTLD_LOCAL);
    if (!lib) return 0;
#define LOAD(name) __typeof__(&name) name=dlsym(lib,#name); if (!name) return 0
    LOAD(curl_easy_init);
    LOAD(curl_easy_setopt);
    LOAD(curl_easy_perform);
    LOAD(curl_easy_getinfo);
    LOAD(curl_easy_cleanup);
#undef LOAD
#endif
    CURL *c=curl_easy_init();
    if (!c) return 0;
    curl_easy_setopt(c,CURLOPT_URL,url);
    curl_easy_setopt(c,CURLOPT_USERAGENT,"AutoParts/1");
    curl_easy_setopt(c,CURLOPT_FOLLOWLOCATION,1L);
    curl_easy_setopt(c,CURLOPT_MAXREDIRS,6L);
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(c,CURLOPT_REDIR_PROTOCOLS_STR,"https");
#else
    curl_easy_setopt(c,CURLOPT_REDIR_PROTOCOLS,(long)CURLPROTO_HTTPS);
#endif
    curl_easy_setopt(c,CURLOPT_NOSIGNAL,1L);
    curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT,5L);
    curl_easy_setopt(c,CURLOPT_TIMEOUT,size ? 900L : 20L);
    curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,write_bytes);
    curl_easy_setopt(c,CURLOPT_XFERINFOFUNCTION,progress);
    curl_easy_setopt(c,CURLOPT_NOPROGRESS,0L);
    long status=0;
    CURLcode result=curl_easy_perform(c);
    curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&status);
    curl_easy_cleanup(c);
    return result==CURLE_OK && status==200;
}
#endif
static int download(void) {
    if (!size) return get() ? 1 : -1;
#ifdef _WIN32
    output=_wfopen(part,L"wbx");
#else
    snprintf(part,sizeof part,"%s.update-XXXXXX",image);
    int fd=mkstemp(part);
    if (fd<0) return -1;
    output=fdopen(fd,"wb");
    if (!output) { close(fd); discard(); return -1; }
#endif
    if (!output) return -1;
    int ok=get() && fflush(output)==0;
#ifdef _WIN32
    ok=ok && _commit(_fileno(output))==0;
#elif defined(__APPLE__)
    ok=ok && fsync(fileno(output))==0;
#else
    ok=ok && fchmod(fileno(output),0755)==0 && fsync(fileno(output))==0;
#endif
    if (fclose(output)!=0) ok=0;
    if (ok && !atomic_load(&stopped) && verified()) return 2;
    discard();
    return -1;
}
#ifdef _WIN32
static unsigned __stdcall worker(void *unused) {
#else
static void *worker(void *unused) {
#endif
    (void)unused;
    int result=download();
    atomic_store(&state,result);
    return 0;
}

int32_t au_start(const uint8_t *s,size_t n,uint64_t expected,const uint8_t *hash,size_t h) {
    if (!opened || !n || n>=sizeof url || memchr(s,0,n) || (expected && h!=88) ||
        atomic_load(&state)==3 || atomic_load(&state)==2) return 0;
    memcpy(url,s,n); url[n]=0;
    if (strncmp(url,"https://github.com/",19) && strncmp(url,"http://127.0.0.1:",17)) return 0;
    if (expected) memcpy(digest,hash,88);
    size=expected;
    atomic_store(&received,0);
    atomic_store(&stopped,0);
    atomic_store(&state,3);
#ifdef _WIN32
    uintptr_t thread=_beginthreadex(NULL,0,worker,NULL,0,NULL);
    if (thread) { CloseHandle((HANDLE)thread); return 1; }
#else
    pthread_t thread;
    if (!pthread_create(&thread,NULL,worker,NULL)) { pthread_detach(thread); return 1; }
#endif
    atomic_store(&state,-1);
    return 0;
}
int32_t au_poll(void) { return atomic_load(&state); }
uint64_t au_bytes(void) { return atomic_load(&received); }
int32_t au_info(uint8_t *p,size_t cap) {
    if (au_poll()!=1 || au_bytes()>cap) return 0;
    memcpy(p,info,(size_t)au_bytes());
    return (int32_t)au_bytes();
}
void au_stop(void) { atomic_store(&stopped,1); }
int32_t au_apply(const uint8_t *resume,size_t n,int32_t restart) {
    if (au_poll()!=2 || n>4096 || (n && memchr(resume,0,n)) || !current() || !verified()) goto fail;
    char token[4097];
    if (n) memcpy(token,resume,n);
    token[n]=0;
#ifdef _WIN32
    wchar_t text[4097], cmd[PATH_CHARS+128];
    if (!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,token,-1,text,4097)) goto fail;
    SetEnvironmentVariableW(L"AUTO_REOPEN",text);
    swprintf(cmd,PATH_CHARS+128,L"\"%ls\" /S --updated --waitpid=%lu %ls",part,GetCurrentProcessId(),restart ? L"--force-run" : L"");
    STARTUPINFOW si={0}; si.cb=sizeof si;
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(part,cmd,NULL,NULL,FALSE,0,NULL,NULL,&si,&pi)) goto fail;
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
#elif defined(__APPLE__)
    if (!au_bundle_install(image,part,url,token,restart,current)) goto fail;
    discard();
#else
    if (restart && setenv("AUTO_REOPEN",token,1)) goto fail;
    if (rename(part,image)) goto fail;
    int dir=open(folder,O_RDONLY|O_DIRECTORY);
    if (dir>=0) { fsync(dir); close(dir); }
    if (restart) {
        execl(image,image,(char *)NULL);
        return 0;
    }
#endif
    return 1;
fail:
    if (au_poll()==2) { discard(); atomic_store(&state,-1); }
    return 0;
}
