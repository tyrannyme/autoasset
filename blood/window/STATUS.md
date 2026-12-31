# The window

One program, `autoasset-window`, that calls the core directly. [person.md](person.md) lists everything a person can do in it and where. Rust 0.1.1 remains the product.

## Build and try it

```sh
window/build                                    # Linux: build/autoasset-window, with build/wgpu beside it
WINDOWS=host WINDOWS_DIR=C:/folder window/windows   # Windows: build/autoasset-window.exe and wgpu_native.dll
build/autoasset-window --home FOLDER [--mute]
tools/test autoasset.window
```

Without `--home` it uses `$AUTOASSET_HOME`, then `autoasset-blood` in the usual data folder. That is never the catalog of 0.1.1.

`tests/hands/` holds the runs with a real mouse and keyboard, on a desktop nobody sees:

```sh
python3 tests/window_library.py /tmp/library
tools/hidden tests/hands/try tests/hands/walk /tmp/library /tmp/pictures
```

`tests/hands/measure.py` and `tests/hands/windows.py` measure it, or any other program, the same way.

## Compared with the window of 0.1.1

A made-up library of 40,189 things in about 400 packs, 31 December 2026. **Bold** is the better one.

| Linux, integrated AMD graphics | Blood | 0.1.1 |
| --- | --- | --- |
| First picture after the start | 230 ms | **190 ms** |
| Everything in place | 263 ms | **247 ms** |
| Memory at the start | **60 to 80 MB** | 90 to 110 MB |
| Memory after a search and scrolling | **103 MB** | 173 MB |
| Results | **16 to 45 ms after each letter** | 90 to 100 ms after Enter |
| Pictures a second while scrolling | 59 to 60 | 59 to 60 |
| Reading the library | **5.5 s** | 14.7 s |

| Windows, GTX 1050 Ti | Blood | 0.1.1 |
| --- | --- | --- |
| Window after the start | 243 to 297 ms | **230 to 236 ms** |
| Everything in place | **319 to 390 ms** | 356 to 577 ms |
| Private memory at the start | 248 MB | **132 MB** |
| Private memory after a search and scrolling | 307 to 316 MB | **147 MB** |
| Private memory after the first model | 533 to 547 MB | not measured |
| Results | **46 to 62 ms after each letter** | 92 ms after Enter |
| Processor time for 100 clicks of the wheel | 360 to 750 ms | **200 to 280 ms** |
| First model of a run | 0.4 to 0.5 s (small library, newest build) | not measured |

What it loses:

- **Memory on Windows.** An empty library already takes 221 MB, probably most of it the drawing library and its device. The first model opens a second device: 235 MB more in the first measurement, 340 MB in the newest. Closing the model gives nothing back. The cause has not been looked for.
- **The start, by about 40 ms** on Linux and 10 to 60 ms on Windows.
- **Scrolling on Windows** takes two to three times the processor time. Both stay smooth.
- **The first model on Windows** comes later than the ones after it. The window goes on meanwhile.

On a real library of 210,468 things in 1,615 packs, the window stands after 250 to 390 ms and takes 78 MB. Results come 20 to 45 ms after a letter, scrolling gives 57 to 60 pictures a second, and it uses 113 MB after that. At rest it draws nothing. On a computer that was fully busy, the start took up to 1 s and the first letter 0.7 s.

## The numbers agree

`build/autoasset-window --home FOLDER --check 0/1` opens no window. It hangs every pack and twelve searches with the window's own code, and compares the number on the tile, the total, what hangs on the wall and each kind in the panel. On the real library: 1,615 packs, no differences. `--check 1/4` does a quarter, so four can run at once.

## Forgotten floors

`--floors 0/1` lists the models with a floor their maker left behind, and `--pictures FOLDER` writes their small pictures as they become. On the real library that is 69 of 18,099 models, all in one pack, and each became what its name says. Pictures from before are made new while nobody does anything: from 8 s after the start, and after 5 s of quiet. A scan, a copy or a search stops it, and it goes on later.

## Tried by hand

- **Linux, real mouse and keyboard:** adding a folder in the computer's dialog and by dropping it, reading and stopping, searching, opening, playing sounds, copying one thing and several, dragging three things out into a file manager, lists, comparing two packs, and a window of 720 × 480.
- **When something is wrong:** the library's folder gone and back, a broken model, a copy of 17,000 files stopped and undone, other files with the same names in the project, a folder taken out, undone and redone.
- **Windows, on a hidden desktop or by a script without a window:** starting, searching, scrolling, adding and reading a folder, drawing a model, copying, undo and redo.
- **Someone who had never seen it** was given the program without a word of explanation. They found and copied a barrel and a wood sound, and took the barrel back. What they stumbled over is fixed.

The Windows table is from before parts 0.1.26, the way back and the new counts. The build with all of it was tried on the same computer with a small library of 195 things: the window stands after 227 to 260 ms with 243 MB of its own, the first model takes 0.4 to 0.5 s, and after it the window holds 583 MB. Its counts agree there too.

Not tried: dragging out of the window on Windows, playing sound aloud, and macOS.
