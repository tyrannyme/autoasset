# What a person can do, and where

Every ability of the 0.1.1 window (`crates/autoasset-app`), what it saves, and its place in the Blood window. Keep it current: an ability has a place here, or it is under "Left out".

Saved things: **lists** and **opened** live in `app.json` beside the catalog, in the format 0.1.1 writes. **Window** is `window.json`, only this window's own. "Files" means a copy in the person's project. Nothing is ever written in a library folder.

## The layout

The main job: find the thing I own, see or hear it, get it into my project.

- **Library** is the first place and one wall. At rest it hangs every pack, by kind. Words in the search turn it into what matches: packs called so, then things by kind. A kind with something that has all the words comes before the others, and what has no picture stands behind what has one. A click on a pack hangs that pack's things on the same wall. A click on a thing shows it as large as the window.
- **"Library" always leads to every pack**, from anywhere. “All packs” in the title bar does the same from an open thing or a pack. On what a search found it stands behind the search field. One step out is the button under it, Backspace or Esc.
- **Lists** is the second place: what was put aside for a game, each list a group on the wall.
- The keyboard stands in the search at the start, because the first thing a person does is type. Later a letter on the wall begins a new search, also with something picked, and on an open thing a word does. What copies or puts aside has a key with Ctrl.
- Every number counts what matches: the bar, the heads on the wall and the panel say the same.
- A copy of more than 2,000 files or 1 GB says how much it is and asks first. If the disk has no room for it, it says so and doesn’t start.
- **The one big answer is "Copy to project"**, on an open thing and on what is picked. It copies at once to the last folder used, says where, and offers Undo. The line over it names the project ("Copies into Floppy"), and "Change" offers the projects that all Auto tools share, the last used first, then "Another folder". A folder of no project is asked once what the project is called; without a name it stays only a folder. The second is "Add to list".
- With no folders yet, the wall is empty and says what to do: "Add a folder" is the only answer.
- Everything else is one step away: the panel at the right ("Kinds and folders", or "About" in a pack) filters, sorts and sets picture size; an open thing has its tools at the bottom left, always in sight: wireframe and fit for a model, facts and the folder for everything; the rest is in the menu and in Search.

## Finding

| Ability in 0.1.1 | Saves | Place |
| --- | --- | --- |
| F1. See all packs of a kind, with counts (tabs, Home columns, kind page) | - | Library: groups by kind; the panel > Kind |
| F2. Sort packs by biggest, newest, name | - | the panel > Order, where only the orders that differ there are offered |
| F3. Packs with the same name show once | - | Library: each hangs, and the folder that tells them apart stands behind the name, because each holds things of its own |
| F4. Recently added packs | - | they hang first in their kind; six or more get a group "New this week" |
| F5. Rediscover packs not opened for a year, Shuffle | - | the panel > Not opened for a year; the panel > Shuffle, or S |
| F6. Search packs and things, best match first | - | the search over the wall, with each letter instead of Enter. Ctrl K finds them too, from anywhere, beside every command and list |
| F7. Sort results by best match or size | - | the panel > Order; the first is called “Best match” there |
| F8. `/` puts the keyboard in the search | - | the same key |
| F10. See only what moves | - | the panel > Kind > Animated. On the wall it has a play sign, and a model its number of animations. The search finds “animated”. New here |
| F11. Know music by its look | - | a track, and a pack of music, hangs with the cover that is in its file, else with its wave in the colours of its sound. New here |
| F9. Library totals; "Indexing" or "Up to date" | - | the bar: name and detail |

## A pack

| Ability in 0.1.1 | Saves | Place |
| --- | --- | --- |
| P1. Open a pack | opened | a click on it: its picture grows to the page, and goes back to its place on the way out |
| P2. Description, license, origin, size, formats, date | - | the panel "About this pack" |
| P3. Read its readme and its license text | - | About this pack > Read the readme, Read the license |
| P4. Show its folder (the ZIP, when it is one) | - | About this pack > Show in folder; menu |
| P5. Filter its things by kind, folder or first word | - | groups on the wall; the panel > Kind |
| P6. Search in the pack | - | the search, which then says "Find in this pack" |
| P7. Sort its things by name or size | - | the panel > Order |
| P8. Put the whole pack in a list | lists | About this pack > Add the pack to a list; right-click on the pack |
| P9. Compare two packs: facts and things side by side | - | pick two packs, then Compare |

## One thing

| Ability in 0.1.1 | Saves | Place |
| --- | --- | --- |
| T1. See a model in 3D: turn, zoom, back to the start | - | a click on it. Drag turns it, Shift and the middle button move it, the wheel zooms. Blender’s keys: 1, 3, 7 look from the front, right and top (with Ctrl, on a Mac ⌘, the other side), 2, 4, 6, 8 turn, 5 is flat, Home or . fits it, Z is the wireframe. The cube in the corner does the sides with the mouse |
| T2. See a picture large | - | a click on it. Black lines on nothing stand on a light ground |
| T3. Hear a sound, see its wave, play and stop with Space | - | a click on it plays it; Space or its button. All of it stands there: a click plays from that spot, and the needle can be pulled, which sounds like what is under it. Shift ← → for a little, Repeat in its menu |
| T4. See a font's letters | - | a click on it |
| T5. Hear sounds by resting on them, or by arrow keys | - | arrow keys on the open sound; see "Left out" for hovering |
| T6. Name, path, formats, triangles, materials, size, length, license | - | Facts, at the bottom left; its pack stands beside its name, a click leads there |
| T7. Copy into a project folder, with the text of its license | files | the big answer. The line says how many files went over, and when a license isn’t known |
| T10. Copy its path, to paste in a chat or a terminal | files | Ctrl Shift C, or Copy path: on what is picked, on an open thing, in Facts and on a right click. While someone types, it takes the first thing found. Several come one on each line. A thing that only a ZIP holds is unpacked first, with what it needs, into `unzipped` beside the catalog, and stays there; the line says so. More than 1 GB isn’t unpacked that way. A pack gives its folder |
| T11. See a model's animations, a GIF or pictures that follow each other | the speed of pictures without times of their own: window | it plays as soon as it is open, unless the computer asks for less motion. The line over the answers has play, the needle, the animation by name and the speed. Space, Shift ← →, Home and End do what they do with sounds, ↑ ↓ go to another animation, and “At rest” is the model as it was made. New here |
| T12. Set how loud sounds are | window | the speaker beside Play on an open sound, and in the line over the wall when one is picked. A mute lasts until the window closes. New here |
| T8. Drag it out of the window as real files | files | drag it from the wall |
| T9. Next and previous (arrow keys), back (Alt ←, Backspace, Esc) | - | the arrows by the name; “‹ tree” at the top left, “‹ All packs” in the bar; Backspace and Esc |

## Lists

| Ability in 0.1.1 | Saves | Place |
| --- | --- | --- |
| L1. Make a list | lists | Add to list > New list; Lists |
| L2. Add and remove things | lists | Add to list; Remove from list |
| L3. Open a list | - | Lists: every list is a group |
| L4. Copy a whole list into a folder | files | Lists > Copy to project |

## New here

- Add a folder, by the button or by dropping it on the window. Take one out again. 0.1.1 needs the command line for both.
- Look through the folders again, and see how far that is.
- Pick several things and copy or list them together.
- Copy a whole pack with its folders (About this pack). See how far a long copy is, and stop it.
- A folder in the panel: show it, or take it out of the library.
- Undo a copy, also a stopped one, a change of a list, and a folder taken out. Rename and delete a list.
- After an update that puts things together in another way, a line offers to look through the folders once. Nothing is done before the person says so.
- See which ZIPs can’t be opened, and where they are: Kinds and folders > Folders.
- Look for the word that was meant, when a search finds nothing.
- Take back one copy that isn’t the last: open or pick the thing, and press “Take back” over the answers.

- A newer Autoasset: the title bar says it is out. Show tells what is new, Download fetches it, Restart waits for what is being copied or read, says so, and comes back to the same place. What could be undone still can be. Menu > Update Autoasset opens the same. With nothing new, that row says the version, when it last looked, and why a look failed.
- A library of 0.1.1 comes along by itself at the first start, with its lists. A copy of the catalog from before stays beside it.
- Opening Autoasset again brings the open window to the front.

## When something is wrong

- The new version can't be fetched or put in place: a line says so, and everything is as it was.
- The disk is slow while the library opens: the window says so after 2 s, takes words for the search, and can be closed.
- The old catalog can't be copied, as on a full disk: it isn't touched, and the window says why it can't show the library.

- A folder that isn't there: its packs stay, and a line says which folder is missing. The rest of the library goes on.
- Pixel art on a model has sharp dots, when its file asks for it or its picture is small. Photos stay smooth.
- A floor that the maker left in a model's file, many times larger than the model: it isn't drawn, and Facts says how large it is. The copied file keeps it.
- A file that can't be read, or has no picture: a plain sign and why, in a few words. It can still be copied, unless it can't be read at all.
- A copy where other files of the same name are: it goes in a folder beside them, and the line says so. Nothing is overwritten.
- A scan that was stopped: the library is as it was. A folder never read to the end says so, and offers to look through it.

## Left out, and why

- **Hovering plays a sound.** On one wall of everything it makes noise by accident. A click plays, and the arrow keys go from sound to sound.
- **The four routes for pictures** (`AUTOASSET_APP_ROUTE`): a script now makes them.
