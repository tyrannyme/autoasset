"""Terminate just our scanner, after SQLite has spilled dirty pages to its WAL."""
from contextlib import closing
import hashlib
import json
from pathlib import Path
import random
import sqlite3
import struct
import subprocess
import sys
import tempfile
import time
import zipfile

from fixtures import fixture


def snapshot(db):
    with closing(sqlite3.connect(db)) as c:
        assert c.execute("PRAGMA integrity_check").fetchall() == [("ok",)]
        for table in ["assets_fts", "packs_fts"]:
            c.execute(f"INSERT INTO {table}({table}) VALUES('integrity-check')")
        c.rollback()
        return {name: hashlib.sha256(repr(c.execute(
            f"SELECT * FROM {name} ORDER BY 1,2").fetchall()).encode()).digest()
                for name in ("sources", "packs", "pack_roots", "pack_assets", "files", "assets", "asset_files",
                             "blobs", "notes", "assets_fts", "packs_fts")}


def stop_at(command, wal, threshold):
    p = subprocess.Popen(command, stdout=subprocess.PIPE)
    deadline = time.monotonic()+90
    try:
        while p.poll() is None and time.monotonic() < deadline:
            try:
                n = wal.stat().st_size
            except FileNotFoundError:
                n = 0
            if n >= threshold:
                break
            time.sleep(.001)
        else:
            raise AssertionError(f"missed write at {threshold} bytes, exit {p.poll()}")
    finally:
        if p.poll() is None:
            p.kill()
        p.wait(timeout=10)
    return n


def cache_test(binary):
    # Incompressible pixels force dirty pages out before the first cache batch commits.
    with tempfile.TemporaryDirectory() as temp:
        base = Path(temp)
        src, home = base/"images", base/"catalog"
        src.mkdir()
        rng = random.Random(32)
        header = struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, 176, 176, 24, 32)
        for i in range(256):
            (src/f"image{i}x.tga").write_bytes(header+rng.randbytes(176*176*3))
        cmd = [binary, "--home", home]
        subprocess.check_output([*cmd, "add", src])
        subprocess.check_output([*cmd, "scan", "--no-thumbs"])
        before = snapshot(home/"catalog.sqlite")
        args = [*cmd, "thumbs", "-j", "2"]
        n = stop_at(args, home/"thumbs.sqlite-wal", 1048576)
        assert snapshot(home/"catalog.sqlite") == before
        with closing(sqlite3.connect(home/"thumbs.sqlite")) as c:
            assert c.execute("PRAGMA integrity_check").fetchall() == [("ok",)]
            assert c.execute("SELECT count(*) FROM thumbs").fetchone() == (0,)
        result = json.loads(subprocess.check_output(args))
        assert result["made"] == 256 and result["failed"] == 0, result
        print("Cache recovered and rebuilt after termination at", n, "WAL bytes")


def test(binary):
    with tempfile.TemporaryDirectory() as temp:
        base = Path(temp)
        home = base/"catalog"
        db = home/"catalog.sqlite"
        wal = home/"catalog.sqlite-wal"
        cmd = [binary, "--home", home]

        def run(*args):
            return json.loads(subprocess.check_output([*cmd, *args]))

        fixture(base/"small")
        run("add", base/"small", "--exclude", "Excluded")
        run("scan", "--no-thumbs")
        asset = run("search")["items"][0]["id"]
        run("annotate", asset, "--description", "Keep me")
        extra = base/"extra"
        extra.mkdir()
        with zipfile.ZipFile(extra/"pack.zip", "w") as z:
            for i in range(16000):
                z.writestr("Kit/" + "x"*700 + f"/item{i:05}a.png", b"pixel")
        run("add", extra)
        before = snapshot(db)
        for threshold in (65536, 1048576, 4194304):
            n = stop_at([*cmd, "scan", "--no-thumbs", "-j", "2"], wal, threshold)
            assert snapshot(db) == before
            assert run("search", "keep")["items"][0]["id"] == asset
            print("Recovered after termination at", n, "WAL bytes", flush=True)
        result = run("scan", "--no-thumbs", "-j", "2")
        assert result["scans"][1]["new_files"] >= 16000, result
        assert snapshot(db) != before
        print("Clean retry committed and passed integrity checks")


if __name__ == "__main__":
    test(Path(sys.argv[1]).resolve())
    cache_test(Path(sys.argv[1]).resolve())
