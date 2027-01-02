// One worker per application. The owner polls from the event loop. Only the
// worker writes a download. No path is supplied by a remote manifest.
#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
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
// Older curls may not start twice at once. auto.fetch has the same lock, and the linker makes them one.
__attribute__((weak)) pthread_mutex_t auto_curl_start = PTHREAD_MUTEX_INITIALIZER;
static char image[PATH_MAX], part[PATH_MAX], folder[PATH_MAX];
static struct stat original;
#define discard() unlink(part)
#define open_part() fopen(part,"rb")
#endif

static atomic_int state, stopped;
// What the last server said: an HTTP status, 0 without an answer, or -1 when this computer has no libcurl.
static atomic_int reply;
static atomic_uint_fast64_t received;
static uint64_t size;
static char url[2048], digest[89];
static unsigned char info[65536];
static FILE *output;
static int opened;

// The worker owns one open staging file. Never discover a partial by name,
// and never reuse one across a release change or an explicit cancellation.
static uint64_t prefix, saved_size;
static char saved_url[sizeof url], saved_digest[sizeof digest];
static int accepted, disk_error;
static void clear_partial(void) {
    if (!prefix) return;
    fclose(output);
    output=NULL;
    discard();
    prefix=0;
}
static void cleanup_partial(void) {
    if (atomic_load(&state)!=3) clear_partial();
}
static int response(long code,const char *range) {
    if (code==206 && prefix && size) {
        char expected[96];
        snprintf(expected,sizeof expected,"bytes %llu-%llu/%llu",
            (unsigned long long)prefix,(unsigned long long)(size-1),(unsigned long long)size);
        return range && !strcmp(range,expected);
    }
    if (code!=200) return 0;
    if (prefix && size) {
        if (fseek(output,0,SEEK_SET)) return 0;
#ifdef _WIN32
        if (_chsize_s(_fileno(output),0)) return 0;
#else
        if (ftruncate(fileno(output),0)) return 0;
#endif
        prefix=0;
        atomic_store(&received,0);
    }
    return 1;
}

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
    atexit(cleanup_partial);
    opened=1;
    return (int32_t)n;
}

static size_t write_bytes(void *b,size_t width,size_t n,void *unused) {
    (void)unused;
    uint64_t off=atomic_load(&received);
    size_t count=n*width;
    if (!accepted || atomic_load(&stopped) || count>(size ? size : sizeof info)-off) return 0;
    if (size) {
        if (fwrite(b,1,count,output)!=count) { disk_error=1; return 0; }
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
    wchar_t header[96];
    if (size && prefix) swprintf(header,96,L"Range: bytes=%llu-\r\n",(unsigned long long)prefix);
    int ok=req && WinHttpSendRequest(req,size && prefix ? header : NULL,
        size && prefix ? (DWORD)-1 : 0,NULL,0,0,0) &&
        WinHttpReceiveResponse(req,NULL) &&
        WinHttpQueryHeaders(req,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,NULL,&code,&len,NULL);
    char range[96]={0};
    if (ok && code==206) {
        DWORD cap=sizeof header;
        ok=WinHttpQueryHeaders(req,WINHTTP_QUERY_CONTENT_RANGE,NULL,header,&cap,NULL) &&
           WideCharToMultiByte(CP_UTF8,0,header,-1,range,sizeof range,NULL,NULL);
    }
    atomic_store(&reply,(int)code);
    accepted=ok=ok && response(code,range);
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
// libcurl calls this once per header, including redirects and proxy replies.
static size_t header(char *line,size_t w,size_t n,void *unused) {
    (void)unused;
    static long code;
    static char range[96];
    size_t len=w*n;
    if (len>5 && !memcmp(line,"HTTP/",5)) {
        accepted=0; code=0; range[0]=0;
        const char *p=memchr(line,' ',len);
        if (p && line+len-p>=4)
            code=(p[1]-'0')*100+(p[2]-'0')*10+p[3]-'0';
    } else if (len>=14 && !strncasecmp(line,"Content-Range:",14)) {
        size_t a=14,b=len;
        while (a<b && (line[a]==' ' || line[a]=='\t')) ++a;
        while (b>a && strchr(" \t\r\n",line[b-1])) --b;
        if (b-a>=sizeof range || range[0] || memchr(line+a,0,b-a)) return 0;
        memcpy(range,line+a,b-a); range[b-a]=0;
    } else if ((len==2 && !memcmp(line,"\r\n",2)) || (len==1 && *line=='\n')) {
        accepted=response(code,range);
    }
    return len;
}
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
    if (!lib) { atomic_store(&reply,-1); return 0; }
#define LOAD(name) __typeof__(&name) name=dlsym(lib,#name); if (!name) return 0
    LOAD(curl_easy_init);
    LOAD(curl_easy_setopt);
    LOAD(curl_easy_perform);
    LOAD(curl_easy_getinfo);
    LOAD(curl_easy_cleanup);
#undef LOAD
#endif
    pthread_mutex_lock(&auto_curl_start);
    CURL *c=curl_easy_init();
    pthread_mutex_unlock(&auto_curl_start);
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
    // A release can be large and a line slow, so a download only ends after half a minute of silence.
    if (size) {
        curl_easy_setopt(c,CURLOPT_LOW_SPEED_LIMIT,1L);
        curl_easy_setopt(c,CURLOPT_LOW_SPEED_TIME,30L);
    } else curl_easy_setopt(c,CURLOPT_TIMEOUT,20L);
    char range[40];
    if (prefix && size) {
        snprintf(range,sizeof range,"%llu-",(unsigned long long)prefix);
        curl_easy_setopt(c,CURLOPT_RANGE,range);
    }
    curl_easy_setopt(c,CURLOPT_SUPPRESS_CONNECT_HEADERS,1L);
    curl_easy_setopt(c,CURLOPT_HEADERFUNCTION,header);
    curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,write_bytes);
    curl_easy_setopt(c,CURLOPT_XFERINFOFUNCTION,progress);
    curl_easy_setopt(c,CURLOPT_NOPROGRESS,0L);
    long status=0;
    CURLcode result=curl_easy_perform(c);
    curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&status);
    atomic_store(&reply,(int)status);
    curl_easy_cleanup(c);
    return result==CURLE_OK && accepted && (status==200 || status==206);
}
#endif
static int download(void) {
    accepted=disk_error=0;
    if (!size) return get() ? 1 : -1;
    if (prefix && (size!=saved_size || strcmp(url,saved_url) || memcmp(digest,saved_digest,88)))
        clear_partial();
    atomic_store(&received,prefix);
    if (!prefix) {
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
    }
    int ok=get();
    uint64_t bytes=atomic_load(&received);
    if (fflush(output) || ferror(output)) disk_error=1;
    if (!disk_error && !atomic_load(&stopped) && bytes && bytes<size &&
        (accepted || (!ok && prefix && bytes==prefix))) {
        saved_size=size;
        strcpy(saved_url,url);
        memcpy(saved_digest,digest,88);
        prefix=bytes;
        return -1;
    }
    prefix=0;
    ok=ok && !disk_error && bytes==size;
#ifdef _WIN32
    ok=ok && _commit(_fileno(output))==0;
#elif defined(__APPLE__)
    ok=ok && fsync(fileno(output))==0;
#else
    ok=ok && fchmod(fileno(output),0755)==0 && fsync(fileno(output))==0;
#endif
    if (fclose(output)!=0) ok=0;
    output=NULL;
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
    atomic_store(&reply,0);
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
int32_t au_reply(void) { return atomic_load(&reply); }
uint64_t au_time(void) { return (uint64_t)time(NULL); }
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
    int result=au_bundle_install(image,part,url,token,restart,current);
    if (!result) goto fail;
    if (result==3) { discard(); atomic_store(&state,4); return 3; }
    discard();
#else
    if (restart && setenv("AUTO_REOPEN",token,1)) goto fail;
    if (rename(part,image)) goto fail;
    int dir=open(folder,O_RDONLY|O_DIRECTORY);
    // The replacement is visible even if persistence or restart fails.
    // Retrying the download here would target an image we no longer own.
    int durable=dir>=0 && fsync(dir)==0;
    if (dir>=0 && close(dir)) durable=0;
    atomic_store(&state,4);
    if (!durable) return 2;
    if (restart) {
        execl(image,image,(char *)NULL);
        return 3;
    }
#endif
    return 1;
fail:
    if (au_poll()==2) { discard(); atomic_store(&state,-1); }
    return 0;
}
