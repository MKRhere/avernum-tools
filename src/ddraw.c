/*
 * Replacement ddraw.dll for Avernum 3 (Windows, 2002).
 *
 * The game imports DirectDrawCreate from ddraw.dll and uses DirectDraw only to
 * switch the display to 800x600. Windows loads this DLL from the game folder
 * instead of the system ddraw.dll.
 */
#include <windows.h>

#define GAME_WIDTH 800
#define GAME_HEIGHT 600

static HWND main_window;

static BOOL (WINAPI *real_GetWindowRect)(HWND, RECT *);
static BOOL (WINAPI *real_MoveWindow)(HWND, int, int, int, int, BOOL);
static HWND (WINAPI *real_CreateWindowExA)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int,
	HWND, HMENU, HINSTANCE, void *);

/* Returns the screen position of the game's 800x600 desktop. */
static POINT origin(void)
{
	static POINT point;
	static BOOL known;

	if (!known) {
		RECT desktop;

		real_GetWindowRect(GetDesktopWindow(), &desktop);
		point.x = (desktop.right - GAME_WIDTH) / 2;
		point.y = (desktop.bottom - GAME_HEIGHT) / 2;
		known = TRUE;
	}
	return point;
}

/*
 * The game sizes its main window and centres its dialogs from the rectangle of
 * the desktop window, so it is told that the desktop is 800x600. Other window
 * rectangles are returned relative to that desktop.
 */
static BOOL WINAPI hooked_GetWindowRect(HWND window, RECT *rect)
{
	POINT o;

	if (window == GetDesktopWindow())
		return SetRect(rect, 0, 0, GAME_WIDTH, GAME_HEIGHT);
	if (!real_GetWindowRect(window, rect))
		return FALSE;
	o = origin();
	return OffsetRect(rect, -o.x, -o.y);
}

static BOOL WINAPI hooked_MoveWindow(HWND window, int x, int y, int width, int height, BOOL repaint)
{
	if (!(GetWindowLongA(window, GWL_STYLE) & WS_CHILD)) {
		POINT o = origin();

		/* With "Avernum takes up full screen" off, the game moves its main window 20 pixels up. */
		if (window == main_window)
			x = y = 0;
		x += o.x;
		y += o.y;
	}
	return real_MoveWindow(window, x, y, width, height, repaint);
}

static HWND WINAPI hooked_CreateWindowExA(DWORD ex_style, LPCSTR class_name, LPCSTR title, DWORD style,
	int x, int y, int width, int height, HWND parent, HMENU menu, HINSTANCE instance, void *param)
{
	HWND window;

	if (!(style & WS_CHILD)) {
		POINT o = origin();

		x += o.x;
		y += o.y;
	}
	window = real_CreateWindowExA(ex_style, class_name, title, style, x, y, width, height,
		parent, menu, instance, param);
	if (!main_window && !IS_INTRESOURCE(class_name) && lstrcmpA(class_name, "Avernum 3") == 0)
		main_window = window;
	return window;
}

/* Replaces an import of the game executable and returns the address that the import had. */
static void *hook(const char *library, const char *function, void *replacement)
{
	BYTE *base = (BYTE *)GetModuleHandleA(NULL);
	IMAGE_NT_HEADERS *headers = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
	IMAGE_IMPORT_DESCRIPTOR *descriptor = (IMAGE_IMPORT_DESCRIPTOR *)(base +
		headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);

	for (; descriptor->Name; descriptor++) {
		IMAGE_THUNK_DATA *name, *address;

		if (lstrcmpiA((char *)(base + descriptor->Name), library) != 0)
			continue;
		name = (IMAGE_THUNK_DATA *)(base + descriptor->OriginalFirstThunk);
		address = (IMAGE_THUNK_DATA *)(base + descriptor->FirstThunk);
		for (; name->u1.AddressOfData; name++, address++) {
			IMAGE_IMPORT_BY_NAME *import;
			DWORD protection;
			void *original;

			if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal))
				continue;
			import = (IMAGE_IMPORT_BY_NAME *)(base + name->u1.AddressOfData);
			if (lstrcmpA((char *)import->Name, function) != 0)
				continue;
			original = (void *)address->u1.Function;
			VirtualProtect(&address->u1.Function, sizeof(void *), PAGE_READWRITE, &protection);
			address->u1.Function = (DWORD_PTR)replacement;
			VirtualProtect(&address->u1.Function, sizeof(void *), protection, &protection);
			return original;
		}
	}
	return NULL;
}

/*
 * The game treats a failed DirectDrawCreate as "DirectDraw is not installed":
 * it doesn't ask about the resolution and doesn't switch the display mode.
 */
HRESULT WINAPI DirectDrawCreate(GUID *guid, void **ddraw, IUnknown *outer)
{
	(void)guid;
	(void)outer;
	*ddraw = NULL;
	return E_FAIL;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
	(void)instance;
	(void)reserved;
	if (reason == DLL_PROCESS_ATTACH) {
		real_GetWindowRect = hook("USER32.dll", "GetWindowRect", hooked_GetWindowRect);
		real_MoveWindow = hook("USER32.dll", "MoveWindow", hooked_MoveWindow);
		real_CreateWindowExA = hook("USER32.dll", "CreateWindowExA", hooked_CreateWindowExA);
	}
	return TRUE;
}
