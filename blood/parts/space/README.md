# auto.space

A 3D view that people work in. They turn it, slide it and zoom, pick things, move, turn and resize them, place lamps, and hang remarks on a spot.

**[`auto.stage`](../stage) draws. `auto.space` listens.** It keeps the camera and what is picked, and asks the stage for a new picture when something changed. To make a
picture without a window you need only the stage.

```blood
namespace turn
// A tile of clay you can turn, slide and zoom.
const STAGE: u32 = 10
struct Turn { space: auto.space.Space = auto.space.Space {} }
impl auto.look.Tool for Turn {
    fn commands(t: Turn) -> Vec<auto.look.Command> { let _ = t; [] }
    fn bar(t: Turn, k: auto.look.Look) -> auto.look.Bar { let _ = t; let _ = k; auto.look.Bar { mark: auto.look.icon.MARK_AUTOMODEL, color: auto.look.color.soft(), name: "Clay" } }
    fn draw(t: Turn, k: auto.look.Look, mut v: ui.View<auto.look.Do>) { auto.space.stage(mut v,k,"stage",STAGE,t.space) }
    fn ask(t: Turn, k: auto.look.Look, mut v: ui.View<auto.look.Do>) { let _ = t; let _ = k; let _ = v }
    fn on(mut t: Turn, mut k: auto.look.Look, move d: auto.look.Do) { if d is .Touch { id: STAGE, touch } { let _ = t.space.touch(k,touch) } }
    fn menu(t: Turn, k: auto.look.Look, which: u32) -> Vec<auto.look.Item> { let _ = t; if which == auto.look.MENU { [k.item(auto.look.SEARCH)] } else { [] } }
    fn find(t: Turn, words: str) -> Vec<auto.look.Found> { let _ = t; let _ = words; [] }
}
pub fn main() -> u8 {
    provide { std.sys.Host, ui.WindowHost, auto.desktop.Desktop, auto.look.Fonts, auto.stage.Card } {
        if auto.stage.Card.open(0) < 1 { return 1 }
        // Twelve numbers for each corner: place, normal, place in a picture, colour.
        let corners: Vec<f32> = []
        for (x,z) in [(-1.0f32,-1.0f32),(-1.0f32,1.0f32),(1.0f32,1.0f32),(1.0f32,-1.0f32)] { for n in [x,0.0f32,z,0.0f32,1.0f32,0.0f32,0.0f32,0.0f32,1.0f32,1.0f32,1.0f32,1.0f32] { corners.push(n) } }
        let .Some(m) = auto.stage.load(move corners,[0,1,2,0,2,3]) else { return 1 }
        if !m.part(0,6,auto.stage.Skin { r: 0.5, g: 0.13, b: 0.05, both: true }) { return 1 }
        let t = Turn {}; t.space.set.items = [auto.stage.Item { mesh: m.id, place: auto.stage.still() }]
        t.space.aim_at(m.bounds,auto.stage.studio(m.bounds),false); t.space.meshes = [move m]
        let .Some(w) = auto.look.open("Clay",960.0,600.0,move t,[]) else { return 1 }
        while w.next() {
            let at = w.place(auto.look.id("stage")); let k = w.app.look.clone()
            if w.app.tool.space.draw(mut w.sh,k,at) { w.changed() }
            w.show()
        }
        0
    }
}
```

`just try turn` builds it and runs it.

![A scene with one thing picked](../../docs/design/scene.png)

In your package: `Dep { name: "auto.space", allow_ffi: true }`, `Dep { name: "auto.stage", allow_ffi: true }`, and the three of [`auto.look`](../look).

## Good to know

- **Three calls:** `stage` in your `draw`, `touch` for the mouse in your `on`, and `draw` in the loop, with where the stage stands in the window.
- `auto.space.stage` lies inside your own boxes. Its id is the way to it: `auto.look.id("stage")`, or `auto.look.id("work").child("stage")` when it stands in a box called `work`.
- After you moved something yourself, call `changed`. For snow or sparks, which throw no shadow, call `again`, which costs less.
- For a scene, set `picks`. Then `touch` says `.Chosen`, `.Moving` and `.Moved`, with where each thing was, for undo.
- **Keys:** `bind` adds the ones Blender has (1, 3 and 7 for the sides, G, R and S to move, turn and size) to your commands, and `control` carries them out. Call it first in your `on`. For
  a view where nothing can be changed, say `false`: then only the looking around comes along. [All the keys](../../docs/autobody/stage-keys.md).
- `.Cancelled` means that everything is back where it was, as after Escape. Write nothing down for undo.
- Before a command that changes the scene, call `finish`: the hand may still hold something.
- On a slow card the picture has fewer dots while the hand moves, and is sharp again when it rests.
- [The model viewer](../../examples/viewer/main.blood) is the smallest whole tool with it. [The gallery](../../examples/gallery/main.blood) has a scene with everything.

## Numbered remarks

Call `auto.space.mark_numbers(mut v,key,space,marks)` after `marks` in the window. For a saved picture call
`auto.space.picture_marks(mut pixels,lens,marks)` on the RGBA bytes returned by the stage. Provide the shareable
`auto.look.TypeBytes`. The picture uses the lens in pixels and draws all supplied marks, numbering them when there is
more than one. Pass just the marks for that view. Check its boolean result before saving.

## On each system

The same everywhere, wherever [`auto.stage`](../stage#on-each-system) finds something to draw with.
