# Avernum 3 display code

Analysis of `Avernum 3.exe` from the GOG install.
The addresses come from static analysis.
The window behaviour and the tool results come from running a copy of the game on a 2880×1800 display at 175% scaling.

## Executable

| Property | Value |
|---|---|
| SHA-256 | `DB72579442B2E439CA4ABD028404DF6EE356C6E9BD08F54F5191547AA7564B3F` |
| Size | 8,370,176 bytes |
| Format | PE32, x86, GUI subsystem, image base `0x400000` |
| Built | 2002-09-19, linker 2.50 (Metrowerks CodeWarrior) |
| Relocations | present |
| Import table | `0xBEE2E4`–`0xBEE520`, in the writable `.idata` section |

Imports are called through the import table (`call [iat]`, or a `jmp [iat]` thunk for `DirectDrawCreate`).

## DirectDraw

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

## Windows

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

## Layout

`0x42C320` positions the main window and the scrollbars.

| `0x4B42A4` | Main window | `0x4B42B8` (x offset) | `0x4B42BC` (y offset) |
|---|---|---|---|
| 1 | covers the desktop | (desktop width − 800) / 2 + 10 | (desktop height − 600) / 2 + 5 |
| 0 | 800×600, centred, 20 px above centre | 11 | 11 |

`WinMain` calls `0x42C320` at `0x408453`, after it has read the preferences and before it shows the main window.
The preferences dialog calls it at `0x41EBE6`.
`0x4A6420` adds the offsets to a rectangle.
`0x4A6530` subtracts the offsets from a mouse position.

## Drawing

The game draws with GDI only.
`0x42C74D` calls `GetDC` on the main window once and stores the device context at `0xC5C97C`.
The game doesn't release it.
263 instructions in 43 functions reference `0xC5C97C`.
`0x437130` is the blit function (source bitmap, source rectangle, destination, destination rectangle, transparency, target).
The target argument is 0 for a bitmap, 1 for the main window and 2 for a device context passed by the caller.
`0x42C7D0` sets `HALFTONE` stretch mode on the main device context.
Dialogs get their device contexts at `0x4230E0`, `0x423283` and `0x423469`.
`GetCursorPos` is called at `0x40903C` and `0x469122`, both followed by `ScreenToClient` on the main window.

## Preferences

`Data\Avernum3.dat` holds 15 little-endian 16-bit values.
`0x41E290` reads it and `0x41E540` writes it.

| Index | Address | Meaning |
|---|---|---|
| 9 | `0x4B42A4` | "Avernum takes up full screen" (1 = covers the desktop, 0 = 800×600 window) |
| 10, 11 | `0x4B4288`, `0x4B428C` | registration |
| 12 | `0xC8AE76` | resolution switch (0 = ask, 1 = always, 2 = never) |

The other indices were not identified.

## Cutscenes

The intro cutscene (`0x469D00` onwards) runs inside the `WM_LBUTTONDOWN` handler.
It waits with `GetTickCount` loops and doesn't handle messages.
`0x438B00` polls for a click or key with `PeekMessageA` on the mouse and key ranges.
`0x468519` validates the client area of the main window, so that a paint message doesn't stay pending.
After a click during the cutscene, Windows replaces the window with a "Not Responding" copy.
The unmodified game does this too.

## Background pattern

`0x42D378` creates a pattern brush for the wood background.
The pattern is aligned to the client area, not to the layout offsets, so the background differs between the two values of `0x4B42A4`.

## Windows display scaling

The game is not DPI-aware.
At 175% scaling, Windows stretches the 800×600 window to 1400×1050 with smoothing.
In a DPI-aware process the main window draws the same pixels: the party creation screen is identical to the unmodified game's with "Avernum takes up full screen" off.
The Settings dialog is 443×425 in a DPI-aware process and 444×424 otherwise.

## Existing tools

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
