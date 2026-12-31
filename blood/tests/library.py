"""Compare fresh scans without logging paths, IDs, query text or library content."""
import argparse
from collections import Counter
from contextlib import closing
from pathlib import Path
import sqlite3
import sys
import tempfile

from catalog import cli
from measure import measure
from parity import stable

KEYS = {
    "sources": "id", "files": "source_id,path", "blobs": "hash",
    "pack_roots": "source_id,root", "packs": "id", "assets": "id",
    "asset_files": "asset_id,file_id",
}
# Never echo an arbitrary suffix from a library as a format.
FORMATS = set(("png jpg jpeg bmp gif hdr exr tga webp ico qoi tif tiff svg psd ase aseprite ktx2 "
               "wav mp3 ogg flac aac mid mp4 webm gltf glb fbx obj mtl blend bin "
               "ttf otf woff woff2 zip txt html md rtf pdf").split())


def fmt(ext):
    return ext if ext in FORMATS else "other"


def fields(db, table):
    return [r[1] for r in db.execute(f"PRAGMA table_info({table})") if not r[1].endswith("_at")]


def differences(db, table, keys):
    # Use the catalog indexes to keep comparison memory independent of the
    # number of file records. A change of primary key is a removal plus an add.
    cols = fields(db, table)
    key = keys.split(",")[0]
    ext = "coalesce(l.ext,r.ext)" if "ext" in cols else "'all'"
    values = [c for c in cols if c not in keys.split(",")]
    flags = "".join(f",l.{c} IS NOT r.{c}" for c in values)
    sql = (f"SELECT l.{key} IS NULL,r.{key} IS NULL,{ext}{flags} "
           f"FROM main.{table} l FULL JOIN blood.{table} r USING({keys})")
    result = Counter()
    counts = [0, 0]
    for left, right, suffix, *changed in db.execute(sql):
        counts[0] += not left
        counts[1] += not right
        if left or right:
            result["only-Blood" if left else "only-Rust", fmt(suffix) if suffix != "all" else "all"] += 1
        elif any(changed):
            for col, diff in zip(values, changed):
                if diff:
                    result[col, fmt(suffix) if suffix != "all" else "all"] += 1
    print(table, *counts)
    for (field, suffix), total in sorted(result.items()):
        print("difference", table, field, suffix, total)
    return sum(result.values())


def failures(db):
    totals = Counter()
    for ext, rust, blood, n in db.execute("""
        SELECT coalesce(l.ext,r.ext),l.thumb,r.thumb,count(*)
        FROM main.blobs l FULL JOIN blood.blobs r USING(hash)
        WHERE l.thumb=2 OR r.thumb=2 OR (l.thumb=1) IS NOT (r.thumb=1)
        GROUP BY 1,2,3"""):
        if rust == 2:
            totals[fmt(ext), "Rust-failed"] += n
        if blood == 2:
            totals[fmt(ext), "Blood-failed"] += n
        if rust == 1 and blood != 1:
            totals[fmt(ext), "lost"] += n
        if blood == 1 and rust != 1:
            totals[fmt(ext), "gained"] += n
    for (ext, label), n in sorted(totals.items()):
        print("thumbnail", ext, label, n)
    print("thumbnails Rust made and Blood missed", sum(v for (_, k), v in totals.items() if k == "lost"))


def searches(pairs):
    queries = (Path(__file__).resolve().parents[2]/"bench"/"queries.txt").read_text().splitlines()
    queries = list(dict.fromkeys(["", "coin sound", *queries]))
    total = 0
    for cmd in ("search", "packs"):
        for index, query in enumerate(queries):
            a, b = (stable(cli(binary, home, cmd, query, "--limit", "100")) for binary, home in pairs)
            changed = Counter()
            if a["total"] != b["total"]:
                changed["total"] += 1
            first = None
            for rank in range(max(len(a["items"]), len(b["items"]))):
                if rank >= min(len(a["items"]), len(b["items"])):
                    changed["missing"] += 1
                else:
                    x, y = a["items"][rank], b["items"][rank]
                    for key in x.keys() | y.keys():
                        if key not in x or key not in y or x[key] != y[key]:
                            changed[key] += 1
                if any(k != "total" for k in changed) and first is None:
                    first = rank+1
            for field, n in sorted(changed.items()):
                print("query", cmd, index, "first", first, "field", field, n)
                total += n
    print("ordered lists", len(queries)*2, "differences", total)
    return total


def compare(pairs):
    with closing(sqlite3.connect((pairs[0][1]/"catalog.sqlite").as_uri()+"?mode=ro", uri=True)) as db:
        db.execute("ATTACH DATABASE ? AS blood", ((pairs[1][1]/"catalog.sqlite").as_uri()+"?mode=ro",))
        db.execute("PRAGMA query_only=ON")
        count = sum(differences(db, table, keys) for table, keys in KEYS.items())
        failures(db)
    return count + searches(pairs)


def report(label, elapsed, peak, data):
    thumbs = data.get("thumbnails", {})
    print(label, "wall ms", round(elapsed, 2), "peak MiB", round(peak, 2),
          "wall excluding thumbnails ms", round(elapsed-1000*thumbs.get("seconds", 0), 2))
    for i, scan in enumerate(data["scans"]):
        print("source", i, "entries", scan["entries"], "read errors", scan["read_errors"],
              "archives", scan["zips_listed"], "archive errors", scan["zip_errors"])
        for stage, seconds in sorted(scan["seconds"].items()):
            print("stage ms", stage, round(seconds*1000, 2))
    if thumbs:
        print("thumbnails ms", round(thumbs["seconds"]*1000, 2), "made", thumbs["made"],
              "failed", thumbs["failed"], "bytes", thumbs["bytes_written"])
        for kind, (count, seconds) in sorted(thumbs["by_kind"].items()):
            print(kind, count, "worker ms", round(1000*seconds, 2))


def run(binaries, sources, jobs, reverse, index_only=False):
    with tempfile.TemporaryDirectory() as temp:
        pairs = list(zip(binaries, (Path(temp)/"rust", Path(temp)/"blood")))
        reports = {}
        for i in ([1, 0] if reverse else [0, 1]):
            binary, home = pairs[i]
            for source in sources:
                cli(binary, home, "add", source)
            args = ["scan", "-j", str(jobs[i])]
            if index_only:
                args.append("--no-thumbs")
            reports[i] = measure(binary, home, *args, quiet=True)
            report(["Rust", "Blood"][i], *reports[i])
        scan_diffs = 0
        if len(reports[0][2]["scans"]) != len(reports[1][2]["scans"]):
            print("difference in source counts")
            scan_diffs += 1
        for n, (a, b) in enumerate(zip(reports[0][2]["scans"], reports[1][2]["scans"])):
            for scope in ("scan", "walk"):
                x, y = (r["walk"] if scope == "walk" else r for r in (a, b))
                for field in sorted(x.keys() | y.keys()):
                    if field not in ("source", "walk", "seconds") and x.get(field) != y.get(field):
                        # The scan counters are numbers and flags. Do not print
                        # a newly introduced string field from either program.
                        counters = [v if isinstance(v, (bool, int)) else "-" for v in (x.get(field), y.get(field))]
                        print("difference", n, scope, field, *counters)
                        scan_diffs += 1
        return scan_diffs + compare(pairs)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rust", type=Path)
    parser.add_argument("blood", type=Path)
    parser.add_argument("folders", type=Path, nargs="+")
    parser.add_argument("--rounds", type=int, default=1)
    parser.add_argument("--serial-reference", action="store_true",
                        help="also compare a one-worker Rust index to an eight-worker Blood index")
    args = parser.parse_args()
    binaries = (args.rust.resolve(), args.blood.resolve())
    if args.rounds < 1 or not all(p.is_dir() for p in args.folders):
        raise ValueError()
    scratch = Path(tempfile.gettempdir()).resolve()
    if any(scratch.is_relative_to(source.resolve()) for source in args.folders):
        raise ValueError()
    diffs = 0
    for i in range(args.rounds):
        print("round", i+1, "workers 8/8", flush=True)
        diffs += run(binaries, args.folders, (8, 8), i % 2)
    if args.serial_reference:
        print("index only, workers 1/8", flush=True)
        diffs += run(binaries, args.folders, (1, 8), False, True)
    return bool(diffs)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as error:
        # The command line, stderr, exception and traceback can include paths.
        print("comparison failed", type(error).__name__, file=sys.stderr)
        sys.exit(2)
