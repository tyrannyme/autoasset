"""Measure generated inputs. Run in a memory-capped scope on Linux."""
import collections
import json
import os
from pathlib import Path
import statistics
import subprocess
import sys
import tempfile
import time

from fixtures import fixture


if os.name == "nt":
    import ctypes
    from ctypes import wintypes

    class Counters(ctypes.Structure):
        _fields_ = [("size", wintypes.DWORD), ("faults", wintypes.DWORD),
                    ("peak", ctypes.c_size_t), ("other", ctypes.c_size_t*7)]

    def windows_measure(binary, home, *args, quiet=False):
        stats = Counters()
        stats.size = ctypes.sizeof(stats)
        start = time.perf_counter_ns()
        with subprocess.Popen([binary, "--home", home, *args], stdout=subprocess.PIPE,
                              stderr=subprocess.DEVNULL if quiet else None,
                              creationflags=subprocess.IDLE_PRIORITY_CLASS | subprocess.CREATE_NO_WINDOW) as p:
            out, _ = p.communicate()
            ms = (time.perf_counter_ns()-start)/1e6
            if not ctypes.windll.psapi.GetProcessMemoryInfo(wintypes.HANDLE(int(p._handle)),
                                                            ctypes.byref(stats), stats.size):
                raise ctypes.WinError()
            assert p.returncode == 0, out
            return ms, stats.peak / 1048576, json.loads(out)


def measure(bin_path, home, *args, quiet=False):
    if os.name == "nt":
        return windows_measure(bin_path, home, *args, quiet=quiet)
    stats = home.parent / "rss"
    start = time.perf_counter_ns()
    r = subprocess.run(["/usr/bin/time", "-f", "%M", "-o", stats, bin_path, "--home", home, *args],
                       check=True, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL if quiet else None)
    ms = (time.perf_counter_ns() - start) / 1e6
    return ms, int(stats.read_text()) / 1024, json.loads(r.stdout)


def cache(source, cold):
    for path in source.rglob("*"):
        if path.is_file():
            with path.open("rb") as f:
                if cold:
                    os.posix_fadvise(f.fileno(), 0, 0, os.POSIX_FADV_DONTNEED)
                else:
                    f.read()


def main():
    rust, blood = [Path(p).resolve() for p in sys.argv[1:3]]
    repeats = int(sys.argv[3]) if len(sys.argv) > 3 else 5
    with tempfile.TemporaryDirectory() as temp:
        base = Path(temp)
        source = base / "library"
        fixture(source, large=True)
        for f in source.rglob("*"):
            if f.is_file() and os.name != "nt":
                with f.open("rb") as fd:
                    os.fsync(fd.fileno())
        rows = collections.defaultdict(list)
        for i in range(repeats):
            for mode in ("serial", "default"):
                threads = ["-j", "1"] if mode == "serial" else []
                for cold in ((False,) if os.name == "nt" else (True, False)):
                    pair = [("rust", rust), ("blood", blood)]
                    for lang, binary in (reversed(pair) if i % 2 else pair):
                        home = base / f"{i}-{mode}-{cold}-{lang}"
                        measure(binary, home, "add", source, "--exclude", "Excluded")
                        cache(source, cold)
                        def record(what, *args):
                            ms, rss, out = measure(binary, home, *args)
                            rows[mode, lang, what].append((ms, rss))
                            return out

                        result = record("cold" if cold else "warm", "scan", "--no-thumbs", *threads)
                        assert result["scans"][0]["read_errors"] == 0
                        if "--profile" in sys.argv:
                            for stage, seconds in result["scans"][0]["seconds"].items():
                                key = "cold" if cold else "warm"
                                rows[mode, lang, key+"."+stage].append((1000*seconds, 0))
                        if cold:
                            continue
                        record("first search", "search", "stone", "wall")
                        record("startup+sources", "sources")
                        record("unchanged", "scan", "--no-thumbs", *threads)
                        if "--scan-only" not in sys.argv:
                            thumbs = record("thumbs", "thumbs", *threads)
                            assert thumbs["failed"] == 0, thumbs
                            from parity import mcp
                            with mcp(binary, home) as call:
                                query = {"name": "search", "arguments": {"query": "stone wall"}}
                                call("tools/call", query)
                                start = time.perf_counter_ns()
                                for _ in range(50):
                                    assert "isError" not in call("tools/call", query)["result"]
                                rows[mode, lang, "repeat MCP"].append(((time.perf_counter_ns()-start)/50e6, 0))
        for key, times in rows.items():
            print(*key, *(round(statistics.median(v), 3) for v in zip(*times)))


if __name__ == "__main__":
    main()
