# Autoasset: notes for agents

Autoasset is a local catalog of game assets someone already owns. It is one program, `autoasset`, written in [Blood](https://blood-lang.org) in `blood/`: without a command it opens the window, with one it is the command line, the MCP server or the HTTP API.

## Layout

- `blood/*.blood`: the core. It reads folders and ZIPs, keeps the catalog in SQLite, searches, copies into projects and draws thumbnails on the CPU. `cli.blood`, `mcp.blood` and `server.blood` are the ways in.
- `blood/window/`: the desktop app, which calls the core directly. `person.md` lists everything a person can do in it, and where.
- `blood/parts/`, `blood/tools/`, `blood/patches/`: copies from Auto parts, the kit. Don't change them here, see below. `blood/kit.lock` says which version they are.
- `blood/c/`: SQLite, BLAKE3 and small helpers in C. `blood/device/`: the graphics library for Windows.
- `blood/tests/`: checks that run the built program. `blood/tests/hands/` uses a real mouse and keyboard on a desktop nobody sees.
- `blood/STATUS.md`, `blood/window/STATUS.md`: how each part works, what was measured, and every check by topic. `blood/RELEASE.md`: how a release is made.
- `crates/`: the same catalog in Rust, to compare with. Several checks in `blood/tests/` need it, and nothing that is released does.
- `bench/`: the benchmark script and its query list. Output goes to `bench/out/` (ignored).
- `site/`: the page at autoasset.tyranny.me. A push to `main` that changes it puts it online.
- `docs/decisions.md`: what was decided and why. Add to it when you settle something.

## NEVER work around the kit

**Never edit, patch, override, rewrite or rebuild any part of Auto Blood or Autobody inside an app. Not in the code, not in the build script, not in a test, not "just for now". There are no small exceptions.**

Something is missing, wrong, awkward or slow? **Stop. Ask for it.** Say what the person wants to do, what's missing, and the smallest example. Work on something else until it arrives.

- **A workaround is a bug, even when it works.** It breaks with the next kit, it hides the fault from everyone who could fix it, and three other apps hit the same wall.
- **"It was only one line" is not a reason.** One line is the easiest thing to ask for.
- **Asking is not a delay or a failure. Hiding a workaround is.** Found one, yours or anyone's? Report it and take it out.
- **Only the app's own work belongs to the app:** what no other tool could ever want.

`tools/whole` checks this. A copy that fails it isn't handed to anyone.

## Rules

- **Library folders are read-only.** Autoasset and every test only read them. Never write, move or extract anything inside a library folder, and never point `materialize` at one, even to test the refusal: test that against a throwaway library in a temp folder.
- Catalogs, thumbnails and benchmark output live under `~/.local/share/autoasset`, `$AUTOASSET_HOME`, a temp folder or `bench/out/`.
- Heavy runs (scans of big folders, thumbnails, benchmarks) go under `nice -n 19` with `-j 8` at most, and the benchmark runs inside a `systemd-run` memory cap. `bench/run.sh` does both.
- Only `autoasset` without a command opens a window. Every command is headless, and thumbnails render on the CPU.
- Every try gets its own catalog with `--home FOLDER` or `$AUTOASSET_HOME`. Without one the program opens the person's real one.
- The core path needs no account, key or network. Only `autoasset ai` talks to a provider, with the user's own key.
- Commit locally. Don't create remotes or push unless asked.

## Checks

[CONTRIBUTING.md](CONTRIBUTING.md#setup) says how to install Blood. In `blood/`:

```sh
tools/needs                                     # what is missing on this computer
nice -n 19 tools/test autoasset autoasset.window
BLOOD_JOBS=8 nice -n 19 window/build            # makes build/autoasset
python3 ../tests/catalog_paths.py build/autoasset
python3 tests/project_copy.py build/autoasset
python3 tests/walk.py build/autoasset
tools/whole kit.lock --archives FOLDER          # the kit is as it came. FOLDER holds the archive that kit.lock names
```

Pick more by what you changed from [blood/STATUS.md](blood/STATUS.md#reproduce-the-comparison). After a change in `crates/`:

```sh
cargo fmt --all --check
cargo clippy --workspace --all-targets --locked -j 8 -- -D warnings
cargo test --workspace --locked -j 8
```
