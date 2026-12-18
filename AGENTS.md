# Autoasset: notes for agents

Autoasset is a local catalog of game assets someone already owns. This repository holds the Rust core (indexer, catalog, thumbnails, CLI, MCP server, HTTP API) and the desktop app.

## Layout

- `crates/autoasset-core`: everything that reads files and the catalog. No network.
- `crates/autoasset-render`: CPU renderer and inspector for glTF/GLB, OBJ and FBX. No GPU, no window.
- `crates/autoasset`: the `autoasset` binary (CLI, `serve`, `mcp`, `ai`).
- `crates/autoasset-app`: the desktop app (GPUI 0.3 with GPUI Kit). It reads the catalog in-process through `library::Library`; a remote library will implement the same trait over HTTP.
- `bench/`: the benchmark script and its query list. Output goes to `bench/out/` (ignored).
- `docs/decisions.md`: what was decided and why. Add to it when you settle something.

## Rules

- **Library folders are read-only.** Autoasset and every test only read them. Never write, move or extract anything inside a library folder, and never point `materialize` at one, even to test the refusal: test that against a throwaway library in a temp folder.
- Catalogs, thumbnails and benchmark output live under `~/.local/share/autoasset`, `$AUTOASSET_HOME`, a temp folder or `bench/out/`.
- Heavy runs (scans of big folders, thumbnails, benchmarks) go under `nice -n 19` with `-j 8` at most, and the benchmark runs inside a `systemd-run` memory cap. `bench/run.sh` does both.
- Only `autoasset-app` opens a window. Everything else is headless, and thumbnails render on the CPU.
- The core path needs no account, key or network. Only `autoasset ai` talks to a provider, with the user's own key.
- Commit locally. Don't create remotes or push unless asked.

## Checks

```sh
cargo fmt --all
cargo clippy --workspace --release -j 8
cargo test --workspace --release -j 8
```
