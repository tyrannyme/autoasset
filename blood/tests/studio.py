"""Exercise a one-time studio lighting upgrade on a disposable catalog."""
from contextlib import closing
from pathlib import Path
import sqlite3
import sys
import tempfile

from catalog import cli
from fixtures import fixture


def test(binary):
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        src, home = root/"library", root/"catalog"
        fixture(src)
        cli(binary, home, "add", src)
        cli(binary, home, "scan")
        with closing(sqlite3.connect(home/"catalog.sqlite")) as db:
            model, = db.execute("SELECT hash FROM blobs WHERE kind='model' AND thumb=1").fetchone()
            db.execute("DELETE FROM meta WHERE key='model_light'")
            db.commit()

        with closing(sqlite3.connect(home/"thumbs.sqlite")) as cache:
            before = dict(cache.execute("SELECT hash,data FROM thumbs"))
            cache.execute("UPDATE thumbs SET data=x'00' WHERE hash=?", (model,))
            cache.commit()
            assert cli(binary, home, "thumbs", "--kind", "image")["made"] == 0
            assert cache.execute("SELECT data FROM thumbs WHERE hash=?", (model,)).fetchone() == (b"\0",)
            report = cli(binary, home, "scan")["thumbnails"]
            assert report["made"] == 1 and report["failed"] == 0 and list(report["by_kind"]) == ["model"]
            assert dict(cache.execute("SELECT hash,data FROM thumbs")) == before
            assert cli(binary, home, "thumbs")["made"] == 0
            print("Studio upgrade replaced just the model and ran once")


if __name__ == "__main__":
    test(Path(sys.argv[1]).resolve())
