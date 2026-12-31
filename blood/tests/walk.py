"""The window without a window: each walk presses words, and fails when what should stand there doesn't.
tests/walk.py PROGRAM [--library FOLDER] [NAME...]. FOLDER is one that window_library.py made; without it one is made."""
import json, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

binary = Path(sys.argv[1]).resolve(); here = Path(__file__).resolve().parent
names = sys.argv[2:]; ready = None
if names[:1] == ["--library"]: ready = Path(names[1]).resolve(); names = names[2:]
START = "size 1280 800\nwait 600\n"
WALKS = {
    # what a pack is called, what is in it, and the way back
    "packs": """see Harbor Props
see Meadow Nature
tap Harbor Props
wait 900
see Barrel 01
gone Meadow Nature
key Backspace
wait 900
see Meadow Nature""",
    "search": """type barrel
wait 900
see Barrel 01
see Barrel 02
key Down
key Enter
wait 1500
see Barrel 01
key Escape
wait 900
see Barrel 02
key cmd+A
wait 200
see things""",
    # a word typed on an open thing goes on in the search, also when its later letters come after the field has the keyboard
    "typing": """type barrel
wait 900
key Down
key Enter
wait 1500
type cr
wait 300
type ate
wait 900
see Crate 01
gone Barrel 01""",
    # what is called just that opens with Enter
    "find": """key Ctrl K
wait 300
type meadow nature
wait 900
key Enter
wait 900
see About
gone Harbor Props""",
    "nothing": """type zzzzqq
wait 900
gone Barrel 01""",
}

# a pack in a list, whose folder got another name only in upper and lower case, so that it kept its ID
RENAMED = """tap Lists
wait 900
see HARBOR PROPS
gone Harbor Props"""

def play(home, steps, name):
    file = home.parent/f"{name}.txt"; file.write_text(START+steps+"\n")
    return subprocess.run([binary, "--home", home, "--script", file], capture_output=True, text=True, timeout=60)

with tempfile.TemporaryDirectory() as temp:
    base = Path(temp).resolve(); library = ready or base/"library"
    if not ready: subprocess.run([sys.executable, here/"window_library.py", library], check=True, capture_output=True)
    def walk(name):
        home = base/name/"home"; home.parent.mkdir()
        for a in (["add", library], ["scan"]): subprocess.run([binary, "--home", home, *a, "--json"], check=True, capture_output=True)
        p = play(home, WALKS[name], name)
        # and the same one with a word that is nowhere has to fail
        q = play(home, "see Nobody wrote this", name+"-wrong") if name == "packs" else None
        return name, p.returncode, p.stderr.strip()[-300:], q and q.returncode
    def renamed():
        own = base/"renamed/library"; home = base/"renamed/home"; home.parent.mkdir(); own.mkdir()
        pack = next(p for p in library.iterdir() if p.name == "Harbor Props"); shutil.copytree(pack, own/pack.name)
        def run(*a): return json.loads(subprocess.run([binary, "--home", home, *a, "--json"], check=True, capture_output=True, encoding="utf-8").stdout)
        run("add", own); run("scan"); id = run("packs")["items"][0]["id"]
        item = {"name": pack.name, "asset": id, "pack": id, "kind": "pack", "thumb": None}
        (home/"app.json").write_text(json.dumps({"shortlists": [{"name": "My game", "dest": None, "items": [item]}], "opened": {}}))
        (own/pack.name).rename(own/"between"); (own/"between").rename(own/"HARBOR PROPS"); run("scan")
        assert run("packs")["items"][0]["id"] == id
        p = play(home, RENAMED, "renamed"); kept = json.loads((home/"app.json").read_text())["shortlists"][0]["items"][0]
        return "renamed", p.returncode or int(kept["name"] != "HARBOR PROPS" or kept["asset"] != id), p.stderr.strip()[-300:], None
    with ThreadPoolExecutor(4) as pool: done = list(pool.map(lambda n: renamed() if n == "renamed" else walk(n), names or [*WALKS, "renamed"]))
bad = [d for d in done if d[1] != 0 or d[3] not in (None, 1)]
for d in bad: print(d)
if bad: sys.exit(1)
print(f"{len(done)} walks through the window: right")
