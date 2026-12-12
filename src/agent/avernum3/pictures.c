/*
 * Pictures of the game, without changing what it shows.
 *
 * The AutoMap: the game draws it only while the inventory panel shows it. For
 * one full redraw the agent points the panel's surface and the window's DC at
 * bitmaps of its own and marks the AutoMap as shown, then puts all of it back.
 * The game's surface, its window and its record of the tiles it has drawn stay
 * as they were, and nothing on screen changes.
 *
 * The terrain area: the game draws it into a surface of its own and copies
 * that to the window, so the agent copies the surface as it was last drawn.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "avernum3.h"
#include "game.h"

/* Screen pixels the AutoMap's copy to the window doesn't reach keep this colour. */
#define UNDRAWN 0x00FE01FDu

static struct {
	int done;
	char error[160];
	int width, height;
	/* Rows of 3-byte BGR pixels, top row first. */
	unsigned char *pixels;
} result;

/*
 * The agent's bitmaps, kept between calls: the game's blit leaves bitmaps
 * selected in its own DCs, so they can't be deleted safely.
 */
static struct {
	HBITMAP bitmap;
	uint32_t *bits;
	int width, height;
} panel, screen, terrain;

/* Room beyond SURFACE_SIZE, left zero, in case the game reads further into a surface. */
static uint8_t surface[4 * SURFACE_SIZE];

static int make_bitmap(int width, int height, HBITMAP *bitmap, uint32_t **bits, int *have_width, int *have_height)
{
	BITMAPINFO info;

	if (*bitmap && *have_width == width && *have_height == height)
		return 1;
	memset(&info, 0, sizeof(info));
	info.bmiHeader.biSize = sizeof(info.bmiHeader);
	info.bmiHeader.biWidth = width;
	info.bmiHeader.biHeight = -height;
	info.bmiHeader.biPlanes = 1;
	info.bmiHeader.biBitCount = 32;
	info.bmiHeader.biCompression = BI_RGB;
	*bitmap = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, (void **)bits, NULL, 0);
	*have_width = width;
	*have_height = height;
	return *bitmap != NULL;
}

static void failed(const char *message)
{
	snprintf(result.error, sizeof(result.error), "%s", message);
}

/* Copies a rectangle of a 32-bit bitmap, stride pixels wide, into result. */
static void keep_pixels(const uint32_t *bits, int stride, int left, int top, int width, int height)
{
	int x, y;

	result.width = width;
	result.height = height;
	result.pixels = malloc((size_t)width * height * 3);
	if (!result.pixels) {
		failed("out of memory");
		return;
	}
	for (y = 0; y < height; y++) {
		for (x = 0; x < width; x++) {
			uint32_t pixel = bits[(top + y) * stride + left + x];
			unsigned char *out = result.pixels + ((size_t)y * width + x) * 3;

			out[0] = (unsigned char)pixel;
			out[1] = (unsigned char)(pixel >> 8);
			out[2] = (unsigned char)(pixel >> 16);
		}
	}
}

/* Copies the part of the screen bitmap that the AutoMap drew into result. */
static void crop(void)
{
	int left = SCREEN_WIDTH, top = SCREEN_HEIGHT, right = -1, bottom = -1, x, y;

	for (y = 0; y < SCREEN_HEIGHT; y++) {
		for (x = 0; x < SCREEN_WIDTH; x++) {
			if ((screen.bits[y * SCREEN_WIDTH + x] & 0xFFFFFF) == UNDRAWN)
				continue;
			if (x < left)
				left = x;
			if (x > right)
				right = x;
			if (y < top)
				top = y;
			if (y > bottom)
				bottom = y;
		}
	}
	if (right < 0) {
		failed("the game drew no AutoMap");
		return;
	}
	keep_pixels(screen.bits, SCREEN_WIDTH, left, top, right - left + 1, bottom - top + 1);
}

static void run_automap(void *unused)
{
	uint8_t *game_surface = (uint8_t *)(uintptr_t)GAME_U32(PANEL_SURFACE);
	uint8_t drawn[AUTOMAP_DRAWN_SIZE], flags[2], redraw;
	uint32_t window_dc;
	int16_t shown;
	BITMAP info;
	HDC screen_dc;
	HGDIOBJ previous;
	int i;

	(void)unused;
	result.done = 1;
	if (!at_main_loop()) {
		failed("the game isn't in its main loop; close the open dialog first");
		return;
	}
	if (!game_surface || IsBadReadPtr(game_surface, SURFACE_SIZE) ||
		!GetObjectW(*(HBITMAP *)(game_surface + SURFACE_BITMAP), sizeof(info), &info)) {
		failed("the game's panel surface isn't there");
		return;
	}
	if (!make_bitmap(info.bmWidth, info.bmHeight, &panel.bitmap, &panel.bits, &panel.width, &panel.height) ||
		!make_bitmap(SCREEN_WIDTH, SCREEN_HEIGHT, &screen.bitmap, &screen.bits, &screen.width, &screen.height)) {
		failed("can't create the bitmaps");
		return;
	}
	/* A surface like the game's, drawing into the agent's bitmap; the AutoMap goes over the panel's own graphics. */
	memcpy(surface, game_surface, SURFACE_SIZE);
	memcpy(surface + SURFACE_BITMAP, &panel.bitmap, sizeof(panel.bitmap));
	blit(game_surface, 0, 0, info.bmWidth, info.bmHeight, surface, 0, 0, info.bmWidth, info.bmHeight, 0, 0);
	for (i = 0; i < SCREEN_WIDTH * SCREEN_HEIGHT; i++)
		screen.bits[i] = UNDRAWN;
	GdiFlush();
	screen_dc = CreateCompatibleDC(NULL);
	previous = SelectObject(screen_dc, screen.bitmap);

	memcpy(drawn, (const void *)(uintptr_t)AUTOMAP_DRAWN, sizeof(drawn));
	memcpy(flags, (const void *)(uintptr_t)AUTOMAP_FLAGS, sizeof(flags));
	redraw = GAME_BYTE(AUTOMAP_REDRAW);
	shown = GAME_I16(AUTOMAP_SHOWN);
	window_dc = GAME_U32(WINDOW_DC);

	GAME_U32(PANEL_SURFACE) = (uint32_t)(uintptr_t)surface;
	GAME_U32(WINDOW_DC) = (uint32_t)(uintptr_t)screen_dc;
	GAME_I16(AUTOMAP_SHOWN) = 1;
	draw_automap(AUTOMAP_FULL_REDRAW);

	GAME_U32(PANEL_SURFACE) = (uint32_t)(uintptr_t)game_surface;
	GAME_U32(WINDOW_DC) = window_dc;
	GAME_I16(AUTOMAP_SHOWN) = shown;
	GAME_BYTE(AUTOMAP_REDRAW) = redraw;
	memcpy((void *)(uintptr_t)AUTOMAP_FLAGS, flags, sizeof(flags));
	memcpy((void *)(uintptr_t)AUTOMAP_DRAWN, drawn, sizeof(drawn));

	GdiFlush();
	SelectObject(screen_dc, previous);
	DeleteDC(screen_dc);
	crop();
}

static void run_terrain(void *unused)
{
	uint8_t *game_surface = (uint8_t *)(uintptr_t)GAME_U32(TERRAIN_SURFACE);
	BITMAP info;
	RECT view;

	(void)unused;
	result.done = 1;
	if (!game_surface || IsBadReadPtr(game_surface, SURFACE_SIZE) ||
		!GetObjectW(*(HBITMAP *)(game_surface + SURFACE_BITMAP), sizeof(info), &info)) {
		failed("the game's terrain surface isn't there");
		return;
	}
	if (!make_bitmap(info.bmWidth, info.bmHeight, &terrain.bitmap, &terrain.bits, &terrain.width, &terrain.height)) {
		failed("can't create the bitmap");
		return;
	}
	/* The game's blit copies its surface into a surface like it that holds the agent's bitmap. */
	memcpy(surface, game_surface, SURFACE_SIZE);
	memcpy(surface + SURFACE_BITMAP, &terrain.bitmap, sizeof(terrain.bitmap));
	blit(game_surface, 0, 0, info.bmWidth, info.bmHeight, surface, 0, 0, info.bmWidth, info.bmHeight, 0, 0);
	GdiFlush();
	/* The surface has a margin around the part that the terrain area shows. */
	memcpy(&view, (const void *)(uintptr_t)TERRAIN_VIEW, sizeof(view));
	view.left = max(view.left, 0);
	view.top = max(view.top, 0);
	view.right = min(view.right, info.bmWidth);
	view.bottom = min(view.bottom, info.bmHeight);
	if (view.right <= view.left || view.bottom <= view.top) {
		failed("the terrain area's rectangle is empty");
		return;
	}
	keep_pixels(terrain.bits, terrain.width, view.left, view.top, view.right - view.left, view.bottom - view.top);
}

/* The picture the current request takes: run_automap or run_terrain. */
static void (*picture_run)(void *);

static enum step_result picture_step(struct action *action)
{
	if (action->stage++ == 0) {
		input_call(picture_run, NULL);
		return STEP_WAIT;
	}
	if (!result.done) {
		fail(action, "the game didn't take the picture");
	} else if (result.error[0]) {
		fail(action, result.error);
	} else {
		struct buffer encoded = {0};

		json_key(action->out, "width");
		json_write_int(action->out, result.width);
		json_key(action->out, "height");
		json_write_int(action->out, result.height);
		buffer_puts(&encoded, "\"");
		buffer_base64(&encoded, result.pixels, (size_t)result.width * result.height * 3);
		buffer_puts(&encoded, "\"");
		json_key(action->out, "pixels");
		json_write_raw(action->out, encoded.data);
		buffer_free(&encoded);
		if (picture_run == run_automap)
			write_exploration(action->out);
		write_summary(action->out);
	}
	free(result.pixels);
	result.pixels = NULL;
	return STEP_DONE;
}

static int picture_begin(struct action *action, void (*run)(void *))
{
	int mode = GAME_I16(MODE);

	if (mode != MODE_OUTDOORS && mode != MODE_TOWN && mode != MODE_COMBAT) {
		fail(action, "no game is in progress");
		return 0;
	}
	if (top_dialog() >= 0) {
		fail(action, "a dialog is open; answer it with choose first");
		return 0;
	}
	if (!at_main_loop()) {
		fail(action, "the game is in a wait loop; try again, or press escape");
		return 0;
	}
	memset(&result, 0, sizeof(result));
	picture_run = run;
	action->step = picture_step;
	return 1;
}

int automap_begin(struct action *action)
{
	return picture_begin(action, run_automap);
}

int terrain_begin(struct action *action)
{
	return picture_begin(action, run_terrain);
}
