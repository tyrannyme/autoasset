// One window owner per desktop and application ID. File paths are UTF-8,
// passed as data only. The primary polls on its UI thread.
#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PATH_LIMIT=65536, TOKEN_LIMIT=4096 };
static int valid_id(const char *id, size_t n) {
    return n && n<=64 && !memchr(id,0,n) &&
        strspn(id,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")==n;
}

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
extern HWND studio_hwnd(uint64_t);
static HWND receiver;
static HANDLE owner;
static char pending[PATH_LIMIT];
static size_t count;
static LRESULT CALLBACK incoming(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg!=WM_COPYDATA) return DefWindowProcA(h,msg,w,l);
    COPYDATASTRUCT *data=(COPYDATASTRUCT *)l;
    if (count || data->dwData!=1 || data->cbData>PATH_LIMIT || !data->cbData) return 0;
    if (((char *)data->lpData)[data->cbData-1] || memchr(data->lpData,0,data->cbData-1)) return 0;
    count=data->cbData;
    memcpy(pending,data->lpData,count);
    return 1;
}
static int claim(const char *id, const char *path, size_t len) {
    char name[96];
    snprintf(name,sizeof name,"Auto.Open.%s",id);
    HANDLE lock=CreateMutexA(NULL,FALSE,name);
    if (!lock) return -1;
    if (GetLastError()!=ERROR_ALREADY_EXISTS) {
        WNDCLASSA cls={0};
        cls.lpfnWndProc=incoming;
        cls.lpszClassName=name;
        cls.hInstance=GetModuleHandleW(NULL);
        if (RegisterClassA(&cls))
            receiver=CreateWindowExA(0,name,"",0,0,0,0,0,HWND_MESSAGE,NULL,cls.hInstance,NULL);
        if (!receiver) { CloseHandle(lock); return -1; }
        owner=lock;
        return 1;
    }
    CloseHandle(lock);
    for (int i=0;i<100;i++) {
        HWND target=FindWindowExA(HWND_MESSAGE,NULL,name,NULL);
        if (target) {
            DWORD pid=0;
            GetWindowThreadProcessId(target,&pid);
            if (pid) AllowSetForegroundWindow(pid);
            COPYDATASTRUCT message={1,(DWORD)(len+1),(void *)path};
            DWORD_PTR ok=0;
            if (!SendMessageTimeoutW(target,WM_COPYDATA,0,(LPARAM)&message,
                                     SMTO_ABORTIFHUNG|SMTO_BLOCK,3000,&ok)) return -1;
            if (ok) return 2;
        }
        Sleep(10);
    }
    return -1;
}
int studio_next_open(char *out, size_t cap) {
    if (!receiver) return 0;
    MSG m;
    PeekMessageW(&m,receiver,0,0,PM_NOREMOVE);
    if (!count || cap<count) return 0;
    size_t n=count;
    memcpy(out,pending,n);
    count=0;
    return (int)n;
}
int studio_activate(uint64_t host, int check) {
    HWND h=studio_hwnd(host);
    if (!h) return 0;
    if (check) return GetForegroundWindow()==h;
    if (IsIconic(h)) ShowWindow(h,SW_RESTORE);
    if (GetForegroundWindow()==h || SetForegroundWindow(h)) return 1;
    FLASHWINFO f={sizeof f,h,FLASHW_TRAY|FLASHW_TIMERNOFG,3,0};
    FlashWindowEx(&f);
    return 3;
}
#else
#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include "activation.h"
#include "activation-code.h"

static int inbox=-1;
static char token[TOKEN_LIMIT];
// Whose files they are: two starts that work on the same ones are one window, from whatever program somebody starts the second.
// A trial keeps to itself, and so does one with a home of its own.
static unsigned long long whose(void) {
    const char *trial=getenv("AUTO_TRIAL"), *parts[]={"HOME","XDG_DATA_HOME"};
    unsigned long long sum=trial && *trial && strcmp(trial,"0") ? 1469598103934665603ull : 14695981039346656037ull;
    for (int i=0;i<2;i++) {
        const char *said=getenv(parts[i]);
        char *real=said && *said ? realpath(said,NULL) : NULL;
        for (const char *p=real ? real : said ? said : "";;p++) {
            sum=(sum^(unsigned char)*p)*1099511628211ull;
            if (!*p) break;
        }
        free(real);
    }
    return sum;
}
static int claim(const char *id, const char *path, size_t len) {
    if (!getenv("WAYLAND_DISPLAY") && !getenv("DISPLAY")) return -1;
    struct sockaddr_un addr={.sun_family=AF_UNIX};
    int n=snprintf(addr.sun_path+1,sizeof addr.sun_path-1,"auto.%u.%s.%016llx",
                   (unsigned)getuid(),id,whose());
    if (n<=0 || n>=(int)sizeof addr.sun_path-1) return -1;
    socklen_t size=offsetof(struct sockaddr_un,sun_path)+1+n;
    int fd=socket(AF_UNIX,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    if (fd<0) return -1;
    int pass=1;
    if (setsockopt(fd,SOL_SOCKET,SO_PASSCRED,&pass,sizeof pass)) { close(fd); return -1; }
    if (!bind(fd,(struct sockaddr *)&addr,size)) {
        inbox=fd;
        return 1;
    }
    if (errno!=EADDRINUSE) { close(fd); return -1; }
    const char *t=getenv("XDG_ACTIVATION_TOKEN");
    if (!t || strlen(t)>=TOKEN_LIMIT) t="";
    struct iovec vec[2]={{(void *)path,len+1},{(void *)t,strlen(t)+1}};
    struct msghdr msg={.msg_name=&addr,.msg_namelen=size,.msg_iov=vec,.msg_iovlen=2};
    ssize_t sent=sendmsg(fd,&msg,MSG_NOSIGNAL);
    close(fd);
    return sent==(ssize_t)(len+strlen(t)+2) ? 2 : -1;
}
int studio_next_open(char *out, size_t cap) {
    if (inbox<0) return 0;
    char buf[PATH_LIMIT+TOKEN_LIMIT];
    struct iovec vec={buf,sizeof buf};
    union { struct cmsghdr align; char b[CMSG_SPACE(sizeof(struct ucred))]; } cred;
    struct msghdr msg={.msg_iov=&vec,.msg_iovlen=1,.msg_control=cred.b,.msg_controllen=sizeof cred.b};
    ssize_t n=recvmsg(inbox,&msg,0);
    if (n<2 || (msg.msg_flags&(MSG_TRUNC|MSG_CTRUNC)) || buf[n-1]) return 0;
    struct cmsghdr *c=CMSG_FIRSTHDR(&msg);
    if (!c || c->cmsg_level!=SOL_SOCKET || c->cmsg_type!=SCM_CREDENTIALS ||
        c->cmsg_len<CMSG_LEN(sizeof(struct ucred)) ||
        ((struct ucred*)CMSG_DATA(c))->uid!=getuid()) return 0;
    size_t bytes=strlen(buf)+1;
    if (bytes>cap || bytes>=n || n-bytes>sizeof token) return 0;
    memcpy(out,buf,bytes);
    memcpy(token,buf+bytes,n-bytes);
    return (int)bytes;
}
int studio_wl_activate(struct wl_registry *registry, uint32_t id, struct wl_surface *surface) {
    if (!*token || !registry || !id || !surface) return 0;
    struct xdg_activation_v1 *a=wl_registry_bind(registry,id,&xdg_activation_v1_interface,1);
    if (!a) return 0;
    xdg_activation_v1_activate(a,token,surface);
    xdg_activation_v1_destroy(a);
    return 2;
}
__attribute__((weak)) extern int studio_host(uint64_t,const char *,int);
int studio_activate(uint64_t host, int check) {
    int result=studio_host ? studio_host(host,NULL,check ? 22 : 21) : 0;
    if (!check) token[0]=0;
    return result;
}
#endif

int studio_launch(const char *name,size_t n,const char *file,size_t len) {
    if (!n || n>64 || len>=PATH_LIMIT || (len && memchr(file,0,len))) return -1;
    char id[65], path[PATH_LIMIT];
    memcpy(id,name,n); id[n]=0;
    if (!valid_id(id,n)) return -1;
    if (len) memcpy(path,file,len);
    path[len]=0;
    return claim(id,path,len);
}
