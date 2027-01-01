# auto.audio

Plays a sound and says which part of it is coming out of the card, so that a picture can keep up with it.

```blood
namespace beep
// Plays one second of a tone, and says how far the sound card is.
pub fn main() -> u8 {
    provide { std.sys.Host, auto.audio.Device } {
        let sound: Vec<i16> = []
        for i in 0..48000u64 { sound.push((std.f32.sin(i.to_f32()*440.0*2.0*std.f32.PI/48000.0)*8000.0).to_i16()) }
        if !auto.audio.play_once(sound,1,0) { std.sys.Stdio.eprintln("Nothing here plays sound."); return 1 }
        while !auto.audio.ended() {
            std.sys.Stdio.eprintln("sample ${auto.audio.Device.clock()}")
            std.sys.Clock.sleep(std.time.millis(100))
        }
        auto.audio.Device.stop()
        0
    }
}
```

`just try beep` builds it and runs it.

In your package: `Dep { name: "auto.audio", allow_ffi: true }`

## Good to know

- **Let the picture follow the sound, not a timer.** Each time you draw, ask `Device.clock()` for the sample and `picture(sample,rate,fps)` for the
  frame that belongs to it. A timer and a sound card run apart within minutes.
- `play_once` plays to the end, one or two channels at any rate. `play` goes round and round: one channel at 48,000 a second.
- `loop_stereo` loops interleaved left and right samples. Its offset and clock count frames, one per pair of samples.
- `preview` fades the first and last 5 ms of a single play. Pass a short slice to hear it while dragging. An early stop cuts the device immediately.
- Set `Player.volume` between calls to `follow` or `follow_file`. The range is 0 (silence) to 1 (original samples, the default). The change takes five milliseconds of sound and keeps the clock running. For direct playback use `Device.volume(level)`.
- **For a window with a needle, keep a `Player`.** Call `follow` each time round with your samples, your `now` and `playing`. It starts, stops, repeats, moves `now` with the sound card, and while the needle is pulled lets each moment be heard. `.Refused` means nothing here plays sound, `.Lost` that the device went: say so and offer to try again. Call `stop` before you change the samples. With `mute` a clock moves the needle instead. `follow_file` does it for a long recording in a file, and you can go from samples to the file and back while it plays: it goes on where it was.
- To start in the middle, give `offset`. To jump, play again from there.
- For a player with pause and seek, pass a final `true` to `play`, `play_once` or `loop_stereo`, for example `play_once(samples,2,offset,44100,true)`. This fades in over 5 ms at a nonzero offset and fades out when you stop or replace the sound. Stop waits for queued frames and the fade. A start from zero and each loop seam keep the original samples.
- For a long recording call `Device.stream(path,stamp,frames,offset,check)`. Give a UTF-8 path as bytes, a 64-byte stamp of your
  choice and up to 43,200,000 stereo frames. The file starts with the stamp, then exactly that many interleaved signed 16-bit
  little-endian pairs at 48 kHz. A nonzero `check` only validates this file and offset. Zero plays once from that offset with
  the same fades and clock as `play_once`. Both return 1 on success. Keep the file unchanged until stop. To replace it, rename
  a new file over it. Truncating a mapped file can crash the player.
- One sound plays at a time. Mix yours before you play it.
- `ended()` is true once it's over. Until you call `stop`, the clock stays at the end. With nothing playing it gives the largest number there is.
- Read `reason()` alongside the clock. A `.Reset` can recover while the clock continues. If the clock is unavailable, keep `Device.position()`
  and offer Reconnect for `.Gone` or a stopped reset. `.Failed` means another error. Stop clears the reason.
- Call it all from one thread.
- [The sound player](../../examples/player/main.blood) opens a file, plays it and lets you pull its needle.

## On each system

| | |
| --- | --- |
| Linux | ALSA tries recovery and at most one reopen of the default output per play. PipeWire and PulseAudio also answer ALSA. Building needs its headers: `just needs` names the package |
| Windows | waveOut reports a missing driver or invalid device. It has no separate reset event |
| macOS | Audio Queue reports clock discontinuities and an invalid device |

A computer without a sound card gives `false` from `play`. Say so, and let the rest of your tool work.
