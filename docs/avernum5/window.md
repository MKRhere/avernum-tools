# Avernum 5's window

This document describes the display, input and sound code of `Avernum 5.exe` from the GOG install, which `ddraw.dll`'s window code for the games that draw with DirectDraw (`src/windowing/directdraw.zig`) works with, and what that code changes.
The addresses come from static analysis and were checked against the running game.

## Contents

1. Executable
2. DirectDraw
3. The window
4. Input
5. Running in the background
6. Fullscreen
7. Inventory

## 1. Executable

| Property | Value |
|---|---|
| SHA-256 | `B045358B589D9D041B5415FC83876B47201478542927CFB6F95F03C6F91B3C0B` |
| Size | 7,729,152 bytes |
| Version | "v1.0.1", "Registered Copy" in the GOG release |
| Format | PE32, x86, GUI subsystem, image base `0x400000`; `.data` is 19 MB in memory, almost all of it zeroed game state |
| Built | 2008-03-27, Visual Studio 2005, Unicode Windows API (`CreateWindowExW`, `PeekMessageW`) |
| Window | class `WINXCLASS`, title `Avernum 5` |
| Graphics | `DDRAW.dll!DirectDrawCreate` |
| Input | `DINPUT.dll!DirectInputCreateEx` |
| Sound | `DSOUND.dll` ordinal 1, `DirectSoundCreate` |

`src/common/games.zig` recognises the executable by its link time stamp, `0x47EBC19C`, and its image size, `0x19BA000`.
The executable imports almost no GDI drawing functions: no `BitBlt`, no `TextOut`, no `DrawText`.
It has no `GetMessageA`, `GetCursorPos` or `ScreenToClient` either.

## 2. DirectDraw

The game creates DirectDraw through the version 1 interface (`0x42D060`), asks for exclusive fullscreen (`SetCooperativeLevel` with `0x53`) and switches the display to 16-bit colour, at the desktop's size or at 1024 × 768 and a few wide sizes, depending on a setting.
It creates a primary surface without a back buffer, insists that it be 15- or 16-bit (`0x42D2EF`), and draws each frame into an offscreen buffer of the screen's size (`0x46A200`), which it centres in the screen as 1024 × 768.
All its other surfaces are offscreen surfaces in system memory with no pixel format given, so they take the display's format.
The finished frame reaches the primary only through one blit routine, `0x402440(buffer, rect, primary, rect, …)`.

`ddraw.dll` forwards to Windows' own DirectDraw and changes only what windowed play needs.
`SetCooperativeLevel` becomes `DDSCL_NORMAL`, and `SetDisplayMode` and `RestoreDisplayMode` do nothing.
Every surface is created as RGB565 in system memory, so that the game's 16-bit drawing and its blits keep working on a 32-bit desktop.
The primary becomes an offscreen surface of 1024 × 768, and after each blit to it `ddraw.dll` draws it scaled into the window with GDI, keeping 4:3.
A whole multiple of 768 in height stays sharp, and other sizes are smoothed.

The methods are replaced in the vtables that all objects of an interface share, after `DirectDrawCreate` and `CreateSurface` return.
DirectDraw checks its interface pointers by their vtable pointer, so wrapper objects would fail where the game passes a surface back to DirectDraw.

Windows' `PrintWindow` returns black frames for this window, but copying from the window's device context shows the game.
The agent's screenshots read the offscreen buffer instead, so they don't depend on the window.

## 3. The window

The game sizes its screen and its buffer by `GetWindowRect` of the desktop window, which returns 1024 × 768.
`CreateWindowExW` for the class `WINXCLASS` gets a `WS_OVERLAPPEDWINDOW` window instead of a borderless one, centred in the work area at the largest whole-number scale of 1024 × 768 that fits.
`MoveWindow` of the game's window does nothing, since the game uses it to cover the screen.
While the user resizes the window, `WM_SIZING` keeps the client area at 4:3.

The game hides the Windows cursor with `ShowCursor` and draws its own.
`ShowCursor` does nothing, and the window procedure hides the Windows cursor over the client area while the window is in front, so the Windows cursor shows outside the client area, and over it while another window is in front.

## 4. Input

The game creates the keyboard and the mouse through `IDirectInput7W` (`0x42CD30`), both non-exclusive and in the background (`DISCL_NONEXCLUSIVE | DISCL_BACKGROUND`).
Once per frame it reads the keyboard's 256 scan-code bytes into `0x4FA370` (`0x4546E7`) and the mouse's `DIMOUSESTATE` into `0x4F9554` (`0x454393`).
Its cursor at `[0x4A2768]` and `[0x4A276C]` moves by the mouse's movement, scaled by the mouse-speed setting at `[0x5592D4]`, and stays within the screen.
The game scrolls its view while its cursor is within 30 pixels of the screen's edge (`0x42F570`).

Background access means that the game reads the whole system's keyboard and mouse, also while another window is in front.
`ddraw.dll` replaces `GetDeviceState`, and the keyboard reads nothing while the window isn't in front.
The mouse's movement is always zero, and the game's cursor is put where the Windows cursor is over the game's picture; the buttons and the wheel reach the game only there.
While the Windows cursor is in the client area beside the picture, as in borderless fullscreen on a wide monitor, the game's cursor stays on the picture's nearest edge, so pushing at the screen's edge scrolls as it does in fullscreen.
Outside the client area, and while another window is in front, the game's cursor stays out of the 30-pixel band, so the view stops scrolling.

## 5. Running in the background

When the game's window is deactivated, its window procedure sets `[0x55913A]`, and the main loop then only handles messages, so the game stops.
`ddraw.dll` doesn't pass `WM_ACTIVATEAPP` and `WM_ACTIVATE` for deactivation, or `WM_KILLFOCUS`, on to the game, so it keeps running behind other windows.

The game creates its sound buffers without `DSBCAPS_GLOBALFOCUS`, so DirectSound would mute them whenever another window is in front.
`ddraw.dll` replaces `CreateSoundBuffer` and adds the flag to every buffer but the primary, which doesn't take it.

## 6. Fullscreen

F11 switches between the window and borderless fullscreen on the window's monitor, as in Avernum 3.
The window procedure takes F11 from `WM_KEYDOWN`, and the keyboard reads clear its scan code, so the game never sees it.
Leaving fullscreen puts the window back where it was.

## 7. Inventory

`0x40EDB0(button, mode, x, y)` handles a click in the inventory window, or a key that stands for one.
The window's areas are loops over boxes, each tested against the point or the button:

| Area | Loop | Ctrl-click |
|---|---|---|
| On Ground, while `[0x559158]` is 0 | boxes 0 to 11, the counter at `[esp + 0x14]`, the items at `0x4B70C8` | `0x40F26A` |
| Equipped items | slots 0 to 12 | `0x40F9F1` |
| Quick use | slots 13 to 16 | `0x40FD19` |
| Pack | slots 17 to 49, EBP the slot's offset | `0x4100B9` |

The member whose inventory is open is `[0x4B3A40]`, and a member's items start at `0xE56F90 + member × 0x152C`, `0x44` bytes each.
The item on the cursor is at `0x71EFE8`, and an empty item's first word is −1.
`0x456F30` tells whether Ctrl is down, and `0x456ED0` whether Shift is.

A click on an item on the ground picks it up onto the cursor (`0x40F477`).
The keys a to l call the handler with the box as the button, 100 and up (`0x456000`), and for such a button the handler puts the item straight in the pack with `0x446AF0` (`0x40F432`), or on the cursor if the pack has no room.
A click on the On Ground area while an item is on the cursor puts it down on the ground with `0x437730` (`0x40F09A`), or in the open container while `[0x4AFAF4]` is set.
A click on an item in the pack picks it up onto the cursor (`0x410203`), Shift-click on a stack opens `0x412640` in mode 3, the window that asks how many to pick up (`0x4101F9`), and Ctrl-click shows the item's description, as right-click does.

`ddraw.dll` changes Ctrl-click (`src/windowing/inventory.zig`).
On the ground, the Ctrl branch sets the button to the box's 100 and up and goes on to the click's own path (`0x40F273`), so Ctrl-click does what the box's letter key does.
In the pack, the branch calls `ddraw.dll` and goes on where it says (`0x4100B9`): without Ctrl to the plain click, while the On Ground area isn't there to the description, and otherwise to the branch's end, `0x41026C`, which brings the member up to date.
Before that, `ddraw.dll` picks the item up onto the cursor as the plain click does and calls the handler with button 100, which puts it down on the ground or in the open container; if the item is still on the cursor, it goes back to its slot.
