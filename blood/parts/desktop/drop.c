#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define COBJMACROS
#include <shlobj.h>
#include <windows.h>
// The shell takes a path only as Windows itself writes it: with \ and without the \\?\ that lets a program open a long one.
static WCHAR *shell_path(WCHAR *path) {
  for (WCHAR *p = path; *p; p++)
    if (*p == L'/')
      *p = L'\\';
  if (!wcsncmp(path, L"\\\\?\\UNC\\", 8)) {
    path[6] = L'\\';
    return path + 6;
  }
  return wcsncmp(path, L"\\\\?\\", 4) ? path : path + 4;
}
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
    if (!n || FAILED(SHParseDisplayName(shell_path(path), NULL, &ids[i], 0, NULL)))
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

// One bounded FIFO per window. The size probe and copy always refer to the
// oldest complete gesture. A failed allocation or a short read cannot pop it.
enum { LIMIT = 256000, SLOTS = 8 };
typedef struct {
  char *data;
  int size, count;
} Group;
typedef struct {
  Group ready[SLOTS];
  unsigned used;
} Queue;
static void clear_queue(Queue *q) {
  while (q->used)
    free(q->ready[--q->used].data);
}
static int take(Queue *q, char *out, size_t cap, int many) {
  if (!q || !q->used)
    return 0;
  Group g = q->ready[0];
  size_t size = many ? (size_t)g.size : strlen(g.data);
  if (size > cap || !out)
    return -(int)size;
  memcpy(out, g.data, size);
  if (size < cap)
    out[size] = 0;
  free(g.data);
  q->used--;
  memmove(q->ready, q->ready + 1, q->used * sizeof(Group));
  return (int)size;
}

#ifndef _WIN32
#include <errno.h>
#include <glib.h>
#include <xcb/xcb.h>
__attribute__((weak)) extern void **studio_inbox(uint64_t, uint32_t *);
typedef struct {
  Queue q;
  Group hover;
  int pipe, released, bytes, requested, accepted;
  char *raw;
  Display *d;
  Window window, sender;
  Atom enter, leave, position, drop, status, finished, copy, selection, mime,
      property;
} Inbox;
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

static Group decode(const char *raw, size_t size) {
  Group g = {0};
  g.data = malloc(size + 1);
  if (!g.data)
    return g;
  for (size_t i = 0; i < size;) {
    size_t start = i;
    while (i < size && raw[i] != '\n' && raw[i] != '\r')
      ++i;
    size_t n = i - start;
    ++i;
    if (!n || raw[start] == '#')
      continue;
    int len = studio_uri(raw + start, n, g.data + g.size, size - g.size);
    if (!len || len > 131068 || g.size + len + 1 > LIMIT ||
        !g_utf8_validate(g.data + g.size, len, NULL)) {
      free(g.data);
      return (Group){0};
    }
    g.size += len;
    g.data[g.size++] = 0;
    g.count++;
  }
  if (!g.count) {
    free(g.data);
    return (Group){0};
  }
  return g;
}
static void leave(Inbox *in) {
  free(in->hover.data);
  in->hover = (Group){0};
  if (in->pipe)
    close(in->pipe - 1);
  free(in->raw);
  in->raw = NULL;
  in->pipe = in->released = in->bytes = in->requested = in->accepted = 0;
  in->sender = 0;
}
static void finish(Inbox *in) {
  if (!in->released || in->pipe || in->requested == 1)
    return;
  int ok = in->hover.count && in->q.used < SLOTS;
  if (ok) {
    in->q.ready[in->q.used++] = in->hover;
    in->hover = (Group){0};
  }
  if (in->d && in->sender)
    message(in->d, in->sender, in->finished, in->window, ok, ok ? in->copy : 0,
            0, 0);
  leave(in);
}
void studio_free_drops(void *state) {
  Inbox *in = state;
  leave(in);
  clear_queue(&in->q);
  if (in->d)
    XCloseDisplay(in->d);
  free(in);
}
// Read through EOF. A pipe read can split a URI anywhere, even inside %xx.
static void pump(Inbox *in) {
  while (in->pipe) {
    ssize_t n = read(in->pipe - 1, in->raw + in->bytes, LIMIT + 1 - in->bytes);
    if (n < 0 && errno == EINTR)
      continue;
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
      return;
    if (n > 0 && (in->bytes += n) <= LIMIT)
      continue;
    if (n == 0)
      in->hover = decode(in->raw, in->bytes);
    close(in->pipe - 1);
    in->pipe = 0;
    free(in->raw);
    in->raw = NULL;
    if (!in->hover.count)
      in->accepted = 0;
    finish(in);
  }
}
void studio_wl_offer(void *state, int fd) {
  Inbox *in = state;
  pump(in);
  if (fd >= 0) {
    if (in->released || in->q.used == SLOTS) {
      close(fd);
      return;
    }
    leave(in);
    in->raw = malloc(LIMIT + 1);
    if (!in->raw) {
      close(fd);
      return;
    }
    in->pipe = fd + 1;
    in->accepted = 1;
  } else if (fd == -1) {
    if (!in->released)
      leave(in);
  } else {
    in->released = 1;
    finish(in);
  }
}
void studio_x11_event(void *state, const void *event) {
  Inbox *in = state;
  if (!in || !in->d)
    return;
  Display *d = in->d;
  Window window = in->window;
  const xcb_generic_event_t *e = event;
  if ((e->response_type & 127) == XCB_CLIENT_MESSAGE) {
    const xcb_client_message_event_t *m = event;
    const uint32_t *v = m->data.data32;
    if (m->format != 32 || m->window != window)
      return;
    if (m->type == in->enter) {
      if (in->released)
        return;
      leave(in);
      in->sender = v[0];
      in->accepted = 0;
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
            if (((Atom *)raw)[k] == in->mime)
              in->accepted = 1;
        if (raw)
          XFree(raw);
      } else
        in->accepted = v[2] == in->mime || v[3] == in->mime || v[4] == in->mime;
      if (in->q.used == SLOTS)
        in->accepted = 0;
    } else if (v[0] == in->sender) {

      if (m->type == in->leave && !in->released)
        leave(in);
      if (m->type == in->position) {
        message(d, v[0], in->status, window, in->accepted, 0, 0, in->copy);
        if (in->accepted && !in->requested) {
          in->requested = 1;
          XConvertSelection(d, in->selection, in->mime, in->property, window,
                            v[3]);
        }
      }
      if (m->type == in->drop) {
        in->released = 1;
        finish(in);
      }
    }
  } else {
    const xcb_selection_notify_event_t *notice = event;
    if (in->requested != 1 || notice->selection != in->selection ||
        notice->target != in->mime || notice->requestor != window)
      return;
    Atom type;
    int format;
    unsigned long n, left;
    unsigned char *raw = NULL;
    if (notice->property == in->property &&
        !XGetWindowProperty(d, window, in->property, 0, LIMIT / 4, True,
                            in->mime, &type, &format, &n, &left, &raw) &&
        format == 8 && !left && n && n <= LIMIT)
      in->hover = decode((char *)raw, n);
    if (raw)
      XFree(raw);
    in->requested = 2;
    if (!in->hover.count)
      in->accepted = 0;
    finish(in);
  }
  XFlush(d);
}
static Inbox *inbox(uint64_t host, int create) {
  uint32_t window = 0;
  void **slot = host && studio_inbox ? studio_inbox(host, &window) : NULL;
  if (!slot)
    return NULL;
  Inbox *in = *slot;
  if (in) {
    pump(in);
    return in;
  }
  if (!create)
    return NULL;
  in = calloc(1, sizeof *in);
  if (!in)
    return NULL;
  if (window) {
    Display *d = in->d = XOpenDisplay(NULL);
    if (!d) {
      free(in);
      return NULL;
    }
    in->enter = ATOM("XdndEnter");
    in->leave = ATOM("XdndLeave");
    in->position = ATOM("XdndPosition");
    in->drop = ATOM("XdndDrop");
    in->status = ATOM("XdndStatus");
    in->finished = ATOM("XdndFinished");
    in->copy = ATOM("XdndActionCopy");
    in->mime = ATOM("text/uri-list");
    in->selection = ATOM("XdndSelection");
    in->property = ATOM("AUTO_URI");
    in->window = window;
    long version = 5;
    XChangeProperty(d, window, ATOM("XdndAware"), XA_ATOM, 32, PropModeReplace,
                    (unsigned char *)&version, 1);
    XFlush(d);
  }

  *slot = in;
  return in;
}
int studio_files_over(uint64_t host) {
  Inbox *in = inbox(host, 0);
  return in && !in->released ? in->hover.count : 0;
}
int studio_file_over(uint64_t host) {
  Inbox *in = inbox(host, 0);
  return in && !in->released && in->accepted;
}
int studio_take_many(uint64_t host, char *out, size_t cap) {
  Inbox *in = inbox(host, 1);
  return take(in ? &in->q : NULL, out, cap, 1);
}
int studio_take(uint64_t host, char *out, size_t cap) {
  Inbox *in = inbox(host, 1);
  return take(in ? &in->q : NULL, out, cap, 0);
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
  Queue q;
} Receiver;

static ULONG STDMETHODCALLTYPE retain_receiver(IDropTarget *t) {
  return InterlockedIncrement(&((Receiver *)t)->refs);
}
static ULONG STDMETHODCALLTYPE release_receiver(IDropTarget *t) {
  LONG n = InterlockedDecrement(&((Receiver *)t)->refs);
  if (!n) {
    clear_queue(&((Receiver *)t)->q);
    free(t);
  }
  return n;
}
static HRESULT STDMETHODCALLTYPE query_receiver(IDropTarget *t, REFIID id,
                                                void **out) {
  if (!out)
    return E_POINTER;
  *out = NULL;
  if (!IsEqualIID(id, &IID_IUnknown) && !IsEqualIID(id, &IID_IDropTarget))
    return E_NOINTERFACE;
  *out = t;
  retain_receiver(t);
  return S_OK;
}
static HRESULT STDMETHODCALLTYPE drag_over(IDropTarget *t, DWORD keys,
                                           POINTL pt, DWORD *effect) {
  *effect &= ((Receiver *)t)->over ? DROPEFFECT_COPY : DROPEFFECT_NONE;
  return S_OK;
}
static int receive_drop(Receiver *r, HDROP h, int commit) {
  UINT count = DragQueryFileW(h, 0xffffffff, NULL, 0);
  if (!count || count > LIMIT / 2 || r->q.used == SLOTS)
    return 0;
  if (!commit)
    return (int)count;
  WCHAR path[32768];
  Group g = {malloc(LIMIT), 0, (int)count};
  if (!g.data)
    return 0;
  for (UINT i = 0; i < count; ++i) {
    UINT n = DragQueryFileW(h, i, NULL, 0);
    if (!n || n >= 32768 || DragQueryFileW(h, i, path, 32768) != n)
      goto fail;
    int bytes =
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path, -1,
                            g.data + g.size, LIMIT - g.size, NULL, NULL);
    if (!bytes || g.size + bytes > LIMIT)
      goto fail;
    g.size += bytes;
  }
  r->q.ready[r->q.used++] = g;
  return g.count;
fail:
  free(g.data);
  return 0;
}
static int read_object(Receiver *r, IDataObject *obj, int commit) {
  FORMATETC fmt = {CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
  STGMEDIUM data = {0};
  if (FAILED(IDataObject_GetData(obj, &fmt, &data)))
    return 0;
  int count = receive_drop(r, (HDROP)data.hGlobal, commit);
  ReleaseStgMedium(&data);
  return count;
}
static HRESULT STDMETHODCALLTYPE drag_enter(IDropTarget *t, IDataObject *obj,
                                            DWORD keys, POINTL pt,
                                            DWORD *effect) {
  Receiver *r = (Receiver *)t;
  r->over = (*effect & DROPEFFECT_COPY) ? read_object(r, obj, 0) : 0;
  return drag_over(t, keys, pt, effect);
}
static HRESULT STDMETHODCALLTYPE drag_leave(IDropTarget *t) {
  ((Receiver *)t)->over = 0;
  return S_OK;
}
static HRESULT STDMETHODCALLTYPE drop_files(IDropTarget *t, IDataObject *obj,
                                            DWORD keys, POINTL pt,
                                            DWORD *effect) {
  drag_over(t, keys, pt, effect);
  drag_leave(t);
  if (*effect && !read_object((Receiver *)t, obj, 1))
    *effect = DROPEFFECT_NONE;
  return S_OK;
}
static IDropTargetVtbl methods = {
    query_receiver, retain_receiver, release_receiver, drag_enter,
    drag_over,      drag_leave,      drop_files};

static LRESULT CALLBACK accept_file(HWND h, UINT msg, WPARAM w, LPARAM l,
                                    UINT_PTR id, DWORD_PTR data) {
  Receiver *r = (Receiver *)data;
  if (msg == WM_DROPFILES) {
    receive_drop(r, (HDROP)w, 1);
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
  if (!host)
    return NULL;
  HWND h = studio_hwnd(host);
  if (!h)
    return NULL;
  DWORD_PTR data = 0;
  if (GetWindowSubclass(h, accept_file, 1, &data))
    return (Receiver *)data;
  if (!create)
    return NULL;
  Receiver *r = calloc(1, sizeof *r);
  if (!r)
    return NULL;
  r->target.lpVtbl = &methods;
  r->refs = 1;
  if (!SetWindowSubclass(h, accept_file, 1, (DWORD_PTR)r)) {
    free(r);
    return NULL;
  }
  if (SUCCEEDED(OleInitialize(NULL))) {
    r->registered = SUCCEEDED(RegisterDragDrop(h, &r->target));
    if (!r->registered)
      OleUninitialize();
  }
  if (!r->registered)
    DragAcceptFiles(h, TRUE);
  return r;
}
int studio_file_over(uint64_t host) {
  Receiver *r = receiver(host, 0);
  return r && r->over;
}
int studio_files_over(uint64_t host) {
  Receiver *r = receiver(host, 0);
  return r ? r->over : 0;
}
int studio_take_many(uint64_t host, char *out, size_t cap) {
  Receiver *r = receiver(host, 1);
  return take(r ? &r->q : NULL, out, cap, 1);
}
int studio_take(uint64_t host, char *out, size_t cap) {
  Receiver *r = receiver(host, 1);
  return take(r ? &r->q : NULL, out, cap, 0);
}
#endif

#ifndef _WIN32
extern uint64_t studio_linux_stamp(uint64_t) __attribute__((weak));
extern int studio_linux_forms(uint64_t,uint64_t,const uint8_t *,size_t,
                              const uint8_t *,size_t,const uint8_t *,size_t) __attribute__((weak));
uint64_t studio_stamp(uint64_t host) {
  return studio_linux_stamp ? studio_linux_stamp(host) : 0;
}
int studio_forms(uint64_t host,uint64_t stamp,const uint8_t *text,size_t len,
                 const uint8_t *svg,size_t ns,const uint8_t *png,size_t np) {
  return studio_linux_forms && studio_linux_forms(host,stamp,text,len,svg,ns,png,np);
}
#endif
