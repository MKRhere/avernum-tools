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

On current Windows the GOG release crashes at startup: Windows' Application log records an access violation in `Avernum 4.exe` at offset `0x2F41`.
That is `0x402F41`, in the blend `0x402D80`.
The blend locks the source surface (`0x402E4E`) and the destination (`0x402E88`), and writes 16-bit pixels to the destination through the pointer that `Lock` returned.
None of the game's 30 calls to `Lock` checks its result, so a `Lock` that fails leaves a null pointer that the game writes through.
A surface in video memory can be lost when the display mode changes or the game loses the focus, and then `Lock` fails; the game restores lost surfaces (`0x4071B0`) only when it is activated again.
This was found by reading the code; the unmodified game was not run to confirm which `Lock` fails.

With `ddraw.dll`, every surface is RGB565 in system memory, as for Avernum 5, and the game runs through its opening into the title screen.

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
