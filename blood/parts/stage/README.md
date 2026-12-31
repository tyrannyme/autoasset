# auto.stage

The one 3D view of the Auto tools: a model or a whole scene, lit the same way in
a window, in a thumbnail and in a picture made by a command. It draws on the
graphics card and needs no window.

Set `Light.fog` to the fog colour and `Light.thick` to its density. The
default density of zero leaves the view clear. Fog affects objects and
shadows while the sky keeps its colour. Run `tools/build shade --release`
and `build/shade mist.png 800 480 40 35 fine 95` in the kit to see a density
of 0.095. The last argument is in thousandths.

When updating the stage, copy the whole package together. The 1,536-byte
view layout and 112-byte material layout must match across Blood, C and
the shaders. Include `sky.h`, `trace.h` and `trace.wgsl`.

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
- For a picture to keep, add `fine: true` to `picture`. A window can't use this; see [finished pictures](#finished-pictures).
- A mesh can have any number of parts. There is room for 4096 meshes and 4096 textures at once.
- Pictures repeat and are smoothed. `stop_u` and `stop_v` end them at their edges, and `pixels` keeps the dots of a small one sharp squares.
- For a cut-out picture, say `behind: .Nothing` in the light and `bare: true` in the look. What is not the model is clear.
- In a scene of many things, what is covered is never lit: 258 copies at 1840 x 936 take 8 ms on a processor's built-in card.
- `Lens.far` is where the camera stops seeing, in metres along the view. What lies farther still throws its shadow and shows in metal, but not in water.
- `Mesh.hit` and `under` say what a pixel shows. They run in Blood and need no card.

## A scene's light

A light with `crisp` above 0 is a scene's, as `outdoors` makes it. It can hold:

- **`lamps`:** up to 12. In a window as many throw shadows as fit in 24 shadow maps, those that cast first: a lamp with a cone takes one, any other six.
- **`around`:** a photographed sky, from `auto.stage.around(px,w,h)`. It lights the scene and shows in what shines. Say `behind: .Around` to see it too. Take the photo's sun out first, and set the light's own in its place: that one throws shadows.
- **`pool`:** still water that mirrors what stands over it.
- **`fog`, `finish` and `focus`:** fog; a glow around bright things, dark corners, colour and contrast; and a lens that blurs what is nearer or farther. A window shows all of it but the lens.

```blood
let .Some(sky) = auto.stage.around(dots,2048,1024) else { .. }   // three numbers a dot, linear, the top row first
let light = auto.stage.Light { around: sky, behind: .Around, lamps, ..auto.stage.outdoors(middle,radius,-35.0,50.0) }
```

A window guesses what a finished picture works out: how much of the sky reaches a
place, how the lamps' light comes back from the walls, and that glass doesn't bend
what is behind it. Metal mirrors the things around it, as seen from one spot in the
middle of all the metal. Other shiny things mirror the sky.

A window draws quickly, so small shadows have a little grain. While nothing changes,
take it away: call `settle` with step 1 to `SETTLES`, once each time round, and
everything else as it was in `draw`. Shadows get clean and widen with distance, as in
a finished picture. A step costs about as much as a picture in which something moves.
`auto.space` does this by itself.

Tell `draw` that shadows changed when a thing or a lamp moves. Then it draws the
scene once for the sun, once for each lamp's shadow map and 16 times for the sky.

**Glass** is a skin with `clear` above 0. `r g b` is the colour light takes, and the
red of `clearing` says where there is glass. It throws no shadow. With `thick` it's
solid and bends light; without, it's a thin wall.

## Effects

Sparks, smoke, streaks and ribbons are triangles that shine by themselves. Give
them anew with every picture, in `Set.effects`:

```blood
for p in sparks { for c in p.square(lens) { set.effects.corners.push(c) } }   // nine numbers a corner: place, colour and opacity, place in the paint
set.effects.batches.push(auto.stage.Batch { first: 0, count: sparks.len()*6, round: true, adds: true })
```

The stage doesn't turn them to the eye: that is for whoever makes them. Solid things
hide them. Fog thins what `adds` and covers the rest. They glow with the scene, in a
window and in a finished picture, but no mirror, water or shadow knows them, and
`focus` doesn't blur them.

## Finished pictures

`picture` with `fine: true` follows light through a scene for real, up to four
surfaces far, with 256 samples a dot. Then it takes out the noise that is left.
Shadows widen with distance (`disc` is half the sun's width in degrees), colours
spread from one thing to the next, and glass, metal and water show what is around
them. It takes seconds, more where there is much glass, and needs a graphics card
with compute shaders. Where there is none, it falls back to many shadow maps.

One model in the `studio` light always uses those shadow maps. They hold about
400 MB on the card until the next ordinary picture is drawn.

`tools/build replay --release` makes a tool that draws a saved scene again:
see [look/replay.blood](../../look/replay.blood).

## What it draws with

`Card.open` returns 1 when a graphics card draws and 2 when the processor does.
It returns 0 when nothing can, and then no picture is made: say so to the person.

For a responsive first window, provide `auto.stage.Startup` and
`std.tasks.PoolTasks` with the scheduler capability. Start
`fork { auto.stage.Startup.open(0) }` in a scope before opening the
window. Draw the ordinary controls while the job runs. Check
`job.is_finished()` before `job.join_ok()` in the loop and arrange
another wakeup while waiting. Join the task even on early close.
Wait for success before using any other stage operation. Use the
regular `Card` service on one thread for uploads, drawing and readback.
See [the startup check](../../look/startup.blood) for a concurrent test.

The ordinary open prepares textured models with soft shadows, including
two-sided surfaces and cutouts. A picture that uses additional passes
such as blending, glass, local lights, water or outlines can take longer
the first time. The card keeps each pipeline for later pictures.

For a scene editor, use `auto.stage.Startup.open_editor(0)` on the worker
to prepare all interactive passes before it returns. Fine rendering still
waits for the first request. Run the startup check with the argument
`editor` to exercise this path.

Only opening is shareable. The first call selects the mode and which
pipelines to prepare for the process. Later opens keep that choice. Concurrent callers wait and receive
the same result, including zero if opening failed. On Windows modes 0
and 1 first try Vulkan alone for a discrete or integrated GPU respectively.
If that match or device is unavailable, the full adapter search runs.
Mode 2 goes straight to the full search for a CPU adapter.
`Card.card` gives the name of what it chose.

- **Windows** can use the system software renderer when available.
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

The light model, its two tables and the way finished pictures are made come from [three.js and three-gpu-pathtracer](THIRD_PARTY.md).
