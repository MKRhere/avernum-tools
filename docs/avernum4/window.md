# Avernum 4's window

This document describes the display and input code of `Avernum 4.exe` from the GOG install, which `ddraw.dll`'s window code for the games that draw with DirectDraw (`src/windowing/directdraw.zig`) works with.
Avernum 4 runs on the same engine as Avernum 5, and its display and input work as `docs/avernum5/window.md` describes; this document gives Avernum 4's addresses, what differs, and why the GOG release crashes at startup.
The addresses come from static analysis.
The window behaviour comes from running a copy of the game on a 2880×1800 display at 175% scaling.

## Contents

1. Executable
2. DirectDraw
3. The crash
4. The window
5. Input
6. Running in the background
7. Inventory

## 1. Executable

| Property | Value |
|---|---|
| SHA-256 | `9A13655D05885EB5875239CC8D5E614018CD12A2E05C8653D378F00BA91DFF71` |
| Size | 5,722,624 bytes |
| Version | 1.0.1, from the title screen; the executable has no version resource |
| Format | PE32, x86, GUI subsystem, image base `0x400000` |
| Built | 2006-03-13, linker 2.50 (Metrowerks CodeWarrior), ANSI Windows API |
| Window | class `WINXCLASS`, title `Avernum 4` |
| Graphics | `DDRAW.dll!DirectDrawCreate` |
| Input | `DINPUT.dll!DirectInputCreateA` |
| Sound | `DSOUND.dll` ordinal 1, `DirectSoundCreate` |

`src/common/games.zig` recognises the executable by its link time stamp, `0x441583C1`, and its image size, `0x11FE000`.
The engine is shared with Geneforge, and some of the game's error messages still name Geneforge.

## 2. DirectDraw

`0x414D20` sets up DirectDraw as Avernum 5 does.

| Address | Call |
|---|---|
| `0x414D30` | `DirectDrawCreate(NULL, &dd, NULL)`, through the thunk at `0x46D450`, stored at `0x15B31A8` |
| `0x414D71` | `dd->SetCooperativeLevel(hwnd, 0x53)`, exclusive fullscreen |
| `0x414DAC` | `dd->SetDisplayMode([0x95636C], [0x956368], 16)` |
| `0x414E2E` | `dd->CreateSurface` of the primary, stored at `0x15B44FC` |
| `0x414E6F` | `primary->GetPixelFormat` |

If the primary isn't 15- or 16-bit, the game shows "Geneforge requires the monitor to be set to High Color (16 bit)" and carries on.
`[0x956370]` is 1 for RGB565 and 0 for RGB555.
`0x40D240` then creates the buffer that each frame is drawn into, `[0x15F2254]`, at the screen's size and in video memory (`DDSCAPS_VIDEOMEMORY`).

The screen's size, `[0x95636C]` by `[0x956368]`, depends on the setting at `[0x95637C]`.
For the desktop's size, `0x414C40` reads the rectangle of the desktop window (`0x414CC6`), and `ddraw.dll` returns 1024 × 768 there, as it does for Avernum 5.
The game centres its 1024 × 768 picture in the screen with the offsets at `0x15F2560` and `0x15F255E`.

`0x402640(source, rect, destination, rect, mode, …)` copies between surfaces, and a missing destination means the buffer.
Mode 0 is a plain copy with `BltFast` (`0x402940`), and mode 2 a 50% blend with `0x402D80`.
The finished frame reaches the primary through this routine at `0x407F8E`.

## 3. The crash

On current Windows the GOG release crashes at startup: Windows' Application log records an access violation in `Avernum 4.exe` at offset `0x2F41`, which is `0x402F41`, in the blend `0x402D80`.
GOG gives the installed game the compatibility settings `DWM8And16BitMitigation` and `HIGHDPIAWARE`, and with them `SetDisplayMode` succeeds by emulating the 16-bit mode.
A copy of the game run under a debugger with the same settings, given through `__COMPAT_LAYER`, crashes in the same place:

| Time | What happens |
|---|---|
| 1.7 s | The display switches to 1024 × 768 in 16-bit colour, and the game creates its primary and its buffer. |
| 4.4 s | Copies to the buffer still succeed. |
| 5.2 s | The window gets `TaskbarButtonCreated`, a copy to the buffer with `BltFast` returns `DDERR_SURFACELOST`, and `WM_SETTINGCHANGE` with `SPI_SETWORKAREA` follows. |
| 10.2 s | The first blend locks the source (`0x402E4E`) and then the buffer (`0x402E88`); `Lock` of the buffer returns `DDERR_SURFACELOST` and leaves the surface description empty, and the game writes through its null pointer at `0x402F41`. |

So the buffer in video memory is lost when the shell catches up with the new resolution, about 3.5 seconds after the switch, while the game's window stays in front.
The game doesn't check what `Lock` or `BltFast` return (none of its 30 calls to `Lock` does), and it restores lost surfaces (`0x4071B0`) only when its window is activated again, which doesn't happen here.

Without those compatibility settings, `SetDisplayMode` fails with `E_NOTIMPL`, and the game says that it "requires the monitor to be set to exactly 16 Bit color".
After OK it reads a surface that it never created, at `0x40293E`.

With `ddraw.dll`, the display mode doesn't change and every surface is RGB565 in system memory, which can't be lost, so the game runs through its opening into the title screen.

## 4. The window

`0x4141F0` is the window procedure.
`CreateWindowExA` at `0x414500` creates the window with `WS_POPUP | WS_VISIBLE` at the screen's size, and `ddraw.dll` gives it a normal frame instead, as it does for Avernum 5's `CreateWindowExW`.
`ddraw.dll` replaces the window procedure with `SetWindowLongW`, and `CallWindowProcW` passes the game's procedure its messages in ANSI.

## 5. Input

`DirectInputCreateA(instance, 0x700, …)` at `0x414A90` creates DirectInput 7, stored at `0x15AD678`.
The keyboard, `[0x15AD564]`, and the mouse, `[0x15B53A8]`, are both non-exclusive and in the background (`DISCL_NONEXCLUSIVE | DISCL_BACKGROUND`).
The game reads the mouse's `DIMOUSESTATE` into `0x983440` at `0x407E8B` and `0x408001`, with the buttons at `0x98344C` and `0x98344D`.
Its cursor, at `[0x956260]` and `[0x956264]`, starts at (512, 384), moves by the mouse's movement, and stays within the screen.
`0x40ED50` returns the cursor.
Unlike Avernum 5, Avernum 4 doesn't scroll its view at the screen's edges.

## 6. Running in the background

When the game's window is deactivated, `WM_ACTIVATEAPP` sets `[0x15F2A59]` and saves the buffer into a surface in system memory, `[0x15B3414]`, and the game stops.
When it is activated again, the game restores its surfaces with `0x4071B0` and redraws.
`ddraw.dll` doesn't pass `WM_ACTIVATEAPP` for deactivation on to the game, so it keeps running behind other windows.

## 7. Inventory

The inventory window works as section 7 of `docs/avernum5/window.md` describes for Avernum 5, and `ddraw.dll` changes Ctrl-click in the same way, with these addresses:

| Address | What it is |
|---|---|
| `0x41E280(x, y, button, mode)` | the handler of a click in the window, or of a key that stands for one |
| `[0x15F25AE]` | not 0 while the window shows no On Ground area |
| `[ebp − 0x630]` | the counter of the handler's loops over boxes and slots |
| `0x41E740`, `0x41E749` | the Ctrl branch of the On Ground area, and where `ddraw.dll` changes it |
| `0x41F7C7` | the Ctrl branch of the pack, slots 17 to 49, with the slot's index in EDI |
| `0x41F810`, `0x41F7D0`, `0x41F903` | where the pack's branch goes on: Shift and the plain click, the description, and its end |
| `0x40A030` | whether Ctrl is down |
| `[0x15F2618]`, `0xEC5D64`, `0x1420` | the member whose inventory is open, the first member's first item, and the size of a member's record |
| `0x15F21AC` | the item on the cursor |
| `0x43F2F0` | empties the item in ECX |

The keys a to l call the handler with the box as the button, 100 and up (`0x409440`), and for such a button the handler puts the item straight in the pack (`0x41E92F`).
