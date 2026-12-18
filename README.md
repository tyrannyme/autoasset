# Autoasset

![Autoasset](.github/banner.png)

<p align="center">
  <a href="https://github.com/tyrannyme/autoasset/actions/workflows/ci.yml"><picture><source media="(prefers-color-scheme: dark)" srcset="https://shieldcn.dev/github/tyrannyme/autoasset/ci.svg?variant=outline&amp;size=sm&amp;font=geist&amp;animate=glow&amp;mode=dark"><img alt="CI status" src="https://shieldcn.dev/github/tyrannyme/autoasset/ci.svg?variant=outline&amp;size=sm&amp;font=geist&amp;animate=glow&amp;mode=light"></picture></a>
  <a href="LICENSE"><picture><source media="(prefers-color-scheme: dark)" srcset="https://shieldcn.dev/badge/license-MIT-71717A.svg?variant=secondary&amp;size=sm&amp;font=geist&amp;mode=dark"><img alt="MIT license" src="https://shieldcn.dev/badge/license-MIT-71717A.svg?variant=secondary&amp;size=sm&amp;font=geist&amp;mode=light"></picture></a>
  <a href="https://www.rust-lang.org/"><picture><source media="(prefers-color-scheme: dark)" srcset="https://shieldcn.dev/badge/Rust-2024-B7410E.svg?variant=secondary&amp;size=sm&amp;font=geist&amp;logo=rust&amp;mode=dark"><img alt="Rust 2024" src="https://shieldcn.dev/badge/Rust-2024-B7410E.svg?variant=secondary&amp;size=sm&amp;font=geist&amp;logo=rust&amp;mode=light"></picture></a>
  <a href="https://modelcontextprotocol.io/"><picture><source media="(prefers-color-scheme: dark)" srcset="https://shieldcn.dev/badge/MCP-server-71717A.svg?variant=secondary&amp;size=sm&amp;font=geist&amp;mode=dark"><img alt="MCP server" src="https://shieldcn.dev/badge/MCP-server-71717A.svg?variant=secondary&amp;size=sm&amp;font=geist&amp;mode=light"></picture></a>
</p>

<p align="center"><a href="https://autoasset.tyranny.me"><b>autoasset.tyranny.me</b></a></p>

Autoasset turns the game asset packs you already own into one catalog you can browse and search. That means Kenney, Quaternius, bundle and store downloads, and your own work, wherever they sit on disk.

It finds the packs in your folders and ZIPs and groups each pack's files into assets. It reads each pack's license, makes thumbnails for images, 3D models and sounds, and lets you search all of it in milliseconds. People use it through the desktop app. Agents use the same catalog through a CLI and an MCP server.

This repository holds all of it: the indexer and catalog, the desktop app, the CLI, the MCP server and an HTTP API.

## What it costs

Nothing, and it needs no account. Everything runs on your machine and nothing is uploaded. The only part that uses the network is the optional `autoasset ai` command, which writes descriptions and tags with your own Anthropic, OpenAI or OpenRouter key and is billed by that provider.

## Where it runs

Linux and Windows, and anywhere else Rust and GPUI build. The CLI, MCP server and HTTP API need no GPU and open no window; 3D thumbnails are drawn on the CPU. The desktop app needs a GPU with Vulkan (or Metal, or DirectX). The catalog lives in `~/.local/share/autoasset`, or `%LOCALAPPDATA%\autoasset` on Windows (`$AUTOASSET_HOME` overrides both).

## Install

Each tagged version publishes Linux and Windows builds of `autoasset` and `autoasset-app` on [Releases](https://github.com/tyrannyme/autoasset/releases). Or build from source:

```sh
git clone https://github.com/tyrannyme/autoasset.git
cd autoasset
cargo build --release              # binaries land in target/release/
```

On Linux, building the desktop app needs a few development packages; [CONTRIBUTING.md](CONTRIBUTING.md#setup) lists them.

## Quick start

```sh
cargo build --release
autoasset add ~/GameAssets            # add a folder; repeat for more
autoasset scan                        # index it and make thumbnails
autoasset overview                    # what you have, by kind, license and pack
autoasset packs "farm"                # packs about farming
autoasset search "stone wall" --kind image --license free
autoasset show <id>                   # one asset or pack, with every place it lives
autoasset materialize <id> ~/MyGame/assets --license
```

Output is JSON when piped and readable text in a terminal (`--json` and `--text` force one).

Then open the app with `autoasset-app`.

## The desktop app

The home screen is for finding things again: a Rediscover block of packs you haven't opened in a year, every kind of asset in its own column, what you added recently, and your shortlists. Search is the small box at the top.

- **Pack pages** show the pack's license, origin and readme, its assets in a grid you can filter, and a side panel for the selected asset.
- **Live 3D preview.** Drag to orbit and scroll to zoom any glTF, OBJ or FBX model, textures included.
- **Audition sounds without clicking.** Rest the pointer on a sound, or walk the grid with the arrow keys, and it plays.
- **Drag an asset out** into Godot, Unity, Blender or a file manager. It arrives as a real file with its textures, copied from the library, never moved.
- **Compare two packs** side by side before you pick one.
- **Shortlists per game.** Collect assets and packs, then copy them all into the game's project folder in one go.

## What it does

- **Finds packs from folder shape.** A ZIP and the folder it was extracted to are the same pack, shown once with both locations. Collections of packs are split into their packs.
- **Reads inside ZIPs without extracting them.**
- **Groups files into assets.** `tree.fbx`, `tree.glb` and `tree.obj` make one asset with three formats. So do `walk_01.png` to `walk_12.png`, and the same sprite in `1x` and `2x`.
- **Dedupes by content.** The same file in five places is one asset with five locations. Asset IDs come from content, so they're the same on every machine and survive renames.
- **Knows licenses.** It reads each pack's license and readme files (CC0, CC-BY, OFL, MIT, store EULAs and others), and its origin links. A collection's license applies to its packs.
- **Measures assets**: image size, triangle and material counts, audio length.
- **Makes thumbnails**: images, glTF/GLB, OBJ and FBX models, and audio waveforms.
- **Hides engine leftovers** such as Unity `.meta` and Godot `.import` files.
- **Rescans incrementally.** Only new and changed files are read, and an interrupted scan picks up where it stopped.
- **Materializes**: copies an asset into your project with the files it needs: `.mtl` and textures for OBJ, `.bin` and images for glTF, textures for FBX.
- **Keeps AI notes in their own layer.** Descriptions, tags and license calls from an AI or from you are stored as notes saying who wrote them. You can edit and revert them, and scanned data is never overwritten.

Not read yet: `.unitypackage`, RAR, 7z and ZIPs inside ZIPs (listed, not opened), and Blender meshes (no thumbnails for `.blend`).

## For agents

`autoasset mcp` runs an MCP server on stdin/stdout with five tools:

| Tool | What it does |
|---|---|
| `library` | Packs matching a question ("cozy farming game"), or an overview of the whole library. Start here. |
| `search` | Assets, filtered by kind, pack, license, format, size, triangles or length. |
| `get` | One asset or pack in full, with its thumbnail as an image. |
| `annotate` | Write a description, tags or a license call, saved as an AI note. |
| `materialize` | Copy an asset and its dependencies into a folder. |

Example client config:

```json
{ "mcpServers": { "autoasset": { "command": "autoasset", "args": ["mcp"] } } }
```

The CLI does the same with JSON output, for agents that prefer shell commands.

## AI descriptions

```sh
export ANTHROPIC_API_KEY=...          # or OPENAI_API_KEY / OPENROUTER_API_KEY with --provider
autoasset ai --dry-run                # show what would be sent
autoasset ai --limit 50               # describe the 50 biggest undescribed packs
autoasset ai --scope assets --pack <id>
```

Packs come first. Each request sends a contact sheet of the pack's thumbnails, its file counts, its license text and its readme excerpt. Nothing else leaves your machine. Packs use a large model and assets a small one by default: Claude Opus 5.5 and Haiku 5.5 (Anthropic, or through OpenRouter), or GPT-6.3 Astra and GPT-6 Luna (OpenAI). Pass `--model` to choose another. Describing every pack of a 1,600-pack library costs about $40 with Opus; every asset of 190k, about $90 with Haiku. You can also have your own agent write descriptions through the MCP `annotate` tool, which costs nothing extra.

## HTTP API

`autoasset serve` listens on `127.0.0.1:7878`, keeps the catalog current (rescans every 30 minutes, or on `POST /v1/scan`) and serves:

| Route | |
|---|---|
| `GET /v1/overview` | Counts by kind and license, biggest and newest packs, scan and thumbnail status. |
| `GET /v1/packs?q=&kind=&license=&sort=&offset=&limit=` | Packs. |
| `GET /v1/packs/{id}` | One pack: license, readme, documents, locations, sample assets. |
| `GET /v1/assets?q=&kind=&pack=&license=&format=&sort=&offset=&limit=` | Assets, up to 5,000 a page. `sort` is relevance, name, added, random, size, triangles or duration. `total` comes with the first page (offset 0) and is null on later ones. |
| `GET /v1/assets/{id}` | One asset with all its files and locations. |
| `POST /v1/thumbs` | Up to 2,000 thumbnails in one binary response: for each, a 32-byte hash, a little-endian u32 length and the WebP bytes. |
| `GET /v1/thumbs/{hash}` | One WebP thumbnail, cached forever. |
| `GET /v1/files/{id}` | An asset's main file by asset ID, or any file by its number from `files_detail` (from disk or from inside its ZIP). |
| `POST /v1/assets/{id}/materialize` | Copy into a folder. |
| `POST /v1/notes`, `POST /v1/notes/{n}/revert`, `GET /v1/notes/for/{id}` | AI and user notes. |
| `GET /v1/status`, `POST /v1/scan` | Indexer progress; scan now. |

It listens on loopback only and has no authentication.

## Speed

Measured on a 12-core desktop (8 worker threads, lowest CPU priority) with 64 GB of RAM, the library on a SATA SSD (btrfs with zstd). The library is 386 GB: 839k files on disk plus 485k files inside 954 ZIPs, 1.3M entries in all. It comes to 1,633 packs and about 180,000 assets.

| | Time | Peak memory |
|---|---|---|
| First scan: list, hash and measure everything (376 GB read) | 14 min 6 s | 1.4 GiB |
| Thumbnails: 245k images, models and waveforms | 6 min 46 s | 1.8 GiB |
| Rescan with nothing changed | 2.6–3.3 s | 1.0 GiB |

The first scan reads every byte once, at about 450 MB/s, so the disk sets its speed.

| Query (in-process, 400 runs each) | p50 | p99 |
|---|---|---|
| Text search, 50 results | 1.7 ms | 29 ms |
| Text search with kind and license filters | 2.5 ms | 30 ms |
| Pack search | 0.5 ms | 1.3 ms |
| One asset in full | 0.05 ms | 2.9 ms |
| A 200-asset grid page at a random place | 3.9 ms | 7.0 ms |

| Memory of `autoasset serve` | |
|---|---|
| Idle, indexer off | 16 MiB, 21 MiB after serving a grid page, a pack list and 500 thumbnails |
| Idle after its startup rescan | 68 MiB (about 1 GiB while the rescan runs) |

The catalog takes 874 MB and the thumbnails 1.9 GB.

`bench/run.sh <folder>` reproduces these numbers. It writes everything under `bench/out/` and runs at the lowest CPU priority with 8 worker threads, inside an 8 GiB memory cap.

## Building

```sh
cargo build --release
cargo test --workspace
```

Rust 1.100 or newer. SQLite is bundled. The `ai` command's Anthropic client builds `aws-lc-sys`, which needs a C compiler and CMake. [CONTRIBUTING.md](CONTRIBUTING.md) has the Linux packages the app needs and the checks CI runs.

## The site

[`site/`](site) is the static page at [autoasset.tyranny.me](https://autoasset.tyranny.me), served by a Cloudflare Worker. The [Site workflow](https://github.com/tyrannyme/autoasset/actions/workflows/site.yml) deploys it when `site/` changes on main; select **Run workflow** there to deploy by hand.

## Contributing and security

Bug reports and pull requests are welcome; [CONTRIBUTING.md](CONTRIBUTING.md) says what fits and how to check your change. Use the repository's [security policy](SECURITY.md) instead of a public issue for suspected vulnerabilities.

## License

[MIT](LICENSE)
