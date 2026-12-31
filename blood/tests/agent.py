"""A first job by the command line and by MCP, slips of the pen, and what is in the way. tests/agent.py PROGRAM"""
import json, os, subprocess, sys, tempfile
from pathlib import Path

from fixtures import fixture
from parity import mcp

binary = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as temp:
    base = Path(temp)
    fixture(base/"library")
    home, project = base/"home", base/"project"
    project.mkdir()

    def cli(*args, code=0):
        p = subprocess.run([binary, "--home", home, *args], capture_output=True, text=True, cwd=project)
        assert p.returncode == code, (args, p.returncode, p.stdout, p.stderr)
        return p.stdout if p.stdout else p.stderr

    def data(*args, code=0):
        return json.loads(cli(*args, "--json", code=code))

    # nothing there yet: each says what to do, and the code says that it blocks
    assert not home.exists() and "search barrel" in cli("guide") and not home.exists()
    assert [p["code"] for p in data("check", code=1)["problems"]] == ["no_folders"]
    cli("add", base/"library")
    assert data("check", code=1)["problems"][0]["code"] == "not_scanned"
    cli("scan", "--no-thumbs")
    c = data("check")
    assert c["ok"] and c["assets"] > 0, c

    # find, look, copy
    assert len(cli("guide").splitlines()) < 15
    for line in cli("guide", "list").splitlines():
        assert cli("guide", line.split()[0])
    ship = data("search", "ship")["items"][0]
    short = data("show", ship["id"], "--brief")
    full = data("show", ship["id"])
    assert len(json.dumps(short)) < len(json.dumps(full))
    assert short["license"]["name"] == "MIT" and "Permission is hereby granted" in short["license"]["words"]
    assert sorted(short["needs"]) == ["OBJ/ship.mtl", "Textures/sail.png"] and short["copies"]["files"] == 3
    assert short["id"] == data("show", "SHIP", "--brief")["id"]
    # A temporary directory can sit behind a symlink. The catalog stores resolved source paths.
    kit = (base/"library/Ship Kit").resolve()
    assert short["file"] == str(kit/"OBJ/ship.obj"), short["file"]
    assert cli("show", ship["id"], "--brief", "--text").count("\n") < 12
    dry = data("materialize", ship["id"], "assets", "--license", "--dry-run")
    assert dry["dry_run"] and not list(project.iterdir())
    done = data("materialize", ship["id"], "assets", "--license")
    assert done["copied"] == dry["copied"] and done["bytes"] == dry["bytes"] and "dry_run" not in done
    there = data("show", ship["id"], "--brief", "--to", "assets")
    assert len(there["already_there"]) == 3 and there["conflicts"] == []
    (project/"assets/OBJ/ship.obj").write_text("mine")
    there = data("show", ship["id"], "--brief", "--to", "assets")
    assert len(there["conflicts"]) == 1 and not Path(there["redirected_to"]).exists()
    before = sorted(project.rglob("*"))
    assert data("materialize", ship["id"], "assets", "--dry-run")["redirected_to"] == there["redirected_to"]
    assert sorted(project.rglob("*")) == before
    assert data("list")["items"] == data("packs")["items"]
    pack = data("list", "ship")["items"][0]
    assert data("show", pack["id"], "--brief")["locations"] == [str(kit)]
    assert "next: --offset 1" in cli("search", "--limit", "1", "--text")

    # slips of the pen
    for args, code, word, following in [
            (["serach", "ship"], 1, "'search'", "autoasset --help"),
            (["search", "ship", "--limt", "2"], 2, "'--limit'", "autoasset search --help"),
            (["guide", "coyp"], 2, "'copy'", "autoasset guide list"),
            (["show", "absent"], 1, "no asset or pack with id absent", "autoasset search absent --text"),
            (["show", ship["id"], "--to", "assets"], 1, "--brief", "autoasset guide show")]:
        said = cli(*args, "--json", code=code)
        said = json.loads(said)
        assert word in said["error"] and said["next"] == following, said
        assert "unknown command" not in cli(*said["next"].split()[1:], code=0)

    for wrong in ["--dryRun", "--dry_run", "--dryrun"]:
        assert "Did you mean '--dry-run'?" in cli("materialize", ship["id"], "untouched", wrong, code=2)
        assert not (project/"untouched").exists()

    # a copy that breaks off at its second file: what is there, what failed, what was left out
    if os.name == "posix" and os.geteuid() != 0:
        half = project/"half"
        (half/"Textures").mkdir(parents=True)
        (half/"OBJ").mkdir()
        (half/"OBJ/mine.txt").write_text("mine")
        second = kit/"Textures/sail.png"
        second.chmod(0)
        said = data("materialize", ship["id"], "half", "--license", code=1)
        second.chmod(0o644)
        assert said["error"].startswith("The copy broke off: cannot read") and "stopped" not in said
        assert [Path(p).name for p in said["new"]] == ["ship.obj"] and Path(said["new"][0]).exists()
        assert [Path(f["to"]).name for f in said["failed"]] == ["sail.png"]
        assert [Path(p).name for p in said["left_out"]] == ["ship.mtl", "License.md"]
        # a place that can't be written, and one of its own that is replaced: that one is not called new
        (half/"OBJ/ship.obj").write_text("older")
        (half/"OBJ").chmod(0o555)
        said = json.loads(cli("materialize", ship["id"], "half", "--overwrite", "--json", code=1))
        (half/"OBJ").chmod(0o755)
        assert said["new"] == [] and (half/"OBJ/ship.obj").read_text() == "older", said
        said = data("materialize", ship["id"], "half", "--overwrite")
        assert [Path(p).name for p in said["replaced"]] == ["ship.obj"] and "failed" not in said
        (half/"OBJ/ship.obj").unlink(); (half/"Textures/sail.png").unlink()
        (half/"Textures").chmod(0o555)
        with mcp(binary, home) as call:
            r = call("tools/call", {"name": "materialize", "arguments": {"id": ship["id"], "dest": str(half)}})["result"]
        (half/"Textures").chmod(0o755)
        said = json.loads(r["content"][0]["text"])
        assert r["isError"] and [Path(p).name for p in said["new"]] == ["ship.obj"] and said["left_out"] == []
        assert "delete the files in new and nothing else" in said["next"]
        assert not list((half/"Textures").iterdir()) and (half/"OBJ/mine.txt").read_text() == "mine"
        again = data("materialize", ship["id"], "half")
        assert [Path(f["to"]).name for f in again["copied"]] == ["sail.png"] and len(again["skipped_existing"]) == 2

    with mcp(binary, home) as call:
        def tool(name, wrong=False, **args):
            r = call("tools/call", {"name": name, "arguments": args})["result"]
            assert bool(r.get("isError")) == wrong, r
            assert [p["type"] for p in r["content"]] == ["text"]
            return r["content"][0]["text"]
        names = [t["name"] for t in call("tools/list", {})["result"]["tools"]]
        assert names == ["guide", "show", "projects", "check", "library", "search", "get", "annotate", "materialize"]
        assert "guide" in call("initialize", {})["result"]["instructions"]
        assert "autoasset search" not in tool("guide") and "search {" in tool("guide")
        for line in tool("guide", topic="list").splitlines():
            assert tool("guide", topic=line.split()[0])
        got = json.loads(tool("show", id=ship["id"], dest=str(project/"new")))
        assert got["license"] == short["license"] and got["conflicts"] == [] and got["next"].startswith("materialize {")
        dest = str(project/"new")
        plan = json.loads(tool("materialize", id=ship["id"], dest=dest, license=True, dry_run=True))
        assert plan["dry_run"] and not Path(dest).exists()
        assert json.loads(tool("materialize", id=ship["id"], dest=dest, license=True))["copied"] == plan["copied"]
        assert json.loads(tool("check"))["ok"]
        assert json.loads(tool("list"))["packs"] == json.loads(tool("library"))["packs"]
        # a field nobody knows stops the call before anything is written, with its right name
        untouched = project/"untouched"
        for wrong, right in [("dryRun", "dry_run"), ("dry-run", "dry_run"), ("dryrun", "dry_run"), ("DRY_RUN", "dry_run"),
                             ("licence", "license"), ("overWrite", "overwrite"), ("format", "formats")]:
            said = tool("materialize", True, id=ship["id"], dest=str(untouched), **{wrong: True})
            assert f"Unknown '{wrong}'. Did you mean '{right}'?" in said and "Nothing was done." in said, said
            assert not untouched.exists(), wrong
        for value in ["yes", 1, ["true"]]:
            assert "'dry_run' is true or false" in tool("materialize", True, id=ship["id"], dest=str(untouched), dry_run=value)
            assert not untouched.exists(), value
        assert "Did you mean 'tags'?" in tool("annotate", True, id=ship["id"], tag=["boat"], description="A boat")
        assert "boat" not in tool("get", id=ship["id"])
        assert "Did you mean 'limit'?" in tool("search", True, query="ship", limt=1)
        # pages by number, and no picture unless it is asked for
        first = json.loads(tool("search", limit=2))
        seen, at = [i["id"] for i in first["items"]], first["next_offset"]
        while at:
            page = json.loads(tool("search", limit=2, offset=at))
            seen += [i["id"] for i in page["items"]]
            at = page.get("next_offset")
        assert len(seen) == len(set(seen)) == first["total"], seen
        assert "next_offset" not in json.loads(tool("search", limit=first["total"]))
        assert "thumbnail" not in json.loads(tool("get", id=ship["id"])).get("ignored", [])
        for name, args, word, following in [
                ("serach", {}, "'search'", "guide {\"topic\":\"list\"}"), ("show", {"idd": "x"}, "'idd'", "guide {\"topic\":\"show\"}"),
                ("get", {"id": "absent"}, "no asset or pack with id absent", "search {\"query\":\"absent\"}"),
                ("guide", {"topic": "coyp"}, "'copy'", "guide {\"topic\":\"list\"}")]:
            said = tool(name, True, **args)
            assert word in said and said.endswith("Next: "+following), said
print("a first job, slips and conflicts: right")
