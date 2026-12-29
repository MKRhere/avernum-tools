# Avernum 1's window

This document describes the display code of `Avernum.exe` from the GOG install, which `ddraw.dll`'s window code for the games that draw with GDI (`src/windowing/gdi.c`) works with.
Avernum 1 runs on Avernum 3's engine, and its display code works as `docs/avernum3/window.md` describes; this document gives Avernum 1's addresses and what differs.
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
| SHA-256 | `568460F4C10EC8B82D1A9C2BDCD0E14C58E95DF84C199696F3596DD1A4B6F557` |
| Size | 9,969,152 bytes |
| Version | 1.0.3, from the version resource |
| Format | PE32, x86, GUI subsystem, image base `0x400000` |
| Built | 2007-02-15, linker 2.50 (Metrowerks CodeWarrior) |
| Relocations | present |
| Import table | `0xD782F0`–`0xD78538`, in the writable `.idata` section |

`src/common/games.zig` recognises the executable by its link time stamp, `0x45D451C2`, and its image size, `0x9F5000`.
It imports the same window and drawing functions as Avernum 3, and also `SetDIBitsToDevice`, `CreateDIBitmap` and `CreateCompatibleBitmap`.

## 2. DirectDraw

As in Avernum 3, DirectDraw only switches the display mode.
All six references to the `IDirectDraw` pointer (`0xDC1940`) are in `WinMain` (`0x4097A0`).

| Address | Call |
|---|---|
| `0x40994E` | `DirectDrawCreate(NULL, &dd, NULL)`, through the thunk at `0x4728CE` |
| `0x409A39` | `dd->SetCooperativeLevel(hwnd, DDSCL_NORMAL)` |
| `0x409A60` | `dd->SetDisplayMode(800, 600, bpp)` |
| `0x40A21C` | `dd->RestoreDisplayMode()` |

`bpp` is the current desktop colour depth, returned by `0x40B380`.
When `DirectDrawCreate` fails, the game doesn't ask about the resolution and doesn't switch the display mode.

## 3. Windows

| Window | Class | Style | Created at |
|---|---|---|---|
| Main | `Avernum` | `WS_POPUP \| WS_VISIBLE \| WS_DLGFRAME` | `0x4099BB` |
| 5 scrollbars | `scrollbar` | child of the main window | `0x409BEF`–`0x409D3C` |
| Game dialogs | `Avernum Dialogs` | `WS_POPUP \| WS_DLGFRAME`, parent `NULL` | `0x41C0BA`, `0x41C96E` |
| Dialog text input | `edit` | child of a dialog | `0x41D089` |

Avernum 3's windows have `WS_BORDER` where Avernum 1's have `WS_DLGFRAME`.
The window procedure for both classes is `0x40A2F0`.
The main window handle is stored at `0xDC1C74`.
Dialog window handles are stored in the array at `0xDC1948`, and the text input at `0xDC1984`.
The File Menu that Escape opens is drawn on the main window, not in a dialog.
Dialog 810 (the resolution prompt) is a real `DialogBoxParamA` dialog, opened at `0x437B61`.

## 4. Dialogs

`0x41C720` creates a dialog.
It instantiates the template with `CreateDialogParamA` at `0x41C816` and the dialog procedure `0x41C8A0`.
The dialog procedure creates the dialog's window at `0x41C96E` and sizes it with `MoveWindow` at `0x41D164`.
`0x41BF30` also creates a dialog's window, at `0x41C0BA`, and sizes it at `0x41C6C9`.
`0x41F000` centres a dialog on the desktop.

At 96 DPI, Windows draws a `WS_DLGFRAME` frame 3 pixels wide, so a dialog's client area is 6 pixels narrower and 6 pixels lower than its window.
With Avernum 3's `WS_BORDER` the difference is 2 pixels.
`ddraw.dll` draws the frame at the game's scale, as Windows' classic look draws it: on the top and left sides a line in the 3D light colour, then one in the highlight colour, and on the bottom and right a line in the dark shadow colour, then one in the shadow colour, with a line in the face colour inside both.

## 5. Cursors

`0x40AFC0` loads the cursor resources with `LoadCursorA`: 89 to 97 into the table at `0xDCC8FC`, 120 into `0xDC18C8`, and others into variables and tables of their own.
It sets cursor 120, the sword, through `0x40B0C0`, called at `0x40B0AB`.

## 6. Layout

`0x4259C0` positions the main window and the scrollbars.

| `0x47BFB8` | Main window | `0x47BFCC` (x offset) | `0x47BFD0` (y offset) |
|---|---|---|---|
| 1 | covers the desktop | (desktop width − 800) / 2 + 10 | (desktop height − 600) / 2 + 5 |
| 0 | 800×600, centred, 20 px above centre | 11 | 11 |

`0x47BFB8` is the setting "Avernum takes up full screen".
`WinMain` calls `0x4259C0` at `0x409DAB`, and the preferences dialog calls it at `0x41B08C`.
`0x425C70` moves the main window over the desktop, and `MoveWindow` at `0x425A70` moves it to the 800×600 rectangle.

The interface is 780×579, so neither pair of offsets centres it in the 800×600 picture.
`ddraw.dll` changes the 11 at `0x425A7F` and the 5 at `0x425AC3` to 10, which makes the offsets (10, 10) whichever the setting is.
That leaves 10 pixels on the left, the right and the top, and 11 at the bottom.
The title screen is drawn 10 pixels above and to the left of the offsets, so it then fills the picture.

## 7. Drawing

The game calls `GetDC` on the main window once, at `0x425DE9`, and stores the device context at `0xDC1C70`.
`SetDIBitsToDevice` (`0x46F3C9`) draws a graphic into a memory device context of the game's own, and `CreateDIBitmap` (`0x46F882`) creates a bitmap from one; neither draws to a window.

## 8. Background play

The game's active byte is at `0xDE98E1`.
The `WM_ACTIVATE` case of the window procedure sets it at `0x40A76C` and clears it at `0x40A7A9` when the main window is deactivated.
Its only readers are two timer cases of the window procedure: `0x40A91A`, before `0x42ABF0` is called, and `0x40A967`, before AutoCombat (`0x40DDF0`).
`0x409680` creates a sound buffer from a wave resource; it sets the buffer flags to `0xE2` at `0x4096C3`, without `DSBCAPS_GLOBALFOCUS`.
`ddraw.dll` changes one byte in each of those two instructions, as it does in Avernum 3.

## 9. AutoMap

The AutoMap works as "The AutoMap" in `docs/avernum3/agent.md` describes for Avernum 3, and `ddraw.dll` draws the big AutoMap that Tab shows in the same way, with these addresses.

| Address | Meaning |
|---|---|
| `0xDDB0E2` | The game mode, an i16: 10 outdoors, 20 in town and 30 in combat |
| `0xDC1F84` | The party's age in turns, an i32, at the start of the party's record |
| `0xDCCB30` | The inventory panel's bitmap |
| `0xDC1C70` | The device context of the main window |
| `0xDCD110` | 1 while the panel shows the AutoMap, an i16 |
| `0xDA7ED8` | The record of drawn tiles, 512 bytes |
| `0x488178` | The byte that makes the next showing of the AutoMap redraw all of it |
| `0x4881BC` | Two bytes of flags |
| `0x461F60` | `(mode)` draws the AutoMap |
| `0x46F8F0` | Copies between bitmaps, with the arguments of Avernum 3's `0x437130` |

Avernum 1 keeps the panel as a bitmap, where Avernum 3 has a surface.
Its copy routine selects bitmaps into the device contexts at `0xDC7A74` and `0xDC7A78`.
The AutoMap button sets the panel's flag at `0x401EC5` and then calls `0x461F60(10)`.
In combat outdoors, `0x461F60` sets the game mode to 10 while it draws, and back to 30 at `0x46389B`.
The frame of the game's dialogs, which `ddraw.dll` draws round the big AutoMap, is in `Data\G842.bmp` and `Data\G840.bmp`.

`0x461F60` draws the party's markers at its end (from `0x463971`), and draws them on the window only, not into the panel.
In combat the jump at `0x463993` goes past them, though the loop after it handles combat: a fight in town marks each member's tile, and a fight outdoors (`0x41FE60`) the party's outdoor position, at `0xDC3508`.
`ddraw.dll` takes out that jump.
When the main window is repainted, its window procedure calls `0x40A270`, which calls `0x426FC0`, which calls `0x45D2E0(0)` at `0x427159`.
`0x45D2E0` draws the panel's tabs, and while the panel shows the AutoMap it copies the panel to the window at `0x45D501`, over the markers.
Nothing draws them again until the party moves.
The Automap button itself leads to such a repaint, because `0x45D0F0` moves and redraws the inventory panel's scrollbar, so the small AutoMap shows no markers from when it is opened until the party's first step.
After a step, `0x407920` draws the AutoMap with `0x461F60(5)` at `0x408113`, and the markers stay until the next repaint, such as the one when a dialog over the window closes, or when another program calls `PrintWindow` on the window.
Avernum 3's `0x4A4390` draws the AutoMap again after the same copy, at `0x4A45B9`.
`ddraw.dll` points the call at `0x45D501` at a function of its own, which makes the copy and then calls `0x461F60(5)`.
Mode 5 draws the tiles not drawn yet, copies the AutoMap to the window and draws the markers.

## 10. Look

Look takes clicks as section 16 of `docs/avernum3/window.md` describes for Avernum 3, and `ddraw.dll` changes it in the same way, with these addresses.

| Address | Meaning |
|---|---|
| `0xDCD1F4` | The screen, an i16: 1 while Look waits for a target |
| `0xDC79DC` | The targets, 50 x, y pairs |
| `0xDCD276` | The tile in the middle of the view, x and y |
| `0x47C014` | 0 for the smaller view, an i16; the view draws 6 tiles from its middle outdoors and 7 in town and combat, or with the larger view 10 and 9 |
| `0xD8D780`, `0xD89090` | The terrain outdoors and in town, a byte for each tile |
| `0x42A3C0` | `(rect, tile)` gives the rectangle that a tile is drawn in |
| `0x439210` | `(x, y)` returns a tile's sight value |
| `0x43D3D0` | `(tile)` returns the number of the creature on a tile |
| `0x40243B` | The click handler's test of whether the click is in the view, with `0x45F040` |
| `0x402732` | Its test of whether the click is on a target, with `0x45F040` |
| `0x402779`, `0x40278D` | Its tests of whether the target is within reach, with `0x438E60` and `0x43F6C0` |

## 11. Containers

Containers work as section 17 of `docs/avernum3/window.md` describes for Avernum 3, and `ddraw.dll` lets the party put items into them in the same way, with these addresses.
Avernum 1's inventory takes a right click as a left one, and only its ? buttons open an item's description, so `gdi.c` finds the item under a right click there and opens the description itself.

| Address | Meaning |
|---|---|
| `0xDCCC04` | The town's items, 215 records of 6 bytes |
| `0x435C20`, `0x435D80` | Place an item, and delete one from a full list |
| `0x4388D0` | `(record, terrain)` fills in a terrain's record, with the special property at +74, 11 for a container and 32 for a table, and the height of items on it at +56 |
| `[0xDCAF14] + 0x9A60`, `0xDCC788` | The terrains' names, 20 bytes each, and those of the town's own terrains, from 240 |
| `0xD8A090`, `[0xDCAF14] + 0xAE60` | The town's floors, a byte for each tile, and the floors' names, 20 bytes each |
| `0x41FF80`, `0x420010` | `(x, y)` tell whether a crate or a barrel stands on a tile |
| `0x43DCE0` | `(member)` tells whether a party member is there and alive |
| `0xD95710`, `0xD954BA` | The first member's tile and name, with the others' `0x27C` apart |
| `0x439440` | `(from, to, light, walk)` tells whether the way between two tiles is clear |
| `0xD917B0` | The town's movement mask |
| `0x436600` | `(member, at, tile)` opens the item window; the jump for an empty container is at `0x436964` |
| `0xDE8FC2` | The items that the window shows, a byte for each, ended by `0xFA` |
| `0xDB2530`, `0xDCD18A` | The rectangles of the window's cells, and how far it is scrolled |
| `0x427E70` | Draws the view and the window |
| `0xDCD274` | The tile that the window's items were looked for from |
| `0x47C118`, `0xDE8F40` | The item on the pointer, and whose it is |
| `0x402302` | The click handler's drop in the view, with `0x435A00` |
| `0x401D6C` | Its call for a click with the item window open, to `0x402950` |
| `0x438580` | `(1)` returns the item on the pointer to where it is from |
| `0x432DB0` | `(member, slot, item, 0)` opens the dialog with an item's description |
| `0xDB8A00` | The rectangles of the inventory's 13 slots for worn items |
| `0xD92CE8` | The rectangles of the pack's 6 rows, 6 for each: the whole row, the item, the ? button and the button to use it, and two more |
| `0xDC167C` | The pack's scroll bar, whose position is the first item shown |
| `0xDCD284` | The active member, an i16 |
| `0xD955EC` | The first member's items, 6 bytes each, the 13 worn ones first, with the other members' `0x27C` apart |
| `0x438826` | The question of how many of a stack to pick up, with `0x4379F0`; the game asks it with or without Control |
| `0x401C1A` | The click handler's call for a click in the inventory, to `0x403F00` |
| `0x452E60` | `(member, points)` takes action points in combat |
| `0x433D00` | `(type, name, identified)` writes an item's name |

## 12. Gold

The gold works as section 18 of `docs/avernum3/window.md` describes for Avernum 3, except that the game's limit is 9,000, and `ddraw.dll` raises it to 30,000 in the same way, with these addresses.

| Address | Meaning |
|---|---|
| `0xDC1F88` | The party's gold, an i16 |
| `0x425710` | `(low, high, value)` returns the value within the limits |
| `0x435040` | `(amount, print)` adds a gain, with the limit at `0x435067` and the call at `0x43506E` |
| `0x404672` | The limit for a sale, with the call at `0x404679` |
| `0x463BFD` | Adds the gold that comes with an item, without a limit |
| `0x41B33B` | The limit in a dialog that sets the gold |

Two events add 200 (`0x44C25E`) and 500 (`0x455042`) without a limit, which is too little to reach 32,767.
