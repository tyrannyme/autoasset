// One output, one owner. Workers can prepare independent sources. The owner
// publishes immutable lists, never PCM copies, to the device thread.
#include <math.h>
typedef struct Take {
  short *samples;
  void *mapping;
  size_t bytes, refs;
  uint64_t frames, key;
  struct Take *next;
} Take;

// Preparation tickets are single use. Only workers and the owner touch
// this list, and only while handing over a pointer, never while doing I/O.
static atomic_flag handing = ATOMIC_FLAG_INIT;
static Take *prepared_takes;
static uint64_t serial;
static uint64_t issue_take(Take *s) {
  while (atomic_flag_test_and_set(&handing)) {}
  uint64_t key = s->key = ++serial;
  s->next = prepared_takes;
  prepared_takes = s;
  atomic_flag_clear(&handing);
  return key;
}
static Take *claim_take(uint64_t key) {
  while (atomic_flag_test_and_set(&handing)) {}
  Take **p = &prepared_takes;
  while (*p && (*p)->key != key) p = &(*p)->next;
  Take *s = *p;
  if (s) *p = s->next;
  atomic_flag_clear(&handing);
  return s;
}
static void drop_take(Take *s) {
  if (!s || --s->refs) return;
  if (s->mapping) unmap_mix(s->mapping, s->bytes);
  else free(s->samples);
  free(s);
}
void studio_discard(uint64_t key) { drop_take(claim_take(key)); }
uint64_t studio_prepare(const short *src, size_t n) {
  if (!src || !n || n % 2 || n / 2 > 43200000) return 0;
  Take *s = calloc(1, sizeof *s);
  if (!s) return 0;
  s->samples = malloc(n * sizeof(short));
  if (!s->samples) { free(s); return 0; }
  memcpy(s->samples, src, n * sizeof(short));
  s->frames = n / 2;
  s->refs = 1;
  return issue_take(s);
}
uint64_t studio_prepare_file(const uint8_t *path, size_t n, const uint8_t *stamp,
                             size_t bytes, uint64_t frames) {
  if ((bytes && bytes != 64) || !frames || frames > 43200000) return 0;
  Take *s = calloc(1, sizeof *s);
  if (!s) return 0;
  s->bytes = bytes + frames * 4;
  s->mapping = map_mix(path, n, s->bytes);
  if (!s->mapping || (bytes && memcmp(s->mapping, stamp, bytes))) {
    if (s->mapping) unmap_mix(s->mapping, s->bytes);
    free(s);
    return 0;
  }
  s->samples = (short *)((uint8_t *)s->mapping + bytes);
  s->frames = frames;
  s->refs = 1;
  return issue_take(s);
}

typedef struct { Take *take; uint64_t id, first; float left, right; } Part;
typedef struct Blend {
  struct Blend *next;
  size_t count;
  int live;
  uint64_t first, limit;
  Part parts[]; // slot zero is the exact mix, even when listening to parts
} Blend;
static Blend *score; // owner's latest published list
static _Atomic(Blend *) pending, returned;
static Blend *current, *previous; // producer only until the device joins
static uint64_t switched;
static int mixing, previewing;
enum { FADE = 240 }; // 5 ms at 48 kHz

static void drop_blend(Blend *b) {
  if (!b) return;
  for (size_t i = 0; i < b->count; ++i)
    drop_take(b->parts[i].take);
  free(b);
}
static void collect_blends(void) {
  Blend *b = atomic_exchange(&returned, NULL);
  while (b) {
    Blend *next = b->next;
    drop_blend(b);
    b = next;
  }
}
static Blend *copy_blend(size_t count) {
  if (count > (SIZE_MAX - sizeof(Blend)) / sizeof(Part)) return NULL;
  Blend *b = calloc(1, sizeof *b + count * sizeof(Part));
  if (!b) return NULL;
  b->count = count;
  if (score) {
    b->live = score->live;
    memcpy(b->parts, score->parts, score->count * sizeof(Part));
    for (size_t i = 0; i < score->count; ++i) b->parts[i].take->refs++;
  }
  return b;
}
static int publish_blend(Blend *b) {
  // Outside the common span, even one missing part would change the score.
  b->first = 0;
  b->limit = b->parts[0].take->frames;
  for (size_t i = 1; i < b->count; ++i) {
    const Part *p = b->parts + i;
    if (p->first > b->first) b->first = p->first;
    uint64_t limit = p->first + p->take->frames;
    if (limit < b->limit) b->limit = limit;
  }
  score = b;
  drop_blend(atomic_exchange(&pending, b));
  collect_blends();
  return 1;
}
static size_t find_part(uint64_t id) {
  size_t i = 1;
  while (i < score->count && score->parts[i].id != id) ++i;
  return i;
}
// Consumes the supplied reference on success or failure.
static int attach_take(uint64_t id, uint64_t key, uint64_t first, int partial) {
  Take *s = claim_take(key);
  if (!s) return 0;
  int exact = id == UINT64_MAX;
  uint64_t total = score ? score->parts[0].take->frames : s->frames;
  if ((!score && !exact) || (exact && partial) || first > total ||
      s->frames > total - first || (!partial && s->frames != total)) {
    drop_take(s);
    return 0;
  }
  size_t i = exact ? 0 : find_part(id);
  size_t count = score ? score->count : 0;
  Blend *b = copy_blend(count + (i == count));
  if (!b) { drop_take(s); return 0; }
  if (i < count) drop_take(b->parts[i].take);
  else b->parts[i] = (Part){.id = id, .left = 1, .right = 1};
  b->parts[i].first = first;
  b->parts[i].take = s;
  if (exact) b->live = 0;
  return publish_blend(b);
}
int studio_attach_mix(uint64_t id, uint64_t key) {
  return attach_take(id, key, 0, 0);
}
int studio_attach_at(uint32_t id, uint64_t key, uint64_t first) {
  return attach_take(id, key, first, 1);
}
int studio_gain(uint32_t id, float l, float r) {
  if (!score || !isfinite(l) || !isfinite(r) || l < 0 || r < 0) return 0;
  size_t i = find_part(id);
  if (i == score->count) return 0;
  if (score->parts[i].left == l && score->parts[i].right == r) return 1;
  Blend *b = copy_blend(score->count);
  if (!b) return 0;
  b->parts[i].left = l;
  b->parts[i].right = r;
  return publish_blend(b);
}
int studio_live(int on) {
  if (!score || (on && score->count < 2)) return 0;
  if (score->live == on) return 1;
  Blend *b = copy_blend(score->count);
  if (!b) return 0;
  b->live = on;
  return publish_blend(b);
}
// Only when stopped. A seek starts at the latest values without fading
// through any intermediate edits from before the seek.
static void restart_blend(void) {
  collect_blends();
  drop_blend(previous);
  previous = NULL;
  Blend *b = atomic_exchange(&pending, NULL);
  if (b) { drop_blend(current); current = b; }
}
void studio_stop(void);
void studio_release_mix(void) {
  if (mixing) studio_stop();
  restart_blend();
  drop_blend(current);
  score = current = NULL;
}
// The producer never allocates, unmaps or frees. Finish a transition before
// adopting another. A retry at the same submitted frame repeats the ramp.
static void blend_block(uint64_t t) {
  if (previous && t >= switched && t - switched >= FADE) {
    previous->next = atomic_load(&returned);
    while (!atomic_compare_exchange_weak(&returned, &previous->next, previous)) {}
    previous = NULL;
  }
  if (!previous) {
    Blend *b = atomic_exchange(&pending, NULL);
    if (b) { previous = current; current = b; switched = t; }
  }
}
static void sum_pair(const Blend *b, size_t pos, double *l, double *r) {
  uint64_t at = pos / 2;
  const Take *exact = b->parts[0].take;
  const short *original = exact->samples + pos;
  if (!b->live || at < b->first || at >= b->limit) {
    *l = original[0]; *r = original[1];
    return;
  }
  *l = *r = 0;
  for (size_t i = 1; i < b->count; ++i) {
    const Part *p = b->parts + i;
    if (p->left == 0 && p->right == 0) continue;
    const short *v = p->take->samples + (at - p->first) * 2;
    *l += (double)v[0] * p->left;
    *r += (double)v[1] * p->right;
  }
  // Fade both edges of a partial span, including a seam at the loop point.
  // A complete recording must play its first and last samples unchanged.
  if (b->first || b->limit != exact->frames) {
    uint64_t left = at - b->first, right = b->limit - 1 - at;
    uint64_t edge = left < right ? left : right;
    if (edge < FADE) {
      *l = original[0] + (*l - original[0]) * edge / FADE;
      *r = original[1] + (*r - original[1]) * edge / FADE;
    }
  }
}
static short sample16(double v) {
  return v >= 32767 ? 32767 : v <= -32768 ? -32768 : (short)v;
}
static void blend_values(uint64_t t, uint64_t at, double *left, double *right) {
  double l, r;
  size_t pos = at * 2;
  sum_pair(current, pos, &l, &r);
  uint64_t dt = t > switched ? t - switched : 0;
  if (previous && dt < FADE) {
    double a, b;
    sum_pair(previous, pos, &a, &b);
    l = a + (l - a) * dt / FADE;
    r = b + (r - b) * dt / FADE;
  }
  *left = l;
  *right = r;
}
static void blend_pair(short *dst, uint64_t t, uint64_t at, double gain) {
  double l, r;
  blend_values(t, at, &l, &r);
  dst[0] = sample16(l * gain);
  dst[1] = sample16(r * gain);
}
static uint64_t captured;
int studio_capture(short *dst, size_t n, uint64_t at, int restart) {
  if (pcm || mixing || !score || !n || n % 2) return 0;
  uint64_t frames = score->parts[0].take->frames;
  if (at >= frames) return 0;
  if (restart || !current) { restart_blend(); captured = 0; }
  blend_block(captured);
  for (size_t i = 0; i < n / 2; ++i)
    blend_pair(dst + i * 2, captured + i, (at + i) % frames, 1);
  captured += n / 2;
  return 1;
}
