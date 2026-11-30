/*
 * Replacement ddraw.dll for Avernum 3 (Windows, 2002).
 *
 * The game imports DirectDrawCreate from ddraw.dll and uses DirectDraw only to
 * switch the display to 800x600. Windows loads this DLL from the game folder
 * instead of the system ddraw.dll.
 *
 * The game draws with GDI to the device context of its main window. This DLL
 * gives the game an 800x600 bitmap to draw to instead, and shows the bitmap
 * scaled at 4:3 in a borderless window that covers the monitor.
 *
 * "Game coordinates" are positions on the 800x600 desktop that the game is
 * told about. "View coordinates" are positions in the client area of the real
 * main window.
 */
#include <windows.h>

#define GAME_WIDTH 800
#define GAME_HEIGHT 600

static HWND main_window;
static WNDPROC game_proc;

/* The device context of the 800x600 bitmap that the game draws its main window to. */
static HDC buffer_dc;

/* The part of the main window's client area that shows the bitmap. */
static RECT view;

/* view height / GAME_HEIGHT in lowest terms. */
static int scale_numerator = 1;
static int scale_denominator = 1;

static int greatest_common_divisor(int a, int b)
{
	while (b) {
		int remainder = a % b;

		a = b;
		b = remainder;
	}
	return a;
}

/* Fits the largest 4:3 rectangle in a client area of the passed size. */
static void set_view(int width, int height)
{
	int view_width, view_height, divisor;

	view_height = min(height, width * 3 / 4);
	/* A height that is a multiple of 3 has a whole 4:3 width. */
	view_height -= view_height % 3;
	view_width = view_height / 3 * 4;
	view.left = (width - view_width) / 2;
	view.top = (height - view_height) / 2;
	view.right = view.left + view_width;
	view.bottom = view.top + view_height;
	divisor = greatest_common_divisor(view_height, GAME_HEIGHT);
	scale_numerator = view_height / divisor;
	scale_denominator = GAME_HEIGHT / divisor;
}

static int scaled(int length)
{
	return length * scale_numerator / scale_denominator;
}

/* Converts a rectangle from game coordinates to view coordinates. */
static void to_view(int *x, int *y, int *width, int *height)
{
	int right = scaled(*x + *width);
	int bottom = scaled(*y + *height);

	*x = scaled(*x);
	*y = scaled(*y);
	*width = right - *x;
	*height = bottom - *y;
	*x += view.left;
	*y += view.top;
}

/* Returns -1 for a position left of or above the view, which the game treats as outside its window. */
static int to_game_axis(int position, int view_start)
{
	position -= view_start;
	return position < 0 ? -1 : position * scale_denominator / scale_numerator;
}

/* Converts a point from view coordinates to game coordinates. */
static void to_game(POINT *point)
{
	point->x = to_game_axis(point->x, view.left);
	point->y = to_game_axis(point->y, view.top);
}

/* Shows a rectangle of the bitmap, passed in game coordinates. NULL shows all of it and blacks out the rest of the window. */
static void present(const RECT *changed)
{
	RECT source = {0, 0, GAME_WIDTH, GAME_HEIGHT};
	int x, y, width, height;
	HDC dc;

	if (changed) {
		int step = scale_denominator;

		/*
		 * A source rectangle on multiples of scale_denominator maps to whole
		 * view pixels, so a partial update puts each pixel where a full update
		 * puts it.
		 */
		source.left = max(changed->left, 0) / step * step;
		source.top = max(changed->top, 0) / step * step;
		source.right = min((changed->right + step - 1) / step * step, GAME_WIDTH);
		source.bottom = min((changed->bottom + step - 1) / step * step, GAME_HEIGHT);
		if (source.left >= source.right || source.top >= source.bottom)
			return;
	}
	x = source.left;
	y = source.top;
	width = source.right - source.left;
	height = source.bottom - source.top;
	to_view(&x, &y, &width, &height);

	dc = GetDC(main_window);
	SetStretchBltMode(dc, COLORONCOLOR);
	StretchBlt(dc, x, y, width, height, buffer_dc, source.left, source.top,
		source.right - source.left, source.bottom - source.top, SRCCOPY);
	if (!changed) {
		RECT client;

		GetClientRect(main_window, &client);
		ExcludeClipRect(dc, view.left, view.top, view.right, view.bottom);
		PatBlt(dc, 0, 0, client.right, client.bottom, BLACKNESS);
	}
	ReleaseDC(main_window, dc);
}

/* Shows what the game drew to the bitmap since the last call. */
static void flush(HDC dc)
{
	RECT bounds;

	if (dc != buffer_dc)
		return;
	if (GetBoundsRect(dc, &bounds, DCB_RESET) & DCB_SET)
		present(&bounds);
}

static void create_buffer(void)
{
	BITMAPINFO info = {0};

	info.bmiHeader.biSize = sizeof(info.bmiHeader);
	info.bmiHeader.biWidth = GAME_WIDTH;
	info.bmiHeader.biHeight = -GAME_HEIGHT;
	info.bmiHeader.biPlanes = 1;
	info.bmiHeader.biBitCount = 32;
	buffer_dc = CreateCompatibleDC(NULL);
	SelectObject(buffer_dc, CreateDIBSection(buffer_dc, &info, DIB_RGB_COLORS, NULL, NULL, 0));
	/* GDI then records the bounding rectangle of everything drawn, which flush reads. */
	SetBoundsRect(buffer_dc, NULL, DCB_ENABLE);
}

/*
 * Returns the screen position of the game's 800x600 desktop for windows that
 * are not scaled yet: the game's dialogs, which are separate top-level windows.
 */
static POINT origin(void)
{
	static POINT point;
	static BOOL known;

	if (!known) {
		RECT desktop;

		GetWindowRect(GetDesktopWindow(), &desktop);
		point.x = (desktop.right - GAME_WIDTH) / 2;
		point.y = (desktop.bottom - GAME_HEIGHT) / 2;
		known = TRUE;
	}
	return point;
}

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
	if (window == main_window) {
		if (message >= WM_MOUSEFIRST && message <= WM_MBUTTONDBLCLK) {
			POINT point = {(short)LOWORD(lparam), (short)HIWORD(lparam)};

			to_game(&point);
			lparam = MAKELPARAM(point.x, point.y);
		} else if (message == WM_PAINT) {
			/* The game repaints the bitmap. present(NULL) then repaints the window, including the black bars. */
			LRESULT result = CallWindowProcA(game_proc, window, message, wparam, lparam);

			present(NULL);
			return result;
		}
	}
	return CallWindowProcA(game_proc, window, message, wparam, lparam);
}

static ATOM WINAPI hooked_RegisterClassA(const WNDCLASSA *window_class)
{
	WNDCLASSA copy = *window_class;

	/* The game registers two classes with the same window procedure. */
	game_proc = copy.lpfnWndProc;
	copy.lpfnWndProc = window_proc;
	return RegisterClassA(&copy);
}

static HWND WINAPI hooked_CreateWindowExA(DWORD ex_style, LPCSTR class_name, LPCSTR title, DWORD style,
	int x, int y, int width, int height, HWND parent, HMENU menu, HINSTANCE instance, void *param)
{
	if (!main_window && !IS_INTRESOURCE(class_name) && lstrcmpA(class_name, "Avernum 3") == 0) {
		RECT desktop;

		GetWindowRect(GetDesktopWindow(), &desktop);
		set_view(desktop.right, desktop.bottom);
		create_buffer();
		/* Without WS_BORDER the client area is the whole window. WS_CLIPCHILDREN keeps present off the scrollbars. */
		style = (style & ~WS_BORDER) | WS_CLIPCHILDREN;
		main_window = CreateWindowExA(ex_style, class_name, title, style, 0, 0, desktop.right, desktop.bottom,
			parent, menu, instance, param);
		/* The game doesn't erase the background of its main window. */
		present(NULL);
		return main_window;
	}
	if (main_window && parent == main_window && (style & WS_CHILD)) {
		to_view(&x, &y, &width, &height);
	} else if (!(style & WS_CHILD)) {
		POINT o = origin();

		x += o.x;
		y += o.y;
	}
	return CreateWindowExA(ex_style, class_name, title, style, x, y, width, height,
		parent, menu, instance, param);
}

static BOOL WINAPI hooked_MoveWindow(HWND window, int x, int y, int width, int height, BOOL repaint)
{
	/* The main window always covers the monitor. */
	if (window == main_window)
		return TRUE;
	if (main_window && GetParent(window) == main_window) {
		to_view(&x, &y, &width, &height);
	} else if (!(GetWindowLongA(window, GWL_STYLE) & WS_CHILD)) {
		POINT o = origin();

		x += o.x;
		y += o.y;
	}
	return MoveWindow(window, x, y, width, height, repaint);
}

/*
 * The game sizes its main window and centres its dialogs from the rectangle of
 * the desktop window, so it is told that the desktop is 800x600 and that the
 * main window covers it.
 */
static BOOL WINAPI hooked_GetWindowRect(HWND window, RECT *rect)
{
	POINT o;

	if (window == main_window || window == GetDesktopWindow())
		return SetRect(rect, 0, 0, GAME_WIDTH, GAME_HEIGHT);
	if (!GetWindowRect(window, rect))
		return FALSE;
	o = origin();
	return OffsetRect(rect, -o.x, -o.y);
}

static BOOL WINAPI hooked_GetClientRect(HWND window, RECT *rect)
{
	if (window == main_window)
		return SetRect(rect, 0, 0, GAME_WIDTH, GAME_HEIGHT);
	return GetClientRect(window, rect);
}

static BOOL WINAPI hooked_ScreenToClient(HWND window, POINT *point)
{
	BOOL result = ScreenToClient(window, point);

	if (window == main_window)
		to_game(point);
	return result;
}

/*
 * Converts a rectangle of the game's client area to view coordinates.
 * A rectangle that covers the client area becomes NULL, which is the whole
 * window with its black bars. The game validates its client area during
 * cutscenes that don't handle messages; if the bars stayed invalid, a paint
 * message would stay pending and Windows would treat the game as not
 * responding.
 */
static const RECT *client_rect_to_view(const RECT *rect, RECT *converted)
{
	int x, y, width, height;

	if (!rect || (rect->left <= 0 && rect->top <= 0 && rect->right >= GAME_WIDTH && rect->bottom >= GAME_HEIGHT))
		return NULL;
	x = rect->left;
	y = rect->top;
	width = rect->right - rect->left;
	height = rect->bottom - rect->top;
	to_view(&x, &y, &width, &height);
	SetRect(converted, x, y, x + width, y + height);
	return converted;
}

static BOOL WINAPI hooked_InvalidateRect(HWND window, const RECT *rect, BOOL erase)
{
	RECT converted;

	if (window == main_window)
		rect = client_rect_to_view(rect, &converted);
	return InvalidateRect(window, rect, erase);
}

static BOOL WINAPI hooked_ValidateRect(HWND window, const RECT *rect)
{
	RECT converted;

	if (window == main_window)
		rect = client_rect_to_view(rect, &converted);
	return ValidateRect(window, rect);
}

static HDC WINAPI hooked_GetDC(HWND window)
{
	if (window && window == main_window)
		return buffer_dc;
	return GetDC(window);
}

static int WINAPI hooked_ReleaseDC(HWND window, HDC dc)
{
	if (dc == buffer_dc)
		return 1;
	return ReleaseDC(window, dc);
}

/* Every imported function that the game draws with ends in flush, so the window shows each drawing step as the game makes it. */

static BOOL WINAPI hooked_BitBlt(HDC dc, int x, int y, int width, int height,
	HDC source, int source_x, int source_y, DWORD operation)
{
	BOOL result = BitBlt(dc, x, y, width, height, source, source_x, source_y, operation);

	flush(dc);
	return result;
}

static BOOL WINAPI hooked_StretchBlt(HDC dc, int x, int y, int width, int height,
	HDC source, int source_x, int source_y, int source_width, int source_height, DWORD operation)
{
	BOOL result = StretchBlt(dc, x, y, width, height, source, source_x, source_y,
		source_width, source_height, operation);

	flush(dc);
	return result;
}

static BOOL WINAPI hooked_Rectangle(HDC dc, int left, int top, int right, int bottom)
{
	BOOL result = Rectangle(dc, left, top, right, bottom);

	flush(dc);
	return result;
}

static BOOL WINAPI hooked_LineTo(HDC dc, int x, int y)
{
	BOOL result = LineTo(dc, x, y);

	flush(dc);
	return result;
}

static int WINAPI hooked_DrawTextA(HDC dc, LPCSTR text, int length, RECT *rect, UINT format)
{
	int result = DrawTextA(dc, text, length, rect, format);

	flush(dc);
	return result;
}

/* Replaces an import of the game executable. The DLL's own imports stay as they are. */
static void hook(const char *library, const char *function, void *replacement)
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

			if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal))
				continue;
			import = (IMAGE_IMPORT_BY_NAME *)(base + name->u1.AddressOfData);
			if (lstrcmpA((char *)import->Name, function) != 0)
				continue;
			VirtualProtect(&address->u1.Function, sizeof(void *), PAGE_READWRITE, &protection);
			address->u1.Function = (DWORD_PTR)replacement;
			VirtualProtect(&address->u1.Function, sizeof(void *), protection, &protection);
			return;
		}
	}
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
		/* Without this, Windows gives the game a smaller desktop and stretches its windows with smoothing. */
		SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
		/*
		 * Cutscenes run for longer than five seconds without handling messages.
		 * After a click in one, Windows would replace the game's window with a
		 * "Not Responding" copy that takes the clicks the cutscene waits for.
		 */
		DisableProcessWindowsGhosting();

		hook("USER32.dll", "RegisterClassA", hooked_RegisterClassA);
		hook("USER32.dll", "CreateWindowExA", hooked_CreateWindowExA);
		hook("USER32.dll", "MoveWindow", hooked_MoveWindow);
		hook("USER32.dll", "GetWindowRect", hooked_GetWindowRect);
		hook("USER32.dll", "GetClientRect", hooked_GetClientRect);
		hook("USER32.dll", "ScreenToClient", hooked_ScreenToClient);
		hook("USER32.dll", "InvalidateRect", hooked_InvalidateRect);
		hook("USER32.dll", "ValidateRect", hooked_ValidateRect);
		hook("USER32.dll", "GetDC", hooked_GetDC);
		hook("USER32.dll", "ReleaseDC", hooked_ReleaseDC);
		hook("USER32.dll", "DrawTextA", hooked_DrawTextA);
		hook("GDI32.dll", "BitBlt", hooked_BitBlt);
		hook("GDI32.dll", "StretchBlt", hooked_StretchBlt);
		hook("GDI32.dll", "Rectangle", hooked_Rectangle);
		hook("GDI32.dll", "LineTo", hooked_LineTo);
	}
	return TRUE;
}
