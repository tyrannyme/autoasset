# The window

The program `autoasset`: without a command it opens the window, with one it does that and ends. It calls the core directly. [person.md](person.md) lists everything a person can do in the window and where.

## Build and try it

```sh
window/build                                    # Linux from Ubuntu 22.04 on: build/autoasset, with build/wgpu beside it. Apple silicon: with build/lib
WINDOWS_HOST=host WINDOWS_DIR=folder window/windows   # Windows: build/autoasset.exe and wgpu_native.dll
build/autoasset [--home FOLDER] [--mute]        # the window
build/autoasset [--home FOLDER] search tree     # a command
tools/test autoasset.window
tools/whole kit.lock --archives FOLDER          # before a copy is handed to anyone: the parts are as they came
```

## The catalog

The window and every command use the same folder: `--home`, else `$AUTOASSET_HOME`, else `FOLDER` of [home.blood](../home.blood) in the usual data folder. That is the folder of 0.1.1, `autoasset`, so **a try always gets `--home` or `$AUTOASSET_HOME`**: without one it opens the real catalog. The steps of a release are in [RELEASE.md](../RELEASE.md).

The first opening of a catalog of 0.1.1, by the window or a command, first makes a copy: `before-VERSION` beside it, named after the version that made it, with the catalog and the lists. Only then is the catalog changed, and if anything goes wrong it is as it was. The small pictures aren't in the copy, 0.1.1 can make them again. `tests/older.py OLD NEW` tries that with a real 0.1.1: the copy row for row, six programs at once, 60 kills, a full disk, a folder that can't be written and a damaged file. 0.1.1 opens both the copy and the changed catalog.

`first-opening.log` beside the catalog says when each step of that began, in milliseconds, without names of the person's files. A disk can stop for seconds in any of its flushes. The catalog opens beside the window, so meanwhile the window takes words for the search, says “Your disk is busy” after 2 s, and closes at once. An opening that was cut short begins again at the next start. `tests/hands/slow` tries that with a flush held for 7 s.

On Windows, with an ordinary SATA SSD and three other programs writing as fast as they can, one opening took 25 s and another was not done after 40 s; alone it takes 0.04 s. The log puts all of it into the steps that flush: the copy (8 and 12 s), the new tables (3 and 9 s), closing the catalog (8 and 10 s) and opening the small pictures (6 s and more). Everything between them took a few milliseconds. A flush waits there until what others wrote is on the disk too.

A second start with the same catalog brings the open window to the front and ends, because two windows would each write the lists. Another catalog gets a window of its own.

## Updates

`auto.update` looks for a new version when the window opens and every hour, only in an installed program. The title bar says so, a dialog tells what is new, and nothing is fetched or replaced until the person says it. The new one comes back where the old one was. On Linux nothing that would run on closing can be relied on then. So the window waits for copies, scans, changes of folders and questions that are open, writes the lists, the settings and what can be undone, hears that they are on the disk, and only then closes and hands over (`may_go` and `renews` in newer.blood). When something can’t be written, it stays and says so. `tests/hands/halfway` asks for the restart in the middle of a copy. When it can't be put in place, the old one opens again and says that. All of that was tried on Linux and Windows with two made-up versions, also with a spoiled download. On Windows also with a setup that failed because another program held a file: the old version came back at the same search and said so, and “Try again” brought the new one. People with 0.1.1 have no updater and install this one by hand.

## On Windows

It is a program with a window, so no black console comes with it. Called with a command it prints into the terminal it was called from. A terminal doesn't wait for such a program, so the installer puts `autoasset.com` beside it, which waits and returns the exit code. MCP works through both.

`tests/hands/` holds the runs with a real mouse and keyboard, on a desktop nobody sees:

```sh
python3 tests/window_library.py /tmp/library                                       # with --moving for the walk `moves`
EMPTY=1 tools/hidden tests/hands/try tests/hands/walk /tmp/library /tmp/pictures     # from an empty library
tools/hidden tests/hands/try tests/hands/lists /tmp/library /tmp/pictures            # all others
```

`tools/walk tests/walk.json` opens everything in every place of `tests/walk.json`, leaves it every way and compares, without a desktop. `--escape` tries only the way out, and `--part 1/8` does an eighth.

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

- **Memory on Windows.** The window starts with more than the old one, 170 MB instead of 132 MB. The first model adds about 180 MB, and closing it gives nothing back.
- **The start, by about 40 ms** on Linux and 10 to 60 ms on Windows.
- **Scrolling on Windows** takes two to three times the processor time. Both stay smooth.
- **The first model on Windows** comes later than the ones after it. The window goes on meanwhile.

On a real library of 210,468 things in 1,615 packs, the window stands after 250 to 390 ms and takes 78 MB. Results come 20 to 45 ms after a letter, scrolling gives 57 to 60 pictures a second, and it uses 113 MB after that. At rest it draws nothing. On a computer that was fully busy, the start took up to 1 s and the first letter 0.7 s.

## The numbers agree

`build/autoasset --home FOLDER --check 0/1` opens no window. It hangs every pack and twelve searches with the window's own code, and compares the number on the tile, the total, what hangs on the wall and each kind in the panel. On the real library: 1,615 packs, no differences. `--check 1/4` does a quarter, so four can run at once.

## Forgotten floors

`--floors 0/1` lists the models with a floor their maker left behind, and `--pictures FOLDER` writes their small pictures as they become. On the real library that is 69 of 18,099 models, all in one pack, and each became what its name says. Pictures from before are made new while nobody does anything: from 8 s after the start, and after 5 s of quiet. A scan, a copy or a search stops it, and it goes on later.

## Tried by hand

- **Linux, real mouse and keyboard:** adding a folder in the computer's dialog and by dropping it, reading and stopping, searching, opening, playing sounds, copying one thing and several, dragging three things out into a file manager, lists, comparing two packs, and a window of 720 × 480.
- **When something is wrong:** the library's folder gone and back, a broken model, a copy of 17,000 files stopped and undone, other files with the same names in the project, a folder taken out, undone and redone.
- **Windows, on a hidden desktop or by a script without a window:** starting, searching, scrolling, adding and reading a folder, drawing a model, copying, undo and redo.
- **Someone who had never seen it** was given the program without a word of explanation. They found and copied a barrel and a wood sound, and took the barrel back. What they stumbled over is fixed.

The Windows table is from before parts 0.1.26. With parts 0.1.37 and one graphics device for the window and the 3D part, on the same computer with a small library: the window stands after 229 to 236 ms, with 170 MB of its own at the start and 342 to 360 MB with a model open. Left alone it uses no processor time.

**Installed on Windows** by the setup of a made-up version: `autoasset` prints, waits and returns its code in PowerShell and cmd, through pipes and into files. Without a command it returns after 21 ms and the window opens. MCP works through `.com` and `.exe`. `autoasset.exe`, typed in full in a terminal, prints nothing there. Removing it leaves no file, no registry key and nothing in the PATH, and the catalog stays.

**On Apple silicon** (M4, macOS 27.3) all tests pass, and searching, a model, playing without sound, copying and taking back work, in a real window too. Commands and MCP work. So do a catalog of 0.1.1 and an update, also with a spoiled download and one that couldn't be put in place. Not tried there: Finder and sound aloud.

Not tried anywhere: dragging out of the window on Windows with a mouse, and playing sound aloud. Until 31 December 2026 dragging out could not work there: Windows refuses a path with a `/` in it, and the copies were handed over with some. Now the paths are as Windows writes them, checked there with the window's own code but without a drag.
