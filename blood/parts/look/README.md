# auto.look

The window every tool shares: the bar on top, buttons, panels, lists, fields, menus, tips, dialogs and a search over everything the tool can do.

```blood
namespace hello
// A window with one big button that counts.
const MORE: u32 = 10
struct Hello { n: u64 = 0 }
impl auto.look.Tool for Hello {
    fn commands(t: Hello) -> Vec<auto.look.Command> { let _ = t; [auto.look.Command { id: MORE, name: "One more", key: "↵", icon: auto.look.icon.APPROVE, group: "Count" }] }
    fn bar(t: Hello, k: auto.look.Look) -> auto.look.Bar { let _ = k; auto.look.Bar { mark: auto.look.icon.MARK_AUTOMODEL, color: auto.look.color.soft(), name: "Hello", detail: "${t.n}" } }
    fn draw(t: Hello, k: auto.look.Look, mut v: ui.View<auto.look.Do>) {
        let _ = t; auto.look.dock(mut v,k,"Press it") { mut v => auto.look.answer(mut v,k,"more",auto.look.icon.APPROVE,"One more",.Plain,auto.look.does(k,MORE)) }
    }
    fn ask(t: Hello, k: auto.look.Look, mut v: ui.View<auto.look.Do>) { let _ = t; let _ = k; let _ = v }
    fn on(mut t: Hello, mut k: auto.look.Look, move d: auto.look.Do) { if d is .Run { id: MORE } { t.n += 1; k.tell("That makes ${t.n}.","",0) } }
    fn menu(t: Hello, k: auto.look.Look, which: u32) -> Vec<auto.look.Item> { let _ = t; if which == auto.look.MENU { [k.item(MORE)] } else { [] } }
    fn find(t: Hello, words: str) -> Vec<auto.look.Found> { let _ = t; let _ = words; [] }
}
pub fn main() -> u8 {
    provide { std.sys.Host, ui.WindowHost, auto.desktop.Desktop, auto.look.Fonts } {
        let .Some(w) = auto.look.open("Hello",960.0,600.0,Hello {},[]) else { return 1 }
        while w.next() { w.show() }
        0
    }
}
```

`just try hello` builds it and runs it.

![A window made of these parts](../../docs/design/window.png)

In your package:

```text
Dep { name: "ui", source: .Blood, allow_ffi: true, allow_callbacks: ["blood_ui_live_relayout_cb"] }
Dep { name: "auto.desktop", allow_ffi: true }
Dep { name: "auto.look", allow_ffi: true }
```

[Start here](../../docs/start.md) builds a window with a list and a search field, step by step. The [design guide](../../docs/design.md) says which part to use for what.
`just gallery` shows them all.

## Good to know

- **A tool says what it can do once,** in `commands`. The buttons, menus, tips, keys and the search with Ctrl K all come from there.
- **Only `on` changes something.** `draw` reads what the tool remembers and draws it, from scratch each time.
- `faults` finds a command that is in no menu, a menu row without a command, a key used twice, a letter alone that approves, sends, deletes or exports, and a Menu in another order. Make it a test, as [the starter](../../examples/start/main.blood) does.
- With a list of steps in place of `[]`, no window opens: the steps are played and pictures are made. That is how the pictures in these pages were taken.
- After you changed the tool outside `on`, call `w.changed()`.
- The fonts and icons are inside the program. Nothing has to be installed.
- It's dark, and there is no light one.

## On each system

| | |
| --- | --- |
| Linux, Windows | The window buttons are at the right, drawn by the tool |
| macOS | The system's three buttons are at the left, and Ctrl in a command's key becomes ⌘ |

Letters are drawn by each system's own text engine, so their edges differ by a hair.
