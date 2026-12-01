/*
 * Captures the game's main window and its open dialogs as a PNG, without
 * bringing the game to the front. PrintWindow asks the compositor for each
 * window's content, so windows on top of the game don't matter.
 */
#define COBJMACROS
#include <windows.h>
#include <objidl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "screenshot.h"

/* The flat GDI+ API, loaded at run time. */
struct gdiplus_startup_input {
	UINT32 version;
	void *debug_event_callback;
	BOOL suppress_background_thread;
	BOOL suppress_external_codecs;
};

typedef int (WINAPI *startup_function)(ULONG_PTR *, const struct gdiplus_startup_input *, void *);
typedef int (WINAPI *create_bitmap_function)(HBITMAP, HPALETTE, void **);
typedef int (WINAPI *save_to_stream_function)(void *, IStream *, const CLSID *, const void *);
typedef int (WINAPI *dispose_function)(void *);

/* image/png */
static const CLSID png_encoder = {0x557CF406, 0x1A04, 0x11D3, {0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E}};

struct capture {
	HDC dc;
	POINT origin;
	DWORD thread;
};

static BOOL CALLBACK add_dialog(HWND window, LPARAM parameter)
{
	struct capture *capture = (struct capture *)parameter;
	char name[32];
	RECT rect;
	HDC dc;
	HBITMAP bitmap;
	int width, height;

	if (!IsWindowVisible(window) || !GetClassNameA(window, name, sizeof(name)) || strcmp(name, "Avernum 3 Dialogs") != 0)
		return TRUE;
	GetWindowRect(window, &rect);
	width = rect.right - rect.left;
	height = rect.bottom - rect.top;
	dc = CreateCompatibleDC(capture->dc);
	bitmap = CreateCompatibleBitmap(capture->dc, width, height);
	SelectObject(dc, bitmap);
	PrintWindow(window, dc, PW_RENDERFULLCONTENT);
	BitBlt(capture->dc, rect.left - capture->origin.x, rect.top - capture->origin.y, width, height, dc, 0, 0, SRCCOPY);
	DeleteDC(dc);
	DeleteObject(bitmap);
	return TRUE;
}

/* Encodes a bitmap as PNG with GDI+. */
static int encode_png(HBITMAP bitmap, struct buffer *png, char *error, size_t error_size)
{
	static HMODULE gdiplus;
	static ULONG_PTR token;
	static create_bitmap_function create_bitmap;
	static save_to_stream_function save_to_stream;
	static dispose_function dispose;
	IStream *stream = NULL;
	void *image = NULL;
	HGLOBAL memory;
	int ok = 0;

	if (!gdiplus) {
		struct gdiplus_startup_input input = {1, NULL, FALSE, FALSE};
		startup_function startup;

		gdiplus = LoadLibraryA("gdiplus.dll");
		if (!gdiplus) {
			snprintf(error, error_size, "can't load gdiplus.dll");
			return 0;
		}
		startup = (startup_function)(void *)GetProcAddress(gdiplus, "GdiplusStartup");
		create_bitmap = (create_bitmap_function)(void *)GetProcAddress(gdiplus, "GdipCreateBitmapFromHBITMAP");
		save_to_stream = (save_to_stream_function)(void *)GetProcAddress(gdiplus, "GdipSaveImageToStream");
		dispose = (dispose_function)(void *)GetProcAddress(gdiplus, "GdipDisposeImage");
		if (!startup || !create_bitmap || !save_to_stream || !dispose || startup(&token, &input, NULL) != 0) {
			snprintf(error, error_size, "can't start GDI+");
			gdiplus = NULL;
			return 0;
		}
	}
	if (CreateStreamOnHGlobal(NULL, TRUE, &stream) != S_OK) {
		snprintf(error, error_size, "can't create a memory stream");
		return 0;
	}
	if (create_bitmap(bitmap, NULL, &image) == 0 && save_to_stream(image, stream, &png_encoder, NULL) == 0 &&
		GetHGlobalFromStream(stream, &memory) == S_OK) {
		STATSTG stat;

		if (IStream_Stat(stream, &stat, STATFLAG_NONAME) == S_OK) {
			void *bytes = GlobalLock(memory);

			buffer_append(png, bytes, (size_t)stat.cbSize.QuadPart);
			GlobalUnlock(memory);
			ok = 1;
		}
	}
	if (image)
		dispose(image);
	IStream_Release(stream);
	if (!ok)
		snprintf(error, error_size, "can't encode the image as PNG");
	return ok;
}

int pixels_png(int width, int height, const unsigned char *bgr, int scale, struct buffer *png, char *error, size_t error_size)
{
	BITMAPINFO info;
	HBITMAP bitmap;
	uint32_t *bits;
	int out_width = width * scale, out_height = height * scale, x, y, ok;

	memset(&info, 0, sizeof(info));
	info.bmiHeader.biSize = sizeof(info.bmiHeader);
	info.bmiHeader.biWidth = out_width;
	info.bmiHeader.biHeight = -out_height;
	info.bmiHeader.biPlanes = 1;
	info.bmiHeader.biBitCount = 32;
	info.bmiHeader.biCompression = BI_RGB;
	bitmap = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
	if (!bitmap) {
		snprintf(error, error_size, "can't create the bitmap");
		return 0;
	}
	/* Each pixel becomes a scale by scale block, so the tiles stay sharp. */
	for (y = 0; y < out_height; y++) {
		for (x = 0; x < out_width; x++) {
			const unsigned char *pixel = bgr + ((size_t)(y / scale) * width + x / scale) * 3;

			bits[(size_t)y * out_width + x] = (uint32_t)pixel[0] | (uint32_t)pixel[1] << 8 | (uint32_t)pixel[2] << 16;
		}
	}
	ok = encode_png(bitmap, png, error, error_size);
	DeleteObject(bitmap);
	return ok;
}

int capture_png(int max_width, struct buffer *png, char *error, size_t error_size)
{
	HWND window = FindWindowA("Avernum 3", NULL);
	struct capture capture;
	RECT client;
	HDC screen, scaled_dc;
	HBITMAP bitmap, scaled;
	int width, height, scaled_width, scaled_height, ok;

	if (!window) {
		snprintf(error, error_size, "Avernum 3 isn't running");
		return 0;
	}
	GetClientRect(window, &client);
	width = client.right;
	height = client.bottom;
	if (width <= 0 || height <= 0) {
		snprintf(error, error_size, "the game window is minimised");
		return 0;
	}
	capture.origin.x = 0;
	capture.origin.y = 0;
	ClientToScreen(window, &capture.origin);
	capture.thread = GetWindowThreadProcessId(window, NULL);

	screen = GetDC(NULL);
	capture.dc = CreateCompatibleDC(screen);
	bitmap = CreateCompatibleBitmap(screen, width, height);
	SelectObject(capture.dc, bitmap);
	PrintWindow(window, capture.dc, PW_CLIENTONLY | PW_RENDERFULLCONTENT);
	EnumThreadWindows(capture.thread, add_dialog, (LPARAM)&capture);

	scaled_width = width;
	scaled_height = height;
	if (max_width > 0 && width > max_width) {
		scaled_width = max_width;
		scaled_height = (int)((long long)height * max_width / width);
	}
	scaled_dc = CreateCompatibleDC(screen);
	scaled = CreateCompatibleBitmap(screen, scaled_width, scaled_height);
	SelectObject(scaled_dc, scaled);
	SetStretchBltMode(scaled_dc, HALFTONE);
	SetBrushOrgEx(scaled_dc, 0, 0, NULL);
	StretchBlt(scaled_dc, 0, 0, scaled_width, scaled_height, capture.dc, 0, 0, width, height, SRCCOPY);
	DeleteDC(scaled_dc);
	DeleteDC(capture.dc);
	ReleaseDC(NULL, screen);
	DeleteObject(bitmap);

	ok = encode_png(scaled, png, error, error_size);
	DeleteObject(scaled);
	return ok;
}
