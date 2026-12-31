# auto.stage

Draws a 3D model or a whole scene, in a window or straight to a picture. It looks the same in both. It needs no window.

**`auto.stage` draws. [`auto.space`](../space) lets people work in it:** turn, pick and move. For a picture you need only this one.

```blood
namespace cube
// Writes cube.png: an orange cube, lit in a studio.
pub fn main() -> u8 fails { std.sys.IoError, image.Error } {
    provide { std.sys.Host, auto.stage.Card } {
        if auto.stage.Card.open(0) < 1 { std.sys.Stdio.eprintln("Nothing here can draw 3D."); return 1 }
        let .Some(m) = cube() else { return 1 }
        let cam = auto.stage.fit(m.points,m.bounds,auto.stage.Side.Corner.dir(),480.0,360.0,auto.stage.Pads {})
        let lens = auto.stage.Lens { cam, w: 480.0, h: 360.0, radius: m.bounds.radius() }
        let set = auto.stage.Set { items: [auto.stage.Item { mesh: m.id, place: auto.stage.still() }] }
        let .Some(pixels) = auto.stage.picture(lens,auto.stage.studio(m.bounds),set) else { return 1 }
        std.sys.Fs.write_atomic("cube.png",image.png_encode(image.Image { w: 480, h: 360, pixels })?)?
        0
    }
}
// Twelve numbers for each corner: place, normal, place in a picture, colour. Three corners make a triangle.
fn cube() -> Option<auto.stage.Mesh> needs { auto.stage.Card } {
    let corners: Vec<f32> = []; let order: Vec<u32> = []
    for side in 0..6u64 {
        let out = if side%2 == 0 { 1.0f32 } else { -1.0f32 }
        for (a,b) in [(-1.0f32,-1.0f32),(1.0f32,-1.0f32),(1.0f32,1.0f32),(-1.0f32,-1.0f32),(1.0f32,1.0f32),(-1.0f32,1.0f32)] {
            let place = [0.0f32,0.0f32,0.0f32]; let normal = [0.0f32,0.0f32,0.0f32]
            place[side/2] = out*0.5; place[(side/2+1)%3] = a*out*0.5; place[(side/2+2)%3] = b*0.5; normal[side/2] = out
            for x in place { corners.push(x) }; for x in normal { corners.push(x) }
            for x in [0.0f32,0.0f32,1.0f32,1.0f32,1.0f32,1.0f32] { corners.push(x) }
            order.push(order.len().to_u32())
        }
    }
    let .Some(m) = auto.stage.load(move corners,move order) else { return .None }
    if m.part(0,36,auto.stage.Skin { r: 0.9, g: 0.2, b: 0.02, rough: 0.5 }) { .Some(m) } else { .None }
}
```

`just try cube` builds it and runs it.

![A toy robot on the stage](stage.png)

In your package: `Dep { name: "auto.stage", allow_ffi: true }`

## Good to know

- **A corner is twelve numbers:** place, normal, texture place, colour. `order` has three corners for each triangle, counter-clockwise from outside.
- A `part` is a stretch of `order` with a skin: colour, roughness, metal, pictures. A mesh has as many as you like. Colours are linear light, so a skin's 0.2 looks
  like the middle of the scale.
- A skin's pictures are glTF's: in `roughness`, red is occlusion, green is roughness and blue is metal. Red counts only when `occlusion` is above 0.
- Pictures repeat and are smoothed. `stop_u` and `stop_v` end them at their edges. `pixels` keeps a small one's dots as sharp squares.
- **Light:** `studio` is for one model, `outdoors` for a scene with many.
- **Ground grid.** Set `Look.grid` to true. `Light.lines` takes a linear colour and `lines_strength` is its opacity over the picture.
  For quiet lines with stronger axes, set `lines_strength` to 0.05, `lines_fifth` to 0, `lines_axes` to 0.05 and `lines_reach` to 3.
  Every fifth line adds `lines_strength` times `lines_fifth`. The world axes add `lines_axes` directly.
  The grid starts fading a quarter of the way to `lines_reach`, measured in scene radii from the middle.
- `picture` waits until it's done and gives RGBA. In a window call `draw`, then `Card.take`, or leave it to `auto.space`.
- **A cut-out** has `behind: .Nothing` in the light and `bare: true` in the look. What isn't the model is clear.
- There is room for 4,096 meshes and 4,096 textures. What is covered isn't lit, so a crowd costs little: 258 copies at 1840 x 936 take 8 ms on a processor's built-in card.
- `Mesh.hit` and `under` say what a pixel shows. They need no graphics card.
- `Lens.far` is where the camera stops seeing, in metres. What lies farther still throws its shadow and shows in metal, but not in water.

## A scene's light

A light with `crisp` above 0, as `outdoors` makes it, is a scene's. It can hold:

- **`lamps`**, up to 12. In a window as many throw shadows as fit in 24 shadow maps, in the order you give them: a lamp with a cone takes one, any other six.
- **`around`**, a photographed sky, from `auto.stage.around(px,w,h)`. It lights the scene and shows in what shines. Say `behind: .Around` to see it too. Take the photo's
  sun out first and set the light's own in its place: that one throws shadows.
- **`pool`**, still water that mirrors what stands over it.
- **`fog`** with its density in `thick`, **`finish`** for a glow, dark corners, colour and contrast, and **`focus`** for a lens that blurs what is nearer or farther. A
  window shows all of it but the lens.

```blood
let .Some(sky) = auto.stage.around(dots,2048,1024) else { .. }   // three numbers a dot, linear, the top row first
let light = auto.stage.Light { around: sky, behind: .Around, lamps, ..auto.stage.outdoors(middle,radius,-35.0,50.0) }
```

A window guesses what a finished picture works out: how much of the sky reaches a place, how light comes back from the walls, and that glass bends what is behind it.

A window draws quickly, so small shadows have a little grain. While nothing changes, take it away: call `settle` with step 1 to `SETTLES`, one each time round, and the
rest as in `draw`. `auto.space` does this by itself. Tell `draw` that shadows changed when a thing or a lamp moves.

**Glass** is a skin with `clear` above 0. `r g b` is the colour light takes, and the red of `clearing` says where there is glass. It throws no shadow. With `thick` it's
solid and bends light. Without, it's a thin wall.

## Effects

Sparks, smoke, streaks and ribbons are triangles that shine by themselves. Give them again with every picture, in `Set.effects`:

```blood
for p in sparks { for c in p.square(lens) { set.effects.corners.push(c) } }   // nine numbers a corner: place, colour and opacity, place in the paint
set.effects.batches.push(auto.stage.Batch { first: 0, count: sparks.len()*6, round: true, adds: true })
```

Solid things hide them and fog thins them. They glow with the scene. No mirror, water or shadow knows them, and `focus` doesn't blur them. Turn them to the camera
yourself, as `square` does.

## Finished pictures

`picture` with `fine: true` follows light through the scene for real, up to four surfaces far, with 256 samples a dot, and then takes out the noise that is left. Shadows
widen with distance (`disc` is half the sun's width in degrees), colours spread from one thing to the next, and glass, metal and water show what is around them.

It takes seconds, more with much glass, and needs a graphics card with compute shaders. Without one, and for one model in the `studio` light, it adds up many shadow
maps instead. They hold about 400 MB on the card until the next ordinary picture.

## A window that opens at once

Getting the card ready takes a moment. To show your window first, get it ready on another thread: [`tests/stage/startup.blood`](../../tests/stage/startup.blood) does.

- Provide `auto.stage.Startup` and `std.tasks.PoolTasks`, and start `fork { auto.stage.Startup.open(0) }` before you open the window.
- Ask `job.is_finished()` each time round, then `job.join_ok()`. Also when the window closes early. Until then, use nothing else of the stage.
- After that, use `Card` from one thread.
- For a scene editor use `open_editor(0)`. It also gets glass, lamps, water and outlines ready, which otherwise wait for the first picture that has them.

## Details under the pointer

`Mesh.hit` and `under` give `Hit.three`, the zero-based triangle, and interpolated texture coordinates `u` and `v`.
Keep `mesh.pieces()` once per mesh. Triangles with an identical corner position share a number, starting at 1 in order of
first appearance. To count within one part, pass `mesh.pieces(indices)`. It returns one number per triangle in the order supplied.
Triangles outside that list cannot join pieces. An empty list means all triangles. An invalid index returns an empty result.
To outline a piece, pass its zero-based triangle indices to `mesh.outline(indices)`. Use the returned mesh ID
only in `Set.picked`, with the original item's transform. Drop it with `Card.drop_mesh` on a change of selection.

To enlarge part of a picture without moving the camera, set `Lens.crop` to `Crop { left:0.35, top:0.1, span:0.5 }`.
The three numbers are fractions of the original picture. Use a positive span. Pixels and rays follow the crop.

## Your own shader

In native C built with [the shared builder](../../docs/start.md#one-build-command), include `"stage-paint.h"`.
After opening the card call `stage_paint(width,height,callback,context)` on its owner thread. The callback receives the device,
queue, encoder, RGBA8Unorm view, width, height and context. Record your passes, end them and return 1. The stage owns those
handles and submits the encoder. Return 0 to discard. `stage_paint` returns 1 when queued, 0 on failure and −1 when the ring
is full. Drain it with `Card.take` just like a scene. Keep your shaders, pass state and app-specific resources in your package.

## On each system

`Card.open(0)` returns 1 when a graphics card draws, 2 when the processor does, and 0 when nothing can: say so. `Card.card` gives its name.

| | Draws with | Ship beside your program |
| --- | --- | --- |
| Linux | Vulkan or OpenGL. Mesa brings both, also for the processor. A bare server without Mesa gets 0 | `wgpu/lib/libwgpu_native.so` |
| Windows | Vulkan or Direct3D 12, or the system's software renderer | `wgpu_native.dll` |
| macOS | Metal | `lib/libwgpu_native.dylib` |

`tools/build` puts that library, about 9 MB, where the program finds it. It's [wgpu-native](https://github.com/gfx-rs/wgpu-native) v29.0.1.1, fetched by Blood and checked
against the number in `package.blood`.

The picture is the same everywhere but for single dots along edges. The processor is slower: a model of 28,620 triangles at 1600 x 956 takes 45 ms on a fast desktop
and 300 ms on an older PC, against 1 to 3 ms on their cards.

If you change this package, change it whole: the layouts in the Blood, C and shader files must match.

The way light falls, its two tables and the way finished pictures are made come from [three.js and three-gpu-pathtracer](THIRD_PARTY.md).
