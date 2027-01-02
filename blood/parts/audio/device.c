#include <stdint.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "stream.h"

// One output per process. The owner calls play, clock and stop from one thread.
// Keep a private copy because Blood may release the input as soon as play
// returns.
static short *pcm;
static uint64_t base, length, latest;
static uint32_t channels;
static int once;
enum { SOUND_OK, SOUND_RESET, SOUND_GONE, SOUND_ERROR };
static atomic_int reason;
int studio_reason(void) { return atomic_load(&reason); }
// Only the owner thread asks. On ALSA the producer never writes latest.
uint64_t studio_position(void) { return latest; }

// Only the producer advances submitted and sets the end of the release.
// Keep the PCM untouched: subsequent laps must not repeat the attack.
static uint64_t submitted, end;
static uint32_t ramp;
static atomic_int stopping;
// Only the producer changes the envelope. Anchor it to submitted so a
// partial device write or a retry consumes only the samples actually sent.
static _Atomic float volume = 1.0f;
static float initial, target;
static uint64_t changed;
static uint32_t transition;
void studio_volume(float level) {
  atomic_store(&volume, !(level > 0) ? 0 : level < 1 ? level : 1);
}
static float level_at(uint64_t frame) {
  if (frame <= changed) return initial;
  if (frame - changed >= transition) return target;
  return initial + (target - initial) * ((float)(frame - changed) / transition);
}
#include "layers.h"
#include "range.h"
static size_t fill(short *dst, size_t frames) {
  if (mixing) blend_block(submitted);
  float next = atomic_load(&volume);
  if (next != target) {
    initial = level_at(submitted);
    changed = submitted;
    target = next;
  }
  int release = ramp && atomic_load(&stopping);
  // Once it fades out nothing moves its end any more.
  if (ranged && !releasing) plan_range(submitted, frames > ramp ? frames : ramp);
  releasing = release;
  if (release && end - submitted > ramp)
    end = submitted + ramp;
  if (frames > end - submitted) frames = end - submitted;
  if (ranged) {
    fill_range(dst, frames, release);
    return frames;
  }
  for (size_t i = 0; i < frames; i++) {
    uint64_t t = submitted + i;
    uint32_t gain = base && t < ramp ? (uint32_t)t : ramp;
    if (release && end - t - 1 < gain)
      gain = (uint32_t)(end - t - 1);
    float level = level_at(t);
    if (mixing) {
      if (previewing) {
        gain = t < ramp ? (uint32_t)t : ramp;
        if (end - t - 1 < gain) gain = (uint32_t)(end - t - 1);
      }
      blend_pair(dst + 2*i, t, (base + t) % current->parts[0].take->frames,
                 (double)level * gain / ramp);
      continue;
    }
    const short *src = pcm + (t % length) * channels;
    for (unsigned c = 0; c < channels; c++) {
      int sample = src[c];
      if (gain != ramp) sample = sample * (int64_t)gain / ramp;
      dst[i*channels+c] = level == 1 ? sample : (int)(sample * level);
    }
  }
  return frames;
}
static int start(uint32_t rate);
void studio_stop(void);

static int begin_output(uint32_t rate) {
  atomic_store(&reason, SOUND_OK);
  initial = target = atomic_load(&volume);
  changed = 0;
  transition = rate >= 200 ? rate / 200 : 1;
  if (start(rate))
    return 1;
  if (studio_reason() == SOUND_OK) atomic_store(&reason, SOUND_ERROR);
  int why = studio_reason();
  studio_stop();
  atomic_store(&reason, why);
  return 0;
}

int studio_mix_play(uint64_t offset, uint64_t limit, int single) {
  if (!score || offset >= limit || limit > score->parts[0].take->frames) return 0;
  studio_stop();
  restart_blend();
  mixing = 1;
  previewing = single == 2;
  base = latest = offset;
  once = single;
  length = once ? limit - offset : limit;
  end = once ? length : UINT64_MAX;
  submitted = 0;
  channels = 2;
  ramp = FADE;
  atomic_store(&stopping, 0);
  return begin_output(48000);
}

// First 64 bytes identify the exact score. Only the audio owner replaces pcm.
int studio_stream(const uint8_t *path,size_t n,const uint8_t *stamp,size_t bytes,
                  uint64_t frames,uint64_t offset,int check) {
    if (bytes!=64 || frames>43200000 || offset>=frames) return 0;
    size_t size=64+frames*4;
    void *p=map_mix(path,n,size);
    if (!p) return 0;
    int valid=!memcmp(p,stamp,64);
    if (check || !valid) {
        unmap_mix(p,size);
        return valid;
    }
    studio_stop();
    mapped=p; mapped_size=size;
    pcm=(short *)((uint8_t *)p+64)+offset*2;
    base=latest=offset; length=end=frames-offset; submitted=0;
    channels=2; once=1; ramp=240;
    atomic_store(&stopping,0);
    return begin_output(48000);
}

// The whole recording stays at hand, so that a stretch can begin anywhere in it. studio_between says where it jumps.
static int follow(uint64_t frames, uint64_t offset, uint32_t rate) {
  begin_range(frames, offset);
  base = latest = offset;
  once = 0;
  end = UINT64_MAX;
  submitted = 0;
  ramp = rate >= 200 ? rate / 200 : 1;
  atomic_store(&stopping, 0);
  return begin_output(rate);
}
int studio_follow(const short *src, size_t n, uint32_t ch, uint64_t offset, uint32_t rate) {
  studio_stop();
  atomic_store(&reason, SOUND_ERROR);
  if (!src || (ch != 1 && ch != 2) || n % ch || offset >= n / ch || n > SIZE_MAX / sizeof(short) ||
      !rate || rate > UINT32_MAX / (2 * ch) || !(pcm = malloc(n * sizeof(short)))) return 0;
  memcpy(pcm, src, n * sizeof(short));
  channels = ch;
  return follow(n / ch, offset, rate);
}
int studio_follow_file(const uint8_t *path, size_t n, const uint8_t *stamp, size_t bytes, uint64_t frames, uint64_t offset) {
  if (bytes != 64 || frames > 43200000 || offset >= frames) return 0;
  size_t size = 64 + frames * 4;
  void *p = map_mix(path, n, size);
  if (!p) return 0;
  if (memcmp(p, stamp, 64)) { unmap_mix(p, size); return 0; }
  studio_stop();
  mapped = p;
  mapped_size = size;
  pcm = (short *)((uint8_t *)p + 64);
  channels = 2;
  return follow(frames, offset, 48000);
}
int studio_follow_mix(uint64_t offset) {
  if (!score || offset >= score->parts[0].take->frames) return 0;
  studio_stop();
  restart_blend();
  mixing = 1;
  previewing = 0;
  channels = 2;
  return follow(score->parts[0].take->frames, offset, 48000);
}

static int play(const short *src, size_t n, uint32_t ch, uint64_t offset,
                uint32_t rate, int single, int fade) {
  studio_stop();
  atomic_store(&reason, SOUND_ERROR);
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
  submitted = 0;
  end = once ? length : UINT64_MAX;
  ramp = fade ? rate / 200 : 0;
  atomic_store(&stopping, 0);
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
  return begin_output(rate);
}

int studio_play(const short *src, size_t n, uint32_t offset) {
  return play(src, n, 1, offset, 48000, 0, 0);
}
int studio_play_once(const short *src, size_t n, uint32_t ch, uint64_t offset,
                     uint32_t rate) {
  return play(src, n, ch, offset, rate, 1, 0);
}

int studio_stereo(const short *src, size_t n, uint64_t offset, uint32_t rate) {
  return play(src, n, 2, offset, rate, 0, 0);
}
int studio_preview(const short *src, size_t n, uint32_t ch, uint64_t offset,
                   uint32_t rate) {
  return play(src, n, ch, offset, rate, 2, 0);
}

int studio_faded(const short *src, size_t n, uint32_t ch, uint64_t offset,
                 uint32_t rate, int single) {
  return play(src, n, ch, offset, rate, single != 0, 1);
}

#ifdef _WIN32
#include <windows.h>
// Multimedia declarations require Win32 types.
#include <mmsystem.h>
static HWAVEOUT device;
static WAVEHDR *buffers;
static size_t prepared;
// waveOut can return completed blocks in batches about 30 ms apart.
// Queue 60 ms through 192 kHz, independent of the 5 ms release envelope.
enum { AHEAD = 6, MAX_FRAMES = 1920 };
static HANDLE ready, worker;
static atomic_int done, quit;
static short blocks[AHEAD][MAX_FRAMES * 2];
static size_t quantum;
static int wave_error(MMRESULT code) {
  if (code) atomic_store(&reason, code == MMSYSERR_NODRIVER || code == MMSYSERR_BADDEVICEID ||
      code == MMSYSERR_INVALHANDLE ? SOUND_GONE : SOUND_ERROR);
  return code != MMSYSERR_NOERROR;
}
static int send_block(size_t i) {
  WAVEHDR *b = buffers + i;
  size_t count = fill(blocks[i], quantum);
  if (!count) return 1;
  b->dwBufferLength = (DWORD)(count * channels * sizeof(short));
  if (wave_error(waveOutWrite(device, b, sizeof *b))) return 0;
  submitted += count;
  return 1;
}
static DWORD WINAPI stream(void *unused) {
  (void)unused;
  size_t i = 0;
  while (!atomic_load(&quit)) {
    if (!(buffers[i].dwFlags & WHDR_DONE)) {
      WaitForSingleObject(ready, 20);
      continue;
    }
    if (submitted == end) {
      int left = 0;
      for (size_t j = 0; j < prepared; j++)
        if (!(buffers[j].dwFlags & WHDR_DONE)) left++;
      if (!left) { atomic_store(&done, 1); break; }
      WaitForSingleObject(ready, 20);
    } else {
      if (!send_block(i)) { atomic_store(&done, -1); break; }
      i = (i + 1) % prepared;
    }
  }
  return 0;
}
void studio_stop(void) {
  if (worker) {
    if (ramp) atomic_store(&stopping, 1); else atomic_store(&quit, 1);
    if (WaitForSingleObject(worker, 100) != WAIT_OBJECT_0) {
      atomic_store(&quit, 1);
      SetEvent(ready);
      WaitForSingleObject(worker, INFINITE);
    }
    CloseHandle(worker);
    worker = NULL;
  }
  if (device) {
    waveOutReset(device);
    for (size_t i = 0; i < prepared; ++i)
      waveOutUnprepareHeader(device, buffers + i, sizeof(WAVEHDR));
    waveOutClose(device);
    device = NULL;
  }
  if (ready) { CloseHandle(ready); ready = NULL; }
  prepared = 0;
  free(buffers);
  buffers = NULL;
  mixing = ranged = 0;
  release_pcm(pcm);
  pcm = NULL;
  atomic_store(&reason, SOUND_OK);
}
static int start(uint32_t rate) {
  WORD stride = (WORD)(2 * channels);
  WAVEFORMATEX fmt = {
      WAVE_FORMAT_PCM, (WORD)channels, rate, rate * stride, stride, 16, 0};
  HWAVEOUT h = NULL;
  if (!(ready = CreateEvent(NULL, FALSE, FALSE, NULL))) return 0;
  if (wave_error(waveOutOpen(&h, WAVE_MAPPER, &fmt, (DWORD_PTR)ready, 0,
                  CALLBACK_EVENT)))
    return 0;
  device = h;
  buffers = calloc(AHEAD, sizeof(WAVEHDR));
  if (!buffers || waveOutPause(device)) return 0;
  atomic_store(&done, 0);
  atomic_store(&quit, 0);
  quantum = rate / 100 < MAX_FRAMES ? rate / 100 : MAX_FRAMES;
  if (!quantum) quantum = 1;
  for (size_t i = 0; i < AHEAD && submitted < end; i++) {
    WAVEHDR *b = buffers + i;
    b->lpData = (char *)blocks[i];
    b->dwBufferLength = (DWORD)(quantum * stride);
    if (waveOutPrepareHeader(device, b, sizeof *b)) return 0;
    prepared++;
    if (!send_block(i)) return 0;
  }
  if (waveOutRestart(device)) return 0;
  worker = CreateThread(NULL, 0, stream, NULL, 0, NULL);
  return worker != NULL;
}
static int finished(void) { return device && atomic_load(&done) > 0; }
uint64_t studio_clock(void) {
  if (!device)
    return UINT64_MAX;
  int state = atomic_load(&done);
  if (state < 0) return UINT64_MAX;
  if (state && once) return base + length;
  MMTIME at = {.wType = TIME_SAMPLES};
  if (wave_error(waveOutGetPosition(device, &at, sizeof at)) || at.wType != TIME_SAMPLES)
    return UINT64_MAX;
  // Lift the 32-bit device counter using the last observation on long tracks.
  uint64_t floor = latest - base;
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
static pthread_t thread;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
enum { FAILED = -1, STOPPED, PLAYING, ENDED };
static atomic_int state;

static uint32_t output_rate;
static int alsa_reason(int err) {
  if (err == -ENODEV || err == -ENOENT || err == -ENXIO) return SOUND_GONE;
  if (err == -EPIPE || err == -ESTRPIPE) return SOUND_RESET;
  return SOUND_ERROR;
}
static int open_output(void) {
  snd_pcm_t *opened = NULL;
  int err = snd_pcm_open(&opened, "default", SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK);
  if (err < 0) return err;
  device = opened;
  return snd_pcm_set_params(device, SND_PCM_FORMAT_S16_LE,
      SND_PCM_ACCESS_RW_INTERLEAVED, channels, output_rate, 1, ramp ? 20000 : 40000);
}
static void failed(int err) {
  atomic_store(&reason, alsa_reason(err));
  atomic_store(&state, FAILED);
}
static void *feed(void *unused) {
  int reopened = 0, stalled = 0;
  (void)unused;
  while (atomic_load(&state) == PLAYING) {
    pthread_mutex_lock(&lock);
    if (submitted == end) {
      // Nonblocking drain starts even a tail shorter than the normal threshold.
      // A previous nonblocking drain may have completed between polls.
      int r = snd_pcm_state(device) == SND_PCM_STATE_SETUP ? 0 : snd_pcm_drain(device);
      if (r == 0) atomic_store(&state, ENDED);
      else if (r < 0 && r != -EAGAIN && r != -EINTR) failed(r);
      pthread_mutex_unlock(&lock);
      if (r < 0)
        usleep(1000);
      continue;
    }
    short block[480 * 2];
    size_t n = fill(block, 480);
    snd_pcm_sframes_t wrote = snd_pcm_writei(device, block, n);
    if (wrote > 0) {
      stalled = 0;
      submitted += wrote;
    } else if (wrote < 0 && wrote != -EAGAIN && wrote != -EINTR) {
      if (alsa_reason(wrote) != SOUND_RESET) failed(wrote);
      else {
        atomic_store(&reason, SOUND_RESET);
        // A driver can report a successful reset and then reject every write.
        int err = stalled ? (int)wrote : snd_pcm_recover(device, wrote, 1);
        stalled = 1;
        if (err < 0 && alsa_reason(err) != SOUND_GONE && !reopened && !atomic_load(&stopping)) {
          // Only the default endpoint exists in this API. Never hunt for a substitute.
          reopened = 1;
          snd_pcm_close(device);
          device = NULL;
          err = open_output();
        }
        if (err < 0) failed(err);
        else submitted = latest - base;
      }
    }
    pthread_mutex_unlock(&lock);
    if (wrote <= 0)
      usleep(1000);
  }
  return NULL;
}
void studio_stop(void) {
  if (ramp && atomic_load(&state) == PLAYING) {
    atomic_store(&stopping, 1);
    // Allow the queued audio and release to drain, even on a short clip.
    // A device that stopped accepting data must not hold up the caller.
    for (int i = 0; i < 100 && atomic_load(&state) == PLAYING; i++)
      usleep(1000);
  }
  if (atomic_exchange(&state, STOPPED) != STOPPED) {
    pthread_join(thread, NULL);
    atomic_store(&state, STOPPED);
  }
  if (device) {
    snd_pcm_drop(device);
    snd_pcm_close(device);
    device = NULL;
  }
  mixing = ranged = 0;
  release_pcm(pcm);
  pcm = NULL;
  atomic_store(&reason, SOUND_OK);
}
static int start(uint32_t rate) {
  output_rate = rate;
  int err = open_output();
  if (err < 0) {
    atomic_store(&reason, alsa_reason(err));
    return 0;
  }
  submitted = 0;
  atomic_store(&state, PLAYING);
  if (pthread_create(&thread, NULL, feed, NULL) != 0) {
    atomic_store(&state, STOPPED);
    return 0;
  }
  return 1;
}
static int finished(void) { return atomic_load(&state) == ENDED; }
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
  if (ranged && s == ENDED) latest = base + end;
  uint64_t sample = s == ENDED     ? (ranged ? latest : base + length)
                    : s == PLAYING ? latest
                                   : UINT64_MAX;
  pthread_mutex_unlock(&lock);
  return sample;
}
#endif
int studio_ended(void) {
  if (ranged) return (pcm || mixing) && finished();
  return (pcm || mixing) && once && studio_clock() == base + length;
}
