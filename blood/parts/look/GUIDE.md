# How an Auto tool looks and works

Every Auto tool is one window, made of these parts. Someone who has never seen a tool must know
what to click at once. Someone who knows it finds all the rest one step further.

![A whole window: the work, two answers, More tools](guide/window.png)

There are three layers. Look for a part in this order:

| Layer | What is in it | Package |
|---|---|---|
| Base, in every tool | bar, menus, search, tips, answers, edge tools, panels, rows, fields, boxes | `auto.look` |
| Shared sets, where they fit | 3D: stage, handles, view cube, marks. Library: the wall. Time: [not drawn yet](#time) | `auto.space`, `auto.wall` |
| One tool's own | what no other tool has | in the tool |

## The rules

**1. The work fills the window.** What you can do stands over it, at the edges. No frame round it,
no empty column beside it. The one panel is at the right, and opens only when asked: by its tool, or by
a click on the thing whose values it shows.

**2. One or two big answers say what to click.** They stand in the middle under the work and are
the lightest thing there. One line above them says what to do. It goes once the person has done it. If the
work itself is to be clicked, that line says so: "Click the part you want changed".
A yellow icon square is for the answer that asks for words or a mark, and for nothing else.
A third answer comes only after one was given.

![Before and after approving](guide/answers.png)

**3. The rest is one step away, and says its name.** `More tools` opens it. A tool at the edge
always shows its name, with how it stands now under it. An icon never stands alone, except for
undo, redo, arrows and close.

![More tools, closed and open](guide/more.png)

**4. Do it at once, say so, offer Undo.** One line tells what happened, once it's finished: not for each
letter typed or each step of a drag. Ask first, with a `dialog`,
only when something can't be undone or can't go on.

![A line with Undo](guide/undo.png)

**5. Dark greys, and one yellow that calls.** Take a colour by its job, from `values.blood`. Never
write a colour, size or gap of your own in a part. The tool's own colour is on the fold of its mark
and nowhere else. There is no light theme.

![Every colour by name](guide/colours.png)

**6. Corners grow with size, and only what floats has a shadow.** Small things have 3, buttons 5,
what floats 8. What touches the window's edge or the next row is straight. No pills, no cards, no
outlines round groups: a gap or a thin dark line divides.

![A box over the work: 8 outside, 5 for its buttons](guide/corners.png)

**7. Everything you press has the same four states.** The parts bring them. The keyboard's ring
shows only when the keyboard moved it. Nothing moves or fades, except a turning view.

![At rest, mouse on it, pressed, keyboard](guide/states.png)

**8. Plain words.** A button says what it does: "Say what to change", not "Create annotation".
One word for one thing, everywhere. Capital only at the start of what you write; words that are the work stay as they are. No full stop on buttons and hints;
one after a line of news. A tip has the name, the key, and one line only if the name isn't enough.

![Two tips](guide/words.png)

## Start a tool

You need Blood 0.0.28, `clang` with `lld`, and on Linux the libraries that `tools/build` names.

1. Put `pkg/look`, `pkg/desktop`, `patches`, `tools/build` and `tools/window` in your repository,
   from one version of the kit. Add `pkg/space` and `pkg/stage` for 3D, `pkg/wall` for a library.
   Don't edit them there.
2. Write `workspace.blood`: `Workspace { members: ["pkg/*", "mytool"], toolchain: "0.0.28" }`
3. Copy [`look/start.blood`](../../look/start.blood) to `mytool/main.blood` and change its
   namespace to `mytool.main`. It is a whole small tool, with undo, a panel and a search.
4. Copy `look/package.blood` to `mytool/package.blood`. Change the name, and leave out the packages you don't take.
5. Run `blood pkg lock`, then `tools/window mytool mytool.main.main`, then `build/mytool`.

The next tool in the same repository needs steps 3 and 4, its name in `workspace.blood`, and step 5.

A tool is a struct with everything it remembers, and seven functions:

| | |
|---|---|
| `commands` | Everything a person can do, once: name, key, icon, tip, and if it's on or off now. Buttons, menus, tips, keys and the search all read this list. |
| `bar` | The mark, the places, the name of what is open, undo and redo. |
| `draw` | All under the bar. |
| `ask` | A `dialog` with a `dialog_foot`, or nothing. While it is open, `bar` gives the command that closes it as `asks`. |
| `on` | What was pressed, typed or dragged. The only place where something changes. |
| `menu` | The rows of each menu. Every command is in one of them: `faults` finds what isn't, see the test in `start.blood`. |
| `find` | What the search finds beside commands. |

Before you draw anything, write down: what is the work, what are the one or two answers, what goes
in More tools. If a person has more than three places to be in, it's two tools.

**Places** are for different work, like Models, Review and Scene. With one place, leave `places` empty.

**What comes in together is taken one after the other.** After a busy moment a click, a key and the next click may arrive at
once. Each lands on the window as the one before it left it, so nothing a tool draws needs to wait or to guess. A script does
the same with `;` between its steps: `click 45 21; click 60 70`.

**See it without a screen:** `build/mytool script.txt` plays a script and makes pictures. The steps
are in `auto.look.open`. Look at your window at 960 x 600 and at 1600 x 1000: at rest, with everything open,
and with a long name.

**Its pictures:** `w.sh.replace_image(old,pixels,w,h)` takes RGBA bytes and gives the `ui.ImageId` that `shot`, the
wall and the search take. The first time, `old` is `ui.ImageId.none()`. Make them before the loop, or between two rounds of it.

**Its mark and icons:** draw icons on 20 x 20 in lines 1.4 wide and small solid shapes, as in
`icons/icons.json`. `icons/icons.py` makes them into a font (it needs Python with fonttools and shapely): put it in with `w.icons(FONT)`. A tool's mark
is a white sheet with a folded corner. The person who decides picks it and its colour. Until then keep the
starter's mark with its grey fold.

## Which part for what

| You want | Use |
|---|---|
| the first thing to click | `dock` with `answer`. One already given is `.Given`: it says how things stand, and a click takes it back |
| something to do with what is picked | `answer`, then `few` beside it |
| a tool, or something that is on or off | `edge` with a `Handle` |
| two to four ways to do one thing | `ways` in a box. More: `choice` |
| something to do with one thing on the work | a few tools at the left, once it's picked |
| its values, a list, facts or settings | `beside`: a panel with `head`, `list`, `section`, `row`, `fact` |
| a number | `value`. A feeling for more or less: `slider`; give it a wider `room` when its name is long |
| a colour | `color`: a press opens a picker under it, and the code can be typed. The tool gets only whole colours |
| a part of the settings that can be off, like fog or water | `switched`: a switch in its head, and nothing under it while it is off |
| words | `field` for one line, where Enter sends `Do.Enter`; `paper` for several |
| something about one spot of the work | `ask`, then `opened`. In 3D, `space.beside` says where the box stands. Elsewhere: beside the spot, never on it |
| a hint that ends with a word to press, like Change | `hinted` instead of `dock` |
| to say what happened | `k.tell` |
| to say what went wrong, until they press OK | `k.keep`, and `k.settled` once it is no longer so |
| how a thing stands | `dot`: a ring waits for you, yellow has a remark, grey is done. Any other state is a word in the row |
| how many stand how | a `row` for each state, with its dot and the number. A press shows only those |
| hundreds of rows | `many` in a `list`. Draw them `k.list_wide(...)` wide: the bar takes its room when there is more than fits |
| the things in a scene | `thing` in `many`: a group opens, a lock and an eye, and the row hears a click, two clicks and the right button |
| small pictures to add, by a click or by carrying them into the work | `minis` in a `list` |
| ready-made answers that look different | `moods` |
| a way and a distance at once, like where the sun stands | `dial` |
| to say where the open thing is from, and go there | `detail` in the `bar`, with the command as `opens` |
| to go back out of a thing or a folder | `back`, at the top left of the work: it says where it leads. In the wall's `strip`, give `back` and `to`. Escape and Backspace do the same |
| many things with a picture | `auto.wall`. A long name takes two lines, and loses its middle, not its end. One that has none says why in its middle: `sign` and `words`. A group whose name says it all, like Favourites, has `dot: false` |
| a model or a scene | `auto.space` |
| lamps in a scene | `lamp_shapes` in `auto.space`: each lamp is a thing like any other, and a spot has a mark it is aimed at. `aim_lamps` after every move, `beams` over the stage |

`tools/window gallery`, then `build/gallery`, shows every part in every state. Its code, `look/sheet.blood`, is
the example for each of them. What a part needs to know stands in the comment above it.

- **Room for the answers:** what must stay in sight ends `auto.look.gap.UNDER` above the window's foot.
- **Widths** come from `w`, which `beside` gives the panel. What stands in a `fact` has `w - 102`.
- **Fields** and single-line searches send `Do.Write` on each change. With a nonzero id, pressing
  Enter in the focused field sends `Do.Enter { id }`. In an exhaustive match, handle that case
  alongside `Do.Write`. Show the words as typed while `k.has_focus(auto.look.words_in(…))`,
  and the current value after that. Use `k.focus_on` with the same id to put the keyboard there.
- **Dialogs** take the keyboard when they open, on the last button of `dialog_foot`, and give it back when they
  close. Enter takes that button, so of two answers put the one that loses nothing there. To start in a field
  instead, use `k.focus_on(auto.look.dialog_words(KEY))` in the command that opens the dialog.
- **Type to search** is optional. Set `Bar.types` to `auto.wall.strip_words(strip_id)`
  and `Bar.types_in` to the number passed to `strip`. Leave `types` at `ui.NO_KEY` when
  a selection or an open item needs the keyboard. With no active field or dialog,
  an unclaimed character clears the old query through `Do.Write`, focuses the field
  and starts the new query. Escape leaves the field. See the [gallery](../../look/gallery.blood).
- **Lists** scroll with `k.scroll_to(auto.look.list_in("mylist"),y)`; `k.scroll_in` brings one row in sight, also in a
  list that opens just now. Give a long one to `many`, which draws only what is near. Blood
  measures about 1,000 different texts at a time, and guesses the width of the rest.
- **Row width** comes from `k.list_wide(auto.look.list_in("objects"),w)`. Use your own list key.
  This leaves 10 px for the scrollbar only when the list scrolls. Pass the full panel width to
  `minis`, which makes this allowance itself.
- **Row input** from `thing` and `minis` arrives as `.Row { id, n, touch }`. Add this case to
  exhaustive matches on `auto.look.Do`. See [the gallery](../../look/gallery.blood) for selection
  and drag handling.
- **Buttons in a box**, like Send and Cancel, need a number but no command: a number that isn't in `commands` goes straight to `on`.
- **Answers in a small window:** add up `answer_wide` for each. Where they don't fit, give them shorter names.
- **Work that reaches the right edge**, like a sound or a long line: end it before the tools there and their names.
- **The search** shows the first 14 finds, so give the best first.
- **Words that are the work**, like a line someone speaks, may be larger than `type`. It's the one size of your own.
- **In your own loop**, read fields directly from `w.app.tool`. Pass `mut w.app.tool` to a function
  that updates it. A local binding like `let t = w.app.tool` copies the whole tool, including every
  tile on a large wall. Keep input callbacks small too, since they retain the values they capture.
- **What moves by itself**, like a playhead: work out where it is from `k.now`. In the loop, while it moves, call
  `w.app.look.again(16)` for the next picture and `w.changed()`.

**Bright or colourful work** (a photo, a palette, a sky): set `w.app.look.on_picture = true` before the loop.
Tools and hints, also a hint with no answers under it, then get a ground of their own. If the work's colours matter, don't let the mouse lighten them: show
it on a small label instead. The keyboard's ring is light, so put a dark line inside it there.

![The wall](guide/wall.png)

The wall: a click opens, a tick or Ctrl picks, a drag carries to a folder. What waits for the person is first.

![A scene with one thing picked](guide/scene.png)

The stage: a drag turns, the wheel zooms, a click picks. What you can do with the thing comes at the left.
A key can come while the mouse still holds a thing. So before every command call `space.finish()`, and handle
what comes back as you handle `space.touch`: the move so far is a step of its own, and undo takes that back.
Enable Undo when `space.has_move()` is true, even on the first drag. In the `.Moved { which, was }`
handler, restore `was[i]` to item `which[i]` in the undo snapshot. The current selection can change
during a command. See [the gallery](../../look/gallery.blood) for the complete handler.

After you change what stands there, call `space.changed()`. When something moves by itself and throws no
shadow, such as snow or sparks, call `space.again()`: the shadows stay as they are, which is quicker.
While such things move, set `space.alive`. Otherwise the picture is made cleaner in between, and each time
costs as much as a new one. When `k.still` is true the person wants less motion: hold such things still.

`space.far` is where the camera stops seeing. To look through a shot, give `space.shot` its shape, width
over height, and put `frame` right after the stage: all of the shot is in the frame, and the rest is darker.

On a slow card the picture has fewer dots while the hand moves, and is sharp again once it rests.

## A part of your own

First try to make it from what is there. If a second tool needs it, it moves to a shared set.

1. Its key is `key`, its message is a `Do`, its look comes from `k` and `values.blood`: `fn mine(mut v: ui.View<auto.look.Do>, k: auto.look.Look, key: str, …)`.
2. If you press it, build it on `press`. That brings the four states, the tip and the keyboard.
3. If you drag on it, draw it, then call `touched` right after it. You get `Do.Touch`. What you `paint` lies on top
   only of what came before it, so paint a ground first.
4. Give it its width. `v.width()` can't be trusted; `k.w` and `k.work_wide(open)` can.
5. Rows are 24 high, fields 22, tools 36, answers 48. Take the height of what it's most like.
6. Look at it at rest, under the mouse, pressed and with the keyboard on it: `k.posed` draws each.

## Time

Playhead, tracks and scrubbing have no picked look yet. Until then, keep to this and ask before you settle more:

- The film or the sound is the work. Time lies along the bottom, straight from edge to edge, and the answers stand over it.
- Tracks are rows on `ground`, 24 high, with a dark `line` between them. Their names are at the left, in `BODY`.
- What is picked is `picked`. The playhead is `answer`, the lightest grey, 1 wide. Yellow stays for remarks: one on a moment is a yellow mark there.
- Space plays and stops, with the icons `PLAY` and `PAUSE`. ← and → go one frame, or a small step in a sound. Home and End go to the ends.
  In a library of short sounds people go through many: there ← and → go to the next sound, and Shift ← → step in time.
  Where there are many films or lines, ↑ and ↓ go to the one before and the next, like the arrows in the bar. A drag along the ruler scrubs, and sound and picture follow at once.
- Times and frame numbers don't jump about: the digits are all equally wide.
- Still open: how the ruler looks, and how the part already played differs from the rest.

## What costs time in Blood

- A constant in a pattern that also takes words out (`.Write { id: NAME, text }`) gives errors about borrowed
  views. Write `.Write { id, text }` and compare `id` after it.
- A list written as `[a, b]` can have a fixed length. Where Blood then complains, write its type: `let l: Vec<str> = [a, b]`.
- Copy words with `.clone()`. `.to_owned()` is refused on them.
- `blood check` shows one group of errors at a time. Run it often, on little.

## Before you call it done

- Cover the bar with your hand. Is it clear what to click?
- `faults` finds nothing, and the search finds every command.
- It works with the mouse alone, and with the keyboard alone. Escape goes one step back.
- Nothing is cut off at 720 x 480.
- Everything that changes something can be undone.
