"""What a newcomer met in 0.2.2: sounds folded into one, good pictures called broken, ZIPs that were skipped in silence,
kinds that don't exist. `trust.py NEW [OLD]`; with OLD, a program that still folded sounds, its catalog is brought along."""
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zipfile

try:
    import pty
except ImportError:
    pty = None  # Windows: what a terminal shows is tried by hand there

from catalog import cli
from fixtures import png
from useful import sound


def glb(seed):
    points = struct.pack("<9f", 0, 0, 0, 1, 0, 0, 0, 1+seed, 0)
    doc = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
           "meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}], "buffers": [{"byteLength": len(points)}],
           "bufferViews": [{"buffer": 0, "byteLength": len(points)}],
           "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1+seed, 0]}]}
    text = json.dumps(doc).encode()
    text += b" " * (-len(text) % 4)
    body = struct.pack("<II", len(text), 0x4E4F534A)+text+struct.pack("<II", len(points), 0x004E4942)+points
    return struct.pack("<4sII", b"glTF", 2, 12+len(body))+body


def refuses(binary, home, *args):
    p = subprocess.run([binary, "--home", home, *args], capture_output=True, text=True)
    assert p.returncode, args
    return p.stdout+p.stderr


def terminal(binary, home, *args):
    """What a person sees who types it: the output goes to a terminal."""
    here, there = pty.openpty()
    with subprocess.Popen([binary, "--home", home, *args], stdin=subprocess.DEVNULL, stdout=there, stderr=there) as p:
        os.close(there)
        out = b""
        try:
            while part := os.read(here, 65536):
                out += part
        except OSError:
            pass
        os.close(here)
    return p.returncode, out.decode().replace("\r\n", "\n")


def names(binary, home, *args):
    return [i["name"] for i in cli(binary, home, "search", *args, "--limit=100")["items"]]


def build(root):
    for pack in ("Iron Noises", "Walk Cycle", "Long Names", "Stone Hall"):
        (root/pack).mkdir(parents=True)
    for i in range(1, 13):
        sound(root/"Iron Noises"/f"metal_{i:02}.wav", i, .2)
        (root/"Walk Cycle"/f"hero_walk_{i:02}.png").write_bytes(png(i))
    for i, tail in enumerate((b"", b"\0"*16, b"\n", b"made by a tool", png(99)[-12:])):
        (root/"Long Names"/f"tail{'abcde'[i]}.png").write_bytes(png(50+i)+tail)
    (root/"Long Names"/"cut.png").write_bytes(png(70)[:40])
    for i, name in enumerate(("barrel", "torch", "gate")):
        (root/"Stone Hall"/f"{name}.gltf.glb").write_bytes(glb(i))
        (root/"Stone Hall"/f"{name}.obj").write_text(f"v 0 0 0\nv 1 0 0\nv 0 {1+i} 0\nf 1 2 3\n")
    with zipfile.ZipFile(root/"Whole.zip", "w") as z:
        z.writestr("Whole/lamp.obj", "v 0 0 0\nv 1 0 0\nv 0 9 0\nf 1 2 3\n")
    (root/"Half.zip").write_bytes((root/"Whole.zip").read_bytes()[:60])


def check(binary, home, root):
    """What a catalog of this library has to say, a new one or one that was brought along."""
    metal = names(binary, home, "metal")
    assert sorted(metal) == [f"Metal {i:02}" for i in range(1, 13)], metal
    by_name = names(binary, home, "metal", "--sort=name")
    assert by_name == sorted(by_name)
    assert len(names(binary, home, "--kind=audio")) == 12
    assert names(binary, home, "hero walk") == ["Hero walk"]
    assert sorted(names(binary, home, "--kind=model")) == ["Barrel", "Gate", "Lamp", "Torch"]


def test(binary, old=None):
    with tempfile.TemporaryDirectory() as temp:
        base = Path(temp)
        root, home = base/"library", base/"home"
        os.environ["AUTO_PROJECTS_FILE"] = str(base/"projects.json")
        build(root)

        # before there is anything: what to do first
        assert "add" in cli(binary, home, "search", "barrel")["next"]
        cli(binary, home, "add", root)
        assert "scan" in cli(binary, home, "search", "barrel")["next"]

        said = cli(binary, home, "scan", "-j4")
        broken = [b for s in said["scans"] for b in s["broken_zips"]]
        assert len(broken) == 1 and "Half.zip" in json.dumps(broken), broken
        assert not pty or "Download it again" in terminal(binary, home, "scan")[1]+terminal(binary, home, "check")[1]
        assert "Half.zip" in json.dumps(cli(binary, home, "check"))
        check(binary, home, root)

        # every one of the pictures with something after their end is there; the one that is cut short says why
        again = cli(binary, home, "thumbs", "--retry")
        assert again["failed"] == 1 and again["reasons"][0]["count"] == 1 and again["reasons"][0]["why"], again
        assert not pty or again["reasons"][0]["why"] in terminal(binary, home, "thumbs", "--retry")[1]

        # a ZIP that was downloaded again is read, and no longer named
        (root/"Half.zip").write_bytes((root/"Whole.zip").read_bytes())
        said = cli(binary, home, "scan", "-j4")
        assert not any(s["broken_zips"] for s in said["scans"])
        assert "Half.zip" not in json.dumps(cli(binary, home, "check"))

        # kinds, as people call them, and none that doesn't exist
        assert names(binary, home, "--kind=sound") == names(binary, home, "--kind=audio")
        no = refuses(binary, home, "search", "--kind=spaceship")
        assert all(k in no for k in ("model", "image", "audio", "font", "video")), no
        assert "relevance" in refuses(binary, home, "search", "--sort=loudest")

        # a slip of the finger
        assert cli(binary, home, "search", "barel")["did_you_mean"] == "barrel"
        assert cli(binary, home, "search", "metl")["did_you_mean"] == "metal"
        assert "did_you_mean" not in cli(binary, home, "search", "submarine")
        assert not pty or "Did you mean" in terminal(binary, home, "search", "barel")[1]

        # words in a terminal, JSON when something else reads it
        one = cli(binary, home, "search", "barrel")["items"][0]["id"]
        pack = cli(binary, home, "packs", "iron")["items"][0]["id"]
        for args in () if not pty else (["overview"], ["sources"], ["counts"], ["search", "metal"], ["packs"], ["show", one], ["show", pack], ["check"],
                     ["scan"], ["thumbs"], ["notes", pack], ["search", "--kind=spaceship"], ["show", "nothing"]):
            code, text = terminal(binary, home, *args)
            assert text.strip() and not text.lstrip().startswith(("{", "[")), (args, text[:200])
            assert (code != 0) == (args[-1] in ("--kind=spaceship", "nothing")), args

        if old:
            home = base/"older"
            cli(old, home, "add", root)
            cli(old, home, "scan", "-j4")
            assert len(names(old, home, "--kind=audio")) < 12, "the older one doesn't fold sounds"
            cli(binary, home, "scan", "-j4")
            check(binary, home, root)
            # the pictures it gave up on are tried again, once
            assert cli(binary, home, "thumbs")["made"] == 0
            assert cli(binary, home, "thumbs", "--retry")["failed"] == 1
    print("sounds, pictures, ZIPs, kinds and words are what they say")


if __name__ == "__main__":
    test(*(Path(p).resolve() for p in sys.argv[1:]))
