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

A command with `away` belongs on another page. It never runs here. Its `first` message still explains the missing step if no available command takes the shortcut. Leave `first` empty when the key should stay quiet.

- **A tool says what it can do once,** in `commands`. The buttons, menus, tips, keys and the search with Ctrl K all come from there.
- **Only `on` changes something.** `draw` reads what the tool remembers and draws it, from scratch each time.
- `faults` finds a command that is in no menu, a menu row without a command, a key used twice, a letter alone that approves, sends, deletes or exports, and a Menu in another order. Make it a test, as [the starter](../../examples/start/main.blood) does.
- With a list of steps in place of `[]`, no window opens: the steps are played and pictures are made. That is how the pictures in these pages were taken.
- After you changed the tool outside `on`, call `w.changed()`.
- The fonts and icons are inside the program. Nothing has to be installed.
- It's dark, and there is no light one.

### Back and Forward

Give the open page a `Bar.home` command. The bar shows its name beside the back arrow.
Use the same command to return to the list or search that opened the page. Keep the query
in the tool. The window remembers the scroll position. At the root, omit `home`.

If the work already shows the way back, give `Bar.back` that same command.
For example, with `home: PACKS, back: RESULTS`, the title bar still leads to all packs.
The mouse and keyboard return to the search results, just like the button in the work.
You can omit `home` to keep the title bar unchanged while searching. When `back` is zero,
Back follows `home` as usual.

Forward runs the place that was active when you left. If opening an item takes another
command, set `reopen` on that item's bar. For example, `home: PACKS, reopen: OPEN, item: .Some(pack.id)`
returns with `Do.Nth { id: OPEN, n: pack.id }`. Use a stable number so a new sort cannot select
another pack. Without `item`, the tool gets `Do.Run`. A fresh choice clears the way forward.

Back closes a menu, search, question or panel first. Give `beside` a registered command to
close the panel. Set `Bar.fold` while a custom panel is open. Both buttons wait out a drag.
Alt+Left and Alt+Right do the same on Linux and Windows, and ⌘[ and ⌘] on macOS.
A focused text field keeps those keys. Use `back` and `forward` in window scripts.

## Words on a picture

Provide `auto.look.TypeBytes` on the drawing thread. Use
`auto.look.picture_words(mut pixels,w,h,x,y,words,auto.look.type.MARK_BIG,auto.look.color.mark())` for a line centred at
(x,y) in straight-alpha RGBA bytes. It uses the embedded type at its pixel size and clips at the picture edges.
`picture_type(mut pixels,w,h,x,y,words,bytes,size,colour)` takes a TrueType file instead. Both return false for a missing
glyph or invalid image. These are simple left-to-right labels without shaping or font fallback.

## On each system

| | |
| --- | --- |
| Linux, Windows | The window buttons are at the right, drawn by the tool |
| macOS | The system's three buttons are at the left, and Ctrl in a command's key becomes ⌘ |

Letters are drawn by each system's own text engine, so their edges differ by a hair.

Names in the bar, menus, fields, lists, wall, timeline and stage labels use the same text renderer.
Windows uses DirectWrite and macOS uses Core Text. Install a system font for the script if letters
appear as boxes. On Linux, Fontconfig supplies up to 24 additional outline faces per window.
For Japanese try Noto Sans CJK JP, for Arabic Noto Sans Arabic and for emoji the monochrome
Noto Emoji. A bitmap-only colour font cannot supply outlines. A missing character appears as �
when available, otherwise as the font's missing glyph. Mixed right-to-left and left-to-right text
can appear out of order and joined emoji may appear as separate symbols.
