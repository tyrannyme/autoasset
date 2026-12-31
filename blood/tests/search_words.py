"""Exercise query terms and compare command-line option handling with Rust."""
from pathlib import Path
import subprocess
import sys
import tempfile

from catalog import cli
from fixtures import png


def check(binary, home, source):
    def run(*args):
        return cli(binary, home, *args)

    run("add", source)
    run("scan", "-j1", "--no-thumbs")
    for command, flag in [("search tree -n 30", "-n"), ("packs -x", "-x"),
                          ("search -j 2", "-j"), ("search --kind -n", "-n"),
                          ("search --q test", "--q"), ("search --unknown", "--unknown")]:
        result = subprocess.run([binary, "--home", home, *command.split()], capture_output=True)
        assert result.returncode == 2 and not result.stdout, command
        assert result.stderr.decode().splitlines()[0] == f"error: unexpected argument '{flag}' found"
    assert run("search", "--", "-n") == run("search", "n")
    assert len(run("search", "--limit=1")["items"]) == 1

    def names(*words):
        return [item["name"] for item in run("search", *words)["items"]]

    assert names("garden") == ["Garden"] and names("screen") == ["Screen"]
    return {word: names(word) for word in ("wooden", "golden", "wooden chest", "golden coin",
                                           "wood chest", "gold coin", "WOODEN chest")}


def test(reference, binary):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        source = root/"library"
        source.mkdir()
        for i, name in enumerate(["Chest Wood", "Chest Steel", "Wooden Ladder", "Coin Gold",
                                  "Coin Silver", "Golden Key", "Garden", "Gard", "Screen",
                                  "Scre", "Woodland"]):
            (source/(name+".png")).write_bytes(png(i))
        rust = check(reference, root/"reference", source)
        blood = check(binary, root/"candidate", source)
        for query in blood:
            if rust[query] != blood[query]:
                print(query, "Rust", rust[query], "Blood", blood[query])
        assert set(blood["wooden"]) == {"Chest Wood", "Wooden Ladder"}
        assert set(blood["golden"]) == {"Coin Gold", "Golden Key"}
        assert blood["wooden chest"][0] == "Chest Wood"
        assert blood["golden coin"][0] == "Coin Gold"
        assert blood["WOODEN chest"] == blood["wooden chest"]
        for query in ("wood chest", "gold coin"):
            assert blood[query] == rust[query]
        print("Material searches, ordinary terms, option errors and literal arguments passed")


if __name__ == "__main__":
    test(*(Path(arg).resolve() for arg in sys.argv[1:]))
