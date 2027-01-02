// A lane brings pictures to one encoder. The owner says which finished one is next, and a thread of its own copies it out of
// the card's memory and hands it on, so that drawing waits for neither. FFmpeg opens the lane by its name, like a file.
#define _GNU_SOURCE
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <malloc.h>
#include <process.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>
#endif

enum { LANES = 2, DEPTH = 2, QUEUE = 64 };  // QUEUE: more than the card has slots
enum { PIPE = 1 << 20 };                    // what Linux allows everybody
enum { OPEN = 1, DONE, BROKEN };            // what the thread has come to
typedef struct {
  uint8_t *buffer[DEPTH];
  size_t frame;
  struct { const uint8_t *px; uint32_t slot; } queue[QUEUE];
  // Counts of pictures: put in by the owner, copied by the thread.
  _Atomic uint32_t put, copied;
  atomic_int state, ending, quitting;
  int used;
  char name[256];
#ifdef _WIN32
  HANDLE thread, pipe, wake, freed;
#else
  char folder[200];
  pthread_t thread;
  pthread_mutex_t lock;
  pthread_cond_t wake, freed;
#endif
} Lane;
static Lane lanes[LANES];
// In stage.c. The oldest picture leaves the queue of the card and keeps its slot until it's given back, from any thread.
extern int32_t stage_slot_take(uint32_t wait, const uint8_t **px, uint32_t *slot);
extern void stage_slot_back(uint32_t slot);
extern int32_t stage_slot_free(void);

#ifdef _WIN32
static void tell(Lane *l, int owner) { SetEvent(owner ? l->freed : l->wake); }
static void rest(Lane *l, int owner, uint32_t seen, _Atomic uint32_t *count, DWORD ms) {
  (void)count; (void)seen;
  WaitForSingleObject(owner ? l->freed : l->wake, ms);
}
static uint8_t *pages(size_t n) { return _aligned_malloc(n, 4096); }
static void drop(uint8_t *p) { _aligned_free(p); }
static int reach(Lane *l) { return ConnectNamedPipe(l->pipe, NULL) || GetLastError() == ERROR_PIPE_CONNECTED; }
static int hand_on(Lane *l, const uint8_t *p, size_t n) {
  while (n) {
    DWORD sent = 0;
    if (!WriteFile(l->pipe, p, n > 1 << 30 ? 1 << 30 : (DWORD)n, &sent, NULL) || !sent) return 0;
    p += sent;
    n -= sent;
  }
  return 1;
}
static void leave(Lane *l) { FlushFileBuffers(l->pipe); DisconnectNamedPipe(l->pipe); }
#else
static _Thread_local int out = -1, spliced;
static void tell(Lane *l, int owner) {
  pthread_mutex_lock(&l->lock);
  pthread_cond_broadcast(owner ? &l->freed : &l->wake);
  pthread_mutex_unlock(&l->lock);
}
// Returns at once if the count has moved on since it was looked at.
static void rest(Lane *l, int owner, uint32_t seen, _Atomic uint32_t *count, int ms) {
  struct timespec until;
  clock_gettime(CLOCK_REALTIME, &until);
  until.tv_nsec += (long)ms * 1000000;
  until.tv_sec += until.tv_nsec / 1000000000;
  until.tv_nsec %= 1000000000;
  pthread_mutex_lock(&l->lock);
  if (atomic_load(count) == seen) pthread_cond_timedwait(owner ? &l->freed : &l->wake, &l->lock, &until);
  pthread_mutex_unlock(&l->lock);
}
static uint8_t *pages(size_t n) {
  void *p = NULL;
  return posix_memalign(&p, 4096, n) ? NULL : p;
}
static void drop(uint8_t *p) { free(p); }
static int reach(Lane *l) {
  // Opening to write fails until somebody reads. An encoder that never comes must not hold this thread.
  while ((out = open(l->name, O_WRONLY | O_NONBLOCK | O_CLOEXEC)) < 0) {
    if ((errno != ENXIO && errno != EINTR) || atomic_load(&l->quitting)) return 0;
    usleep(500);
  }
  fcntl(out, F_SETFL, fcntl(out, F_GETFL) & ~O_NONBLOCK);
#ifdef __APPLE__
  // A Mac sends SIGPIPE to the whole program, so what serve() blocks for this thread would still end it.
  fcntl(out, F_SETNOSIGPIPE, 1);
#endif
#ifdef __linux__
  // Whole pages go over without a copy. They may be used again when as much as the pipe holds has followed them, so a
  // picture has to be larger than that.
  int held = fcntl(out, F_SETPIPE_SZ, PIPE);
  if (held < 0) held = fcntl(out, F_GETPIPE_SZ);
  spliced = held > 0 && l->frame >= (size_t)held;
#endif
  return 1;
}
static int hand_on(Lane *l, const uint8_t *p, size_t n) {
  (void)l;
  while (n) {
    ssize_t sent;
#ifdef __linux__
    struct iovec piece = {(void *)p, n};
    if (spliced) {
      sent = vmsplice(out, &piece, 1, 0);
      if (sent < 0 && errno == EINVAL) { spliced = 0; continue; }
    } else
#endif
      sent = write(out, p, n);
    if (sent < 0 && errno == EINTR) continue;
    if (sent <= 0) return 0;
    p += sent;
    n -= (size_t)sent;
  }
  return 1;
}
static void leave(Lane *l) { (void)l; if (out >= 0) close(out); out = -1; }
#endif

static void serve(Lane *l) {
#ifndef _WIN32
  // An encoder that ends early is an error to report, not a signal to die from.
  sigset_t quiet;
  sigemptyset(&quiet);
  sigaddset(&quiet, SIGPIPE);
  pthread_sigmask(SIG_BLOCK, &quiet, NULL);
  spliced = 0;
#endif
  int ok = reach(l);
  uint32_t n = 0;
  while (ok) {
    if (atomic_load(&l->quitting)) { ok = 0; break; }
    uint32_t put = atomic_load(&l->put);
    if (n == put) {
      if (atomic_load(&l->ending) && n == atomic_load(&l->put)) break;
      rest(l, 0, put, &l->put, 20);
      continue;
    }
    // Two buffers in turn: while one is still on its way in the pipe, the next is filled.
    uint8_t *page = l->buffer[n % DEPTH];
    memcpy(page, l->queue[n % QUEUE].px, l->frame);
    stage_slot_back(l->queue[n % QUEUE].slot);
    atomic_store(&l->copied, ++n);
    tell(l, 1);
    ok = hand_on(l, page, l->frame);
  }
  leave(l);
  atomic_store(&l->state, ok ? DONE : BROKEN);
  tell(l, 1);
}
#ifdef _WIN32
static unsigned __stdcall run(void *l) { serve(l); return 0; }
#else
static void *run(void *l) { serve(l); return NULL; }
#endif

// The mix as FFmpeg reads it, in a new file. Every system this runs on keeps its numbers the way f32le wants them.
int32_t stage_lane_sound(const uint8_t *path, size_t n, const float *pcm, size_t count) {
  char name[4096];
  if (!n || n >= sizeof name || memchr(path, 0, n)) return 0;
  memcpy(name, path, n);
  name[n] = 0;
#ifdef _WIN32
  static wchar_t wide[4096];
  if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, wide, 4096)) return 0;
  FILE *f = _wfopen(wide, L"wbx");
#else
  FILE *f = fopen(name, "wbx");
#endif
  if (!f) return 0;
  int ok = fwrite(pcm, sizeof *pcm, count, f) == count;
  return !fclose(f) && ok;
}

void stage_lane_shut(uint32_t lane);
void stage_lane_unkeep(void);
// Returns the length of the name that FFmpeg reads the lane by, or 0.
int32_t stage_lane(uint32_t lane, uint64_t frame, uint8_t *name, size_t cap) {
  if (lane >= LANES || !frame || frame > 8192ull * 8192 * 2) return 0;
  stage_lane_shut(lane);
  Lane *l = lanes + lane;
  memset(l, 0, sizeof *l);
  l->used = 1;
  l->frame = (size_t)frame;
  int ok = 1;
  for (uint32_t i = 0; i < DEPTH; i++) ok = ok && (l->buffer[i] = pages(l->frame));
#ifdef _WIN32
  static atomic_uint serial;
  snprintf(l->name, sizeof l->name, "\\\\.\\pipe\\auto-film-%lu-%u", GetCurrentProcessId(), atomic_fetch_add(&serial, 1));
  l->wake = CreateEventW(NULL, FALSE, FALSE, NULL);
  l->freed = CreateEventW(NULL, FALSE, FALSE, NULL);
  l->pipe = CreateNamedPipeA(l->name, PIPE_ACCESS_OUTBOUND | FILE_FLAG_FIRST_PIPE_INSTANCE,
      PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 4 * PIPE, 0, 0, NULL);
  ok = ok && l->wake && l->freed && l->pipe != INVALID_HANDLE_VALUE;
  if (ok) ok = (l->thread = (HANDLE)_beginthreadex(NULL, 0, run, l, 0, NULL)) != NULL;
#else
  pthread_mutex_init(&l->lock, NULL);
  pthread_cond_init(&l->wake, NULL);
  pthread_cond_init(&l->freed, NULL);
  const char *temp = getenv("TMPDIR");
  if (!temp || *temp != '/' || strlen(temp) > 150) temp = "/tmp";
  snprintf(l->folder, sizeof l->folder, "%s/auto-film-XXXXXX", temp);
  if (!mkdtemp(l->folder)) { l->folder[0] = 0; ok = 0; }
  snprintf(l->name, sizeof l->name, "%s/video", l->folder);
  ok = ok && !mkfifo(l->name, 0600);
  int started = ok && !pthread_create(&l->thread, NULL, run, l);
  if (ok && !started) ok = 0;
  if (!started) l->used = 2;                // no thread to wait for
#endif
  size_t n = strlen(l->name);
  if (!ok || n > cap) { stage_lane_shut(lane); return 0; }
  memcpy(name, l->name, n);
  return (int32_t)n;
}
// Give the card's oldest picture to this lane. 1 given, 0 none finished yet, -1 trouble.
int32_t stage_lane_take(uint32_t lane, uint32_t wait) {
  if (lane >= LANES || !lanes[lane].used || atomic_load(&lanes[lane].state) == BROKEN) return -1;
  Lane *l = lanes + lane;
  uint32_t n = atomic_load(&l->put);
  int32_t got = stage_slot_take(wait, &l->queue[n % QUEUE].px, &l->queue[n % QUEUE].slot);
  if (got != 1) return got;
  atomic_store(&l->put, n + 1);
  tell(l, 0);
  return 1;
}
// How many pictures wait in this lane, or -1 when its encoder has gone.
int32_t stage_lane_queue(uint32_t lane) {
  if (lane >= LANES || !lanes[lane].used || atomic_load(&lanes[lane].state) == BROKEN) return -1;
  return (int32_t)(atomic_load(&lanes[lane].put) - atomic_load(&lanes[lane].copied));
}
// 1 when the card has a slot for the next picture, waiting up to this many milliseconds for the lane to give one back.
int32_t stage_lane_free(uint32_t lane, uint32_t ms) {
  if (lane >= LANES || !lanes[lane].used) return -1;
  Lane *l = lanes + lane;
  uint32_t seen = atomic_load(&l->copied);
  if (stage_slot_free()) return 1;
  if (ms && atomic_load(&l->state) != BROKEN) rest(l, 1, seen, &l->copied, (int)ms);
  return atomic_load(&l->state) == BROKEN ? -1 : stage_slot_free();
}
// 1 once every picture has been handed on, 0 not yet, -1 trouble. Call it after the last one.
int32_t stage_lane_end(uint32_t lane) {
  if (lane >= LANES || !lanes[lane].used) return -1;
  Lane *l = lanes + lane;
  if (!atomic_exchange(&l->ending, 1)) tell(l, 0);
  int state = atomic_load(&l->state);
  return state == DONE ? 1 : state == BROKEN ? -1 : 0;
}
// Only after the encoder has gone: it may still read from these pages.
void stage_lane_shut(uint32_t lane) {
  if (lane >= LANES || !lanes[lane].used) return;
  Lane *l = lanes + lane;
  atomic_store(&l->quitting, 1);
#ifdef _WIN32
  if (l->thread) {
    SetEvent(l->wake);
    // One that still waits for an encoder gets somebody, and sees that it's over.
    HANDLE h = CreateFileA(l->name, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    WaitForSingleObject(l->thread, INFINITE);
    CloseHandle(l->thread);
  }
  if (l->pipe && l->pipe != INVALID_HANDLE_VALUE) CloseHandle(l->pipe);
  if (l->wake) CloseHandle(l->wake);
  if (l->freed) CloseHandle(l->freed);
#else
  if (l->used == 1) {
    tell(l, 0);
    pthread_join(l->thread, NULL);
  }
  if (l->folder[0]) { unlink(l->name); rmdir(l->folder); }
  pthread_cond_destroy(&l->freed);
  pthread_cond_destroy(&l->wake);
  pthread_mutex_destroy(&l->lock);
#endif
  for (uint32_t i = 0; i < DEPTH; i++) drop(l->buffer[i]);
  l->used = 0;
}

// ---- the finished movie
// Bringing a large file to the disk can take a while, and the window mustn't stand still for it: a thread does it. It may outlive
// whoever asked, when they cancel, so what it works with is its own.
typedef struct {
  atomic_int refs, state;                   // 0 at it, 1 done, -1 failed
  char path[4096];
} Keep;
static Keep *keep;
static void keep_drop(Keep *k) { if (atomic_fetch_sub(&k->refs, 1) == 1) free(k); }
#ifdef _WIN32
static wchar_t *wide_path(const char *path) {
  int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
  wchar_t *w = n ? calloc(n, sizeof *w) : NULL;
  if (w) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, w, n);
  return w;
}
static int to_disk(const char *path) {
  wchar_t *w = wide_path(path);
  HANDLE f = w ? CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL) : INVALID_HANDLE_VALUE;
  int ok = f != INVALID_HANDLE_VALUE && FlushFileBuffers(f);
  if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
  free(w);
  return ok;
}
#else
static int to_disk(const char *path) {
  int f = open(path, O_RDONLY | O_CLOEXEC);
  if (f < 0) return 0;
#ifdef __APPLE__
  int ok = fcntl(f, F_FULLFSYNC) != -1 || !fsync(f);
#else
  int ok = !fsync(f);
#endif
  close(f);
  return ok;
}
#endif
#ifdef _WIN32
static unsigned __stdcall keeps(void *p) {
#else
static void *keeps(void *p) {
#endif
  Keep *k = p;
  atomic_store(&k->state, to_disk(k->path) ? 1 : -1);
  keep_drop(k);
  return 0;
}
// Ask until it isn't 0: 1 when all of the file is on the disk, -1 when that failed.
int32_t stage_lane_keep(const uint8_t *path, size_t n) {
  if (!keep) {
    if (!n || n >= sizeof keep->path || !(keep = calloc(1, sizeof *keep))) return -1;
    memcpy(keep->path, path, n);
    atomic_init(&keep->refs, 2);
#ifdef _WIN32
    HANDLE t = (HANDLE)_beginthreadex(NULL, 0, keeps, keep, 0, NULL);
    int ok = t != NULL;
    if (t) CloseHandle(t);
#else
    pthread_t t;
    int ok = !pthread_create(&t, NULL, keeps, keep);
    if (ok) pthread_detach(t);
#endif
    if (!ok) { free(keep); keep = NULL; return -1; }
    return 0;
  }
  int state = atomic_load(&keep->state);
  if (state) stage_lane_unkeep();
  return state;
}
// Nobody waits for it any more.
void stage_lane_unkeep(void) {
  if (keep) keep_drop(keep);
  keep = NULL;
}
// Give a finished file its name, without ever taking another's. 1 done, 0 the name is taken, -1 this disk can't promise that.
// With `over` the other one goes. A new name is only safe from a power cut once its folder is on the disk too.
int32_t stage_lane_name(const uint8_t *from, size_t n, const uint8_t *to, size_t m, uint32_t over) {
  char a[4096], b[4096];
  if (!n || !m || n >= sizeof a || m >= sizeof b) return -1;
  memcpy(a, from, n);
  memcpy(b, to, m);
  a[n] = b[m] = 0;
#ifdef _WIN32
  wchar_t *x = wide_path(a), *y = wide_path(b);
  int ok = x && y && MoveFileExW(x, y, MOVEFILE_WRITE_THROUGH | (over ? MOVEFILE_REPLACE_EXISTING : 0));
  DWORD why = GetLastError();
  free(x);
  free(y);
  return ok ? 1 : !over && (why == ERROR_ALREADY_EXISTS || why == ERROR_FILE_EXISTS) ? 0 : -1;
#else
#if defined(__linux__)
  int bad = over ? rename(a, b) : renameat2(AT_FDCWD, a, AT_FDCWD, b, 1);
#else
  int bad = over ? rename(a, b) : renamex_np(a, b, RENAME_EXCL);
#endif
  if (bad) return !over && errno == EEXIST ? 0 : -1;
  char *slash = strrchr(b, '/');
  if (slash) {
    slash[slash == b] = 0;
    (void)to_disk(b);
  }
  return 1;
#endif
}
