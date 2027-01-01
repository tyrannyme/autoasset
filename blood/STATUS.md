# Autoasset in Blood 0.0.30

The headless port runs on x86-64 Linux and Windows. Rust 0.1.1 remains the product. The port still loses some measurements, and the comparisons below cover a sample. The [window](window/STATUS.md) and the commands are one program.

## Build and try it

From this directory, with Blood 0.0.30 and a C compiler installed, use a fresh catalog outside every source. [The window's notes](window/STATUS.md) say what else the build needs, where the catalog is and what happens to one of 0.1.1.

```sh
BLOOD_JOBS=6 window/build
export AUTOASSET_HOME="$(mktemp -d)"
build/autoasset add /path/to/read-only-library
nice -n 19 build/autoasset scan -j 8
build/autoasset search stone wall
build/autoasset mcp
```

Keep the two implementations in separate homes while comparing them. The command, MCP over standard input and HTTP use the same catalog code. Run `build/autoasset serve --no-index` to serve an existing catalog without starting a scan, or omit the flag for background indexing. Keep the unauthenticated service on loopback. It can read files and write exports.

For Windows, `window/windows` makes the code on Linux and compiles it on a Windows computer with clang and the MSVC build tools. All Windows checks ran without a visible window.

[Auto parts 0.4.40](parts/NOTICE.md) supplies the model and audio readers. [BLAKE3 1.8.9](c/blake3/NOTICE.md) hashes file buffers. Both are source copies with notices. SQLite 3.55.0 builds with FTS5. The lockfile pins the Blood packages. The CPU renderer needs no GPU. EXR, Radiance HDR and bitmap-backed ICO thumbnails require FFmpeg on PATH. PNG-backed icons decode directly. Only the optional provider command uses curl, with credentials supplied at runtime.

### A first job

`autoasset guide` fits on one screen: find, look, copy. `guide list` names the topics. MCP has the same pages with its own calls in the tool `guide`.

- `show ID --brief` gives the license with the words it rests on, the size, the files it needs and the next command. `--to FOLDER` adds what is there already, the same or different. In MCP that is the tool `show`; `get` stays as it was, with the picture.
- `materialize --dry-run` goes through all checks and writes nothing. `--plan` still gives only the estimate.
- `check` names everything that is wrong with the library at once. It ends with 1 when something has to be done first, such as adding a folder.
- `list` is another word for `packs`, and in MCP for `library`.
- `materialize` and `show --brief` take `--project NAME` for a folder, and `project list`, `project set NAME` and `project rename PROJECT NAME` work on the projects all Auto tools share. MCP has `projects`, and `project` beside `dest`. `tests/projects.py` checks them.
- `show`, `get` and `materialize` take a name when only one thing has it. Otherwise they list the ones they found.
- A wrong command, option, topic or tool gets the nearest right one. Every error has `error`, `code` and `next`. MCP names arguments it doesn't know in `ignored`, because 0.1.1 let them pass.

The names, options and answers of 0.1.1 are unchanged, but a search puts the word itself before words that begin with it, and may add `matched` and `note`: `tests/parity.py OLD NEW` compares them, `tests/agent.py NEW` does a first job both ways. The pages, schemas and suggestions come from `auto.command` in [Auto parts](parts/NOTICE.md).

### Search words and options

In asset and pack searches, `wooden` also matches the word `wood`, and `golden` also matches `gold`. Each pair stays together when combined with other search words. This deliberately changes some Rust rankings. In the generated comparison, `wooden chest` moves Chest Wood from third to first and `golden coin` moves Coin Gold from second to first. Other words ending in `en` keep their normal search behavior.

Use `autoasset search tree --limit 30`. Unknown options such as `-n` produce an error on stderr and exit status 2. Use `--` before a query beginning with a dash, for example `autoasset search -- -n`.

### Pack membership and counts

`search --pack ID` lists every distinct asset with a file in that pack. Each result identifies that pack and gives a representative path relative to its root. A license filter can find any matching copy and displays the matching pack. Combining both filters requires the same pack to satisfy both. Use `materialize ID DEST --pack PACK_ID` to require that copy. Without it, copying prefers the catalog owner and can fall back to an online copy.

`counts [QUERY]...` and `GET /v1/counts` accept the asset search filters except kind and duration. The in-process call is `search(mut db,request,false)?` with `cmd:"counts"`. The response gives total, model, image, audio, music, font and video. Music means audio at least 30 seconds long. Unknown audio durations count as sounds and pass a nonnegative maximum-duration filter.

For multiword asset queries, 50 or more full matches keep the search restricted to all words. Otherwise it includes partial matches, with full matches first in relevance order. This decision precedes pagination and kind or duration filtering. Rust used the requested page size as the threshold.

On first opening an older catalog, `catalog(home,false)?` builds `pack_assets` from the existing file and asset links and corrects pack counts in one transaction. No library scan is needed. The pack page check on an isolated catalog copy verified 362,847 distinct memberships across all 1,615 nonempty packs, including totals and kind counts. The upgrade corrected 449 pack totals. Interrupting a rebuild on the copy after 1,054,752 WAL bytes left the membership table empty and the old pack counts unchanged. SQLite passed its quick check. The retry took 3.36 seconds and every page passed again. Run `tests/pack_pages.py BINARY ISOLATED_HOME` only on a scratch copy.

## Catalog operations for the window

When a source root cannot be listed, its report has `walk.files_seen = 0`, `walk.unreadable = 1` and `deleted_files = 0`. Other sources continue scanning. The last successful scan time, files, packs, assets and search results stay available. Thumbnail generation uses an online copy if available and leaves other pictures pending. A readable empty root still counts as empty. Errors listing subdirectories still abort the scan.

`autoasset remove <SOURCE_ID>` takes the numeric ID from `sources`. It removes the registration, files and memberships in one catalog transaction. The removed folder can be offline. No source files are changed. Surviving copies are regrouped from cached file facts and can supply a different preferred name, license and thumbnail. The core can reread license documents in surviving sources. Annotations and hash-based caches remain available when the content returns. The in-process equivalent is `remove_source(mut db, source_id)?`.

`asset_file(mut db, id)?` returns the primary file, preferring the displayed pack when there are multiple copies. `AssetFile` contains the source ID, root, relative path, extension, size in bytes and pack ID in `source`, `root`, `path`, `ext`, `size` and `pack`. Pass the root and relative path separately to `load` so ZIP paths keep their `!/` separator. The call needs `Sqlite` and `std.sys.Fs`. For a ZIP member it resolves the current header offset, lengths and CRC. Pass `file.zip` to `Job.zip` when calling `geometry`.

`thumbnail_status(mut db, id)?` returns `.Pending`, `.Ready`, `.Failed` or `.Unsupported` for the thumbnail variant. A search result's hash identifies the candidate even when rendering failed. The catalog does not retain individual decoder errors.

Model thumbnails now use the open view's studio sun and hemisphere, with an estimated room contribution of 0.10. The first unfiltered or model thumbnail pass requeues previously rendered models once, without evicting unrelated images. Existing cache bytes remain readable until replaced. Drop in-memory model tiles after the pass.

A Linux test timed six runs each on 192 distinct copies of a two-triangle square with four workers and fresh catalogs. With varying corner normals the old light took a median 176 ms, the direct studio power curve 290 ms and the optimized curve 194 ms. Flat faces took 63, 72 and 75 ms respectively. These timings include cache writes. The new light costs some throughput. A sweep of 7,726 intensities checked the optimized factor against the direct formula within 0.000001. The full-library timings below predate this change.

### Reviewing old model thumbnails

Run `autoasset reframe` separately from a scan. The window can call `reframe(mut db,home,progress)?` on an idle worker with its own catalog connection and a fresh progress token. Cancel before starting another scan. The phase is `checking models`. The report counts successful checks in `checked`, replacements in `made` and unavailable inputs or failed renders in `failed`. Replacements are included in successful checks.

The worker visits ready model pictures from accessible sources. It checks pack covers and the first four samples of packs without covers first. A mesh count cannot tell whether a plate shares a mesh with the subject. Each old model is decoded once per check. Only a change reported by the shared framing rule causes rendering, using that same scene. New renders record their revision immediately. Reviews run serially and keep the path lookup for only the current pack and the directory of one ZIP.

The old picture stays readable. The replacement and its revision in `model_frames` commit together in the thumbnail cache. Unchanged pictures get only a revision. Offline sources wait for reconnection. Stale, unreadable or undecodable inputs stay eligible for retry. A stop returns code 9 and leaves completed checks committed. Drop in-memory model tiles after replacements.

On Linux and Windows, a two-model check replaced only the archived model with a plate. Its new WebP matched the same model without a plate byte for byte. A second check stopped the process during review of 800 archive members. Restarting reviewed exactly the remaining members. A simulated database error between updating a picture and marking it reviewed rolled back both writes.

### Scan progress

Use a fresh `Progress {}` per scan and share it with the worker by reference. Call `progress.cancel()` to stop and check `progress.cancelled()` when handling `Failed { code:9,message:"cancelled" }`. Cancellation is cooperative. A running decoder, a filesystem call or a SQLite operation can finish before the next check. During indexing, cancellation rolls back the entire scan. During thumbnail generation, the catalog and completed batches remain available. A later scan resumes outstanding thumbnails.

Show progress during indexing. The first results become visible when the catalog transaction commits, before thumbnail generation. Pack ownership, note reassignment and full-text indexes change together, including when two sources contain the same asset. Note writes from another connection can still hit the ten-second busy timeout during indexing. Keep edits pending until the scan commits or rolls back.

### Copy to a project

`materialize(mut db, request, progress)?` and `autoasset materialize <ID> <DEST>` accept an asset or pack ID. The original two-argument function call also works. A pack gets its own named folder, with the tree below one cataloged pack root intact. Extracted copies take precedence over archived copies. Only cataloged pack files are included, with no ZIP containers. One thing that is there twice in a pack, unpacked and in a ZIP, is copied once. Format selection is for individual assets.

Use `materialize --plan ID [ID ...] DEST` to estimate a list before copying. In process, pass all IDs followed by the destination in the request arguments and set `plan` to `"true"`. The result gives `files`, `bytes`, `free` and `estimate: true`. It reads the available space on the destination volume without creating the folder. Whole packs use stored counts and uncompressed bytes. Assets use the same copy selection, including dependencies and any requested license. The estimate counts repeated items and files already at the destination. It measures payload bytes and excludes filesystem allocation overhead. Changes since indexing can invalidate the estimate.

On Linux, six CLI runs planning all 1,615 nonempty packs from the scratch catalog took a median 8.71 ms including process launch. Both systems checked free space against the host filesystem for a destination with missing parents.

An identical file goes in `skipped_existing`. A different file at the same path moves the entire **new copy** into a sibling folder named from the item and ID. The result then includes `conflicts` (original destination paths) and `redirected_to` (the actual folder). Existing project files stay in place. Repeating the copy checks the alternate folder for identical files. If that folder also has conflicting content, the operation fails before writing. Explicit `--overwrite` replaces files at the requested paths.

Progress has `checking files` and `copying files` phases. Files and bytes done include identical files. The report's `bytes` counts newly written data. Cancellation returns the regular report with `stopped: true` when work remains. A write in progress finishes first. Only the completed writes appear in `copied`, so Undo can use those destinations for a default copy. Leave skipped files alone. Overwriting cannot restore earlier contents. A retry checks existing files again. Each member or loose file must fit the 512 MiB copy limit.

## Reproduce the comparison

Build the reference from the repository root with `CARGO_PROFILE_RELEASE_DEBUG=0 nice -n 19 cargo build --release -j 6 -p autoasset`. Point `R` at that executable and `B` at the Blood build, using absolute paths. Run these from this directory with Python 3.11 or newer. The pixel checks use Pillow with WebP support. All scripts create disposable sources and catalogs unless source directories are explicitly supplied to the catalog comparison.

```sh
BLOOD_JOBS=5 nice -n 19 tools/test autoasset
check_autoasset() {
    systemd-run --user --scope --quiet -p MemoryMax=2G -p MemorySwapMax=0 nice -n 19 python3 "$@"
}
check_autoasset tests/catalog.py "$R" "$B"
check_autoasset tests/parity.py "$R" "$B"
check_autoasset tests/search_words.py "$R" "$B"
check_autoasset tests/useful.py "$B"
check_autoasset tests/walk.py "$B"
check_autoasset tests/models.py "$R" "$B"
check_autoasset tests/studio.py "$B"
check_autoasset tests/reframe.py "$B"
check_autoasset tests/formats.py "$R" "$B"
check_autoasset tests/engine.py "$B"
check_autoasset tests/remove.py "$B"
check_autoasset tests/offline.py "$R" "$B"
check_autoasset tests/members.py "$B"
check_autoasset tests/project_copy.py "$B"
check_autoasset tests/projects.py "$B"
check_autoasset tests/interrupt.py "$B"
check_autoasset tests/provider.py "$B"
check_autoasset ../tests/catalog_paths.py "$B"
check_autoasset tests/older.py "$R" "$B"
check_autoasset tests/measure.py "$R" "$B" 5 --profile
```

On Windows use `python -X utf8` in place of the Linux scope. The provider stand-in is Linux only. The Windows path test uses a 0.1.0 reference to create an old catalog. For this run a local build supplied that executable in place of the test's release download.

- **Catalog and search.** Append one or more source directories to the catalog command to compare real folders read-only. It reports every differing row or field by ordinal, including each query and rank, without printing paths or images. It compares counts and the first 100 ordered results for the empty query and all 40 benchmark queries in both packs and assets. Generated inputs gave 401 files, 393 blobs, 7 packs, 388 assets and 392 memberships. All IDs, fields and 82 lists matched.
- **Offline sources.** The two-source regression changes a path in a temporary catalog to simulate disconnection. On Linux and Windows both versions found two new files in the second source. Rust 0.1.1 dropped two file records from the missing source and the annotated asset disappeared from search. Blood deliberately kept both records and the annotation. Reconnection built the remaining thumbnail without reindexing either file.
- **Duplicate ordering.** The reference scan uses one worker. With four Rust workers, duplicate pack completion order changed 10 of 41 pack result lists in one run. Blood reads with eight workers and writes in sorted order, so scheduling does not decide which copy wins. Performance measurements use equal worker settings.
- **Clients.** The compared commands, four text views, five MCP tools and 14 HTTP routes matched on both systems, including notes, materialization, missing IDs and thumbnail batches. The comparison checks return codes and parsed JSON, normalizes home paths and omits timestamps, phase durations and compressed byte counts. It checks PNG signatures and WebP framing independently of the pixel comparison. Help, all invalid invocations and exact JSON formatting are outside this guarantee. Dry runs were compared before thumbnails existed. Provider requests and reversions were exercised with an offline curl stand-in only.
- **Pictures.** On Linux all 259 generated non-model thumbnails matched Rust in dimensions and decoded RGBA. The textured OBJ and six separate model fixtures matched dimensions and alpha. Their RGB values differ intentionally and are checked against the studio light. A white triangle facing +Z is 216 per channel in Blood and 158 in Rust. Windows checked creation and catalog metadata. These scenes leave complex materials, transparency and unusual encodings unproven.
- **Recovery.** Both systems passed termination during catalog writes at 64 KiB, 1 MiB and 4 MiB of WAL growth while indexing a 16,000-member archive. On reopen the old rows, notes and search results survived, SQLite and FTS integrity checks passed, and a retry committed the new rows. A separate kill after 1 MiB of thumbnail WAL growth preserved the catalog and a retry completed all 256 thumbnails. These are process termination tests. They do not simulate storage failure or power loss.
- **Limits.** Loose files over 256 MiB are hashed in chunks without full inspection. In-memory member reads, exports and file responses are limited to 512 MiB. Scene rendering accepts up to one million triangles. Integer PCM WAVs use a peak reduction directly over the input. Other waveform decoders are capped at 16 million frames.

## Library comparison

Use the same executable variables as above. For these scans the Linux scope used `MemoryMax=2400M`. Run each sample separately to keep the disposable catalogs small. SQLite 3.39 or newer is required by the Python comparison.

```sh
check_autoasset tests/library.py "$R" "$B" "$SOURCE_A" "$SOURCE_B" --rounds 2 --serial-reference
```

Each round adds the supplied folders to two new temporary catalogs and times the full command, including thumbnail creation, at eight workers. Order alternates each round. The script reports wall time, peak process memory, every stage reported by each engine, worker time by kind, and counts of changed fields and thumbnail failures by format. Worker times are sums that can exceed elapsed time. The search check compares totals and the first 100 items for the empty query, `coin sound` and the benchmark list. No filenames, IDs, image data or query contents are printed. Exit 1 means a difference was found, including internal row numbers and extra successful thumbnails. Exit 2 means the comparison could not finish.

Use `--serial-reference` to add a fresh index-only comparison with a single Rust worker and eight Blood workers. With parallel Rust workers, `assets.n` follows pack completion order and affects the order of tied hits. For example, the first differing hit for `coin sound` changed between runs. The single-worker reference makes that ordering reproducible.

### Full scans of four read-only folders on Linux

The first sample combines two folders. The other samples each cover one folder. All scans used eight workers, idle priority and separate new catalogs under a 2,400 MiB memory limit. The inputs had been read previously, with no guarantee the larger sample fit in cache. No caches were flushed. Columns show elapsed seconds including thumbnails and peak resident MiB. The first two samples ran in both orders. The largest ran Rust first. Storage traffic and CPU availability varied on the shared host.

| Entries | Assets | First | Rust seconds | Blood seconds | Rust MiB | Blood MiB | Rust thumbnails | Blood thumbnails |
|---:|---:|---|---:|---:|---:|---:|---:|---:|
| 25,019 | 12,450 | Rust | 15.30 | 14.50 | 501 | 614 | 12,536 | 12,537 |
| 25,019 | 12,450 | Blood | 13.99 | 13.68 | 512 | 651 | 12,536 | 12,537 |
| 11,689 | 1,505 | Rust | 2.62 | 1.91 | 234 | 420 | 1,503 | 1,503 |
| 11,689 | 1,505 | Blood | 2.43 | 1.26 | 235 | 419 | 1,503 | 1,503 |
| 212,104 | 38,271 | Rust | 181.56 | 135.57 | 725 | 964 | 37,884 | 37,885 |

Across the three samples, Blood produced every thumbnail Rust produced. In the first sample both made 11,286 model thumbnails and failed on 19 FBX and three glTF inputs. Blood decoded one additional file with a PNG extension in each of the first and last samples. Neither program failed on the middle sample. These counts check successful creation. Only the generated fixtures check pixels.

Across all samples the single-worker Rust reference and parallel Blood index agreed on asset and pack IDs, membership, metadata, and all 84 ordered lists per sample. Timestamps are excluded. Parallel Rust changed internal row numbers and the order of tied search results. The extra PNG successes changed the corresponding thumbnail flags. There were no other field differences.

The model-heavy sample took 11.87 and 11.48 seconds for thumbnails in Blood, against 12.68 and 11.70 in Rust. The two full-scan leads were 0.80 and 0.31 seconds. A trial with a lower trimming threshold and a limit of eight allocator arenas reached 532–562 MiB, but lost one round by 0.26 seconds. The final setting gives up some of that memory saving for throughput. The results are too close to assume a win on every run.

The last pair used a fresh Blood run after a termination during indexing. The interrupted catalog had zero committed files. The completed Rust catalog was retained for comparison. The successful runs spent 75.15 s in Blood and 92.93 s in Rust reading and indexing, then 55.33 s and 83.84 s on thumbnails. Both reported zero file and archive read errors over 81 archives. Blood used more peak memory in all five pairs, including 239 MiB more on the largest sample.

The archive-heavy sample also had an earlier pair of full scans, before the final heap and scheduling changes. Blood took 185.32 s and 978 MiB, Rust 299.96 s and 720 MiB. The read and index stages alone took 109.92 s and 203.54 s respectively. Storage contention affected the timings. For this sample the serial check compared a separate Rust index to the earlier complete Blood catalog. The only differences were flags for thumbnails that the index-only run had skipped.

### The same library with 0.1.1

1 January 2027, 0.2.0 at fd542cb and the released 0.1.1, each on its own copy of one catalog with 210,468 things in about 1,600 packs. `bench-queries` ran on a busy Linux desktop, in three rounds of 400 runs for each query. This is the middle round. **Bold** is the better one.

| Median, and 99 of 100 | Blood | 0.1.1 |
| --- | --- | --- |
| Pack search | 0.57 and 1.44 ms | **0.55 and 1.31 ms** |
| Text search, 50 results | 3.49 and 62.4 ms | **2.78 and 61.4 ms** |
| Text search with a kind, every second round with a license | 4.4 and 71 ms | **3.4 and 51 ms** |
| One thing in full | **0.05 and 0.6 ms** | 0.06 and 0.9 ms |
| 200 things at a random place | **2.4 and 6.5 ms** | 4.3 and 16.3 ms |
| Rescan with nothing changed, 8 workers | 8.5 s | **5.1 to 6.0 s** |
| Memory of that rescan | **0.5 GiB** | 1.3 to 1.5 GiB |

The rows of 0.1.1, and the rescan of both, were measured earlier the same day. The rescan of 0.2.0 was at ac65683, which scans the same way.

**How a license or pack filter asks.** With search words, `filters` in [search.blood](search.blood) uses `EXISTS` for each thing that was found. Without words it lists what the matching packs hold, from the packs on. Left to itself, SQLite went through every membership there is, and the third row took 149 ms. `tests/filters.py` compares the answers of two builds with every filter, alone and mixed.

**Still slower than 0.1.1**, to look at after 0.2.0:

- A rescan looks at the files one after another. 0.1.1 looks at many at once.
- A license without words takes about 0.1 s of processor time for the common ones. 0.1.1 takes 0.01 s.
- A very big pack without words takes about 43 ms. 0.1.1 takes 2 ms.

Also for later: on Windows, closing the window can leave `-wal` and `-shm` files beside the catalog. Nothing is lost, and SQLite reads them at the next start.

### Changes since the generated benchmark

- In the first model sample, the time summed across successful model jobs was about 0.30 s reading, 4.66 s decoding geometry, 18.56 s resolving and decoding textures, 69.29 s projecting, shading and filtering, and 2.88 s encoding. Those measurements were for 10,219 successful models. The renderer now reuses flat shading, steps coverage and depth together and filters packed samples. Models share external textures in bounded batches. Shared preparation is included in elapsed time and excluded from individual render timers.
- Auto parts now accepts a child also listed as a scene root, retains embedded FBX texture references and handles short final Vorbis blocks. For a rejected cyclic static glTF, the catalog constructs Rust's depth-limited traversal in memory and validates that finite scene through the normal reader. The recovery path accepts JSON inputs up to 1 MiB, 4,096 expanded nodes and 4 MiB of node data. No source is rewritten.
- OBJ counts use original positions and split groups at resolved material changes. The FBX material-name fallback looks inside the pack. The license reader collapses nonbreaking spaces. ZIP membership honors CRC-checked Unicode path fields. Thumbnail jobs reuse the central directory offsets, and integer PCM waveforms keep the stronger channel at each peak.
- The Linux process can retain free pages from multiple worker heaps. Large images use at most three workers and large models use at most two. The scanner serializes reads over 48 MiB. On glibc the program sets a fixed 4 MiB threshold for separate allocations and requests trimming at 2 MiB of free space at the top of an arena. This reduces retention after large decodes. It does not bound total memory. A 308 MiB ZIP member still needs its compressed input alongside its full decoded bytes. This is a remaining memory cost.

## Windows scan follow-up

Blood 0.0.28 starts a positioned read with at most 64 KiB of capacity. A one-MiB input can require several reads and buffer growths. On Windows, loose files over 64 KiB and up to 8 MiB now start with the size already recorded by the walk. This keeps the reservation bounded and leaves archive offsets and large-file behavior alone. The listing supplies names and kinds, so the separate size and modification time lookup remains.

The table shows median elapsed milliseconds and peak working set in MiB on the generated fixture below. Run `python -X utf8 tests/measure.py R B 12 --scan-only --profile` to compare two executables. For this check, each worker count had one warm-up followed by all six orders of the three executables twice. Each run warmed the input, used a fresh catalog with thumbnails disabled and checked file paths, sizes, timestamps, hashes and asset IDs. The reference was the published Windows command.

| Workers | Rust 0.1.1 | Blood before | Blood after |
|---|---:|---:|---:|
| 1 | 142.32 / 12.35 | 166.43 / 9.01 | 143.08 / 8.49 |
| 8 | 98.86 / 20.35 | 91.97 / 16.87 | 84.96 / 17.28 |

One worker spent 47.29 ms reading files, down from 73.06 ms. The walk still took 12.08 ms against Rust's 9.31 ms. Blood improved in 11 of 12 serial comparisons with the previous build and beat Rust in five. At eight workers it improved in nine of 12 and beat Rust in ten. The serial median still trails Rust by 0.76 ms. Checks at one byte below, at and one byte above both thresholds matched Rust, as did loose and archived image metadata, thumbnail status and unchanged rescans.

## Earlier measurements on generated inputs

These numbers predate the library optimizations above. They describe the initial headless comparison against Rust 0.1.1.

Each entry is median elapsed milliseconds followed by peak process memory in MiB where measured. Each pair ran on the same host, alternating order over five runs, with fresh catalogs. The generated library includes 128 one-MiB files and 256 small PNGs alongside the mixed fixture. Linux uses a 2 GiB scope, idle priority and GNU time peak RSS. Windows uses idle priority for timed commands and peak working set. Process launch and output capture count toward elapsed time. These figures are for the fixture, not projections to an entire library.

| Default workers, up to eight | Linux Rust | Linux Blood | Windows Rust | Windows Blood |
|---|---:|---:|---:|---:|
| Scan after eviction hint | 260.49 / 15.74 | 82.94 / 15.59 | — | — |
| Warm scan | 105.23 / 15.83 | 51.29 / 13.85 | 106.85 / 19.32 | 93.68 / 16.54 |
| Unchanged scan | 5.24 / 12.04 | 3.16 / 6.04 | 29.36 / 9.52 | 27.94 / 6.57 |
| Start and list sources | 2.70 / 10.62 | 2.18 / 5.66 | 19.71 / 8.30 | 16.55 / 6.35 |
| First search | 3.80 / 11.06 | 2.71 / 6.28 | 22.28 / 8.90 | 17.98 / 6.73 |
| Repeated MCP search | 1.015 | 0.288 | 2.560 | 0.454 |
| Build thumbnails | 84.55 / 15.04 | 75.42 / 10.91 | 63.08 / 15.22 | 56.57 / 12.95 |

Scans exclude thumbnails. Warm tests read the generated files first. Linux also syncs them and requests eviction with POSIX_FADV_DONTNEED, which is advisory. No system-wide caches are flushed. The first search launches a fresh command after scanning. Repeated search averages 50 calls for `stone wall` after a warm-up in one MCP session, including JSON and pipe overhead. The table takes the median of those averages. No repeated-search memory measurement was taken.

| One worker, milliseconds | Linux Rust | Linux Blood | Windows Rust | Windows Blood |
|---|---:|---:|---:|---:|
| Scan after eviction hint | 276.53 | 277.36 | — | — |
| Warm scan | 118.70 | 79.83 | 152.14 | 176.49 |
| Unchanged scan | 5.53 | 3.12 | 37.04 | 27.70 |
| Build thumbnails | 90.35 | 85.10 | 81.29 | 64.68 |

**Before the Windows read change, serial scans were slower in Blood.** A second batch also lost, 161.69 ms versus 141.83 ms. The five-run profile puts 108.21 ms in reading and indexing versus 100.37 ms in Rust. Of that Blood time, 76.33 ms went to file reads, 26.93 to hashing and 4.57 to inspection. Directory walking took 12.35 ms versus 9.52 ms. The listing supplies names and kinds, so the scanner requests metadata per file. Full-buffer reads and metadata calls are the first places to investigate. The stage medians do not account for the whole difference. Parallel reads bring the indexing phase down to 27.87 ms versus 50.22 ms.

**Small leads changed sign across runs.** Linux serial scans after eviction were effectively tied in this batch. In an earlier five-run batch, parallel Linux thumbnails took 55.61 ms in Blood versus 51.94 in Rust, and the scan after eviction peaked at 16.01 MiB versus 15.83. Eight workers can each hold a full file buffer. Timing the thumbnail path showed 22–24 ms opening and initializing the cache and 4–12 ms committing status, compared with about 4 ms of parallel image work. The first batch now overlaps cache opening. Windows unchanged scans also lost narrowly in an earlier four-run batch, 27.57 ms versus 27.10. Keep the transaction boundaries and measure larger libraries before drawing a release conclusion.
