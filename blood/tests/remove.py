"""Remove one registered source, including its preferred copy of a shared asset."""
from contextlib import closing
import json
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile
import zipfile

from fixtures import png


def test(binary):
    with tempfile.TemporaryDirectory() as tmp:
        base = Path(tmp)
        home = base/"catalog"
        first, second = base/"first", base/"second"
        first.mkdir()
        second.mkdir()
        # A pack with a space in its name wins over a single-word name.
        pack = first/"Preferred Pack"
        pack.mkdir()
        (pack/"license.txt").write_text("CC0")
        (pack/"sunrise.png").write_bytes(png(1))
        (pack/"orphan.png").write_bytes(png(2))
        with zipfile.ZipFile(second/"spare.zip", "w") as z:
            z.writestr("Spare/license.txt", "MIT: Permission is hereby granted, free of charge")
            z.writestr("Spare/sunset.png", png(1))
            z.writestr("Spare/cloud.png", png(3))

        def manifest():
            return [(p, p.stat().st_mtime_ns, p.read_bytes())
                    for root in (first, second) for p in sorted(root.rglob("*")) if p.is_file()]

        def cli(*args, ok=True):
            p = subprocess.run([binary, "--home", home, *args], capture_output=True)
            assert (p.returncode == 0) == ok, (p.stdout, p.stderr)
            return json.loads(p.stdout)

        original = manifest()
        a, b = [cli("add", src)["source"] for src in (first, second)]
        cli("scan")
        item, = cli("search", "sunrise")["items"]
        assert item["copies"] == 2
        asset, preferred = item["id"], item["pack"]["id"]
        cli("annotate", asset, "--description", "Keepsake")
        cli("annotate", preferred, "--license", "private", "--description", "Preferred")
        cli("remove", "bad", ok=False)
        cli("remove", "999", ok=False)
        assert cli("remove", str(a)) == {"removed": a}
        assert [s["id"] for s in cli("sources")] == [b]
        assert cli("search", "orphan")["total"] == cli("search", "sunrise")["total"] == 0
        other, = cli("search", "sunset")["items"]
        assert other["id"] == asset and other["copies"] == 1 and other["license"] == "MIT", other
        assert cli("search", "keepsake")["items"][0]["id"] == asset
        assert cli("overview")["described"] == {"assets": 1, "packs": 0}
        cli("remove", str(b))
        assert not cli("sources") and cli("search")["total"] == cli("packs")["total"] == 0
        with closing(sqlite3.connect(home/"catalog.sqlite")) as db:
            for table in ("sources", "pack_roots", "files", "assets", "asset_files", "packs", "assets_fts", "packs_fts"):
                assert db.execute(f"SELECT count(*) FROM {table}").fetchone() == (0,), table
            assert db.execute("PRAGMA integrity_check").fetchone() == ("ok",)
        cli("add", first)
        cli("scan", "--no-thumbs")
        assert cli("show", preferred)["license"] == "private"
        assert cli("search", "keepsake")["items"][0]["id"] == asset
        # A missing folder must still be removable without resolving it on disk.
        with closing(sqlite3.connect(home/"catalog.sqlite")) as db:
            db.execute("INSERT INTO sources(path,added_at) VALUES(?,1)", (str(base/"offline"),))
            db.commit()
        offline = cli("sources")[-1]["id"]
        cli("remove", str(offline))
        assert not (base/"offline").exists() and len(cli("sources")) == 1
        assert original == manifest()
        print("Removal, duplicate ownership, search, note recovery and source immutability passed")


if __name__ == "__main__":
    test(Path(sys.argv[1]).resolve())
