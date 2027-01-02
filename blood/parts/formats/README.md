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
| `animate` | The resting scene and a player for its glTF, GLB or FBX clips |
| `fbx_materials`, `fbx_texture_refs` | An FBX file's materials and pictures, without its shapes |

- Use `let (scene,a) = auto.formats.animate(codec,bytes,files,max_triangles)?` and `defer a.release()`. Keep one owner per player on a worker and never clone the player. Independent workers can each open a model.
- `a.clips` holds the playable clips. Each has a `name` and a length in seconds, `long`. A bad key count or key order leaves that clip out. A file the parser cannot open still fails.
- Allocate two float buffers of length `scene.xyz.len()`. Call `a.pose(index,seconds,mut xyz,mut normals)` from zero to the clip length. Times outside that range stop at the ends. On success, send the buffers to the window and call `mesh.pose(xyz,normals)` followed by `space.changed()`. Keep the corner order of the original scene. For a mesh you reordered, apply the same reorder to both buffers.
- FBX and glTF meshes follow their joints in the saved pose. glTF uses the first four weights per vertex. If posing spreads parts more than four times as far apart relative to their triangle sizes, the reader keeps the original shape so the model stays visible.
- **It opens no files itself.** You pass the bytes. For a `.gltf` or `.obj` ask `external` first, read those files, and pass them as `External`. A `.glb` needs none.
- `max_triangles` is your limit. A bigger model fails with `.Limit` instead of filling the memory.
- A model comes in its resting pose. It says how many animations and bones there are, and plays none.
- [The model viewer](../../examples/viewer/main.blood) opens all four and draws them with `auto.stage`.

## Sound

`probe` says how long a sound is, `waveform` gives one track of it, and `stereo` gives left and right. All three keep the file's own
rate. `max_frames` is your limit. More than two channels are refused, so nothing goes missing unseen.

A WAV may end in the middle of a frame. Its whole frames play, and the rest of the last one is left out. What a file holds after the sound doesn't matter.

FLAC files from some encoders have no prediction errors in the first part of a block. These open directly. You can keep the original file.
The reader still checks frame sizes, frame checksums, and the decoded sample count and audio checksum when the file supplies them.

## On each system

The same everywhere, also on many threads at once. The readers are [cgltf, ufbx, dr_mp3 and stb_vorbis](vendor/LICENSE), built with your
program, plus Blood’s WAV reader and its [FLAC decoder](flac.blood) with [one compatibility change](../../patches/blood/flac/first-partition.patch). See the [FLAC license](vendor/FLAC-LICENSE).
