# Decisions

Settled while building v0. Newest at the bottom of each section.

## Catalog

- **SQLite with FTS5, not Tantivy or a search server.** One file, one dependency, transactions shared with the rest of the catalog, and query times well under the frame budget at 150k assets (see the benchmark in the README). FTS tables are contentless, so text isn't stored twice.
- **Thumbnails live in a second SQLite file (`thumbs.sqlite`), keyed by content hash.** Same picture, one thumbnail, wherever it lives. Keeping them out of `catalog.sqlite` keeps the catalog small enough to stay in the page cache.
- **Thumbnails are lossless WebP, at most 256 px.** Small enough to send a screen of them in one request, sharp enough for a 2x grid cell of 128 px. Lossless because pixel art is a big part of most libraries and lossy WebP smears it.
- **Thumbnail order: pack previews, then images, then 3D models, then audio.** A pack's own preview picture is the fastest way to answer "what do I have", so those come first.

## Identity

- **A file's identity is its BLAKE3 content hash.** The same file in five folders or ZIPs is one blob with five locations.
- **An asset's ID is a hash of its primary file's content hash**, written as 16 characters of Crockford base32. It is the same on every machine and survives moves and renames. Editing the primary file gives a new asset; its notes are carried over when the pack keeps the asset's name.
- **A pack's ID is a hash of its root folder's name plus the sorted relative paths and sizes of its files**, taken from the first folder that holds more than one thing. A ZIP and the folder it was extracted to get the same pack ID and show as one pack with two locations. Sizes, not hashes, so the ID is known before any file is read.
- **When the same asset appears in several packs, it is shown in the pack with the smallest pack ID.** The choice is arbitrary but stable on every machine. All locations are listed on the asset.

## Indexing

- **Packs are found top-down from folder shape, not from a list of publishers.** A folder is a pack when it holds assets directly, has a license file, or has format and role folders (`FBX`, `PNG`, `Textures`, `Sprites`…) below it. It is a collection when most of its children look like packs themselves (ZIPs, folders with their own license or preview). The real library gives 1,633 packs (1,607 with assets) from 2,327 folders and ZIPs; the October prototype had 1,678 (1,604 with assets).
- **A format or role folder (`FBX`, `Sprites`, `Files`) makes its parent a pack, unless it is a bundle's folder**: 8 or more children that each carry their own license. One product with a few licensed uploads (an engine version, a bonus pack) stays one pack. The threshold comes from the real library: a 17-product bundle against single products with up to 6 uploads.
- **A pack found in several places (a ZIP and its extracted folder) is indexed once**, over the files of every copy, with paths taken from each copy's own base folder.
- **Size folders (`16x16`, `64px`) are variant folders**, like `1x` and `2x`: one icon at five sizes is one asset with five variants.
- **Folders named for a format (`FBX format`, `GLB formats`, `OBJ version`) are variant folders too.** Kenney ships every 3D kit that way; before this, each model showed three times. On the real library: 193,752 assets down to 179,816.
- **A pack's "added" date is when it landed in the library.** On a source's first scan that's the newest file time in the pack (a ZIP's members carry the ZIP's time), since the packs were added long before Autoasset saw them. On later scans it's the scan time, so a download that kept old file times still shows as new. A new pack's assets share its date. Before this, a first scan dated all 1,633 packs today.
- **Slug pack names are shown readable; IDs keep the raw folder name.** A name with no spaces and `-` or `_` loses a trailing hash, gets `&` back for `amp` and title case (`kaykit-dungeon-pack-df512c9c2b1a40` → `Kaykit Dungeon Pack`). Names that already have spaces stay as written. On the real library this cleaned 417 names, 160 of them with hashes.
- **Changes to pack discovery, naming or grouping bump `GROUPING_VERSION`.** A source last scanned with an older version re-indexes every pack on its next scan, from the stored file list without reading files again (about a minute for this library). Otherwise the no-change shortcut would keep old catalogs on the old grouping forever.
- **Variants group into one asset**: the same name in different formats (`tree.fbx`, `tree.glb`), sizes (`1x`, `2x`) and numbered frames (`walk_01.png`…`walk_12.png`). The main file is picked by format (GLB, glTF, FBX, OBJ…; PNG first for images; WAV, FLAC, OGG for audio), never by folder.
- **Engine leftovers are hidden, not indexed**: Unity `.meta`, `.prefab`, `.mat`, `.asset`; Godot `.import`, `.ctex`, `.tscn`; Unreal `.uasset`. They are counted in the scan report.
- **License, readme and origin files stay with their pack.** A license in a collection folder above several packs applies to each of them, marked as inherited. Only files named as a license or readme are inherited: a page that just sits in a collection folder (notes, a shortlist) once marked 650 packs CC0 because it mentioned CC0.
- **Rescans are incremental by path, size and modified time.** Only new and changed files are read. A ZIP whose size and time haven't changed isn't opened again. An interrupted scan resumes where it stopped: packs are marked ready only once all their files are read.
- **Periodic rescans in `serve` (every 30 minutes by default), not file watching.** A no-change rescan of the real library takes about a second (see the README), and watchers on a 1M-file tree cost memory and break on network and FUSE mounts.
- **Not read in v0:** `.unitypackage`, RAR, 7z and ZIPs inside ZIPs. They are listed as files of kind `archive` so the user can see they exist. v1.
- **Notes follow an asset whose main file was edited** (a new content hash, so a new ID) when the pack still has an asset of the same kind and name.
- **Blender files get version info but no thumbnail.** Reading `.blend` meshes means following Blender's own DNA format; deferred.

## Rendering

- **A material with no linked texture uses a pack texture named after it** (`PalmTree_Leaves` finds `Textures/PalmTree_Leaves.png`). Many packs ship OBJ and FBX files this way; without it their thumbnails are flat grey. `materialize` copies the texture too.
- **3D thumbnails are rendered on the CPU.** A software rasterizer with simple lighting is fast enough for 256 px (milliseconds per model), never needs a GPU, a window or a display server, and gives the same picture on every machine. Models over 2M triangles are measured but not drawn.

## APIs

- **Asset lists find a page's rows from the indexes alone, then load just those rows**, and count the total on the first page only (`total` is null on later pages). A grid page anywhere in 194k assets takes 4 ms; the count costs as much as a page, and a scrolling UI already has it.
- **A multi-word search returns assets with all the words first**, and falls back to any word when those don't fill the page. Ranking every asset with any one common word ("ui", "pixel") was the slowest part of search, and the all-words matches rank first anyway.
- **A file named for nothing (`model.glb`, `scene.gltf`, `Untitled.png`) takes its folder's name**: `301-wooden-barrel/model.glb` is "Wooden barrel".
- **An asset in several packs is shown in the one with a readable name** (spaces, not a `slug-with-a-hash`), then the smallest pack ID.
- **A library folder that is itself one pack** (it has a license or preview file at its top, as Kenney and Quaternius packs do) is one pack named after the folder, not one pack per format folder inside it. A library folder without those is never one pack, so a stray `Textures` folder can't swallow a library.
- **`serve` hands memory back after each indexing pass** (`malloc_trim` on Linux): an idle server sits at about 70 MiB instead of keeping the ~1 GiB a rescan of 1.3M entries uses.
- **The HTTP API listens on loopback only, with no auth.** It is the local UI's backend. v1's remote use (a headless Autoasset next to the files over SSH or Tailscale) will add a token then.
- **Thumbnails go out in batches**: `POST /v1/thumbs` with up to 2,000 hashes returns one binary response, so a grid fills a screen with one request instead of hundreds. `GET /v1/thumbs/{hash}` is cached forever by the browser because the key is the content.
- **The MCP server has five tools**: `library` (packs, and an overview with no query), `search` (assets), `get` (one asset or pack, with its thumbnail as an image), `annotate` and `materialize`. Packs first: an agent asking "what do I have for a cozy farming game?" gets a short list of packs.
- **`materialize` refuses any destination inside a library folder**, after resolving `..` and symlinks.

## AI notes

- **AI output is a layer of notes**, never written over scanned data. Each note says who wrote it (`ai` or `user`, and which model). The newest note that isn't reverted wins; reverting one shows the one before it. No approval queue.
- **Packs are described before assets.** `autoasset ai` defaults to packs, biggest first, and sends a contact sheet (the pack's preview and seven sample thumbnails) plus its file counts, license scan and readme excerpt.
- **The bulk runner uses a large model for packs and a small one for assets**. Packs are a few thousand requests where quality matters most; assets can be hundreds of thousands. `--model` overrides.

  | Provider | Packs | Assets |
  |---|---|---|
  | Anthropic | `claude-opus-5-5` ($4/$20 per M tokens) | `claude-haiku-5-5` ($0.10/$0.50) |
  | OpenAI | `gpt-6.3-astra` ($8/$40) | `gpt-6-luna` ($0.10/$0.50) |
  | OpenRouter | `anthropic/claude-opus-5.5` | `anthropic/claude-haiku-5.5` |

  Model names from each provider's model list on 2026-12-18. Anthropic requests turn on server-side fallbacks for Opus (Haiku has none). Estimated cost for a 1,600-pack library: about $40 to describe every pack with Opus, about $90 for every asset with Haiku.
- **Search is full-text over names, path words, tags and descriptions. No embeddings, no local models in v0.** Descriptions written by the AI layer are what make natural-language queries work.

## Counting the library

- "The real library" in these notes is the test library behind the README's benchmark: about 840k files on disk plus about 485k members inside 954 ZIPs, 1.3M entries in all. A file manager reports more files there, because folders the scan was told to exclude (`--exclude`) don't count.

## Desktop app

- **GPUI 0.3 with GPUI Kit 1.0, dark only.** Neutral greys with no tint; the thumbnails carry the colour. Icons are Lucide vectors from GPUI Kit.
- **The app reads the catalog in-process for v0, through one trait (`Library`).** No local HTTP hop: the app opens `catalog.sqlite` and `thumbs.sqlite` itself and gets the same JSON shapes the HTTP API returns (`query::*`), deserialized into typed records. A remote library in v1 implements `Library` over the HTTP API with the same records, so no page changes.
- **Home is discovery first:** a Rediscover block (packs not opened in a year, shuffled), every kind in columns, Recently added, Shortlists. Search is a small box in the top bar.
- **A pack counts as music when more than half its audio tracks are 30 s or longer**; otherwise its audio is sound effects.
- **Kinds per pack:** a pack shows under a kind when that kind is its biggest or at least a quarter of its assets (fonts: a tenth, since a font pack often ships specimen images). Packs with the same name (versions of one pack) show once in lists, the biggest.
- **Drag-out carries copies, never library files.** On selection the app `materialize`s the asset into `$XDG_CACHE_HOME/autoasset/drag/<asset id>/` and drags that folder's top-level entries (main file first, then its textures folder). Wayland offers copy and move, so a file manager's Shift-drag would otherwise move a library file. The cache is cleared at start.
- **App state (shortlists, when each pack was last opened) is `app.json` beside the catalog**, written atomically. Shortlists hold assets and whole packs; "Copy all into…" materializes them into the shortlist's project folder.
- **Thumbnails are decoded off the UI thread and kept in a bounded cache** (2,500 decoded, least recently used dropped and freed from the GPU). Transparent borders are trimmed and small sprites upscaled by whole factors with nearest-neighbour, so pixel art fills its tile and stays crisp. Waveforms are recoloured to the UI grey.
- **The window draws its own title bar** (client-side decorations, GPUI Kit `TitleBar`): each page's top row carries the window controls and drags the window.
- **Sound plays through rodio, on by default (the `sound` feature).** Building it on Linux needs the ALSA headers (`alsa-lib-devel`), chosen over a pure-Rust PulseAudio backend. The output device opens on the first sound and closes after 30 s of silence. `--no-default-features` builds a silent player.
- **The 3D preview renders on a second wgpu device and reads each frame back as an image.** GPUI has no hook to draw into its own frame. The device runs on its own thread, keeps only the newest request, and draws `autoasset-render`'s scene (the same loaders as the thumbnails, so glTF, OBJ and FBX with textures) with the thumbnail's lighting and opening angle. About 0.3 ms per 612×496 frame with 4× MSAA on a desktop GPU. Drag orbits, scrolling zooms, a double-click resets.

## Windows catalogs from 0.1.0

- Store relative paths with forward slashes. Only Windows translates native backslashes. Keep absolute source paths native and treat ZIP member names separately.
- The next scan matches the old rows by corrected path, regroups the files and inspects models again because missing sidecars affected their metadata and thumbnails. Asset notes follow content IDs. Each part of a split pack inherits tags and descriptions, and whole-pack shortlist entries expand on launch. A license assessment for a merged pack stays in history with no effect on the separate licenses.

## Releases and the site

- **The catalog lives in `%LOCALAPPDATA%\autoasset` on Windows**, `$XDG_DATA_HOME/autoasset` or `~/.local/share/autoasset` elsewhere; `$AUTOASSET_HOME` overrides both. File times come from `Metadata::modified()`, which gives the same nanoseconds as the Unix fields, so catalogs from before the change don't rescan.
- **Tags publish builds.** A `v*` tag runs `release.yml`: Linux (tar.gz) and Windows (zip) builds of `autoasset` and `autoasset-app`, published as a GitHub release with generated notes. Running it by hand builds without publishing, which checks the Windows build before tagging.
- **The site is static files on a Cloudflare Worker** at autoasset.tyranny.me (`site/`), with self-hosted fonts and no build step. All its text is in `index.html` and works without scripts. `room.js` and `stage.js` draw the crate live in WebGL 2, and where that is missing or too slow, `steps.js` shows pictures drawn ahead by `site/stills.cjs`. Files in `site/public/art/v1/` are cached for a year, so when one changes, start a `v2` folder. The site shows crates from CC0 packs, so no one's library appears. `site.yml` deploys it when `site/` changes on main, and does nothing without the Cloudflare secrets (in forks).
- **README pictures are drawn and rendered headlessly** from the same pixel and low-poly tile art as the banner, for the same reason.

## The Blood version

Rust remains the product. The [headless comparison](../blood/STATUS.md) records the Blood 0.0.28 build, remaining differences, recovery checks and timings.

- **One catalog engine serves all clients.** The command and standard-input MCP server open it directly. HTTP runs the same operations with a background indexer. SQLite WAL coordinates processes, so local commands need no resident service.
- **SQLite 3.55.0 with FTS5 preserves ranking.** The schema and queries use unindexed columns, BM25 and correlated subqueries. Parallel workers read and inspect files. A single ordered writer commits the scan together with its search indexes. Thumbnails commit in a separate cache before the catalog marks them available.
- **Keep paths portable.** Relative paths and ZIP members use slashes. Convert to host paths at the filesystem boundary. Repair old Windows pack boundaries and preserve annotations during a scan. Read the ZIP central directory and inflate individual members on demand.
- **Keep the readers local.** Auto parts supplies the scene and audio readers as a versioned source copy with notices. The renderer runs on the CPU. File hashing uses the published BLAKE3 implementation with runtime instruction selection.
- **Keep thumbnail writes ordered.** While a batch renders, the writer commits the preceding batch to the cache and then updates its catalog flags. Only the writer touches SQLite. Bounded groups of models reuse decoded textures inside a pack, and the catalog keeps Rust's single-worker ordering for tied search results.
- **Use the window's studio light for model thumbnails.** Model colors in Blood intentionally differ from Rust. Check coverage against Rust and color against the studio light. Version the lighting in catalog metadata to refresh the affected pictures once.
- **Copy related files together.** Check every destination before writing. Identical files can be reused. If a file has different contents, place the entire new asset or pack in a separate folder so texture and sidecar references stay together. Keep completed files on cancellation and compare them on retry.
- **Keep the last scan of an offline drive.** A failed root listing cannot establish which files were deleted. Retain the catalog, report the unreadable root and continue scanning other sources. Apply deletions when the root can be listed again.
- **Return the work completed before Stop.** A cancelled copy reports completed destinations separately from existing files. This lets the window offer Undo without guessing which files belong to the operation.
- **Expand two material adjectives in queries.** Match wooden with wood and golden with gold. Keep the original terms and leave other words ending in en alone. Stripping every such suffix would turn garden into gard and screen into scre.
- **The window calls the core in the same program.** It has no second copy of the core's rules. Threads beside it read the catalog, make pictures, copy and scan, and the drawing never waits for them. [What a person can do in it](../blood/window/person.md) lists every ability of 0.1.1 and its place.
- **A search shows first the kind that has all the words.** The core ranks, and the window hangs by kind. With kinds always the same way round, a search for a click sound began with 3D models. Things without a picture stand behind those with one. The core's order stays otherwise.
- **No stacks of look-alikes.** In 16 searches of a library of 210,000 things, 5 % of neighbours had both the same name and the same look, two in five of them in one search. A stack would hide a thing behind a click for that.
- **The graphics card for 3D opens with the first model, on a thread beside the window.** On Windows it holds about 250 MB, which people who only look for a sound never need. Opening it takes 0.4 to 0.6 s there once in every run, and the window goes on meanwhile.
- **A floor left in a model's file isn't shown.** Some makers leave the ground plane of their scene in the file, and the model was a dot on an empty plate. Triangles count as such a floor when they all lie the same way and are 5 times larger than all the rest, or 12 times when the rest has fewer than twice as many triangles. Of 18,099 models this takes 69, at 7.7 to 116 times. What is really flat stays under 3.2, but for one strip at 9.7. Names play no part, and the file is copied as it is.
- **Pixel art on a model keeps its dots.** A glTF file can ask for sharp or smooth pictures, and the window does what it says. When it says nothing, or the format can't say it (FBX, OBJ), pictures up to 256 dots a side stay sharp. In a library of 11,285 models with pictures, those small and silent come nearly all from pixel art packs. Two drawn figures and five trucks are the doubtful ones. Shown smaller than they are, all pictures stay smooth.
- **An open thing keeps its few tools in sight, at the bottom left.** Wireframe, fit, facts and the folder are all there is, so there is no drawer for more. The way to every pack stands in the title bar, and the way one step out over the work, by its name.
- **A small picture lands exactly over its model.** Opened from the wall it travels to the stage, where the square for it is measured from the model as it stands there. Until the file is read it waits there, so nothing is empty in between.
- **Typing a word always ends in the search, whatever is picked or open.** On the wall no letter alone is a command. On an open thing only Facts, Wireframe and the number keys of the view are, because they change nothing but the view. When the next letter comes within 0.7 s, it is a word: the thing closes, what the key did is taken back, and all the letters stand in the search. What copies, puts aside or leads away has a key with Ctrl. Before, C copied a picked sound when someone typed a word that began with it.
- **The first copy asks for the project, and nothing is filled in.** The computer's own folder window stands on some folder already, on Windows on Documents, and one Enter takes it. So the window asks in a box of its own, takes only a whole path, and shows a folder that was chosen with “Choose…” there before it copies.
- **What was begun with stays meant.** A drag, a menu, a folder that is being chosen and a big copy that is asked about keep the things they began with, whatever is picked meanwhile. While the computer's folder window is open, a second question for a folder waits.
- **Escape keeps what was written in a box.** The name of a list or a path stands there again the next time, marked, so typing replaces it.
- **Names in every script are found.** The index has whole words and leaves accents out of Latin ones only. Japanese, Chinese, Korean and Thai words, and emoji, are therefore looked for in the names themselves, in the way they are typed and the way a Mac writes them: 0.1 s for 190,000 things. Greek and Cyrillic without their marks, and “lodz” for “Łódź”, stand in the index beside the real word since 0.2.0, so a pack that was read before is found by them after it is read again.
- **A big copy asks first.** Above 2,000 files or 1 GB the window says how many files and how much, and asks. Without room on the disk it says so and doesn't start. “Pick all” takes packs or things, never both, because a pack holds what hangs beside it.
- **Packs of the same name all hang.** 0.1.1 showed one of them and hid the others with all they hold. The nearest folder that differs stands behind the name.
- **Count distinct assets in each pack.** The catalog's preferred pack selects one display copy. It cannot describe every pack containing an asset. Use an indexed membership per pack and asset, derived from file links, for scoped paths, counts and licenses.
- **Keep search pages and kind counts consistent.** Determine whether to include partial matches once per question, using a fixed threshold of 50 full matches before pagination or kind and duration filters.
- **Estimate before copying.** Use the pack totals stored during indexing and the normal dependency selection for individual assets. Count shared and existing files before checking the destination so a long pack list can be estimated without opening archives. Read available space on the nearest existing parent.
- **Review old model thumbnails separately.** A large flat piece can share a mesh with the subject. Let an idle worker apply the same geometry rule as the viewer. Only render a replacement when that rule removes geometry, or when the model hangs on bones, which older pictures didn't follow. Commit each review marker with the picture it describes so interruption does not lose completed work.
- **One program, `autoasset`.** Without a command it opens the window, with one it does that and ends, and both use one folder for the catalog. Loading the drawing library for a command costs 4 ms. On Windows it is a program with a window, because a console program would open a black box beside it, and a small `autoasset.com` from the installer makes terminals wait for commands.
- **The release opens the catalog people already have, after copying it.** `before-0.2.0` beside it holds the catalog and the lists as they were. The copy and the change happen under one write lock, so another program can't come between, and without the copy nothing is changed. Until the release the folder has another name, so that no try touches a real catalog.
- **One window for each catalog.** The lists are one file that a window writes whole, so two windows would undo each other. A second start brings the first window to the front.
- **An update is said, never done by itself.** The title bar tells of it. Fetching, replacing and restarting each happen when the person says so.
- **A pack comes out of its picture.** The picture that was clicked grows to the page, and the page fades in under it once its small pictures are there, at most 0.3 s later. The way out goes back into it. Where nothing may move the page only fades in, and what a key opens is just there. Clicks and the wheel count from the first frame.
- **Ctrl K finds things, not only packs.** At most five packs and nine things. How well a name fits decides the order: just that, begins so, has every word, the rest. Only among equals does the kind count, three of each before more of one. What is called exactly that is the first row of all, because Enter opens it. A thing opens among all that the words find, and one step out leads to that wall.
- **A sound is its page.** All of it stands from edge to edge and the needle moves, because a sound has a start and an end, and both can be seen. So there is no zoom. Its loudest moment is always as tall as there is room for: the quietest sound in a library of 25,000, at 39 of 32,768, reads like the loudest. From 3 to 20 seconds on, loudness takes over from peaks for the shape, because music is at its peak nearly all the time.
- **The colours of a sound say how high it is.** Low is warm and high is blue, measured against the sound itself, so each uses the whole range. A steady tone keeps one colour.
- **A pulled needle is heard.** A pull plays 0.08 s from under the needle, soft at both ends, and the next moment waits until it is over. Cut off by the next one it would click. Measured where moments meet, the steps between samples are at most 66, and 5,052 in the sound itself. A hand that stops asks for nothing, so it goes quiet. A click without a pull plays on from there. A start in the middle and every stop fade over 5 ms.
- **Black lines on nothing get a light ground,** on the wall and large. The window is dark, so they couldn't be seen. It counts as such when at least an eighth of the picture is clear and 93 % of the rest is nearly as dark as the window. Of 12,000 pictures in a library this takes 3 in 100, nearly all icons and outlines. The file is copied as it is.
- **A pack of models is known by its models.** Its cover is its preview, or its models. A strip of colours that they share is never part of it. A preview under 96 dots a side is taken for such a strip too: in a library of 1,641 packs that is one.
- **A model stands as its file was saved.** A mesh on bones follows them, as the parts without a skin always did. Before, a robot's arms hung down while its hands stayed where they were first modelled. Of 17,074 models that can have bones about 300 look clearly different. Some files put spare parts away by moving them far off, and there the shape stays as it was made: when a pose spreads a model over more than four times its size, measured in its own triangles.
- **Every row of a menu has an icon,** and no menu but those of your own lists and folders is taller than the smallest window.
- **What is dropped together is one step.** All folders of a drop join the library with one line of news and one undo, also when that undo comes while they are read. A folder inside another one, or inside the library, isn't added again: its packs would be there twice. A folder that is there already keeps what was left out of it, and undo brings a folder back with that too.
- **Single files ask for their folder.** The library is made of folders, so a dropped ZIP or picture can only join with the folder it is in. That may be a big one, like the downloads, so the window asks first. Folders of the same drop can go in without it.
- **A call with a field nobody knows does nothing.** `dryRun` for `dry_run` used to be a real copy that said afterwards what it had ignored. MCP and HTTP refuse the whole call before anything is written and offer the right name, as the command always did. The same goes for a `dry_run` that is neither true nor false.
- **A copy that breaks off says how far it came.** The answer names what was copied, what failed and what was left out, and `new` lists the files that weren't there before: deleting those is the way back. A file that was cut short is taken away again, so the next try can go on. Replacing a file is whole or not at all.
- **A copy answers with paths as the system writes them.** On Windows 0.1.1 gave the long form with slashes of both kinds, which other programs can’t open.
- **A renamed pack is the same pack when all its files are.** Its ID holds its folder's name, so it changes. When one pack goes and exactly one comes with the same paths, sizes and contents in it, tags and descriptions move along, and the catalog keeps the way from the old ID to the new one (`meta`, `moved/…`). A copy that still has the old name keeps them.
- **Lists follow that way.** What nobody can be sure of stays in the list as “Moved or renamed”, and a person points to its file or folder. A folder brings the others along that were lost with it, by name and kind, when only one fits. This changes the list alone, so it can be undone.
- **Back and Forward follow what is on the screen.** Back leaves a thing, then its pack, then the search. Forward opens the same ones again by their own IDs, so a new order of the wall changes nothing.
- **Agents get text, and pages by number.** `get` sends a picture only when `thumbnail` is true: 0.1.1 always did. An answer with more behind it has `next_offset`.
- **Small pictures that are missing and those that failed are two things.** The missing ones are made, the failed ones tried again only when someone asks: each try reads the whole file.
