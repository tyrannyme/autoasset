"""Run a program on a Windows desktop nobody sees, use its window and take pictures of it.

    pythonw tools/windows/hidden.py LOG SECONDS PROGRAM ARGS... -- STEPS...

Steps: `at X Y` says what Windows takes that spot for, `move X Y`, `press X Y`, `release X Y`,
`click X Y`, `drag X Y` (a slow move with the button down; all from the window's top left, in real
pixels), `hold KEY`, `let KEY`, `key KEY` (a letter, or space ctrl shift alt left right esc enter delete f10), `menus` (Windows menu state), `size W H`, `rects`, `shot FILE.bmp`,
`wait MS`, `wheel X Y NOTCHES` (positive down), `fine X Y STEPS` (quarter notches), `back`, `forward`, `names` (with the test script button-names.ps1 beside this file). Needs a session with a screen: from ssh, start it as an interactive scheduled task."""
import ctypes as C, struct, sys, time
from ctypes import wintypes as W

u, k, g = C.WinDLL("user32", use_last_error=True), C.WinDLL("kernel32", use_last_error=True), C.WinDLL("gdi32")
for f in (u.CreateDesktopW, u.GetDC, g.CreateCompatibleDC, g.CreateCompatibleBitmap, g.SelectObject): f.restype = C.c_void_p
u.SendMessageW.restype = C.c_ssize_t
P = C.c_void_p
u.SendMessageW.argtypes = u.PostMessageW.argtypes = [P, W.UINT, C.c_size_t, C.c_ssize_t]
u.CreateDesktopW.argtypes = [W.LPCWSTR, P, P, W.DWORD, W.DWORD, P]
for f in (u.SetThreadDesktop, u.CloseDesktop, u.GetDC, u.IsZoomed, u.IsIconic, u.IsWindowVisible, u.IsWindow, g.DeleteDC, g.DeleteObject, g.CreateCompatibleDC): f.argtypes = [P]
u.GetWindowRect.argtypes = u.GetClientRect.argtypes = u.ClientToScreen.argtypes = u.ScreenToClient.argtypes = [P, P]
u.PrintWindow.argtypes = [P, P, W.UINT]; g.SelectObject.argtypes = [P, P]; g.CreateCompatibleBitmap.argtypes = [P, C.c_int, C.c_int]
g.GetDIBits.argtypes = [P, P, W.UINT, W.UINT, P, P, W.UINT]
u.SetWindowPos.argtypes = [P, P] + [C.c_int] * 4 + [W.UINT]
u.GetWindowThreadProcessId.argtypes = [P, P]
KEYS = {"f10": 0x79, "left": 0x25, "right": 0x27, "alt": 0x12, "space": 0x20, "ctrl": 0x11, "shift": 0x10, "esc": 0x1b, "enter": 0x0d, "delete": 0x2e}
def key(w, name, down):
    # Windows gives a hidden desktop no hardware input. The window gets the same messages, and the
    # state of the keys, which it asks for beside them, is set for the two threads together.
    n = KEYS.get(name) or ord(name.upper()); st = (C.c_ubyte * 256)(); u.GetKeyboardState(st); st[n] = 0x80 if down else 0
    if n in (0x10, 0x11): st[n + (0x90 if n == 0x10 else 0x91)] = st[n]
    if n == 0x12: st[0xa4] = st[n]
    u.SetKeyboardState(st); lp = 1 | u.MapVirtualKeyW(n, 0) << 16 | (0 if down else 0xc0000000)
    # Without the extended bit Alt+Left/Right types the numeric keypad sequence 46.
    if name in ("left", "right"): lp |= 1 << 24
    msg = 0x100 if down else 0x101
    if st[0x12] or n == 0x12:
        msg += 4
        lp |= 1 << 29
    elif n == 0x79: msg += 4  # F10 is a system key even without Alt.
    u.PostMessageW(w, msg, n, C.c_int32(lp).value); time.sleep(0.05)

class GuiThread(C.Structure):
    _fields_ = [("size", W.DWORD), ("flags", W.DWORD), ("active", P), ("focus", P), ("capture", P),
                ("menu", P), ("move", P), ("caret", P), ("rect", W.RECT)]

class Start(C.Structure):
    _fields_ = [("cb", W.DWORD), ("r", W.LPWSTR), ("desk", W.LPWSTR), ("title", W.LPWSTR)] + [(n, W.DWORD) for n in "x y w h cw ch fill flags".split()] + [("show", W.WORD), ("n", W.WORD), ("p", P), ("i", P), ("o", P), ("e", P)]
class Made(C.Structure):
    _fields_ = [("process", P), ("thread", P), ("pid", W.DWORD), ("tid", W.DWORD)]

log = open(sys.argv[1], "w", buffering=1)
def say(*a): print(*a, file=log)

def rects(w):
    a, b, o = W.RECT(), W.RECT(), W.POINT(0, 0)
    u.GetWindowRect(w, C.byref(a)); u.GetClientRect(w, C.byref(b)); u.ClientToScreen(w, C.byref(o))
    return (a.left, a.top, a.right - a.left, a.bottom - a.top), (o.x, o.y, b.right, b.bottom)

def name_of(w):
    b = C.create_unicode_buffer(99); u.GetClassNameW(P(w), b, 99); return b.value

def shot(w, path):
    _, (_, _, cw, ch) = rects(w); d = u.GetDC(None); m = g.CreateCompatibleDC(d); b = g.CreateCompatibleBitmap(d, cw, ch); old = g.SelectObject(m, b)
    ok = u.PrintWindow(w, m, 3); g.SelectObject(m, old)     # 1: without the frame, 2: what the graphics card drew
    head = struct.pack("<IiiHHIIiiII", 40, cw, -ch, 1, 32, 0, cw * ch * 4, 0, 0, 0, 0); px = C.create_string_buffer(cw * ch * 4); info = C.create_string_buffer(head, 64)
    g.GetDIBits(m, b, 0, ch, px, info, 0); g.DeleteObject(b); g.DeleteDC(m)
    open(path, "wb").write(struct.pack("<2sIII", b"BM", 54 + len(px.raw), 0, 54) + head + px.raw)
    say("shot", path, ok, cw, ch, "blank" if len(set(px.raw[::997])) < 4 else "")

def main():
    cut = sys.argv.index("--"); limit = time.time() + float(sys.argv[2]); line = " ".join('"%s"' % a if " " in a else a for a in sys.argv[3:cut])
    u.SetProcessDpiAwarenessContext(P(-4)); name = "auto-hidden-%d" % k.GetCurrentProcessId()
    desk = u.CreateDesktopW(name, None, None, 0, 0x10000000, None)
    if not desk or not u.SetThreadDesktop(desk): say("no desktop", C.get_last_error()); return
    s, p = Start(), Made(); s.cb = C.sizeof(s); s.desk = name
    if not k.CreateProcessW(None, C.create_unicode_buffer(line), None, None, False, 0x08000000, None, None, C.byref(s), C.byref(p)): say("no start", C.get_last_error()); return
    try:
        w = None; small = set(); Each = C.WINFUNCTYPE(W.BOOL, P, C.c_ssize_t)
        def look(h, _):
            nonlocal w; n = W.DWORD(); u.GetWindowThreadProcessId(h, C.byref(n))
            if n.value == p.pid and u.IsWindowVisible(h):
                if rects(h)[1][2] >= 300: w = h; return False
                small.add((rects(h)[0], name_of(h)))     # a driver or Windows itself puts up small ones
            return True
        while not w and time.time() < limit: u.EnumDesktopWindows(P(desk), Each(look), 0); time.sleep(0.05)
        say("window", bool(w), *small); time.sleep(1); held, last = 0, (0, 0)
        u.AttachThreadInput(k.GetCurrentThreadId(), u.GetWindowThreadProcessId(w, None), True)
        for step in sys.argv[cut + 1:]:
            v = step.split(); n = [int(x) for x in v[1:]] if v[0] not in ("shot", "hold", "let", "key") else []; to = lambda: (n[1] & 0xffff) << 16 | n[0] & 0xffff
            if not u.IsWindow(w): say("window closed before", step); break
            if v[0] == "wait": time.sleep(n[0] / 1000)
            elif v[0] in ("back", "forward"):
                button = 1 if v[0] == "back" else 2
                for msg in (0x020b, 0x020c):
                    assert u.PostMessageW(w, msg, button << 16, 0)
                time.sleep(0.15)
            elif v[0] == "names":
                probe = Made()
                cmd = f"cmd /c powershell -NoProfile -ExecutionPolicy Bypass -File button-names.ps1 {w} > names.log 2>&1"
                if not k.CreateProcessW(None, C.create_unicode_buffer(cmd), None, None, False, 0x08000000, None, None, C.byref(s), C.byref(probe)):
                    raise C.WinError(C.get_last_error())
                try:
                    status = W.DWORD()
                    k.WaitForSingleObject(P(probe.process), 10000)
                    k.GetExitCodeProcess(P(probe.process), C.byref(status))
                    say("names exit", status.value)
                finally:
                    k.CloseHandle(P(probe.thread)); k.CloseHandle(P(probe.process))
            elif v[0] == "menus":
                info = GuiThread()
                info.size = C.sizeof(info)
                if not u.GetGUIThreadInfo(u.GetWindowThreadProcessId(w, None), C.byref(info)):
                    raise C.WinError(C.get_last_error())
                say("native menu", bool(info.menu or info.flags & 0x1c))
            elif v[0] == "shot": shot(w, v[1])
            elif v[0] == "rects": say("rects", *rects(w), "maximised", u.IsZoomed(w), "minimised", u.IsIconic(w))
            elif v[0] == "size": u.SetWindowPos(w, None, 0, 0, n[0], n[1], 0x16)
            elif v[0] in ("wheel", "fine"):
                (x, y, _, _) = rects(w)[1]
                point = ((y+n[1]) & 0xffff) << 16 | ((x+n[0]) & 0xffff)
                delta = 120 if v[0] == "wheel" else 30
                for _ in range(abs(n[2])):
                    u.PostMessageW(w, 0x20a, ((-delta if n[2]>0 else delta) & 0xffff) << 16, point)
            elif v[0] == "at":
                (x, y, _, _) = rects(w)[1]; say(step, "->", u.SendMessageW(w, 0x84, 0, (y + n[1] & 0xffff) << 16 | x + n[0] & 0xffff))
            elif v[0] in ("hold", "let", "key"):
                if v[0] != "let": key(w, v[1], True)
                if v[0] != "hold": key(w, v[1], False)
            elif v[0] == "drag":
                for i in range(1, 21):
                    x, y = (int(a + (b - a) * i / 20) for a, b in zip(last, n)); u.PostMessageW(w, 0x200, held, y << 16 | x); time.sleep(0.015)
                last = tuple(n)
            else:
                last = tuple(n); held = 1 if v[0] == "press" else 0
                if v[0] in ("move", "click"): u.PostMessageW(w, 0x200, 0, to()); time.sleep(0.05)
                if v[0] in ("press", "click"): u.PostMessageW(w, 0x201, 1, to()); time.sleep(0.05)
                if v[0] in ("release", "click"): u.PostMessageW(w, 0x202, 0, to()); time.sleep(0.1)
        code = W.DWORD(); k.WaitForSingleObject(P(p.process), 500); k.GetExitCodeProcess(P(p.process), C.byref(code)); say("still open" if code.value == 259 else "ended %d" % code.value)
    finally:
        k.TerminateProcess(P(p.process), 1); k.CloseHandle(P(p.process)); k.CloseHandle(P(p.thread)); u.CloseDesktop(desk)

try: main()
except BaseException as e: say(repr(e))
finally: say("done"); log.close()
