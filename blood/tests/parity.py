"""Compare two headless binaries. Only generated inputs are printed."""
import base64
from contextlib import contextmanager
import difflib
import hashlib
import http.client
import json
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time

from fixtures import fixture


@contextmanager
def mcp(binary, home):
    with subprocess.Popen([binary, "--home", home, "mcp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as p:
        def call(method, params):
            msg = dict(jsonrpc="2.0", id=1, method=method, params=params)
            p.stdin.write(json.dumps(msg).encode()+b"\n")
            p.stdin.flush()
            return json.loads(p.stdout.readline())
        try:
            yield call
        finally:
            p.stdin.close()
            p.wait(timeout=10)


@contextmanager
def server(binary, home, *args):
    host = "127.0.0.1"
    with socket.socket() as sock:
        sock.bind((host, 0))
        port = sock.getsockname()[1]
    p = subprocess.Popen([binary, "--home", home, "serve", "--addr", f"{host}:{port}", *args])
    conn = http.client.HTTPConnection(host, port, timeout=10)
    try:
        for _ in range(200):
            if p.poll() is not None:
                raise RuntimeError("server exited")
            try:
                conn.connect()
                break
            except ConnectionRefusedError:
                time.sleep(.025)

        def request(path, data=None):
            conn.request("GET" if data is None else "POST", path,
                         None if data is None else json.dumps(data), {"Content-Type": "application/json"})
            r = conn.getresponse()
            raw = r.read()
            conn.close()
            content = r.getheader("Content-Type")
            return [r.status, content, r.getheader("Cache-Control"),
                    json.loads(raw) if content == "application/json" else raw]
        yield request
    finally:
        conn.close()
        if p.poll() is None:
            p.terminate()
        p.wait(timeout=10)


def stable(obj):
    if isinstance(obj, dict):
        if obj.get("name") == "autoasset":
            obj = {k: v for k, v in obj.items() if k != "version"}
        if "bytes_written" in obj and "by_kind" in obj:
            obj = dict(obj, by_kind={k: v[0] for k,v in obj["by_kind"].items()})
            del obj["bytes_written"]
        return {k: stable(v) for k, v in obj.items()
                if k not in {"seconds", "scanned_at", "added_at", "created_at", "updated_at", "reverted_at"}}
    if isinstance(obj, list):
        return [stable(v) for v in obj]
    if isinstance(obj, bytes):
        return hashlib.sha256(obj).hexdigest()
    return obj


def run(binary, home, source):
    results = {}
    def cli(*args):
        p = subprocess.run([binary, "--home", home, *args], capture_output=True)
        data = p.stdout.decode()
        if "--text" not in args:
            data = json.loads(data)
        results.setdefault(" ".join(map(str, args)), []).append([p.returncode, data])
        return data

    cli("add", source, "--exclude", "Excluded")
    cli("sources")
    cli("scan", "--no-thumbs", "-j", "1")
    cli("scan", "--no-thumbs")
    cli("overview")
    for scope in ["packs", "assets"]:
        cli("ai", "--provider", "openai", "--dry-run", "--scope", scope)
    packs = cli("packs")["items"]
    assets = cli("search")["items"]
    assert assets and packs
    for item in assets + packs:
        cli("show", item["id"])
    for cmd in ["search", "packs"]:
        for query in ["coin", "ship", "torch", "image", "wave", "ship coin", "font bold"]:
            cli(cmd, query)
        for option in [("--kind", "image"), ("--license", "free"), ("--missing", "description"),
                       ("--limit", "2", "--offset", "1")]:
            cli(cmd, *option)
    for cmd in ["sources", "overview", "packs", "search"]:
        cli("--text", cmd)
    model = next(a["id"] for a in assets if a["kind"] == "model")
    cli("annotate", model, "--description", "Small boat", "--tags", "Sea, Sea, sky")
    cli("notes", model)
    cli("search", "boat")
    cli("revert", "1")
    cli("notes", model)
    cli("thumbs", "-j", "1")
    out = home/"preview.png"
    cli("thumb", model, out)
    assert out.read_bytes().startswith(b"\x89PNG")
    dest = home/"export"
    cli("materialize", model, dest, "--license")
    cli("materialize", model, dest, "--license")
    with mcp(binary, home) as call:
        for method in ["initialize", "ping", "tools/list", "unknown"]:
            answer = results[method] = call(method, {})
            if method == "initialize":
                del answer["result"]["instructions"]
            if method == "tools/list":
                answer["result"]["tools"] = [t for t in answer["result"]["tools"] if t["name"] not in {"guide", "show", "check"}]
                for t in answer["result"]["tools"]:
                    t["inputSchema"]["properties"].pop("dry_run", None)
        for name, params in [("library", {}), ("search", {"query": "ship"}),
                             ("get", {"id": model}), ("get", {"id": "absent"}),
                             ("annotate", {"id": model, "tags": ["ocean"]}),
                             ("materialize", {"id": model, "dest": str(home/"mcp-out")})]:
            answer = call("tools/call", {"name": name, "arguments": params})["result"]
            for part in answer["content"]:
                if part["type"] == "image":
                    assert base64.b64decode(part["data"]).startswith(b"\x89PNG")
                    del part["data"]
                elif answer.get("isError"):
                    part["text"] = part["text"].split("\nNext: ")[0]
                else:
                    part["text"] = json.loads(part["text"])
            results[f"tool {name} {params.get('id', '')}"] = answer
    with server(binary, home, "--no-index") as api:
        for path in ["/", "/v1/status", "/v1/overview", "/v1/packs", "/v1/assets?q=ship",
                     "/v1/assets?min_width=10", "/v1/assets/missing", "/v1/files/1", "/v1/files/"+model,
                     "/v1/assets/"+model, "/v1/packs/"+packs[0]["id"]]:
            results[path] = api(path)
        results["add note"] = api("/v1/notes", dict(id=model, field="description", value="A ship"))
        results["revert note"] = api("/v1/notes/4/revert", {})
        results["notes"] = api("/v1/notes/for/"+model)
        results["copy"] = api("/v1/assets/"+model+"/materialize", dict(dest=str(home/"api-out")))
        results["scan"] = api("/v1/scan", {})
        hashes = [a["thumb"] for a in assets if a.get("thumb")]
        assert hashes
        expected = b""
        for h in hashes:
            status, content, cache, data = api("/v1/thumbs/"+h+".webp")
            assert status == 200 and data[:4] == b"RIFF" and data[8:12] == b"WEBP", (status, data[:12])
            results["thumb "+h] = [content, cache]
            expected += bytes.fromhex(h) + len(data).to_bytes(4, "little") + data
        status, content, _, batch = api("/v1/thumbs", hashes+["invalid"])
        assert status == 200 and content == "application/x-autoasset-thumbs" and batch == expected
    for d in [dest, home/"mcp-out", home/"api-out"]:
        results[d.name+" files"] = {str(f.relative_to(d)): f.read_bytes() for f in d.rglob("*") if f.is_file()}
    return json.dumps(stable(results), ensure_ascii=False, indent=2, sort_keys=True).replace(
        json.dumps(str(home))[1:-1], "<home>").replace(str(home), "<home>").splitlines()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        base = Path(temp)
        fixture(base/"source")
        a, b = [run(Path(binary).resolve(), base/str(i), base/"source") for i, binary in enumerate(sys.argv[1:3])]
        print("\n".join(difflib.unified_diff(a, b, "Rust", "Blood")) or "All compared responses match")
        sys.exit(a != b)
