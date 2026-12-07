#ifndef WINDOWING_GDI_H
#define WINDOWING_GDI_H

#include <windows.h>

/* Each hooks the game's window and drawing functions; called once when the DLL is loaded into that game. */
void avernum1_window_start(HINSTANCE instance);
void avernum2_window_start(HINSTANCE instance);
void avernum3_window_start(HINSTANCE instance);
void blades_window_start(HINSTANCE instance);

#endif
