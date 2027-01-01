"""What plays in a library is known after a scan, found by that, and forgotten with its files: playing.py AUTOASSET"""
from contextlib import closing
import json
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile

from window_library import moving

binary = sys.argv[1]
WANTED = {"Figure": 3, "Night sky": 8, "Ball jump": 6}


def run(home, *args):
    p = subprocess.run([binary, "--home", home, *map(str, args)], capture_output=True, text=True, encoding="utf-8")
    assert p.returncode == 0, p.stderr
    return json.loads(p.stdout) if args[0] == "search" else None


def plays(home):
    with closing(sqlite3.connect(home / "catalog.sqlite")) as c:
        return dict(c.execute("SELECT coalesce(a.name,p.asset_id),p.n FROM playing p LEFT JOIN assets a ON a.id=p.asset_id"))


def found(home):
    rows = run(home, "search", "animated", "--json")["items"]
    return {x["name"] for x in rows}


with tempfile.TemporaryDirectory() as d:
    home, library = Path(d) / "home", Path(d) / "library"; library.mkdir(); home.mkdir(); moving(library)
    run(home, "add", library); run(home, "scan")
    assert plays(home) == WANTED, plays(home)
    assert found(home) == set(WANTED), found(home)
    # a jump without its third picture is no film, and what is gone plays no more
    pack = library / "Moving Things"; (pack / "night sky.gif").unlink(); (pack / "Ball" / "ball_jump_2.png").unlink()
    run(home, "scan")
    assert plays(home) == {"Figure": 3}, plays(home)
    assert found(home) == {"Figure"}, found(home)
print("playing ok")
