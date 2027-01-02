# auto.desktop

What a window needs from the system around it: files dropped in and dragged out, open and save dialogs, the clipboard, the window's own buttons, and
one window for each app.

```blood
namespace drop
// A window that says which file you dropped on it.
enum Msg { None }
struct State { says: str = "Drop a file here" }
fn draw(s: State, mut v: ui.View<Msg>) { v.col("all",ui.Box { h: .Fill, align: .Center, justify: .Center }) { mut v => v.text("says",s.says,ui.StyleId.none()) } }
fn on(mut s: State, move m: Msg, move c: ui.Cmds<Msg>) -> ui.Cmds<Msg> { let _ = s; let _ = m; move c }
pub fn main() -> u8 {
    provide { std.sys.Host, ui.WindowHost, auto.desktop.Desktop } {
        let sh = ui.Window.open(480.0,240.0,"Drop",.Dark,.Standard {})
        if !sh.is_open() { return 1 }
        defer sh.close()
        let w = ui.Scene.open<Msg>(64,480.0,240.0); let s = State {}
        let events = Vec.filled(64,ui.engine.HostEvent { kind: 0, mods: 0, a: 0, b: 0, t_ns: 0 }); let bytes = Vec.filled(8192,0u8)
        while sh.poll_inputs_with(16,mut events,mut w,mut s,ui.OutlineText {},draw,on) {
            if auto.desktop.receive(sh,mut bytes) is .Some(path) { s.says = path; w.invalidate() }
            let k = w.step_host_with(s,mut sh,draw); let _ = sh.present(mut w,k,false)
        }
        0
    }
}
```

`just try drop` builds it and runs it.

In your package: `Dep { name: "auto.desktop", allow_ffi: true }`

A tool made with [`auto.look`](../look) already has the window buttons, the clipboard and trackpad gestures. It uses the rest as shown below.

## Files

In a window made with `auto.look`, `w.files()` does all of this for you: see [Your files](../../docs/autobody/files.md#in-a-tool). Without it:

- **Dropped on the window:** ask `receive` each time round. You get one path, the first when there were several.
  In the same loop, `file_over(sh)` tells you when to show a drop hint. It clears on leave or release and never takes the path.
  To take the whole group, call `receive_many(sh)` instead. It returns an empty list or one complete list of local paths in source order.
  Check every path before changing the document. Make the group one undo step.
  Up to eight drops wait per window. A ninth never displaces an earlier one. A list can use 256,000 bytes including separators
  (on Linux this also bounds the encoded URI list). While hovering, `files_over(sh)` gives the count. Show a generic hint while the count is still zero.
- **Dragged out:** `send` with one path, or `send_many`, while the button is down. Other programs get copies.
- **Window scripts** use the same `choose`, `choose_folder`, `poll`, `receive` and `receive_many` calls. In a scripted [auto.look](../look) window the [file step](../../docs/start.md) supplies the answer without opening a system dialog. Use one scripted window per UI thread. Consume each drop before the next one. The step simulates release only, with no hover.
- **Open and save:** `choose(false,"")` opens a file, `choose(true,"Name.txt")` saves one, `choose_folder()` picks a folder. Then ask `poll` each time round until
  it says `.Path`, `.Cancelled` or `.Failed`. Open it once your window is there, or the window can take the keyboard from it.

- **Show in folder:** `show_in_folder(path)` opens the file manager with that one file marked. False means that nothing here can: say the path instead.
- **To the trash, and back:** `trash(paths)` moves files and folders to the person's own trash, all of them or none. `put_back(t)` takes them out again, each to its old place.

```blood
namespace bin
// Moves the files you name to the trash, and straight back.
pub fn main() -> u8 {
    provide { std.sys.Host, auto.desktop.Desktop } {
        let .Some(t) = auto.desktop.trash(std.os.args()) else { std.sys.Stdio.eprintln("Nothing was moved. There may be no trash on that disk."); return 1 }
        let line = t.written()         // keep this with your own undo: it works another day too
        let .Some(again) = auto.desktop.trashed(line) else { return 1 }
        if auto.desktop.put_back(again) { 0 } else { std.sys.Stdio.eprintln(auto.desktop.not_back()); 1 }
    }
}
```

  Nothing is ever deleted for good. On a disk or a network folder without a trash you get `.None` and everything stays. Tell the person then, and leave the files where they are.
  The way back can fail on any day: the trash was emptied, or the system guards it, as a Mac may. `not_back()` says which. Where Undo has to work, keep a copy of your own.
  Give whole paths, and name a folder without the files in it. Both calls take their time with many files: a song's ten are fine on the window's thread.
  In tests set `AUTO_TRASH_FOLDER` to a folder of your own, which then stands in for the trash. A window script without it moves nothing, and prints `@shown PATH` instead of opening a folder.

## Copying several formats

At the copy gesture save `let stamp = auto.desktop.copy_stamp(sh)`. After rendering, on the window thread,
call `auto.desktop.copy_forms(sh,stamp,text,svg,png)`. Give it plain text and optionally SVG source and PNG bytes.
Each form can use up to 4 MiB, subject to the X server's request limit. The paste target chooses its preferred format.
A zero stamp or a later clipboard change makes the call return false. Leave the newer copy alone.
For ordinary immediate text, keep using `copy`.

On Wayland poll the window before delivering a result. Changes are observed through selection events and a background window refuses a copy.
On X11 the guard needs XFixes and `libxcb-xfixes.so.0`. The Mac and Linux checks and the write are separate operations, so a simultaneous copy can still race.

## One window for each app

Someone opens a second file. The window that is already open should take it.

```blood
match auto.desktop.launch("org.example.viewer",file) {     // before you open a window. "" when there is no file
    .Primary => ()                                         // you are the first: go on and open the window
    .Delivered => return 0                                 // the open window has it
    .Failed => return 1                                    // say so. Don't open a second window on the same files
}
```

- In the first window ask `next_open` each time round, with room for 65,536 bytes. For each file it gives, call `raise` and open it.
- The name has letters, digits, `.`, `-` and `_`, 64 at most. Two windows share a name only when they share their files.
- On Linux a second start finds the open window from every program, on Wayland and X11, when it has the same home and the same `XDG_DATA_HOME`. With `AUTO_TRIAL=1` it finds only other trials.
- Give a whole path, from the root. The other window has another folder to start from.
- `raise` asks for the front. A system may say no and only light up the taskbar. `focused` says what came of it.

## The window

`Desktop.window(sh.host_handle(),n)`: 1 moves it with the mouse, 2 resizes it from the corner at the bottom right, 3 minimizes, 4 maximizes and back, 6 is full
screen, 10 to 17 resize from left, right, top, bottom and the four corners. 20 asks whether it is maximized. `Desktop.still()` isn't 0 when the person asked their
computer for less motion.

## Workers and the command line

Pass only the window's `host_handle()` to a worker. Provide the shareable `auto.desktop.Wake` there and call
`auto.desktop.wake(host)` after putting data in your channel. Join workers before closing the window.

Provide `auto.desktop.Launcher` before opening a window. Call `auto.desktop.hand_on(path)` with the absolute path to a
companion command to pass on the arguments, streams, working folder and exit status. It returns −1 only on failure.
`join_terminal()` attaches a Windows GUI app to the calling console, keeping redirected streams. For diagnostics
`Launcher.keeps(path,line)` redirects unattended stderr to an append log and `Launcher.says(title,message)` shows a
Windows message or writes to stderr elsewhere. These two take UTF-8 bytes.

## Local dates

`auto.desktop.day_of(ms)` takes Unix milliseconds as an i64. Subtract the result for a file from the result for now. Zero means today and one means yesterday, even when the clocks changed between the two dates. It uses the computer’s time zone at each instant and falls back to UTC for dates outside the system calendar.

## On each system

| | |
| --- | --- |
| Linux | Wayland and X11. Dialogs come from the desktop's portal, so they need `xdg-desktop-portal`. A drag and the keys' release need [our changes to Blood](../../patches/README.md), which `tools/build` makes |
| Windows | A second start may only flash the taskbar, as Windows decides who comes to the front |
| macOS | ⌘ takes the place of Ctrl, and the three buttons at the left are the system's own |

The wheel and the trackpad arrive the same everywhere: sideways and up or down in one event, and a pinch as a wheel with Ctrl, or ⌘ on a Mac.
