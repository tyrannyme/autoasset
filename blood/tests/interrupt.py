"""Terminate just our scanner, after SQLite has spilled dirty pages to its WAL."""
from contextlib import closing
import hashlib
import json
from pathlib import Path
import sqlite3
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
                for name in ("sources", "packs", "pack_roots", "files", "assets", "asset_files",
                             "blobs", "notes", "assets_fts", "packs_fts")}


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
            p = subprocess.Popen([*cmd, "scan", "--no-thumbs", "-j", "2"], stdout=subprocess.PIPE)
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
            assert snapshot(db) == before
            assert run("search", "keep")["items"][0]["id"] == asset
            print("Recovered after termination at", n, "WAL bytes", flush=True)
        result = run("scan", "--no-thumbs", "-j", "2")
        assert result["scans"][1]["new_files"] >= 16000, result
        assert snapshot(db) != before
        print("Clean retry committed and passed integrity checks")


if __name__ == "__main__":
    test(Path(sys.argv[1]).resolve())
