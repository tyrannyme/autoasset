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
- **Without a loudspeaker the needle still runs in real time.** Some computers have an output that swallows sound as fast as it comes. `player.silent` is true then: say once that nothing is heard. `stop` forgets it, so *Try again* tries the device again. Where no output opens at all you get `.Refused`, and can set `mute`.
- **For a window with a needle, keep a `Player`.** Call `follow` each time round with your samples, your `now` and `playing`. It starts, stops, repeats, moves `now` with the sound card, and while the needle is pulled lets each moment be heard. `.Refused` means nothing here plays sound, `.Lost` that the device went: say so and offer to try again. Call `stop` before you change the samples. With `mute` a clock moves the needle instead. `follow_file` does it for a long recording in a file, and you can go from samples to the file and back while it plays: it goes on where it was.
- **To loop a stretch,** such as bars 5 to 8, set `Player.between = .Some((8.0,16.0))`, in seconds of the whole sound, and pass `loops` as true. It goes round exact to the sample, and `now` stays the time in the whole.
  Change or clear it at any time, nothing restarts. From before the stretch the sound plays into it, from behind it the sound plays on. In the last 5 ms the sound goes over into what comes just before the start, so the first note keeps
  its attack. A stretch under 10 ms is ignored. `Mix` does the same through `mix.player.between`.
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

### Live parts

Use one `Mix {}` on the device owner thread. Give it the finished recording with `mix.exact(pcm)`, then the separate parts with `mix.part(index,pcm)`. Check the return value each time. Each full recording holds the same number of 48 kHz stereo pairs, up to 43,200,000. Indices are independent unsigned 32-bit numbers. The list grows with the parts you add.

1. Call `mix.follow(mut now,mut playing,loops,pulled,clock)` each time you draw. Set `mix.player.volume`, `mute`, `between` or `opening` just as on a [Player](player.blood).
2. Set `mix.gain(index,left,right)` on each part. These are linear multipliers. Zero is silent, one leaves that side alone. Negative and nonfinite values fail. The sum clips at the output.
3. Call `mix.live(true)` to hear the parts. Changes fade across 240 frames (5 ms), beginning at the next available device block. Already queued audio plays first. Edits during a fade take effect together after it finishes.
4. Call `mix.exact(new_pcm)` to hear the new rendering from the same frame. The parts keep their settings. `mix.live(false)` returns to the last exact recording without replacing it.
5. `mix.stop()` keeps every recording for a restart. Call `mix.release()` before changing scores or leaving. This also clears the part list. For a longer continuation, keep the needle position, release, set the new exact recording and clear `mix.player.opening`.

`exact_file(path,stamp,frames)` and `part_file(index,path,stamp,frames)` map the same format as `Device.stream`. For a raw file without a header, give an empty stamp. Keep files immutable until release. To update one, write a new file and rename it into place.

To keep file opening and copying off the window thread, provide `auto.audio.Sources` on a worker and call `prepare_file(path,stamp,frames)` or `prepare(pcm)`. On success move the returned source to the device owner. Both `mix.attach(index,move source)` and `mix.replace(move source)` consume it even on failure. Call `source.release()` instead if cancelled.

To hear a fader before the whole score is ready, render a short stretch around the needle. Call `mix.part_at(index,first,pcm)`, `mix.part_file_at(index,first,path,stamp,frames)` or `mix.attach_at(index,first,move source)`. Here `first` counts stereo frames from the start of the score. The range must fit. Give every expected part before switching to live mode.

Each part has one range. Replace it with a longer one as more frames arrive. The exact recording plays outside the overlap of all attached parts. Inside, a 240-frame fade at each edge joins the recordings, so give a little extra at both ends. Once all parts cover the whole score the edge fades go away.

To test without sound, stop playback and call `mix.capture(mut samples,at,true)`. Give the first stereo frame and an even number of samples. Pass `false` for the next blocks to hear the same transitions in the samples. Capture wraps at the end and runs before master volume and device fades.

## On each system

| | |
| --- | --- |
| Linux | ALSA tries recovery and at most one reopen of the default output per play. PipeWire and PulseAudio also answer ALSA. Building needs its headers: `just needs` names the package |
| Windows | waveOut reports a missing driver or invalid device. It has no separate reset event |
| macOS | Audio Queue reports clock discontinuities and an invalid device |

A computer without a sound card gives `false` from `play`. Say so, and let the rest of your tool work.
