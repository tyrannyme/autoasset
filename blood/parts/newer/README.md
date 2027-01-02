# auto.newer

Put one update notice in the bar, with a question before downloading or restarting. The app decides when work is safe to close and what to reopen.

```blood
namespace news

const FIRST: u32 = 20
struct Desk { news: auto.newer.Controller }
impl auto.look.Tool for Desk {
    fn commands(t: Desk) -> Vec<auto.look.Command> { let _ = t; [] }
    fn bar(t: Desk, k: auto.look.Look) -> auto.look.Bar {
        let _ = k
        let b = auto.look.Bar { mark: auto.look.icon.MARK_AUTOMODEL, color: auto.look.color.soft(), name: "Desk" }
        t.news.bar(FIRST,mut b)
        b
    }
    fn draw(t: Desk, k: auto.look.Look, mut v: ui.View<auto.look.Do>) { let _ = t; let _ = k; let _ = v }
    fn ask(t: Desk, k: auto.look.Look, mut v: ui.View<auto.look.Do>) { t.news.ask(k,FIRST,mut v) }
    fn on(mut t: Desk, mut k: auto.look.Look, move d: auto.look.Do) {
        let _ = k
        if t.news.hears(FIRST,d) { return }
    }
    fn menu(t: Desk, k: auto.look.Look, which: u32) -> Vec<auto.look.Item> { let _ = t; let _ = k; let _ = which; [] }
    fn find(t: Desk, words: str) -> Vec<auto.look.Found> { let _ = t; let _ = words; [] }
}
pub fn main() -> u8 {
    provide { ui.WindowHost, auto.desktop.Desktop, auto.look.Fonts, auto.update.Transfer } {
        let t = Desk { news: auto.newer.Controller { updates: auto.update.Updates { installed: "1.0.0", version: "1.1.0", status: .Ready } } }
        let script: Vec<str> = ["tap Show","see Restart to use","key Enter","see Cancel restart","see Restarts when the MP4 is done","key Enter","gone Cancel restart","see Restarts when the MP4 is done","tap Show","tap Cancel restart","gone Restarts when","see Restart to use","key Esc","gone Restart to use"]
        let .Some(w) = auto.look.open("Desk",960.0,600.0,move t,script) else { return 2 }
        while w.next() {
            match w.app.tool.news.tick_when(mut w.app.look,"the MP4 is done","") {
                .Exit => break
                .Draw => w.changed()
                .Same => ()
            }
            w.show()
        }
        0
    }
}
```

Run `just try news`. The program plays a request for a restart, waits for work to finish and cancels the request. It runs offscreen with a sample offer. Nothing is installed.

## Good to know

- For an installed tool, use `auto.newer.open()` once in place of the sample controller and pass an empty script. Give the controller four consecutive action numbers starting at `FIRST`. Keep these free of other commands.
- Call `bar`, `ask` and `hears` as above. Enter chooses Download, Try again or Restart when offered. During a download or while waiting to restart, Enter closes the question and leaves the work in place. Escape always closes the question. Stop download or Cancel restart withdraws the request.
- Call `tick_when` each turn with a short reason and the latest bookmark. Write the words after “Restarts when”, without a period. The bar and question show the reason until you pass an empty string to permit restart. Keep a reason while work is unsaved or a worker still needs the app. For a generic message use `tick(mut k,safe,bookmark)` with a boolean instead. On `.Exit` close the program. On `.Draw` call `w.changed()`. The controller schedules its own wake, including while the person does nothing.
- **Everything must be saved before you say it's safe.** On Linux the new version takes the place of the program at that moment, and nothing after it runs any more: no last save, no `defer`, no worker that is still joined.
- Restore the bookmark from `AUTO_REOPEN`. See [auto.update](../update) for installation, verification and the bookmark limit. A tool without a window can use `Updates.wake_in(now_ns)` for the delay in milliseconds.

## On each system

Use the same dependencies as a window plus `auto.newer` and `auto.update`, both with `allow_ffi: true`. The installer and system libraries are the ones for [auto.update](../update#on-each-system).
