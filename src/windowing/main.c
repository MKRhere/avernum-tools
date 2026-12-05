/*
 * ddraw.dll: windows for the Avernum games. Windows loads it from the game's
 * folder instead of the system's ddraw.dll.
 *
 * The DLL identifies the game by its executable and starts that game's window
 * code. In any other program it passes DirectDraw on to the system's ddraw.dll
 * and changes nothing.
 */
#include <windows.h>
#include <string.h>

#include "avernum3.h"
#include "games.h"

static enum game game;

/* The system's DirectDrawCreate, loaded on the first call rather than in DllMain, where loading a library isn't safe. */
static FARPROC system_direct_draw_create(void)
{
	char path[MAX_PATH];
	UINT length = GetSystemDirectoryA(path, MAX_PATH);
	HMODULE library;

	if (!length || length + strlen("\\ddraw.dll") >= MAX_PATH)
		return NULL;
	lstrcatA(path, "\\ddraw.dll");
	library = LoadLibraryA(path);
	return library ? GetProcAddress(library, "DirectDrawCreate") : NULL;
}

HRESULT WINAPI DirectDrawCreate(GUID *guid, void **ddraw, IUnknown *outer)
{
	static HRESULT (WINAPI *create)(GUID *, void **, IUnknown *);

	*ddraw = NULL;
	/*
	 * Avernum 3 treats a failed DirectDrawCreate as "DirectDraw is not
	 * installed": it doesn't ask about the resolution and doesn't switch the
	 * display mode.
	 */
	if (game == GAME_AVERNUM_3)
		return E_FAIL;
	if (!create)
		create = (HRESULT (WINAPI *)(GUID *, void **, IUnknown *))system_direct_draw_create();
	if (!create)
		return E_FAIL;
	return create(guid, ddraw, outer);
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
	(void)reserved;
	if (reason == DLL_PROCESS_ATTACH) {
		game = identify_game();
		if (game == GAME_AVERNUM_3)
			avernum3_window_start(instance);
	}
	return TRUE;
}
