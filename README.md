<p align="center"><img alt="Autoasset. Find the game assets you already own. A wooden crate from the front, and from the back with a label that lists its pack, formats, license and copies." src=".github/banner.png"></p>

<p align="center">
  <a href="https://github.com/tyrannyme/autoasset/actions/workflows/ci.yml"><picture><source media="(prefers-color-scheme: dark)" srcset="https://shieldcn.dev/github/ci/tyrannyme/autoasset.svg?workflow=ci.yml&amp;branch=main&amp;variant=outline&amp;size=sm&amp;font=geist&amp;mode=dark"><img alt="CI status" src="https://shieldcn.dev/github/ci/tyrannyme/autoasset.svg?workflow=ci.yml&amp;branch=main&amp;variant=outline&amp;size=sm&amp;font=geist&amp;mode=light"></picture></a>
  <a href="LICENSE"><picture><source media="(prefers-color-scheme: dark)" srcset="https://shieldcn.dev/badge/license-MIT.svg?variant=outline&amp;size=sm&amp;font=geist&amp;mode=dark"><img alt="MIT license" src="https://shieldcn.dev/badge/license-MIT.svg?variant=outline&amp;size=sm&amp;font=geist&amp;mode=light"></picture></a>
</p>

Autoasset catalogs the game assets you already own. Point it at the folders where you keep your downloads and your own work. It finds the packs, including the ones still in ZIPs, and gives you

- **one entry per asset**, with its formats, sizes and every place you keep a copy,
- **previews** of images and 3D models, and waveforms for sounds,
- **the pack each asset came from**, with the license, readme and source links it could find.

Search for "stone wall" and you get results in [milliseconds](#speed). Drag a wall into your game and its textures come with it. Autoasset only reads your library folders. The originals stay where they are.

It's free and runs on your computer without an account or an internet connection. Only [AI descriptions](#ai-descriptions) need a provider and an API key.

[autoasset.tyranny.me](https://autoasset.tyranny.me)

## Pick how to use it

<p align="center"><img alt="Three ways to find the same wooden crate in Dungeon Kit. In the desktop app it is picked among the pack's models, pictures and sounds, with Copy to project below. In a terminal, autoasset search crate lists its formats and autoasset materialize copies it. An agent does the same through MCP with search, show and materialize." src=".github/readme/interfaces.png" width="900"></p>

| To | Use | Run |
|---|---|---|
| Browse packs, listen to sounds and copy files into a game | [Desktop app](#the-desktop-app) | `autoasset` |
| Find and copy assets from a terminal or script | [Command line](#quick-start) | `autoasset search`, and more |
| Give an agent the same catalog | [MCP server](#for-agents) | `autoasset mcp` |

It's one program, and all three read the same catalog. Add your folders in the app or [from the command line](#quick-start). You can also serve it over [HTTP](#http-api) with `autoasset serve`.

## Install

Download it from [GitHub Releases](https://github.com/tyrannyme/autoasset/releases/latest). Once it's installed, Autoasset tells you about a new version, and updates when you say so.

| System | File | First start |
|---|---|---|
| Windows | `Autoasset-Setup.exe` | Windows warns about a program it doesn't know. Choose **More info**, then **Run anyway**. |
| Linux, from Ubuntu 22.04 on | `Autoasset-x86_64.AppImage` | Make it executable and run it. Keep it in a folder you can write to, so it can update itself. |
| Mac with Apple silicon, macOS 15 or newer | `Autoasset-arm64.dmg` | Drag Autoasset to Applications and open it. When macOS says it wasn't opened, choose **Done**, then **Open Anyway** under System Settings → Privacy & Security. |

On Windows and Linux that also gives your terminal the `autoasset` command. On a Mac the command is `/Applications/Autoasset.app/Contents/MacOS/window`.

**Coming from 0.1?** Install this one by hand, once, and delete the old `autoasset` and `autoasset-app`. Your library, notes and lists come along. A copy of them as they were stays beside your catalog, in `before-` and the version's number.

**To build from source**, see [the window's notes](blood/window/STATUS.md). It's written in [Blood](https://blood-lang.org).

The app draws with your graphics card. The commands, the MCP server and the HTTP API open no window and need no graphics card.

## Quick start

Replace `~/GameAssets` with a folder of yours. Repeat `add` for each folder you want to include.

```sh
autoasset add ~/GameAssets
autoasset scan                       # index the files and make thumbnails
autoasset overview                   # counts by kind and license, and the biggest packs
```

Now run `autoasset` to browse, or search from here.

```sh
autoasset packs "farm"
autoasset search "stone wall" --kind image --license free
```

Here `free` means CC0 or public domain. Replace `ASSET_ID` with the first column of a search result. You can also give `show` a pack ID.

```sh
autoasset show ASSET_ID
autoasset materialize ASSET_ID ~/MyGame/assets --license
```

`materialize` copies the asset in its main format, along with the files it needs. An OBJ brings its `.mtl` and textures, a glTF its `.bin` and images, and an FBX its textures. The destination must be outside your library folders.

Use `--format obj` to pick a format or `--all` for every file. `--license` includes the license file if it's in the pack.

The CLI prints text in a terminal and JSON when piped. Use `--text` or `--json` to choose.

## The desktop app

It opens on all your packs, sorted by kind. Type what you need, and packs and things come with each letter. `Ctrl K` finds every command, pack and list. `Ctrl Shift C` copies the path of what you found, ready to paste in a chat or a terminal.

- **Open a pack** to see what is in it. Its license, readme and folder are in the panel at the right. Pick two packs to **compare** them side by side.
- **Turn a model around.** Drag to turn it and scroll to zoom. `1`, `3` and `7` look from the front, the right and the top, as in Blender. `Z` shows the wireframe.
- **Listen to sounds.** A click opens one and plays it. The arrow keys go to the next. Click anywhere on the wave to play from there.
- **Watch what moves.** Models play their animations, and GIFs and numbered sprites play too. Under **Kind**, **Animated** shows only those.
- **Copy to project** puts what you picked in your game, with its textures. Undo takes it back. Autoasset always copies the license text to your project’s `Licenses` folder when you use the window, puts it beside the copied files when you use `--license` at the command line, and tells you if the license is unknown. You can also drag things into Godot, Unity, Blender or a file manager. They get copies.
- **Keep a list for each game.** Put things or whole packs in it, and copy the whole list at once.

## What it does

Autoasset works out where one pack ends and the next begins from the layout of the folders. It splits collections into packs and reads inside ZIPs without unpacking them.

<p align="center"><img alt="Forest Kit.zip and the unpacked Forest Kit folder appear as one pack. The FBX, GLB and OBJ files for a pine tree form one model. The twelve numbered walk images form one animation." src=".github/readme/grouping.png" width="900"></p>

| On disk | In the catalog |
|---|---|
| A ZIP and the folder you unpacked it into | One pack with both locations |
| `tree.fbx`, `tree.glb` and `tree.obj` | One tree in three formats |
| `walk_01.png` through `walk_12.png` | One walk animation with all its frames |
| The same sprite in `1x` and `2x` folders | One sprite in both sizes |
| The same file in five places | One entry with five locations |
| Unity `.meta` and Godot `.import` files | Left out of the catalog |

An asset's ID comes from the contents of its main file. Move it, rename it or scan it on another machine and you get the same ID.

- **Licenses.** Autoasset reads license files and readmes and looks for links back to the source. It recognizes CC0, CC-BY, OFL, MIT, the Unity Asset Store EULA and others. A pack can inherit its collection's license.
- **Measurements.** It records image dimensions, triangle and material counts for models, and how long sounds last. It makes thumbnails for images, glTF/GLB, OBJ and FBX models, and waveforms for audio.
- **Rescans.** Run `autoasset scan` again after adding files. It checks paths, sizes and modification times, reads new and changed files and resumes interrupted scans.
- **Notes.** The window shows a pack’s description and license notes and lets you search for tags without displaying them, but for now you add all three with `autoasset annotate` or ask your agent to do it over MCP. Each note says who wrote it. You can replace or revert a note without changing what the scan found.

**Not read yet.** Autoasset lists `.unitypackage`, RAR, 7z and ZIPs inside ZIPs but doesn't open them. It reads the Blender version from a `.blend` file but doesn't read the meshes or make a thumbnail.

The catalog and thumbnails live in `~/.local/share/autoasset` on Linux (`$XDG_DATA_HOME/autoasset` if set), `%LOCALAPPDATA%\autoasset` on Windows and `~/Library/Application Support/autoasset` on a Mac. Set `$AUTOASSET_HOME` to use another folder.

## For agents

`autoasset mcp` talks to your MCP client over standard input and output. Add this to the client's configuration with `autoasset` on its `PATH`.

```json
{
  "mcpServers": {
    "autoasset": { "command": "autoasset", "args": ["mcp"] }
  }
}
```

For "What do I have for a cozy farming game?", start with packs. Once you've picked a pack, search it for the particular tree or fence you need.

| Tool | What it does |
|---|---|
| `library` | Finds packs matching a query. Leave the query out for an overview of the library too. |
| `search` | Finds assets by text, kind, pack, license, format, width, triangle count or duration. |
| `show` | Returns the short version of an asset or pack, with its license, size and the files it needs. |
| `get` | Returns one asset or pack in full. Set `thumbnail` for its picture. |
| `annotate` | Saves a description, tags or a license assessment as an AI note. |
| `materialize` | Copies an asset and the files it needs into a folder or a project. |
| `projects` | Lists your projects and their folders. |
| `check` | Finds what is wrong with the library and says what to do. |
| `guide` | Explains a first job, or one topic. |

An agent with a shell can also use the [CLI](#quick-start) and read its JSON output.

## AI descriptions

You can search by name and path without describing anything. Descriptions and tags give you more words to search for. Your agent can write them with `annotate` without a separate API call from Autoasset.

To describe a library in bulk, `autoasset ai` uses your own key. Your provider bills you. For a library of 1,600 packs and 190k assets, describing every pack with Opus costs about $40 and describing every asset with Haiku costs about $90.

| `--provider` | Key | Packs | Assets |
|---|---|---|---|
| `anthropic` | `ANTHROPIC_API_KEY` | Claude Opus 5.5 | Claude Haiku 5.5 |
| `openai` | `OPENAI_API_KEY` | GPT-6.3 Astra | GPT-6 Luna |
| `openrouter` | `OPENROUTER_API_KEY` | Claude Opus 5.5 | Claude Haiku 5.5 |

These are the defaults. Use `--model` to choose another model. You can try `--dry-run` without a key.

```sh
autoasset ai --dry-run               # print the first prompt and image size, send nothing
export ANTHROPIC_API_KEY=...
autoasset ai --limit 50              # the 50 biggest packs still missing a description
autoasset ai --scope assets --pack PACK_ID  # use an ID from autoasset packs
```

- **For a pack**, Autoasset sends its name, folder within the library, counts by kind and a sample of asset names and formats. It includes the license it found, the license filename, excerpts from the license and readme, and a contact sheet of the preview and sample thumbnails when available.
- **For an asset**, it sends the pack name and description, the asset's catalog details (including its relative path, formats, license and measurements) and its thumbnail if it has one.

## HTTP API

`autoasset serve` listens on `127.0.0.1:7878` by default. It has no authentication. It scans at startup and every 30 minutes after that. Use `POST /v1/scan` to ask for a scan sooner.

| Route | What it does |
|---|---|
| `GET /v1/overview` | Counts by kind and license, biggest and newest packs, scan and thumbnail status. |
| `GET /v1/packs` | Lists packs. Use `q`, `kind`, `license`, `sort`, `offset` and `limit`. |
| `GET /v1/packs/{id}` | One pack with license details, readme and document paths, locations and sample assets. |
| `GET /v1/assets` | Lists assets. Takes the same parameters as packs, plus `pack` and `format`. |
| `GET /v1/counts` | Counts matching assets by kind. Takes the same filters as assets, except `kind`. |
| `GET /v1/assets/{id}` | One asset with its files and locations. |
| `POST /v1/assets/{id}/materialize` | Copies an asset into a folder. |
| `GET /v1/files/{id}` | Reads a file from disk or inside a ZIP. Give an asset ID for its main file or a file number from `files_detail`. |
| `GET /v1/thumbs/{hash}` | One WebP thumbnail, cacheable for a year. |
| `POST /v1/thumbs` | Takes a JSON array of up to 2,000 hashes. For each match it returns a 32-byte hash, a little-endian u32 length and the WebP bytes in one binary response. |
| `POST /v1/notes`, `POST /v1/notes/{note}/revert`, `GET /v1/notes/for/{id}` | Writes, reverts or lists notes. |
| `GET /v1/status`, `POST /v1/scan` | Checks indexer progress or requests a scan. |

Asset pages hold up to 5,000 entries. The first page (offset 0) includes `total`. On later pages it's `null`. Sort assets by `relevance`, `name`, `added`, `random`, `size`, `triangles` or `duration`.

## Speed

<p align="center"><img alt="Median in-process query times over 400 runs each were 0.6 ms for a pack search, 3.5 ms for a text search returning 50 results and 2.4 ms for a 200-asset grid page." src=".github/readme/speed.png" width="900"></p>

The test library has 1.85M entries, 501k of them inside ZIPs. They come to about 1,600 packs and 210,000 assets. Its catalog takes 1.2 GB and the thumbnails 1.7 GB.

| Query (in-process, 400 runs each) | p50 | p99 |
|---|---|---|
| Text search, 50 results | 3.5 ms | 62 ms |
| Text search with a kind, half of them with a license too | 4.4 ms | 71 ms |
| Pack search | 0.6 ms | 1.4 ms |
| One asset in full | 0.05 ms | 0.6 ms |
| A 200-asset grid page at a random place | 2.4 ms | 6.5 ms |

Two cases take longer. Browsing everything under a common license without a search word takes about 0.1 s. A search for a single letter can take up to 0.4 s.

A rescan with nothing changed takes 8.5 s and 0.5 GiB of memory. `autoasset serve --no-index` idles at 16 MiB, and at 19 MiB after serving a grid page, a pack list and 500 thumbnails.

This is version 0.2.0 on a 12-core Linux desktop with 64 GB of RAM that was busy with other work, the middle of three rounds. The library is on a SATA SSD, and the rescan ran with 8 worker threads at the lowest CPU priority. [The same with 0.1.1](blood/STATUS.md#the-same-library-with-011) is in the notes.

To time the queries on your own library, run `autoasset bench-queries --queries bench/queries.txt` from a copy of this repository.

## Site

[`site/`](site/) holds the static page at [autoasset.tyranny.me](https://autoasset.tyranny.me). A Cloudflare Worker serves it. The [Site workflow](https://github.com/tyrannyme/autoasset/actions/workflows/site.yml) deploys changes to `site/` on `main`. Choose **Run workflow** there to deploy by hand.

## Contributing and security

Bug reports and pull requests are welcome. [CONTRIBUTING.md](CONTRIBUTING.md) covers setup and checks. Please report suspected vulnerabilities privately through the process in [SECURITY.md](SECURITY.md).

## License

[MIT](LICENSE).
