#!/usr/bin/env bash
# Reproducible benchmark: first scan, thumbnails, no-change rescans, query latency, idle RAM.
#
#   bench/run.sh <library folder> [--exclude <relative path>]...
#
# It times blood/build/autoasset, which blood/window/build makes, or the program that AUTOASSET names.
# Everything is written under bench/out/ (ignored by git). The library is only read.
# Runs at the lowest CPU priority with 8 worker threads, inside an 8 GiB memory cap.
set -euo pipefail

lib=${1:?usage: bench/run.sh <library folder> [--exclude <relative path>]...}
shift
repo=$(cd "$(dirname "$0")/.." && pwd)
out=$repo/bench/out
home=$out/home
bin=${AUTOASSET:-$repo/blood/build/autoasset}
threads=${THREADS:-8}
mem=${MEMORY_MAX:-8G}
port=${PORT:-7979}

[[ -x $bin ]] || { echo "no program at $bin: run window/build in blood/ first" >&2; exit 1; }
rm -rf "$out"
mkdir -p "$out"

# Run a command at low priority, in a memory cap, and record its time and peak memory.
measure() {
  local name=$1
  shift
  systemd-run --user --scope --quiet -p MemoryMax="$mem" -p MemorySwapMax=0 \
    nice -n 19 /usr/bin/time -v -o "$out/$name.time" "$@" >"$out/$name.json"
  awk -F': ' '/Elapsed/ {t=$2} /Maximum resident/ {m=$2} END {printf "%-14s wall %s  peak RSS %.0f MiB\n", "'"$name"'", t, m/1024}' "$out/$name.time"
}

{
  echo "machine: $(hostname), $(lscpu | sed -n 's/^Model name: *//p'), $(nproc) threads, $(free -g | awk '/Mem:/ {print $2}') GiB RAM"
  echo "library: $lib ($(findmnt -no FSTYPE,SOURCE -T "$lib"))"
  echo "program: $("$bin" --version), sha256 $(sha256sum "$bin" | cut -c1-12), $threads worker threads, nice 19"
  echo "date: $(date -Iseconds)"
} | tee "$out/machine.txt"

"$bin" --home "$home" add "$lib" "$@" >/dev/null

measure scan "$bin" --home "$home" scan -j "$threads" --no-thumbs
measure thumbs "$bin" --home "$home" thumbs -j "$threads"
for i in 1 2 3; do
  measure "rescan-$i" "$bin" --home "$home" scan -j "$threads" --no-thumbs
done

"$bin" --home "$home" overview >"$out/overview.json"
"$bin" --home "$home" bench-queries --queries "$repo/bench/queries.txt" --runs 10 | tee "$out/queries.json"

# Idle RAM of the HTTP server, after it has answered a grid page, a pack list and 500 thumbnails.
"$bin" --home "$home" serve --no-index --addr "127.0.0.1:$port" >/dev/null 2>&1 &
pid=$!
trap 'kill $pid 2>/dev/null || true' EXIT
for _ in $(seq 50); do curl -sf "http://127.0.0.1:$port/v1/status" >/dev/null && break; sleep 0.1; done
cold=$(grep VmRSS /proc/$pid/status | awk '{print $2}')
curl -sf "http://127.0.0.1:$port/v1/overview" >/dev/null
curl -sf "http://127.0.0.1:$port/v1/packs?limit=200" >/dev/null
curl -sf "http://127.0.0.1:$port/v1/assets?limit=500" |
  python3 -I -c 'import json,sys; print(json.dumps([a["thumb"] for a in json.load(sys.stdin)["items"] if a.get("thumb")]))' |
  curl -sf -X POST -H 'content-type: application/json' --data-binary @- "http://127.0.0.1:$port/v1/thumbs" >/dev/null
sleep 2
warm=$(grep VmRSS /proc/$pid/status | awk '{print $2}')
kill $pid
printf 'serve --no-index idle RSS: %d MiB at start, %d MiB after browsing\n' $((cold / 1024)) $((warm / 1024)) | tee "$out/idle.txt"

# The same with the indexer on: idle RSS once its startup rescan has finished.
"$bin" --home "$home" serve --addr "127.0.0.1:$port" -j "$threads" >/dev/null 2>&1 &
pid=$!
for _ in $(seq 50); do curl -sf "http://127.0.0.1:$port/v1/status" >/dev/null && break; sleep 0.1; done
for _ in $(seq 600); do
  curl -sf "http://127.0.0.1:$port/v1/status" | grep -q '"busy":false' && break
  sleep 1
done
sleep 5
idle=$(grep VmRSS /proc/$pid/status | awk '{print $2}')
peak=$(grep VmHWM /proc/$pid/status | awk '{print $2}')
kill $pid
printf 'serve idle RSS after its rescan: %d MiB (peak during the rescan %d MiB)\n' $((idle / 1024)) $((peak / 1024)) | tee -a "$out/idle.txt"
du -sh "$home"/* | tee "$out/disk.txt"
