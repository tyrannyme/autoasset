#include <stdint.h>
#include <stdlib.h>
#ifdef _WIN32
#include <string.h>
#include <windows.h>
// after windows.h: it uses its types
#include <mmsystem.h>
static HWAVEOUT device;
static WAVEHDR buffer;
static unsigned base;
void studio_stop(void) {
  if (!device)
    return;
  waveOutReset(device);
  waveOutUnprepareHeader(device, &buffer, sizeof buffer);
  waveOutClose(device);
  free(buffer.lpData);
  device = NULL;
}
int studio_play(const short *pcm, size_t n, uint32_t offset) {
  studio_stop();
  if (!n || n > 480000 || offset >= n)
    return 0;
  WAVEFORMATEX fmt = {WAVE_FORMAT_PCM, 1, 48000, 96000, 2, 16, 0};
  if (waveOutOpen(&device, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL))
    return 0;
  base = offset;
  buffer = (WAVEHDR){.lpData = malloc(n * 2),
                     .dwBufferLength = (DWORD)n * 2,
                     .dwFlags = WHDR_BEGINLOOP | WHDR_ENDLOOP,
                     .dwLoops = 10000};
  if (!buffer.lpData) {
    studio_stop();
    return 0;
  }
  memcpy(buffer.lpData, pcm + offset, (n - offset) * 2);
  memcpy(buffer.lpData + (n - offset) * 2, pcm, offset * 2);
  if (waveOutPrepareHeader(device, &buffer, sizeof buffer) ||
      waveOutWrite(device, &buffer, sizeof buffer)) {
    studio_stop();
    return 0;
  }
  return 1;
}
uint64_t studio_clock(void) {
  MMTIME at = {.wType = TIME_SAMPLES};
  if (!device || waveOutGetPosition(device, &at, sizeof at) ||
      at.wType != TIME_SAMPLES)
    return UINT64_MAX;
  return (uint64_t)base + at.u.sample;
}
#else
#include <alsa/asoundlib.h>
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>

static snd_pcm_t *device;
static short *loop;
static size_t length;
static uint64_t base, submitted, latest;
static pthread_t thread;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_int running;

static void *feed(void *unused) {
  while (atomic_load(&running) == 1) {
    pthread_mutex_lock(&lock);
    size_t at = submitted % length;
    size_t n = length - at;
    if (n > 480)
      n = 480;
    snd_pcm_sframes_t wrote = snd_pcm_writei(device, loop + at, n);
    if (wrote > 0)
      submitted += wrote;
    else if (wrote < 0 && wrote != -EAGAIN &&
             snd_pcm_recover(device, wrote, 1) < 0)
      atomic_store(&running, -1);
    pthread_mutex_unlock(&lock);
    if (wrote <= 0)
      usleep(1000);
  }
  return NULL;
}
void studio_stop(void) {
  if (!device)
    return;
  if (atomic_exchange(&running, 0) != 0)
    pthread_join(thread, NULL);
  snd_pcm_drop(device);
  snd_pcm_close(device);
  free(loop);
  loop = NULL;
  device = NULL;
}
int studio_play(const short *pcm, size_t n, uint32_t offset) {
  studio_stop();
  if (!n || n > 480000 || offset >= n)
    return 0;
  snd_pcm_t *opened = NULL;
  if (snd_pcm_open(&opened, "default", SND_PCM_STREAM_PLAYBACK,
                   SND_PCM_NONBLOCK) < 0)
    return 0;
  device = opened;
  if (snd_pcm_set_params(device, SND_PCM_FORMAT_S16_LE,
                         SND_PCM_ACCESS_RW_INTERLEAVED, 1, 48000, 1,
                         40000) < 0) {
    studio_stop();
    return 0;
  }
  loop = malloc(n * 2);
  if (!loop) {
    studio_stop();
    return 0;
  }
  memcpy(loop, pcm + offset, (n - offset) * 2);
  memcpy(loop + n - offset, pcm, offset * 2);
  latest = base = offset;
  submitted = 0;
  length = n;
  atomic_store(&running, 1);
  if (pthread_create(&thread, NULL, feed, NULL) != 0) {
    atomic_store(&running, 0);
    studio_stop();
    return 0;
  }
  return 1;
}
uint64_t studio_clock(void) {
  if (atomic_load(&running) != 1)
    return UINT64_MAX;
  snd_pcm_sframes_t delay = 0;
  pthread_mutex_lock(&lock);
  if (snd_pcm_delay(device, &delay) >= 0 && delay >= 0 &&
      (uint64_t)delay <= submitted) {
    uint64_t now = base + submitted - delay;
    if (now > latest)
      latest = now;
  }
  uint64_t sample = latest;
  pthread_mutex_unlock(&lock);
  return sample;
}
#endif
