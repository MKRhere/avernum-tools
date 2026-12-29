# Avernum 2's window

This document describes the display code of `Avernum 2.exe` from the GOG install, which `ddraw.dll`'s window code for the games that draw with GDI (`src/windowing/gdi.c`) works with.
Avernum 2 runs on Avernum 3's engine, and its display code works as `docs/avernum3/window.md` describes; this document gives Avernum 2's addresses and what differs.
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
8. Background play
9. AutoMap
10. Look
11. Containers
12. Gold

## 1. Executable

| Property | Value |
|---|---|
| SHA-256 | `39F5E501C400C7C8BEFB22F3298101E8E00737D82FA3605B0A7F7C26A0CD6C56` |
| Size | 3,083,264 bytes |
| Version | 1.0.1, from the version resource |
| Format | PE32, x86, GUI subsystem, image base `0x400000` |
| Built | 2007-02-15, linker 2.50 (Metrowerks CodeWarrior) |
| Import table | `0x6E62E8`–`0x6E6528` |

`src/common/games.zig` recognises the executable by its link time stamp, `0x45D45382`, and its image size, `0x374000`.
It imports the same window and drawing functions as Avernum 3.

## 2. DirectDraw

As in Avernum 3, DirectDraw only switches the display mode.
All references to the `IDirectDraw` pointer (`0x7435B0`) are in `WinMain` (`0x40B770`).

| Address | Call |
|---|---|
| `0x40B91E` | `DirectDrawCreate(NULL, &dd, NULL)`, through the thunk at `0x48508E` |
| `0x40BA09` | `dd->SetCooperativeLevel(hwnd, DDSCL_NORMAL)` |
| `0x40BA30` | `dd->SetDisplayMode(800, 600, bpp)` |
| `0x40C1EC` | `dd->RestoreDisplayMode()` |

`bpp` is the current desktop colour depth, returned by `0x40D350`.
When `DirectDrawCreate` fails, the game sets the byte at `0x765C48` to 0, doesn't ask about the resolution and doesn't switch the display mode.

## 3. Windows

| Window | Class | Style | Created at |
|---|---|---|---|
| Main | `Avernum 2` | `WS_POPUP \| WS_VISIBLE \| WS_BORDER` | `0x40B98B` |
| 5 scrollbars | `scrollbar` | child of the main window | `0x40BBBF`–`0x40BD0C` |
| Game dialogs | `Avernum 2 Dialogs` | `WS_POPUP \| WS_BORDER`, parent `NULL` | `0x4208BA`, `0x42116E` |
| Dialog text input | `edit` | child of a dialog | `0x421889` |

The windows have `WS_BORDER`, as in Avernum 3.
The window procedure for both classes is `0x40C2C0`.
The main window handle is stored at `0x74390C`.
Dialog window handles are stored in the array at `0x7435B8`, and the text input at `0x7435F4`.
`0x444730` opens a real `DialogBoxParamA` dialog, at `0x444751`.

## 4. Dialogs

`0x420F20` creates a dialog.
It instantiates the template with `CreateDialogParamA` at `0x421016` and the dialog procedure `0x4210A0`.
The dialog procedure creates the dialog's window at `0x42116E` and sizes it with `MoveWindow` at `0x421964`.
`0x420730` also creates a dialog's window, at `0x4208BA`, and sizes it at `0x420EC9`.

## 5. Cursors

`0x40CF20` loads the cursor resources with `LoadCursorA`, and 120, the sword, into `0x743538`.
It sets cursor 120 through `0x40D090`, called at `0x40D07B`.

## 6. Layout

`0x401000` positions the main window and the scrollbars.

| `0x48E470` | Main window | `0x48E484` (x offset) | `0x48E488` (y offset) |
|---|---|---|---|
| 1 | covers the desktop | (desktop width − 800) / 2 + 10 | (desktop height − 600) / 2 + 5 |
| 0 | 800×600, centred, 20 px above centre | 11 | 11 |

`0x48E470` is the setting "Avernum takes up full screen".
`WinMain` calls `0x401000` at `0x40BD7B`, and the preferences dialog calls it at `0x41F714`.
`0x4012B0` moves the main window over the desktop, and `MoveWindow` at `0x4010B0` moves it to the 800×600 rectangle.

The interface is 780×579, so neither pair of offsets centres it in the 800×600 picture.
`ddraw.dll` changes the 11 at `0x4010BF` and the 5 at `0x401106` to 10, which makes the offsets (10, 10) whichever the setting is.
That leaves 10 pixels on the left, the right and the top, and 11 at the bottom.
The title screen is drawn 10 pixels above and to the left of the offsets, so it then fills the picture; with the setting on, the unchanged game leaves a strip 5 pixels high below it.

## 7. Drawing

`0x4013D0`, called once from `WinMain` at `0x40C257`, calls `GetDC` on the main window at `0x401429` and stores the device context at `0x743908`.
`0x423800` draws to the window it is passed, and uses that device context when the window is the main window.

## 8. Background play

The game's active byte is at `0x766495`.
The `WM_ACTIVATE` case of the window procedure sets it at `0x40C739` and clears it at `0x40C774` when the main window is deactivated.
Its only readers are two timer cases of the window procedure: `0x40C8CB`, before `0x406480` is called, and `0x40C918`, before AutoCombat (`0x410070`).
`0x40B650` creates a sound buffer from a wave resource; it sets the buffer flags to `0xE2` at `0x40B693`, without `DSBCAPS_GLOBALFOCUS`.
`ddraw.dll` changes one byte in each of those two instructions, as it does in Avernum 3.

## 9. AutoMap

The AutoMap works as "The AutoMap" in `docs/avernum3/agent.md` describes for Avernum 3, and `ddraw.dll` draws the big AutoMap that Tab shows in the same way, with these addresses.

| Address | Meaning |
|---|---|
| `0x757C94` | The game mode, an i16: 10 outdoors, 20 in town and 30 in combat |
| `0x7233F8` | The party's age in turns, an i32, at the start of the party's record |
| `0x749C24` | The inventory panel's surface |
| `0x743908` | The device context of the main window |
| `0x749CF8` | 1 while the panel shows the AutoMap, an i16 |
| `0x720C60` | The record of drawn tiles, 512 bytes |
| `0x49CE48` | The byte that makes the next showing of the AutoMap redraw all of it |
| `0x49CE8C` | Two bytes of flags |
| `0x46CB80` | `(mode)` draws the AutoMap |
| `0x4812D0` | Copies between surfaces; it starts with the same bytes as Avernum 3's `0x437130` |

The AutoMap button sets the panel's flag at `0x42B6F5` and then calls `0x46CB80(10)`.
In combat outdoors, `0x46CB80` sets the game mode to 10 while it draws, and back to 30 at `0x46E5A1`.
The frame of the game's dialogs, which `ddraw.dll` draws round the big AutoMap, is in `Data\G842.bmp` and `Data\G840.bmp`.

As in Avernum 1, the game leaves the party's markers out in combat, with the jump at `0x46E699`, which `ddraw.dll` takes out.

As in Avernum 1, the game's small AutoMap loses the party's markers whenever the main window is repainted.
`0x467C40` draws the panel's tabs, and while the panel shows the AutoMap it copies the panel to the window at `0x467E5F`, over the markers, which `0x46CB80` draws on the window only.
`ddraw.dll` points that call at a function of its own, which makes the copy and then calls `0x46CB80(5)`, as Avernum 3's `0x4A4390` does.

## 10. Look

Look takes clicks as section 16 of `docs/avernum3/window.md` describes for Avernum 3, and `ddraw.dll` changes it in the same way, with these addresses.

| Address | Meaning |
|---|---|
| `0x749DAA` | The screen, an i16: 1 while Look waits for a target |
| `0x744990` | The targets, 50 x, y pairs |
| `0x749E26` | The tile in the middle of the view, x and y |
| `0x48E4CC` | 0 for the smaller view, an i16; the view draws as far as in Avernum 3 |
| `0x6FC960`, `0x6F8270` | The terrain outdoors and in town, a byte for each tile |
| `0x405C50` | `(rect, tile)` gives the rectangle that a tile is drawn in |
| `0x445F10` | `(x, y)` returns a tile's sight value |
| `0x44A220` | `(tile)` returns the number of the creature on a tile |
| `0x42BC6B` | The click handler's test of whether the click is in the view, with `0x4698B0` |
| `0x42BF82` | Its test of whether the click is on a target, with `0x4698B0` |
| `0x42BFC9`, `0x42BFDD` | Its tests of whether the target is within reach, with `0x445B60` and `0x44C450` |

## 11. Containers

Containers work as section 17 of `docs/avernum3/window.md` describes for Avernum 3, and `ddraw.dll` lets the party put items into them in the same way, with these addresses.

| Address | Meaning |
|---|---|
| `0x6F7BB8` | The town's items, 215 records of 8 bytes |
| `0x442590`, `0x442720` | Place an item, and delete one from a full list |
| `0x4455D0` | `(record, terrain)` fills in a terrain's record, with the special property at +74, 11 for a container and 32 for a table, and the height of items on it at +56 |
| `[0x748010] + 0x9A60`, `0x74987C` | The terrains' names, 20 bytes each, and those of the town's own terrains, from 240 |
| `0x6F9270`, `[0x748010] + 0xAE60` | The town's floors, a byte for each tile, and the floors' names, 20 bytes each |
| `0x424940`, `0x4249D0` | `(x, y)` tell whether a crate or a barrel stands on a tile |
| `0x44AA30` | `(member)` tells whether a party member is there and alive |
| `0x70C6D8`, `0x70C442` | The first member's tile and name, with the others' `0x2BC` apart |
| `0x4461E0` | `(from, to, light, walk)` tells whether the way between two tiles is clear |
| `0x700990` | The town's movement mask |
| `0x442FF0` | `(member, at, tile)` opens the item window; the jump for an empty container is at `0x4435A5` |
| `0x765B6E` | The items that the window shows, a byte for each, ended by `0xFA` |
| `0x7321C0`, `0x749D72` | The rectangles of the window's cells, and how far it is scrolled |
| `0x4035D0` | Draws the view and the window |
| `0x749E24` | The tile that the window's items were looked for from |
| `0x48E5D0`, `0x765AF2` | The item on the pointer, and whose it is |
| `0x42BB31` | The click handler's drop in the view, with `0x4422D0` |
| `0x42B5A3` | Its call for a click with the item window open, to `0x42C2F0` |
| `0x4451F0` | `(1)` returns the item on the pointer to where it is from |
| `0x4374E0` | `(member, slot, item, 0)` opens the dialog with an item's description |
| `0x44551D` | The question of how many of a stack to pick up, with `0x4445E0`; the game asks it with or without Control |
| `0x42B44D` | The click handler's call for a click in the inventory, to `0x42D8E0` |
| `0x4634F0` | `(member, points)` takes action points in combat |
| `0x4389A0` | `(type, name, identified)` writes an item's name |

## 12. Gold

The gold works as section 18 of `docs/avernum3/window.md` describes for Avernum 3, with the same limit of 15,000, and `ddraw.dll` raises it to 30,000 in the same way, with these addresses.

| Address | Meaning |
|---|---|
| `0x7233FC` | The party's gold, an i16 |
| `0x42A550` | `(low, high, value)` returns the value within the limits |
| `0x441740` | `(amount, print)` adds a gain, with the limit at `0x441769` and the call at `0x441770` |
| `0x42E0F8` | The limit for a sale, with the call at `0x42E0FF` |
| `0x46E9FD` | Adds the gold that comes with an item, without a limit |
| `0x41F9CB` | The limit in a dialog that sets the gold |

One event adds 500 (`0x41DAE8`) without a limit, which is too little to reach 32,767.
