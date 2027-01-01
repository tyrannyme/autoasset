# Contributing

Bug reports and pull requests are welcome. Autoasset catalogs game assets that people already own, on their own machine. Changes that fit:

- reading more formats, archives and license files;
- better pack detection, grouping and naming on real libraries;
- faster scans and queries, or less memory;
- the desktop app, the CLI, the MCP server and the HTTP API.

Out of scope: downloading, buying or hosting assets, accounts, telemetry, and anything that writes inside a library folder. Autoasset only ever reads the folders it catalogs.

For a bigger change, open an issue first so we can agree on the shape before you build it. `docs/decisions.md` records what was decided and why; check it before reopening something settled.

## Setup

Autoasset is written in [Blood](https://blood-lang.org), in `blood/`. Build it on Linux (x86-64) or on a Mac with Apple silicon. The Windows program is built from Linux too, as [the window's notes](blood/window/STATUS.md#build-and-try-it) say.

```sh
git clone https://github.com/tyrannyme/autoasset.git
cd autoasset
.github/install-blood.sh              # the version of Blood it is built with
cd blood
tools/needs; tools/needs --release    # name what is missing, and how to install it
window/build                          # makes build/autoasset
```

Give it a test catalog with `--home`, so your own stays untouched. A library of made-up packs is enough to try most things. Making one needs Python 3 with Pillow.

```sh
python3 tests/window_library.py /tmp/library
build/autoasset --home /tmp/catalog add /tmp/library
build/autoasset --home /tmp/catalog scan
build/autoasset --home /tmp/catalog   # opens the window
```

| Folder | What is in it |
|---|---|
| `blood/` | the catalog, the commands, the MCP server and the HTTP API |
| `blood/window/` | the desktop app. [person.md](blood/window/person.md) lists what a person can do in it, and where |
| `blood/parts/`, `blood/tools/`, `blood/patches/` | copies from Auto parts. Don't change them here: `tools/whole` finds any difference. If a part needs a change, open an issue |
| `crates/` | the Rust program, 0.1.1. New work goes into `blood/`, and the Rust code stays to compare with |

## Checks

Run these in `blood/` before you open a pull request. CI doesn't run them on pull requests yet.

```sh
tools/test autoasset autoasset.window
window/build
python3 ../tests/catalog_paths.py build/autoasset
python3 tests/project_copy.py build/autoasset
python3 tests/walk.py build/autoasset
```

Tests never touch a real library: anything that scans or copies builds a throwaway library in a temp folder. More checks, by topic, are in [blood/STATUS.md](blood/STATUS.md).

CI still checks the Rust code. If you change something in `crates/`, run `cargo fmt --all --check`, `cargo clippy --workspace --all-targets --locked -- -D warnings` and `cargo test --workspace --locked`. That needs Rust 1.100 or newer, and on Linux the packages that [ci.yml](.github/workflows/ci.yml) installs.

## Pull requests

- Keep each pull request to one change, and say what it does and why.
- Add or update tests for behaviour you change.
- If you settle a design question, add it to `docs/decisions.md`.
- For app changes, include a screenshot.

To report a vulnerability, follow [SECURITY.md](SECURITY.md) instead of opening an issue.
