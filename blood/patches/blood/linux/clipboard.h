// Appended to the Linux shell, with access to both native selection owners.
#include <dlfcn.h>

// A separate event connection keeps XFixes notifications out of the input
// loop. A clipboard manager can replace a selection without changing owner.
static uint64_t studio_x_revision(LinuxShell *s) {
    X11ClipState *c=x11_clip_find(s);
    if (!c || !c->atom_clipboard) return 0;
    if (!c->watch) {
        static void *lib;
        if (!lib) lib=dlopen("libxcb-xfixes.so.0",RTLD_LOCAL|RTLD_NOW);
        if (!lib) return 0;
        xcb_void_cookie_t (*version)(xcb_connection_t *,uint32_t,uint32_t)=dlsym(lib,"xcb_xfixes_query_version");
        xcb_void_cookie_t (*select_input)(xcb_connection_t *,uint32_t,uint32_t,uint32_t)=
            dlsym(lib,"xcb_xfixes_select_selection_input_checked");
        if (!version || !select_input) return 0;
        xcb_connection_t *watch=xcb_connect(NULL,NULL);
        if (xcb_connection_has_error(watch)) { xcb_disconnect(watch); return 0; }
        xcb_discard_reply(watch,version(watch,1,0).sequence);
        xcb_generic_error_t *error=xcb_request_check(watch,select_input(watch,s->xwin,c->atom_clipboard,7));
        if (error || xcb_connection_has_error(watch)) {
            free(error); xcb_disconnect(watch); return 0;
        }
        c->watch=watch;
    }
    // Round trip before draining events, including changes from another client.
    xcb_get_input_focus_reply_t *reply=xcb_get_input_focus_reply(c->watch,xcb_get_input_focus(c->watch),NULL);
    if (!reply) return 0;
    free(reply);
    xcb_generic_event_t *e;
    while ((e=xcb_poll_for_event(c->watch))) { ++c->revision; free(e); }
    return c->revision+1;
}
uint64_t studio_linux_stamp(uint64_t host) {
    BORROW_SHELL(s,host);
    if (!s) return 0;
    if (s->xcb) return studio_x_revision(s);
    WlClipState *c=wl_clip_find(s);
    if (!c || !c->dev || !c->has_serial || !s->focused) return 0;
    return c->revision+1;
}
int studio_linux_forms(uint64_t host,uint64_t stamp,const uint8_t *text,size_t len,
                       const uint8_t *svg,size_t ns,const uint8_t *png,size_t np) {
    if (!stamp || stamp!=studio_linux_stamp(host)) return 0;
    BORROW_SHELL(s,host);
    if (!s) return 0;
    if (s->xcb) {
        size_t limit=(size_t)xcb_get_maximum_request_length(s->xcb)*4;
        if (limit<1024 || ns>limit-1024 || np>limit-1024 || len>limit-1024) return 0;
    }
    StudioForm src[2]={{(uint8_t *)svg,ns},{(uint8_t *)png,np}};
    for (int i=0;i<2;i++) if (src[i].len) {
        uint8_t *p=malloc(src[i].len);
        if (!p) { studio_clear(studio_next); return 0; }
        memcpy(p,src[i].data,src[i].len);
        studio_next[i]=(StudioForm){p,src[i].len};
    }
    int ok=s->xcb ? x11_clipboard_write(s,text,len) : wayland_clipboard_write(s,text,len);
    studio_clear(studio_next);
    return ok;
}
