"""Compare isolated catalogs without printing any source paths, filenames, IDs or images."""
from contextlib import closing
import hashlib
import io
import json
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile

from fixtures import fixture
from parity import stable


def cli(binary, home, *args):
    p = subprocess.run([binary, "--home", home, *args], capture_output=True)
    if p.returncode:
        raise RuntimeError(f"{home.name} {args[0]} exited {p.returncode}")
    return json.loads(p.stdout)


def rows(home, table, keys):
    with closing(sqlite3.connect(home/"catalog.sqlite")) as c:
        cols = [row[1] for row in c.execute(f"PRAGMA table_info({table})")
                if row[1] not in {"updated_at", "added_at", "scanned_at"}]
        columns = ",".join(keys+cols)
        result = {}
        for row in c.execute(f"SELECT {columns} FROM {table}"):
            result[row[:len(keys)]] = dict(zip(cols, row[len(keys):]))
        return result


def compare_tables(homes):
    diff = 0
    for table, keys in [("sources", ["id"]), ("files", ["source_id", "path"]), ("blobs", ["hash"]),
                        ("pack_roots", ["source_id", "root"]), ("packs", ["id"]), ("assets", ["id"]),
                        ("asset_files", ["asset_id", "file_id"])]:
        left, right = (rows(home, table, keys) for home in homes)
        print(table, len(left), len(right))
        for i, key in enumerate(sorted(left.keys() | right.keys())):
            if key not in left or key not in right:
                print(table, i, "only in", "Blood" if key in right else "Rust")
                diff += 1
                continue
            for col, value in left[key].items():
                other = right[key][col]
                if value != other:
                    print(table, i, col, "different")
                    diff += 1
    return diff


def pixels(home, sail_rgb):
    from PIL import Image
    with closing(sqlite3.connect(home/"thumbs.sqlite")) as c:
        c.execute("ATTACH DATABASE ? AS catalog", (str(home/"catalog.sqlite"),))
        output = {}
        models = 0
        for key, w, h, data, kind in c.execute(
                "SELECT t.hash,t.width,t.height,t.data,b.kind FROM thumbs t JOIN catalog.blobs b USING(hash)"):
            rgba = Image.open(io.BytesIO(data)).convert("RGBA").tobytes()
            if kind == "model":
                # The fixture has one textured triangle. Validate the RGB
                # under each renderer's light, then compare alpha exactly.
                models += 1
                assert any(rgba[3::4])
                assert all(rgba[i:i+3] == sail_rgb for i in range(0, len(rgba), 4) if rgba[i+3])
                rgba = rgba[3::4]
            output[key] = (w, h, hashlib.sha256(rgba).digest())
        assert models == 1
        return output


def compare(binaries, base, sources):
    generated = not sources
    if generated:
        fixture(base/"generated", large=True)
        sources = [base/"generated"]
    homes = [base/"rust", base/"blood"]
    pairs = list(zip(binaries, homes))
    for (binary, home), workers in zip(pairs, [1, 8]):
        for folder in sources:
            cli(binary, home, "add", folder, *(["--exclude", "Excluded"] if generated else []))
        cli(binary, home, "scan", "--no-thumbs", "-j", str(workers))
    diff = compare_tables(homes)
    queries = Path(__file__).resolve().parents[2]/"bench"/"queries.txt"
    for cmd in ["packs", "search"]:
        for i, query in enumerate([""] + queries.read_text().splitlines()):
            a, b = [stable(cli(binary, home, cmd, query, "--limit", "100")) for binary, home in pairs]
            if a["total"] != b["total"]:
                print(cmd, i, "total differs")
                diff += 1
            for rank in range(max(len(a["items"]), len(b["items"]))):
                if rank >= min(len(a["items"]), len(b["items"])):
                    print(cmd, i, rank, "missing result")
                    diff += 1
                    continue
                x, y = [res["items"][rank] for res in [a, b]]
                for k in sorted(x.keys() | y.keys()):
                    if k not in x or k not in y or x[k] != y[k]:
                        print(cmd, i, rank, k, "different")
                        diff += 1
    if generated:
        for binary, home in pairs:
            report = cli(binary, home, "thumbs")
            print(home.name, report["made"], "made", report["failed"], "failed", report["bytes_written"], "bytes")
            assert report["made"] == 260 and report["failed"] == 0
        a, b = pixels(homes[0], bytes([2, 0, 36])), pixels(homes[1], bytes([2, 0, 49]))
        print("Model RGB checked separately for Rust and studio light")
        for i, key in enumerate(sorted(a.keys() | b.keys())):
            if a.get(key) != b.get(key):
                print("thumbnail", i, "dimensions or pixels differ")
                diff += 1
    print(diff, "differences")
    return diff


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        binaries = [Path(x).resolve() for x in sys.argv[1:3]]
        sys.exit(bool(compare(binaries, Path(temp), sys.argv[3:])))
