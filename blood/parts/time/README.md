# auto.time

The line along the bottom for anything that lasts: a film, a song, an animation. The needle stands still in the middle and time slides under it.

```blood
namespace reel
// Twenty seconds with two named parts, to slide and to play.
const TAPE: u32 = 10; const TIME: u32 = 20
struct Reel { time: auto.time.Time }
impl auto.look.Tool for Reel {
    fn commands(t: Reel) -> Vec<auto.look.Command> { t.time.commands(TIME) }
    fn bar(t: Reel, k: auto.look.Look) -> auto.look.Bar { let _ = k; auto.look.Bar { mark: auto.look.icon.MARK_AUTOMEDIA, color: auto.look.color.soft(), name: "Reel", detail: auto.time.clock(t.time.now) } }
    fn draw(t: Reel, k: auto.look.Look, mut v: ui.View<auto.look.Do>) {
        v.col("work",ui.Box { h: .Fill }) { mut v => let _ = v }
        auto.time.tape(mut v,k,"time",TAPE,TIME,t.time)
    }
    fn ask(t: Reel, k: auto.look.Look, mut v: ui.View<auto.look.Do>) { let _ = t; let _ = k; let _ = v }
    fn on(mut t: Reel, mut k: auto.look.Look, move d: auto.look.Do) {
        match move d {
            .Run { id } => { let _ = t.time.run(TIME,id) }
            .Touch { id: TAPE, touch } => { let _ = t.time.touch(mut k,touch) }
            _ => ()
        }
    }
    fn menu(t: Reel, k: auto.look.Look, which: u32) -> Vec<auto.look.Item> { if which != auto.look.MENU { return [] }; [k.item(c.id) for c in t.time.commands(TIME)] }
    fn find(t: Reel, words: str) -> Vec<auto.look.Found> { let _ = t; let _ = words; [] }
}
pub fn main() -> u8 {
    provide { std.sys.Host, ui.WindowHost, auto.desktop.Desktop, auto.look.Fonts } {
        let time = auto.time.Time { long: 20.0, frame: 1.0/24.0 }
        time.parts = [auto.time.Part { name: "Shore", from: 0.0, to: 8.0 },auto.time.Part { name: "Sea", from: 8.0, to: 20.0 }]; time.changed()
        let .Some(w) = auto.look.open("Reel",960.0,600.0,Reel { time: move time },[]) else { return 1 }
        while w.next() { let wide = w.app.look.w; if w.app.tool.time.tick(mut w.app.look,wide) { w.changed() }; w.show() }
        0
    }
}
```

`just try reel` builds it and runs it.

![A film, a song and an animation under the needle](../../docs/design/time.png)

In your package: `Dep { name: "auto.time", allow_ffi: true }`, and the three of [`auto.look`](../look).

[The design guide](../../docs/autobody/time.md) says what the hand does with it and what to give it. [The timeline example](../../examples/timeline/main.blood) has
a film, a song and an animation, with things to drag and undo.

## Good to know

- It takes `auto.time.MANY` numbers for its commands, from the one you give. Leave them free.
- All it needs is `long`, how many seconds, and `frame`, how long one frame lasts. Names, rows, a sound's shape, small pictures and remarks are there when you fill them in.
- After you changed what is in it, call `changed`. Call `tick` each time round, also when nothing plays.
- **With sound,** set `runs: false` and let the sound card's clock move `now`: `Player.follow` of [`auto.audio`](../audio) does that.
- **One sound can be the whole work,** with a needle to pull and a small player: [the sound player](../../examples/player/main.blood).

## On each system

The same everywhere. On a Mac the trackpad's own roll carries on after the fingers leave it.
