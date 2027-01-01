"""The window without a window: each walk presses words, and fails when what should stand there doesn't.
tests/walk.py PROGRAM [--library FOLDER] [NAME...]. FOLDER is one that window_library.py made; without it one is made."""
import json, os, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

binary = Path(sys.argv[1]).resolve(); here = Path(__file__).resolve().parent
names = sys.argv[2:]; ready = None
if names[:1] == ["--library"]: ready = Path(names[1]).resolve(); names = names[2:]
START = "size 1280 800\nwait 600\n"
WALKS = {
    # what a pack is called, what is in it, and the way back. Its things say its name too, so a click goes to its tile
    "packs": """see Harbor Props
see Meadow Nature
click 100 200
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
see 1 picked
key Escape
wait 200
gone 1 picked
key Ctrl A
wait 200
see 6 picked""",
    # a pack opened from far down in a search, and back to the same place there. Another search begins at the top
    # What is out of sight can still be found by its words, so a click on one spot says what stands there
    "places": """size 480 480
type rock
wait 900
move 300 300
wheel 9000
wait 300
click 100 300
wait 900
see Find in this pack
key Backspace
wait 900
click 100 300
wait 900
see Find in this pack
key Backspace
wait 900
key Ctrl A
type tree
wait 900
key Ctrl A
type rock
wait 900
click 100 200
wait 900
gone Find in this pack
see Add to list
key Escape
wait 600
key F1
wait 900
move 300 300
wheel 235
wait 300
click 100 200
wait 900
see Wall 01
key Backspace
wait 900
key F2
wait 500
key F1
wait 900
click 100 200
wait 900
see Wall 01""",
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
gone Harbor Props
tap HARBOR PROPS
wait 900
key Escape
key Escape
wait 900
see HARBOR PROPS"""

# a first copy asks for the folder and then for the name of its project; the menu over the button has the others by name
PROJECT = """type barrel
wait 900
key Down
tap Copy to project
wait 600
see Your project. Copies go there from now on.
see Anchor
type FOLDER
key Enter
wait 600
see Which project is it?
see It will be made.
see Your other Auto tools know it by this name.
type Floppy
key Enter
wait 9000
see In Floppy already
key Right
wait 300
see Copies into Floppy
tap Change
wait 600
see Another folder
tap Anchor
wait 600
see Copies into Anchor
tap Change
wait 600
tap Another folder
wait 300
file OTHER
wait 600
see Which project is it?
gone It will be made.
tap Use it
wait 600
see Copies into harbor"""

def play(home, steps, name):
    file = home.parent/f"{name}.txt"; file.write_text(START+steps+"\n")
    return subprocess.run([binary, "--home", home, "--script", file], capture_output=True, text=True, timeout=60)

with tempfile.TemporaryDirectory() as temp:
    base = Path(temp).resolve(); os.environ["AUTO_PROJECTS_FILE"] = str(base/"projects.json")       # never the person's own
    library = ready or base/"library"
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
    def project():
        home = base/"project/home"; home.parent.mkdir(); game = base/"project/floppy/assets"; anchor = base/"project/anchor"; anchor.mkdir(); harbor = base/"project/harbor"; harbor.mkdir()
        book = base/"projects.json"; row = {"id": "p1", "name": "Anchor", "made": 1, "by": "person", "folders": [str(anchor)], "aliases": []}
        book.write_text(json.dumps({"version": 1, "projects": [row]}), encoding="utf-8")
        for a in (["add", library], ["scan"]): subprocess.run([binary, "--home", home, *a, "--json"], check=True, capture_output=True)
        p = play(home, PROJECT.replace("FOLDER", str(game)).replace("OTHER", str(harbor)), "project"); rows = json.loads(book.read_text(encoding="utf-8"))["projects"]
        own = json.loads((home/"window.json").read_text(encoding="utf-8")) if (home/"window.json").exists() else {"project": ""}; copied = [f for f in game.rglob("*") if f.is_file()] if game.exists() else []
        right = [(r["name"], [Path(f) for f in r["folders"]]) for r in rows] == [("Anchor", [anchor]), ("Floppy", [game]), ("harbor", [harbor])] and Path(own["project"]) == harbor and copied
        return "project", p.returncode or int(not right), p.stderr.strip()[-300:] or f"{rows} {own} {copied}", None
    more = {"renamed": renamed, "project": project}
    with ThreadPoolExecutor(4) as pool: done = list(pool.map(lambda n: more[n]() if n in more else walk(n), names or [*WALKS, *more]))
bad = [d for d in done if d[1] != 0 or d[3] not in (None, 1)]
for d in bad: print(d)
if bad: sys.exit(1)
print(f"{len(done)} walks through the window: right")
