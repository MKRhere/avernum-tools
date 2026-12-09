# Avernum 6's window

This document describes the display and input code of `Avernum 6.exe` from the GOG install, which `opengl32.dll`'s window code (`src/windowing/opengl.zig`) works with, and what that code changes.
The addresses come from static analysis.
The window behaviour comes from running a copy of the game on a 2880×1800 display at 175% scaling.

## Contents

1. Executables
2. The startup dialog
3. The screen
4. The window
5. OpenGL
6. Input
7. Running in the background
8. Inventory

## 1. Executables

| Property | Value |
|---|---|
| SHA-256 | `E8AACD7E1142FD109F6EEE2BA26BB6D44D58278AEB34C528AC60364E552E2218` |
| Size | 3,239,936 bytes |
| Version | 1.0.1, from the title screen; the executable has no version resource |
| Format | PE32, x86, GUI subsystem, image base `0x400000` |
| Built | 2010-05-13, linker 8.00 (Visual Studio 2005), Unicode Windows API (`CreateWindowExW`, `PeekMessageW`) |
| Window | class `PTK windowTitle`, title `Avernum 6` |
| Graphics | `OPENGL32.dll` |
| Input | window messages, `GetCursorPos` and `GetAsyncKeyState` |
| Sound | `DSOUND.dll` ordinal 1, `DirectSoundCreate` |

`src/common/games.zig` recognises the executable by its link time stamp, `0x4BEC7050`, and its image size, `0x1003000`.
The game draws through Phelios' PTK game library, whose name the window class and a string at `0x5B7628` carry.
It doesn't import DirectDraw, so it doesn't load `ddraw.dll`, and Windows' own `opengl32.dll` doesn't load it either.
`opengl32.dll` is loaded instead, since the game imports OpenGL from it and Windows doesn't count it among its known DLLs, which always come from the system folder.
GOG gives the installed game the compatibility setting `HIGHDPIAWARE`.

GOG also installs `Avernum 6 DX.exe`, which its launcher lists as "Avernum 6 (DirectX)".
It imports DirectDraw and `d3dx9_32.dll` from the DirectX 9 runtime, which current Windows doesn't include, so Windows can't start it without that runtime.
`opengl32.dll` doesn't change it.

## 2. The startup dialog

`0x470470` sets up the game's screen.
It reads the desktop's size into `[0x762078]` and `[0x76207C]` (`0x470482`), and with "Resolution at Startup" set to Ask At Start (`[0x76A538]` is 0), it shows the dialog `0x38E` (`0x428540`).
The dialog lists the display's modes of at least 1024 × 760 in 32-bit colour, or in 16-bit colour if there are none (`0x428990`), the graphics settings, and two checkboxes:

| Control | Setting |
|---|---|
| `0x0A`, the resolution | `[0x76A548]` and `[0x76A54A]`, the width and height |
| `0x0B`, the graphics settings | `[0x76A54E]` |
| `0x14`, Play Game in Window | `[0x76A54C]` |
| `0x15`, Always Start in this Mode | `[0x76A538]` |

The settings start at `0x76A530`, and the game saves `0x16E` bytes of them in `Avernum6Settings.dat` in `Spiderweb Software\Avernum 6 Saved Games` in the user's documents (`0x462FD0`).
If the game can't create that folder, it uses its own folder.

The game then creates its window through its PTK window object, whose method `0x4816D0` takes the width, the height, the colour depth, whether to use a window, and the title (`0x4705E7`).
Without Play Game in Window, the window has the chosen size and the display switches to it.
With it, the window has the chosen size, but at most the desktop's size less 100 by 120 pixels and at least 1000 by 730.

`opengl32.dll` changes the game's code so that the game skips the dialog (`0x4704AE`), and so that it starts with a screen of the desktop's size and the fullscreen window, whatever the settings say (`0x470542`).
The settings themselves don't change.

## 3. The screen

After it creates its window, `0x470470` sets up what depends on the screen's size:

| Address | What it holds |
|---|---|
| `[0x76A6A0]` + `0x114`, + `0x116` | the PTK window object's width and height, from which each scene sets its projection, its viewport and its scissor |
| `[0x76B160]`, `[0x76B164]` | the screen's width and height |
| `0x76A51C` | the screen, a `RECT` |
| `0x76A50C` | the screen less 5 pixels on each side |
| `[0x76A4E8]` | a table with an entry for every 2 × 2 pixels of the screen, which the game indexes by the screen's current width |

The game lays out everything against the screen's rectangle, which it reads about 70 times, and it scrolls its view while the cursor is within 30 pixels of the screen's edge (`0x431CA3`).

The game draws everything that happens in its game area, a rectangle of its screen with a frame inside its edges.
`0x428B20` sets the game area from the Game Area Size setting, `[0x76A55A]`, at the end of the startup (`0x4706B3`) and when the setting changes (`0x41132B`):

| Game Area Size | Value | Game area |
|---|---|---|
| Normal | 0 | at most 1600 × 1200, in the middle of the screen |
| Small | 1 | at most 1280 × 960, in the middle of the screen |
| Whole Window | 2 | the whole screen |

The game area is at `0x76A4FC`, a `RECT`, and the same less 5 pixels on each side at `0x76A4EC`.
While the game area is smaller than the screen, `[0x6A80A2]` is set, and the game tells the player once how to enlarge it (`0x4150DD`).

The preferences show Game Area Size as one line, whose label `0x412A5A` picks by the setting's value, and a click steps the value through 0, 1 and 2 (`0x411BB6`).
The game saves it with the other settings.

`opengl32.dll` turns the setting into the size of the game's interface:

| Value | Label |
|---|---|
| 0, Normal | Interface Size: 2x |
| 1, Small | Interface Size: 3x |
| 2, Whole Window | Interface Size: 1x |

It points the label's pushes at `0x412A86`, `0x412A7F` and `0x412A70` at its own labels, and replaces `0x428B20` with a jump to its own routine.
That routine gives the game a screen as large as the window's client area divided by the interface size: it writes the values in the table above, except the table at `[0x76A4E8]`, which stays as large as the desktop's screen needs, and makes the game area cover the screen, with `[0x6A80A2]` cleared.
In a window too small for the interface size, the interface is smaller, so that the screen is at least 1024 × 768, the smallest the dialog offers.
When the window changes size, the screen follows at the end of the next frame, so that the game draws each frame at one size.

The title screen places its picture, a fixed 1280 × 960 (`0x695F08`), and its menu when it opens (`0x471B60`), and keeps them until it opens again.
The picture's top-left corner is at `[0x76254C]` and `[0x762548]`, half the difference between the screen and the picture, and the menu's offset `[0x7624BC]` depends on the screen's height.
`opengl32.dll` places them the same way whenever it changes the screen, so the title screen follows too.

## 4. The window

`0x4816D0` registers the class `PTK windowTitle` with the window procedure `0x482930`.
For fullscreen, `0x482700` switches the display with `ChangeDisplaySettingsW` and `CDS_FULLSCREEN`, and the window is `WS_POPUP | WS_VISIBLE` and covers the screen.
Otherwise the window is `WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VISIBLE`, sized with `AdjustWindowRect` and centred.
The method `0x482270` switches between the two later with `SetWindowLongW` and `MoveWindow`.
When the window is deactivated in fullscreen, `WM_ACTIVATEAPP` restores the display and minimises the window (`0x482C1C`).

`opengl32.dll` takes the game's visible window of that class, and its size less the frame that `AdjustWindowRectEx` gives for the requested style is the size of the game's first screen, the largest it gets.
The window gets a normal frame instead, and starts covering the work area.
It can be resized to any size from a client area of 1024 × 768, the smallest screen the dialog offers, and F11 switches between the window and borderless fullscreen on the window's monitor (`src/windowing/window.zig`).
In borderless fullscreen the window reaches one row below the monitor: a graphics driver can take an OpenGL window that covers the monitor exactly for exclusive fullscreen, and then blacks the screen out for a moment whenever the window comes in front or goes behind another.
`ChangeDisplaySettingsW` does nothing and succeeds, and `SetWindowLongW` for the style and `MoveWindow` of the game's window do nothing.

## 5. OpenGL

`0x482200` sets the window's pixel format (`0x482480`), with `PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER`, and creates the rendering context and makes it current.
The method `0x4813D0` starts each scene with `glOrtho` and `glViewport` at the screen's size, and the method `0x481F80` ends each frame with `SwapBuffers` at `0x481FDC`, after `wglSwapIntervalEXT` if the driver has `GL_EXT_swap_control`.
The game reads pixels back: with `glReadPixels` from the back buffer at `0x47FD46` and `0x481E85` and from the front buffer at `0x48044A`, and with `glCopyTexSubImage2D` from the back buffer at `0x4806E3`, which saves and restores the read buffer with `glGetIntegerv`.
It notes Windows' own software OpenGL, whose vendor is "Microsoft Corporation" and renderer "GDI Generic" (`0x481B5C`).

`opengl32.dll` exports every function of the system's `opengl32.dll` (`src/windowing/opengl32_exports.zig`) and passes it on, loading the system's DLL on the first call.
In Avernum 6 it replaces four of them, and the game's import of `SwapBuffers`:

| Function | What it does |
|---|---|
| `wglMakeCurrent` | With the game's window, sets up two framebuffer objects of the first screen's size and binds the first, which the game then draws into, in its bottom-left corner when the screen is smaller. The second holds the last frame. |
| `SwapBuffers` | Copies the first framebuffer into the second, clears the window black, copies the screen from the second into the window, scaled by the interface size, and swaps the window's buffers. |
| `glReadBuffer` | `GL_FRONT` reads from the second framebuffer, and any other buffer from the first. |
| `glGetIntegerv` | `GL_READ_BUFFER` returns `GL_FRONT` or `GL_BACK`, for the framebuffer the game reads. |
| `wglDeleteContext` | Forgets the framebuffers, which go with the context. |

The copy keeps the pixels sharp at a whole-number interface size and smooths them at a smaller one.
When the window repaints, as while the user resizes it, the window shows the last frame again.
The framebuffers need OpenGL 3.0, or the extensions `GL_EXT_framebuffer_object` and `GL_EXT_framebuffer_blit`.
Without them, as with Windows' software OpenGL, the game draws its screen unscaled into the window's bottom-left corner.

## 6. Input

The window procedure turns the window's messages into the game's events, with the mouse's position from `GetCursorPos` and `ScreenToClient` (`0x482993`) rather than from the message.
The game reads the mouse's position the same way in other places, and the left button with `GetAsyncKeyState(VK_LBUTTON)` (`0x45FD87`).
It hides the Windows cursor with `ShowCursor` and draws its own.

`ScreenToClient` of the game's window returns positions in the game's screen, divided by the interface size.
Outside the client area, the title bar included, and while another window is in front, it returns the last position over the client area, moved out of the 30 pixels along the screen's edge, so the view stops scrolling as soon as the mouse leaves the window.
`GetAsyncKeyState` reads nothing while another window is in front, so the game doesn't take keys or clicks meant for other windows.
`ShowCursor` does nothing, and the window procedure hides the Windows cursor over the client area while the window is in front, as for Avernum 4 and 5.

## 7. Running in the background

After each frame, `0x482034` waits in `GetMessageW` while `GetForegroundWindow` isn't the game's window, so the game stops.
While the game's window is the foreground window, the window procedure leaves `WM_PAINT` to the game's frames (`0x481CD0`) and doesn't validate the window.

`GetForegroundWindow` returns the game's window once it exists, and `WM_ACTIVATEAPP`, `WM_ACTIVATE` and `WM_KILLFOCUS` for deactivation don't reach the game, so it keeps running behind other windows.
The window procedure validates the window after it shows the last frame for `WM_PAINT`.

The game creates its sound buffers with `DSBCAPS_GLOBALFOCUS` (`0x492081`), so its sounds keep playing while another window is in front.

## 8. Inventory

`0x40C610(button, mode, x, y)` handles a click in the inventory window, or a key that stands for one, as `0x40EDB0` does in Avernum 5 (section 7 of `docs/avernum5/window.md`).
A left click passes button −1 and mode 0 (`0x45561A`), a right click mode 1 (`0x455A53`), and the keys a to l pass the box as the button, 100 and up, at no point (`0x45F53B`).
The window's areas are loops over boxes, each tested against the point or the button:

| Area | Loop | Boxes |
|---|---|---|
| On Ground, while `[0x76AB48]` is 0 | `0x40C910`, boxes 0 to 11 | `0x6B3C68` |
| Equipped items | `0x40D5E0`, slots 0 to 12 | `0x6B3918` |
| Quick use | `0x40D830`, slots 13 to 16 | `0x6B3918` |
| Pack | `0x40DC70`, slots 17 to 52 | `0x6B3918` |

`[0x76AB48]` is set while a merchant has the window open to sell, and then a click on an item in the pack marks it for sale.
The member whose inventory is open is `[0x6B3D28]`, and a member's items start at `0x9A9240 + member × 0x1620`, `0x44` bytes each.
The item on the cursor is at `0xF36FB0`, and an empty item's first word is −1.
`0x429110` tells whether Ctrl is down, and `0x4290A0` whether Shift is.

A click on an item on the ground puts it straight in the pack with `0x44D580` (`0x40CE36`), or on the cursor if `0x44D580` fails.
A click on the On Ground area while an item is on the cursor puts it down where the member stands with `0x43CAF0` (`0x40CA1C`), or in the open container at the container's place while `[0x6B2410]` isn't 0 (`0x40CB09`).
A click on an item in the pack picks it up onto the cursor (`0x40DFAD`), and Ctrl-click or Shift-click on a stack asks how many to pick up (`0x40DF12`).

`opengl32.dll` changes Ctrl-click in the pack (`src/windowing/inventory.zig`).
The branch at `0x40DF12` calls `opengl32.dll` and goes on where it says: without Ctrl to the Shift test, `0x40DF1B`, while the On Ground area isn't there to the stack's test, `0x40DF28`, and otherwise to the branch's end, `0x40E011`, which brings the member up to date.
Before that, `opengl32.dll` picks the item up onto the cursor as the plain click does and calls the handler with button 100, which puts it down on the ground or in the open container; if the item is still on the cursor, it goes back to its slot.
