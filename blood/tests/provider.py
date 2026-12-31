"""Offline provider integration. Run with an absolute path to the Blood binary on Linux."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from fixtures import fixture

# Only the stand-in is on PATH. Check the transport envelope, not a live endpoint.
CURL = r'''
import json, sys
args = sys.argv[1:]
assert args[:2] == ["-q", "--silent"] and "--config" in args
assert all("fixture-key" not in arg for arg in args)
auth, payload = sys.stdin.read().splitlines()
assert "fixture-key" in json.loads(auth.split(" = ", 1)[1])
body = json.loads(json.loads(payload.split(" = ", 1)[1]))
assert body["model"] == "test"
parts = body["messages"][-1]["content"]
prompt, = [p["text"] for p in parts if p["type"] == "text"]
assert "Describe this" in prompt and "/tmp/" not in prompt
answer = json.dumps(dict(description="A little boat", tags=["sea", "Sea"], license=""))
if "system" in body:
    assert "anthropic" in args[-3]
    print(json.dumps(dict(content=[dict(type="text", text=answer)])))
else:
    assert "response_format" in body
    print(json.dumps(dict(choices=[dict(message=dict(content=answer))])))
'''


def test(binary):
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        fixture(root/"source")
        tool = root/"curl"
        tool.write_text(f"#!{sys.executable}\n"+CURL)
        tool.chmod(0o700)
        for provider in ["openai", "anthropic", "openrouter"]:
            env = {"PATH": str(root), provider.upper()+"_API_KEY": "fixture-key"}
            def run(*args):
                return json.loads(subprocess.check_output([binary, "--home", root/provider, *args], env=env))
            run("add", root/"source", "--exclude", "Excluded")
            run("scan", "-j", "2")
            for scope in ["packs", "assets"]:
                result = run("ai", "--model", "test", "--scope", scope, "--limit", "2", "--concurrency", "2")
                assert result == {"author": provider+"/test", "described": 2, "failed": []}, result
            asset = run("search", "boat")["items"][0]["id"]
            notes = run("notes", asset)
            assert {n["field"] for n in notes} == {"tags", "description"}
            assert all(n["origin"] == "ai" and n["author"] == provider+"/test" for n in notes)
            assert run("revert", asset, "--ai") == {"reverted": 2}
            print(provider, "offline calls and notes passed")


if __name__ == "__main__":
    test(Path(sys.argv[1]).resolve())
