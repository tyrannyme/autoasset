"""Copying by a project's name, by the command line, by MCP and by HTTP. tests/projects.py PROGRAM"""
import json, os, socket, subprocess, sys, tempfile, time, urllib.error, urllib.request
from pathlib import Path

from fixtures import fixture
from parity import mcp

binary = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as temp:
    base = Path(temp).resolve(); home = base/"home"; book = base/"shared/projects.json"
    os.environ["AUTO_PROJECTS_FILE"] = str(book)       # never the person's own
    fixture(base/"library")
    game = base/"floppy"; art = game/"art"; other = base/"harbor"
    for p in (art, other): p.mkdir(parents=True)

    def run(*args, code=0):
        p = subprocess.run([binary, "--home", home, *args, "--json"], capture_output=True, encoding="utf-8", cwd=base)
        assert p.returncode == code, (args, p.returncode, p.stdout, p.stderr)
        return json.loads(p.stdout)

    def write(*rows):
        book.parent.mkdir(exist_ok=True)
        book.write_text(json.dumps({"version": 1, "projects": [dict(id=i, name=n, made=1, by="person", folders=[str(f) for f in l], aliases=[]) for i, n, l in rows]}), encoding="utf-8")

    def folders(name): return [Path(f) for p in run("project", "list") if p["name"] == name for f in p["folders"]]

    run("add", base/"library"); run("scan", "--no-thumbs")
    ship = run("search", "--kind", "model")["items"][0]["id"]
    # none yet, and no file is made by asking
    assert run("project", "list") == [] and not book.exists()
    assert "none yet" in run("materialize", ship, "--project", "Floppy", code=1)["error"] and not book.exists()
    assert run("project", "set", "Floppy")[0]["folders"] == []
    assert "no folder yet" in run("materialize", ship, "--project", "Floppy", code=1)["error"]

    # a folder given with the name is kept, but not by a dry run
    run("materialize", ship, art, "--project", "floppy", "--dry-run"); assert folders("Floppy") == []
    first = run("materialize", ship, art, "--project", "floppy")
    assert first["project"] == "Floppy" and first["copied"] and folders("Floppy") == [art]
    assert all(art in Path(f["to"]).parents for f in first["copied"])
    # from then on the name is enough, for show and the estimate too
    assert len(run("materialize", ship, "--project", "Floppy")["skipped_existing"]) == len(first["copied"])
    assert len(run("show", ship, "--brief", "--project", "Floppy")["already_there"]) == len(first["copied"])
    assert run("materialize", "--plan", ship, "--project", "Floppy")["files"] == len(first["copied"])

    # another project's folder isn't taken, a folder inside the project's own is fine and isn't noted again
    write(("p1", "Floppy", [game]), ("p2", "Harbor", [other]), ("p3", "Gone", [base/"away"]))
    was = book.read_bytes()
    assert "belongs to the project Harbor" in run("materialize", ship, other/"x", "--project", "Floppy", code=1)["error"] and not (other/"x").exists()
    run("materialize", ship, art, "--project", "Floppy")
    assert "isn't there now" in run("materialize", ship, "--project", "Gone", code=1)["error"] and not (base/"away").exists()
    assert "Did you mean 'Harbor'?" in run("materialize", ship, "--project", "Harbour", code=1)["error"]
    # the folder the window used last for it comes first
    (home/"window.json").write_text(json.dumps({"project": str(art), "recent": [str(other), str(art)]}))
    assert Path(run("show", ship, "--brief", "--project", "Floppy")["to"]) == art
    # never into the library, and that isn't kept either
    write(("p1", "Floppy", [game]), ("p2", "Bad", [])); was = book.read_bytes()
    assert "refusing" in run("materialize", ship, base/"library/Ship Kit", "--project", "Bad", code=1)["error"] and book.read_bytes() == was
    # the home folder holds every project, so it is copied to but not kept for one
    os.environ["HOME"] = os.environ["USERPROFILE"] = str(base); wide = run("materialize", ship, base, "--project", "Bad")
    assert wide["copied"] and "more than one project" in wide["folder_not_kept"] and folders("Bad") == []
    # a damaged file is left as it is
    book.write_text("{"); assert "damaged" in run("materialize", ship, "--project", "Floppy", code=1)["error"] and book.read_text() == "{"
    for wrong in (["project"], ["project", "set"], ["show", ship, "--project", "Floppy"]):
        assert subprocess.run([binary, "--home", home, *wrong], capture_output=True).returncode != 0, wrong

    write(("p1", "Floppy", [game]), ("p2", "Harbor", []))
    with mcp(binary, home) as call:
        def tool(name, **args):
            r = call("tools/call", {"name": name, "arguments": args})["result"]
            return bool(r.get("isError")), r["content"][0]["text"]
        assert [p["name"] for p in json.loads(tool("projects")[1])] == ["Floppy", "Harbor"]
        bad, said = tool("materialize", id=ship); assert bad and "a folder or a project" in said
        bad, said = tool("materialize", id=ship, project="Floppy"); assert not bad and all(art in Path(f).parents for f in json.loads(said)["skipped_existing"]) and not json.loads(said)["copied"]
        bad, said = tool("show", id=ship, project="Floppy"); assert not bad and json.loads(said)["already_there"]
        bad, said = tool("materialize", id=ship, project="Harbor", dest=str(other)); assert not bad and folders("Harbor") == [other]

    with socket.socket() as s: s.bind(("127.0.0.1", 0)); port = s.getsockname()[1]
    server = subprocess.Popen([binary, "--home", home, "serve", "--no-index", "--addr", f"127.0.0.1:{port}"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        ask = urllib.request.Request(f"http://127.0.0.1:{port}/v1/assets/{ship}/materialize", json.dumps({"project": "Harbor"}).encode(), {"Content-Type": "application/json"})
        for n in range(100):
            try: got = json.load(urllib.request.urlopen(ask)); break
            except urllib.error.HTTPError: raise
            except OSError: time.sleep(.05)
        assert got["project"] == "Harbor" and got["skipped_existing"]
    finally: server.terminate(); server.wait()
print("Copying by a project's name: right")
