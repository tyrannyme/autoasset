"""How a window does on Windows, on a desktop nobody sees: pythonw windows.py PROGRAM CATALOG RESULT [WORDS_X,Y] [enter] [open] [word=chest]
It must run where a person is signed in (a scheduled task with an interactive logon), and switches to no other desktop:
the program opens on one of its own, hears posted mouse and key messages, and is measured by its processor time and memory.
enter: the program searches only when Enter is pressed. open: also open the first pack that was found, and two things in it.
"""
import ctypes as c, ctypes.wintypes as w, os, struct, sys, time
u = c.WinDLL("user32", use_last_error=True); k = c.WinDLL("kernel32", use_last_error=True); ps = c.WinDLL("psapi")
app, home, out = sys.argv[1:4]; enter = "enter" in sys.argv[4:]; log = open(out, "w", encoding="utf-8")
def say(*a): print(*a, file=log, flush=True)
class Start(c.Structure): _fields_ = [("cb", w.DWORD), ("r", w.LPWSTR), ("desktop", w.LPWSTR), ("title", w.LPWSTR)] + [(n, w.DWORD) for n in ("x", "y", "xs", "ys", "xc", "yc", "fill", "flags")] + [("show", w.WORD), ("r2", w.WORD), ("r3", c.c_void_p), ("i", w.HANDLE), ("o", w.HANDLE), ("e", w.HANDLE)]
class Proc(c.Structure): _fields_ = [("process", w.HANDLE), ("thread", w.HANDLE), ("pid", w.DWORD), ("tid", w.DWORD)]
class Mem(c.Structure): _fields_ = [("cb", w.DWORD), ("faults", w.DWORD)] + [(n, c.c_size_t) for n in ("peak", "working", "a", "b", "d", "e", "pagefile", "peakpage", "private")]
u.CreateDesktopW.restype = w.HANDLE; u.CreateDesktopW.argtypes = [w.LPCWSTR, c.c_void_p, c.c_void_p, w.DWORD, w.DWORD, c.c_void_p]
u.SetThreadDesktop.argtypes = u.CloseDesktop.argtypes = [w.HANDLE]; u.PostMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
k.GetProcessTimes.argtypes = [w.HANDLE] + [c.c_void_p] * 4; ps.GetProcessMemoryInfo.argtypes = [w.HANDLE, c.c_void_p, w.DWORD]
u.SetProcessDpiAwarenessContext(c.c_void_p(-4))
desk = u.CreateDesktopW("autoasset-test", None, None, 0, 0x10000000, None); assert desk, c.get_last_error()
assert u.SetThreadDesktop(desk), c.get_last_error()
p = Proc(); s = Start(cb=c.sizeof(Start), desktop="winsta0\\autoasset-test"); os.environ["AUTOASSET_HOME"] = home; os.environ["AUTO_PROJECTS_FILE"] = os.path.join(home, "projects.json")
line = c.create_unicode_buffer(f'"{app}" --home "{home}" --mute' if "autoasset-app" not in app else f'"{app}"')
t0 = time.perf_counter()
assert k.CreateProcessW(None, line, None, None, False, 0x08000000, None, None, c.byref(s), c.byref(p)), c.get_last_error()
def cpu():
    t = [w.FILETIME() for _ in range(4)]; k.GetProcessTimes(p.process, *map(c.byref, t)); return sum((x.dwHighDateTime << 32 | x.dwLowDateTime) / 1e4 for x in t[2:])
def mem(): m = Mem(cb=c.sizeof(Mem)); ps.GetProcessMemoryInfo(p.process, c.byref(m), m.cb); return f"{m.working >> 20} MB, of its own {m.private >> 20} MB"
def quiet(ms=300, most=6000):
    """Until it used next to no processor time for so long; when that began."""
    end = time.perf_counter() + most / 1000; last = time.perf_counter(); was = cpu()
    while time.perf_counter() < end and time.perf_counter() - last < ms / 1000:
        time.sleep(.015); now = cpu()
        if now - was > 5: last = time.perf_counter(); was = now
    return last
hwnd = None
@c.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
def each(h, _):
    global hwnd
    r = w.RECT(); u.GetClientRect(h, c.byref(r))
    if u.IsWindowVisible(h) and r.right > 300: hwnd = h
    return True
try:
    while not hwnd and time.perf_counter() - t0 < 10: u.EnumDesktopWindows(w.HANDLE(desk), each, 0); time.sleep(.004)
    assert hwnd, "no window"
    shown = time.perf_counter(); rest = quiet(); d = u.GetDpiForWindow(w.HWND(hwnd)) / 96
    r = w.RECT(); u.GetClientRect(w.HWND(hwnd), c.byref(r))
    say(f"start: window {1000*(shown-t0):.0f} ms, at rest {1000*(rest-t0):.0f} ms, cpu {cpu():.0f} ms, memory {mem()}, size {r.right}x{r.bottom} at {d}")
    def at(x, y): return int(y * d) << 16 | int(x * d)
    def post(m, a, b): u.PostMessageW(w.HWND(hwnd), m, a, b)
    def click(x, y): post(0x200, 0, at(x, y)); time.sleep(.03); post(0x201, 1, at(x, y)); time.sleep(.03); post(0x202, 0, at(x, y))
    def key(v): post(0x100, v, 1); post(0x101, v, 0xC0000001 - (1 << 32) & 0xFFFFFFFF)
    def did(name, f): b = cpu(); t = time.perf_counter(); f(); e = time.perf_counter(); q = quiet(250, 4000); say(f"{name}: at rest {1000*max(0, q-e):.0f} ms after the hand, cpu {cpu()-b:.0f} ms, memory {mem()}")
    def wheel(n, x=500, y=500):
        o = w.POINT(int(x * d), int(y * d)); u.ClientToScreen(w.HWND(hwnd), c.byref(o))
        for _ in range(abs(n)): post(0x20A, ((-120 if n > 0 else 120) & 0xFFFF) << 16, (o.y & 0xFFFF) << 16 | o.x & 0xFFFF); time.sleep(.025)
    def picture(name):
        g = c.WinDLL("gdi32"); u.GetDC.restype = g.CreateCompatibleDC.restype = g.CreateCompatibleBitmap.restype = g.SelectObject.restype = c.c_void_p
        a = c.c_void_p(u.GetDC(None)); m = c.c_void_p(g.CreateCompatibleDC(a)); b = c.c_void_p(g.CreateCompatibleBitmap(a, r.right, r.bottom)); g.SelectObject(m, b)
        ok = u.PrintWindow(w.HWND(hwnd), m, 3); head = struct.pack("<IiiHHIIiiII", 40, r.right, -r.bottom, 1, 32, 0, 0, 0, 0, 0, 0); bits = c.create_string_buffer(r.right * r.bottom * 4)
        g.GetDIBits(m, b, 0, r.bottom, bits, c.create_string_buffer(head + bytes(8)), 0)
        open(f"{out}-{name}.bmp", "wb").write(b"BM" + struct.pack("<IHHI", 54 + len(bits), 0, 0, 54) + head + bits.raw[:r.right * r.bottom * 4]); say("picture", name, ok)
    words = [int(x) for x in (sys.argv[4:] or ["130,66"])[0].split(",")]; picture("start"); did("click the field", lambda: click(*words))
    word = next((x[5:] for x in sys.argv if x.startswith("word=")), "chest").upper()
    for ch in word: did(f"type {ch}", lambda: key(ord(ch)))
    if enter: did("press Enter", lambda: key(13))
    picture("found"); post(0x200, 0, at(500, 500)); did("scroll what was found, 40 clicks", lambda: wheel(40)); did("scroll on, 60 clicks", lambda: wheel(60))
    if "open" in sys.argv[4:]:
        wheel(-110); did("open the first pack", lambda: click(90, 200)); did("open the first in it", lambda: click(90, 200)); picture("open"); did("back", lambda: key(27)); did("open the next", lambda: click(290, 200)); did("back", lambda: key(27))
    b = cpu(); time.sleep(3); say(f"left alone for 3 s: cpu {cpu()-b:.0f} ms, memory {mem()}")
except Exception as e: say("failed:", repr(e))
finally:
    k.TerminateProcess(p.process, 0); u.CloseDesktop(desk); say("done"); log.close()
