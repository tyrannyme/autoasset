// libva for a program that must also start where there is none. FFmpeg links to these names. Opening a display loads the
// computer's own library and finds them all in it, or there is no display, and FFmpeg calls nothing else without one.
#include <dlfcn.h>

#define CALLS(X) \
    X(vaAcquireBufferHandle) X(vaBeginPicture) X(vaCreateBuffer) X(vaCreateConfig) X(vaCreateContext) X(vaCreateImage) \
    X(vaCreateSurfaces) X(vaDeriveImage) X(vaDestroyBuffer) X(vaDestroyConfig) X(vaDestroyContext) X(vaDestroyImage) \
    X(vaDestroySurfaces) X(vaEndPicture) X(vaEntrypointStr) X(vaErrorStr) X(vaExportSurfaceHandle) \
    X(vaGetConfigAttributes) X(vaGetImage) X(vaInitialize) X(vaMapBuffer) X(vaMaxNumEntrypoints) X(vaMaxNumImageFormats) \
    X(vaMaxNumProfiles) X(vaProfileStr) X(vaPutImage) X(vaQueryConfigEntrypoints) X(vaQueryConfigProfiles) \
    X(vaQueryImageFormats) X(vaQuerySurfaceAttributes) X(vaQueryVendorString) X(vaReleaseBufferHandle) X(vaRenderPicture) \
    X(vaSetDriverName) X(vaSetErrorCallback) X(vaSetInfoCallback) X(vaSyncBuffer) X(vaSyncSurface) X(vaTerminate) \
    X(vaUnmapBuffer)

// Each name jumps to the real one with its arguments untouched.
#define JUMP(name) \
    static void *real_##name __attribute__((used)); \
    __asm__(".text\n.globl " #name "\n.type " #name ",@function\n" #name ":\n jmp *real_" #name "(%rip)\n.size " #name ",.-" #name "\n");
CALLS(JUMP)

void *vaGetDisplayDRM(int fd) {
    void *va = dlopen("libva.so.2", RTLD_NOW | RTLD_LOCAL);
    void *drm = dlopen("libva-drm.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!va || !drm) return 0;
#define FIND(name) if (!(real_##name = dlsym(va, #name))) return 0;
    CALLS(FIND)
    void *(*open)(int) = (void *(*)(int))dlsym(drm, "vaGetDisplayDRM");
    return open ? open(fd) : 0;
}
