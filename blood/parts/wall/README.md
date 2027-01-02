# auto.wall

A wall of pictures: thousands if you like, in groups, to search, open, pick and carry to a folder. And a list of projects beside it.

```blood
namespace hang
// A wall of twenty empty places. A click says which one it was.
const WALL: u32 = 10
struct Hang { wall: auto.wall.Wall }
fn here() -> ui.Id { auto.look.id("wall") }
impl auto.look.Tool for Hang {
    fn commands(t: Hang) -> Vec<auto.look.Command> { let _ = t; [] }
    fn bar(t: Hang, k: auto.look.Look) -> auto.look.Bar { let _ = t; let _ = k; auto.look.Bar { mark: auto.look.icon.MARK_AUTOMODEL, color: auto.look.color.soft(), name: "Wall" } }
    fn draw(t: Hang, k: auto.look.Look, mut v: ui.View<auto.look.Do>) {
        auto.wall.wall(mut v,k,"wall",WALL,t.wall,"Nothing here yet",auto.look.Few { name: "", does: auto.look.Does { what: .Back } })
    }
    fn ask(t: Hang, k: auto.look.Look, mut v: ui.View<auto.look.Do>) { let _ = t; let _ = k; let _ = v }
    fn on(mut t: Hang, mut k: auto.look.Look, move d: auto.look.Do) {
        if d is .Touch { id: WALL, touch } { if t.wall.touch(mut k,here(),touch) is .Open { n } { k.tell("Picture ${n+1}","",0) } }
    }
    fn menu(t: Hang, k: auto.look.Look, which: u32) -> Vec<auto.look.Item> { let _ = t; if which == auto.look.MENU { [k.item(auto.look.SEARCH)] } else { [] } }
    fn find(t: Hang, words: str) -> Vec<auto.look.Found> { let _ = t; let _ = words; [] }
}
pub fn main() -> u8 {
    provide { std.sys.Host, ui.WindowHost, auto.desktop.Desktop, auto.look.Fonts } {
        let tiles: Vec<auto.wall.Tile> = []; for n in 0..20u64 { tiles.push(auto.wall.Tile { n, name: "Picture ${n+1}", sign: auto.look.icon.PICTURE, words: "Empty" }) }
        let t = Hang { wall: auto.wall.Wall { groups: [auto.wall.Group { name: "Waiting", tiles: move tiles }] } }
        let .Some(w) = auto.look.open("Wall",960.0,600.0,move t,[]) else { return 1 }
        while w.next() { let at = w.place(here()); if w.app.tool.wall.tick(mut w.app.look,here(),at) { w.changed() }; w.show() }
        0
    }
}
```

`just try hang` builds it and runs it.

![A wall of models in three groups](../../docs/design/wall.png)

In your package: `Dep { name: "auto.wall", allow_ffi: true }`, and the three of [`auto.look`](../look).

![The same models with their projects beside them](../../docs/design/projects.png)

## Good to know

- `n` in a `Tile` is your own number for the thing, and stays its own. The wall hands it back in everything it says, and by it keeps what one looks at in place.
- **Your pictures:** `w.sh.replace_image(ui.ImageId.none(),pixels,w,h)` takes RGBA and gives what `picture` wants. While a picture is on its way or can't be made, say
  so with `sign` and `words`.
- **Sizes:** Ctrl with the wheel and a pinch work by themselves. `commands` and `run` add the keys for it. `wants` says which pictures should be drawn larger, once the size stands:
  give `wide` with each picture. Keep `size` in your settings.
- `touch` says what the person did: `.Open`, `.Chosen`, `.Menu`, `.Carry` and `.Drop`. For carrying, call `k.carry` with the places that take pictures, and
  `k.drop()` says which one it was. If something that was carried went away meanwhile, it is none.
- After you changed `groups`, call `tidy`, so that nothing stays picked that is gone. With `keeps`, what a search hides stays picked.
- `strip` is the row above with the search field and the button for the folders.
- Only what is in sight is drawn, so a wall of thousands scrolls like a small one. Making the pictures is up to you: do it a few at a time.
- **Projects:** `Projects` and `projects` are the list at the left, with its menus, its questions and its search. [The design guide](../../docs/autobody/wall.md#projects-beside-it)
  says what to give it and what it gives back, and [the library](../../examples/library/main.blood) uses all of it.
- Set `approved` to `.Some(count)` to show To review and Approved even at zero. Handle `.Waits`, `.Approved` and `.Loose` separately.
  No project follows the named projects. Supply its picture in `loose_cover`. Set `preview` to `.Some(ui.Size { w: 61.0, h: 42.0 })`
  for larger project pictures. Give the page the same background with `auto.look.color.page()`.
- [The gallery](../../examples/gallery/main.blood) has a whole library with folders, picking and undo.

## On each system

The same everywhere. Ctrl and Shift pick several, and on a Mac ⌘ takes the place of Ctrl.
