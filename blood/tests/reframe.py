"""Review cached models in a scratch catalog. Fixtures are written before registration."""
from contextlib import closing
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile
import time
import zipfile

from catalog import cli
from fixtures import png


TRIANGLE = b"v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n"


def snapshot(cache):
    return dict(cache.execute("SELECT hash,data FROM thumbs"))


def test(binary):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        source = root/"library"
        home = root/"catalog"
        source.mkdir()
        (source/"plain.obj").write_bytes(TRIANGLE)
        (source/"still.png").write_bytes(png(31))
        with zipfile.ZipFile(source/"models.zip", "w", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("Kit/simple.obj", TRIANGLE+b"# zip\n")

        def run(*args):
            return cli(binary, home, *args)

        run("add", source)
        run("scan")
        assert run("reframe") == dict(checked=0, made=0, failed=0)
        with closing(sqlite3.connect(home/"catalog.sqlite")) as db, \
                closing(sqlite3.connect(home/"thumbs.sqlite")) as cache:
            assert cache.execute("SELECT count(*) FROM model_frames").fetchone() == (2,)
            # A legacy cache has no markers. Poison the bytes so even an
            # identical re-render would be visible to the test.
            cache.execute("DROP TABLE model_frames")
            cache.execute("UPDATE thumbs SET data=x'01'")
            cache.commit()
            before = snapshot(cache)
            assert len(before) == 3
            assert run("scan")["thumbnails"]["made"] == 0
            assert cache.execute("SELECT count(*) FROM model_frames").fetchone() == (0,)
            original, = db.execute("SELECT path FROM sources").fetchone()
            db.execute("UPDATE sources SET path=path||'missing'")
            db.commit()
            assert run("reframe") == dict(checked=0, made=0, failed=0)
            db.execute("UPDATE sources SET path=?", (original,))
            db.execute("UPDATE files SET mtime=mtime-1 WHERE path='plain.obj'")
            db.commit()
            assert run("reframe") == dict(checked=1, made=0, failed=1)
            db.execute("UPDATE files SET mtime=mtime+1 WHERE path='plain.obj'")
            db.commit()
            assert run("reframe") == dict(checked=1, made=0, failed=0)
            assert run("reframe") == dict(checked=0, made=0, failed=0)
            assert snapshot(cache) == before
            assert db.execute("SELECT count(*) FROM blobs WHERE thumb=1").fetchone() == (3,)
        print("Fresh, old, zipped, offline, stale and unchanged model pictures passed")


def steps(plate):
    # A single mesh with 12 steps and an optional oversize flat quad.
    parts = [(i/12, i/12, 0, .1, 1) for i in range(12)]
    if plate:
        parts.append((-20, 0, -20, 40, 40))
    lines = []
    for x, y, z, w, d in parts:
        for a, b in ((x, z), (x+w, z), (x+w, z+d), (x, z+d)):
            lines.append(f"v {a} {y} {b}")
        lines.extend(("f -4 -3 -2", "f -4 -2 -1"))
    return ("\n".join(lines)+"\n").encode()


def replacement(binary):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        source, home = root/"library", root/"catalog"
        source.mkdir()
        (source/"clean.obj").write_bytes(steps(False))
        with zipfile.ZipFile(source/"kit.zip", "w", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("Pack/plate.obj", steps(True))
        cli(binary, home, "add", source)
        result = cli(binary, home, "scan")
        assert result["thumbnails"]["made"] == 2
        items = cli(binary, home, "search")["items"]
        hashes = {Path(item["path"]).name: bytes.fromhex(item["thumb"]) for item in items}
        plate, clean = hashes["plate.obj"], hashes["clean.obj"]
        with closing(sqlite3.connect(home/"thumbs.sqlite")) as cache:
            original = snapshot(cache)
            assert original[clean] == original[plate]
            cache.execute("DELETE FROM model_frames")
            cache.execute("UPDATE thumbs SET data=x'00'")
            cache.commit()
            assert cli(binary, home, "reframe") == dict(checked=2, made=1, failed=0)
            assert snapshot(cache) == {clean: b"\0", plate: original[plate]}
            assert cli(binary, home, "reframe") == dict(checked=0, made=0, failed=0)
        print("Only the archived model with a plate changed, matching the clean model")


def interrupted(binary):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        source, home = root/"library", root/"catalog"
        source.mkdir()
        with zipfile.ZipFile(source/"shapes.zip", "w", zipfile.ZIP_DEFLATED) as archive:
            for i in range(800):
                archive.writestr(f"Kit/item{i}x.obj", TRIANGLE+f"# {i}\n".encode())
        cli(binary, home, "add", source)
        cli(binary, home, "scan", "-j", "2")
        with closing(sqlite3.connect(home/"thumbs.sqlite")) as cache:
            cache.execute("DELETE FROM model_frames")
            cache.commit()
            before = snapshot(cache)
            assert len(before) == 800
            p = subprocess.Popen([binary, "--home", home, "reframe"], stdout=subprocess.PIPE)
            deadline = time.monotonic()+30
            try:
                while p.poll() is None and time.monotonic() < deadline:
                    if cache.execute("SELECT count(*) FROM model_frames").fetchone()[0] > 5:
                        break
                    time.sleep(.001)
            finally:
                if p.poll() is None:
                    p.kill()
                p.wait(timeout=10)
            done, = cache.execute("SELECT count(*) FROM model_frames").fetchone()
            assert 0 < done < len(before)
            assert cli(binary, home, "reframe") == dict(checked=len(before)-done, made=0, failed=0)
            assert snapshot(cache) == before
            assert cache.execute("PRAGMA integrity_check").fetchone() == ("ok",)
            print("Stopped after", done, "checks, resumed only the remaining", len(before)-done)


if __name__ == "__main__":
    binary = Path(sys.argv[1]).resolve()
    test(binary)
    replacement(binary)
    interrupted(binary)
