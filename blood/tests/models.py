"""Build equivalent triangles in three scene encodings with no external test assets."""
import io
import json
from pathlib import Path
import sqlite3
import struct
import subprocess
import sys
import tempfile

FBX = b"""; FBX 7.4.0 project file
FBXHeaderExtension:  {
    FBXHeaderVersion: 1003
    FBXVersion: 7400
}
Objects:  {
    Geometry: 1, "Geometry::Triangle", "Mesh" {
        Vertices: *9 {
            a: 0,0,0,1,0,0,0,1,0
        }
        PolygonVertexIndex: *3 {
            a: 0,1,-3
        }
    }
    Model: 2, "Model::Triangle", "Mesh" {
        Version: 232
    }
}
Connections:  {
    C: "OO",1,2
    C: "OO",2,0
}
"""


def models(folder):
    folder.mkdir()
    data = struct.pack("<9f", 0,0,0,1,0,0,0,1,0)
    scene = dict(asset=dict(version="2.0"), scene=0, scenes=[dict(nodes=[0])],
                 nodes=[dict(mesh=0)], meshes=[dict(primitives=[dict(attributes=dict(POSITION=0))])],
                 buffers=[dict(byteLength=36)], bufferViews=[dict(buffer=0, byteLength=36)],
                 accessors=[dict(bufferView=0, componentType=5126, count=3, type="VEC3",
                                 min=[0,0,0], max=[1,1,0])])
    doc = json.dumps(scene).encode()
    doc += b" "*(-len(doc) % 4)
    glb = (struct.pack("<4sIII4s", b"glTF", 2, len(doc)+len(data)+28, len(doc), b"JSON") + doc
           + struct.pack("<I4s", len(data), b"BIN\0") + data)
    (folder/"packed.glb").write_bytes(glb)
    scene["buffers"][0]["uri"] = "mesh.bin"
    (folder/"sidecar.gltf").write_text(json.dumps(scene))
    scene["nodes"] = [dict(mesh=0, children=[1]), dict(children=[0])]
    (folder/"loop.gltf").write_text(json.dumps(scene))
    scene["nodes"] = [dict(children=[1]), dict(mesh=0)]
    scene["scenes"][0]["nodes"] = [0, 1]
    (folder/"overlap.gltf").write_text(json.dumps(scene))
    (folder/"mesh.bin").write_bytes(data)
    (folder/"grouped.obj").write_text(
        "mtllib grouped.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\n"
        "usemtl First\nf 1 2 3\nusemtl Second\nf 1 2 3\n")
    (folder/"grouped.mtl").write_text("newmtl First\nKd 1 1 1\nnewmtl Second\nKd 1 1 1\n")
    (folder/"triangle.fbx").write_bytes(FBX)


def run(binary, home, src):
    def call(*args):
        return json.loads(subprocess.check_output([binary, "--home", home, *args]))
    call("add", src)
    report = call("scan", "-j", "2")
    items = call("search")["items"]
    assert len(items) == 6, items
    assert report["thumbnails"]["made"] == 6, report
    db = sqlite3.connect(home/"catalog.sqlite")
    assert db.execute("select meshes,vertices from blobs where ext='obj'").fetchone() == (2, 3)
    db.close()
    db = sqlite3.connect(home/"thumbs.sqlite")
    pixels = {}
    for item in items:
        expected = {"loop.gltf": 33, "overlap.gltf": 2, "grouped.obj": 2}
        assert item["triangles"] == expected.get(item["path"], 1), item
        data, = db.execute("select data from thumbs where hash=?", (bytes.fromhex(item["thumb"]),)).fetchone()
        if sys.platform != "win32":
            from PIL import Image
            img = Image.open(io.BytesIO(data)).convert("RGBA")
            assert img.getbbox()
            pixels[item["path"]] = img.tobytes()
    db.close()
    return items, pixels


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        models(root/"shapes")
        (a, left), (b, right) = [run(Path(exe).resolve(), root/str(i), root/"shapes")
                                 for i, exe in enumerate(sys.argv[1:])]
        for x, y in zip(a, b):
            x.pop("added_at", None)
            y.pop("added_at", None)
            for key in sorted((x.keys() | y.keys()) - {"added_at"}):
                if x.get(key) != y.get(key):
                    print(x["path"], key, x.get(key), y.get(key))
        for key, buf in left.items():
            print(key, sum(x != y for x, y in zip(buf, right[key])), "different channels")
            # The studio light changes RGB only. Check the complete coverage
            # mask and the new sRGB value of these uniformly lit triangles.
            assert buf[3::4] == right[key][3::4], key
            level = 173 if key.endswith(".fbx") else 216
            expected = bytes([level]*3)
            assert all(right[key][i:i+3] == expected for i in range(0, len(buf), 4) if buf[i+3]), key
        assert a == b and left.keys() == right.keys()
        print("FBX, grouped OBJ, GLB, external buffers, overlapping roots and bounded cycles passed")
