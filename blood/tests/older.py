"""What happens to a catalog that Autoasset 0.1.1 made: tests/older.py OLD NEW, two programs. Uses its own folders only."""
import json, os, random, shutil, signal, sqlite3, subprocess, sys, tempfile, time
from pathlib import Path

old, new = (Path(p).resolve() for p in sys.argv[1:3])
LISTS = {"shortlists": [{"name": "Garden", "items": []}], "opened": {"x": 5}}

def rows(file):
    db = sqlite3.connect(f"{file.as_uri()}?mode=ro", uri=True)
    try:
        names = [r[0] for r in db.execute("SELECT name FROM sqlite_master WHERE type='table' AND sql NOT LIKE 'CREATE VIRTUAL%' ORDER BY 1")]
        assert db.execute("PRAGMA integrity_check").fetchone()[0] == "ok"
        return {n: sorted(map(repr, db.execute(f'SELECT * FROM "{n}"'))) for n in names}
    finally: db.close()

def run(program, home, *words, **more):
    return subprocess.run([program, "--home", home, "--json", *words], capture_output=True, text=True, timeout=60, **more)

KEPT = "before-" + subprocess.run([new, "--version"], capture_output=True, text=True, timeout=60).stdout.split()[1]     # its copy is named after the one that made it
def copies(home): return sorted(p.name for p in home.glob("before-*"))

with tempfile.TemporaryDirectory(prefix="autoasset-older-") as top:
    top = Path(top); pack = top/"library"/"Garden Pack"; pack.mkdir(parents=True); (pack/"LICENSE.txt").write_text("CC0")
    for i in range(400): (pack/f"stone {i}.obj").write_text(f"v {i} 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n")
    first = top/"first"
    for words in (("add", str(top/"library")), ("scan", "--no-thumbs")): r = run(old, first, *words); assert r.returncode == 0, r.stderr
    db = sqlite3.connect(first/"catalog.sqlite"); db.execute("PRAGMA wal_checkpoint(TRUNCATE)"); db.close()
    (first/"app.json").write_text(json.dumps(LISTS)); before = rows(first/"catalog.sqlite"); assert "pack_assets" not in before

    def fresh(name): shutil.copytree(first, top/name); return top/name
    def is_whole(home, kept=KEPT):
        assert rows(home/kept/"catalog.sqlite") == before and json.loads((home/kept/"app.json").read_text()) == LISTS
        now = rows(home/"catalog.sqlite"); assert "pack_assets" in now
        for t in ("sources", "files", "blobs", "packs", "pack_roots", "assets", "asset_files", "notes"): assert now[t] == before[t], t
    def is_untouched(home): assert rows(home/"catalog.sqlite") == before and json.loads((home/"app.json").read_text()) == LISTS

    a = fresh("once")
    for _ in range(2): r = run(new, a, "overview"); assert r.returncode == 0, r.stderr
    is_whole(a); assert copies(a) == [KEPT]
    assert run(old, a/KEPT, "overview").returncode == 0
    print("ok: the copy is the old one row for row, 0.1.1 opens it, and there is one of it")

    b = fresh("together"); many = [subprocess.Popen([new, "--home", b, "overview"], stdout=subprocess.PIPE, stderr=subprocess.PIPE) for _ in range(6)]
    for p in many: out, err = p.communicate(timeout=60); assert p.returncode == 0, err
    is_whole(b); assert copies(b) == [KEPT]
    print("ok: six programs at once make one copy")

    seen = {"old": 0, "new": 0}; started = time.monotonic(); run(new, fresh("timed"), "overview"); took = time.monotonic()-started
    for i in range(60):
        c = fresh(f"killed{i}"); p = subprocess.Popen([new, "--home", c, "overview"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(random.random()*took*1.1); p.kill(); p.wait()
        if "pack_assets" in rows(c/"catalog.sqlite"): seen["new"] += 1
        else: seen["old"] += 1; is_untouched(c)
        done = [n for n in copies(c) if not n.endswith(".part")]
        for n in done: assert rows(c/n/"catalog.sqlite") == before
        r = run(new, c, "overview"); assert r.returncode == 0, r.stderr
        kept = [n for n in copies(c) if not n.endswith(".part")]; assert kept; is_whole(c, kept[-1]); shutil.rmtree(c)
    print(f"ok: killed 60 times within {took*1000:.0f} ms, {seen['old']} before the change and {seen['new']} after; each went on")

    if os.name != "nt":
        d = fresh("locked"); d.chmod(0o555); r = run(new, d, "overview"); d.chmod(0o755)
        assert r.returncode == 1, r; is_untouched(d); assert copies(d) == []; print("ok: a folder that can't be written:", r.stdout.strip() or r.stderr.strip())
        size = (first/"catalog.sqlite").stat().st_size; room = top/"room"; room.mkdir()
        script = 'mount -t tmpfs -o size=$1 none "$2" && cp "$3"/* "$2"/ && { "$4" --home "$2" overview; echo "code $?"; ls "$2"; cmp "$3/catalog.sqlite" "$2/catalog.sqlite" && echo same; }'
        r = subprocess.run(["unshare", "-Urm", "sh", "-c", script, "sh", str(size+size//2), room, first, new], capture_output=True, text=True, timeout=60)
        assert "code 1" in r.stdout and "same" in r.stdout and "before" not in r.stdout.split("code 1")[1], r; print("ok: no room:", r.stdout.split("code 1")[0].strip() or r.stderr.strip())
    e = fresh("damaged"); f = e/"catalog.sqlite"; raw = bytearray(f.read_bytes()); raw[8192:] = os.urandom(len(raw)-8192); f.write_bytes(raw); kept = f.read_bytes()
    r = run(new, e, "overview"); assert r.returncode == 1, r; assert f.read_bytes() == kept; print("ok: a damaged one is left alone:", r.stdout.strip() or r.stderr.strip(), copies(e))
