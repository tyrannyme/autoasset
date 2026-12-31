"""Check every pack against its file links in an isolated catalog copy.

Only aggregate results are printed. Never point this at an active catalog.
"""
from collections import Counter
from contextlib import closing
from pathlib import Path
import sqlite3
import sys

from catalog import cli


def check(binary, home):
    def run(*args):
        return cli(binary, home, *args)

    result = run("packs", "--limit", "5000")
    packs = result["items"]
    while len(packs) < result["total"]:
        page = run("packs", "--limit", "5000", "--offset", str(len(packs)))["items"]
        assert page
        packs.extend(page)
    with closing(sqlite3.connect(home/"catalog.sqlite")) as db:
        expected = dict(db.execute("""SELECT f.pack_id,count(DISTINCT af.asset_id)
            FROM files f JOIN asset_files af ON af.file_id=f.id GROUP BY f.pack_id"""))
    assert set(expected) == {p["id"] for p in packs}
    for i, pack in enumerate(packs):
        key = pack["id"]
        found = set()
        counts = Counter()
        assert expected[key] == pack["assets"], i
        while len(found) < expected[key]:
            page = run("search", "--pack", key, "--limit", "5000", "--offset", str(len(found)))
            if not found:
                assert page["total"] == expected[key], i
            assert page["items"], i
            for row in page["items"]:
                assert row["id"] not in found and row["pack"]["id"] == key and row["path"], i
                found.add(row["id"])
                counts[row["kind"]] += 1
        assert counts == Counter({k: n for k, n in pack["counts"].items() if n}) and len(found) == expected[key], i
    print(len(packs), "packs,", sum(expected.values()), "memberships, all pages and kind counts agree")


if __name__ == "__main__":
    check(*(Path(x).resolve() for x in sys.argv[1:]))
