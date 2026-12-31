#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define COBJMACROS
#include <shlobj.h>
#include <windows.h>
// Shell items retain their absolute identities, including across directories.
static IDataObject *file_object(const char *files, size_t len, UINT count) {
  PIDLIST_ABSOLUTE *ids = calloc(count, sizeof(*ids));
  if (!ids)
    return NULL;
  WCHAR path[32768];
  UINT i = 0;
  while (len) {
    size_t bytes = strlen(files);
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, files,
                                (int)bytes, path, 32767);
    path[n] = 0;
    if (!n || FAILED(SHParseDisplayName(path, NULL, &ids[i], 0, NULL)))
      break;
    ++i;
    files += bytes + 1;
    len -= bytes + 1;
  }
  IShellItemArray *items = NULL;
  IDataObject *obj = NULL;
  if (i == count && SUCCEEDED(SHCreateShellItemArrayFromIDLists(
                        count, (PCIDLIST_ABSOLUTE *)ids, &items))) {
    IShellItemArray_BindToHandler(items, NULL, &BHID_DataObject,
                                  &IID_IDataObject, (void **)&obj);
    IShellItemArray_Release(items);
  }
  while (i)
    CoTaskMemFree((void *)ids[--i]);
  free(ids);
  return obj;
}
static int drag_files(uint64_t host, const char *files, size_t len,
                      size_t count) {
  (void)host;
  if (FAILED(OleInitialize(NULL)))
    return 0;
  IDataObject *obj = file_object(files, len, (UINT)count);
  DWORD effect = 0;
  if (obj) {
    HWND win = GetActiveWindow();
    ReleaseCapture();
    SHDoDragDrop(win, obj, NULL, DROPEFFECT_COPY, &effect);
    IDataObject_Release(obj);
  }
  OleUninitialize();
  return effect == DROPEFFECT_COPY;
}
#else
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <time.h>
#include <unistd.h>
__attribute__((weak)) extern int studio_host(uint64_t, const char *, int);
static void message(Display *d, Window target, Atom type, Window src, long a,
                    long b, long c, long e) {
  XEvent v = {.xclient = {.type = ClientMessage,
                          .display = d,
                          .window = target,
                          .message_type = type,
                          .format = 32,
                          .data.l = {src, a, b, c, e}}};
  XSendEvent(d, target, False, NoEventMask, &v);
}
static Window locate(Display *d, Window root, Atom aware, int *x, int *y,
                     unsigned *mask) {
  Window at = root, child, r, found = None;
  int a, b;
  while (XQueryPointer(d, at, &r, &child, x, y, &a, &b, mask) && child) {
    Atom type;
    int format;
    unsigned long count, more;
    unsigned char *p = NULL;
    if (!XGetWindowProperty(d, child, aware, 0, 1, False, XA_ATOM, &type,
                            &format, &count, &more, &p) &&
        count)
      found = child;
    if (p)
      XFree(p);
    at = child;
  }
  return found;
}
// Separate connection keeps the selection exchange out of Blood's input queue.
static int xdnd(const char *uri) {
  Display *d = XOpenDisplay(NULL);
  if (!d)
    return 0;
  Window root = DefaultRootWindow(d),
         src = XCreateSimpleWindow(d, root, 0, 0, 1, 1, 0, 0, 0), dst = None;
#define ATOM(x) XInternAtom(d, x, False)
  Atom aware = ATOM("XdndAware"), sel = ATOM("XdndSelection"),
       mime = ATOM("text/uri-list"), copy = ATOM("XdndActionCopy"),
       status = ATOM("XdndStatus"), finish = ATOM("XdndFinished"),
       enter = ATOM("XdndEnter"), leave = ATOM("XdndLeave"),
       pos = ATOM("XdndPosition"), drop = ATOM("XdndDrop");
  long version = 5;
  XChangeProperty(d, src, aware, XA_ATOM, 32, PropModeReplace,
                  (unsigned char *)&version, 1);
  XSetSelectionOwner(d, sel, src, CurrentTime);
  int sent = 0, ok = 0, accepted = 0;
  for (int tick = 0; tick < 1250; tick++) {
    int x = 0, y = 0;
    unsigned mask = 0;
    Window target = locate(d, root, aware, &x, &y, &mask);
    if (!sent && target != dst) {
      if (dst)
        message(d, dst, leave, src, 0, 0, 0, 0);
      dst = target;
      accepted = 0;
      if (dst)
        message(d, dst, enter, src, 5L << 24, mime, 0, 0);
    }
    if (!sent && dst)
      message(d, dst, pos, src, 0, ((long)(x & 65535) << 16) | (y & 65535),
              CurrentTime, copy);
    while (XPending(d)) {
      XEvent v;
      XNextEvent(d, &v);
      if (v.type == ClientMessage && v.xclient.message_type == status &&
          v.xclient.data.l[0] == dst)
        accepted = v.xclient.data.l[1] & 1;
      if (v.type == ClientMessage && v.xclient.message_type == finish) {
        ok = sent;
        goto done;
      }
      if (v.type == SelectionRequest) {
        XSelectionRequestEvent *q = &v.xselectionrequest;
        XEvent a = {.xselection = {.type = SelectionNotify,
                                   .display = d,
                                   .requestor = q->requestor,
                                   .selection = sel,
                                   .target = q->target,
                                   .time = q->time,
                                   .property = None}};
        if (q->target == mime && q->property) {
          XChangeProperty(d, q->requestor, q->property, mime, 8,
                          PropModeReplace, (const unsigned char *)uri,
                          strlen(uri));
          a.xselection.property = q->property;
        }
        XSendEvent(d, q->requestor, False, 0, &a);
      }
    }
    if (!sent && !(mask & Button1Mask)) {
      if (!dst || !accepted)
        break;
      message(d, dst, drop, src, 0, CurrentTime, 0, 0);
      sent = 1;
    }
    XFlush(d);
    nanosleep(&(struct timespec){.tv_nsec = 8000000}, NULL);
  }
done:
  if (!sent && dst)
    message(d, dst, leave, src, 0, 0, 0, 0);
  XCloseDisplay(d);
  return ok;
}
static int drag_files(uint64_t host, const char *files, size_t len,
                      size_t count) {
  // One CRLF-terminated file URI per entry. Escape newlines and percent signs
  // too.
  char *uri = malloc(len * 3 + count * 9 + 1);
  if (!uri)
    return 0;
  char *p = uri;
  static const char hex[] = "0123456789ABCDEF";
  for (size_t i = 0; i < len; i++) {
    unsigned char c = files[i];
    if (i == 0 || !files[i - 1]) {
      if (c != '/') {
        free(uri);
        return 0;
      }
      memcpy(p, "file://", 7);
      p += 7;
    }
    if (!c) {
      *p++ = '\r';
      *p++ = '\n';
    } else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || strchr("/-._~", c))
      *p++ = c;
    else {
      *p++ = '%';
      *p++ = hex[c >> 4];
      *p++ = hex[c & 15];
    }
  }
  *p = 0;
  // Stay within an ordinary X11 property transfer without INCR.
  int r = studio_host && p - uri <= 256000 ? studio_host(host, uri, 0) : 0;
  if (r < 0)
    r = xdnd(uri);
  free(uri);
  return r;
}
#endif

// A packed array of NUL-terminated UTF-8 strings. Validate before either host
// sees a path so a malformed entry cannot turn into a partial drag.
int studio_drag_many(uint64_t host, const char *files, size_t len) {
  if (!len || len > 256000 || !files || files[len - 1])
    return 0;
  size_t count = 0;
  for (size_t i = 0; i < len;) {
    size_t n = strlen(files + i);
    if (!n || n > 131068)
      return 0;
    i += n + 1;
    ++count;
  }
  return drag_files(host, files, len, count);
}

int studio_drag(uint64_t host, const char *file, size_t len) {
  if (!len || len > 131068 || !file || memchr(file, 0, len))
    return 0;
  char *copy = malloc(len + 1);
  if (!copy)
    return 0;
  memcpy(copy, file, len);
  copy[len] = 0;
  int r = studio_drag_many(host, copy, len + 1);
  free(copy);
  return r;
}
#ifdef _WIN32
#else
int studio_window(uint64_t handle, int action) {
  return studio_host ? studio_host(handle, NULL, action) : 0;
}
#endif

#ifndef _WIN32
#include <xcb/xcb.h>
__attribute__((weak)) extern int studio_inbox(uint64_t, char *, size_t,
                                              uint32_t *);
static struct {
  Display *d;
  Window window, sender;
  Atom enter, leave, position, drop, status, finished, copy, selection, mime,
      property;
  int accepted, bytes;
  char data[16384];
} inbox;
void studio_x11_event(uint32_t window, const void *event) {
  Display *d = inbox.d;
  if (!d || window != inbox.window)
    return;
  const xcb_generic_event_t *e = event;
  if ((e->response_type & 127) == XCB_CLIENT_MESSAGE) {
    const xcb_client_message_event_t *m = event;
    const uint32_t *v = m->data.data32;
    if (m->format != 32 || m->window != window)
      return;
    if (m->type == inbox.enter) {
      inbox.sender = v[0];
      inbox.accepted = 0;
      if (v[1] & 1) {
        Atom type;
        int format;
        unsigned long n, remaining;
        unsigned char *raw = NULL;
        if (!XGetWindowProperty(d, v[0], ATOM("XdndTypeList"), 0, 256, False,
                                XA_ATOM, &type, &format, &n, &remaining,
                                &raw) &&
            format == 32)
          for (unsigned k = 0; k < n; k++)
            if (((Atom *)raw)[k] == inbox.mime)
              inbox.accepted = 1;
        if (raw)
          XFree(raw);
      } else
        inbox.accepted =
            v[2] == inbox.mime || v[3] == inbox.mime || v[4] == inbox.mime;
    } else if (v[0] == inbox.sender) {
      if (m->type == inbox.leave)
        inbox.sender = 0;
      if (m->type == inbox.position)
        message(d, v[0], inbox.status, window, inbox.accepted, 0, 0,
                inbox.copy);
      if (m->type == inbox.drop && inbox.accepted) {
        inbox.accepted = 0;
        XConvertSelection(d, inbox.selection, inbox.mime, inbox.property,
                          window, v[2]);
      }
    }
  } else {
    const xcb_selection_notify_event_t *notice = event;
    if (!inbox.sender || notice->selection != inbox.selection ||
        notice->requestor != window)
      return;
    Atom type;
    int format;
    unsigned long n, left;
    unsigned char *raw = NULL;
    int ok = notice->property == inbox.property &&
             !XGetWindowProperty(d, window, inbox.property, 0,
                                 sizeof inbox.data / 4, True, inbox.mime, &type,
                                 &format, &n, &left, &raw) &&
             format == 8 && !left && n && n <= sizeof inbox.data;
    if (ok) {
      memcpy(inbox.data, raw, n);
      inbox.bytes = (int)n;
    }
    if (raw)
      XFree(raw);
    message(d, inbox.sender, inbox.finished, window, ok, ok ? inbox.copy : 0, 0,
            0);
    inbox.sender = 0;
  }
  XFlush(d);
}
static int x11_inbox(Window window, char *out, int cap) {
  Display *d = inbox.d;
  if (!d) {
    d = inbox.d = XOpenDisplay(NULL);
    if (!d)
      return 0;
    inbox.enter = ATOM("XdndEnter");
    inbox.leave = ATOM("XdndLeave");
    inbox.position = ATOM("XdndPosition");
    inbox.drop = ATOM("XdndDrop");
    inbox.status = ATOM("XdndStatus");
    inbox.finished = ATOM("XdndFinished");
    inbox.copy = ATOM("XdndActionCopy");
    inbox.mime = ATOM("text/uri-list");
    inbox.selection = ATOM("XdndSelection");
    inbox.property = ATOM("AUTO_URI");
  }
  if (inbox.window != window) {
    inbox.sender = inbox.accepted = inbox.bytes = 0;
    inbox.window = window;
    long version = 5;
    XChangeProperty(d, window, ATOM("XdndAware"), XA_ATOM, 32, PropModeReplace,
                    (unsigned char *)&version, 1);
    XFlush(d);
  }
  int n = inbox.bytes;
  if (n > 0 && n <= cap)
    memcpy(out, inbox.data, n);
  inbox.bytes = 0;
  return n <= cap ? n : 0;
}
static int digit(unsigned char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  return -1;
}
// Accept the first local file, preserving literal '+' and UTF-8.
int studio_uri(const char *src, size_t n, char *out, size_t cap) {
  size_t i = 0;
  while (i < n && (src[i] == '#' || src[i] == '\r' || src[i] == '\n')) {
    while (i < n && src[i] != '\n')
      i++;
    if (i < n)
      i++;
  }
  if (n - i >= 8 && !memcmp(src + i, "file:///", 8))
    i += 7;
  else if (n - i >= 17 && !memcmp(src + i, "file://localhost/", 17))
    i += 16;
  else
    return 0;
  size_t j = 0;
  while (i < n && src[i] != '\r' && src[i] != '\n') {
    unsigned char c = src[i++];
    if (c == '%') {
      if (n - i < 2 || digit(src[i]) < 0 || digit(src[i + 1]) < 0)
        return 0;
      c = digit(src[i]) * 16 + digit(src[i + 1]);
      i += 2;
    }
    if (!c || j == cap)
      return 0;
    out[j++] = c;
  }
  return (int)j;
}
int studio_file_over(uint64_t host) {
  uint32_t window = 0;
  if (!host || !studio_inbox)
    return 0;
  int offer = studio_inbox(host, NULL, 0, &window);
  if (offer < 0)
    return window == inbox.window && inbox.sender && inbox.accepted;
  return offer;
}

int studio_take(uint64_t host, char *out, size_t cap) {
  char raw[16384];
  uint32_t window = 0;
  if (!studio_inbox)
    return 0;
  int n = studio_inbox(host, raw, sizeof raw, &window);
  if (n < 0)
    n = x11_inbox(window, raw, sizeof raw);
  return n > 0 ? studio_uri(raw, n, out, cap) : 0;
}
#else
#include <commctrl.h>
extern HWND studio_hwnd(uint64_t host);

// WM_DROPFILES only arrives on release. An OLE target sees the offer too.
// Keep a reference for the window and one for each COM client.
typedef struct {
  IDropTarget target;
  LONG refs;
  int registered, over;
  WCHAR incoming[32768];
} Receiver;

static ULONG STDMETHODCALLTYPE retain_receiver(IDropTarget *t) {
  return InterlockedIncrement(&((Receiver *)t)->refs);
}
static ULONG STDMETHODCALLTYPE release_receiver(IDropTarget *t) {
  LONG n = InterlockedDecrement(&((Receiver *)t)->refs);
  if (!n) free(t);
  return n;
}
static HRESULT STDMETHODCALLTYPE query_receiver(IDropTarget *t, REFIID id, void **out) {
  if (!out) return E_POINTER;
  *out = NULL;
  if (!IsEqualIID(id, &IID_IUnknown) && !IsEqualIID(id, &IID_IDropTarget))
    return E_NOINTERFACE;
  *out = t;
  retain_receiver(t);
  return S_OK;
}
static HRESULT STDMETHODCALLTYPE drag_over(IDropTarget *t, DWORD keys, POINTL pt, DWORD *effect) {
  *effect &= ((Receiver *)t)->over ? DROPEFFECT_COPY : DROPEFFECT_NONE;
  return S_OK;
}
static HRESULT STDMETHODCALLTYPE drag_enter(IDropTarget *t, IDataObject *obj, DWORD keys, POINTL pt, DWORD *effect) {
  FORMATETC fmt = {CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
  ((Receiver *)t)->over = (*effect & DROPEFFECT_COPY) && IDataObject_QueryGetData(obj, &fmt) == S_OK;
  return drag_over(t, keys, pt, effect);
}
static HRESULT STDMETHODCALLTYPE drag_leave(IDropTarget *t) {
  ((Receiver *)t)->over = 0;
  return S_OK;
}
static HRESULT STDMETHODCALLTYPE drop_files(IDropTarget *t, IDataObject *obj, DWORD keys, POINTL pt, DWORD *effect) {
  drag_over(t, keys, pt, effect);
  drag_leave(t);
  if (!*effect) return S_OK;
  FORMATETC fmt = {CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
  STGMEDIUM data = {0};
  *effect = DROPEFFECT_NONE;
  if (SUCCEEDED(IDataObject_GetData(obj, &fmt, &data))) {
    if (DragQueryFileW((HDROP)data.hGlobal, 0, ((Receiver *)t)->incoming, 32768))
      *effect = DROPEFFECT_COPY;
    ReleaseStgMedium(&data);
  }
  return S_OK;
}
static IDropTargetVtbl methods = {query_receiver, retain_receiver, release_receiver,
                                  drag_enter, drag_over, drag_leave, drop_files};

static LRESULT CALLBACK accept_file(HWND h, UINT msg, WPARAM w, LPARAM l,
                                    UINT_PTR id, DWORD_PTR data) {
  Receiver *r = (Receiver *)data;
  if (msg == WM_DROPFILES) {
    DragQueryFileW((HDROP)w, 0, r->incoming, 32768);
    DragFinish((HDROP)w);
    return 0;
  }
  if (msg == WM_NCDESTROY) {
    RemoveWindowSubclass(h, accept_file, id);
    if (r->registered) {
      RevokeDragDrop(h);
      OleUninitialize();
    }
    release_receiver(&r->target);
  }
  return DefSubclassProc(h, msg, w, l);
}
static Receiver *receiver(uint64_t host, int create) {
  if (!host) return NULL;
  HWND h = studio_hwnd(host);
  if (!h) return NULL;
  DWORD_PTR data = 0;
  if (GetWindowSubclass(h, accept_file, 1, &data)) return (Receiver *)data;
  if (!create) return NULL;
  Receiver *r = calloc(1, sizeof *r);
  if (!r) return NULL;
  r->target.lpVtbl = &methods;
  r->refs = 1;
  if (!SetWindowSubclass(h, accept_file, 1, (DWORD_PTR)r)) {
    free(r);
    return NULL;
  }
  if (SUCCEEDED(OleInitialize(NULL))) {
    r->registered = SUCCEEDED(RegisterDragDrop(h, &r->target));
    if (!r->registered) OleUninitialize();
  }
  if (!r->registered) DragAcceptFiles(h, TRUE);
  return r;
}
int studio_file_over(uint64_t host) {
  Receiver *r = receiver(host, 0);
  return r && r->over;
}
int studio_take(uint64_t host, char *out, size_t cap) {
  Receiver *r = receiver(host, 1);
  if (!r || !r->incoming[0]) return 0;
  int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, r->incoming, -1, out,
                              (int)cap, NULL, NULL);
  r->incoming[0] = 0;
  return n > 0 ? n - 1 : 0;
}
#endif
