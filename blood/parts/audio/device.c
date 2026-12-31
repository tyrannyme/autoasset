#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// One output per process. The owner calls play, clock and stop from one thread.
// Keep a private copy because Blood may release the input as soon as play
// returns.
static short *pcm;
static uint64_t base, length, latest;
static uint32_t channels;
static int once;
static int start(uint32_t rate);
void studio_stop(void);

static int play(const short *src, size_t n, uint32_t ch, uint64_t offset,
                uint32_t rate, int single) {
  studio_stop();
  if (!src || (ch != 1 && ch != 2) || n % ch || offset >= n / ch ||
      n > SIZE_MAX / sizeof(short) || !rate || rate > UINT32_MAX / (2 * ch))
    return 0;
  size_t first = (size_t)offset * ch;
  size_t count = single ? n - first : n;
  pcm = malloc(count * sizeof(short));
  if (!pcm)
    return 0;
  memcpy(pcm, src + first, (n - first) * sizeof(short));
  if (!single && first)
    memcpy(pcm + n - first, src, first * sizeof(short));
  base = latest = offset;
  length = count / ch;
  channels = ch;
  once = single;
  if (single == 2) {
    // Apply a five millisecond envelope to our copy. Never change the source
    // or overlap the ramps on a very short preview.
    uint64_t ramp = rate / 200;
    if (ramp > length / 2) ramp = length / 2;
    for (uint64_t i = 0; i < ramp; ++i) {
      for (unsigned c = 0; c < ch; ++c) {
        size_t a = i * ch + c, b = (length - 1 - i) * ch + c;
        pcm[a] = pcm[a] * (int64_t)i / (int64_t)ramp;
        pcm[b] = pcm[b] * (int64_t)i / (int64_t)ramp;
      }
    }
    if (length == 1) memset(pcm, 0, count * sizeof(short));
  }
  if (start(rate))
    return 1;
  studio_stop();
  return 0;
}

int studio_play(const short *src, size_t n, uint32_t offset) {
  return play(src, n, 1, offset, 48000, 0);
}
int studio_play_once(const short *src, size_t n, uint32_t ch, uint64_t offset,
                     uint32_t rate) {
  return play(src, n, ch, offset, rate, 1);
}

int studio_stereo(const short *src, size_t n, uint64_t offset, uint32_t rate) {
  return play(src, n, 2, offset, rate, 0);
}
int studio_preview(const short *src, size_t n, uint32_t ch, uint64_t offset,
                   uint32_t rate) {
  return play(src, n, ch, offset, rate, 2);
}

#ifdef _WIN32
#include <windows.h>
// Multimedia declarations require Win32 types.
#include <mmsystem.h>
static HWAVEOUT device;
static WAVEHDR *buffers;
static size_t prepared, completed;
// Keep each buffer well below waveOut's DWORD byte count and frame counter.
#define BLOCK_FRAMES (1u << 24)
void studio_stop(void) {
  if (device) {
    waveOutReset(device);
    for (size_t i = 0; i < prepared; ++i)
      waveOutUnprepareHeader(device, buffers + i, sizeof(WAVEHDR));
    waveOutClose(device);
    device = NULL;
  }
  prepared = completed = 0;
  free(buffers);
  buffers = NULL;
  free(pcm);
  pcm = NULL;
}
static int start(uint32_t rate) {
  WORD stride = (WORD)(2 * channels);
  WAVEFORMATEX fmt = {
      WAVE_FORMAT_PCM, (WORD)channels, rate, rate * stride, stride, 16, 0};
  HWAVEOUT h = NULL;
  if (waveOutOpen(&h, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL))
    return 0;
  device = h;
  size_t count = 1 + (length - 1) / BLOCK_FRAMES;
  buffers = calloc(count, sizeof(WAVEHDR));
  if (!buffers || waveOutPause(device))
    return 0;
  for (size_t i = 0; i < count; ++i) {
    WAVEHDR *b = buffers + i;
    size_t frame = i * BLOCK_FRAMES;
    size_t size = length - frame;
    if (size > BLOCK_FRAMES)
      size = BLOCK_FRAMES;
    b->lpData = (char *)(pcm + frame * channels);
    b->dwBufferLength = (DWORD)(size * stride);
    if (!once) {
      if (i == 0) {
        b->dwFlags = WHDR_BEGINLOOP;
        b->dwLoops = 0xffffffffu;
      }
      if (i + 1 == count)
        b->dwFlags |= WHDR_ENDLOOP;
    }
    if (waveOutPrepareHeader(device, b, sizeof *b))
      return 0;
    prepared++;
    if (waveOutWrite(device, b, sizeof *b))
      return 0;
  }
  return !waveOutRestart(device);
}
uint64_t studio_clock(void) {
  if (!device)
    return UINT64_MAX;
  if (once) {
    while (completed < prepared && (buffers[completed].dwFlags & WHDR_DONE))
      ++completed;
    if (completed == prepared)
      return base + length;
  }
  MMTIME at = {.wType = TIME_SAMPLES};
  if (waveOutGetPosition(device, &at, sizeof at) || at.wType != TIME_SAMPLES)
    return UINT64_MAX;
  // Lift the 32-bit device counter using completed blocks on long tracks.
  uint64_t floor = once ? completed * BLOCK_FRAMES : latest - base;
  uint64_t pos = (floor & ~UINT64_C(0xffffffff)) | at.u.sample;
  if (pos + (UINT64_C(1) << 31) < floor)
    pos += UINT64_C(1) << 32;
  if (once && pos >= length)
    pos = length - 1;
  if (base + pos > latest)
    latest = base + pos;
  return latest;
}
#elif defined(__APPLE__)
#include "mac.h"
#else
#include <alsa/asoundlib.h>
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>

static snd_pcm_t *device;
static uint64_t submitted;
static pthread_t thread;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
enum { FAILED = -1, STOPPED, PLAYING, ENDED };
static atomic_int state;

static void *feed(void *unused) {
  (void)unused;
  while (atomic_load(&state) == PLAYING) {
    pthread_mutex_lock(&lock);
    if (once && submitted == length) {
      // Nonblocking drain starts even a tail shorter than the normal threshold.
      // A previous nonblocking drain may have completed between polls.
      int r = snd_pcm_state(device) == SND_PCM_STATE_SETUP ? 0 : snd_pcm_drain(device);
      if (r != -EAGAIN && r != -EINTR)
        atomic_store(&state, r < 0 ? FAILED : ENDED);
      pthread_mutex_unlock(&lock);
      if (r < 0)
        usleep(1000);
      continue;
    }
    size_t at = submitted % length;
    size_t n = length - at;
    if (n > 480)
      n = 480;
    snd_pcm_sframes_t wrote = snd_pcm_writei(device, pcm + at * channels, n);
    if (wrote > 0)
      submitted += wrote;
    else if (wrote < 0 && wrote != -EAGAIN &&
             snd_pcm_recover(device, wrote, 1) < 0)
      atomic_store(&state, FAILED);
    pthread_mutex_unlock(&lock);
    if (wrote <= 0)
      usleep(1000);
  }
  return NULL;
}
void studio_stop(void) {
  if (atomic_exchange(&state, STOPPED) != STOPPED) {
    pthread_join(thread, NULL);
    atomic_store(&state, STOPPED);
  }
  if (device) {
    snd_pcm_drop(device);
    snd_pcm_close(device);
    device = NULL;
  }
  free(pcm);
  pcm = NULL;
}
static int start(uint32_t rate) {
  snd_pcm_t *opened = NULL;
  if (snd_pcm_open(&opened, "default", SND_PCM_STREAM_PLAYBACK,
                   SND_PCM_NONBLOCK) < 0)
    return 0;
  device = opened;
  if (snd_pcm_set_params(device, SND_PCM_FORMAT_S16_LE,
                         SND_PCM_ACCESS_RW_INTERLEAVED, channels, rate, 1,
                         40000) < 0)
    return 0;
  submitted = 0;
  atomic_store(&state, PLAYING);
  if (pthread_create(&thread, NULL, feed, NULL) != 0) {
    atomic_store(&state, STOPPED);
    return 0;
  }
  return 1;
}
uint64_t studio_clock(void) {
  pthread_mutex_lock(&lock);
  int s = atomic_load(&state);
  snd_pcm_sframes_t delay = 0;
  if (s == PLAYING && snd_pcm_delay(device, &delay) >= 0 && delay >= 0 &&
      (uint64_t)delay <= submitted) {
    uint64_t now = base + submitted - delay;
    if (once && now >= base + length)
      now = base + length - 1;
    if (now > latest)
      latest = now;
  }
  uint64_t sample = s == ENDED     ? base + length
                    : s == PLAYING ? latest
                                   : UINT64_MAX;
  pthread_mutex_unlock(&lock);
  return sample;
}
#endif
int studio_ended(void) {
  return pcm && once && studio_clock() == base + length;
}
