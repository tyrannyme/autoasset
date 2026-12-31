// A read-only mapping lets the kit pull the first block without copying a
// whole recording. Keep it until studio_stop has joined the audio thread.
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#endif
static void *mapped;
static size_t mapped_size;
static void unmap_mix(void *p, size_t size) {
#ifdef _WIN32
    (void)size; UnmapViewOfFile(p);
#else
    munmap(p,size);
#endif
}
static void release_pcm(short *samples) {
    if (mapped) unmap_mix(mapped,mapped_size);
    else free(samples);
    mapped=NULL;
}
static void *map_mix(const uint8_t *path,size_t n,size_t size) {
    if (!n || n>32767 || memchr(path,0,n)) return NULL;
#ifdef _WIN32
    WCHAR name[32768];
    int len=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,(const char*)path,n,name,32767);
    if (!len) return NULL;
    name[len]=0;
    HANDLE f=CreateFileW(name,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,0,NULL);
    if (f==INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER actual;
    HANDLE m=GetFileSizeEx(f,&actual) && actual.QuadPart==size ?
        CreateFileMappingW(f,NULL,PAGE_READONLY,0,0,NULL) : NULL;
    CloseHandle(f);
    if (!m) return NULL;
    void *p=MapViewOfFile(m,FILE_MAP_READ,0,0,size);
    CloseHandle(m);
    return p;
#else
    char name[32768]; memcpy(name,path,n); name[n]=0;
    int fd=open(name,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if (fd<0) return NULL;
    struct stat st;
    void *p=fstat(fd,&st)==0 && S_ISREG(st.st_mode) && st.st_size==size ?
        mmap(NULL,size,PROT_READ,MAP_PRIVATE,fd,0) : MAP_FAILED;
    close(fd);
    return p==MAP_FAILED?NULL:p;
#endif
}
