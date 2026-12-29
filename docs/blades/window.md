# Blades of Avernum's window

This document describes the display code of `Blades of Avernum.exe` from the GOG install, which `ddraw.dll`'s window code for the games that draw with GDI (`src/windowing/gdi.c`) works with.
Blades of Avernum runs on Avernum 3's engine, and its display code works as `docs/avernum3/window.md` describes; this document gives Blades of Avernum's addresses and what differs.
The addresses come from static analysis.
The window behaviour comes from running a copy of the game on a 2880×1800 display at 175% scaling.

## Contents

1. Executable
2. DirectDraw
3. Windows
4. Dialogs
5. Cursors
6. Layout
7. Drawing
8. Preferences
9. Background play
10. AutoMap
11. Look
12. Containers
13. Gold

## 1. Executable

| Property | Value |
|---|---|
| SHA-256 | `3E5B556FEC292037461ADB6A47DD23B132CDFEF7AF1773587869DE08291F60C2` |
| Size | 8,183,296 bytes |
| Version | 1.0.1, from the version resource |
| Format | PE32, x86, GUI subsystem, image base `0x400000` |
| Built | 2004-06-17, linker 2.50 (Metrowerks CodeWarrior) |
| Relocations | present |
| Import table | `0xBC52F4`–`0xBC5544`, in the writable `.idata` section |

`src/common/games.zig` recognises the executable by its link time stamp, `0x40D0F522`, and its image size, `0x8AE000`.
It imports the same window and drawing functions as Avernum 3, and also `GetWindowWord`.

## 2. DirectDraw

As in Avernum 3, DirectDraw only switches the display mode.
All references to the `IDirectDraw` pointer (`0xC826E4`) are in `WinMain` (`0x40B330`).

| Address | Call |
|---|---|
| `0x40B509` | `DirectDrawCreate(NULL, &dd, NULL)`, through the thunk at `0x48DE1E` |
| `0x40B600` | `dd->SetCooperativeLevel(hwnd, DDSCL_NORMAL)` |
| `0x40B627` | `dd->SetDisplayMode(800, 600, bpp)` |
| `0x40BE1B` | `dd->RestoreDisplayMode()` |

`bpp` is the current desktop colour depth, returned by `0x40CF50`.
The byte at `0xC9FC63` says whether DirectDraw is available.
`WinMain` sets it to 0 when `LoadLibraryA("DDRAW.DLL")` or `DirectDrawCreate` fails, and then the game doesn't ask about the resolution and doesn't switch the display mode.
The question is dialog 810, a real `DialogBoxParamA` dialog that `0x448010` opens at `0x448031`.

## 3. Windows

| Window | Class | Style | Created at |
|---|---|---|---|
| Main | `Blades of Avernum` | `WS_POPUP \| WS_VISIBLE \| WS_BORDER` | `0x40B576` |
| 5 scrollbars | `scrollbar` | child of the main window | `0x40B7ED`–`0x40B93A` |
| Game dialogs | `Blades of Avernum` | `WS_POPUP \| WS_BORDER`, parent `NULL` | `0x41EF04`, `0x41F80E` |
| Dialog text input | `edit` | child of a dialog | `0x41FF49` |
| 2 list boxes | `listbox` | hidden child of the main window | `0x42AC49`, `0x42AD10` |

`WinMain` registers two classes with the window procedure `0x40BF00`, at `0x40B3D2` and `0x40B448`.
Both are named `Blades of Avernum`, so the second registration fails, and the dialogs are windows of the main window's class.
`ddraw.dll` takes the first window of the class to be the main window, and the windows after it to be dialogs.
The main window handle is stored at `0xC83914`.
Dialog window handles are stored in the array at `0xC826EC`, and the text input at `0xC82728`.
The list boxes belong to `0x42AA40`, which looks for scenarios.

## 4. Dialogs

`0x41F5C0` creates a dialog.
It instantiates the template with `CreateDialogParamA` at `0x41F6B6` and the dialog procedure `0x41F740`.
The dialog procedure creates the dialog's window at `0x41F80E` and sizes it with `MoveWindow` at `0x420024`.
`0x41ED70` also creates a dialog's window, at `0x41EF04`, and sizes it at `0x41F56B`.

## 5. Cursors

`0x40CB10` loads the cursor resources with `LoadCursorA`, and 120, the sword, into `0xC8266C`.
It sets cursor 120 through `0x40CC80`, called at `0x40CC6B`.

## 6. Layout

`0x42BA60` positions the main window and the scrollbars.

| `0xBACA64` | Main window | `0xBACA78` (x offset) | `0xBACA7C` (y offset) |
|---|---|---|---|
| 1 | covers the desktop | (desktop width − 800) / 2 | (desktop height − 600) / 2 |
| 0 | 800×600, centred, 20 px above centre | 11 | 11 |

`0xBACA64` is the setting "Blades of Avernum takes up full screen".
`WinMain` calls `0x42BA60` at `0x40B9A9`, and the preferences dialog (`0x41D670`) calls it at `0x41DAF5`.
`0x42BD10` moves the main window over the desktop, and `MoveWindow` at `0x42BB10` moves it to the 800×600 rectangle.

`0x473460` and `0x473520` add the offsets and the word at `0xC97B00` to a rectangle and to a point, and `0x4734D0` and `0x473570` subtract them.
`0xC97B00` is 0 except around the drawing of the title screen and the clicks on it, while the setting is off.
`0x4735A0` sets it to −12 at `0x42C46B`, `0x42CEAB`, `0x46D19E` and `0x46E322`, and back to 0 at `0x42CE31`, `0x42D06A`, `0x46D1CD` and `0x46E347`.
All of them but the last are skipped while the setting is on.

The interface is 780×579, and the title screen 800×600.
With the setting on, the interface starts at the top left corner of the 800×600 picture and leaves a black band 20 pixels wide on the right and 21 at the bottom, and the title screen fills the picture.
With the setting off, the interface starts 11 pixels from the left and top edges, and the title screen is drawn at (−1, −1).
The Avernum games add 10 and 5 to the offsets when the setting is on, and Blades of Avernum doesn't.

`ddraw.dll` makes the game take the branches for the setting being off in all these places, with 10 for the offsets and −10 for `0xC97B00`.
Whichever the setting is, the interface then leaves 10 pixels on the left, the right and the top and 11 at the bottom, and the title screen fills the picture.

## 7. Drawing

`0x42BE30` calls `GetDC` on the main window at `0x42BE92` and stores the device context at `0xC83910`.
The window procedure calls it through `0x40BE70`, at `0x40CA78`.

## 8. Preferences

The preferences are in `Data\BladesofAvernumData.dat` in the game folder.
`0x41D080` reads the file and `0x41D440` writes it.

## 9. Background play

The game's active byte is at `0xBACA38`.
The `WM_ACTIVATE` case of the window procedure sets it at `0x40C30A` and clears it at `0x40C347` when the main window is deactivated.
Its only readers are three timer cases of the window procedure: `0x40C492`, before `0x40AA40` is called, `0x40C4BB`, before `0x440890`, and `0x40C514`, before AutoCombat (`0x410030`).
`0x40B210` creates a sound buffer from a wave resource; it sets the buffer flags to `0xE2` at `0x40B253`, without `DSBCAPS_GLOBALFOCUS`.
`ddraw.dll` changes one byte in each of those two instructions, as it does in Avernum 3.

## 10. AutoMap

The AutoMap works as "The AutoMap" in `docs/avernum3/agent.md` describes for Avernum 3, and `ddraw.dll` draws the big AutoMap that Tab shows in the same way, with these addresses.

| Address | Meaning |
|---|---|
| `0xC9BC28` | The game mode, an i16: 10 outdoors, 20 in town and 30 in combat |
| `0xC85F98` | The party's age in turns, an i32 |
| `0xC979DC` | The inventory panel's surface |
| `0xC83910` | The device context of the main window |
| `0xC97ABC` | 1 while the panel shows the AutoMap, an i16 |
| `0xC4DAF8` | The record of drawn tiles, 512 bytes |
| `0xBB7B70` | The byte that makes the next showing of the AutoMap redraw all of it |
| `0xBB7BB4` | Two bytes of flags |
| `0x4768E0` | `(mode)` draws the AutoMap |
| `0x438C60` | Copies between surfaces; it starts with the same bytes as Avernum 3's `0x437130` |

The AutoMap button sets the panel's flag at `0x401E95` and then calls `0x4768E0(10)`.
Blades of Avernum draws the party's markers in combat too, unlike Avernum 1, 2 and 3 (from `0x477F43`).

Blades of Avernum draws the AutoMap's tiles with `0x43AB10`, which writes 24-bit pixels into the panel itself rather than through its bitmap.
A surface starts with a pointer to a table of pointers to its rows of pixels, and holds its width at +0x14 and its height at +0x18; `0x4190F0(surface, x, y)` returns the address of a pixel.
`ddraw.dll` gives its copy of the panel's surface a table of its own, for a bitmap of the panel's depth.

The frame of the game's dialogs, which `ddraw.dll` draws round the big AutoMap, is in `Data\Game Graphics\G842.bmp` and `Data\Game Graphics\G840.bmp`.

## 11. Look

Look takes clicks as section 16 of `docs/avernum3/window.md` describes for Avernum 3, and `ddraw.dll` changes it in the same way, with these addresses.

| Address | Meaning |
|---|---|
| `0xC97BB4` | The screen, an i16: 1 while Look waits for a target |
| `0xC92420` | The targets, 50 x, y pairs |
| `0xC97C2E` | The tile in the middle of the view, x and y; the view always draws 12 tiles from it |
| `0xBE4688`, `0xBDEE18` | The terrain outdoors and in town, an i16 for each tile |
| `0x4314C0` | `(rect, tile)` gives the rectangle that a tile is drawn in |
| `0x449FB0` | `(x, y)` returns a tile's sight value |
| `0x44F490` | `(tile)` returns the number of the creature on a tile |
| `0x4024DB` | The click handler's test of whether the click is in the view, with `0x4735B0` |
| `0x40281F` | Its test of whether the click is on a target, with `0x4735B0` |
| `0x402866`, `0x40287A` | Its tests of whether the target is within reach, with `0x449C00` and `0x452DC0` |

## 12. Containers

Containers work as section 17 of `docs/avernum3/window.md` describes for Avernum 3, and `ddraw.dll` lets the party put items into them in the same way, with these addresses.
The routine that picks Look's targets (`0x46B7C0`) cut a terrain's number to a byte at `0x46B9C9`, so the game didn't offer the containers numbered from 256, such as pots (261), sarcophagi (262 and 263) and a pile of sacks (264), and they couldn't be opened.
`gdi.c` makes it use the whole number.
Some other terrains from 256, such as a brazier (266), were offered in error because the byte was a door's number, and no longer are.
A tile with a script, a search event, a crate or a barrel is offered whatever its terrain.

| Address | Meaning |
|---|---|
| `0xBDE4B8` | The town's items, 300 records of 8 bytes |
| `0x445F50`, `0x446120` | Place an item, and delete one from a full list |
| `0x449290` | `(record, terrain)` fills in a terrain's record, with its name at the start, the special property at +106, 40 for a container, 39 for a sign and 41 for a table, and the height of items on it at +68 |
| `0xBE0E18`, `0xBF7C18` | The town's floors, a byte for each tile, and the floors' records, 66 bytes each, with the name at the start |
| `0x422AD0`, `0x422B60` | `(x, y)` tell whether a crate or a barrel stands on a tile |
| `0x450740` | `(member)` tells whether a party member is there and alive |
| `0xC30914`, `0xC3063A` | The first member's tile and name, with the others' `0x3E8` apart |
| `0x44A2A0` | `(from, to, light, walk)` tells whether the way between two tiles is clear |
| `0xC13A18` | The town's movement mask |
| `0x446990` | `(member, at, tile)` opens the item window; the jump for an empty container is at `0x446F68` |
| `0xBDA7C8` | The items that the window shows, an i16 for each, ended by `0x136` |
| `0xC56A78`, `0xC97B40` | The rectangles of the window's cells, and how far it is scrolled |
| `0x42E730` | Draws the view and the window |
| `0xC97C2A` | The tile that the window's items were looked for from |
| `0xC63D90`, `0xC9BC38` | The item on the pointer, and whose it is |
| `0x40239E` | The click handler's drop in the view, with `0x445AB0` |
| `0x401D6E` | Its call for a click with the item window open, to `0x402A20` |
| `0x448EF0` | `(1)` returns the item on the pointer to where it is from |
| `0x441090` | `(member, slot, item, 0)` opens the dialog with an item's description |
| `0x449204` | The question of how many of a stack to pick up, for a click with Control, with `0x447EC0` |
| `0x401C12` | The click handler's call for a click in the inventory, to `0x403F60` |
| `0x466E50` | `(member, points)` takes action points in combat |
| `0x449090` | `(-1, number, 10, 0)` puts one of the town's items on the pointer |
| `0x4423D0` | `(item, name, identified)` writes an item's name |

Here a click on an item in the window gave it to the active member at once, with `0x443950(member, item, 1, 0)` at `0x40370E`, and nothing called `0x449090` for an item from the window.
The rest of what the other games do is still in place: `0x448EF0` puts such an item back, the portraits and the inventory take it, and the letter keys click with Control.
`ddraw.dll` replaces the call at `0x40370E`, so that a click puts the item on the pointer and only a click with Control gives it to the active member.

## 13. Gold

The party's gold is an i16 at `0xC85F9C`, and the game limits it to 30,000.

For a sum of 30,000 or more, the routine that adds a gain (`0x444FB0(amount, print)`) set the gold to 30,000 and then added the gain all the same, so 29,000 and a gain of 5,000 came to −30,536.
`ddraw.dll` changes the end of the routine (`0x444FCC`) to stop at 30,000.

A sale adds its price in 16 bits (`0x4047E5`) before `0x42B510(low, high, value)` limits it, so a sum above 32,767 left the party with 0.
`ddraw.dll` replaces that call, at `0x4047FA`, as section 18 of `docs/avernum3/window.md` describes for Avernum 3.
