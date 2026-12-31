"""Check group redirects, repeat copies, explicit replacement and pack layout."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

from catalog import cli
from fixtures import fixture
from parity import mcp


def contents(folder):
    return {p.relative_to(folder).as_posix(): p.read_bytes() for p in folder.rglob("*") if p.is_file()}


def test(binary):
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        source, home, project = root/"library", root/"catalog", root/"project"
        fixture(source)
        original = contents(source)

        def run(*args):
            return cli(binary, home, *args)

        run("add", source)
        run("scan", "--no-thumbs")
        asset, = run("search", "--kind", "model")["items"]
        ship = asset["id"]
        pack = asset["pack"]["id"]
        model_files = contents(source/"Ship Kit")
        missing = root/"future"/"new"/"project"
        plan = run("materialize", "--plan", ship, missing, "--license")
        assert plan["estimate"] and plan["files"] == 4 and plan["bytes"] == sum(map(len, model_files.values()))
        assert abs(plan["free"]-shutil.disk_usage(root).free) < 128*1024*1024
        assert not missing.parent.parent.exists()
        texture = project/"Textures/sail.png"
        texture.parent.mkdir(parents=True)
        payload = model_files["Textures/sail.png"]
        # Same name and length, different last byte.
        existing = payload[:-1]+bytes([payload[-1] ^ 1])
        texture.write_bytes(existing)
        result = run("materialize", ship, project, "--license")
        redirected = Path(result["redirected_to"])
        assert redirected.parent.samefile(project)
        assert len(result["conflicts"]) == 1 and Path(result["conflicts"][0]).samefile(texture)
        assert contents(redirected) == model_files
        assert not (project/"OBJ").exists() and texture.read_bytes() == existing
        assert result["skipped_existing"] == [] and len(result["copied"]) == 4
        retry = run("materialize", ship, project, "--license")
        assert retry["redirected_to"] == result["redirected_to"]
        assert not retry["copied"] and len(retry["skipped_existing"]) == 4
        (redirected/"Textures/sail.png").write_bytes(existing)
        (redirected/"License.md").unlink()
        blocked = subprocess.run([binary, "--home", home, "materialize", ship, project, "--license"],
                                 capture_output=True)
        assert blocked.returncode and b"different files" in blocked.stdout
        assert not (redirected/"License.md").exists()
        overwrite = run("materialize", ship, project, "--license", "--overwrite")
        assert "conflicts" not in overwrite and texture.read_bytes() == payload
        assert len(overwrite["copied"]) == 4
        same = run("materialize", ship, project, "--license")
        assert "conflicts" not in same and len(same["skipped_existing"]) == 4

        dest = root/"packs"
        result = run("materialize", pack, dest)
        assert result["asset"] == pack and result["bytes"] == sum(map(len, model_files.values()))
        assert contents(dest/result["pack"]) == model_files
        (dest/result["pack"]/"License.md").write_bytes(b"another license")
        result = run("materialize", pack, dest)
        assert len(result["conflicts"]) == 1 and contents(Path(result["redirected_to"])) == model_files
        font, = run("packs", "--kind", "font")["items"]
        with mcp(binary, home) as call:
            response = call("tools/call", {"name": "materialize", "arguments": {"id": font["id"], "dest": str(dest)}})
            result = json.loads(response["result"]["content"][0]["text"])
        assert result["asset"] == font["id"] and len(result["copied"]) == 3
        with zipfile.ZipFile(source/"fonts.zip") as archive:
            expected = {p.split("/", 1)[1]: archive.read(p) for p in archive.namelist() if "__MACOSX" not in p}
        assert contents(dest/font["name"]) == expected
        both = run("materialize", "--plan", pack, font["id"], missing)
        assert both["files"] == 7 and both["bytes"] == plan["bytes"]+sum(map(len, expected.values()))
        mixed = run("materialize", "--plan", ship, font["id"], dest, "--license")
        assert mixed["bytes"] == both["bytes"] and mixed["files"] == 7
        assert not missing.exists()
        refused = subprocess.run([binary, "--home", home, "materialize", "--plan", pack, source/"project"],
                                 capture_output=True)
        assert refused.returncode and b"refusing" in refused.stdout
        assert not list(dest.rglob("*.zip"))
        if sys.platform != "win32":
            child = root/"blocked"/result["pack"]
            child.parent.mkdir()
            child.symlink_to(source, target_is_directory=True)
            blocked = subprocess.run([binary, "--home", home, "materialize", font["id"], child.parent],
                                     capture_output=True)
            assert blocked.returncode and b"refusing" in blocked.stdout
            outside = root/"elsewhere"
            outside.mkdir()
            child.unlink()
            child.symlink_to(outside, target_is_directory=True)
            blocked = subprocess.run([binary, "--home", home, "materialize", font["id"], child.parent],
                                     capture_output=True)
            assert blocked.returncode and b"refusing" in blocked.stdout and not contents(outside)
        assert original == contents(source)
        print("Content conflicts, unchanged copies, overwrite, loose and zipped packs passed")


if __name__ == "__main__":
    test(Path(sys.argv[1]).resolve())
