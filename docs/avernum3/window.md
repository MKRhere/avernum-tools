# Avernum 3's window

This document describes the display code of `Avernum 3.exe` from the GOG install, which `ddraw.dll`'s window code for the games that draw with GDI (`src/windowing/gdi.c`) works with.
The addresses come from static analysis.
The window behaviour and the tool results come from running a copy of the game on a 2880×1800 display at 175% scaling.

## Contents

1. Executable
2. DirectDraw
3. Windows
4. Dialogs
5. Cursors
6. Layout
7. Drawing
8. Preferences
9. Cutscenes
10. Background pattern
11. Windows display scaling
12. Item Lore
13. Refused items
14. Saving and loading
15. Quests
16. Look
17. Containers
18. Gold
19. Horses
20. Existing tools

## 1. Executable

| Property | Value |
|---|---|
| SHA-256 | `DB72579442B2E439CA4ABD028404DF6EE356C6E9BD08F54F5191547AA7564B3F` |
| Size | 8,370,176 bytes |
| Version | 1.0.0, from the version resource |
| Format | PE32, x86, GUI subsystem, image base `0x400000` |
| Built | 2002-09-19, linker 2.50 (Metrowerks CodeWarrior) |
| Relocations | present |
| Import table | `0xBEE2E4`–`0xBEE520`, in the writable `.idata` section |

Imports are called through the import table (`call [iat]`, or a `jmp [iat]` thunk for `DirectDrawCreate`).

## 2. DirectDraw

DirectDraw only switches the display mode.
The game does not create a DirectDraw surface.
All six references to the `IDirectDraw` pointer (`0xC5C7E8`) are in `WinMain` (`0x407D70`).

| Address | Call |
|---|---|
| `0x407F1E` | `DirectDrawCreate(NULL, &dd, NULL)` |
| `0x40800C` | `dd->SetCooperativeLevel(hwnd, DDSCL_NORMAL)` |
| `0x408033` | `dd->SetDisplayMode(800, 600, bpp)` |
| `0x4088CB` | `dd->RestoreDisplayMode()` |

`bpp` is the current desktop colour depth, returned by `0x4099B0`.

## 3. Windows

| Window | Class | Style | Created at |
|---|---|---|---|
| Main | `Avernum 3` | `WS_POPUP \| WS_VISIBLE \| WS_BORDER` | `0x407F8B` |
| 5 scrollbars | `scrollbar` | child of the main window | `0x408297`–`0x4083E4` |
| Game dialogs | `Avernum 3 Dialogs` | `WS_POPUP \| WS_BORDER`, parent `NULL` | `0x41FF4A`, `0x42088E` |
| Dialog text input | – | child of a dialog, subclassed | `0x421009` |

The main window is created at (0, 0) with the size of the desktop window.
The window procedure for both classes is `0x4089A0`.
The main window handle is stored at `0xC5C980`.
Dialog window handles are stored in the array at `0xC5C7F0`.
`0x423130` centres a dialog on the desktop.
Dialog layouts come from the 120 `DIALOG` resources: `0x420736` instantiates the template with `CreateDialogParamA`, reads the controls and destroys it.
Dialog 810 (the resolution prompt, `0x446611`) is a real `DialogBoxParamA` dialog.

## 4. Dialogs

`0x420640` creates a dialog.
It instantiates the template with `CreateDialogParamA` and the dialog procedure `0x4207C0`.
The `WM_INITDIALOG` handler of `0x4207C0` creates the dialog window, reads each control, and sizes the window with `MoveWindow` at `0x4210E4`.
`0x4231C0` returns the rectangle of a control in pixels, relative to the template dialog.
The pixel positions depend on the dialog base units, which are 8×16 at 96 DPI and 10×20 in a DPI-aware process at 175% scaling.
`0x421120` closes a dialog.

`0x4230D0` gets a device context for a dialog with `GetDC`, selects the font at `0xC5C968` and sets a transparent background.
`0x437730` releases a device context: it calls `ReleaseDC` and then `DeleteDC` on it.
`0x421A60` draws a dialog item and stores its device context at `0xC5C988` while it runs.
`0x423230` and `0x423340` draw to the main device context, to the one at `0xC5C988`, or to one from their own `GetDC` call.

The text input is an `edit` control, created at `0x421009` and stored at `0xC5C82C`.
The game doesn't set its font.
Its window procedure `0x41FBD0` sends `WM_COMMAND` 9 to the dialog for Enter and 8 for Escape.

## 5. Cursors

`0x4095F0` loads the cursor resources with `LoadCursorA`: 89 to 97 into the table at `0xC69FC4`, and 120 into `0xC5C770`.
The resources are 32×32.
`LoadCursorA` loads them at 48×48 in a DPI-aware process at 175% scaling.

## 6. Layout

`0x42C320` positions the main window and the scrollbars.

| `0x4B42A4` | Main window | `0x4B42B8` (x offset) | `0x4B42BC` (y offset) |
|---|---|---|---|
| 1 | covers the desktop | (desktop width − 800) / 2 + 10 | (desktop height − 600) / 2 + 5 |
| 0 | 800×600, centred, 20 px above centre | 11 | 11 |

`WinMain` calls `0x42C320` at `0x408453`, after it has read the preferences and before it shows the main window.
The preferences dialog calls it at `0x41EBE6`.
`0x4A6420` adds the offsets to a rectangle.
`0x4A6530` subtracts the offsets from a mouse position.

`ddraw.dll` changes the 11 at `0x42C3DF` and the 5 at `0x42C426` to 10, which makes the offsets (10, 10) whichever the setting is.
In Avernum 1 and 2, whose layout code is the same, that centres the 780×579 interface in the 800×600 picture.

## 7. Drawing

The game draws with GDI only.
`0x42C74D` calls `GetDC` on the main window once and stores the device context at `0xC5C97C`.
The game doesn't release it.
263 instructions in 43 functions reference `0xC5C97C`.
`0x437130` is the blit function (source bitmap, source rectangle, destination, destination rectangle, transparency, target).
The target argument is 0 for a bitmap, 1 for the main window and 2 for a device context passed by the caller.
`0x42C7D0` sets `HALFTONE` stretch mode on the main device context.
Dialogs get their device contexts at `0x4230E0`, `0x423283` and `0x423469`.
`GetCursorPos` is called at `0x40903C` and `0x469122`, both followed by `ScreenToClient` on the main window.

## 8. Preferences

`Data\Avernum3.dat` holds 15 little-endian 16-bit values.
`0x41E290` reads it and `0x41E540` writes it.

| Index | Address | Meaning |
|---|---|---|
| 9 | `0x4B42A4` | "Avernum takes up full screen" (1 = covers the desktop, 0 = 800×600 window) |
| 10, 11 | `0x4B4288`, `0x4B428C` | registration |
| 12 | `0xC8AE76` | resolution switch (0 = ask, 1 = always, 2 = never) |

The other indices were not identified.

## 9. Cutscenes

The intro cutscene (`0x469D00` onwards) runs inside the `WM_LBUTTONDOWN` handler.
It waits with `GetTickCount` loops and doesn't handle messages.
`0x438B00` polls for a click or key with `PeekMessageA` on the mouse and key ranges.
`0x468519` validates the client area of the main window, so that a paint message doesn't stay pending.
After a click during the cutscene, Windows replaces the window with a "Not Responding" copy.
The unmodified game does this too.

## 10. Background pattern

`0x42D378` creates a pattern brush for the wood background.
The pattern is aligned to the client area, not to the layout offsets, so the background differs between the two values of `0x4B42A4`.

## 11. Windows display scaling

The game is not DPI-aware.
At 175% scaling, Windows stretches the 800×600 window to 1400×1050 with smoothing.
In a DPI-aware process the main window draws the same pixels: the party creation screen is identical to the unmodified game's with "Avernum takes up full screen" off.
The Settings dialog is 443×425 in a DPI-aware process and 444×424 otherwise.

## 12. Item Lore

Two routines identify items with the party's Item Lore: `0x444FE0`, as the get items window opens, for the items it shows, and `0x446B90`, after an item goes into a pack (`0x442E80`), for the party's items.
For each item that isn't identified, they call the Item Lore check (`0x446D90`), which compares the party's total Item Lore with the item's value divided by 6 or 9.
The first time it passes, they write "(Item Lore ID's some items.)" (`0x445480`) or "(Item Lore identifies some items in your inventory.)" (`0x446D32`), and they mark each item identified with `0x4422C0(item, 1)` (`0x445497`, `0x446D4D`).

So that the log says which items, `gdi.c` hooks both routines (`src/common/hook.zig`), leaves out their lines, and notes each item as they mark it, with the party member whose pack holds it.
As a routine returns, it writes "(Item Lore identifies Garrick's Wand of Ice, Wand of Fire and Health Charm.)" through the log function (`0x4A57D0`), in lines of at most the 69 characters the log shows, so the agent's transcript has the line too.

## 13. Refused items

The routines that give a creature an item, `0x442E80(creature, item, print, ignore_weight)`, and equip one, `0x443EC0(creature, item, print)`, refuse an item the creature can't carry with a red line, through the log function `0x4A58A0(text, 1)`.
Both write "Item is too heavy. (Weighs 1.0, Carrying 109/110 lbs)" (`0x4430E0`, `0x4443D0`), and the first also writes "Character has too many items." (`0x44311B`).

So that the log says whose, `gdi.c` hooks both routines to note the creature, and replaces the three calls.
The lines become "Item is too heavy for Ysolde. (Weighs 1.0, Carrying 109/110 lbs)" and "Tamsin has too many items.", cut into lines of at most 69 characters like the Item Lore line.
The agent's `get_items` stops at a full pack when it finds " has too many items." in the log, which matches the line with or without the name.

## 14. Saving and loading

The save routine (`0x4257C0`) writes "Save: Game saved." (`0x425E6F`) and the load routine (`0x424EC0`) "Load: Save file loaded." (`0x4257AF`), through the log function `0x4A57D0`.
Both write the line after the file is saved or loaded, when `0x4B8F3C` (1024 bytes, in the system's code page) holds the path that the file dialog returned.

So that the log names the file, `gdi.c` replaces both calls: "Save: Game saved to test-party.sav." and "Load: Game loaded from test-party.sav.", with the file's name without its folder, cut into lines of at most 69 characters like the Item Lore line.

## 15. Quests

`0x4838D0(quest, state, print)` adds a quest (state 1) or completes it (state 0), and keeps each quest's status in `0xC65F8C` (a byte for each of 100 quests: 0, 1 current, 2 completed).
It writes "A quest has been added to your list." (`0x483908`) or "A quest has been completed." (`0x483934`) without naming the quest; the quest's name is string resource 600 plus its number.

The game has no table of rewards.
The routines that complete quests are scripts written case by case: the conversation scripts (`0x41A2B0`, which talk node type 24 runs with the node's first argument), the conversation nodes themselves (`0x4190D0`; type 15 adds quest *n*, or completes quest *n* − 100), and the town and outdoor scripts (`0x4028F0`, `0x404CD0`, `0x405BD0`, `0x448960`, `0x44C040`, `0x457190`, `0x46DC00`, `0x4729D0`, `0x485040`, `0x488420`).
A case gives the quest's reward in the same call that completes it, before or after, from these:

| Routine | Line | Flag |
|---|---|---|
| `0x443A30(amount, print)`, gold | "You get 100 coins." through `0x4A56D0` (`0x443A90`) | 0, black |
| `0x47B1A0(amount, print)`, experience for each member | "You all gain experience. (150)" through `0x4A5750` (`0x47B1CD`), then "Garrick is now level 27!" for each member who goes up a level (`0x47B45E`) | 2, blue |
| `0x47D990(change)`, reputation, kept between 0 and 100 at `0xC5CA9C` | "Your reputation has just increased. (54)" through `0x4A5750` (`0x47DA02`) | 2, blue |

The quest lines have flag 3, magenta; flag 1 is red and flag 4 dark green (`0x4A59B0`).

So that the log names the quest, and one line tells a completed quest and its reward, `gdi.c` hooks the script routines and `0x4838D0`, and replaces the calls in the table and both quest lines.
While a script routine runs, the reward and level lines are held back, and the quests added and completed are noted.
As the outermost one returns, a completed quest goes to the log as "Quest completed: Meet Empress Prazac. Reward: 250 experience each, reputation +2 (now 54)." with flag 3, followed by the level lines; without one, the held lines go as the game wrote them.
An added quest goes last, as "Quest added: Get Things From Dragons.", so that a quest that a script adds as it completes another comes after that one.
The reputation in the line is the change the script made, after the game kept it between 0 and 100, and the total after it.

The character screen (`0x460170`) names the reputation with a word, string resource 1600 plus the reputation divided by 6: "Loathed" from 0, then "Unpopular", "Disliked", "Neutral", "Liked", "Well Liked", "Well Known", "Popular", "More Popular", "Very Popular", "Famous", "Very Famous", "Beloved", "Adored", "Worshipped", "Legendary", and "True Heroes" from 96.
`0x47D990` is the only routine that changes the reputation while a game is under way.
`gdi.c` hooks it to note the reputation before each change, and when a change reaches another word, says so after the game's line, with its colour: "Your reputation is now "Very Popular".".
In a completed quest's line, the sentence comes last.
The word is quoted as the game writes it, since some words only rank one step against the next: after a fall from "Very Popular", "You are now more popular" would read wrongly.
Other lines of a script, such as an item the party gets, go to the log as the game writes them, before the quest's line.

## 16. Look

Look offers its targets with letters, as `docs/avernum3/agent.md` describes, and the game takes a click only on a target.
`gdi.c` makes it take a click on any tile that the view shows.

The click handler `0x491680` tests whether a click is in the view with `0x4A6570(x, y, rect)` at `0x49214B`, and then goes through the targets.
It tests the click against each target's rectangle, 4 pixels smaller on each side, with the same routine at `0x49248F`.
A target that the click hits is described with `0x4A4DF0`.
If the target is next to the middle of the view (`0x44F650`, called at `0x4924D6`) or to a living party member (`0x45D950`, called at `0x4924EA`), the game also uses it, or says in combat that it can't.
Then it closes Look, unless Control was held.

`gdi.c` replaces those four calls.
For a click in the view that hits no target, it puts the clicked tile in the first target's place, so that the handler describes the tile, and puts the target back after the last call.
The other two calls then say that the tile is out of reach, because using a tile can run a special encounter, and the game never offers most of these tiles.

`0x431640(rect, tile)` gives the rectangle of 46 × 55 pixels that a tile is drawn in.
A step along x moves it 24 pixels right and 16 down, a step along y 24 left and 16 down, and each level of height 23 up.
The floor is a diamond, 48 pixels wide and 32 high, whose middle is 23 pixels from the rectangle's left side and 39 from its top.
`gdi.c` tests the tiles from the front to the back, since the game draws them from the back to the front, and takes the first of these at the click:

- the tile's floor;
- up to 15 pixels above the floor of a tile with a terrain, such as a table, or a party member on it;
- the slope or cliff below the floor, down to the floor of the tile in front.

It takes only tiles whose sight value (`0x44FA00`) is above 1, as far from the middle of the view as the game draws them: 8 tiles, or with the larger view (`0x4B4300`) 9 in town and combat and 10 outdoors.
A target's rectangle reaches over the middle of the floor behind it, so that tile takes a click only on the back half of its floor.

The agent's `look` doesn't click: it takes a position, which can lie behind higher ground or behind a target, and it works without `ddraw.dll`.

## 17. Containers

The game lets the party take items out of a container, and `gdi.c` lets it put them in.

A town's items are one list of 300 records of 10 bytes at `0xC01E28`, and an item in a container is one of them, on the container's tile and with flag 4.
The game keeps the whole list, flags included, when the party leaves the town, and takes the flag off an item that a party member picks up.
Creatures don't take items with the flag.
When the list is full, `0x4446D0(item, tile, make_room)`, which places an item, first deletes one (`0x444880`): the first of some kinds of junk, or else any of the 300 at random.

A container is a terrain with special property 11, at +74 in the record that `0x44F040(record, terrain)` fills in, a crate (`0x424420(x, y)`) or a barrel (`0x4244B0(x, y)`).
Look opens the item window for one with `0x444FE0(member, at, tile)`, where `at` is 1.
For an empty container, the routine returned from `0x445514` without opening the window; `gdi.c` changes the target of that jump, so that the window opens.

An item is dragged as a record at `0x4B4424`, with the number of the party member it is from at `0xC8956A`, or 10 for an item from the window.
A click in the view with one on the pointer drops it at the active member's feet with `0x444490(member, item, tile)`, called at `0x492015`.
While the item window is open, a click goes to `0x4927B0(x, y, control, acted, help)`, called at `0x491A5E`, which returns the item to where it is from with `0x447060(1)`.
`gdi.c` replaces both calls.
When a member's item is dropped on a container next to the party, or on the window while that shows a container's items, it calls the drop routine with flag 4 and the container's tile.
A drop on a container takes the click in the same rectangle as Look does.
The game writes nothing in the message log when an item is put down, so `gdi.c` writes a line that says whose it was and where it is: "Garrick puts Wand of Ice in the crate.", "Wren puts Bread on the bed." or "Wren puts Bread on the grass.".
The members' names are at `0xC1BF72`, `0x3D0` apart.
It names the container, the table or the floor as Look does, in lower case, and leaves out what a name goes on to say, as in "Pedestal w. Book" or "Floor with Rug".
It writes the line after the drop, and only when the item has left the pointer, where the game leaves an item that it has no room for.
Look has the words for a crate and a barrel in its code, and takes any other container's name from the terrains' names, 20 bytes each from `[0xC69C88] + 0xBFE0`, or from `0xC8ACFA` for the town's own terrains, numbered from 240.
The town's floors are at `0xC039E0`, a byte for each tile, by x and then y, and their names are 20 bytes each from `[0xC69C88] + 0xD3E0`.
With a full list, the item goes back to the pack and the message log says so.
In combat, where the game doesn't open containers, items drop at the member's feet as before.

An item can also lie on a table, a counter, a bed or an altar, a terrain with special property 32, as an ordinary item on that tile.
The game draws it higher by the i16 at +56 of the terrain's record, 10 to 19 pixels (`0x4317A0`), and lets the party pick it up from beside the table.
When a member's item is dropped on one next to the party, `gdi.c` passes that tile to the drop routine in place of the member's.
It takes the tile whose floor or table top is drawn at the click, from the front to the back as for Look, with the table top at that height.
In combat, the item falls at the member's feet.

Walls stand on the edges of tiles, so a table or a container on the other side of one can still be next to a party member, and the view shows it when another member sees it.
Look goes by the distance alone and opens such a container.
For a drop, `gdi.c` asks what the game asks before it offers an item to a member next to it: whether the way from the member to the item is clear (`0x44FCC0(from, to, 1, 1)`), which it isn't through a wall or a window or off a ledge.
A table or a container can't be entered itself, so its byte of the town's movement mask (`0xC0B100`), `0xFF`, is cleared while `gdi.c` asks, as the game does for a table.
When no member can reach the table or the container, the item falls at the member's feet.

The window shows the items whose numbers are in the list at `0xC00460`, ended by `0x136`, which `0x444FE0` fills in the order of the town's items each time it opens the window.
It has 20 cells, whose rectangles are at `0xC42FB0`, relative to the window, and scrolls by 12 items at a time (`0xC6C38C`) with two arrows.
A click on an item puts it on the pointer (`0x447210(-1, number, 10, 0)`) and closes the gap, or with Control gives it to the active member.
The game puts an item from the window back at the end.
`gdi.c` puts an item dropped on a cell there instead, before the item in that cell, and does the same with an item from the pack.
So that the order lasts, it moves the container's items among the places that they have in the town's list, and then draws the view and the window again with `0x42E9B0`.
A click on an arrow with an item on the pointer, which the game would also take for a drop, scrolls the window.
So does the mouse wheel over the window, by 12 items for each notch.

A right click on an item in the inventory opens a dialog with its description, `0x43EF20(member, slot, item, 0)`.
For member 6, the dialog describes the item passed instead of the one in the member's slot, and leaves out the buttons for the member's previous and next items.
In the item window, the game takes a right click as a left one; `gdi.c` opens the dialog for the item there with member 6, unless an item is on the pointer.

The window shows the items on the ground around the party instead when the tile at `0xC6C474`, where it looked for them, has no container.
A member's item dropped there falls at the member's feet, and `gdi.c` adds its number to the end of the list.

A click with Control on an item in the inventory asks how many of a stack to pick up, with `0x4464A0(most)`, called at `0x4473C4`.
With Shift held as well, `gdi.c` answers with the whole stack.
It replaces the click handler's call for a click in the inventory, to `0x493DB0(x, y, control, acted, help, flag)` at `0x491910`, and once that has put the item on the pointer, puts it down: into the container that the window shows, or else at the member's feet.
It does this in town and in combat, with no screen but the item window open.
Outdoors, where the drop routine asks before it destroys the item, the click acts as one with Control.
With a full list, an item put down in either of these ways goes back to the pack, though an item dropped on the ground in the view still makes the game delete another.

In combat, a drop in the view takes 2 action points: the drop routine takes one and the click handler another, both with `0x47D570(member, points)`, which does nothing for a party member in town.
The handler then sets the byte at `acted`, and when it is set, moves on from a member with no points left (`0x491C3D`).
`gdi.c` takes the same 2 points for an item put down in either of these ways, and sets the byte unless the item window is open.
The game sets it when the window closes, so until then a member with no points left can go on putting items down.

## 18. Gold

The party's gold is an i16 at `0xC5CA98`.
The game limits it to 15,000 with `0x42BFD0(low, high, value)`; `gdi.c` raises that to 30,000, which is the limit in Blades of Avernum, Avernum 5 and Avernum 6.

The game adds to the gold in 16 bits before it limits it, so a sum above 32,767 reads as below 0, and the limit makes it 0.
With 15,000 that took a gain of more than 17,767, but with 30,000 one of 2,768 is enough.
So `gdi.c` also replaces the calls that limit a sum with one that reads it as unsigned, and gives a limit to the gold that comes with an item, which had none and is up to 9,000.

| Address | Meaning |
|---|---|
| `0x443A30` | `(amount, print)` adds a gain, with the limit at `0x443A59` and the call at `0x443A60` |
| `0x494696` | The inventory's click handler adds the price of a sale, with the limit at `0x4946A4` and the call at `0x4946AB` |
| `0x49F0ED` | `0x49F050`, which gives an item and gold, adds the gold |
| `0x41EF2B` | The limit in a dialog that sets the gold (`0x41EDF0`) |

## 19. Horses

The party's horses are sets for the whole party, in the records that "Boats and horses" in `agent.md` describes.
The game defines 15 sets, and a set keeps its number wherever it goes.
`gdi.c` gives each set saddlebags for 40 items of its own.

A right click on the party's horses opens the item window (section 17) with their items, in a town or outdoors.
The party has to be next to them with a clear way, as for mounting them, and can't be riding.
While the party rides outdoors, a right click on the party itself opens the window for the set that it rides, and so does a click there while Look waits for a tile.
Other right clicks go to the game: on someone else's horses, on horses farther away, on a party that rides in a town, and in combat.
The window works as it does for a container.
Outdoors, where the game never opens it, `gdi.c` loads its picture (`0x436FA0(0x329)`, kept at `0xC5C784`) as `0x444FE0` does.

### Leather

The window is dark leather for the saddlebags, so that they don't look like any other container.
The game has no such picture, so `gdi.c` makes one from two of the game's: the frame of the window's own, `809.bmp`, in the colours of the buttons' dark wood, around the grain of two blank buttons in `2000.bmp`, drawn out.

`0x435880` draws the window on its picture each time, from the start, and copies the picture to the screen.
`gdi.c` replaces these of its calls, which act as before for any other window:

| Call | Target | With the saddlebags |
|---|---|---|
| `0x435AAD` | `0x438B90(picture, 0, left, top, right, bottom, 1)`, which fills the inside of the frame with light wood | Copies the leather, with its frame, over the picture |
| `0x436508` | `0x4A6590(dc, left, top, right, bottom, red, green, blue)`, which outlines a cell in nearly black | Outlines it in light brown |
| `0x436A40`, `0x436A9C`, `0x436B36` | `0x4A6030(dc, left, top, right, bottom, text, 0, size, colour)`, which writes a line of the description in black with a white shadow | Writes it in a light colour with a dark shadow, with `0x4A6270` |

When the window closes, the game frees the picture (`0x415910`), and the next window loads it again.
`gdi.c` does the same when it closes the window itself, before a save.

### Storage

The game stores the items of towns in four blocks of 150,000 bytes, whose addresses are at `0xC3B088`.
Each block has the lists of 50 towns, 3,000 bytes each, so there is room for 200 towns, but the game has only 180, and `0x499D84` refuses to enter a higher number.
The items of set `n` are in the place of town 180 + `n`.
The game saves and loads the four blocks whole, so the horses' items are in the save, and stay there when the game runs without the DLL.

The game clears neither the blocks when it allocates them nor the stored items for a new game.
It has a mark at `0xC60568` for each of the 180 towns that the party has visited, and uses the original items of the others.
The horses' places have no such mark, so `gdi.c` empties them when a new game starts (`0x478980`), and takes a place as empty unless it holds only items marked as in a container, followed by zeros.
A new game that is started without the DLL, after loading a save in which the horses carry items, still has those items.
All 15 sets are someone else's in a new game, and the game doesn't take a set back once it is the party's, so `gdi.c` also empties the places of the sets that aren't the party's after it loads a save.
Items from the earlier party are then only left on a set that the new party buys before it first loads its save with the DLL.

### The open window

The item window shows items of the town's list, so the horses' items are added to that list while the window is open.
The window's own list of numbers, at `0xC00460`, then has the horses' items and none of the town's.
`gdi.c` copies those items to the horses' place before each window message, and takes them out of the town's list once the window has closed.
An item from the window that is still on the pointer goes back to the horses.
The window also closes before the game saves (`0x4257C0`), loads (`0x424EC0`) or starts a new game, so a save never has the items in both places.

The town's list has room for 300 items.
When the horses' items don't fit in it, the saddlebags don't open, and the message log says so.

## 20. Existing tools

Tested on 2026-12-01.
Each run used "Avernum takes up full screen" on.

| Tool | Settings | Result |
|---|---|---|
| cnc-ddraw 7.1.0.0 | `fullscreen=true`, `windowed=true`, `maintas=true` | Black 2880×1800 window |
| cnc-ddraw 7.1.0.0 | as above, `hook=2` | Unscaled 800×600 image in the centre of a black 2880×1800 window |
| cnc-ddraw 7.1.0.0 | as above, `hook=2`, `renderer=gdi` | Unscaled 800×600 image at the top left, garbage in the rest of the window |
| DxWnd 2.06.16 | default flags, GDI scaling, keep aspect ratio, game set to always switch resolution | DxWnd didn't intercept `SetDisplayMode`: the display switched to 800×600 |
| DxWnd 2.06.16 | same flags, game set to never switch resolution | Main window scaled to 2800×1716, not 4:3; a click on "Settings" didn't open the dialog |

The DxWnd profile was written by hand in `dxwnd.ini`, not with the DxWnd interface.
DxWnd's release notes list two fixes for Avernum 3.
