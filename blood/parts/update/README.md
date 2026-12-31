# auto.update

Looks for a new version of your tool, downloads it when the person says so, and puts it in place.

```blood
namespace newer
// Says for ten seconds whether there is a newer version.
pub fn main() -> u8 {
    provide { std.sys.Host, auto.update.Transfer } {
        let u = auto.update.open()
        if u.installed == "" { std.sys.Stdio.eprintln("This copy wasn't installed, so it doesn't look."); return 0 }
        for _ in 0..100u64 {
            u.tick(std.perf.now_ns())
            if u.status is .Available { std.sys.Stdio.eprintln("Version ${u.version} is out: ${u.notes}"); return 0 }
            std.sys.Clock.sleep(std.time.millis(100))
        }
        std.sys.Stdio.eprintln("${u.installed} is the newest.")
        0
    }
}
```

`just try newer` builds it and runs it. It only looks once your tool is packaged: see [packaging](../../docs/packaging.md).

In your package: `Dep { name: "auto.update", allow_ffi: true }`

## In a window

1. Call `auto.update.open()` once, when the window opens.
2. Call `u.tick(std.perf.now_ns())` each time round, also when nothing happens. It asks for news when the tool opens and then once an hour.
3. Show what `u.status` says:

| `u.status` | What to show |
| --- | --- |
| `.None` | Nothing |
| `.Available` | `u.version` and `u.notes`, with a button that calls `u.download()` |
| `.Downloading` | `u.progress`, 0 to 100, and a way to stop: `u.cancel()` |
| `.Ready` | A button to restart now |
| `.Failed` | That it didn't work, and the button to try again |

4. When they restart, save their work and call `u.apply(bookmark,true)`. When it says `true`, end the program: the new one opens by itself. With
   `false` in place of `true` it's put in place and doesn't open, for someone who is closing the window anyway.
5. The new one finds your `bookmark` in the environment as `AUTO_REOPEN`. Use a short text that says where they were, such as `project/42 frame 120`. Nothing
   secret, 4,096 bytes at most.

## Good to know

- Nothing is downloaded before `download()`, and a failed look stays quiet.
- The download must have the size and the SHA-512 that the release says. It's checked again just before it's put in place.
- The file with that number comes over HTTPS from your releases on GitHub. The files themselves carry no signature of yours, so whoever can publish
  a release can publish an update.
- One release file can be 2 GB at most.

## On each system

| | What it replaces | What it needs |
| --- | --- | --- |
| Linux | The AppImage, in one step | A folder it may write to. `libcurl` and OpenSSL 3, which nearly every desktop has. libcurl is only opened when there is something to ask |
| Windows | It runs the new setup, which waits for your program to end | Nothing |
| macOS | The app, in one step, after a look at its seal | The app in a folder it may write to, not in the disk image |
