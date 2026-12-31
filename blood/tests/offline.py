"""Simulate drive changes by changing only a disposable catalog's source path."""
from contextlib import closing
from pathlib import Path
import sqlite3
import sys
import tempfile

from catalog import cli
from fixtures import png


def test(binary, reference=False):
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        first, second, empty = root/"first", root/"second", root/"empty"
        home = root/"catalog"
        for d in (first, second, empty):
            d.mkdir()
        (first/"island.png").write_bytes(png(1))
        (first/"sky.png").write_bytes(png(2))
        (second/"shared.png").write_bytes(png(2))
        (second/"lake.png").write_bytes(png(3))

        def run(*args):
            return cli(binary, home, *args)

        src = run("add", first)
        path = src["path"]
        original = run("scan", "--no-thumbs")["scans"][0]
        asset, = run("search", "island")["items"]
        run("annotate", asset["id"], "--description", "Keepsake")
        run("add", second)

        def point_at(name):
            with closing(sqlite3.connect(home/"catalog.sqlite")) as db:
                db.execute("UPDATE sources SET path=?,scanned_at=1 WHERE id=?",
                           (path.removesuffix("first")+name, src["source"]))
                db.commit()

        point_at("unmounted")
        report = run("scan")
        missing, live = report["scans"]
        assert missing["walk"]["files_seen"] == 0 and missing["walk"]["unreadable"] == 1
        assert run("search", "lake")["total"] == 1
        print("Reference" if reference else "Blood", "deleted files", missing["deleted_files"],
              "retained annotated assets", run("search", "keepsake")["total"],
              "new files in second source", live["new_files"])
        if reference:
            return
        assert missing["deleted_files"] == 0 and missing["packs"] == original["packs"]
        assert missing["assets_total"] == 2 and live["new_files"] == 2 and live["assets_total"] == 3
        assert run("search", "keepsake")["items"][0]["id"] == asset["id"]
        assert report["thumbnails"]["made"] == 2 and report["thumbnails"]["failed"] == 0
        assert run("thumbs")["failed"] == 0
        with closing(sqlite3.connect(home/"catalog.sqlite")) as db:
            assert db.execute("SELECT scanned_at FROM sources WHERE id=?", (src["source"],)).fetchone() == (1,)
            assert db.execute("SELECT count(*) FROM blobs WHERE thumb=0").fetchone() == (1,)

        point_at("first")
        restored = run("scan")
        assert restored["scans"][0]["files_read"] == 0
        assert restored["thumbnails"]["made"] == 1
        assert run("search", "keepsake")["items"][0]["id"] == asset["id"]

        point_at("empty")
        cleared = run("scan", "--no-thumbs")["scans"][0]
        assert cleared["walk"]["unreadable"] == 0 and cleared["deleted_files"] == 2
        assert run("search", "island")["total"] == 0 and run("search")["total"] == 2
        print("Offline source, live duplicate, pending thumbnail, reconnect and empty folder passed")


if __name__ == "__main__":
    if len(sys.argv) == 3:
        test(Path(sys.argv[1]).resolve(), reference=True)
    test(Path(sys.argv[-1]).resolve())
