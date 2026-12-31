# auto.stage

The one 3D view of the Auto tools: a model or a whole scene, lit the same way in
a window, in a thumbnail and in a picture made by a command. It draws on the
graphics card and needs no window.

Set `Light.fog` to the fog colour and `Light.thick` to its density. The
default density of zero leaves the view clear. Fog affects objects and
shadows while the sky keeps its colour. Run `tools/build shade --release`
and `build/shade mist.png 800 480 40 35 fine 95` in the kit to see a density
of 0.095. The last argument is in thousandths.

When updating the stage, copy `stage.blood`, `stage.c` and `stage.wgsl`
together. All three use the same 464-byte view layout as of 0.1.19.

![Our robot on the stage](stage.png)

```blood
if auto.stage.Card.open(0) < 1 { return "Nothing here can draw 3D." }
let .Some(m) = auto.stage.load(move corners,move order) else { .. }
let _ = m.part(0,count,auto.stage.Skin { rough: 0.45 })
let cam = auto.stage.fit(m.points,m.bounds,auto.stage.Side.Corner.dir(),w,h,auto.stage.Pads {})
let lens = auto.stage.Lens { cam, w, h, radius: m.bounds.radius() }
let set = auto.stage.Set { items: [auto.stage.Item { mesh: m.id, place: auto.stage.still() }] }
let pixels = auto.stage.picture(lens,auto.stage.studio(m.bounds),set)   // RGBA
```

- A corner is twelve numbers: place, normal, texture place, colour. Order is three corners a triangle, counter-clockwise from outside.
- The pictures of a `Skin` are those of glTF: `roughness` holds occlusion in red, roughness in green, metal in blue. Red counts only when you set `occlusion`, glTF's strength (1 when the file gives none). A file with a picture of its own for occlusion needs its red copied in.
- `studio` is the light for one model. `outdoors` is the light for a scene with many.
- `picture` waits for its picture. In a window, call `draw`, then `Card.take`.
- For a picture to keep, add `fine: true` to `picture`. Shadows then widen with distance and corners are darker, without noise. `disc` in the light is half the sun's width in degrees; `outdoors` sets it from its softness. A window can't use this. The fine picture's shadows hold about 400 MB on the card until the next ordinary picture is drawn.
- A mesh can have any number of parts. There is room for 4096 meshes and 4096 textures at once.
- For a cut-out picture, say `behind: .Nothing` in the light and `bare: true` in the look. What is not the model is clear.
- In a scene of many things, what is covered is never lit: 258 copies at 1840 x 936 take 8 ms on a processor's built-in card.
- `Mesh.hit` and `under` say what a pixel shows. They run in Blood and need no card.

## What it draws with

`Card.open` returns 1 when a graphics card draws and 2 when the processor does.
It returns 0 when nothing can, and then no picture is made: say so to the person.

It tries the strongest card first, then a smaller one, then the processor. It
goes through Vulkan or Direct3D 12, and through OpenGL when neither is there.
`Card.card` gives the name of what it chose.

- **Windows** can always draw. Without a card it uses the system's own software renderer.
- **Linux** needs one driver: Vulkan or OpenGL. Mesa brings both, also for the
  processor (`mesa-vulkan-drivers` on Fedora and Debian). A bare server without Mesa gets 0.

The picture is the same everywhere but for single dots along edges. The
processor is slower: a 28,620-triangle model at 1600 x 956 took 45 ms on a
desktop on Linux and 300 ms on an older Windows PC, against 1 to 3 ms on their cards.

## Building

Put this folder at `pkg/stage` in your workspace, add
`Dep { name: "auto.stage", allow_ffi: true }` to your package and build. Blood fetches
[wgpu-native](https://github.com/gfx-rs/wgpu-native) v29.0.1.1 by the checksum in `package.blood`.

Ship its 9 MB library beside the program. It's in Blood's cache after the first build:
`~/.cache/blood/v1/pkgs/native/CHECKSUM/lib/`.

- **Windows:** `wgpu_native.dll` next to the `.exe`.
- **Linux:** `libwgpu_native.so`, and the program must know to look next to itself.
  Set `BLOOD_CC` to a script like this one when you build:

  ```bash
  #!/bin/bash
  exec clang -fuse-ld=lld -Wno-unused-command-line-argument '-Wl,-rpath,$ORIGIN' "$@"
  ```

For `blood test`, use the same script with the library's full folder in place of `$ORIGIN`.
The test runner ignores `LD_LIBRARY_PATH`.

The light model and its two tables come from [three.js](THIRD_PARTY.md).
