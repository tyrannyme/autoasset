"""How a window holds with a big library: tools/hidden python3 tests/hands/measure.py PROGRAM CATALOG WORDS_X,Y WALL_X,Y OUT [enter|start]
enter: the program searches only when Enter is pressed. start: only how it starts.

It is used with a real mouse and keyboard on a desktop nobody sees, and heard through what it sends the desktop:
every new picture of the window is one line there. So it measures any program the same way.
"""
import os, re, subprocess as sp, sys, threading, time
assert os.environ["XDG_RUNTIME_DIR"].startswith("/tmp/ab.")
app, home, words, wall, out = sys.argv[1:6]
env = dict(os.environ, WAYLAND_DEBUG="client", AUTOASSET_HOME=home)
t0 = time.monotonic(); p = sp.Popen([app, "--home", home, "--mute"] if "window" in app else [app], stderr=sp.PIPE, stdout=sp.DEVNULL, env=env)
shown = []; log = open(out + ".trace", "wb")
def hear():
    for line in p.stderr:
        if b".attach(" in line and b"nil" not in line: shown.append(time.monotonic())
        log.write(line)
threading.Thread(target=hear, daemon=True).start()
tick = os.sysconf("SC_CLK_TCK")
def cpu(): f = open(f"/proc/{p.pid}/stat").read().rsplit(")", 1)[1].split(); return (int(f[11]) + int(f[12])) / tick * 1000
def mem():
    s = open(f"/proc/{p.pid}/smaps_rollup").read(); return [int(re.search(k + r":\s+(\d+)", s)[1]) // 1024 for k in ("Pss", "Pss_Anon")]
held = sp.Popen(["build/inject", "5,5", "w40000"])      # the desktop has a keyboard only while someone holds it
def hand(*a): sp.run(["build/inject", *a], check=True)
def see(n): sp.run(["tests/desktop/picture", f"{out}-{n}.png"], stdout=sp.DEVNULL)
def quiet(ms=400, most=6000):
    """Wait until no new picture came for so long; when the last one came."""
    end = time.monotonic() + most / 1000
    while time.monotonic() < end and (not shown or time.monotonic() - shown[-1] < ms / 1000): time.sleep(.01)
while not shown and time.monotonic() - t0 < 8: time.sleep(.005)
quiet(); print(f"start: first picture {1000*(shown[0]-t0):.0f} ms, at rest {1000*(shown[-1]-t0):.0f} ms, cpu {cpu():.0f} ms, memory {mem()[0]} MB")
if sys.argv[6:] == ["start"]: p.terminate(); p.wait(5); held.kill(); sys.exit()
time.sleep(1); see("start")
def did(name, *a):
    c = cpu(); n = len(shown); t = time.monotonic(); hand(*a); e = time.monotonic(); quiet(300, 2500); l = shown[n:]
    gaps = sorted(b - a for a, b in zip(l, l[1:])) or [0]
    within = [x for x in l if x <= e]
    print(f"{name}: {len(l)} pictures, {len(within)/(e-t):.0f} a second, longest gap {1000*max([b-a for a,b in zip(within,within[1:])] or [0]):.0f} ms, last one {1000*((l[-1] if l else e)-e):.0f} ms after the hand, cpu {cpu()-c:.0f} ms, memory {mem()[0]} MB", flush=True)
did("move the mouse", words); did("click the field", "ldown", "lup")
for ch, k in zip("chest", (46, 35, 18, 31, 20)): did(f"type {ch}", f"k{k}")
if sys.argv[6:] == ["enter"]: did("press Enter", "k28")
see("found"); did("scroll what was found", wall, "wheel40/1000")
hand(words, "ldown", "lup"); quiet(300, 1500); did("arrow down 30 rows", *["k108"] * 30); see("rows")
did("empty it", words, "ldown", "lup", "ctrl1", "k30", "ctrl0", "k14")
did("scroll all", wall, "wheel60/1500"); did("scroll all back", "wheel-60/600"); see("end")
time.sleep(1); c = cpu(); n = len(shown); time.sleep(2); print(f"left alone for 2 s: {len(shown)-n} pictures, cpu {cpu()-c:.0f} ms, memory {mem()[0]} MB, of its own {mem()[1]} MB")
p.terminate(); held.kill(); p.wait(5)
