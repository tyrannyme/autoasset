// The queue owns its buffers. Dispose synchronously before releasing the PCM.
#include <AudioToolbox/AudioToolbox.h>
#include <stdatomic.h>
static AudioQueueRef queue;
#include <unistd.h>
static atomic_uint_fast64_t tail;
uint64_t studio_clock(void);
static atomic_int failed;
static void refill(void *unused, AudioQueueRef q, AudioQueueBufferRef buf) {
  if (submitted == end)
    return;
  size_t frames = buf->mAudioDataBytesCapacity / (channels * sizeof(short));
  frames = fill(buf->mAudioData, frames);
  // A stretch or loop was taken back right at the end. The queue refuses an empty buffer.
  if (!frames) {
    atomic_store(&tail, base + submitted);
    return;
  }
  buf->mAudioDataByteSize = frames * channels * sizeof(short);
  submitted += frames;
  OSStatus err = AudioQueueEnqueueBuffer(q, buf, 0, NULL);
  if (err) {
    atomic_store(&reason, err == kAudioQueueErr_InvalidDevice ? SOUND_GONE : SOUND_ERROR);
    atomic_store(&failed, 1);
  }
  else if (submitted == end)
    atomic_store(&tail, base + submitted);
}
void studio_stop(void) {
  if (queue) {
    if (ramp) {
      atomic_store(&stopping, 1);
      for (int i = 0; i < 100; i++) {
        if (studio_clock() >= atomic_load(&tail)) break;
        usleep(1000);
      }
    }
    AudioQueueStop(queue, true);
    AudioQueueDispose(queue, true);
    queue = NULL;
  }
  mixing = ranged = 0;
  release_pcm(pcm);
  pcm = NULL;
  atomic_store(&reason, SOUND_OK);
}
static int start(uint32_t rate) {
  AudioStreamBasicDescription fmt = {
      .mSampleRate = rate, .mFormatID = kAudioFormatLinearPCM,
      .mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked,
      .mBytesPerPacket = 2 * channels, .mBytesPerFrame = 2 * channels,
      .mFramesPerPacket = 1, .mChannelsPerFrame = channels, .mBitsPerChannel = 16};
  atomic_store(&tail, UINT64_MAX);
  atomic_store(&failed, 0);
  if (AudioQueueNewOutput(&fmt, refill, NULL, NULL, NULL, 0, &queue))
    return 0;
  for (int i = 0; i < 3 && (!once || submitted < length); i++) {
    AudioQueueBufferRef buf;
    if (AudioQueueAllocateBuffer(queue, (ramp && ramp < 512 ? ramp : 512) * channels * sizeof(short), &buf))
      return 0;
    refill(NULL, queue, buf);
  }
  return !atomic_load(&failed) && !AudioQueueStart(queue, NULL);
}
static int finished(void) { return queue && studio_clock() >= atomic_load(&tail); }
uint64_t studio_clock(void) {
  if (!queue || atomic_load(&failed))
    return UINT64_MAX;
  AudioTimeStamp stamp;
  Boolean reset = false;
  OSStatus err = AudioQueueGetCurrentTime(queue, NULL, &stamp, &reset);
  if (err == kAudioQueueErr_InvalidDevice) {
    atomic_store(&reason, SOUND_GONE);
    return UINT64_MAX;
  }
  if (!err && reset) atomic_store(&reason, SOUND_RESET);
  if (!err &&
      (stamp.mFlags & kAudioTimeStampSampleTimeValid) && stamp.mSampleTime >= 0) {
    uint64_t position = stamp.mSampleTime;
    if (once && position >= length)
      position = length;
    if (base + position > latest)
      latest = base + position;
  }
  return latest;
}
