# Model inspection and thumbnails (`autoasset-render`)

`autoasset-render` reads 3D model files and draws thumbnails on the CPU. It needs no GPU, no window and
no display server, so it runs the same on a desktop and on a headless server, and never competes with
the desktop for the GPU.

## API

```rust
ModelFormat::from_ext("glb")                      // Glb, Gltf, Obj, Fbx; case-insensitive
inspect(format, &bytes, &resolver)                // -> ModelInfo
render(format, &bytes, &resolver, 256)            // -> (ModelInfo, RgbaImage 256×256, transparent background)
render_cached(format, &bytes, &resolver, 256, Some(&cache))  // shares decoded textures between calls
```

- **`Resolver`** supplies the files a model refers to: glTF `.bin` buffers and images, OBJ `.mtl` files
  and textures, FBX external textures. It gets each reference exactly as the model writes it. The
  crate never opens files itself, so models inside ZIP archives work the same way. `NoResolver`
  finds nothing, and any `Fn(&str) -> Option<Vec<u8>>` closure is a resolver.
- **`inspect`** only collects counts, bounds and references. It reads glTF buffers and OBJ `.mtl`
  files (it needs them for bounds and material counts) but never reads or decodes a texture, and never
  rasterises.
- **`ModelInfo`** has triangle and vertex counts (counting every instance in the scene graph), mesh,
  material, animation and bone counts, texture references (deduped, as written; glTF URIs are
  percent-decoded), other external files (glTF `.bin`, OBJ `.mtl`), the bounding box in Y-up space, and
  whether the model has UVs and vertex colours.
- **`TextureCache`** (`TextureCache::new(64)`) is optional and thread-safe. Models in one pack usually
  share texture files; with a shared cache each file is decoded once instead of once per model.
  Entries are keyed by a fingerprint of the file's bytes, so the same texture reached through
  different paths is shared too.
- Every entry point returns an error instead of panicking. Loader panics are caught and returned as
  errors.

## Formats

| Format | Loader | Notes |
| --- | --- | --- |
| GLB, glTF | `gltf` crate | Embedded, external (via the resolver) and data-URI buffers and images. Base colour factor and texture (also `KHR_materials_pbrSpecularGlossiness` diffuse), `COLOR_0`, alpha modes. Triangles, strips and fans. |
| OBJ + MTL | `tobj` | `.mtl` and textures via the resolver. `Kd`, `map_Kd` (options such as `-s` are stripped), `map_d` opacity maps, vertex colours. Non-UTF-8 bytes are tolerated. |
| FBX | `ufbx` (bindings to the ufbx C library) | Binary and ASCII. Embedded textures, or external ones via the resolver. Diffuse/base colour and texture, opacity maps, vertex colours (ignored when all black, a common unused layer). |

Up axis: glTF is Y up by definition. ufbx converts every FBX scene to right-handed Y up. OBJ has no
convention, so Y up is assumed, as most exporters write.

## How it renders

1. The loader flattens the scene graph into world-space triangles with per-vertex normal, UV and colour,
   grouped by material. Node transforms are applied. Skinned meshes are drawn in their bind pose
   (glTF: the vertices as stored, since glTF ignores a skinned node's own transform).
2. The camera looks from the front-right, above (30° yaw, 25° pitch, glTF's front is +Z) with a 30°
   field of view. It is placed so every vertex is in view, then the projected extent is fitted to
   the image with a 6% margin.
3. Pass 1 rasterises triangles into a depth buffer and a triangle-id buffer at 2× the output size.
   Back faces are drawn too, since many game assets have flipped or one-sided faces. Alpha-tested
   materials sample their texture here.
4. Pass 2 shades each visible pixel once: base colour × texture (nearest texel, wrapped) × vertex
   colour, lit by a key light, a fill light and a sky/ground ambient term (two-sided Lambert). It uses
   the model's normals when present, else the face normal.
5. A 2×2 box filter, weighted by coverage, scales the result down to the output size.

Colour handling:

- glTF colour factors and vertex colours are linear, and are converted to sRGB.
- FBX and OBJ colours are treated as sRGB, except when the file says Blender exported it: Blender
  writes linear colours into FBX and MTL too.
- When an FBX material has a texture, its diffuse colour is ignored. Exporters often leave grey or
  black there, and engines show the texture as is.

Alpha: glTF `MASK` uses its cutoff and `BLEND` is cut at 0.5. FBX and OBJ have no alpha mode, so a
material is cut out at 0.5 when it has an opacity map (`map_d`, FBX transparency or opacity maps), or
when more than 2% of its texture's texels are transparent (leaves, grass).

Limits: models over 2,000,000 triangles return an error from `render`, while `inspect` still works.
Textures are downscaled to at most 512 px per side before sampling. Thumbnails can be at most
2048 px, and sizes over 1024 px skip supersampling. ufbx is capped at 2 GiB of memory per load.

## Speed

A 12-core desktop CPU, one thread per render, 256 px thumbnails, release build, measured with
`examples/render_dir` (`REPEAT=3`, fastest of three runs, other work running on the machine). Times
cover parsing, texture decoding and rendering, not reading the model file.

| Pack | Models | Median | p95 |
| --- | --- | --- | --- |
| Kenney Castle Kit (GLB/FBX/OBJ, palette texture) | 228 | 4.2 ms | 5.9 ms |
| Kenney Blaster Kit | 120 | 4.4 ms | 6.2 ms |
| KayKit Holiday Bits | 400 | 4.4 ms | 6.3 ms |
| Tiny Treats Charming Kitchen | 476 | 5.5 ms | 11.6 ms |
| Quaternius Ultimate Animated Character Pack | 157 | 6.3 ms | 9.1 ms |
| Quaternius Stylized Nature MegaKit (1–10k triangles, alpha leaves) | 272 | 3.8 ms | 25.5 ms |
| Quaternius Medieval Village MegaKit (2048² PNG textures) | 528 | 3.7 ms | 6.5 ms |

- Most of the time goes to the fixed per-pixel work at 512² (2× supersampling) and to parsing.
  Triangle count matters less: a 10k-triangle tree takes about 20 ms, and an 84k-triangle, 12 MB FBX
  with animations about 58 ms.
- Large textures dominate when they are not cached. The Medieval Village pack without `TextureCache`
  has a median of 50 ms, nearly all of it PNG decoding of 2048² textures.
- Output size: Castle Kit GLB has a median of 1.1 ms at 128 px, 4.2 ms at 256 px and 15 ms at 512 px.

Try it:

```sh
cargo run --release -p autoasset-render --example render_dir -- <models dir> <output dir> [size] [limit]
```

## Known gaps

- No skinning or animation: characters render in their bind pose (often a T-pose).
- Front direction is the file's own. Packs authored facing −Z show their backs, consistently across
  formats.
- OBJ files exported Z-up lie on their side (OBJ has no up-axis field).
- Textures: base colour only. No normal maps or texture transforms (`KHR_texture_transform`), and
  nearest-texel sampling with no mipmaps. DDS, KTX2/Basis and other GPU formats are not decoded, so
  those materials render with their factor colour.
- Draco- or meshopt-compressed glTF is not supported (error or missing geometry).
- Lines and points are ignored. Files with only animations (no mesh) return "no triangles to render"
  from `render`, while `inspect` reports their counts.
- Kenney's animated characters use separate skin PNGs the model does not reference, so they render
  untextured.
- OBJ parsing is strict: a malformed line fails the whole file.
