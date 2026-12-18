# Contributing

Bug reports and pull requests are welcome. Autoasset catalogs game assets that people already own, on their own machine. Changes that fit:

- reading more formats, archives and license files;
- better pack detection, grouping and naming on real libraries;
- faster scans and queries, or less memory;
- the desktop app, the CLI, the MCP server and the HTTP API.

Out of scope: downloading, buying or hosting assets, accounts, telemetry, and anything that writes inside a library folder. Autoasset only ever reads the folders it catalogs.

For a bigger change, open an issue first so we can agree on the shape before you build it. `docs/decisions.md` records what was decided and why; check it before reopening something settled.

## Setup

You need Rust 1.100 or newer. SQLite is bundled. The `ai` command's TLS library builds `aws-lc-sys`, which needs a C compiler and CMake.

On Linux the desktop app also needs these development packages (names from Debian and Ubuntu; Fedora's end in `-devel`): `libasound2-dev libfontconfig-dev libfreetype-dev libvulkan-dev libwayland-dev libx11-xcb-dev libxkbcommon-dev libxkbcommon-x11-dev`. Build with `--no-default-features` for a silent app without ALSA.

```sh
git clone https://github.com/tyrannyme/autoasset.git
cd autoasset
cargo build --release
```

Point Autoasset at a test catalog with `AUTOASSET_HOME`, so your own catalog stays untouched:

```sh
AUTOASSET_HOME=bench/out/home target/release/autoasset add ~/SomeAssets
AUTOASSET_HOME=bench/out/home target/release/autoasset scan
AUTOASSET_HOME=bench/out/home target/release/autoasset-app
```

`bench/out/` is ignored by git. `bench/run.sh` clears it before each run.

## Checks

CI runs these, and a pull request needs them to pass:

```sh
cargo fmt --all --check
cargo clippy --workspace --all-targets --locked -- -D warnings
cargo test --workspace --locked
```

Tests never touch a real library: anything that scans or copies builds a throwaway library in a temp folder.

Two slower checks are optional:

- `bench/run.sh <folder>` measures a first scan, thumbnails, rescans and query times on a real library, at the lowest CPU priority inside an 8 GiB memory cap. Run it when a change could affect speed, and put the before and after numbers in the pull request.
- `cargo test -p autoasset-app -- --ignored preview_png` renders models from a catalog to PNGs with the GPU preview, without opening a window. It needs `AUTOASSET_HOME`, `PREVIEW_ASSETS` (comma-separated asset IDs) and `PREVIEW_OUT` (a folder).

## Pull requests

- Keep each pull request to one change, and say what it does and why.
- Add or update tests for behaviour you change.
- If you settle a design question, add it to `docs/decisions.md`.
- For app changes, include a screenshot.

To report a vulnerability, follow [SECURITY.md](SECURITY.md) instead of opening an issue.
