"""Exercise the CLI against the same bytes on Linux and Windows."""
import base64
from contextlib import ExitStack
import hashlib
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile
import urllib.request
import zipfile

# Folder, pack ID, license, primary file, asset ID.
EXPECTED = [
    ("A Models", "r0s4j4cqvyg7dfa8", "MIT", "chair.obj", "6r6j4qzrb8a7r75s"),
    ("B Café", "bjzs73w1c9dpqqb3", "CC0-1.0", "tile1.png", "9hmjaa3ddfn81hqx"),
    ("C Rocks", "cdc65m46ns97vahe", "CC0-1.0", "tile2.png", "ysn8t36ya6txs72k"),
    ("D Pond", "fsda58b6yq99c9dh", "CC0-1.0", "tile3.png", "28kcr4eqqttwzmsk"),
    ("E Snow", "t0zmyhkde3qnj91a", "CC0-1.0", "tile4.png", "d97yvth5hshxwp8c"),
]
PNG = base64.b64decode(
    "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk+A8AAQUBAScY42YAAAAASUVORK5CYII="
)
MIT = b"Permission is hereby granted, free of charge"
OBJ = b"mtllib chair.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl wood\nf 1 2 3\n"
MTL = b"newmtl wood\nKd 1 0 0\n"


def previous_cli(tmp):
    name = "autoasset-0.1.0-windows-x86_64"
    archive = tmp / (name + ".zip")
    url = "https://github.com/tyrannyme/autoasset/releases/download/v0.1.0/"
    urllib.request.urlretrieve(url + archive.name, archive)
    with archive.open("rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest()
    if digest != "059fbedab32ab3660fbe9342de9e0be699a61dd494185ac58682f0f0dcdf5c5d":
        raise ValueError("Unexpected 0.1.0 archive")
    with zipfile.ZipFile(archive) as z:
        return z.extract(name + "/autoasset.exe", tmp)


def check(tmp, cli, stack):
    home = tmp / "home"
    library = tmp / "Café Library"
    for i, (folder, _, _, file, _) in enumerate(EXPECTED):
        pack = library / folder
        pack.mkdir(parents=True)
        (pack / "LICENSE.txt").write_bytes(MIT if i == 0 else b"CC0")
        (pack / file).write_bytes(OBJ if i == 0 else PNG + bytes([i]))
        if i == 0:
            (pack / "chair.mtl").write_bytes(MTL)

    def run(binary, *args):
        return json.loads(subprocess.check_output(
            [binary, "--home", home, "--json", *args], timeout=30
        ))

    # Upgrade a real, annotated Windows catalog without touching its source files.
    old = previous_cli(tmp) if os.name == "nt" else cli
    run(old, "add", library)
    run(old, "scan", "--no-thumbs")
    db = sqlite3.connect(home / "catalog.sqlite")
    stack.callback(db.close)
    chair = EXPECTED[0][-1]
    run(old, "annotate", chair, "--tags", "favorite", "--description", "red chair")
    if os.name == "nt":
        assert library.drive and "\\" in str(library)
        [(merged,)] = db.execute("SELECT id FROM packs")
        run(old, "annotate", merged, "--tags", "collection", "--license", "Custom")
    run(cli, "scan", "--no-thumbs")
    rows = db.execute("""
        SELECT r.root, p.id, coalesce(p.license_note,p.license), a.rel_path, a.id
        FROM packs p JOIN pack_roots r ON p.id=r.pack_id
        JOIN assets a ON a.pack_id=p.id ORDER BY r.root
    """).fetchall()
    assert rows == EXPECTED, rows
    assert db.execute("SELECT count(*) FROM packs").fetchone() == (5,)
    assert not db.execute("SELECT path FROM files WHERE instr(path,char(92))").fetchall()
    assert db.execute("SELECT field,value FROM notes WHERE target=? ORDER BY field",
                      ("a:" + chair,)).fetchall() == [
        ("description", "red chair"), ("tags", '["favorite"]')
    ]
    if os.name == "nt":
        assert db.execute("""
            SELECT count(*) FROM notes n JOIN packs p ON n.target='p:' || p.id
            WHERE field='tags' AND value='["collection"]' AND reverted_at IS NULL
        """).fetchone() == (5,)
    assert db.execute("SELECT materials FROM assets WHERE id=?", (chair,)).fetchone() == (1,)
    out = tmp / "export"
    report = run(cli, "materialize", chair, out, "--license")
    assert not report["missing_references"], report
    assert (out / "chair.mtl").read_bytes() == MTL
    assert (out / "LICENSE.txt").read_bytes() == MIT
    assert run(cli, "scan", "--no-thumbs")["scans"][0]["packs_indexed"] == 0

    extra = tmp / "More"
    nested = extra / "São Paulo"
    nested.mkdir(parents=True)
    (nested / "skip").mkdir()
    (nested / "skip" / "hidden.png").write_bytes(PNG)
    with zipfile.ZipFile(nested / "Kit.zip", "w") as z:
        for file, data in [("chair.obj", OBJ + b"\n"), ("chair.mtl", MTL), ("LICENSE.txt", MIT)]:
            member = zipfile.ZipInfo()
            member.filename = "Kit\\" + file
            z.writestr(member, data)
    if os.name != "nt":
        (nested / r"literal\name.png").write_bytes(PNG)
    run(cli, "add", extra, "--exclude", os.path.join("São Paulo", "skip"))
    run(cli, "scan", "--no-thumbs")
    paths = dict(db.execute("SELECT path,error FROM files"))
    assert "São Paulo/skip/hidden.png" not in paths
    if os.name != "nt":
        assert paths[r"São Paulo/literal\name.png"] is None
    path = "São Paulo/Kit.zip!/Kit/chair.obj"
    assert paths[path] is None
    [(model,)] = db.execute("""
        SELECT asset_id FROM asset_files JOIN files ON file_id=files.id WHERE path=?
    """, (path,))
    run(cli, "materialize", model, tmp / "archive", "--license")
    assert (tmp / "archive" / "chair.mtl").read_bytes() == MTL


with tempfile.TemporaryDirectory() as directory, ExitStack() as stack:
    binary = Path(sys.argv[1]).resolve()
    check(Path(directory), binary.with_suffix(".exe") if os.name == "nt" else binary, stack)
