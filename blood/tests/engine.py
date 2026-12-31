"""Cross-platform background scans, source immutability, variants and destination checks."""
from pathlib import Path
import json
import subprocess
import sys
import tempfile
import time

from fixtures import fixture
from parity import server


def test(binary):
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        source, home = root/"library", root/"catalog"
        fixture(source)
        def manifest():
            return {p.relative_to(source): (p.stat().st_mtime_ns, p.read_bytes())
                    for p in source.rglob("*") if p.is_file()}
        original = manifest()

        def cli(*args, ok=True):
            p = subprocess.run([binary, "--home", home, *args], capture_output=True)
            assert (p.returncode == 0) == ok, (p.returncode, p.stdout, p.stderr)
            return json.loads(p.stdout)

        cli("add", source, "--exclude", "Excluded")
        with server(binary, home, "--rescan-minutes", "0", "-j", "2") as request:
            for _ in range(100):
                status = request("/v1/status")[-1]
                if status["catalog"]["assets"] and not status["busy"]:
                    break
                time.sleep(.05)
            assert status["catalog"] == dict(assets=4, packs=5, packs_indexing=0), status
            assert status["indexer"]["phase"] == "idle"
            assert status["indexer"]["files_done"] == status["indexer"]["files_total"] == 4
            assert request("/v1/scan", {})[-1]["started"]
            items = request("/v1/assets")[-1]["items"]
        assert {x["id"] for x in items} == {
            "fbxymp4mh39zfd84", "thvx601vbbjs4f1z", "gqr9ryrpbgbgj9w6", "pejwmg9fspe55ba0"}
        model = next(x for x in items if x["kind"] == "model")
        assert model["materials"] == 1 and model["license"] == "MIT"
        assert next(x for x in items if x["kind"] == "image")["license"] == "CC0-1.0"
        assert next(x for x in items if x["kind"] == "audio")["copies"] == 2
        assert "refusing" in cli("materialize", model["id"], source/"out", ok=False)["error"]
        if sys.platform != "win32":
            (root/"linked").symlink_to(source, target_is_directory=True)
            assert "refusing" in cli("materialize", model["id"], root/"linked"/"sub", ok=False)["error"]
        cli("add", source, "--exclude", "Excluded", "--exclude", "/Ship Kit/")
        result = cli("scan", "--no-thumbs")["scans"][0]
        assert result["zips_reused"] == 1 and result["zips_listed"] == 0
        assert result["deleted_files"] == 4 and result["assets_total"] == 3, result
        cli("add", source, "--exclude", "Excluded")
        result = cli("scan", "--no-thumbs")["scans"][0]
        assert result["new_files"] == 4 and result["assets_total"] == 4, result
        assert manifest() == original
        print("Background scan, IDs, copies, licenses, changes and source protection passed")


if __name__ == "__main__":
    test(Path(sys.argv[1]).resolve())
