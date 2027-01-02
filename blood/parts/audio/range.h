// One whole recording that plays from anywhere, jumps back at the end of a stretch and can be told a new stretch on the way.
// The device counts frames as they are sent. Each jump is a mark that says which frame of the recording is heard at which
// count, so the clock can say what is heard now although later frames are already queued.
typedef struct {
  _Atomic uint64_t when; // the jump, as a count of sent frames
  _Atomic uint64_t at;   // the frame of the recording that is heard then
  uint64_t from;         // where the old sound begins to go over into the new one
  uint32_t fade;         // over how many frames. 0 at the seam of a whole recording
} Mark;
enum { MARKS = 256 }; // more than a device ever queues, at 10 ms for the shortest stretch
static Mark marks[MARKS];
static _Atomic uint64_t marked; // how many there have been. Marks nobody has heard can be taken back
static _Atomic uint32_t editing; // odd while the producer changes marks
static int ranged, releasing;
static uint64_t total;
// The owner says these. Two frames in one word, so that they always belong together.
static _Atomic uint64_t stretch;
static atomic_int whole;

void studio_between(uint64_t first, uint64_t limit, int around) {
  uint64_t pair = first < limit && limit <= UINT32_MAX ? first << 32 | limit : 0;
  atomic_store(&stretch, pair);
  atomic_store(&whole, around != 0);
}
static void add_mark(uint64_t when, uint64_t at, uint64_t from, uint32_t fade) {
  uint64_t n = atomic_load(&marked);
  Mark *m = marks + n % MARKS;
  atomic_fetch_add(&editing, 1);
  atomic_store(&m->when, when);
  atomic_store(&m->at, at);
  m->from = from;
  m->fade = fade;
  atomic_store(&marked, n + 1);
  atomic_fetch_add(&editing, 1);
}
static void begin_range(uint64_t frames, uint64_t offset) {
  ranged = 1;
  releasing = 0;
  total = frames;
  atomic_store(&marked, 0);
  add_mark(0, offset, 0, 0);
}
// Decide about the jumps that begin within the next frames. A short write or a reset of the device comes back to a count
// that was planned before, so whatever hasn't begun there is decided anew.
static void plan_range(uint64_t t, size_t frames) {
  uint64_t n = atomic_load(&marked);
  while (n > 1) {
    const Mark *m = marks + (n - 1) % MARKS;
    if (m->from < t || (m->fade && atomic_load(&m->when) <= t)) break;
    n--;
  }
  if (n != atomic_load(&marked)) {
    atomic_fetch_add(&editing, 1);
    atomic_store(&marked, n);
    atomic_fetch_add(&editing, 1);
  }
  uint64_t pair = atomic_load(&stretch), first = pair >> 32, limit = pair & UINT32_MAX;
  if (limit > total || limit - first < 2 * (uint64_t)transition) limit = 0;
  for (;;) {
    Mark *m = marks + (atomic_load(&marked) - 1) % MARKS;
    uint64_t when = atomic_load(&m->when), at = atomic_load(&m->at);
    uint64_t now = t > when ? t : when, here = at + (now - when), jump, from;
    uint32_t fade = 0;
    uint64_t to = 0;
    if (limit && here < limit && (first || limit != total)) {
      jump = when + (limit - at);
      fade = transition;
      to = first;
      from = jump - when > fade && jump - fade > now ? jump - fade : now;
      // One goes over into the next. Never three at once.
      if (from < m->from + m->fade) from = m->from + m->fade;
    } else if (atomic_load(&whole)) {
      jump = from = when + (total - at);
    } else {
      end = when + (total - at);
      return;
    }
    end = UINT64_MAX;
    // One that begins with the next block counts too: the clock may ask about that very frame before the block is made.
    if (from > t + frames) return;
    add_mark(jump, to, from, fade);
  }
}
static void source_pair(uint64_t t, const Mark *m, double *l, double *r) {
  int64_t at = (int64_t)atomic_load(&m->at) + (int64_t)(t - atomic_load(&m->when));
  *l = *r = 0;
  if (at < 0 || at >= (int64_t)total) return;
  if (mixing) { blend_values(t, (uint64_t)at, l, r); return; }
  const short *v = pcm + at * channels;
  *l = v[0];
  *r = v[channels - 1];
}
static void fill_range(short *dst, size_t frames, int release) {
  uint64_t n = atomic_load(&marked) - 1, t = submitted;
  while (n && marks[n % MARKS].from > t) n--;
  for (size_t i = 0; i < frames; i++, t++) {
    while (n + 1 < atomic_load(&marked) && marks[(n + 1) % MARKS].from <= t) n++;
    const Mark *m = marks + n % MARKS;
    double l, r;
    source_pair(t, m, &l, &r);
    if (m->fade && t - m->from < m->fade) {
      double a, b;
      source_pair(t, marks + (n - 1) % MARKS, &a, &b);
      double part = (double)(t - m->from) / m->fade;
      l = a + (l - a) * part;
      r = b + (r - b) * part;
    }
    uint32_t gain = base && t < ramp ? (uint32_t)t : ramp;
    if (release && end - t - 1 < gain) gain = (uint32_t)(end - t - 1);
    double level = level_at(t);
    dst[i * channels] = sample16(l * gain / ramp * level);
    if (channels == 2) dst[i * channels + 1] = sample16(r * gain / ramp * level);
  }
}
// The frame of the recording that is heard, as of the last look at the clock. It outlives a lost device.
uint64_t studio_place(void) {
  uint64_t t = latest - base;
  for (;;) {
    uint32_t before = atomic_load(&editing);
    if (before & 1) continue;
    uint64_t n = atomic_load(&marked), oldest = n > MARKS ? n - MARKS : 0, place = 0;
    while (n > oldest) {
      const Mark *m = marks + --n % MARKS;
      uint64_t when = atomic_load(&m->when);
      if (when > t && n > oldest) continue;
      place = atomic_load(&m->at) + (t > when ? t - when : 0);
      break;
    }
    if (atomic_load(&editing) == before) return place < total ? place : total;
  }
}
