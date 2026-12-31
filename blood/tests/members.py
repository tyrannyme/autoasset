"""Shared files, scoped licenses and paths, database-only repair and stable search pages."""
from contextlib import closing
from pathlib import Path
import sqlite3
import sys
import tempfile
import wave

from catalog import cli
from fixtures import png
from pack_pages import check
from parity import server


def test(binary):
    with tempfile.TemporaryDirectory() as tmp:
        base = Path(tmp)
        home = base/"catalog"
        left, right = base/"Preferred Kit", base/"Other"
        left.mkdir()
        (right/"tiles").mkdir(parents=True)
        (left/"sprite.png").write_bytes(png(1))
        (left/"mirror.png").write_bytes(png(1))
        (right/"tiles"/"sun.png").write_bytes(png(1))
        (right/"license.txt").write_text("CC0 public domain dedication")
        (right/"unknown.wav").write_bytes(b"no duration")
        for name, seconds in [("phrase", 29), ("song", 30)]:
            with wave.open(str(right/(name+".wav")), "wb") as wav:
                wav.setparams((1, 1, 8000, 0, "NONE", ""))
                wav.writeframes(bytes(8000 * seconds))

        def run(*args):
            return cli(binary, home, *args)

        a = run("add", left)
        run("add", right)
        run("scan", "--no-thumbs")
        row, = run("search", "--kind", "image")["items"]
        preferred = row["pack"]["id"]
        assert row["license"] is None
        free, = run("search", "--license", "free", "--kind", "image")["items"]
        other = free["pack"]["id"]
        assert preferred != other and free["id"] == row["id"]
        assert free["path"] == "tiles/sun.png" and free["license"] == "CC0-1.0"
        assert run("search", "--pack", other, "--kind", "image")["items"] == [free]
        assert run("search", "--pack", preferred, "--license", "free")["total"] == 0
        assert run("counts", "--pack", other) == dict(total=4, image=1, audio=2, music=1,
                                                     font=0, video=0, model=0)
        assert run("search", "--kind", "audio", "--max-duration", "29.999")["total"] == 2
        assert run("search", "--max-duration", "0")["total"] == 1
        check(binary, home)
        with closing(sqlite3.connect(home/"catalog.sqlite")) as db:
            db.executescript("""DELETE FROM meta WHERE key='pack_members';
                DROP TABLE pack_assets; UPDATE packs SET asset_count=99,images=99;""")
            db.execute("UPDATE sources SET path=path||'missing' WHERE id=?", (a["source"],))
            db.commit()
        check(binary, home)
        result = run("materialize", row["id"], base/"copy")
        assert result["pack"] == free["pack"]["name"] and (base/"copy/sun.png").read_bytes() == png(1)
        result = run("materialize", row["id"], base/"scoped", "--pack", other)
        assert len(result["copied"]) == 1 and result["license"] == "CC0-1.0"
        with server(binary, home, "--no-index") as request:
            assert request("/v1/counts?pack="+other)[-1] == run("counts", "--pack", other)

        many = base/"many"
        many.mkdir()
        for i in range(50):
            name = "bronze star ring" if i < 49 else "bronze star"
            (many/f"{name} x{i}y.png").write_bytes(png(i+15))
        (many/"bronze.png").write_bytes(png(100))
        run("add", many)
        run("scan", "--no-thumbs")
        for words, n in [("bronze star", 50), ("bronze star ring", 51)]:
            assert run("counts", words)["total"] == n
            small = run("search", words, "--limit", "1")
            large = run("search", words, "--limit", "100")
            assert small["total"] == large["total"] == len(large["items"]) == n
            assert small["items"] == large["items"][:1]
            assert run("search", words, "--offset", "1")["items"] == large["items"][1:31]
            if n == 51:
                assert all("ring" in r["path"] for r in large["items"][:49])
        print("Shared assets, kind counts, license selection, repair, copy and pagination passed")


if __name__ == "__main__":
    test(Path(sys.argv[1]).resolve())
