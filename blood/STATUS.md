# Autoasset in Blood 0.0.28

The headless port runs on x86-64 Linux and Windows. Rust 0.1.1 remains the product. The port still loses some measurements, and the comparisons below cover a sample. The window is separate.

## Build and try it

From this directory, with Blood 0.0.28 and a C compiler installed, use a fresh catalog outside every source.

```sh
BLOOD_JOBS=6 nice -n 19 blood build --release -o autoasset
export AUTOASSET_HOME="$(mktemp -d)"
./autoasset add /path/to/read-only-library
nice -n 19 ./autoasset scan -j 8
./autoasset search stone wall
./autoasset mcp
```

The program requires an explicit `--home` or `AUTOASSET_HOME`. Keep the two implementations in separate homes. The command, MCP over standard input and HTTP use the same catalog code. Run `./autoasset serve --no-index` to serve an existing catalog without starting a scan, or omit the flag for background indexing. Keep the unauthenticated service on loopback. It can read files and write exports.

Windows was built with `blood build --release --emit ir --target x86_64-pc-windows-msvc -o ir` on Linux. Copy that output to Windows and run the generated `bootstrap.ps1` with clang and the MSVC build tools available. Set `CC` to clang and `BLOOD_JOBS` to 5. The result is `blood0.exe`. All Windows checks ran without a window.

[Auto parts 0.1.8](parts/NOTICE.md) supplies the model and audio readers. [BLAKE3 1.8.9](c/blake3/NOTICE.md) hashes file buffers. Both are source copies with notices. SQLite 3.55.0 builds with FTS5. The lockfile pins the Blood packages. The CPU renderer needs no GPU. EXR, Radiance HDR and bitmap-backed ICO thumbnails require FFmpeg on PATH. PNG-backed icons decode directly. Only the optional provider command uses curl, with credentials supplied at runtime.

## Reproduce the comparison

Build the reference from the repository root with `CARGO_PROFILE_RELEASE_DEBUG=0 nice -n 19 cargo build --release -j 6 -p autoasset`. Point `R` at that executable and `B` at the Blood build, using absolute paths. Run these from this directory with Python 3.11 or newer. The pixel checks use Pillow with WebP support. All scripts create disposable sources and catalogs unless source directories are explicitly supplied to the catalog comparison.

```sh
BLOOD_JOBS=5 nice -n 19 blood test
check_autoasset() {
    systemd-run --user --scope --quiet -p MemoryMax=2G -p MemorySwapMax=0 nice -n 19 python3 "$@"
}
check_autoasset tests/catalog.py "$R" "$B"
check_autoasset tests/parity.py "$R" "$B"
check_autoasset tests/models.py "$R" "$B"
check_autoasset tests/formats.py "$R" "$B"
check_autoasset tests/engine.py "$B"
check_autoasset tests/interrupt.py "$B"
check_autoasset tests/provider.py "$B"
check_autoasset ../tests/catalog_paths.py "$B"
check_autoasset tests/measure.py "$R" "$B" 5 --profile
```

On Windows use `python -X utf8` in place of the Linux scope. The provider stand-in is Linux only. The Windows path test uses a 0.1.0 reference to create an old catalog. For this run a local build supplied that executable in place of the test's release download.

- **Catalog and search.** Append one or more source directories to the catalog command to compare real folders read-only. It reports every differing row or field by ordinal, including each query and rank, without printing paths or images. It compares counts and the first 100 ordered results for the empty query and all 40 benchmark queries in both packs and assets. Generated inputs gave 401 files, 393 blobs, 7 packs, 388 assets and 392 memberships. All IDs, fields and 82 lists matched.
- **Three read-only source samples.** Both programs found 2,704 files, 1,219 blobs, 19 packs, 1,153 assets and 1,836 memberships. All IDs and 82 ranked lists matched. Eight fields differed on one cyclic glTF. Rust traverses the same nodes up to a depth limit, counting one triangle 33 times. Blood leaves the six mesh statistics and two corresponding asset fields unknown. This avoids publishing inflated counts.
- **Duplicate ordering.** The reference scan uses one worker. With four Rust workers, duplicate pack completion order changed 10 of 41 pack result lists in one run. Blood reads with eight workers and writes in sorted order, so scheduling does not decide which copy wins. Performance measurements use equal worker settings.
- **Clients.** The compared commands, four text views, five MCP tools and 14 HTTP routes matched on both systems, including notes, materialization, missing IDs and thumbnail batches. The comparison checks return codes and parsed JSON, normalizes home paths and omits timestamps, phase durations and compressed byte counts. It checks PNG signatures and WebP framing independently of the pixel comparison. Help, all invalid invocations and exact JSON formatting are outside this guarantee. Dry runs were compared before thumbnails existed. Provider requests and reversions were exercised with an offline curl stand-in only.
- **Pictures.** All 260 generated thumbnails matched in dimensions and decoded RGBA on Linux, including textured OBJ and a waveform. Cache payloads totaled 43,968 bytes in Rust and 17,140 in Blood. Separate FBX, GLB, glTF with a sidecar, resized PNG, TGA, two ICO variants, EXR and HDR fixtures matched pixels on Linux. Windows checked creation and catalog metadata. These scenes leave complex materials, transparency and unusual encodings unproven.
- **Recovery.** Both systems passed termination during catalog writes at 64 KiB, 1 MiB and 4 MiB of WAL growth while indexing a 16,000-member archive. On reopen the old rows, notes and search results survived, SQLite and FTS integrity checks passed, and a retry committed the new rows. A separate kill after 1 MiB of thumbnail WAL growth preserved the catalog and a retry completed all 256 thumbnails. These are process termination tests. They do not simulate storage failure or power loss.
- **Limits.** Loose files over 256 MiB are hashed in chunks without full inspection. In-memory member reads, exports and file responses are limited to 256 MiB. Scene rendering accepts up to one million triangles and waveform decoding is capped at 16 million samples.

## Measurements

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

**Windows serial scans are slower in Blood.** A second batch also lost, 161.69 ms versus 141.83 ms. The five-run profile puts 108.21 ms in reading and indexing versus 100.37 ms in Rust. Of that Blood time, 76.33 ms went to file reads, 26.93 to hashing and 4.57 to inspection. Directory walking took 12.35 ms versus 9.52 ms. The listing supplies names and kinds, so the scanner requests metadata per file. Full-buffer reads and metadata calls are the first places to investigate. The stage medians do not account for the whole difference. Parallel reads bring the indexing phase down to 27.87 ms versus 50.22 ms.

**Small leads changed sign across runs.** Linux serial scans after eviction were effectively tied in this batch. In an earlier five-run batch, parallel Linux thumbnails took 55.61 ms in Blood versus 51.94 in Rust, and the scan after eviction peaked at 16.01 MiB versus 15.83. Eight workers can each hold a full file buffer. Timing the thumbnail path showed 22–24 ms opening and initializing the cache and 4–12 ms committing status, compared with about 4 ms of parallel image work. The first batch now overlaps cache opening. Windows unchanged scans also lost narrowly in an earlier four-run batch, 27.57 ms versus 27.10. Keep the transaction boundaries and measure larger libraries before drawing a release conclusion.
