"""One library over renames, a changed case and a folder that is gone. tests/moved.py PROGRAM"""
import json, subprocess, sys, tempfile
from pathlib import Path

from fixtures import fixture, png

binary = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as temp:
    base = Path(temp).resolve()
    first, second, home = base/"first", base/"second", base/"home"
    fixture(first)
    fixture(second)

    def run(*args, code=0):
        p = subprocess.run([binary, "--home", home, *args, "--json"], capture_output=True, text=True, encoding="utf-8", cwd=base)
        assert p.returncode == code, (args, p.returncode, p.stdout, p.stderr)
        return json.loads(p.stdout)

    def places(id):
        return sorted(f["location"] for f in run("show", id)["files_detail"])

    run("add", first)
    run("add", second)
    run("scan", "--no-thumbs")
    ship = run("search", "ship", "--kind", "model")["items"][0]
    cloth = run("search", "dummy")["items"][0]
    pack = ship["pack"]["id"]
    before = run("search", "--limit", "500")["total"]
    run("annotate", ship["id"], "--tags", "harbor,wood", "--description", "A boat with a sail")
    run("annotate", cloth["id"], "--tags", "cloth")
    run("annotate", pack, "--tags", "seaside")

    # the same file under another name, and one whose name only changes its case
    for lib in (first, second):
        (lib/"Excluded/dummy.png").rename(lib/"Excluded/canvas.png")
        (lib/"Ship Kit/OBJ/ship.obj").rename(lib/"Ship Kit/OBJ/Ship.OBJ")
    run("scan", "--no-thumbs")
    assert run("search", "--limit", "500")["total"] == before
    ship = run("search", "harbor")["items"][0]
    assert ship["id"] == run("search", "ship", "--kind", "model")["items"][0]["id"]
    # a pack is known by the names in it, so it has a new ID, and what was written about it came along
    pack = ship["pack"]["id"]
    assert [p["id"] for p in run("packs", "seaside")["items"]] == [pack]
    assert run("search", "cloth")["items"][0]["id"] == cloth["id"]
    assert run("search", "canvas")["items"][0]["id"] == cloth["id"] and run("search", "dummy")["total"] == 0
    assert [Path(p).name for p in places(ship["id"])] == ["Ship.OBJ"]*2, places(ship["id"])

    # the first folder is gone, as when a drive is missing: nothing is forgotten, and copies come from the second
    first.rename(base/"away")
    run("scan", "--no-thumbs")
    assert run("search", "--limit", "500")["total"] == before
    assert run("search", "harbor")["items"][0]["id"] == ship["id"]
    assert run("check", code=1)["problems"][0]["code"] == "folder_gone"
    assert run("show", ship["id"], "--brief")["file"].startswith(str(second))
    for id, to in [(ship["id"], "one"), (pack, "whole")]:
        done = run("materialize", id, base/to)
        assert not any("\\\\?\\" in f[k] or sys.platform == "win32" and "/" in f[k] for f in done["copied"] for k in ("from", "to")), done["copied"]
        assert done["copied"] and all(Path(f["from"]).is_relative_to(second) for f in done["copied"]), done
    assert (base/"whole/Ship Kit/Textures/sail.png").read_bytes() == png(4)

    # a pack's folder gets another name: what was written about it moves along, and so it does on the way back
    pack = run("search", "harbor")["items"][0]["pack"]["id"]
    (base/"away").rename(first); run("scan", "--no-thumbs")
    (first/"Ship Kit").rename(first/"Boat Kit"); (second/"Ship Kit").rename(second/"Boat Kit"); run("scan", "--no-thumbs")
    boat = run("packs", "seaside")["items"]
    assert len(boat) == 1 and boat[0]["id"] != pack and boat[0]["name"] == "Boat Kit", boat
    assert run("search", "harbor")["items"][0]["pack"]["id"] == boat[0]["id"]
    (first/"Boat Kit").rename(first/"Ship Kit"); (second/"Boat Kit").rename(second/"Ship Kit"); run("scan", "--no-thumbs")
    assert [p["id"] for p in run("packs", "seaside")["items"]] == [pack]
    # another name and another file at once: nobody can be sure, so nothing is claimed
    for lib in (first, second):
        (lib/"Ship Kit").rename(lib/"Raft Kit"); (lib/"Raft Kit/News.txt").write_text("new")
    run("scan", "--no-thumbs"); assert run("packs", "seaside")["items"] == []
    for lib in (first, second):
        (lib/"Raft Kit/News.txt").unlink(); (lib/"Raft Kit").rename(lib/"Ship Kit")
    run("scan", "--no-thumbs"); assert [p["id"] for p in run("packs", "seaside")["items"]] == [pack]
    first.rename(base/"away")

    # back again under the same path: one place each, tags still there
    (base/"away").rename(first)
    run("scan", "--no-thumbs")
    assert run("search", "--limit", "500")["total"] == before
    assert len(set(places(ship["id"]))) == len(places(ship["id"]))
    assert run("show", ship["id"])["tags"]["value"] == ["harbor", "wood"] and run("check")["ok"]
print("renames, a changed case and a folder that is gone: right")
