# What a person can do, and where

Every ability of the 0.1.1 window (`crates/autoasset-app`), what it saves, and its place in the Blood window. Keep it current: an ability has a place here, or it is under "Left out".

Saved things: **lists** and **opened** live in `app.json` beside the catalog, in the format 0.1.1 writes. **Window** is `window.json`, only this window's own. "Files" means a copy in the person's project. Nothing is ever written in a library folder.

## The layout

The main job: find the thing I own, see or hear it, get it into my project.

- **Library** is the first place and one wall. At rest it hangs every pack, by kind. Words in the search turn it into what matches: packs first, then things by kind. A click on a pack hangs that pack's things on the same wall. A click on a thing shows it as large as the window.
- **Lists** is the second place: what was put aside for a game, each list a group on the wall.
- The keyboard stands in the search at the start, because the first thing a person does is type.
- **The one big answer is "Copy to project"**, on an open thing and on what is picked. It copies at once to the last folder used, says where, and offers Undo. The second is "Add to list".
- With no folders yet, the wall is empty and says what to do: "Add a folder" is the only answer.
- Everything else is one step away: the panel at the right ("Show") filters, sorts and sets picture size; "More tools" on an open thing has facts, the pack, the folder; the rest is in the menu and in Search.

## Finding

| Ability in 0.1.1 | Saves | Place |
| --- | --- | --- |
| F1. See all packs of a kind, with counts (tabs, Home columns, kind page) | - | Library: groups by kind; Show > Kind |
| F2. Sort packs by biggest, newest, name | - | Show > Order |
| F3. Packs with the same name show once | - | Library, the same |
| F4. Recently added packs | - | Show > Order > Newest; "New this week" hangs first |
| F5. Rediscover packs not opened for a year, Shuffle | - | Show > Not opened for a year; Shuffle in the menu |
| F6. Search packs and things, best match first | - | the search over the wall, with each letter instead of Enter |
| F7. Sort results by best match or size | - | Show > Order |
| F8. `/` puts the keyboard in the search | - | the same key |
| F9. Library totals; "Indexing" or "Up to date" | - | the bar: name and detail |

## A pack

| Ability in 0.1.1 | Saves | Place |
| --- | --- | --- |
| P1. Open a pack | opened | a click on it |
| P2. Description, license, origin, size, formats, date | - | the panel "About this pack" |
| P3. Read its readme and its license text | - | About this pack > Readme, License |
| P4. Show its folder (the ZIP, when it is one) | - | About this pack > Show in folder; menu |
| P5. Filter its things by kind, folder or first word | - | groups on the wall; Show > Kind |
| P6. Search in the pack | - | the search, which then says "Find in this pack" |
| P7. Sort its things by name or size | - | Show > Order |
| P8. Put the whole pack in a list | lists | menu > Pack, right-click on the pack |
| P9. Compare two packs: facts and things side by side | - | pick two packs, then Compare |

## One thing

| Ability in 0.1.1 | Saves | Place |
| --- | --- | --- |
| T1. See a model in 3D: turn, zoom, back to the start | - | a click on it; F fits it |
| T2. See a picture large | - | a click on it |
| T3. Hear a sound, see its wave, play and stop with Space | - | a click on it plays it; Space |
| T4. See a font's letters | - | a click on it |
| T5. Hear sounds by resting on them, or by arrow keys | - | arrow keys on the open sound; see "Left out" for hovering |
| T6. Name, path, formats, triangles, materials, size, length, license | - | More tools > Facts |
| T7. Copy into a project folder | files | the big answer |
| T8. Drag it out of the window as real files | files | drag it from the wall |
| T9. Next and previous (arrow keys), back (Alt ←, Backspace, Esc) | - | the arrows by the name; the same keys |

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
- Undo a copy and a change of a list. Rename and delete a list.

## Left out, and why

- **Hovering plays a sound.** On one wall of everything it makes noise by accident. A click plays, and the arrow keys go from sound to sound.
- **The four routes for pictures** (`AUTOASSET_APP_ROUTE`): a script now makes them.
