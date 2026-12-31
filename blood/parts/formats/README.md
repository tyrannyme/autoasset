# auto.formats

Reads 3D models (glTF, GLB, OBJ, FBX) and sound (MP3, Ogg Vorbis, FLAC, WAV) into plain numbers.

```blood
namespace about
// about MODEL.glb: says how many triangles it has, and what its materials are called.
pub fn main() -> u8 fails { std.sys.IoError, auto.formats.Error } {
    provide { std.sys.Host, auto.formats.Reader } {
        let args = std.os.args()
        if args.len() == 0 { std.sys.Stdio.eprintln("Give a .glb file."); return 1 }
        let bytes = std.sys.Fs.read_regular_bounded(args[0],100000000)?.into_vec()
        let s = auto.formats.scene(.Gltf,bytes,[],1000000)?
        std.sys.Stdio.eprintln("${s.info.triangles} triangles")
        for m in s.palette { std.sys.Stdio.eprintln(m.name) }
        0
    }
}
```

`just try about model.glb` builds it and runs it.

In your package: `Dep { name: "auto.formats", allow_ffi: true }`

## Models

| | |
| --- | --- |
| `inspect_gltf` | Counts from a glTF's description, without reading the shapes |
| `external` | The names of the files that belong to a model, so that you can read them |
| `scene_info`, `textures` | Counts and picture names, once those files are there |
| `scene` | Every triangle where it stands, and the number of its material |
| `render_scene` | The same with normals, texture places, colours and the pictures inside the file: all a 3D view needs |
| `fbx_materials`, `fbx_texture_refs` | An FBX file's materials and pictures, without its shapes |

- FBX and glTF meshes follow their joints in the saved pose. glTF uses the first four weights per vertex. If posing spreads parts more than four times as far apart relative to their triangle sizes, the reader keeps the original shape so the model stays visible.
- **It opens no files itself.** You pass the bytes. For a `.gltf` or `.obj` ask `external` first, read those files, and pass them as `External`. A `.glb` needs none.
- `max_triangles` is your limit. A bigger model fails with `.Limit` instead of filling the memory.
- A model comes in its resting pose. It says how many animations and bones there are, and plays none.
- [The model viewer](../../examples/viewer/main.blood) opens all four and draws them with `auto.stage`.

## Sound

`probe` says how long a sound is, `waveform` gives one track of it, and `stereo` gives left and right. All three keep the file's own
rate. `max_frames` is your limit. More than two channels are refused, so nothing goes missing unseen.

## On each system

The same everywhere, also on many threads at once. The readers are [cgltf, ufbx, dr_mp3 and stb_vorbis](vendor/LICENSE), built with your
program, and Blood's own FLAC and WAV.
