# The Blood version: paused on 2026-12-25

Blood 0.0.23 is missing too much of what Autoasset needs. The Rust version stays the product. Try again with a newer Blood.

## What the tests showed

| Part | Result |
|---|---|
| Search | Works with SQLite's own C code, not with Blood's `bsqlite`. On a 40,293-asset catalog made by the Rust version, 5 test queries gave the same row counts and first rows as another SQLite. The four search and grid queries that were timed took 0.2 to 2.2 ms on a busy computer. |
| BLAKE3 | Works. The same hashes as Rust for 4,000 of 4,000 files, at 1.5 to 1.9 GB/s per core for files of 100 kB and up. |
| FBX | Works with ufbx through a C shim. The same counts as Rust for 400 random files. |
| Window | Works, with a cost. 5,999 thumbnails scrolled in a real Windows window at 60 fps: median frame 16.7 ms, worst 27.9 ms over two runs of 600 frames. On Linux it only ran offscreen. |

The race against Rust was never run: there is no Blood scanner yet.

## Gaps in Blood 0.0.23

- **Dragging files out to other programs:** `ui` has no way to do it, and it's why Autoasset is a desktop app. Not tried: the system's own drag through C. `Window.host_handle` gives a handle, but whether it and the mouse press are enough is unknown.
- **MP3 and OGG:** no decoder found, and no sound output.
- **glTF and OBJ:** no readers found. Those and the thumbnail renderer would have to be ported.
- **The window on Linux:** no file dialogs, no screen reader and no sideways scrolling. It also needs wgpu-native v29, installed separately.
- **The window everywhere:** 256 uploaded pictures at once, so the grid uploads one picture per row of thumbnails. `Window.screenshot` returned false on Windows.
- **`bsqlite`:** no `UNINDEXED` columns, no `bm25()`, no correlated `EXISTS` in a select list, no `PRAGMA optimize`.
- **`zip`:** reads the whole archive into memory and copies every member. Reading the central directory ourselves is the plan; it isn't written.
- **TLS:** unaudited, so the AI descriptions couldn't move.
- **Windows builds:** Blood on Linux writes LLVM code (`--emit ir --target x86_64-pc-windows-msvc`), which clang and Microsoft's headers and libraries then finish. The window also needs `dcomp`, `d3d12`, `dxgi`, `dwrite`, `dwmapi` and `uiautomationcore`.

## What is built

- `sqlite.blood`, `c/sqlite3.*`: SQLite 3.55.0 and a small wrapper. Used in the search test.
- `c/ufbx.*`, `c/fbx.c`: ufbx 0.25.0 and the shim. It only counts; it doesn't hand over geometry yet.
- `classify.blood`, `license.blood`: ported from Rust, and the ported tests pass.
- `ids.blood`: ported, compiles, **not tested against Rust's IDs**. Blood's `std.text.lower` turns `İ` into `i`, where Rust gives `i` and a combining dot, so a name with that letter would get another pack ID. Greek final sigma wasn't checked.
- `main.blood`: empty. The program that tested SQLite and ufbx is in the commit before this file.
- `tries/grid.blood.txt`: the window test. It needs `ui` and `image` as dependencies.

## Next step

1. Check the gaps above against the new Blood, dragging files out first, since that decides whether the window can move at all.
2. Test `ids.blood` against Rust's IDs, then port `packs.rs` and `group.rs`, then the folder walk, the ZIP list and the indexer.
3. Scan the same folders with both and compare the catalogs, then run the race.
