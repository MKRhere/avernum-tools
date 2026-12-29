/*
 * ddraw.dll's window for the games that draw with GDI: Avernum 1, 2 and 3 and
 * Blades of Avernum, in the Windows versions that GOG sells, which run on the
 * same engine.
 *
 * The game imports DirectDrawCreate from ddraw.dll and uses DirectDraw only to
 * switch the display to 800x600; main.zig makes that call fail, so the game
 * keeps the display as it is.
 *
 * The game draws with GDI to the device contexts of its main window and of its
 * dialogs, which are separate top-level windows. This DLL gives the game a
 * bitmap to draw each window to instead, and shows the bitmaps scaled. The main
 * window keeps 4:3. The game's "Avernum takes up full screen" setting chooses
 * between a borderless main window that covers the monitor and a normal
 * resizable one.
 *
 * "Game coordinates" are positions on the 800x600 desktop that the game is
 * told about, or in the client area of one of its windows. The "view" is the
 * part of the real main window that shows the game's desktop.
 */
#include <windows.h>
#include <string.h>

#include "gdi.h"
#include "hook.h"

#define GAME_WIDTH 800
#define GAME_HEIGHT 600
#define MAX_DIALOGS 16
#define MAX_CHILDREN 16
#define MAX_CURSORS 32

/* The size of the game's cursors on its 800x600 desktop. */
#define CURSOR_SIZE 32

/* The largest scale_denominator, which the height of the view being a multiple of 3 gives. */
#define MAX_STEP (GAME_HEIGHT / 3)

/* The width of a dialog's frame in pixels at 96 DPI, which the dialog's window style chooses. */
#define BORDER_WIDTH 1
#define DIALOG_FRAME_WIDTH 3

/* A change to the game's code, made only where the code holds the expected bytes. */
struct patch {
	DWORD address;
	size_t length;
	const char *expected;
	const char *replacement;
};

/* A routine of the game, and its first bytes, which the DLL checks before it calls it. */
struct routine {
	DWORD address;
	BYTE code[12];
};

/* Where a game keeps what its AutoMap uses, for the big AutoMap that Tab shows. */
struct automap_game {
	/* i16: MODE_OUTDOORS, MODE_TOWN or MODE_COMBAT while the party is playing. */
	DWORD mode;
	/* i32: the party's age in turns, which every move advances. */
	DWORD party_age;
	/* The inventory panel: a pointer to its surface, or its HBITMAP when panel_is_bitmap is set. */
	DWORD panel;
	BOOL panel_is_bitmap;
	/* Whether the game also writes the panel's pixels, through the table of row pointers at the start of its surface. */
	BOOL panel_rows;
	/* The device context that the game draws its main window through. */
	DWORD window_dc;
	/* i16: 1 while the panel shows the AutoMap. */
	DWORD shown;
	/* The record of drawn tiles, AUTOMAP_DRAWN_SIZE bytes. */
	DWORD drawn;
	/* The byte that makes the next showing of the AutoMap redraw all of it, and two bytes of flags. */
	DWORD redraw;
	DWORD flags;
	/*
	 * draw(mode) draws the AutoMap. blit(source, its rectangle, destination,
	 * its rectangle, raster, destination kind) copies between panels, which
	 * are surfaces or bitmaps as the panel is; raster 0 is a plain copy, and
	 * kind 0 a panel.
	 */
	struct routine draw;
	struct routine blit;
	/*
	 * The call to blit with which the routine that draws the panel's tabs
	 * copies the AutoMap to the window, or 0 when that routine draws the
	 * AutoMap again afterwards, as Avernum 3's does.
	 */
	DWORD panel_copy;
	/* The strips of the game's dialog frame, along the top and bottom and down the sides. */
	const char *frame_horizontal;
	const char *frame_vertical;
};

/*
 * Where a game identifies items with Item Lore, so that its message log can
 * name them. Each of the two routines that do it, for the get items window's
 * items and for the party's, writes a line that says only that some items were
 * identified, as the first one passes, and then marks each identified item with
 * mark(item, 1).
 */
struct item_lore {
	/* The routines, which both start with the same instructions. */
	DWORD window, party;
	BYTE start[6];
	/* In each routine, the call that writes its line and the call that marks an item. */
	DWORD window_line, party_line, window_mark, party_mark;
	/* The log function (text), and mark. */
	DWORD log, mark;
	/* A pointer to the item types, a type's size, and its name's place and size. */
	DWORD item_types, item_type_size, item_type_name, item_type_name_size;
	/* The creatures, for whose an item is: where they start, a creature's size, its name's place and size, and how many the party may have. */
	DWORD creatures, creature_size, creature_name, creature_name_size, party_size;
};

/*
 * Where a game refuses an item that a party member can't carry, so that its
 * message log can name the member. The routines that give a member an item
 * and equip one take the member first, and write the refusal with log(text,
 * flag): "Item is too heavy. (Weighs 45.0, Carrying 282/290 lbs)", and from
 * give also "Character has too many items.".
 */
struct carry_refusal {
	/* The routines, which both start with the same instructions. */
	DWORD give, equip;
	BYTE start[6];
	/* The calls that write the refusals: too heavy, in give and in equip, and too many items, in give. */
	DWORD give_heavy, equip_heavy, give_full;
	DWORD log;
	/* The creatures: where they start, a creature's size, its name's place and size, and how many the party may have. */
	DWORD creatures, creature_size, creature_name, creature_name_size, party_size;
};

/*
 * Where a game writes that it saved or loaded the game, so that its message
 * log can name the file: the calls that write "Save: Game saved." and "Load:
 * Save file loaded." with log(text), and the path of the file the game last
 * saved or loaded, in the system's code page.
 */
struct save_lines {
	DWORD saved, loaded;
	DWORD log;
	DWORD path, path_size;
};

/*
 * Where a game limits the party's gold, an i16. limit is the game's own limit,
 * limits are the instructions that pass it to clamp(low, high, value), and
 * additions are the calls to clamp for gold that has been added to. gift is
 * where the gold that comes with an item is added without a limit: mov eax,
 * [ebp + 0x1C]; add word ptr [gold], ax. An address is 0 for a place that a
 * game doesn't have, or that needs no change.
 */
struct gold {
	DWORD gold;
	DWORD limit, limits[3];
	DWORD clamp, additions[2];
	DWORD gift;
};

/* A routine to hook: its address and its first bytes, whole instructions that can run anywhere. */
struct hooked_routine {
	DWORD address;
	BYTE start[10];
	BYTE length;
};

/*
 * Where a game adds and completes quests, so that its message log can name
 * the quest, and tell a completed quest and its reward in one line.
 * set(quest, state, print) adds a quest (state 1) or completes it (state 0),
 * and writes "A quest has been added to your list." or "A quest has been
 * completed." with log(text, flag). The game's scripts are routines written
 * case by case, and each gives a quest's reward in the same call that
 * completes it, before or after: gold(amount, print) writes "You get 100
 * coins." with line(text..., amount, text), and experience(amount, print)
 * "You all gain experience. (150)", followed by "Garrick is now level 27!"
 * for each member who goes up a level, and reputation(change) "Your
 * reputation has just increased. (54)" with coloured_line(text..., amount,
 * text, colour). The character screen names the reputation with a word, such
 * as "Well Known", which changes every reputation_step points.
 */
struct quest_lines {
	/* The routines that complete quests. */
	const struct hooked_routine *scripts;
	size_t script_count;
	struct hooked_routine set, reputation_change;
	/* The calls that write the added quest, the completed quest, the gold, the experience, the level and the reputation lines. */
	DWORD added_line, completed_line, gold_line, experience_line, level_line, reputation_line;
	DWORD log, line, coloured_line;
	/* The party's reputation (i16), and the string resource of quest 0's name. */
	DWORD reputation, quest_names;
	/* The string resource of the reputation's word from 0, and how many points each word covers. */
	DWORD reputation_words, reputation_step;
};

/*
 * Where a game takes a click in Look, so that it can look at any tile that the
 * view shows. A tile is x and y as two signed bytes. The click handler tests
 * whether the click is in the view with point_in_rect(x, y, rect), then does
 * the same with the rectangle of each target. It writes what is at the target
 * to the message log, and then uses the target if adjacent(centre, tile)
 * returns 1 or distance(tile) at most 1.
 */
struct look_click {
	/* i16: SCREEN_LOOK while Look waits for a target. */
	DWORD screen;
	/* The targets, LOOK_TARGETS tiles, with x 0xFF in unused ones. */
	DWORD targets;
	/* The tile in the middle of the view. */
	DWORD centre;
	/* i16: 0 for the smaller view, and how many tiles from the middle each size of the view draws. */
	DWORD view_size;
	struct {
		BYTE smaller, larger;
	} outdoor_reach, town_reach;
	/* The terrain on each tile, by x and then y, with 96 tiles in each column outdoors and 64 in a town; 0 for a bare floor. */
	DWORD outdoor_terrain, town_terrain;
	/* The size of a terrain number. */
	DWORD terrain_size;
	/*
	 * tile_rect(rect, tile) gives the rectangle that the tile is drawn in,
	 * sight(x, y) returns above 1 for a tile that the view shows, and
	 * creature_at(tile) returns the number of the creature there, below 0 for
	 * none.
	 */
	struct routine tile_rect, sight, creature_at;
	/* The calls in the click handler, and what they call. */
	DWORD view_call, target_call, point_in_rect;
	DWORD adjacent_call, adjacent;
	DWORD distance_call, distance;
};

/*
 * Where a game keeps a town's items and takes a click that drops the item on
 * the pointer, so that the item can go into a container. An item in a
 * container is one of the town's items like any other, on the container's
 * tile and with ITEM_CONTAINED set.
 */
struct containers {
	/*
	 * terrain_record(record, terrain) fills in a terrain's record, with an i16
	 * at terrain_kind that says what the terrain is for, and one at item_height
	 * that says how many pixels above the floor items on it lie. A table_kind
	 * is a table, a counter, a bed or an altar.
	 */
	struct routine terrain_record;
	DWORD terrain_kind, container_kind, table_kind, item_height;
	/*
	 * The terrains' names, name_size apart. names is an address in Blades of
	 * Avernum, and in the other games an offset from the pointer at names_base.
	 * There, town_names are those of the town's own terrains, from TOWN_TERRAINS on.
	 */
	DWORD names_base, names, name_size, town_names;
	/* The number of the floor on each of the town's tiles, by x and then y, a byte each, and the floors' names, from names_base too, floor_name_size bytes each. */
	DWORD floors, floor_names, floor_name_size;
	/* crate_at(x, y) and barrel_at(x, y) return whether one stands on a tile. */
	struct routine crate_at, barrel_at;
	/*
	 * What the game goes by to offer an item that a party member is next to.
	 * present(member) returns whether the member is there and alive, and
	 * members is the first one's tile, with the others member_size apart, as
	 * their names are from member_names on.
	 * clear_path(from, to, light, walk) returns whether nothing is in the way,
	 * such as a wall, or with walk a window, a ledge or a tile that can't be
	 * entered. movement has a byte for each tile in the town, by x and then y,
	 * which says from which sides it can't be entered.
	 */
	struct routine present;
	DWORD members, member_size, member_names;
	struct routine clear_path;
	DWORD movement;
	/* The town's items: an i16 type, above 0 for an item, then the tile, the charges and the flags. */
	DWORD items, item_size, item_count;
	/* The item on the pointer, and whose it is: an i16, the party member's number, or above PARTY_SIZE for the item window's. */
	DWORD carried, carried_from;
	/* What the item window shows: a list of the items' numbers, ended by window_end, and the tile that they were looked for from. */
	DWORD window_items, window_item_size, window_end;
	DWORD window_tile;
	/* i16: 0 or more while the item window makes room for an item's description beside it. */
	DWORD window_description;
	/* The rectangles of the window's ITEM_WINDOW_CELLS cells, and an i16: how many times the list is scrolled by ITEM_WINDOW_SCROLL items. */
	DWORD window_cells, window_scroll;
	/* item_name(item, name, identified) writes an item's name, and takes this many of the item's DWORDs. */
	struct routine item_name;
	DWORD item_name_size;
	/* The log function (text, flag). */
	DWORD log;
	/* put_back(1) returns the item on the pointer to where it is from: one of the item window's to the end of what it shows. */
	struct routine put_back;
	/*
	 * describe(member, slot, item, flag) opens the dialog with an item's
	 * description. For the member PARTY_SIZE it describes the item passed, and
	 * leaves out the buttons for a member's other items.
	 */
	struct routine describe;
	/*
	 * Only for Blades of Avernum, whose click_window gives an item that is
	 * clicked to the active member, with give(member, item, print, 0) at
	 * give_call. In the other games it does that for a click with Control, and
	 * otherwise calls pick_up(-1, number, ITEM_FROM_WINDOW, 0), which copies
	 * one of the town's items to the pointer.
	 */
	struct routine pick_up;
	DWORD give_call, give;
	/* draw_view() draws the view, with the item window over it. */
	DWORD draw_view;
	/* The calls in the click handler, and what they call: click_window(x, y, control, acted, help) and drop(member, item, tile). */
	DWORD window_call, click_window;
	DWORD view_call;
	DWORD drop_call, drop;
	/* The call to how_many(most) with which the game asks how many of a stack to pick up, for a click with Control. */
	DWORD how_many_call, how_many;
	/*
	 * The call to click_inventory(x, y, control, acted, help, flag), which
	 * picks up the item that is clicked. The game sets the byte at acted when a
	 * click was an action, and in combat then moves on from a member with no
	 * action points left. Avernum 1 doesn't pass flag.
	 */
	DWORD inventory_call, click_inventory;
	/* spend(member, points) takes a member's action points in combat, and does nothing in town. */
	DWORD spend;
	/* The view's corner in the main window, which click_window's x and y are from. */
	POINT view;
	/*
	 * Only for Avernum 1, whose click_inventory takes a click with the right
	 * button as one with the left: the rectangles of the slots for worn items,
	 * and those of the pack's rows, PACK_RECTS for each row, and the pack's
	 * scroll bar, an HWND. active_member is an i16, and member_items are the
	 * first member's, the worn ones first, with the other members' member_size
	 * apart.
	 */
	DWORD worn_slots, pack_rows, pack_scroll, active_member, member_items;
};

/*
 * Where a game keeps the horses that the party can ride, for the items that
 * they carry. The horses are sets for the whole party, each with a number.
 */
struct horses {
	/* at(tile) returns the number of the horses on a tile, or -1. It leaves out those that the party is riding. */
	struct routine at;
	/* The records of the horses, record_size bytes each, with a byte at exists that is 1 for horses that the game has, and one at not_yours that is 1 for someone else's. */
	DWORD records, record_size, exists, not_yours;
	/* An i16, the number of the horses that the party is riding, or -1. */
	DWORD riding;
	/* The party's tile outdoors, x and y, and the rectangle that takes the clicks in the view. */
	DWORD party_tile, view_rect;
	/* Pointers to the stored items of STORED_TOWNS towns, STORED_TOWNS_BLOCK to each. */
	DWORD stored_towns;
	/* The item window's picture, 0 until load_picture(picture_id) has loaded it, and the number of the buttons' picture. */
	DWORD picture, picture_id, buttons_id;
	struct routine load_picture, free_picture;
	/* The calls with which the item window fills its picture with wood, outlines a cell and writes the three lines of a description, and what they call. */
	DWORD fill_call, outline_call, write_calls[3];
	struct routine fill, outline, write;
	/* write_plain(dc, left, top, right, bottom, text, 0, size) writes in the device context's own colour, without a shadow. */
	struct routine write_plain;
	/* A byte that is 1 once the party has taken an item from the window. */
	DWORD taken;
	/* mark_items() marks the town's tiles that have items on them. */
	struct routine mark_items;
	/* The routines that save, load and start a new game. */
	struct hooked_routine save, load, new_game;
};

/* What differs between the games. */
struct game {
	const char *main_class;
	const char *dialog_class;
	/* The patches for background play and for centring the interface. */
	const struct patch *patches;
	size_t patch_count;
	/* NULL for a game without the big AutoMap. */
	const struct automap_game *automap;
	/* NULL for a game whose Look only takes its own targets. */
	const struct look_click *look_click;
	/* NULL for a game that doesn't put items into containers, and otherwise used together with look_click. */
	const struct containers *containers;
	const struct gold *gold;
	/* NULL for a game without horses, or whose horses don't carry items. */
	const struct horses *horses;
	/* NULL for a game whose Item Lore lines the DLL leaves as they are. */
	const struct item_lore *item_lore;
	/* NULL for a game whose lines that refuse an item the DLL leaves as they are. */
	const struct carry_refusal *carry_refusal;
	/* NULL for a game whose save and load lines the DLL leaves as they are. */
	const struct save_lines *save_lines;
	/* NULL for a game whose quest and reward lines the DLL leaves as they are. */
	const struct quest_lines *quest_lines;
};

static const struct game *game;

/* A window of the game and the bitmap that the game draws it to. */
struct surface {
	HWND window;
	HDC dc;
	HBITMAP bitmap;
	/* The size of the client area in game coordinates. The bitmap is MAX_STEP larger each way. */
	SIZE size;
	/* The part of the real client area that shows the bitmap. */
	RECT area;
	/* The window rectangle of a dialog on the game's desktop. */
	RECT rect;
	/* The width of a dialog's frame on the game's desktop: BORDER_WIDTH or DIALOG_FRAME_WIDTH. */
	int frame;
	/* The number of GetDC calls on a dialog that the game hasn't released yet. */
	int dc_depth;
};

/* The area of main_surface is the view. */
static struct surface main_surface;
static struct surface dialogs[MAX_DIALOGS];

static WNDPROC game_proc;

/* TRUE while the main window is borderless and covers its monitor. */
static BOOL fullscreen = TRUE;

/* Where the resizable window was when the game last left that mode. Empty until then. */
static RECT windowed_rect;

/* view height / GAME_HEIGHT in lowest terms. */
static int scale_numerator = 1;
static int scale_denominator = 1;

/* The child windows of the game's windows, with their rectangles in game coordinates. */
static struct {
	HWND window;
	struct surface *parent;
	RECT rect;
} children[MAX_CHILDREN];
static int child_count;

/* The cursors that the game loaded from its resources, each with a copy at the scale of the game. */
static struct {
	HCURSOR cursor;
	LPCSTR name;
	HCURSOR scaled;
	int size;
} cursors[MAX_CURSORS];
static int cursor_count;

/* The cursor that the game last set. */
static HCURSOR game_cursor;

static struct surface *surface_of_window(HWND window)
{
	int i;

	if (!window)
		return NULL;
	if (window == main_surface.window)
		return &main_surface;
	for (i = 0; i < MAX_DIALOGS; i++)
		if (dialogs[i].window == window)
			return &dialogs[i];
	return NULL;
}

static struct surface *surface_of_dc(HDC dc)
{
	int i;

	if (!dc)
		return NULL;
	if (dc == main_surface.dc)
		return &main_surface;
	for (i = 0; i < MAX_DIALOGS; i++)
		if (dialogs[i].dc == dc)
			return &dialogs[i];
	return NULL;
}

static int greatest_common_divisor(int a, int b)
{
	while (b) {
		int remainder = a % b;

		a = b;
		b = remainder;
	}
	return a;
}

/* Fits the largest 4:3 rectangle in a main window client area of the passed size. */
static void set_view(int width, int height)
{
	RECT *view = &main_surface.area;
	int view_width, view_height, divisor;

	view_height = min(height, width * 3 / 4);
	/* A height that is a multiple of 3 has a whole 4:3 width. */
	view_height = max(view_height - view_height % 3, 3);
	view_width = view_height / 3 * 4;
	view->left = (width - view_width) / 2;
	view->top = (height - view_height) / 2;
	view->right = view->left + view_width;
	view->bottom = view->top + view_height;
	divisor = greatest_common_divisor(view_height, GAME_HEIGHT);
	scale_numerator = view_height / divisor;
	scale_denominator = GAME_HEIGHT / divisor;
}

static int scaled(int length)
{
	return length * scale_numerator / scale_denominator;
}

/* Converts a rectangle in a window's client area from game coordinates to real ones. */
static void to_real(const struct surface *surface, int *x, int *y, int *width, int *height)
{
	int right = scaled(*x + *width);
	int bottom = scaled(*y + *height);

	*x = scaled(*x);
	*y = scaled(*y);
	*width = right - *x;
	*height = bottom - *y;
	*x += surface->area.left;
	*y += surface->area.top;
}

/* Returns -1 for a position left of or above the area, which the game treats as outside its window. */
static int to_game_axis(int position, int area_start)
{
	position -= area_start;
	return position < 0 ? -1 : position * scale_denominator / scale_numerator;
}

/* Converts a point in a window's client area from real coordinates to game ones. */
static void to_game(const struct surface *surface, POINT *point)
{
	point->x = to_game_axis(point->x, surface->area.left);
	point->y = to_game_axis(point->y, surface->area.top);
}

/*
 * Draws the frame of a dialog around the client rectangle passed, as Windows'
 * classic look draws the frame of its window style. WS_BORDER is a line in
 * the window frame colour. WS_DLGFRAME is three raised lines: the light ones
 * on the top and left sides and the dark ones on the bottom and right.
 */
static void draw_dialog_frame(HDC dc, const struct surface *dialog, const RECT *client)
{
	static const int colours[DIALOG_FRAME_WIDTH][2] = {
		{COLOR_3DLIGHT, COLOR_3DDKSHADOW},
		{COLOR_3DHILIGHT, COLOR_3DSHADOW},
		{COLOR_3DFACE, COLOR_3DFACE},
	};
	int width = dialog->area.left, line;

	if (dialog->frame != DIALOG_FRAME_WIDTH) {
		FillRect(dc, client, GetSysColorBrush(COLOR_WINDOWFRAME));
		return;
	}
	for (line = 0; line < DIALOG_FRAME_WIDTH; line++) {
		int outer = width * line / DIALOG_FRAME_WIDTH, inner = width * (line + 1) / DIALOG_FRAME_WIDTH;
		int thickness = inner - outer;
		RECT ring = *client, side;
		HBRUSH light = GetSysColorBrush(colours[line][0]), dark = GetSysColorBrush(colours[line][1]);

		if (thickness <= 0)
			continue;
		InflateRect(&ring, -outer, -outer);
		SetRect(&side, ring.left, ring.top, ring.right, ring.top + thickness);
		FillRect(dc, &side, light);
		SetRect(&side, ring.left, ring.top, ring.left + thickness, ring.bottom);
		FillRect(dc, &side, light);
		SetRect(&side, ring.left, ring.bottom - thickness, ring.right, ring.bottom);
		FillRect(dc, &side, dark);
		SetRect(&side, ring.right - thickness, ring.top, ring.right, ring.bottom);
		FillRect(dc, &side, dark);
	}
}

/*
 * Shows a rectangle of a window's bitmap, passed in game coordinates.
 * NULL shows all of it and fills the rest of the window.
 */
static void present(struct surface *surface, const RECT *changed)
{
	int step = scale_denominator;
	const RECT *area = &surface->area;
	RECT whole, source;
	int x, y, width, height;
	HDC dc;

	/*
	 * A source rectangle on multiples of scale_denominator maps to whole real
	 * pixels, so a partial update puts each pixel where a full update puts it.
	 * The spare pixels of the bitmap let the last multiple lie past the client
	 * area.
	 */
	SetRect(&whole, 0, 0, (surface->size.cx + step - 1) / step * step, (surface->size.cy + step - 1) / step * step);
	source = whole;
	if (changed) {
		source.left = max(changed->left, 0) / step * step;
		source.top = max(changed->top, 0) / step * step;
		source.right = min((changed->right + step - 1) / step * step, whole.right);
		source.bottom = min((changed->bottom + step - 1) / step * step, whole.bottom);
		if (source.left >= source.right || source.top >= source.bottom)
			return;
	}
	x = source.left;
	y = source.top;
	width = source.right - source.left;
	height = source.bottom - source.top;
	to_real(surface, &x, &y, &width, &height);

	dc = GetDC(surface->window);
	if (!changed) {
		RECT client;

		GetClientRect(surface->window, &client);
		ExcludeClipRect(dc, area->left, area->top, area->right, area->bottom);
		/* Black bars around the view, and a dialog's frame. */
		if (surface == &main_surface)
			FillRect(dc, &client, GetStockObject(BLACK_BRUSH));
		else
			draw_dialog_frame(dc, surface, &client);
		SelectClipRgn(dc, NULL);
	}
	/* The spare pixels of the bitmap are not part of the window. */
	IntersectClipRect(dc, area->left, area->top, area->right, area->bottom);
	if (step == 1) {
		/* A whole-number scale repeats each pixel. */
		SetStretchBltMode(dc, COLORONCOLOR);
	} else {
		/* Other scales are smoothed, because repeating some pixels more often than others distorts text. */
		SetStretchBltMode(dc, HALFTONE);
		SetBrushOrgEx(dc, 0, 0, NULL);
		if (changed) {
			/*
			 * Smoothing blends neighbouring pixels. The rectangle is stretched
			 * with a margin, clipped to the part that changed, so that its edge
			 * pixels blend with the same neighbours as in a full update.
			 */
			IntersectClipRect(dc, x, y, x + width, y + height);
			source.left = max(source.left - step, 0);
			source.top = max(source.top - step, 0);
			source.right = min(source.right + step, whole.right);
			source.bottom = min(source.bottom + step, whole.bottom);
			x = source.left;
			y = source.top;
			width = source.right - source.left;
			height = source.bottom - source.top;
			to_real(surface, &x, &y, &width, &height);
		}
	}
	StretchBlt(dc, x, y, width, height, surface->dc, source.left, source.top,
		source.right - source.left, source.bottom - source.top, SRCCOPY);
	ReleaseDC(surface->window, dc);
}

/* Shows what the game drew to a window's bitmap since the last call. */
static void flush(HDC dc)
{
	struct surface *surface = surface_of_dc(dc);
	RECT bounds;

	if (surface && (GetBoundsRect(dc, &bounds, DCB_RESET) & DCB_SET))
		present(surface, &bounds);
}

/* Gives a window a bitmap for a client area of the passed size. The bitmap starts black. */
static void size_surface(struct surface *surface, int width, int height)
{
	BITMAPINFO info = {0};
	HBITMAP previous = surface->bitmap;

	info.bmiHeader.biSize = sizeof(info.bmiHeader);
	info.bmiHeader.biWidth = width + MAX_STEP;
	info.bmiHeader.biHeight = -(height + MAX_STEP);
	info.bmiHeader.biPlanes = 1;
	info.bmiHeader.biBitCount = 32;
	if (!surface->dc)
		surface->dc = CreateCompatibleDC(NULL);
	surface->bitmap = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, NULL, NULL, 0);
	SelectObject(surface->dc, surface->bitmap);
	if (previous)
		DeleteObject(previous);
	/* GDI then records the bounding rectangle of everything drawn, which flush reads. */
	SetBoundsRect(surface->dc, NULL, DCB_ENABLE | DCB_RESET);
	surface->size.cx = width;
	surface->size.cy = height;
}

/* Sets a device context to the attributes of one that GetDC has just returned. */
static void reset_dc(HDC dc)
{
	SelectObject(dc, GetStockObject(SYSTEM_FONT));
	SelectObject(dc, GetStockObject(BLACK_PEN));
	SelectObject(dc, GetStockObject(WHITE_BRUSH));
	SelectClipRgn(dc, NULL);
	SetTextColor(dc, RGB(0, 0, 0));
	SetBkColor(dc, RGB(255, 255, 255));
	SetBkMode(dc, OPAQUE);
	SetROP2(dc, R2_COPYPEN);
	SetStretchBltMode(dc, BLACKONWHITE);
	SetTextAlign(dc, TA_LEFT | TA_TOP);
	SetMapMode(dc, MM_TEXT);
	MoveToEx(dc, 0, 0, NULL);
}

/* Moves a child of one of the game's windows to a rectangle in game coordinates and remembers the rectangle. */
static BOOL place_child(struct surface *parent, HWND window, int x, int y, int width, int height, BOOL repaint)
{
	int i;

	for (i = 0; i < child_count && children[i].window != window; i++)
		;
	if (i < MAX_CHILDREN) {
		children[i].window = window;
		children[i].parent = parent;
		SetRect(&children[i].rect, x, y, x + width, y + height);
		if (i == child_count)
			child_count++;
	}
	to_real(parent, &x, &y, &width, &height);
	return MoveWindow(window, x, y, width, height, repaint);
}

/* Moves the children of a window to where its area now shows them. */
static void place_children(struct surface *parent)
{
	int i;

	for (i = 0; i < child_count; i++) {
		const RECT *rect = &children[i].rect;
		int x = rect->left, y = rect->top;
		int width = rect->right - rect->left, height = rect->bottom - rect->top;

		if (children[i].parent != parent)
			continue;
		to_real(parent, &x, &y, &width, &height);
		MoveWindow(children[i].window, x, y, width, height, TRUE);
	}
}

static void forget_children(struct surface *parent)
{
	int i = 0;

	while (i < child_count) {
		if (children[i].parent == parent)
			children[i] = children[--child_count];
		else
			i++;
	}
}

/*
 * Sizes and moves the real window of a dialog to match its rectangle on the
 * game's desktop. The real window draws the dialog's frame around the bitmap.
 */
static void place_dialog(struct surface *dialog)
{
	const RECT *view = &main_surface.area;
	int border = max(scaled(dialog->frame), 1);
	int width = scaled(dialog->size.cx), height = scaled(dialog->size.cy);
	POINT position;

	position.x = view->left + scaled(dialog->rect.left);
	position.y = view->top + scaled(dialog->rect.top);
	ClientToScreen(main_surface.window, &position);
	SetRect(&dialog->area, border, border, border + width, border + height);
	SetWindowPos(dialog->window, NULL, position.x, position.y, width + 2 * border, height + 2 * border,
		SWP_NOZORDER | SWP_NOACTIVATE);
	place_children(dialog);
}

static void place_dialogs(void)
{
	int i;

	for (i = 0; i < MAX_DIALOGS; i++)
		if (dialogs[i].window)
			place_dialog(&dialogs[i]);
}

/* Applies a window rectangle that the game chose for a dialog. */
static void set_dialog_rect(struct surface *dialog, int x, int y, int width, int height)
{
	int client_width = max(width - 2 * dialog->frame, 1), client_height = max(height - 2 * dialog->frame, 1);

	SetRect(&dialog->rect, x, y, x + width, y + height);
	if (!dialog->bitmap || dialog->size.cx != client_width || dialog->size.cy != client_height)
		size_surface(dialog, client_width, client_height);
	place_dialog(dialog);
}

static void release_dialog(struct surface *dialog)
{
	static const struct surface empty;

	forget_children(dialog);
	DeleteDC(dialog->dc);
	DeleteObject(dialog->bitmap);
	*dialog = empty;
}

/* Shows a cursor that the game loaded, at the scale of the game. */
static void show_cursor(HCURSOR game_loaded)
{
	int size = max(scaled(CURSOR_SIZE), 1);
	HCURSOR cursor = game_loaded, stale = NULL;
	int i;

	for (i = 0; i < cursor_count; i++) {
		if (cursors[i].cursor != game_loaded)
			continue;
		if (cursors[i].size != size) {
			stale = cursors[i].scaled;
			cursors[i].scaled = LoadImageA(GetModuleHandleA(NULL), cursors[i].name, IMAGE_CURSOR, size, size, 0);
			cursors[i].size = size;
		}
		if (cursors[i].scaled)
			cursor = cursors[i].scaled;
		break;
	}
	SetCursor(cursor);
	/* The copy at the previous scale may have been the cursor on screen until now. */
	if (stale)
		DestroyCursor(stale);
}

/* Shows the cursor that the game last set, at the scale of the game. */
static void show_game_cursor(void)
{
	show_cursor(game_cursor);
}

/* The game's pointer, the sword: cursor resource 120, the one it sets first (Avernum 1 0x40B0AB, Avernum 3 0x409580). */
#define POINTER_CURSOR 120

static HCURSOR pointer_cursor(void)
{
	int i;

	for (i = 0; i < cursor_count; i++)
		if (IS_INTRESOURCE(cursors[i].name) && (UINT_PTR)cursors[i].name == POINTER_CURSOR)
			return cursors[i].cursor;
	return NULL;
}

/* Returns how much larger a window with the passed style is than its client area. */
static SIZE frame_size(DWORD style)
{
	RECT rect = {0, 0, 0, 0};
	SIZE size;

	AdjustWindowRectExForDpi(&rect, style, FALSE, 0, GetDpiForWindow(main_surface.window));
	size.cx = rect.right - rect.left;
	size.cy = rect.bottom - rect.top;
	return size;
}

/* Returns a window rectangle centred in the work area, with the largest whole-number scale that fits. */
static RECT default_windowed_rect(const RECT *work)
{
	SIZE frame = frame_size(WS_OVERLAPPEDWINDOW);
	int work_width = work->right - work->left, work_height = work->bottom - work->top;
	int factor = min((work_width - frame.cx) / GAME_WIDTH, (work_height - frame.cy) / GAME_HEIGHT);
	int width, height;
	RECT rect;

	factor = max(factor, 1);
	width = GAME_WIDTH * factor + frame.cx;
	height = GAME_HEIGHT * factor + frame.cy;
	rect.left = work->left + (work_width - width) / 2;
	rect.top = work->top + (work_height - height) / 2;
	rect.right = rect.left + width;
	rect.bottom = rect.top + height;
	return rect;
}

static void set_fullscreen(BOOL enable)
{
	HWND window = main_surface.window;
	MONITORINFO monitor;
	DWORD style = GetWindowLongA(window, GWL_STYLE);
	RECT rect;

	if (enable == fullscreen)
		return;
	monitor.cbSize = sizeof(monitor);
	GetMonitorInfoA(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor);
	if (enable) {
		GetWindowRect(window, &windowed_rect);
		rect = monitor.rcMonitor;
	} else if (IsRectEmpty(&windowed_rect)) {
		rect = default_windowed_rect(&monitor.rcWork);
	} else {
		rect = windowed_rect;
	}
	fullscreen = enable;
	/* The main window is disabled while one of the game's dialogs is open, which is when the setting changes. */
	style = (style & (WS_VISIBLE | WS_DISABLED)) | WS_CLIPCHILDREN | (enable ? WS_POPUP : WS_OVERLAPPEDWINDOW);
	SetWindowLongA(window, GWL_STYLE, style);
	SetWindowPos(window, NULL, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
		SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

/* Changes the window rectangle that the user is dragging so that the client area is 4:3. */
static void keep_aspect(WPARAM edge, RECT *rect)
{
	SIZE frame = frame_size(GetWindowLongA(main_surface.window, GWL_STYLE));
	int width = rect->right - rect->left - frame.cx;
	int height = rect->bottom - rect->top - frame.cy;

	if (edge != WMSZ_TOP && edge != WMSZ_BOTTOM)
		height = width * 3 / 4;
	/* A height that is a multiple of 3 has a whole 4:3 width. */
	height = max(height - height % 3, 3);
	width = height / 3 * 4;
	if (edge == WMSZ_LEFT || edge == WMSZ_TOPLEFT || edge == WMSZ_BOTTOMLEFT)
		rect->left = rect->right - width - frame.cx;
	else
		rect->right = rect->left + width + frame.cx;
	if (edge == WMSZ_TOP || edge == WMSZ_TOPLEFT || edge == WMSZ_TOPRIGHT)
		rect->top = rect->bottom - height - frame.cy;
	else
		rect->bottom = rect->top + height + frame.cy;
}

/*
 * The mouse wheel. The game's window procedure has no case for WM_MOUSEWHEEL.
 * Its lists (the message log, the inventory, the shop and the character info
 * lists) scroll with child scrollbars that send it WM_VSCROLL, so the wheel
 * sends the same for the list under the pointer. The item window has arrows
 * that the game draws, and a notch of the wheel scrolls it as far as a click on
 * one of them.
 */
static BOOL over_item_window(POINT point);
static BOOL scroll_items(int steps);

/* The scrollbar last scrolled, or NULL for the item window. */
static HWND wheel_scrollbar;
/* Wheel movement in 1/WHEEL_DELTA lines that hasn't made a whole line yet. */
static int wheel_rest;

/* The visible scrollbar of the list under a point in game coordinates: the nearest one at or right of the point whose height spans it. */
static HWND scrollbar_at(const struct surface *surface, POINT point)
{
	HWND best = NULL;
	int best_distance = 0, i;
	char name[16];

	for (i = 0; i < child_count; i++) {
		const RECT *rect = &children[i].rect;
		int distance = max(rect->left - point.x, 0);

		if (children[i].parent != surface || point.y < rect->top || point.y >= rect->bottom || point.x >= rect->right)
			continue;
		if (!IsWindowVisible(children[i].window) || !GetClassNameA(children[i].window, name, sizeof(name)) ||
			lstrcmpiA(name, "ScrollBar") != 0)
			continue;
		if (!best || distance < best_distance) {
			best = children[i].window;
			best_distance = distance;
		}
	}
	return best;
}

/* Returns FALSE if no list is under the pointer. */
static BOOL scroll_wheel(struct surface *surface, WPARAM wparam, LPARAM lparam)
{
	POINT point = {(short)LOWORD(lparam), (short)HIWORD(lparam)};
	int delta = GET_WHEEL_DELTA_WPARAM(wparam), count;
	UINT lines = 3, up = SB_LINEUP, down = SB_LINEDOWN;
	HWND scrollbar;
	BOOL items;

	ScreenToClient(surface->window, &point);
	to_game(surface, &point);
	/* The item window can be level with the inventory's scrollbar, so it goes first. */
	items = surface == &main_surface && over_item_window(point);
	scrollbar = items ? NULL : scrollbar_at(surface, point);
	if (!items && !scrollbar)
		return FALSE;
	if (scrollbar != wheel_scrollbar) {
		wheel_scrollbar = scrollbar;
		wheel_rest = 0;
	}
	SystemParametersInfoA(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
	if (items) {
		lines = 1;
	} else if (lines == WHEEL_PAGESCROLL) {
		lines = 1;
		up = SB_PAGEUP;
		down = SB_PAGEDOWN;
	}
	wheel_rest += delta * (int)lines;
	count = wheel_rest / WHEEL_DELTA;
	wheel_rest -= count * WHEEL_DELTA;
	/* A positive delta is the wheel turned away from the user, which scrolls up. */
	if (items) {
		scroll_items(-count);
		return TRUE;
	}
	for (; count > 0; count--)
		SendMessageA(surface->window, WM_VSCROLL, up, (LPARAM)scrollbar);
	for (; count < 0; count++)
		SendMessageA(surface->window, WM_VSCROLL, down, (LPARAM)scrollbar);
	return TRUE;
}

/*
 * The big AutoMap. Tab shows the game's AutoMap enlarged over the game, and
 * Tab, Escape or a click hides it. The game draws its AutoMap into the
 * inventory panel and copies that to its window, but only while the panel
 * shows the AutoMap. For one full redraw the DLL points the panel and the
 * game's window DC at bitmaps of its own and marks the AutoMap as shown, then
 * puts all of it back, so the game's panel, its window and its record of drawn
 * tiles stay as they were (docs/avernum3/agent.md, "The AutoMap"). The games
 * on Avernum 3's engine share this code, at addresses of their own
 * (struct automap_game).
 */
#define MODE_OUTDOORS 10
#define MODE_TOWN 20
#define MODE_COMBAT 30
#define AUTOMAP_DRAWN_SIZE 512
#define AUTOMAP_FULL_REDRAW 10
/* Draws the tiles not drawn yet, copies the AutoMap to the window and draws the party's markers on it. */
#define AUTOMAP_UPDATE 5
/* The game's surfaces: at least this many bytes, with the table of row pointers at +0 and the HBITMAP at +8. */
#define GAME_SURFACE_SIZE 0x7C
#define GAME_SURFACE_ROWS 0
#define GAME_SURFACE_BITMAP 8
/* Pixels of the screen bitmap that the AutoMap doesn't reach keep this colour. */
#define UNDRAWN 0x00FE01FD
/* The share of the view the big AutoMap may fill, in tenths. */
#define AUTOMAP_SHARE 9
/* The frame of the game's dialogs is 14 pixels thick, with its strips repeated along their length. */
#define FRAME_THICKNESS 14

typedef void (__cdecl *draw_automap_function)(int mode);
typedef void (__cdecl *game_blit_function)(void *, int, int, int, int, void *, int, int, int, int, int, int);

static struct {
	BOOL available;
	BOOL shown;
	/* A click that hid the map; its button-up doesn't reach the game either. */
	BOOL swallow_button_up;
	LONG age;
	/* The AutoMap as last drawn, cropped, and the bitmap its DC started with. */
	HDC dc;
	HBITMAP bitmap;
	HGDIOBJ dc_bitmap;
	DWORD *bits;
	int width, height;
	/*
	 * What the game draws into: a copy of its panel surface, the panel's
	 * pixels with a table of pointers to their rows, and a screen in place of
	 * its window.
	 */
	BYTE surface[4 * GAME_SURFACE_SIZE];
	HBITMAP panel, screen;
	BYTE *panel_bits;
	BYTE **panel_rows;
	DWORD *screen_bits;
	int panel_width, panel_height;
} automap;

/* A strip of the dialog frame, loaded from the game's folder. */
struct frame_strip {
	BOOL tried;
	HDC dc;
	SIZE size;
};

static struct frame_strip frame_horizontal, frame_vertical;

/* file is relative to the game's folder. */
/* file is an ASCII path in the game's folder, such as "Data\\G842.bmp". */
static BOOL load_frame_strip(struct frame_strip *strip, const char *file)
{
	wchar_t path[MAX_PATH];
	wchar_t *slash;
	HBITMAP bitmap;
	BITMAP info;
	size_t i;

	if (strip->tried)
		return strip->dc != NULL;
	strip->tried = TRUE;
	/* The game's folder, from the path of its executable. */
	if (!GetModuleFileNameW(NULL, path, MAX_PATH) || !(slash = wcsrchr(path, L'\\')) ||
		(size_t)(slash + 1 - path) + strlen(file) >= MAX_PATH)
		return FALSE;
	for (i = 0; file[i]; i++)
		slash[1 + i] = (wchar_t)(unsigned char)file[i];
	slash[1 + i] = L'\0';
	bitmap = LoadImageW(NULL, path, IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_CREATEDIBSECTION);
	if (!bitmap || !GetObjectW(bitmap, sizeof(info), &info))
		return FALSE;
	strip->dc = CreateCompatibleDC(NULL);
	SelectObject(strip->dc, bitmap);
	strip->size.cx = info.bmWidth;
	strip->size.cy = info.bmHeight;
	return TRUE;
}

/*
 * Draws a strip along a rectangle of the real client area, repeated along its
 * length every scaled(length of the strip) pixels, as the game repeats it.
 */
static void draw_frame_strip(HDC dc, const struct frame_strip *strip, const RECT *rect, BOOL horizontal)
{
	int length = horizontal ? rect->right - rect->left : rect->bottom - rect->top;
	int source_length = horizontal ? strip->size.cx : strip->size.cy;
	int segment = max(scaled(source_length), 1), position;

	for (position = 0; position < length; position += segment) {
		int piece = min(segment, length - position);
		int source_piece = max(piece * source_length / segment, 1);

		if (horizontal)
			StretchBlt(dc, rect->left + position, rect->top, piece, rect->bottom - rect->top,
				strip->dc, 0, 0, source_piece, strip->size.cy, SRCCOPY);
		else
			StretchBlt(dc, rect->left, rect->top + position, rect->right - rect->left, piece,
				strip->dc, 0, 0, strip->size.cx, source_piece, SRCCOPY);
	}
}

static BOOL check_routine(const struct routine *routine)
{
	BYTE *base = (BYTE *)GetModuleHandleW(NULL);
	IMAGE_NT_HEADERS *headers = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
	BYTE *code = (BYTE *)(DWORD_PTR)routine->address;

	return code >= base && code + sizeof(routine->code) <= base + headers->OptionalHeader.SizeOfImage &&
		memcmp(code, routine->code, sizeof(routine->code)) == 0;
}

/* A top-down DIB section of depth bits per pixel. */
static HBITMAP create_dib(int width, int height, int depth, void **bits)
{
	BITMAPINFO info = {0};

	info.bmiHeader.biSize = sizeof(info.bmiHeader);
	info.bmiHeader.biWidth = width;
	info.bmiHeader.biHeight = -height;
	info.bmiHeader.biPlanes = 1;
	info.bmiHeader.biBitCount = (WORD)depth;
	return CreateDIBSection(NULL, &info, DIB_RGB_COLORS, bits, NULL, 0);
}

static BOOL playing(void)
{
	short mode = *(volatile short *)(DWORD_PTR)game->automap->mode;

	return mode == MODE_OUTDOORS || mode == MODE_TOWN || mode == MODE_COMBAT;
}

/* Has the game draw its AutoMap into automap.bitmap. */
static BOOL render_automap(void)
{
	const struct automap_game *map = game->automap;
	DWORD panel = *(volatile DWORD *)(DWORD_PTR)map->panel, own_panel;
	BYTE drawn[AUTOMAP_DRAWN_SIZE], flags[2], redraw;
	DWORD window_dc;
	short shown;
	HBITMAP panel_bitmap;
	BITMAP info;
	HDC screen_dc;
	HGDIOBJ previous;
	int left = GAME_WIDTH, top = GAME_HEIGHT, right = -1, bottom = -1, x, y;

	if (!automap.available || !playing() || !panel)
		return FALSE;
	if (map->panel_is_bitmap) {
		panel_bitmap = (HBITMAP)(DWORD_PTR)panel;
	} else {
		if (IsBadReadPtr((void *)(DWORD_PTR)panel, GAME_SURFACE_SIZE))
			return FALSE;
		panel_bitmap = *(HBITMAP *)(DWORD_PTR)(panel + GAME_SURFACE_BITMAP);
	}
	if (!GetObjectA(panel_bitmap, sizeof(info), &info))
		return FALSE;
	/* The game's blit leaves bitmaps selected in its own device contexts, so these are kept, not deleted. */
	if (!automap.panel || automap.panel_width != info.bmWidth || automap.panel_height != info.bmHeight) {
		/* A game that writes the pixels itself needs them in the format of its own panel. */
		automap.panel = create_dib(info.bmWidth, info.bmHeight, map->panel_rows ? info.bmBitsPixel : 32,
			(void **)&automap.panel_bits);
		automap.panel_width = info.bmWidth;
		automap.panel_height = info.bmHeight;
		if (automap.panel && map->panel_rows) {
			int stride = (info.bmWidth * info.bmBitsPixel + 31) / 32 * 4;

			if (automap.panel_rows)
				HeapFree(GetProcessHeap(), 0, automap.panel_rows);
			automap.panel_rows = HeapAlloc(GetProcessHeap(), 0, info.bmHeight * sizeof(*automap.panel_rows));
			for (y = 0; automap.panel_rows && y < info.bmHeight; y++)
				automap.panel_rows[y] = automap.panel_bits + y * stride;
		}
	}
	if (!automap.screen)
		automap.screen = create_dib(GAME_WIDTH, GAME_HEIGHT, 32, (void **)&automap.screen_bits);
	if (!automap.panel || !automap.screen || (map->panel_rows && !automap.panel_rows))
		return FALSE;

	/*
	 * The DLL's bitmap, or a surface like the game's that draws into it, with
	 * a copy of the panel's own graphics for the AutoMap to go over.
	 */
	if (map->panel_is_bitmap) {
		own_panel = (DWORD)(DWORD_PTR)automap.panel;
	} else {
		memcpy(automap.surface, (const void *)(DWORD_PTR)panel, GAME_SURFACE_SIZE);
		memcpy(automap.surface + GAME_SURFACE_BITMAP, &automap.panel, sizeof(automap.panel));
		if (map->panel_rows)
			memcpy(automap.surface + GAME_SURFACE_ROWS, &automap.panel_rows, sizeof(automap.panel_rows));
		own_panel = (DWORD)(DWORD_PTR)automap.surface;
	}
	((game_blit_function)(DWORD_PTR)map->blit.address)((void *)(DWORD_PTR)panel, 0, 0, info.bmWidth, info.bmHeight,
		(void *)(DWORD_PTR)own_panel, 0, 0, info.bmWidth, info.bmHeight, 0, 0);
	for (x = 0; x < GAME_WIDTH * GAME_HEIGHT; x++)
		automap.screen_bits[x] = UNDRAWN;
	GdiFlush();
	screen_dc = CreateCompatibleDC(NULL);
	previous = SelectObject(screen_dc, automap.screen);

	memcpy(drawn, (const void *)(DWORD_PTR)map->drawn, sizeof(drawn));
	memcpy(flags, (const void *)(DWORD_PTR)map->flags, sizeof(flags));
	redraw = *(volatile BYTE *)(DWORD_PTR)map->redraw;
	shown = *(volatile short *)(DWORD_PTR)map->shown;
	window_dc = *(volatile DWORD *)(DWORD_PTR)map->window_dc;

	*(volatile DWORD *)(DWORD_PTR)map->panel = own_panel;
	*(volatile DWORD *)(DWORD_PTR)map->window_dc = (DWORD)(DWORD_PTR)screen_dc;
	*(volatile short *)(DWORD_PTR)map->shown = 1;
	((draw_automap_function)(DWORD_PTR)map->draw.address)(AUTOMAP_FULL_REDRAW);

	*(volatile DWORD *)(DWORD_PTR)map->panel = panel;
	*(volatile DWORD *)(DWORD_PTR)map->window_dc = window_dc;
	*(volatile short *)(DWORD_PTR)map->shown = shown;
	*(volatile BYTE *)(DWORD_PTR)map->redraw = redraw;
	memcpy((void *)(DWORD_PTR)map->flags, flags, sizeof(flags));
	memcpy((void *)(DWORD_PTR)map->drawn, drawn, sizeof(drawn));

	GdiFlush();
	SelectObject(screen_dc, previous);
	DeleteDC(screen_dc);

	/* The AutoMap is the part of the screen that the game's copy to its window reached. */
	for (y = 0; y < GAME_HEIGHT; y++) {
		for (x = 0; x < GAME_WIDTH; x++) {
			if ((automap.screen_bits[y * GAME_WIDTH + x] & 0xFFFFFF) == UNDRAWN)
				continue;
			left = min(left, x);
			right = max(right, x);
			top = min(top, y);
			bottom = max(bottom, y);
		}
	}
	if (right < 0)
		return FALSE;
	if (!automap.dc) {
		automap.dc = CreateCompatibleDC(NULL);
		automap.dc_bitmap = GetCurrentObject(automap.dc, OBJ_BITMAP);
	}
	/* Outdoors and in town the AutoMap has different sizes. */
	if (automap.bitmap && (automap.width != right - left + 1 || automap.height != bottom - top + 1)) {
		SelectObject(automap.dc, automap.dc_bitmap);
		DeleteObject(automap.bitmap);
		automap.bitmap = NULL;
	}
	if (!automap.bitmap) {
		automap.width = right - left + 1;
		automap.height = bottom - top + 1;
		automap.bitmap = create_dib(automap.width, automap.height, 32, (void **)&automap.bits);
		if (!automap.bitmap)
			return FALSE;
		SelectObject(automap.dc, automap.bitmap);
	}
	for (y = 0; y < automap.height; y++)
		memcpy(automap.bits + y * automap.width, automap.screen_bits + (top + y) * GAME_WIDTH + left,
			automap.width * sizeof(DWORD));
	automap.age = *(volatile LONG *)(DWORD_PTR)map->party_age;
	return TRUE;
}

/*
 * The big AutoMap has a window of its own, owned by the main window and placed
 * over the view, as the game's dialogs are. Being a separate window, it isn't
 * touched when the game redraws the main window under it, and it covers the
 * main window's scrollbars. It never takes the focus, so keys still reach the
 * game.
 */
#define MAP_WINDOW_CLASS "Avernum Tools AutoMap"

static HINSTANCE module_instance;
static HWND map_window;

/* Draws the frame and the AutoMap into a device context the size of the map window. */
static void draw_map_window(HDC dc, int width, int height)
{
	int border = max(scaled(FRAME_THICKNESS), 1);
	RECT frame, side;

	SetRect(&frame, 0, 0, width, height);
	if (load_frame_strip(&frame_horizontal, game->automap->frame_horizontal) &&
		load_frame_strip(&frame_vertical, game->automap->frame_vertical)) {
		/* The frame is smoothed like the rest of the screen; the AutoMap inside isn't. */
		SetStretchBltMode(dc, HALFTONE);
		SetBrushOrgEx(dc, 0, 0, NULL);
		SetRect(&side, 0, 0, width, border);
		draw_frame_strip(dc, &frame_horizontal, &side, TRUE);
		SetRect(&side, 0, height - border, width, height);
		draw_frame_strip(dc, &frame_horizontal, &side, TRUE);
		SetRect(&side, 0, border, border, height - border);
		draw_frame_strip(dc, &frame_vertical, &side, FALSE);
		SetRect(&side, width - border, border, width, height - border);
		draw_frame_strip(dc, &frame_vertical, &side, FALSE);
	} else {
		FillRect(dc, &frame, GetStockObject(BLACK_BRUSH));
	}
	SetStretchBltMode(dc, COLORONCOLOR);
	StretchBlt(dc, border, border, width - 2 * border, height - 2 * border,
		automap.dc, 0, 0, automap.width, automap.height, SRCCOPY);
}

/* Sizes the map window to a whole-number scale of the AutoMap and centres it on the view. */
static void place_map_window(void)
{
	const RECT *area = &main_surface.area;
	int area_width = area->right - area->left, area_height = area->bottom - area->top;
	int border = max(scaled(FRAME_THICKNESS), 1);
	int factor, width, height;
	POINT origin;

	if (!map_window || !automap.bitmap)
		return;
	/* A whole number of real pixels for each AutoMap pixel keeps its tiles sharp. */
	factor = min((area_width * AUTOMAP_SHARE / 10 - 2 * border) / automap.width,
		(area_height * AUTOMAP_SHARE / 10 - 2 * border) / automap.height);
	factor = max(factor, 1);
	width = automap.width * factor + 2 * border;
	height = automap.height * factor + 2 * border;
	origin.x = area->left + (area_width - width) / 2;
	origin.y = area->top + (area_height - height) / 2;
	ClientToScreen(main_surface.window, &origin);
	SetWindowPos(map_window, NULL, origin.x, origin.y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
}

static void show_automap(BOOL show);
static LRESULT handle_click(HWND window, UINT message, WPARAM keys, LPARAM position);
static void update_saddlebags(void);

static LRESULT CALLBACK map_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
	switch (message) {
	case WM_PAINT: {
		PAINTSTRUCT paint;
		HDC dc = BeginPaint(window, &paint), buffer = CreateCompatibleDC(dc);
		RECT client;
		HBITMAP bitmap;
		HGDIOBJ previous;

		/* Drawn off screen first and copied in one go, so the map doesn't flicker. */
		GetClientRect(window, &client);
		bitmap = CreateCompatibleBitmap(dc, client.right, client.bottom);
		previous = SelectObject(buffer, bitmap);
		draw_map_window(buffer, client.right, client.bottom);
		BitBlt(dc, 0, 0, client.right, client.bottom, buffer, 0, 0, SRCCOPY);
		SelectObject(buffer, previous);
		DeleteObject(bitmap);
		DeleteDC(buffer);
		EndPaint(window, &paint);
		return 0;
	}
	case WM_ERASEBKGND:
		return TRUE;
	case WM_MOUSEACTIVATE:
		return MA_NOACTIVATE;
	case WM_SETCURSOR:
		/* The pointer, whatever the game last set for the view under the map, such as the arrows for walking. */
		if (pointer_cursor()) {
			show_cursor(pointer_cursor());
			return TRUE;
		}
		SetCursor(LoadCursorA(NULL, (LPCSTR)IDC_ARROW));
		return TRUE;
	case WM_LBUTTONDOWN:
	case WM_RBUTTONDOWN:
		/* The button-up then reaches the main window, which keeps it from the game. */
		automap.swallow_button_up = TRUE;
		show_automap(FALSE);
		return 0;
	default:
		break;
	}
	return DefWindowProcA(window, message, wparam, lparam);
}

static BOOL create_map_window(void)
{
	WNDCLASSA window_class = {0};

	if (map_window)
		return TRUE;
	window_class.lpfnWndProc = map_window_proc;
	window_class.hInstance = module_instance;
	window_class.lpszClassName = MAP_WINDOW_CLASS;
	RegisterClassA(&window_class);
	map_window = CreateWindowExA(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, MAP_WINDOW_CLASS, NULL, WS_POPUP,
		0, 0, 0, 0, main_surface.window, NULL, module_instance, NULL);
	return map_window != NULL;
}

static void show_automap(BOOL show)
{
	if (show) {
		if (!create_map_window() || !render_automap())
			return;
		automap.shown = TRUE;
		place_map_window();
		ShowWindow(map_window, SW_SHOWNOACTIVATE);
		InvalidateRect(map_window, NULL, FALSE);
	} else {
		automap.shown = FALSE;
		if (map_window)
			ShowWindow(map_window, SW_HIDE);
	}
}

/*
 * The game draws the party's markers on the window only, never into the
 * panel. When Avernum 1 or 2 repaints its window, the routine that draws the
 * panel's tabs copies the panel over the AutoMap and its markers, and nothing
 * draws them again until the party moves. Avernum 3's routine draws the
 * AutoMap again after that copy; with the call redirected here, theirs does
 * too.
 */
static void __cdecl copy_panel(void *source, int left, int top, int right, int bottom,
	void *destination, int destination_left, int destination_top, int destination_right, int destination_bottom,
	int raster, int kind)
{
	const struct automap_game *map = game->automap;

	((game_blit_function)(DWORD_PTR)map->blit.address)(source, left, top, right, bottom,
		destination, destination_left, destination_top, destination_right, destination_bottom, raster, kind);
	if (playing())
		((draw_automap_function)(DWORD_PTR)map->draw.address)(AUTOMAP_UPDATE);
}

/* Whether the game has a call instruction (E8 and an offset) to target at address. */
static BOOL calls(DWORD address, DWORD target)
{
	BYTE *base = (BYTE *)GetModuleHandleW(NULL);
	IMAGE_NT_HEADERS *headers = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
	BYTE *code = (BYTE *)(DWORD_PTR)address;
	LONG offset;

	if (code < base || code + 5 > base + headers->OptionalHeader.SizeOfImage || code[0] != 0xE8)
		return FALSE;
	memcpy(&offset, code + 1, sizeof(offset));
	return address + 5 + offset == target;
}

/* Points a call instruction at replacement, if it calls target. */
static void redirect_call(DWORD address, DWORD target, void *replacement)
{
	BYTE *code = (BYTE *)(DWORD_PTR)address;
	DWORD protection;
	LONG offset;

	if (!calls(address, target))
		return;
	offset = (LONG)((DWORD)(DWORD_PTR)replacement - (address + 5));
	VirtualProtect(code + 1, sizeof(offset), PAGE_EXECUTE_READWRITE, &protection);
	memcpy(code + 1, &offset, sizeof(offset));
	VirtualProtect(code + 1, sizeof(offset), protection, &protection);
	FlushInstructionCache(GetCurrentProcess(), code, 5);
}

/* After the game has handled a key or a timer while the map is shown: redraws the map if the game moved on. */
static void refresh_automap(BOOL always)
{
	if (!automap.shown)
		return;
	if (!playing()) {
		show_automap(FALSE);
		return;
	}
	if (!always && *(volatile LONG *)(DWORD_PTR)game->automap->party_age == automap.age)
		return;
	if (render_automap()) {
		/* Outdoors and in town the AutoMap has different sizes. */
		place_map_window();
		InvalidateRect(map_window, NULL, FALSE);
	}
}

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
	struct surface *surface = surface_of_window(window);

	if (!surface)
		return CallWindowProcA(game_proc, window, message, wparam, lparam);
	if (surface == &main_surface)
		update_saddlebags();

	/*
	 * F11 switches between the two window modes until the game next applies its
	 * own setting. The game has no use for the key; keys go to a dialog while
	 * one is open, so any of its windows takes it. Bit 30 marks auto-repeat.
	 */
	if (message == WM_KEYDOWN && wparam == VK_F11) {
		if (!(lparam & (1 << 30)))
			set_fullscreen(!fullscreen);
		return 0;
	}
	if (message == WM_MOUSEWHEEL && scroll_wheel(surface, wparam, lparam))
		return 0;
	if (surface == &main_surface && automap.available) {
		/* TranslateMessage also makes a '\t' character of Tab, which the game has no use for either. */
		if (message == WM_KEYDOWN && wparam == VK_TAB) {
			if (!(lparam & (1 << 30)))
				show_automap(!automap.shown);
			return 0;
		}
		if (message == WM_CHAR && wparam == '\t')
			return 0;
		if (automap.shown && message == WM_KEYDOWN && wparam == VK_ESCAPE) {
			show_automap(FALSE);
			return 0;
		}
		/* A click hides the map rather than acting on the game under it. */
		if (automap.shown && (message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN)) {
			automap.swallow_button_up = TRUE;
			show_automap(FALSE);
			return 0;
		}
		if (automap.swallow_button_up && (message == WM_LBUTTONUP || message == WM_RBUTTONUP)) {
			automap.swallow_button_up = FALSE;
			return 0;
		}
		/* Other keys still reach the game, so the party can walk with the map shown. */
		if (automap.shown && (message == WM_KEYDOWN || message == WM_CHAR || message == WM_TIMER)) {
			LRESULT result = CallWindowProcA(game_proc, window, message, wparam, lparam);

			refresh_automap(message != WM_TIMER);
			return result;
		}
	}
	if (message >= WM_MOUSEFIRST && message <= WM_MBUTTONDBLCLK) {
		POINT point = {(short)LOWORD(lparam), (short)HIWORD(lparam)};

		to_game(surface, &point);
		lparam = MAKELPARAM(point.x, point.y);
		if (surface == &main_surface && (message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN))
			return handle_click(window, message, wparam, lparam);
	} else if (message == WM_PAINT) {
		/* The game repaints the bitmap. present then repaints the whole real window. */
		LRESULT result = CallWindowProcA(game_proc, window, message, wparam, lparam);

		present(surface, NULL);
		return result;
	} else if (message == WM_SETCURSOR && (HWND)wparam == window && LOWORD(lparam) == HTCLIENT && game_cursor) {
		/*
		 * The game's window classes have no cursor, so the cursor of the window
		 * frame or of a child would stay after the pointer returns to the
		 * client area. This also applies a new scale to the cursor.
		 */
		show_game_cursor();
		return TRUE;
	} else if (surface == &main_surface) {
		if (message == WM_SIZE && wparam != SIZE_MINIMIZED) {
			set_view(LOWORD(lparam), HIWORD(lparam));
			place_children(surface);
			place_dialogs();
			if (automap.shown)
				place_map_window();
		} else if (message == WM_MOVE) {
			place_dialogs();
			if (automap.shown)
				place_map_window();
		} else if (message == WM_SIZING) {
			keep_aspect(wparam, (RECT *)lparam);
			return TRUE;
		}
	} else if (message == WM_ERASEBKGND) {
		/* The game lets Windows erase its dialogs with the white brush of their window class. */
		PatBlt(surface->dc, 0, 0, surface->size.cx, surface->size.cy, WHITENESS);
		return TRUE;
	} else if (message == WM_NCDESTROY) {
		LRESULT result = CallWindowProcA(game_proc, window, message, wparam, lparam);

		release_dialog(surface);
		return result;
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

static BOOL is_class(LPCSTR class_name, LPCSTR expected)
{
	return !IS_INTRESOURCE(class_name) && lstrcmpiA(class_name, expected) == 0;
}

static HWND create_main_window(DWORD ex_style, LPCSTR class_name, LPCSTR title, DWORD style,
	HWND parent, HMENU menu, HINSTANCE instance, void *param)
{
	MONITORINFO monitor;
	POINT primary = {0, 0};
	const RECT *rect = &monitor.rcMonitor;

	monitor.cbSize = sizeof(monitor);
	GetMonitorInfoA(MonitorFromPoint(primary, MONITOR_DEFAULTTOPRIMARY), &monitor);
	set_view(rect->right - rect->left, rect->bottom - rect->top);
	size_surface(&main_surface, GAME_WIDTH, GAME_HEIGHT);
	/*
	 * The window stays hidden until the game shows it, which is after the game
	 * has read its settings and chosen between the two window modes.
	 * WS_CLIPCHILDREN keeps present off the scrollbars.
	 */
	style = (style & ~(WS_CAPTION | WS_VISIBLE)) | WS_CLIPCHILDREN;
	main_surface.window = CreateWindowExA(ex_style, class_name, title, style, rect->left, rect->top,
		rect->right - rect->left, rect->bottom - rect->top, parent, menu, instance, param);
	return main_surface.window;
}

static HWND create_dialog(DWORD ex_style, LPCSTR class_name, LPCSTR title, DWORD style,
	int x, int y, int width, int height, HMENU menu, HINSTANCE instance, void *param)
{
	struct surface *dialog = NULL;
	HWND window;
	int i;

	for (i = 0; i < MAX_DIALOGS && !dialog; i++)
		if (!dialogs[i].window)
			dialog = &dialogs[i];
	/*
	 * The game creates its dialogs without an owner. With the main window as
	 * their owner they stay above it and don't get a taskbar button of their
	 * own, so a dialog can't end up hidden behind the disabled main window.
	 * The DLL draws the frame that the style asks for.
	 */
	window = CreateWindowExA(ex_style, class_name, title, (style & ~WS_CAPTION) | WS_CLIPCHILDREN, 0, 0, 0, 0,
		main_surface.window, menu, instance, param);
	if (dialog && window) {
		dialog->window = window;
		dialog->frame = (style & WS_DLGFRAME) ? DIALOG_FRAME_WIDTH : BORDER_WIDTH;
		set_dialog_rect(dialog, x, y, width, height);
	}
	return window;
}

/*
 * Gives a text box the font that an edit control has at 96 DPI when the game
 * doesn't set one, at the scale of the game. That font is the bold 16 pixel
 * System font. The game has one text box at a time.
 */
static void set_edit_font(HWND edit)
{
	static HFONT font;

	if (font)
		DeleteObject(font);
	font = CreateFontA(scaled(16), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
		OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, "System");
	SendMessageA(edit, WM_SETFONT, (WPARAM)font, FALSE);
}

static HWND create_window(DWORD ex_style, LPCSTR class_name, LPCSTR title, DWORD style,
	int x, int y, int width, int height, HWND parent, HMENU menu, HINSTANCE instance, void *param)
{
	struct surface *parent_surface;

	if (!main_surface.window && is_class(class_name, game->main_class))
		return create_main_window(ex_style, class_name, title, style, parent, menu, instance, param);
	if (main_surface.window && is_class(class_name, game->dialog_class))
		return create_dialog(ex_style, class_name, title, style, x, y, width, height, menu, instance, param);
	parent_surface = surface_of_window(parent);
	if (parent_surface && (style & WS_CHILD)) {
		HWND child = CreateWindowExA(ex_style, class_name, title, style, 0, 0, 0, 0,
			parent, menu, instance, param);

		place_child(parent_surface, child, x, y, width, height, FALSE);
		if (is_class(class_name, "edit"))
			set_edit_font(child);
		return child;
	}
	return CreateWindowExA(ex_style, class_name, title, style, x, y, width, height,
		parent, menu, instance, param);
}

/*
 * The game lays out a dialog by creating a Windows dialog from a template and
 * reading the positions of its controls, in pixels. The layout only comes out
 * as the game's artwork expects at 96 DPI, so the template dialog is created
 * DPI-unaware, and the game is told the dialog base units of 96 DPI.
 */
static HWND WINAPI hooked_CreateDialogParamA(HINSTANCE instance, LPCSTR name, HWND parent, DLGPROC proc, LPARAM param)
{
	DPI_AWARENESS_CONTEXT previous = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_UNAWARE);
	HWND dialog = CreateDialogParamA(instance, name, parent, proc, param);

	SetThreadDpiAwarenessContext(previous);
	return dialog;
}

static LONG WINAPI hooked_GetDialogBaseUnits(void)
{
	DPI_AWARENESS_CONTEXT previous = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_UNAWARE);
	LONG units = GetDialogBaseUnits();

	SetThreadDpiAwarenessContext(previous);
	return units;
}

/*
 * The game creates and sizes a dialog's window from the dialog procedure of
 * the template dialog, which Windows calls DPI-unaware. The windows that this
 * DLL makes are never DPI-unaware.
 */
static HWND WINAPI hooked_CreateWindowExA(DWORD ex_style, LPCSTR class_name, LPCSTR title, DWORD style,
	int x, int y, int width, int height, HWND parent, HMENU menu, HINSTANCE instance, void *param)
{
	DPI_AWARENESS_CONTEXT previous = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	HWND window = create_window(ex_style, class_name, title, style, x, y, width, height,
		parent, menu, instance, param);

	SetThreadDpiAwarenessContext(previous);
	return window;
}

static BOOL move_window(HWND window, int x, int y, int width, int height, BOOL repaint)
{
	struct surface *surface = surface_of_window(window);
	struct surface *parent;

	if (surface == &main_surface) {
		/*
		 * The game places its main window from its "Avernum takes up full
		 * screen" setting: over the desktop when on, and 800x600 in size,
		 * 20 pixels above the centre of the desktop, when off. On the 800x600
		 * desktop that the game is told about, only y differs.
		 */
		set_fullscreen(y >= 0);
		return TRUE;
	}
	if (surface) {
		set_dialog_rect(surface, x, y, width, height);
		return TRUE;
	}
	parent = surface_of_window(GetParent(window));
	if (parent && (GetWindowLongA(window, GWL_STYLE) & WS_CHILD))
		return place_child(parent, window, x, y, width, height, repaint);
	return MoveWindow(window, x, y, width, height, repaint);
}

static BOOL WINAPI hooked_MoveWindow(HWND window, int x, int y, int width, int height, BOOL repaint)
{
	DPI_AWARENESS_CONTEXT previous = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	BOOL result = move_window(window, x, y, width, height, repaint);

	SetThreadDpiAwarenessContext(previous);
	return result;
}

static BOOL WINAPI hooked_ShowWindow(HWND window, int command)
{
	struct surface *surface = surface_of_window(window);
	BOOL result = ShowWindow(window, command);

	/* A newly shown window has no content until the first WM_PAINT. */
	if (surface)
		present(surface, NULL);
	return result;
}

/*
 * The game sizes its main window and centres its dialogs from the rectangle of
 * the desktop window, so it is told that the desktop is 800x600 and that the
 * main window covers it.
 */
static BOOL WINAPI hooked_GetWindowRect(HWND window, RECT *rect)
{
	struct surface *surface = surface_of_window(window);

	if (surface == &main_surface || window == GetDesktopWindow())
		return SetRect(rect, 0, 0, GAME_WIDTH, GAME_HEIGHT);
	if (surface)
		return CopyRect(rect, &surface->rect);
	return GetWindowRect(window, rect);
}

static BOOL WINAPI hooked_GetClientRect(HWND window, RECT *rect)
{
	struct surface *surface = surface_of_window(window);

	if (surface)
		return SetRect(rect, 0, 0, surface->size.cx, surface->size.cy);
	return GetClientRect(window, rect);
}

static BOOL WINAPI hooked_ScreenToClient(HWND window, POINT *point)
{
	struct surface *surface = surface_of_window(window);
	BOOL result = ScreenToClient(window, point);

	if (surface)
		to_game(surface, point);
	return result;
}

/*
 * Converts a rectangle in a window's client area from game coordinates to real
 * ones. A rectangle that covers the client area becomes NULL, which is the
 * whole real window with its black bars. The game validates the client area of
 * its main window during cutscenes that don't handle messages; if the bars
 * stayed invalid, a paint message would stay pending and Windows would treat
 * the game as not responding.
 */
static const RECT *client_rect_to_real(const struct surface *surface, const RECT *rect, RECT *converted)
{
	int x, y, width, height;

	if (!rect || (rect->left <= 0 && rect->top <= 0 && rect->right >= surface->size.cx && rect->bottom >= surface->size.cy))
		return NULL;
	x = rect->left;
	y = rect->top;
	width = rect->right - rect->left;
	height = rect->bottom - rect->top;
	to_real(surface, &x, &y, &width, &height);
	SetRect(converted, x, y, x + width, y + height);
	return converted;
}

static BOOL WINAPI hooked_InvalidateRect(HWND window, const RECT *rect, BOOL erase)
{
	struct surface *surface = surface_of_window(window);
	RECT converted;

	if (surface)
		rect = client_rect_to_real(surface, rect, &converted);
	return InvalidateRect(window, rect, erase);
}

static BOOL WINAPI hooked_ValidateRect(HWND window, const RECT *rect)
{
	struct surface *surface = surface_of_window(window);
	RECT converted;

	if (surface)
		rect = client_rect_to_real(surface, rect, &converted);
	return ValidateRect(window, rect);
}

/*
 * The game keeps the device context of its main window for as long as it runs.
 * For a dialog it gets one for each piece of drawing, at times while it holds
 * another, and expects each to start with default attributes. A dialog has one
 * bitmap and so one device context, whose attributes are saved for the outer
 * user and reset for the inner one.
 */
static HDC WINAPI hooked_GetDC(HWND window)
{
	struct surface *surface = surface_of_window(window);

	if (!surface)
		return GetDC(window);
	if (surface != &main_surface) {
		SaveDC(surface->dc);
		surface->dc_depth++;
		reset_dc(surface->dc);
	}
	return surface->dc;
}

static int WINAPI hooked_ReleaseDC(HWND window, HDC dc)
{
	struct surface *surface = surface_of_dc(dc);

	if (!surface)
		return ReleaseDC(window, dc);
	if (surface->dc_depth > 0) {
		RestoreDC(dc, -1);
		surface->dc_depth--;
	}
	return 1;
}

/* The game calls DeleteDC on the device context of a dialog after it has released it. */
static BOOL WINAPI hooked_DeleteDC(HDC dc)
{
	if (surface_of_dc(dc))
		return TRUE;
	return DeleteDC(dc);
}

static HCURSOR WINAPI hooked_LoadCursorA(HINSTANCE instance, LPCSTR name)
{
	HCURSOR cursor = LoadCursorA(instance, name);
	int i;

	/* A cursor without an instance is a system cursor, which Windows already sizes for the display. */
	if (!instance || !cursor)
		return cursor;
	for (i = 0; i < cursor_count && cursors[i].cursor != cursor; i++)
		;
	if (i == cursor_count && cursor_count < MAX_CURSORS) {
		cursors[i].cursor = cursor;
		cursors[i].name = name;
		cursor_count++;
	}
	return cursor;
}

static HCURSOR WINAPI hooked_SetCursor(HCURSOR cursor)
{
	HCURSOR previous = game_cursor;

	game_cursor = cursor;
	show_game_cursor();
	return previous;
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
	BYTE *base = (BYTE *)GetModuleHandleW(NULL);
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
 * Background play. When its window loses focus, the game clears its active
 * byte, which some of its timers need, and DirectSound mutes its sound
 * buffers, which the game creates without DSBCAPS_GLOBALFOCUS. Each game has
 * one patch for each.
 *
 * Centring. The game draws its 780x579 interface at offsets that it sets when
 * it places its main window: (10, 5) when the window covers the desktop, which
 * the DLL says is 800x600, and (11, 11) when it doesn't. Neither centres the
 * interface. The patches make both (10, 10), which leaves 10 pixels on the
 * left, the right and the top, and 11 at the bottom. The game draws its title
 * screen 10 pixels above and to the left of the offsets, so it then fills the
 * picture.
 *
 * The party's markers in combat. Avernum 1, 2 and 3 leave the markers off the
 * AutoMap in combat, though the code that draws them also places them then:
 * in town on each member's tile, and outdoors on the party's. The patches
 * take out the jump past it. Blades of Avernum has no such jump.
 */
static const struct patch avernum1_patches[] = {
	/* mov dword ptr [ebp - 0x3C], 0xE2: the sound buffer flags; 0x80E2 adds DSBCAPS_GLOBALFOCUS. */
	{0x4096C3, 7, "\xC7\x45\xC4\xE2\x00\x00\x00", "\xC7\x45\xC4\xE2\x80\x00\x00"},
	/*
	 * mov byte ptr [0xDE98E1], 0 when the main window is deactivated; writing
	 * 1 keeps the game active. The byte's only readers are the timers that run
	 * AutoCombat (0x40DDF0) and 0x42ABF0.
	 */
	{0x40A7A9, 7, "\xC6\x05\xE1\x98\xDE\x00\x00", "\xC6\x05\xE1\x98\xDE\x00\x01"},
	/* mov word ptr [0x47BFD0], 11: both offsets when the main window doesn't cover the desktop. */
	{0x425A7F, 9, "\x66\xC7\x05\xD0\xBF\x47\x00\x0B\x00", "\x66\xC7\x05\xD0\xBF\x47\x00\x0A\x00"},
	/* add eax, 5; mov word ptr [0x47BFD0], ax: the y offset when it covers the desktop. */
	{0x425AC3, 9, "\x83\xC0\x05\x66\xA3\xD0\xBF\x47\x00", "\x83\xC0\x0A\x66\xA3\xD0\xBF\x47\x00"},
	/* test al, al; jne past the party's markers, after the call that tells whether the game is in combat. */
	{0x463991, 8, "\x84\xC0\x0F\x85\xBA\x01\x00\x00", "\x84\xC0\x90\x90\x90\x90\x90\x90"},
	/*
	 * cmp byte ptr [ebp + 0xC], 0; jne to the end, past "Get: No items nearby.":
	 * where the item window's routine finds no items, for a container instead
	 * of the party's surroundings. The jump goes to 0x43690E, which opens the
	 * window.
	 */
	{0x436960, 6, "\x80\x7D\x0C\x00\x75\x0B", "\x80\x7D\x0C\x00\x75\xA8"},
};

static const struct patch avernum2_patches[] = {
	/* The sound buffer flags, as in Avernum 1. */
	{0x40B693, 7, "\xC7\x45\xC4\xE2\x00\x00\x00", "\xC7\x45\xC4\xE2\x80\x00\x00"},
	/* mov byte ptr [0x766495], 0. The byte's only readers are the timers that run AutoCombat (0x410070) and 0x406480. */
	{0x40C774, 7, "\xC6\x05\x95\x64\x76\x00\x00", "\xC6\x05\x95\x64\x76\x00\x01"},
	/* The offsets, as in Avernum 1. */
	{0x4010BF, 9, "\x66\xC7\x05\x88\xE4\x48\x00\x0B\x00", "\x66\xC7\x05\x88\xE4\x48\x00\x0A\x00"},
	{0x401106, 9, "\x83\xC0\x05\x66\xA3\x88\xE4\x48\x00", "\x83\xC0\x0A\x66\xA3\x88\xE4\x48\x00"},
	/* The party's markers in combat, as in Avernum 1. */
	{0x46E697, 8, "\x84\xC0\x0F\x85\xC2\x01\x00\x00", "\x84\xC0\x90\x90\x90\x90\x90\x90"},
	/* The item window for an empty container, as in Avernum 1, opened from 0x443551. */
	{0x4435A1, 6, "\x80\x7D\x0C\x00\x75\x0B", "\x80\x7D\x0C\x00\x75\xAA"},
};

static const struct patch avernum3_patches[] = {
	/* The sound buffer flags, as in Avernum 1. */
	{0x401FA3, 7, "\xC7\x45\xC4\xE2\x00\x00\x00", "\xC7\x45\xC4\xE2\x80\x00\x00"},
	/*
	 * mov byte ptr [0x4B4278], 0. The byte's only readers are the timers that
	 * start the next music track, creatures' random speech and AutoCombat.
	 */
	{0x408DF7, 7, "\xC6\x05\x78\x42\x4B\x00\x00", "\xC6\x05\x78\x42\x4B\x00\x01"},
	/* The offsets, as in Avernum 1. */
	{0x42C3DF, 9, "\x66\xC7\x05\xBC\x42\x4B\x00\x0B\x00", "\x66\xC7\x05\xBC\x42\x4B\x00\x0A\x00"},
	{0x42C426, 9, "\x83\xC0\x05\x66\xA3\xBC\x42\x4B\x00", "\x83\xC0\x0A\x66\xA3\xBC\x42\x4B\x00"},
	/* The party's markers in combat, as in Avernum 1. */
	{0x49DEE5, 8, "\x84\xC0\x0F\x85\xC4\x01\x00\x00", "\x84\xC0\x90\x90\x90\x90\x90\x90"},
	/* The item window for an empty container, as in Avernum 1, opened from 0x4454BC. */
	{0x445510, 6, "\x80\x7D\x0C\x00\x75\x0B", "\x80\x7D\x0C\x00\x75\xA6"},
};

static const struct patch blades_patches[] = {
	/* The sound buffer flags, as in Avernum 1. */
	{0x40B253, 7, "\xC7\x45\xC4\xE2\x00\x00\x00", "\xC7\x45\xC4\xE2\x80\x00\x00"},
	/*
	 * mov byte ptr [0xBACA38], 0. The byte's only readers are the timers that
	 * run 0x40AA40, 0x440890 and AutoCombat (0x410030).
	 */
	{0x40C347, 7, "\xC6\x05\x38\xCA\xBA\x00\x00", "\xC6\x05\x38\xCA\xBA\x00\x01"},
	/*
	 * Blades of Avernum's offsets are (0, 0) when its main window covers the
	 * desktop, and (11, 11) when it doesn't. In the second case it adds -12 to
	 * them while it draws its title screen or takes a click on it, so that the
	 * title screen fills the window but for a pixel. The patches make the game
	 * take the second case's branches in both cases, with 10 and -10.
	 *
	 * cmp byte ptr [0xBACA64], 0 ("Blades of Avernum takes up full screen");
	 * jne to the offsets for covering the desktop. The jump goes to the next
	 * instruction.
	 */
	{0x42BB16, 9, "\x80\x3D\x64\xCA\xBA\x00\x00\x75\x17", "\x80\x3D\x64\xCA\xBA\x00\x00\x75\x00"},
	/* mov word ptr [0xBACA7C], 11: both offsets. */
	{0x42BB1F, 9, "\x66\xC7\x05\x7C\xCA\xBA\x00\x0B\x00", "\x66\xC7\x05\x7C\xCA\xBA\x00\x0A\x00"},
	/* cmp byte ptr [0xBACA64], 0; jne past push -12; call 0x4735A0, which sets the addition. */
	{0x42C460, 11, "\x80\x3D\x64\xCA\xBA\x00\x00\x75\x08\x6A\xF4", "\x80\x3D\x64\xCA\xBA\x00\x00\x75\x00\x6A\xF6"},
	{0x42CEA0, 11, "\x80\x3D\x64\xCA\xBA\x00\x00\x75\x08\x6A\xF4", "\x80\x3D\x64\xCA\xBA\x00\x00\x75\x00\x6A\xF6"},
	{0x46D193, 11, "\x80\x3D\x64\xCA\xBA\x00\x00\x75\x08\x6A\xF4", "\x80\x3D\x64\xCA\xBA\x00\x00\x75\x00\x6A\xF6"},
	{0x46E317, 11, "\x80\x3D\x64\xCA\xBA\x00\x00\x75\x08\x6A\xF4", "\x80\x3D\x64\xCA\xBA\x00\x00\x75\x00\x6A\xF6"},
	/* cmp byte ptr [0xBACA64], 0; jne past push 0; call 0x4735A0, which sets the addition back to 0. */
	{0x42CE26, 9, "\x80\x3D\x64\xCA\xBA\x00\x00\x75\x08", "\x80\x3D\x64\xCA\xBA\x00\x00\x75\x00"},
	{0x42D05F, 9, "\x80\x3D\x64\xCA\xBA\x00\x00\x75\x08", "\x80\x3D\x64\xCA\xBA\x00\x00\x75\x00"},
	{0x46D1C2, 9, "\x80\x3D\x64\xCA\xBA\x00\x00\x75\x08", "\x80\x3D\x64\xCA\xBA\x00\x00\x75\x00"},
	/* The item window for an empty container, as in Avernum 1, opened from 0x446F14. */
	{0x446F64, 6, "\x80\x7D\x0C\x00\x75\x0B", "\x80\x7D\x0C\x00\x75\xAA"},
	/*
	 * movzx edx, cl becomes movzx edx, cx. Where the game picks Look's targets,
	 * it cut the terrain's number to a byte, so it didn't offer the containers
	 * numbered from 256, such as pots and sarcophagi, and they couldn't be opened.
	 */
	{0x46B9C9, 3, "\x0F\xB6\xD1", "\x0F\xB7\xD1"},
	/*
	 * The end of the routine that adds gold, with the sum in edx. For a sum of
	 * 30,000 or more, it set the gold to 30,000 and then added to it all the
	 * same, which could take it above 32,767, and so below 0. It becomes: cmp
	 * edx, 30000; jl past mov edx, 30000; mov word ptr [0xC85F9C], dx; jmp over
	 * the rest.
	 */
	{0x444FCC, 31,
		"\x81\xFA\x30\x75\x00\x00\x7C\x09\x66\xC7\x05\x9C\x5F\xC8\x00\x30\x75"
		"\x66\xA1\x9C\x5F\xC8\x00\x01\xC8\x66\xA3\x9C\x5F\xC8\x00",
		"\x81\xFA\x30\x75\x00\x00\x7C\x05\xBA\x30\x75\x00\x00\x66\x89\x15\x9C\x5F\xC8\x00\xEB\x09"
		"\x90\x90\x90\x90\x90\x90\x90\x90\x90"},
};

/*
 * The AutoMap's addresses, in the order of struct automap_game. Each game's
 * AutoMap button sets the shown flag and calls draw: Avernum 1 at 0x401EC5,
 * Avernum 2 at 0x42B6F5, Avernum 3 at 0x491B7E and Blades of Avernum at
 * 0x401E95.
 */
static const struct automap_game avernum1_automap = {
	0xDDB0E2, 0xDC1F84,
	/* Avernum 1 keeps its panel as a bitmap, and its blit copies between bitmaps. */
	0xDCCB30, TRUE, FALSE,
	0xDC1C70, 0xDCD110, 0xDA7ED8, 0x488178, 0x4881BC,
	{0x461F60, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x81, 0xEC, 0x18, 0x02, 0x00, 0x00}},
	{0x46F8F0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x83, 0xEC, 0x50, 0x8B, 0x75, 0x30}},
	/* In 0x45D2E0. */
	0x45D501,
	"Data\\G842.bmp", "Data\\G840.bmp",
};

static const struct automap_game avernum2_automap = {
	0x757C94, 0x7233F8,
	0x749C24, FALSE, FALSE,
	0x743908, 0x749CF8, 0x720C60, 0x49CE48, 0x49CE8C,
	{0x46CB80, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x81, 0xEC, 0x10, 0x02, 0x00, 0x00}},
	{0x4812D0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x83, 0xEC, 0x50, 0x8B, 0x4D, 0x08}},
	/* In 0x467C40. */
	0x467E5F,
	"Data\\G842.bmp", "Data\\G840.bmp",
};

static const struct automap_game avernum3_automap = {
	0xC7B970, 0xC5CA94,
	0xC6C230, FALSE, FALSE,
	0xC5C97C, 0xC6C310, 0xC388F0, 0x4CA088, 0x4CA0CC,
	{0x49C370, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x81, 0xEC, 0x20, 0x02, 0x00, 0x00}},
	{0x437130, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x83, 0xEC, 0x50, 0x8B, 0x4D, 0x08}},
	/* 0x4A4390 draws the AutoMap again itself, at 0x4A45B9. */
	0,
	"Data\\842.bmp", "Data\\840.bmp",
};

static const struct automap_game blades_automap = {
	0xC9BC28, 0xC85F98,
	/* Blades of Avernum draws the AutoMap's tiles into the panel's pixels (0x43AB10). */
	0xC979DC, FALSE, TRUE,
	0xC83910, 0xC97ABC, 0xC4DAF8, 0xBB7B70, 0xBB7BB4,
	{0x4768E0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x81, 0xEC, 0x78, 0x02, 0x00, 0x00}},
	{0x438C60, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x83, 0xEC, 0x50, 0x8B, 0x4D, 0x08}},
	/* The small AutoMap keeps its markers. */
	0,
	"Data\\Game Graphics\\G842.bmp", "Data\\Game Graphics\\G840.bmp",
};

/*
 * Look's addresses, in the order of struct look_click. The click handlers are
 * the same code in all four games: Avernum 3's is 0x491680.
 */
static const struct look_click avernum1_look_click = {
	0xDCD1F4, 0xDC79DC, 0xDCD276,
	0x47C014, {6, 10}, {7, 9},
	0xD8D780, 0xD89090, 1,
	{0x42A3C0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x83, 0xEC, 0x20, 0x8A, 0x5D, 0x0D}},
	{0x439210, {0x55, 0x89, 0xE5, 0x53, 0x83, 0xEC, 0x08, 0x8A, 0x45, 0x08, 0x88, 0x45}},
	{0x43D3D0, {0x55, 0x89, 0xE5, 0x53, 0xE8, 0x27, 0x2A, 0xFE, 0xFF, 0x84, 0xC0, 0x74}},
	0x40243B, 0x402732, 0x45F040,
	0x402779, 0x438E60,
	0x40278D, 0x43F6C0,
};

static const struct look_click avernum2_look_click = {
	0x749DAA, 0x744990, 0x749E26,
	0x48E4CC, {8, 10}, {8, 9},
	0x6FC960, 0x6F8270, 1,
	{0x405C50, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x83, 0xEC, 0x20, 0x8A, 0x5D, 0x0D}},
	{0x445F10, {0x55, 0x89, 0xE5, 0x53, 0x83, 0xEC, 0x08, 0x8A, 0x55, 0x08, 0x88, 0x55}},
	{0x44A220, {0x55, 0x89, 0xE5, 0x53, 0xE8, 0x97, 0xA5, 0xFD, 0xFF, 0x84, 0xC0, 0x74}},
	0x42BC6B, 0x42BF82, 0x4698B0,
	0x42BFC9, 0x445B60,
	0x42BFDD, 0x44C450,
};

static const struct look_click avernum3_look_click = {
	0xC6C3EE, 0xC67DE4, 0xC6C476,
	0x4B4300, {8, 10}, {8, 9},
	0xC070D0, 0xC029E0, 1,
	{0x431640, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x83, 0xEC, 0x20, 0x8A, 0x5D, 0x0D}},
	{0x44FA00, {0x55, 0x89, 0xE5, 0x53, 0x83, 0xEC, 0x08, 0x8A, 0x55, 0x08, 0x88, 0x55}},
	{0x453DE0, {0x55, 0x89, 0xE5, 0x53, 0xE8, 0x27, 0x04, 0xFD, 0xFF, 0x84, 0xC0, 0x74}},
	0x49214B, 0x49248F, 0x4A6570,
	0x4924D6, 0x44F650,
	0x4924EA, 0x45D950,
};

static const struct look_click blades_look_click = {
	0xC97BB4, 0xC92420, 0xC97C2E,
	0xBACAC4, {12, 12}, {12, 12},
	0xBE4688, 0xBDEE18, 2,
	{0x4314C0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x83, 0xEC, 0x20, 0x8A, 0x5D, 0x0D}},
	{0x449FB0, {0x55, 0x89, 0xE5, 0x53, 0x83, 0xEC, 0x08, 0x8A, 0x55, 0x08, 0x88, 0x55}},
	{0x44F490, {0x55, 0x89, 0xE5, 0x53, 0xE8, 0x17, 0x34, 0xFD, 0xFF, 0x84, 0xC0, 0x74}},
	0x4024DB, 0x40281F, 0x4735B0,
	0x402866, 0x449C00,
	0x40287A, 0x452DC0,
};

/* The containers' addresses, in the order of struct containers. */
static const struct containers avernum1_containers = {
	{0x4388D0, {0x55, 0x89, 0xE5, 0x56, 0x57, 0x8B, 0x75, 0x08, 0x8B, 0x7D, 0x0C, 0x66}},
	74, 11, 32, 56,
	0xDCAF14, 0x9A60, 20, 0xDCC788,
	0xD8A090, 0xAE60, 20,
	{0x41FF80, {0x0F, 0xBF, 0x54, 0x24, 0x08, 0x0F, 0xBF, 0x4C, 0x24, 0x04, 0xC1, 0xE1}},
	{0x420010, {0x0F, 0xBF, 0x54, 0x24, 0x08, 0x0F, 0xBF, 0x4C, 0x24, 0x04, 0xC1, 0xE1}},
	{0x43DCE0, {0x8B, 0x4C, 0x24, 0x04, 0x66, 0x85, 0xC9, 0x7C, 0x06, 0x66, 0x83, 0xF9}},
	0xD95710, 0x27C, 0xD954BA,
	{0x439440, {0x55, 0x89, 0xE5, 0x83, 0xEC, 0x08, 0x8D, 0x4D, 0xFF, 0x51, 0x8D, 0x45}},
	0xD917B0,
	0xDCCC04, 6, 215,
	0x47C118, 0xDE8F40,
	0xDE8FC2, 1, 0xFA,
	0xDCD274,
	0x47C120,
	0xDB2530, 0xDCD18A,
	{0x433D00, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x81, 0xEC, 0xB0, 0x00, 0x00, 0x00}},
	1,
	0x45E4C0,
	{0x438580, {0x55, 0x89, 0xE5, 0x53, 0x83, 0xCA, 0xFF, 0x66, 0x83, 0x3D, 0x18, 0xC1}},
	{0x432DB0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x83, 0xEC, 0x08, 0x8B, 0x75, 0x08, 0x8B}},
	{0}, 0, 0,
	0x427E70,
	0x401D6C, 0x402950,
	0x4022AB,
	0x402302, 0x435A00,
	0x438826, 0x4379F0,
	0x401C1A, 0x403F00,
	0x452E60,
	{10, 58},
	0xDB8A00, 0xD92CE8, 0xDC167C, 0xDCD284, 0xD955EC,
};

static const struct containers avernum2_containers = {
	{0x4455D0, {0x55, 0x89, 0xE5, 0x56, 0x57, 0x8B, 0x75, 0x08, 0x8B, 0x7D, 0x0C, 0x66}},
	74, 11, 32, 56,
	0x748010, 0x9A60, 20, 0x74987C,
	0x6F9270, 0xAE60, 20,
	{0x424940, {0x0F, 0xBF, 0x54, 0x24, 0x08, 0x0F, 0xBF, 0x4C, 0x24, 0x04, 0xC1, 0xE1}},
	{0x4249D0, {0x0F, 0xBF, 0x54, 0x24, 0x08, 0x0F, 0xBF, 0x4C, 0x24, 0x04, 0xC1, 0xE1}},
	{0x44AA30, {0x8B, 0x4C, 0x24, 0x04, 0x66, 0x85, 0xC9, 0x7C, 0x06, 0x66, 0x83, 0xF9}},
	0x70C6D8, 0x2BC, 0x70C442,
	{0x4461E0, {0x55, 0x89, 0xE5, 0x83, 0xEC, 0x08, 0x8D, 0x4D, 0xFF, 0x51, 0x8D, 0x45}},
	0x700990,
	0x6F7BB8, 8, 215,
	0x48E5D0, 0x765AF2,
	0x765B6E, 1, 0xFA,
	0x749E24,
	0x48E5D8,
	0x7321C0, 0x749D72,
	{0x4389A0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x81, 0xEC, 0xB0, 0x00, 0x00, 0x00}},
	1,
	0x468D00,
	{0x4451F0, {0x55, 0x89, 0xE5, 0x53, 0x83, 0xCA, 0xFF, 0x66, 0x83, 0x3D, 0xD0, 0xE5}},
	{0x4374E0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x83, 0xEC, 0x10, 0x8B, 0x5D, 0x08}},
	{0}, 0, 0,
	0x4035D0,
	0x42B5A3, 0x42C2F0,
	0x42BAD9,
	0x42BB31, 0x4422D0,
	0x44551D, 0x4445E0,
	0x42B44D, 0x42D8E0,
	0x4634F0,
	{10, 58},
};

static const struct containers avernum3_containers = {
	{0x44F040, {0x55, 0x89, 0xE5, 0x56, 0x57, 0x8B, 0x75, 0x08, 0x8B, 0x7D, 0x0C, 0x66}},
	74, 11, 32, 56,
	0xC69C88, 0xBFE0, 20, 0xC8ACFA,
	0xC039E0, 0xD3E0, 20,
	{0x424420, {0x0F, 0xBF, 0x54, 0x24, 0x08, 0x0F, 0xBF, 0x4C, 0x24, 0x04, 0xC1, 0xE1}},
	{0x4244B0, {0x0F, 0xBF, 0x54, 0x24, 0x08, 0x0F, 0xBF, 0x4C, 0x24, 0x04, 0xC1, 0xE1}},
	{0x454C80, {0x8B, 0x4C, 0x24, 0x04, 0x66, 0x85, 0xC9, 0x7C, 0x06, 0x66, 0x83, 0xF9}},
	0xC1C24A, 0x3D0, 0xC1BF72,
	{0x44FCC0, {0x55, 0x89, 0xE5, 0x83, 0xEC, 0x08, 0x8D, 0x4D, 0xFF, 0x51, 0x8D, 0x45}},
	0xC0B100,
	0xC01E28, 10, 300,
	0x4B4424, 0xC8956A,
	0xC00460, 2, 0x136,
	0xC6C474,
	0x4B4430,
	0xC42FB0, 0xC6C38C,
	{0x441BF0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x81, 0xEC, 0xB8, 0x01, 0x00, 0x00}},
	3,
	0x4A58A0,
	{0x447060, {0x55, 0x89, 0xE5, 0x53, 0x83, 0xCA, 0xFF, 0x66, 0x83, 0x3D, 0x24, 0x44}},
	{0x43EF20, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x83, 0xEC, 0x10, 0x8B, 0x75, 0x08}},
	{0}, 0, 0,
	0x42E9B0,
	0x491A5E, 0x4927B0,
	0x491FB9,
	0x492015, 0x444490,
	0x4473C4, 0x4464A0,
	0x491910, 0x493DB0,
	0x47D570,
	{10, 10},
};

static const struct containers blades_containers = {
	{0x449290, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x0F, 0xBF, 0x5D, 0x0C, 0x6B, 0xDB}},
	106, 40, 41, 68,
	0, 0xBFBE18, 0x6E, 0,
	0xBE0E18, 0xBF7C18, 0x42,
	{0x422AD0, {0x0F, 0xBF, 0x54, 0x24, 0x08, 0x0F, 0xBF, 0x4C, 0x24, 0x04, 0xC1, 0xE1}},
	{0x422B60, {0x0F, 0xBF, 0x54, 0x24, 0x08, 0x0F, 0xBF, 0x4C, 0x24, 0x04, 0xC1, 0xE1}},
	{0x450740, {0x8B, 0x4C, 0x24, 0x04, 0x66, 0x85, 0xC9, 0x7C, 0x06, 0x66, 0x83, 0xF9}},
	0xC30914, 0x3E8, 0xC3063A,
	{0x44A2A0, {0x55, 0x89, 0xE5, 0x83, 0xEC, 0x08, 0x8D, 0x4D, 0xFF, 0x51, 0x8D, 0x45}},
	0xC13A18,
	0xBDE4B8, 8, 300,
	0xC63D90, 0xC9BC38,
	0xBDA7C8, 2, 0x136,
	0xC97C2A,
	0xBACBD8,
	0xC56A78, 0xC97B40,
	{0x4423D0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x81, 0xEC, 0xD8, 0x01, 0x00, 0x00}},
	2,
	0x4728B0,
	{0x448EF0, {0x55, 0x89, 0xE5, 0x53, 0x83, 0xCA, 0xFF, 0x66, 0x83, 0x3D, 0x90, 0x3D}},
	{0x441090, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x83, 0xEC, 0x10, 0x8B, 0x5D, 0x08}},
	{0x449090, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x83, 0xEC, 0x08, 0x8B, 0x7D, 0x08}}, 0x40370E, 0x443950,
	0x42E730,
	0x401D6E, 0x402A20,
	0x402349,
	0x40239E, 0x445AB0,
	0x449204, 0x447EC0,
	0x401C12, 0x403F60,
	0x466E50,
	{278, 10},
};

/*
 * The gold's addresses, in the order of struct gold. The limits are for a gain,
 * for a sale and for a dialog that sets the gold; Blades of Avernum's are
 * GOLD_LIMIT already.
 */
static const struct gold avernum1_gold = {
	0xDC1F88,
	9000, {0x435067, 0x404672, 0x41B33B},
	0x425710, {0x43506E, 0x404679},
	0x463BFD,
};

static const struct gold avernum2_gold = {
	0x7233FC,
	15000, {0x441769, 0x42E0F8, 0x41F9CB},
	0x42A550, {0x441770, 0x42E0FF},
	0x46E9FD,
};

static const struct gold avernum3_gold = {
	0xC5CA98,
	15000, {0x443A59, 0x4946A4, 0x41EF2B},
	0x42BFD0, {0x443A60, 0x4946AB},
	0x49F0ED,
};

/* The horses' addresses, in the order of struct horses. */
static const struct horses avernum3_horses = {
	{0x4A6B80, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x83, 0xEC, 0x08, 0xE8, 0x83, 0xD6, 0xF7}},
	0xC64BA8, 10, 8, 9,
	0xC64CD4,
	0xC60564, 0x4B4304,
	0xC3B088,
	0xC5C784, 809, 2000,
	{0x436FA0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x81, 0xEC, 0x18, 0x04, 0x00, 0x00}},
	{0x415910, {0x55, 0x89, 0xE5, 0x53, 0x8B, 0x4D, 0x08, 0x89, 0xCB, 0x51, 0xE8, 0xA1}},
	0x435AAD, 0x436508, {0x436A40, 0x436A9C, 0x436B36},
	{0x438B90, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x81, 0xEC, 0xC8, 0x00, 0x00, 0x00}},
	{0x4A6590, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x83, 0xEC, 0x10, 0x8B, 0x75, 0x18}},
	{0x4A6030, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x83, 0xEC, 0x18, 0x8B, 0x5D, 0x28}},
	{0x4A6270, {0x55, 0x89, 0xE5, 0x81, 0xEC, 0x00, 0x01, 0x00, 0x00, 0x8B, 0x55, 0x1C}},
	0xC8B740,
	{0x452EC0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57, 0x31, 0xDB, 0xEB, 0x2D, 0x8D, 0x80}},
	{0x4257C0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57}, 6},
	{0x424EC0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57}, 6},
	{0x478980, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57}, 6},
};

static const struct gold blades_gold = {
	0xC85F9C,
	30000, {0},
	0x42B510, {0x4047FA},
	0,
};

static const struct game avernum1 = {
	"Avernum", "Avernum Dialogs",
	avernum1_patches, sizeof(avernum1_patches) / sizeof(avernum1_patches[0]),
	&avernum1_automap,
	&avernum1_look_click,
	&avernum1_containers,
	&avernum1_gold,
};

static const struct game avernum2 = {
	"Avernum 2", "Avernum 2 Dialogs",
	avernum2_patches, sizeof(avernum2_patches) / sizeof(avernum2_patches[0]),
	&avernum2_automap,
	&avernum2_look_click,
	&avernum2_containers,
	&avernum2_gold,
};

static const struct item_lore avernum3_item_lore = {
	0x444FE0, 0x446B90, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57},
	0x445480, 0x446D32, 0x445497, 0x446D4D,
	0x4A57D0, 0x4422C0,
	0xC69C88, 0x58, 0x26, 30,
	0xC1BF70, 0x3D0, 0x02, 20, 6,
};

static const struct carry_refusal avernum3_carry_refusal = {
	0x442E80, 0x443EC0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57},
	0x4430E0, 0x4443D0, 0x44311B,
	0x4A58A0,
	0xC1BF70, 0x3D0, 0x02, 20, 6,
};

static const struct save_lines avernum3_save_lines = {
	0x425E6F, 0x4257AF,
	0x4A57D0,
	0x4B8F3C, 0x400,
};

static const struct hooked_routine avernum3_quest_scripts[] = {
	{0x4028F0, {0x55, 0x89, 0xE5, 0x53, 0x56}, 5},
	{0x404CD0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57}, 6},
	{0x405BD0, {0x55, 0x89, 0xE5, 0x83, 0xEC, 0x08}, 6},
	/* Conversation nodes, and the conversation scripts that some of them run (0x41A2B0). */
	{0x4190D0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57}, 6},
	{0x41A2B0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57}, 6},
	{0x448960, {0x55, 0x89, 0xE5, 0x80, 0x3D, 0x98, 0xEE, 0xC5, 0x00, 0x00}, 10},
	{0x44C040, {0x55, 0x89, 0xE5, 0x53, 0x56}, 5},
	{0x457190, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57}, 6},
	{0x46DC00, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57}, 6},
	{0x4729D0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57}, 6},
	{0x485040, {0x55, 0x89, 0xE5, 0x53, 0x83, 0xEC, 0x08}, 7},
	{0x488420, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57}, 6},
};

static const struct quest_lines avernum3_quest_lines = {
	avernum3_quest_scripts, sizeof(avernum3_quest_scripts) / sizeof(avernum3_quest_scripts[0]),
	{0x4838D0, {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57}, 6},
	{0x47D990, {0x55, 0x89, 0xE5, 0x53, 0x8B, 0x5D, 0x08}, 7},
	0x483908, 0x483934, 0x443A90, 0x47B1CD, 0x47B45E, 0x47DA02,
	0x4A58A0, 0x4A56D0, 0x4A5750,
	0xC5CA9C, 600,
	1600, 6,
};

static const struct game avernum3 = {
	"Avernum 3", "Avernum 3 Dialogs",
	avernum3_patches, sizeof(avernum3_patches) / sizeof(avernum3_patches[0]),
	&avernum3_automap,
	&avernum3_look_click,
	&avernum3_containers,
	&avernum3_gold,
	&avernum3_horses,
	&avernum3_item_lore,
	&avernum3_carry_refusal,
	&avernum3_save_lines,
	&avernum3_quest_lines,
};

/*
 * Blades of Avernum registers its dialog class under the main window's class
 * name, so that registration fails and its dialogs have the main window's
 * class. The first window of the class is the main window.
 */
static const struct game blades = {
	"Blades of Avernum", "Blades of Avernum",
	blades_patches, sizeof(blades_patches) / sizeof(blades_patches[0]),
	&blades_automap,
	&blades_look_click,
	&blades_containers,
	&blades_gold,
};

/* Whether the game has these bytes at an address. */
static BOOL has_code(DWORD address, const void *expected, size_t length)
{
	BYTE *base = (BYTE *)GetModuleHandleW(NULL);
	IMAGE_NT_HEADERS *headers = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
	const BYTE *code = (const BYTE *)(DWORD_PTR)address;

	return code >= base && code + length <= base + headers->OptionalHeader.SizeOfImage &&
		memcmp(code, expected, length) == 0;
}

static void write_code(DWORD address, const void *replacement, size_t length)
{
	void *code = (void *)(DWORD_PTR)address;
	DWORD protection;

	VirtualProtect(code, length, PAGE_EXECUTE_READWRITE, &protection);
	memcpy(code, replacement, length);
	VirtualProtect(code, length, protection, &protection);
	FlushInstructionCache(GetCurrentProcess(), code, length);
}

static void patch_code(void)
{
	size_t i;

	for (i = 0; i < game->patch_count; i++) {
		const struct patch *patch = &game->patches[i];

		if (has_code(patch->address, patch->expected, patch->length))
			write_code(patch->address, patch->replacement, patch->length);
	}
}

/*
 * Look takes a click on any tile that the view shows, as well as on the
 * lettered targets. A click that hits no target puts the tile under it in the
 * first target's place while the game's click handler runs, so that the game
 * describes the tile and closes Look as it does for a target. The game would
 * also use a target next to the party, which can run a special encounter; a
 * tile that it doesn't offer is only described.
 */
#define SCREEN_LOOK 1
#define LOOK_TARGETS 50
#define PARTY_SIZE 6
/* A target takes clicks this far inside its tile's rectangle. */
#define TARGET_MARGIN 4
/* The middle of a tile's floor in the tile's rectangle, and half the size of the floor's diamond. */
#define FLOOR_X 23
#define FLOOR_Y 39
#define FLOOR_HALF_WIDTH 24
#define FLOOR_HALF_HEIGHT 16
/* How far above its floor a tile with something on it takes clicks: to the game's own point for a click on a target. */
#define OBJECT_HEIGHT 15

static struct {
	/* Whether a tile stands in the first target's place, and its rectangle as the handler tests it. */
	BOOL picked;
	RECT rect;
	/* The first target. */
	WORD target;
} look;

static RECT look_tile_rect(WORD tile)
{
	RECT rect;

	((void (__cdecl *)(RECT *, DWORD))(DWORD_PTR)game->look_click->tile_rect.address)(&rect, tile);
	return rect;
}

static RECT look_target_rect(WORD tile)
{
	RECT rect = look_tile_rect(tile);

	InflateRect(&rect, -TARGET_MARGIN, -TARGET_MARGIN);
	return rect;
}

static int game_mode(void)
{
	return *(volatile short *)(DWORD_PTR)game->automap->mode;
}

static int game_screen(void)
{
	return *(volatile short *)(DWORD_PTR)game->look_click->screen;
}

static int terrain_at(int x, int y)
{
	const struct look_click *click = game->look_click;
	BOOL outdoors = game_mode() == MODE_OUTDOORS;
	DWORD terrain = (outdoors ? click->outdoor_terrain : click->town_terrain) +
		(DWORD)(x * (outdoors ? 96 : 64) + y) * click->terrain_size;

	return click->terrain_size == 2 ? *(const short *)(DWORD_PTR)terrain : *(const BYTE *)(DWORD_PTR)terrain;
}

/* Whether a terrain, such as a table, or a party member stands on a tile's floor. The other creatures are targets. */
static BOOL look_object_on(int x, int y)
{
	short creature;

	if (terrain_at(x, y))
		return TRUE;
	creature = ((short (__cdecl *)(DWORD))(DWORD_PTR)game->look_click->creature_at.address)(MAKEWORD(x, y));
	return creature >= 0 && creature < PARTY_SIZE;
}

static BOOL look_shown(int x, int y)
{
	return x >= 0 && y >= 0 && ((short (__cdecl *)(int, int))(DWORD_PTR)game->look_click->sight.address)(x, y) > 1;
}

/* How far below its place on level ground a tile in front of another is drawn: the height of the slope or cliff between them. */
static int look_drop(const RECT *rect, int x, int y)
{
	return look_shown(x, y) ? max(look_tile_rect(MAKEWORD(x, y)).top - rect->top - FLOOR_HALF_HEIGHT, 0) : 0;
}

/* Whether the view shows a tile at a point: its floor, what stands on it up to a height, or the slope or cliff in front of it. */
static BOOL tile_covers(int x, int y, POINT point, int height)
{
	RECT rect = look_tile_rect(MAKEWORD(x, y));
	int across = point.x - (rect.left + FLOOR_X), down = point.y - (rect.top + FLOOR_Y);

	if (down < 0)
		down = min(down + height, 0);
	else if (down > 0)
		down = max(down - (across > 0 ? look_drop(&rect, x + 1, y) : look_drop(&rect, x, y + 1)), 0);
	return abs(across) * FLOOR_HALF_HEIGHT + abs(down) * FLOOR_HALF_WIDTH <= FLOOR_HALF_WIDTH * FLOOR_HALF_HEIGHT;
}

static BOOL look_covers(int x, int y, POINT point)
{
	return tile_covers(x, y, point, look_object_on(x, y) ? OBJECT_HEIGHT : 0);
}

/* Finds the tile furthest to the front, of those that the view shows, that covers a point. */
static BOOL find_tile(BOOL (*covers)(int x, int y, POINT point), POINT point, WORD *tile)
{
	const struct look_click *click = game->look_click;
	const signed char *centre = (const signed char *)(DWORD_PTR)click->centre;
	BOOL outdoors = game_mode() == MODE_OUTDOORS;
	BOOL larger = *(volatile short *)(DWORD_PTR)click->view_size != 0;
	int reach = outdoors ? (larger ? click->outdoor_reach.larger : click->outdoor_reach.smaller) :
		(larger ? click->town_reach.larger : click->town_reach.smaller);
	int row, column;

	/* From the front, since the tiles in front are drawn over those behind them. */
	for (row = 2 * reach; row >= -2 * reach; row--) {
		for (column = max(-reach, row - reach); column <= min(reach, row + reach); column++) {
			int x = centre[0] + column, y = centre[1] + row - column;

			if (look_shown(x, y) && covers(x, y, point)) {
				*tile = MAKEWORD(x, y);
				return TRUE;
			}
		}
	}
	return FALSE;
}

static BOOL look_target_at(POINT point)
{
	const WORD *targets = (const WORD *)(DWORD_PTR)game->look_click->targets;
	int i;

	for (i = 0; i < LOOK_TARGETS; i++) {
		RECT rect;

		if (LOBYTE(targets[i]) == 0xFF)
			continue;
		rect = look_target_rect(targets[i]);
		if (PtInRect(&rect, point))
			return TRUE;
	}
	return FALSE;
}

/* Replaces the handler's test of whether a click is in the view. */
static int __cdecl look_in_view(int x, int y, const RECT *view)
{
	WORD *targets = (WORD *)(DWORD_PTR)game->look_click->targets;
	POINT point = {x, y};
	WORD tile;

	if (!PtInRect(view, point))
		return 0;
	look.picked = game_screen() == SCREEN_LOOK && !look_target_at(point) && find_tile(look_covers, point, &tile);
	if (look.picked) {
		look.rect = look_target_rect(tile);
		look.target = targets[0];
		targets[0] = tile;
	}
	return 1;
}

/* Replaces the handler's test of whether a click is on a target. */
static int __cdecl look_on_target(int x, int y, const RECT *rect)
{
	POINT point = {x, y};

	return look.picked ? EqualRect(rect, &look.rect) : PtInRect(rect, point);
}

/* Replace the handler's tests, after it has described a target, of whether the party can use it. */
static int __cdecl look_adjacent(DWORD centre, DWORD tile)
{
	return look.picked ? 0 : ((int (__cdecl *)(DWORD, DWORD))(DWORD_PTR)game->look_click->adjacent)(centre, tile);
}

static int __cdecl look_distance(DWORD tile)
{
	if (!look.picked)
		return ((int (__cdecl *)(DWORD))(DWORD_PTR)game->look_click->distance)(tile);
	/* The handler doesn't read the targets after this, and Look stays open after a click with Control. */
	*(WORD *)(DWORD_PTR)game->look_click->targets = look.target;
	look.picked = FALSE;
	return 2;
}

/* Returns whether the game has the code that the addresses are for. */
static BOOL start_look_click(const struct look_click *click)
{
	if (!check_routine(&click->tile_rect) || !check_routine(&click->sight) || !check_routine(&click->creature_at) ||
		!calls(click->view_call, click->point_in_rect) || !calls(click->target_call, click->point_in_rect) ||
		!calls(click->adjacent_call, click->adjacent) || !calls(click->distance_call, click->distance))
		return FALSE;
	redirect_call(click->view_call, click->point_in_rect, look_in_view);
	redirect_call(click->target_call, click->point_in_rect, look_on_target);
	redirect_call(click->adjacent_call, click->adjacent, look_adjacent);
	redirect_call(click->distance_call, click->distance, look_distance);
	return TRUE;
}

/*
 * The Item Lore lines name the items identified: "(Item Lore identifies
 * Garrick's Basic Charm and Ring of Skill.)", with whose each party member's
 * is, in place of "(Item Lore ID's some items.)" and "(Item Lore identifies
 * some items in your inventory.)". The routines' own lines are left out, each
 * item is noted as the routine marks it, and the line goes to the log as the
 * routine returns, through the game's log function, so the agent's transcript
 * has it as well.
 */
#define ITEM_LORE_ITEMS 64
#define ITEM_LORE_NAME 64

static struct hook lore_window_hook, lore_party_hook;
/*
 * While a routine that identifies items runs: how deep, and the items marked,
 * each with whose it is where that changes from the item before.
 */
static int lore_depth;
static char lore_names[ITEM_LORE_ITEMS][ITEM_LORE_NAME];
static int lore_count;
static char lore_owner[ITEM_LORE_NAME];

/* Copies a name of the game's, which a zero or spaces end, into out. */
static void copy_game_name(char *out, const BYTE *name, size_t size)
{
	size_t length = 0;

	while (length < size && name[length])
		length++;
	while (length > 0 && name[length - 1] == ' ')
		length--;
	memcpy(out, name, length);
	out[length] = 0;
}

/* The game cuts each line of its message log to this many characters. */
#define LOG_LINE_LENGTH 69

/*
 * Cuts the next log line of text, from *at, into line: at most LOG_LINE_LENGTH
 * characters, at a space where it can, with the lines after the first indented
 * by two spaces. Returns 0 at the end of text.
 */
static int next_log_line(const char *text, const char **at, char line[LOG_LINE_LENGTH + 1])
{
	size_t indent = *at == text ? 0 : 2, room = LOG_LINE_LENGTH - indent, cut = strlen(*at);

	if (cut == 0)
		return 0;
	if (cut > room) {
		cut = room;
		while (cut > 0 && (*at)[cut] != ' ')
			cut--;
		if (cut == 0)
			cut = room;
	}
	memset(line, ' ', indent);
	memcpy(line + indent, *at, cut);
	line[indent + cut] = 0;
	*at += cut;
	while (**at == ' ')
		(*at)++;
	return 1;
}

static int __cdecl lore_entered(struct hook *hook, uint32_t *stack)
{
	lore_depth++;
	return 1;
}

/* Replaces the routines' line that says only that some items were identified. */
static void __cdecl lore_line(const char *text)
{
}

/* Replaces the routines' call of mark: notes the item's name, and whose it is, then marks it. */
static void __cdecl lore_mark(BYTE *item, int identified)
{
	const struct item_lore *lore = game->item_lore;
	DWORD address = (DWORD)(DWORD_PTR)item, party_end = lore->creatures + lore->party_size * lore->creature_size;
	short type;

	memcpy(&type, item, sizeof(type));
	if (identified && type > 0 && lore_count < ITEM_LORE_ITEMS) {
		const BYTE *types = *(const BYTE **)(DWORD_PTR)lore->item_types;
		char name[ITEM_LORE_NAME], owner[ITEM_LORE_NAME] = "";

		copy_game_name(name, types + type * lore->item_type_size + lore->item_type_name, lore->item_type_name_size);
		if (address >= lore->creatures && address < party_end) {
			const BYTE *member = (const BYTE *)(DWORD_PTR)(lore->creatures +
				(address - lore->creatures) / lore->creature_size * lore->creature_size);

			copy_game_name(owner, member + lore->creature_name, lore->creature_name_size);
			strcat(owner, "'s ");
		}
		wsprintfA(lore_names[lore_count++], "%s%s", lstrcmpA(owner, lore_owner) ? owner : "", name);
		lstrcpyA(lore_owner, owner);
	}
	((void (__cdecl *)(BYTE *, int))(DWORD_PTR)lore->mark)(item, identified);
}

/* Writes "(Item Lore identifies A, B and C.)" to the log, in lines of at most LOG_LINE_LENGTH characters. */
static void write_item_lore(void)
{
	void (__cdecl *log)(const char *) = (void (__cdecl *)(const char *))(DWORD_PTR)game->item_lore->log;
	char sentence[ITEM_LORE_ITEMS * (ITEM_LORE_NAME + 2) + 32] = "(Item Lore identifies ";
	char line[LOG_LINE_LENGTH + 1];
	const char *at = sentence;
	int i;

	for (i = 0; i < lore_count; i++) {
		if (i > 0)
			strcat(sentence, i == lore_count - 1 ? " and " : ", ");
		strcat(sentence, lore_names[i]);
	}
	strcat(sentence, ".)");
	while (next_log_line(sentence, &at, line))
		log(line);
}

static void __cdecl lore_returned(struct hook *hook, int returned, uint32_t result)
{
	if (--lore_depth > 0)
		return;
	if (lore_count > 0)
		write_item_lore();
	lore_count = 0;
	lore_owner[0] = 0;
}

static void start_item_lore(const struct item_lore *lore)
{
	struct hook hook = {.length = sizeof(lore->start), .enter = lore_entered, .exit = lore_returned};

	memcpy(hook.start, lore->start, sizeof(lore->start));
	lore_window_hook = hook;
	lore_window_hook.function = lore->window;
	lore_party_hook = hook;
	lore_party_hook.function = lore->party;
	if (!hook_install(&lore_window_hook) || !hook_install(&lore_party_hook)) {
		hook_remove(&lore_window_hook);
		return;
	}
	redirect_call(lore->window_line, lore->log, lore_line);
	redirect_call(lore->party_line, lore->log, lore_line);
	redirect_call(lore->window_mark, lore->mark, lore_mark);
	redirect_call(lore->party_mark, lore->mark, lore_mark);
}

/*
 * The lines that refuse an item name the party member: "Item is too heavy for
 * Garrick. (Weighs 45.0, Carrying 282/290 lbs)" and "Garrick has too many
 * items.", in place of "Item is too heavy. (...)" and "Character has too many
 * items.". A longer name than the log's line takes goes on in a second line.
 */
static struct hook carry_give_hook, carry_equip_hook;
/*
 * The creature that the game last started to give an item or equip one: the
 * routines write their refusal before they call anything that gives or equips.
 */
static int carry_member = -1;

static int __cdecl carry_entered(struct hook *hook, uint32_t *stack)
{
	carry_member = (int)stack[1];
	return 0;
}

/* Copies carry_member's name into name, or returns 0 for a creature outside the party. */
static int carry_member_name(char *name)
{
	const struct carry_refusal *carry = game->carry_refusal;

	if (carry_member < 0 || (DWORD)carry_member >= carry->party_size)
		return 0;
	copy_game_name(name, (const BYTE *)(DWORD_PTR)(carry->creatures + (DWORD)carry_member * carry->creature_size +
		carry->creature_name), carry->creature_name_size);
	return name[0] != 0;
}

/* Writes text to the log as the routines would, in lines of at most LOG_LINE_LENGTH characters. */
static void write_carry_refusal(const char *text, int flag)
{
	void (__cdecl *log)(const char *, int) = (void (__cdecl *)(const char *, int))(DWORD_PTR)game->carry_refusal->log;
	char line[LOG_LINE_LENGTH + 1];
	const char *at = text;

	while (next_log_line(text, &at, line))
		log(line, flag);
}

/* Replaces "Item is too heavy. (Weighs ...)", which the routine has formatted before the call. */
static void __cdecl heavy_line(const char *text, int flag)
{
	static const char heavy[] = "Item is too heavy.";
	/* wsprintfA writes at most 1024 bytes. */
	char name[64], sentence[1024];

	if (strncmp(text, heavy, sizeof(heavy) - 1) != 0 || !carry_member_name(name)) {
		write_carry_refusal(text, flag);
		return;
	}
	wsprintfA(sentence, "Item is too heavy for %s.%s", name, text + sizeof(heavy) - 1);
	write_carry_refusal(sentence, flag);
}

/* Replaces "Character has too many items.". */
static void __cdecl full_line(const char *text, int flag)
{
	char name[64], sentence[128];

	if (!carry_member_name(name)) {
		write_carry_refusal(text, flag);
		return;
	}
	wsprintfA(sentence, "%s has too many items.", name);
	write_carry_refusal(sentence, flag);
}

static void start_carry_refusal(const struct carry_refusal *carry)
{
	struct hook hook = {.length = sizeof(carry->start), .enter = carry_entered};

	memcpy(hook.start, carry->start, sizeof(carry->start));
	carry_give_hook = hook;
	carry_give_hook.function = carry->give;
	carry_equip_hook = hook;
	carry_equip_hook.function = carry->equip;
	if (!hook_install(&carry_give_hook) || !hook_install(&carry_equip_hook)) {
		hook_remove(&carry_give_hook);
		return;
	}
	redirect_call(carry->give_heavy, carry->log, heavy_line);
	redirect_call(carry->equip_heavy, carry->log, heavy_line);
	redirect_call(carry->give_full, carry->log, full_line);
}

/*
 * The item on the pointer goes into a container when the party drops it on a
 * container next to it, or in the item window while that shows a container's
 * items. The game's drop routine does the work, with the container's tile and
 * ITEM_CONTAINED. When a town's list of items is full, the game makes room by
 * deleting an item, at worst any of them, so then nothing goes into a
 * container.
 *
 * Dropped on a table or a counter next to the party, the item stays there. The
 * game drops it on the table's tile instead of the party member's, and draws
 * it on top. Dropped anywhere else, it falls at the member's feet.
 *
 * In the window, the item goes to the cell it is dropped on, and so does an
 * item dragged from another cell. The items keep that order, since the town's
 * items change places with each other as well.
 *
 * Dropped in the window while that shows the items on the ground, an item falls
 * at the member's feet, and the window shows it at the end. A click with
 * Control and Shift on an item in the inventory puts it down at once: into the
 * container in the window, or else at the member's feet. As with Control alone,
 * the game would ask how many of a stack to pick up, and here takes them all.
 * Neither puts an item in a town whose list is full. In combat, both take the
 * action points that a drop in the view does. Outdoors, where the game destroys
 * what is dropped, a click with Control and Shift acts as one with Control.
 *
 * A click with the right button on an item in the window opens its description,
 * as in the inventory. The game takes it there as one with the left button.
 * Avernum 1 does that in its inventory too, so there as well the DLL finds the
 * item and opens its description.
 *
 * In Blades of Avernum, a click on an item in the window gave it to the active
 * member at once. It picks the item up, as in the other games, and a click
 * with Control gives it. The letter keys click with Control, so they still
 * take an item.
 */
#define SCREEN_NORMAL 0
#define SCREEN_ITEMS 8
#define TOWN_ITEMS 300
#define ITEM_SIZE 10
/* What carried_from holds for an item from the item window. */
#define ITEM_FROM_WINDOW 10
/* An item's flags are at this byte of it. */
#define ITEM_FLAGS 5
#define ITEM_IDENTIFIED 0x01
#define ITEM_CONTAINED 0x04
/* The item window in the coordinates that its click routine takes, and its left side while it makes room for a description. */
#define ITEM_WINDOW_LEFT 165
#define ITEM_WINDOW_LEFT_WITH_DESCRIPTION 45
#define ITEM_WINDOW_TOP 34
#define ITEM_WINDOW_WIDTH 172
#define ITEM_WINDOW_HEIGHT 272
#define ITEM_WINDOW_CELLS 20
#define ITEM_WINDOW_SCROLL 12

/* Avernum 1's inventory. The first of the PACK_RECTS rectangles for a row of the pack is the whole row, and the others are its item and buttons. */
#define WORN_SLOTS 13
#define PACK_ROWS 6
#define PACK_RECTS 6
/* The first of a town's own terrains, and the most characters in a terrain's name. */
#define TOWN_TERRAINS 240
#define TERRAIN_NAME_LENGTH 20
/* The most characters in a party member's name. */
#define MEMBER_NAME_LENGTH 20

/* Where the last click that dropped an item in the view was. */
static POINT drop_point;
/* While click_window runs: the number of the item clicked without Control, or -1. */
static int clicked_item = -1;
/* TRUE once the game's calls are redirected. */
static BOOL containers_started;
/* TRUE while the game handles a click that puts an item down at once. */
static BOOL putting_down;
/* TRUE while the game handles a click with the right button, until that opens a description. */
static BOOL describing;

/* An i16 of the record of the terrain on a tile. */
static int terrain_field(int x, int y, DWORD field)
{
	/* Larger than any game's terrain record. */
	BYTE record[256];

	((void (__cdecl *)(void *, int))(DWORD_PTR)game->containers->terrain_record.address)(record, terrain_at(x, y));
	return *(const short *)(record + field);
}

static BOOL is_table(int x, int y)
{
	return terrain_field(x, y, game->containers->terrain_kind) == (int)game->containers->table_kind;
}

static BOOL is_crate(int x, int y)
{
	return ((BYTE (__cdecl *)(int, int))(DWORD_PTR)game->containers->crate_at.address)(x, y);
}

static BOOL is_barrel(int x, int y)
{
	return ((BYTE (__cdecl *)(int, int))(DWORD_PTR)game->containers->barrel_at.address)(x, y);
}

static BOOL is_container(int x, int y)
{
	const struct containers *containers = game->containers;

	return terrain_field(x, y, containers->terrain_kind) == (int)containers->container_kind || is_crate(x, y) ||
		is_barrel(x, y);
}

static WORD member_tile(int member)
{
	const struct containers *containers = game->containers;

	return *(const WORD *)(DWORD_PTR)(containers->members + (DWORD)member * containers->member_size);
}

/* Whether a party member next to a tile could take an item from it, by the game's own rules. */
static BOOL can_reach(int x, int y)
{
	const struct containers *containers = game->containers;
	BYTE *movement = (BYTE *)(DWORD_PTR)(containers->movement + (DWORD)(x * 64 + y));
	BYTE blocked = *movement;
	DWORD tile = MAKEWORD(x, y);
	BOOL reached = FALSE;
	int i;

	/* A table or a container can't be entered from any side, which would end the path before it. The game does this for a table. */
	if (blocked == 0xFF)
		*movement = 0;
	for (i = 0; i < PARTY_SIZE && !reached; i++) {
		DWORD member = member_tile(i);

		reached = ((BYTE (__cdecl *)(int))(DWORD_PTR)containers->present.address)(i) &&
			((BYTE (__cdecl *)(DWORD, DWORD))(DWORD_PTR)game->look_click->adjacent)(member, tile) &&
			((BYTE (__cdecl *)(DWORD, DWORD, int, int))(DWORD_PTR)containers->clear_path.address)(member, tile, 1, 1);
	}
	*movement = blocked;
	return reached;
}

/* Whether a click at a point is on a container within the party's reach: the game takes the click for a target there. */
static BOOL container_covers(int x, int y, POINT point)
{
	RECT rect = look_target_rect(MAKEWORD(x, y));

	return PtInRect(&rect, point) && is_container(x, y) && can_reach(x, y);
}

/* Whether an item dropped at a point falls on a tile: on its floor, or on or against the table there. */
static BOOL drop_covers(int x, int y, POINT point)
{
	return tile_covers(x, y, point, is_table(x, y) ? terrain_field(x, y, game->containers->item_height) : 0);
}

/* The number that the game gives the next item in the town, or -1 when the list is full. */
static int free_item(void)
{
	const struct containers *containers = game->containers;
	DWORD i;

	for (i = 0; i < containers->item_count; i++)
		if (*(const short *)(DWORD_PTR)(containers->items + i * containers->item_size) <= 0)
			return (int)i;
	return -1;
}

static void write_container_line(const char *text)
{
	void (__cdecl *log)(const char *, int) = (void (__cdecl *)(const char *, int))(DWORD_PTR)game->containers->log;
	char line[LOG_LINE_LENGTH + 1];
	const char *at = text;

	while (next_log_line(text, &at, line))
		log(line, 0);
}

static void write_item_name(char *name, const DWORD item[3])
{
	const struct routine *routine = &game->containers->item_name;
	int identified = ((const BYTE *)item)[ITEM_FLAGS] & ITEM_IDENTIFIED;

	switch (game->containers->item_name_size) {
	case 1:
		((void (__cdecl *)(DWORD, char *, int))(DWORD_PTR)routine->address)(item[0], name, identified);
		break;
	case 2:
		((void (__cdecl *)(DWORD, DWORD, char *, int))(DWORD_PTR)routine->address)(item[0], item[1], name, identified);
		break;
	default:
		((void (__cdecl *)(DWORD, DWORD, DWORD, char *, int))(DWORD_PTR)routine->address)(item[0], item[1], item[2],
			name, identified);
		break;
	}
}

/* Writes a name from a game's list as Look gives it, in lower case to go in a sentence. */
static void write_listed_name(char name[TERRAIN_NAME_LENGTH + 1], DWORD names, DWORD number, DWORD size)
{
	DWORD base = game->containers->names_base;

	lstrcpynA(name, (const char *)(DWORD_PTR)((base ? *(const DWORD *)(DWORD_PTR)base : 0) + names + number * size),
		TERRAIN_NAME_LENGTH + 1);
	CharLowerA(name);
}

static void write_terrain_name(char name[TERRAIN_NAME_LENGTH + 1], int terrain)
{
	const struct containers *containers = game->containers;

	if (containers->town_names && terrain >= TOWN_TERRAINS) {
		lstrcpynA(name, (const char *)(DWORD_PTR)(containers->town_names +
			(DWORD)(terrain - TOWN_TERRAINS) * containers->name_size), TERRAIN_NAME_LENGTH + 1);
		CharLowerA(name);
		return;
	}
	write_listed_name(name, containers->names, (DWORD)terrain, containers->name_size);
}

/* Writes the name of the container on a tile. */
static void write_container_name(char name[TERRAIN_NAME_LENGTH + 1], WORD tile)
{
	int x = (signed char)LOBYTE(tile), y = (signed char)HIBYTE(tile);

	if (is_crate(x, y))
		lstrcpyA(name, "crate");
	else if (is_barrel(x, y))
		lstrcpyA(name, "barrel");
	else
		write_terrain_name(name, terrain_at(x, y));
	/* A scenario can leave a terrain without a name. */
	if (!name[0])
		lstrcpyA(name, "container");
}

/* Writes the name of what an item on a tile lies on: the table there, or else the floor. */
static void write_surface_name(char name[TERRAIN_NAME_LENGTH + 1], WORD tile)
{
	/* What a name goes on to say, as in "Pedestal w. Book", "Floor with Rug" and "Carpet on Floor". */
	static const char *const additions[] = {" w. ", " with ", " on "};
	const struct containers *containers = game->containers;
	int x = (signed char)LOBYTE(tile), y = (signed char)HIBYTE(tile);
	BOOL table = is_table(x, y);
	size_t i;

	if (table)
		write_terrain_name(name, terrain_at(x, y));
	else
		write_listed_name(name, containers->floor_names, *(const BYTE *)(DWORD_PTR)(containers->floors + (DWORD)(x * 64 + y)),
			containers->floor_name_size);
	for (i = 0; i < sizeof(additions) / sizeof(additions[0]); i++) {
		char *addition = strstr(name, additions[i]);

		if (addition)
			*addition = '\0';
	}
	if (!name[0])
		lstrcpyA(name, table ? "table" : "floor");
}

/* The place in the item window's list of an item dropped at a point in the window: that of the cell there, or past the end. */
static int window_place(POINT point)
{
	const struct containers *containers = game->containers;
	const RECT *cells = (const RECT *)(DWORD_PTR)containers->window_cells;
	int i;

	for (i = 0; i < ITEM_WINDOW_CELLS; i++)
		if (PtInRect(&cells[i], point))
			return *(const short *)(DWORD_PTR)containers->window_scroll * ITEM_WINDOW_SCROLL + i;
	return TOWN_ITEMS;
}

/* The number of the item at a place in the item window's list, or -1 past the end. */
static int window_item(int place)
{
	const struct containers *containers = game->containers;
	DWORD entry = containers->window_items + (DWORD)place * containers->window_item_size;
	int number;

	if (place < 0 || place >= (int)containers->item_count)
		return -1;
	number = containers->window_item_size == 1 ? *(const BYTE *)(DWORD_PTR)entry : *(const WORD *)(DWORD_PTR)entry;
	return number < (int)containers->item_count ? number : -1;
}

static void set_window_item(int place, int number)
{
	const struct containers *containers = game->containers;
	DWORD entry = containers->window_items + (DWORD)place * containers->window_item_size;

	if (containers->window_item_size == 1)
		*(BYTE *)(DWORD_PTR)entry = (BYTE)number;
	else
		*(WORD *)(DWORD_PTR)entry = (WORD)number;
}

static void draw_view(void)
{
	((void (__cdecl *)(void))(DWORD_PTR)game->containers->draw_view)();
}

/* Shows an item of the town at a place in the item window, before what is there, and gives the town's items the window's order. */
static void show_in_window(int number, int place)
{
	const struct containers *containers = game->containers;
	BYTE *items = (BYTE *)(DWORD_PTR)containers->items;
	/* The items in the window's order. */
	static BYTE ordered[TOWN_ITEMS * ITEM_SIZE];
	int shown[TOWN_ITEMS];
	BOOL is_shown[TOWN_ITEMS] = {FALSE};
	int count = 0, size = (int)containers->item_size;
	int i, item, next = 0;

	/* put_back has added the item already. */
	for (i = 0; (item = window_item(i)) >= 0; i++)
		if (item != number)
			shown[count++] = item;
	place = max(min(place, count), 0);
	memmove(&shown[place + 1], &shown[place], (size_t)(count - place) * sizeof(shown[0]));
	shown[place] = number;
	count++;
	for (i = 0; i < count; i++) {
		memcpy(ordered + i * size, items + shown[i] * size, (size_t)size);
		is_shown[shown[i]] = TRUE;
	}
	for (i = 0; i < (int)containers->item_count; i++) {
		if (!is_shown[i])
			continue;
		memcpy(items + i * size, ordered + next * size, (size_t)size);
		set_window_item(next, i);
		next++;
	}
	draw_view();
}

/*
 * Replaces click_window's give in Blades of Avernum. The routine then takes the
 * item out of the town and out of the window, whether the party member has it
 * or the pointer.
 */
static int __cdecl window_item_given(DWORD member, DWORD item, DWORD item_end, DWORD print, DWORD flag)
{
	const struct containers *containers = game->containers;

	if (clicked_item < 0)
		return ((BYTE (__cdecl *)(DWORD, DWORD, DWORD, DWORD, DWORD))(DWORD_PTR)containers->give)(member, item, item_end,
			print, flag);
	((void (__cdecl *)(int, int, int, int))(DWORD_PTR)containers->pick_up.address)(-1, clicked_item, ITEM_FROM_WINDOW, 0);
	return 1;
}

/* A point in the coordinates of the item window, from click_window's. */
static POINT item_window_point(int x, int y)
{
	int left = *(const short *)(DWORD_PTR)game->containers->window_description < 0 ? ITEM_WINDOW_LEFT :
		ITEM_WINDOW_LEFT_WITH_DESCRIPTION;
	POINT point = {x - left, y - ITEM_WINDOW_TOP};

	return point;
}

static BOOL in_item_window(POINT point)
{
	return point.x >= 0 && point.x < ITEM_WINDOW_WIDTH && point.y >= 0 && point.y < ITEM_WINDOW_HEIGHT;
}

/* Whether the item window is open under a point of the main window. */
static BOOL over_item_window(POINT point)
{
	if (!containers_started || game_screen() != SCREEN_ITEMS)
		return FALSE;
	return in_item_window(item_window_point(point.x - game->containers->view.x, point.y - game->containers->view.y));
}

/* Scrolls the item window as that many clicks on its down arrow would, or on its up arrow for a number below 0. Returns FALSE when it can't. */
static BOOL scroll_items(int steps)
{
	short *scroll = (short *)(DWORD_PTR)game->containers->window_scroll;
	short before = *scroll;

	for (; steps < 0 && *scroll > 0; steps++)
		(*scroll)--;
	for (; steps > 0 && window_item(*scroll * ITEM_WINDOW_SCROLL + ITEM_WINDOW_CELLS) >= 0; steps--)
		(*scroll)++;
	if (*scroll == before)
		return FALSE;
	draw_view();
	return TRUE;
}

/* Scrolls the item window for a click on one of its arrows with an item on the pointer, which the game would put back. */
static BOOL scroll_window(POINT point)
{
	static const RECT up = {30, 241, 47, 258}, down = {47, 241, 64, 258};

	if (PtInRect(&up, point))
		return scroll_items(-1);
	return PtInRect(&down, point) && scroll_items(1);
}

/* Says in the message log that a party member put an item down, and where, such as "on the" "floor". */
static void write_put_down(int member, const char *item, const char *on, const char *place)
{
	const struct containers *containers = game->containers;
	char name[MEMBER_NAME_LENGTH + 1], sentence[350];

	copy_game_name(name, (const BYTE *)(DWORD_PTR)(containers->member_names + (DWORD)member * containers->member_size),
		MEMBER_NAME_LENGTH);
	wsprintfA(sentence, "%s puts %s %s %s.", name, item, on, place);
	write_container_line(sentence);
}

/* Has the game put a party member's item on a tile, or into the container there, and says where in the message log. */
static void drop_item(int member, const DWORD item[3], WORD tile, BOOL contained)
{
	const struct containers *containers = game->containers;
	/* Whose item it is. member can be another, at whose feet the item falls. */
	int owner = *(const short *)(DWORD_PTR)containers->carried_from;
	char name[256], place[TERRAIN_NAME_LENGTH + 1];

	write_item_name(name, item);
	if (contained)
		write_container_name(place, tile);
	else
		write_surface_name(place, tile);
	/* The item is as many DWORDs as it takes. */
	if (containers->item_size > 2 * sizeof(DWORD))
		((void (__cdecl *)(int, DWORD, DWORD, DWORD, DWORD))(DWORD_PTR)containers->drop)(member, item[0], item[1], item[2], tile);
	else
		((void (__cdecl *)(int, DWORD, DWORD, DWORD))(DWORD_PTR)containers->drop)(member, item[0], item[1], tile);
	/* The game leaves an item that it has no room for on the pointer, and says so. */
	if (*(const short *)(DWORD_PTR)containers->carried <= 0)
		write_put_down(owner, name, contained ? "in the" : "on the", place);
}

/*
 * Puts a party member's item on the pointer on a tile, or into the container
 * there. Returns its number, or -1 when the town has no room for it.
 */
static int put_down(WORD tile, BOOL contained)
{
	const struct containers *containers = game->containers;
	int number = free_item();
	DWORD item[3] = {0};

	if (number < 0) {
		write_container_line(contained ? "You can't put it in: this town has too many items." :
			"You can't put it down: this town has too many items.");
		return -1;
	}
	memcpy(item, (const void *)(DWORD_PTR)containers->carried, containers->item_size);
	if (contained)
		((BYTE *)item)[ITEM_FLAGS] |= ITEM_CONTAINED;
	drop_item(*(const short *)(DWORD_PTR)containers->carried_from, item, tile, contained);
	return number;
}

static void put_back(void)
{
	((void (__cdecl *)(int))(DWORD_PTR)game->containers->put_back.address)(1);
}

/*
 * The party's horses carry items. A click with the right button on horses of
 * the party's, next to it, or on the party while it rides them outdoors, shows
 * their items in the item window, which works as it does for a container. The
 * game opens that window only in towns and fights, but it works outdoors as well.
 *
 * The game stores the items of 200 towns, and has 180 towns. The horses' items
 * are in the places of the towns after those, one for each set of horses. The
 * game saves and loads them with the rest, and never enters those towns, so the
 * items stay as they are in a game without this DLL. It doesn't clear stored
 * items for a new game either, as it goes by a mark for each town that the
 * party has visited, so the DLL clears the horses'. All horses are someone
 * else's in a new game, and stay the party's once it has bought them, so the
 * DLL also clears those of horses that aren't the party's in a loaded game: they
 * are left from an earlier party, when the new game started without the DLL.
 *
 * The window shows items of the town's list by their numbers in it, so the
 * horses' items are added to the town's while the window is open. The window's
 * list then has the numbers of the horses' items and no others, and that tells
 * them from the town's own. Before each message, the stored items are brought
 * up to date with it, and once the window has closed, the horses' items are
 * taken out of the town's list. The window also closes before the game saves,
 * so that a save never has them in both places.
 */
#define TOWNS 180
#define STORED_TOWNS 200
#define STORED_TOWNS_BLOCK 50
#define SADDLEBAG_ITEMS 40

static struct {
	BOOL started, open;
	/* The horses whose items the window shows, and the numbers of those items in the town's list. */
	int horses;
	int numbers[TOWN_ITEMS], count;
} saddlebags;

static struct hook horses_save_hook, horses_load_hook, horses_new_game_hook;

static BYTE *town_item(int number)
{
	return (BYTE *)(DWORD_PTR)(game->containers->items + (DWORD)number * game->containers->item_size);
}

static short item_type(const BYTE *item)
{
	return *(const short *)item;
}

/* The items that a set of horses carries, as many as a town can have, with zeros after the last. */
static BYTE *horses_items(int horses)
{
	const DWORD *blocks = (const DWORD *)(DWORD_PTR)game->horses->stored_towns;
	int place = TOWNS + horses;

	return (BYTE *)(DWORD_PTR)(blocks[place / STORED_TOWNS_BLOCK] +
		(DWORD)(place % STORED_TOWNS_BLOCK) * game->containers->item_count * game->containers->item_size);
}

/*
 * How many items a set of horses carries. The game doesn't clear the memory that
 * it stores towns in, so a save from before the horses carried items can have
 * anything there. That counts as no items: all of the horses' are marked as in a
 * container, and only zeros follow them.
 */
static int count_horses_items(int horses)
{
	const BYTE *stored = horses_items(horses);
	size_t size = game->containers->item_size, end = game->containers->item_count * size, i;
	int count = 0;

	while (count < (int)game->containers->item_count && item_type(stored + (size_t)count * size) > 0) {
		if (!(stored[(size_t)count * size + ITEM_FLAGS] & ITEM_CONTAINED))
			return 0;
		count++;
	}
	for (i = (size_t)count * size; i < end; i++)
		if (stored[i])
			return 0;
	return count;
}

/* Stores a copy of an item as a set of horses' item number place. */
static void store_horses_item(int horses, int place, const BYTE *item)
{
	BYTE *stored = horses_items(horses) + (size_t)place * game->containers->item_size;

	memcpy(stored, item, game->containers->item_size);
	stored[ITEM_FLAGS] |= ITEM_CONTAINED;
}

/* Brings the horses' stored items up to date with the window's. */
static void store_saddlebags(void)
{
	size_t size = game->containers->item_size;
	BYTE *stored = horses_items(saddlebags.horses);
	int count, i;

	for (count = 0; window_item(count) >= 0; count++)
		if (item_type(town_item(window_item(count))) <= 0)
			return;
	for (i = 0; i < count; i++) {
		saddlebags.numbers[i] = window_item(i);
		store_horses_item(saddlebags.horses, i, town_item(saddlebags.numbers[i]));
	}
	memset(stored + (size_t)count * size, 0, (game->containers->item_count - (size_t)count) * size);
	saddlebags.count = count;
}

/* Takes the horses' items out of the town's list. One from the window that is still on the pointer goes back to the horses. */
static void end_saddlebags(void)
{
	const struct containers *containers = game->containers;
	const BYTE *carried = (const BYTE *)(DWORD_PTR)containers->carried;
	int i;

	if (item_type(carried) > 0 && *(const short *)(DWORD_PTR)containers->carried_from == ITEM_FROM_WINDOW &&
		saddlebags.count < (int)containers->item_count) {
		store_horses_item(saddlebags.horses, saddlebags.count, carried);
		/* put_back(0) only takes the item off the pointer. */
		((void (__cdecl *)(int))(DWORD_PTR)containers->put_back.address)(0);
	}
	for (i = 0; i < saddlebags.count; i++)
		*(short *)town_item(saddlebags.numbers[i]) = -1;
	for (i = 0; i < (int)containers->item_count; i++)
		set_window_item(i, (int)containers->window_end);
	saddlebags.open = FALSE;
	if (game_mode() == MODE_TOWN)
		((void (__cdecl *)(void))(DWORD_PTR)game->horses->mark_items.address)();
}

static void update_saddlebags(void)
{
	if (!saddlebags.open)
		return;
	/* The window is still there behind another screen, such as a member's skills, and shows again after it. */
	if (game_screen() == SCREEN_ITEMS)
		store_saddlebags();
	else if (game_screen() == SCREEN_NORMAL)
		end_saddlebags();
}

/*
 * The item window is dark leather while it shows saddlebags. The game draws the
 * window on its picture each time, over a fresh fill of light wood, and frees the
 * picture when the window closes, so the leather replaces that fill and is gone
 * with the window. It is made from the game's pictures: the frame is the window's
 * own in the colours of the buttons' dark wood, and the leather is the grain of
 * two blank buttons, drawn out until it no longer looks like wood. The game's
 * black text and lines don't show on it, so they are light.
 */
#define LEATHER_WIDTH 173
#define LEATHER_HEIGHT 272
#define LEATHER_STRIDE 520
#define LEATHER_LINE_COLOUR 132, 74, 50
#define LEATHER_TEXT_COLOUR RGB(255, 236, 190)
#define LEATHER_SHADOW_COLOUR RGB(20, 7, 4)

static struct {
	BOOL started, made;
	/* As in the window's picture: blue, green and red for each pixel, from the bottom row to the top one. */
	BYTE pixels[LEATHER_HEIGHT][LEATHER_STRIDE];
} leather;

/* The buttons' dark wood, from its darkest colours to its lightest, in the order of the pixels. */
static const BYTE dark_wood[9][3] = {
	{0, 1, 28}, {0, 2, 47}, {1, 4, 60}, {3, 8, 69}, {8, 17, 74}, {13, 22, 81}, {14, 29, 90}, {17, 39, 113}, {46, 71, 143},
};

/* The pixels of a picture that the game has loaded, if it is as expected: 24 bits deep and with the bottom row first. */
static BOOL picture_pixels(DWORD picture, DIBSECTION *info)
{
	/* The picture's HBITMAP is at +8. */
	return picture && GetObjectA(*(HBITMAP *)(DWORD_PTR)(picture + 8), sizeof(*info), info) == sizeof(*info) &&
		info->dsBm.bmBits && info->dsBm.bmBitsPixel == 24 && info->dsBmih.biHeight > 0;
}

static const BYTE *picture_pixel(const DIBSECTION *info, int x, int y)
{
	return (const BYTE *)info->dsBm.bmBits + (info->dsBm.bmHeight - 1 - y) * info->dsBm.bmWidthBytes + x * 3;
}

static int mirror(int i, int length)
{
	i %= 2 * length;
	return i < length ? i : 2 * length - 1 - i;
}

/* One colour of the grain of the blank button that starts at left, at a point in 256ths of a pixel, mirrored past its edges. */
static int button_grain(const DIBSECTION *buttons, int left, int x, int y, int colour)
{
	int sum = 0, i;

	for (i = 0; i < 4; i++) {
		int right = i & 1, down = i >> 1;

		sum += picture_pixel(buttons, left + mirror((x >> 8) + right, 94), 135 + mirror((y >> 8) + down, 15))[colour] *
			(right ? x & 255 : 256 - (x & 255)) * (down ? y & 255 : 256 - (y & 255));
	}
	return sum >> 16;
}

static void make_leather(void)
{
	const struct horses *horses = game->horses;
	DWORD (__cdecl *load)(DWORD) = (DWORD (__cdecl *)(DWORD))(DWORD_PTR)horses->load_picture.address;
	void (__cdecl *release)(DWORD) = (void (__cdecl *)(DWORD))(DWORD_PTR)horses->free_picture.address;
	DWORD window = load(horses->picture_id), buttons = load(horses->buttons_id);
	DIBSECTION light, wood;
	int x, y, i;

	GdiFlush();
	if (picture_pixels(window, &light) && picture_pixels(buttons, &wood) &&
		light.dsBm.bmWidth == LEATHER_WIDTH && light.dsBm.bmHeight == LEATHER_HEIGHT &&
		wood.dsBm.bmWidth >= 201 && wood.dsBm.bmHeight >= 150) {
		for (y = 0; y < LEATHER_HEIGHT; y++)
			for (x = 0; x < LEATHER_WIDTH; x++) {
				BYTE *pixel = &leather.pixels[LEATHER_HEIGHT - 1 - y][x * 3];

				if (x >= 6 && x < LEATHER_WIDTH - 8 && y >= 6 && y < LEATHER_HEIGHT - 8) {
					for (i = 0; i < 3; i++) {
						int brown = button_grain(&wood, 4, x * 128 + y * 28, y * 59, i);
						int red = button_grain(&wood, 107, x * 105 + 20 * 256, y * 44 + 5 * 256, i);

						pixel[i] = (BYTE)(brown + (red - brown) * 2 / 5);
					}
				} else {
					const BYTE *old = picture_pixel(&light, x, y);
					/* The place among dark_wood's colours, in 256ths, for a light wood whose middle is a grey of 205. */
					int shade = 1024 + (old[2] * 3 + old[1] * 6 + old[0] - 2050) * 3 / 2;

					shade = shade < 0 ? 0 : shade > 2047 ? 2047 : shade;
					for (i = 0; i < 3; i++) {
						int dark = dark_wood[shade >> 8][i];

						pixel[i] = (BYTE)(dark + (dark_wood[(shade >> 8) + 1][i] - dark) * (shade & 255) / 256);
					}
				}
			}
		leather.made = TRUE;
	}
	if (window)
		release(window);
	if (buttons)
		release(buttons);
}

static BOOL leather_shown(void)
{
	return saddlebags.open && leather.made && game_screen() == SCREEN_ITEMS;
}

/* Replaces the item window's fill with light wood. */
static void __cdecl fill_item_window(DWORD picture, DWORD empty, int left, int top, int right, int bottom, int wood)
{
	DIBSECTION info;

	if (leather_shown() && picture_pixels(picture, &info) && info.dsBm.bmWidth == LEATHER_WIDTH &&
		info.dsBm.bmHeight == LEATHER_HEIGHT && info.dsBm.bmWidthBytes == LEATHER_STRIDE) {
		GdiFlush();
		memcpy(info.dsBm.bmBits, leather.pixels, sizeof(leather.pixels));
		return;
	}
	((void (__cdecl *)(DWORD, DWORD, int, int, int, int, int))(DWORD_PTR)game->horses->fill.address)(
		picture, empty, left, top, right, bottom, wood);
}

/* Replaces the item window's outline of a cell. */
static void __cdecl outline_cell(HDC dc, int left, int top, int right, int bottom, int red, int green, int blue)
{
	void (__cdecl *outline)(HDC, int, int, int, int, int, int, int) =
		(void (__cdecl *)(HDC, int, int, int, int, int, int, int))(DWORD_PTR)game->horses->outline.address;

	if (leather_shown())
		outline(dc, left, top, right, bottom, LEATHER_LINE_COLOUR);
	else
		outline(dc, left, top, right, bottom, red, green, blue);
}

/* Replaces the item window's writing of a line of the description. */
static void __cdecl write_description(HDC dc, int left, int top, int right, int bottom, const char *text, int flags, int size, int colour)
{
	void (__cdecl *plain)(HDC, int, int, int, int, const char *, int, int) =
		(void (__cdecl *)(HDC, int, int, int, int, const char *, int, int))(DWORD_PTR)game->horses->write_plain.address;

	if (!leather_shown()) {
		((void (__cdecl *)(HDC, int, int, int, int, const char *, int, int, int))(DWORD_PTR)game->horses->write.address)(
			dc, left, top, right, bottom, text, flags, size, colour);
		return;
	}
	SetTextColor(dc, LEATHER_SHADOW_COLOUR);
	plain(dc, left + 1, top + 1, right + 1, bottom + 1, text, flags, size);
	SetTextColor(dc, LEATHER_TEXT_COLOUR);
	plain(dc, left, top, right, bottom, text, flags, size);
	/* As the game's own routine leaves it. */
	SetTextColor(dc, RGB(0, 0, 0));
}

static void start_leather(const struct horses *horses)
{
	size_t i;

	if (!check_routine(&horses->free_picture) || !check_routine(&horses->fill) || !check_routine(&horses->outline) ||
		!check_routine(&horses->write) || !check_routine(&horses->write_plain) ||
		!calls(horses->fill_call, horses->fill.address) || !calls(horses->outline_call, horses->outline.address))
		return;
	for (i = 0; i < sizeof(horses->write_calls) / sizeof(horses->write_calls[0]); i++)
		if (!calls(horses->write_calls[i], horses->write.address))
			return;
	redirect_call(horses->fill_call, horses->fill.address, fill_item_window);
	redirect_call(horses->outline_call, horses->outline.address, outline_cell);
	for (i = 0; i < sizeof(horses->write_calls) / sizeof(horses->write_calls[0]); i++)
		redirect_call(horses->write_calls[i], horses->write.address, write_description);
	leather.started = TRUE;
}

static void close_saddlebags(void)
{
	DWORD *picture = (DWORD *)(DWORD_PTR)game->horses->picture;

	update_saddlebags();
	if (!saddlebags.open)
		return;
	end_saddlebags();
	if (game_screen() == SCREEN_ITEMS) {
		*(short *)(DWORD_PTR)game->look_click->screen = SCREEN_NORMAL;
		/* As the game does when the window closes, so that the next one doesn't have the leather's frame. */
		if (leather.started && *picture) {
			((void (__cdecl *)(DWORD))(DWORD_PTR)game->horses->free_picture.address)(*picture);
			*picture = 0;
		}
		draw_view();
	}
}

/* Whether the party is next to horses on a tile, with nothing in the way. */
static BOOL beside_horses(WORD tile)
{
	const struct containers *containers = game->containers;
	BYTE (__cdecl *adjacent)(DWORD, DWORD) = (BYTE (__cdecl *)(DWORD, DWORD))(DWORD_PTR)game->look_click->adjacent;
	int i;

	if (game_mode() == MODE_OUTDOORS)
		return adjacent(*(const WORD *)(DWORD_PTR)game->horses->party_tile, tile);
	for (i = 0; i < PARTY_SIZE; i++)
		/* The way as the game checks it for mounting the horses. */
		if (((BYTE (__cdecl *)(int))(DWORD_PTR)containers->present.address)(i) && adjacent(member_tile(i), tile) &&
			((BYTE (__cdecl *)(DWORD, DWORD, int, int))(DWORD_PTR)containers->clear_path.address)(member_tile(i), tile, 0, 0))
			return TRUE;
	return FALSE;
}

static BOOL own_horses(int number)
{
	const struct horses *horses = game->horses;
	const BYTE *record = (const BYTE *)(DWORD_PTR)(horses->records + (DWORD)number * horses->record_size);

	return record[horses->exists] && !record[horses->not_yours];
}

/* The number of the party's horses on a tile, or -1. */
static int own_horses_at(WORD tile)
{
	int number = ((short (__cdecl *)(DWORD))(DWORD_PTR)game->horses->at.address)(tile);

	return number >= 0 && number < STORED_TOWNS - TOWNS && own_horses(number) ? number : -1;
}

static BOOL horses_cover(int x, int y, POINT point)
{
	WORD tile = MAKEWORD(x, y);
	RECT rect = look_target_rect(tile);

	return PtInRect(&rect, point) && own_horses_at(tile) >= 0 && beside_horses(tile);
}

/* Adds an item to the town's list, in the container on the window's tile. Returns its number, or -1 when the list is full. */
static int add_town_item(const BYTE *record)
{
	const struct containers *containers = game->containers;
	int number = free_item();
	BYTE *item;

	if (number < 0)
		return -1;
	item = town_item(number);
	memcpy(item, record, containers->item_size);
	memcpy(item + sizeof(short), (const void *)(DWORD_PTR)containers->window_tile, sizeof(WORD));
	item[ITEM_FLAGS] |= ITEM_CONTAINED;
	return number;
}

/*
 * The number of the horses whose saddlebags a click at a point of the view opens,
 * with their tile, or -1. While the party rides outdoors, its own tile stands for
 * the horses, also when Look asks for a tile.
 */
static int horses_clicked(POINT point, WORD *tile)
{
	int riding = *(const short *)(DWORD_PTR)game->horses->riding;
	RECT rect;

	if (riding < 0)
		return game_screen() == SCREEN_NORMAL && find_tile(horses_cover, point, tile) ? own_horses_at(*tile) : -1;
	*tile = *(const WORD *)(DWORD_PTR)game->horses->party_tile;
	rect = look_target_rect(*tile);
	return game_mode() == MODE_OUTDOORS && riding < STORED_TOWNS - TOWNS && own_horses(riding) && PtInRect(&rect, point) ?
		riding : -1;
}

/* Opens the item window for the party's horses at a point of the main window. Returns FALSE when there are none that it can open. */
static BOOL open_saddlebags(POINT position)
{
	const struct containers *containers = game->containers;
	const struct horses *horses = game->horses;
	POINT point = {position.x - containers->view.x, position.y - containers->view.y};
	int number, count, free = 0, i;
	const BYTE *stored;
	char line[64];
	WORD tile;

	if (!saddlebags.started || saddlebags.open || (game_screen() != SCREEN_NORMAL && game_screen() != SCREEN_LOOK) ||
		(game_mode() != MODE_TOWN && game_mode() != MODE_OUTDOORS) ||
		*(const short *)(DWORD_PTR)containers->carried > 0 ||
		!PtInRect((const RECT *)(DWORD_PTR)horses->view_rect, point))
		return FALSE;
	number = horses_clicked(point, &tile);
	if (number < 0)
		return FALSE;
	saddlebags.horses = number;
	stored = horses_items(saddlebags.horses);
	count = count_horses_items(saddlebags.horses);
	if (game_mode() == MODE_OUTDOORS) {
		/* The list isn't in use outdoors, and its tiles are those of a town, so any of those does. */
		for (i = 0; i < (int)containers->item_count; i++)
			*(short *)town_item(i) = -1;
		tile = 0;
	}
	for (i = 0; i < (int)containers->item_count; i++)
		free += item_type(town_item(i)) <= 0;
	if (free < count) {
		write_container_line("You can't open the saddlebags: this town has too many items.");
		return TRUE;
	}
	*(WORD *)(DWORD_PTR)containers->window_tile = tile;
	for (i = 0; i < (int)containers->item_count; i++)
		set_window_item(i, i < count ? add_town_item(stored + (size_t)i * containers->item_size) : (int)containers->window_end);
	*(short *)(DWORD_PTR)containers->window_scroll = 0;
	*(BYTE *)(DWORD_PTR)horses->taken = 0;
	if (!*(const DWORD *)(DWORD_PTR)horses->picture)
		*(DWORD *)(DWORD_PTR)horses->picture =
			((DWORD (__cdecl *)(DWORD))(DWORD_PTR)horses->load_picture.address)(horses->picture_id);
	if (leather.started && !leather.made)
		make_leather();
	*(short *)(DWORD_PTR)game->look_click->screen = SCREEN_ITEMS;
	saddlebags.open = TRUE;
	store_saddlebags();
	wsprintfA(line, "You open the saddlebags (%d of %d items).", count, SADDLEBAG_ITEMS);
	write_container_line(line);
	draw_view();
	return TRUE;
}

/* Puts a party member's item on the pointer into the open saddlebags. Returns its number, or -1 when there is no room for it. */
static int put_in_saddlebags(void)
{
	const struct containers *containers = game->containers;
	BYTE carried[ITEM_SIZE + sizeof(DWORD)] = {0};
	char name[256];
	int number;

	if (window_item(SADDLEBAG_ITEMS - 1) >= 0) {
		write_container_line("You can't put it in: the saddlebags are full.");
		return -1;
	}
	memcpy(carried, (const void *)(DWORD_PTR)containers->carried, containers->item_size);
	number = add_town_item(carried);
	if (number < 0) {
		write_container_line("You can't put it in: this town has too many items.");
		return -1;
	}
	write_item_name(name, (const DWORD *)(const void *)carried);
	write_put_down(*(const short *)(DWORD_PTR)containers->carried_from, name, "in the", "saddlebags");
	/* put_back(0) only takes the item off the pointer. */
	((void (__cdecl *)(int))(DWORD_PTR)containers->put_back.address)(0);
	return number;
}

static int __cdecl horses_close(struct hook *hook, uint32_t *stack)
{
	(void)hook;
	(void)stack;
	close_saddlebags();
	return 0;
}

static void clear_horses_items(int horses)
{
	memset(horses_items(horses), 0, game->containers->item_count * game->containers->item_size);
}

static int __cdecl horses_load_entered(struct hook *hook, uint32_t *stack)
{
	horses_close(hook, stack);
	return 1;
}

static void __cdecl horses_loaded(struct hook *hook, int returned, uint32_t result)
{
	int i;

	(void)hook;
	(void)returned;
	(void)result;
	for (i = 0; i < STORED_TOWNS - TOWNS; i++)
		if (!own_horses(i))
			clear_horses_items(i);
}

static int __cdecl horses_new_game(struct hook *hook, uint32_t *stack)
{
	int i;

	horses_close(hook, stack);
	for (i = 0; i < STORED_TOWNS - TOWNS; i++)
		clear_horses_items(i);
	return 0;
}

static BOOL hook_horses(struct hook *hook, const struct hooked_routine *routine, int (__cdecl *enter)(struct hook *, uint32_t *))
{
	hook->function = routine->address;
	memcpy(hook->start, routine->start, sizeof(routine->start));
	hook->length = routine->length;
	hook->enter = enter;
	return hook_install(hook);
}

static void start_horses(const struct horses *horses)
{
	if (!check_routine(&horses->at) || !check_routine(&horses->load_picture) || !check_routine(&horses->mark_items))
		return;
	/* The horses' items are only safe with all three. */
	if (!hook_horses(&horses_save_hook, &horses->save, horses_close))
		return;
	horses_load_hook.exit = horses_loaded;
	if (!hook_horses(&horses_load_hook, &horses->load, horses_load_entered)) {
		hook_remove(&horses_save_hook);
		return;
	}
	if (!hook_horses(&horses_new_game_hook, &horses->new_game, horses_new_game)) {
		hook_remove(&horses_load_hook);
		hook_remove(&horses_save_hook);
		return;
	}
	saddlebags.started = TRUE;
	start_leather(horses);
}

/* Replaces the handler's test of whether a click with an item on the pointer is in the view. */
static int __cdecl dropped_in_view(int x, int y, const RECT *view)
{
	drop_point.x = x;
	drop_point.y = y;
	return PtInRect(view, drop_point);
}

/* Replaces the handler's drop of a party member's item. The item and the tile are the last three or four arguments. */
static void __cdecl dropped(DWORD member, DWORD a, DWORD b, DWORD c, DWORD d)
{
	const struct containers *containers = game->containers;
	BOOL three = containers->item_size > 2 * sizeof(DWORD);
	DWORD item[3] = {a, b, three ? c : 0};
	WORD target = (WORD)(three ? d : c), tile;

	/* The game asks before it destroys the item. */
	if (game_mode() == MODE_OUTDOORS) {
		((void (__cdecl *)(DWORD, DWORD, DWORD, DWORD, DWORD))(DWORD_PTR)containers->drop)(member, a, b, c, d);
		return;
	}
	if (game_mode() == MODE_TOWN) {
		if (find_tile(container_covers, drop_point, &tile)) {
			if (put_down(tile, TRUE) < 0)
				put_back();
			return;
		}
		if (find_tile(drop_covers, drop_point, &tile)) {
			int x = (signed char)LOBYTE(tile), y = (signed char)HIBYTE(tile);

			if (is_table(x, y) && can_reach(x, y))
				target = tile;
		}
	}
	drop_item((int)(short)member, item, target, FALSE);
}

/* Whether the item window shows a container's items. Otherwise it shows those on the ground around the party. */
static BOOL shows_container(void)
{
	WORD tile = *(const WORD *)(DWORD_PTR)game->containers->window_tile;

	return saddlebags.open || is_container((signed char)LOBYTE(tile), (signed char)HIBYTE(tile));
}

/*
 * Puts a party member's item on the pointer down: at a place in the item
 * window while that shows a container's items, or else at the member's feet.
 * Returns FALSE when the town has no room for it.
 */
static BOOL put_down_carried(int place)
{
	const struct containers *containers = game->containers;
	BOOL window = game_screen() == SCREEN_ITEMS, contained = window && shows_container();
	int member = *(const short *)(DWORD_PTR)containers->carried_from;
	int number = contained && saddlebags.open ? put_in_saddlebags() :
		put_down(contained ? *(const WORD *)(DWORD_PTR)containers->window_tile : member_tile(member), contained);
	int end = 0;

	if (number < 0)
		return FALSE;
	/* The drop routine takes one point, and the click handler takes another after a drop in the view. */
	((void (__cdecl *)(int, int))(DWORD_PTR)containers->spend)(member, 1);
	if (contained) {
		show_in_window(number, place);
	} else if (window) {
		while (window_item(end) >= 0)
			end++;
		if (end < (int)containers->item_count)
			set_window_item(end, number);
		draw_view();
	}
	return TRUE;
}

/* Whether the item on the pointer is a party member's. */
static BOOL carries_member_item(void)
{
	const struct containers *containers = game->containers;
	int from = *(const short *)(DWORD_PTR)containers->carried_from;

	return *(const short *)(DWORD_PTR)containers->carried > 0 && from >= 0 && from < PARTY_SIZE;
}

/* Whether the party can put items down: on the ground, or outdoors only into saddlebags. */
static BOOL can_put_down(void)
{
	return game_mode() == MODE_TOWN || game_mode() == MODE_COMBAT || saddlebags.open;
}

/* Whether a click with these keys held puts an item in the inventory down at once. */
static BOOL puts_down(WPARAM keys)
{
	return containers_started && (keys & MK_CONTROL) && (keys & MK_SHIFT) && can_put_down() &&
		(game_screen() == SCREEN_NORMAL || game_screen() == SCREEN_ITEMS) &&
		*(const short *)(DWORD_PTR)game->containers->carried <= 0;
}

/* Has the game handle a click in the main window, and notes what else to do with it. */
static LRESULT handle_click(HWND window, UINT message, WPARAM keys, LPARAM position)
{
	POINT point = {(short)LOWORD(position), (short)HIWORD(position)};
	LRESULT result;

	if ((message == WM_RBUTTONDOWN || (message == WM_LBUTTONDOWN && game_screen() == SCREEN_LOOK)) && open_saddlebags(point))
		return 0;
	putting_down = message == WM_LBUTTONDOWN && puts_down(keys);
	describing = message == WM_RBUTTONDOWN;
	result = CallWindowProcA(game_proc, window, message, keys, position);
	putting_down = FALSE;
	describing = FALSE;
	return result;
}

/* Opens the dialog with an item's description. */
static void describe_item(int member, int slot, const BYTE *record)
{
	const struct containers *containers = game->containers;
	DWORD describe = containers->describe.address, item[3] = {0};

	/* The dialog handles other messages while it is open. */
	describing = FALSE;
	memcpy(item, record, containers->item_size);
	/* The item is as many DWORDs as it takes. */
	if (containers->item_size > 2 * sizeof(DWORD))
		((void (__cdecl *)(int, int, DWORD, DWORD, DWORD, int))(DWORD_PTR)describe)(member, slot, item[0], item[1],
			item[2], 0);
	else
		((void (__cdecl *)(int, int, DWORD, DWORD, int))(DWORD_PTR)describe)(member, slot, item[0], item[1], 0);
}

/* The slot at a point in Avernum 1's inventory, or -1. The slots for worn items come first, and the pack's follow. */
static int inventory_slot(POINT point)
{
	const struct containers *containers = game->containers;
	const RECT *worn = (const RECT *)(DWORD_PTR)containers->worn_slots;
	const RECT *rows = (const RECT *)(DWORD_PTR)containers->pack_rows;
	int i;

	for (i = 0; i < WORN_SLOTS; i++)
		if (PtInRect(&worn[i], point))
			return i;
	for (i = 0; i < PACK_ROWS; i++)
		if (PtInRect(&rows[i * PACK_RECTS], point))
			return WORN_SLOTS + GetScrollPos(*(const HWND *)(DWORD_PTR)containers->pack_scroll, SB_CTL) + i;
	return -1;
}

/* Opens the description of the item at a point in Avernum 1's inventory. Returns FALSE when there is none. */
static BOOL describe_in_inventory(POINT point)
{
	const struct containers *containers = game->containers;
	int member = *(const short *)(DWORD_PTR)containers->active_member, slot = inventory_slot(point);
	const BYTE *item = (const BYTE *)(DWORD_PTR)(containers->member_items + (DWORD)member * containers->member_size +
		(DWORD)slot * containers->item_size);

	if (slot < 0 || *(const short *)item <= 0)
		return FALSE;
	describe_item(member, slot, item);
	return TRUE;
}

/* Replaces the handler's call for a click in the inventory, which picks an item up, and puts that item down when putting_down is set. */
static void __cdecl inventory_clicked(int x, int y, DWORD control, BYTE *acted, DWORD help, DWORD flag)
{
	const struct containers *containers = game->containers;

	if (describing && containers->worn_slots && !(WORD)help && *(const short *)(DWORD_PTR)containers->carried <= 0) {
		POINT point = {x, y};

		if (describe_in_inventory(point))
			return;
	}
	((void (__cdecl *)(int, int, DWORD, BYTE *, DWORD, DWORD))(DWORD_PTR)containers->click_inventory)(x, y, control,
		acted, help, flag);
	if (!putting_down || !carries_member_item())
		return;
	if (!put_down_carried(TOWN_ITEMS))
		put_back();
	else if (game_mode() == MODE_COMBAT && game_screen() != SCREEN_ITEMS)
		/* With the item window open, the turn goes on until it closes. */
		*acted = 1;
}

/* Replaces the game's question of how many of a stack to pick up. */
static int __cdecl how_many(int most)
{
	return putting_down ? most : ((short (__cdecl *)(int))(DWORD_PTR)game->containers->how_many)(most);
}

/* Replaces the handler's call for a click while the item window is open, which returns the item on the pointer to where it is from. */
static void __cdecl window_clicked(int x, int y, DWORD control, DWORD acted, DWORD help)
{
	const struct containers *containers = game->containers;
	POINT point = item_window_point(x, y);

	if (describing && !(WORD)help && *(const short *)(DWORD_PTR)containers->carried <= 0 &&
		game_screen() == SCREEN_ITEMS) {
		int number = window_item(window_place(point));

		if (number >= 0) {
			describe_item(PARTY_SIZE, 0, (const BYTE *)(DWORD_PTR)containers->items + (DWORD)number * containers->item_size);
			return;
		}
	}
	if (!(WORD)help && *(const short *)(DWORD_PTR)containers->carried > 0 && can_put_down() &&
		game_screen() == SCREEN_ITEMS && in_item_window(point)) {
		int place = window_place(point);

		if (scroll_window(point))
			return;
		if (carries_member_item()) {
			if (put_down_carried(place))
				return;
		} else if (*(const short *)(DWORD_PTR)containers->carried_from == ITEM_FROM_WINDOW && shows_container()) {
			int number = free_item();

			put_back();
			show_in_window(number, place);
			return;
		}
	}
	clicked_item = (BYTE)control ? -1 : window_item(window_place(point));
	((void (__cdecl *)(int, int, DWORD, DWORD, DWORD))(DWORD_PTR)containers->click_window)(x, y, control, acted, help);
	clicked_item = -1;
}

static void start_containers(const struct containers *containers)
{
	DWORD point_in_rect = game->look_click->point_in_rect;

	if (!check_routine(&containers->terrain_record) || !check_routine(&containers->crate_at) ||
		!check_routine(&containers->barrel_at) || !check_routine(&containers->present) ||
		!check_routine(&containers->clear_path) || !check_routine(&containers->item_name) ||
		!check_routine(&containers->put_back) || !check_routine(&containers->describe) ||
		!calls(containers->window_call, containers->click_window) ||
		!calls(containers->view_call, point_in_rect) || !calls(containers->drop_call, containers->drop) ||
		!calls(containers->how_many_call, containers->how_many) ||
		!calls(containers->inventory_call, containers->click_inventory))
		return;
	redirect_call(containers->window_call, containers->click_window, window_clicked);
	redirect_call(containers->view_call, point_in_rect, dropped_in_view);
	redirect_call(containers->drop_call, containers->drop, dropped);
	redirect_call(containers->how_many_call, containers->how_many, how_many);
	redirect_call(containers->inventory_call, containers->click_inventory, inventory_clicked);
	containers_started = TRUE;
	if (game->horses)
		start_horses(game->horses);
	if (containers->pick_up.address && check_routine(&containers->pick_up))
		redirect_call(containers->give_call, containers->give, window_item_given);
}

/*
 * The party can have 30,000 gold in every game, as in Blades of Avernum and the
 * later games, and not 9,000 in Avernum 1 or 15,000 in Avernum 2 and 3. The
 * gold is an i16, and the games add to it before they limit it, so with the
 * higher limit a gain could take it above 32,767, which reads as below 0 and
 * would leave the party with nothing. The additions are made safe for that.
 */
#define GOLD_LIMIT 30000

/* Replaces the call that limits gold after an addition. The gold and the gain are at most 32,767 each, so the WORD still has their sum. */
static int __cdecl limit_gold(int low, int high, int value)
{
	(void)low;
	return min((WORD)value, high);
}

/* Replaces the code that adds the gold that comes with an item. */
static void __cdecl add_gift(int amount)
{
	short *gold = (short *)(DWORD_PTR)game->gold->gold;

	*gold = (short)min(*gold + (short)amount, GOLD_LIMIT);
}

static void start_gold(const struct gold *gold)
{
	/* push limit; mov eax, [ebp + 0x1C] and add word ptr [gold], ax; push [ebp + 0x1C], call add_gift, pop ecx and nop. */
	BYTE push[5] = {0x68}, gift[10] = {0x8B, 0x45, 0x1C, 0x66, 0x01, 0x05};
	BYTE call[10] = {0xFF, 0x75, 0x1C, 0xE8, 0, 0, 0, 0, 0x59, 0x90};
	DWORD limit = GOLD_LIMIT, offset = (DWORD)(DWORD_PTR)add_gift - (gold->gift + 8);
	size_t i;

	memcpy(push + 1, &gold->limit, sizeof(gold->limit));
	memcpy(gift + 6, &gold->gold, sizeof(gold->gold));
	memcpy(call + 4, &offset, sizeof(offset));
	/* The higher limit is only safe with all of the changes. */
	for (i = 0; i < ARRAYSIZE(gold->limits); i++)
		if (gold->limits[i] && !has_code(gold->limits[i], push, sizeof(push)))
			return;
	for (i = 0; i < ARRAYSIZE(gold->additions); i++)
		if (gold->additions[i] && !calls(gold->additions[i], gold->clamp))
			return;
	if (gold->gift && !has_code(gold->gift, gift, sizeof(gift)))
		return;
	for (i = 0; i < ARRAYSIZE(gold->limits); i++)
		if (gold->limits[i])
			write_code(gold->limits[i] + 1, &limit, sizeof(limit));
	for (i = 0; i < ARRAYSIZE(gold->additions); i++)
		if (gold->additions[i])
			redirect_call(gold->additions[i], gold->clamp, limit_gold);
	if (gold->gift)
		write_code(gold->gift, call, sizeof(call));
}

/*
 * The lines that say the game was saved or loaded name the file: "Save: Game
 * saved to Delan.sav." and "Load: Game loaded from Delan.sav.", in place of
 * "Save: Game saved." and "Load: Save file loaded.". The game writes them
 * after it has saved or loaded, so its path is that file's by then.
 */
static void write_save_line(const char *format, const char *text)
{
	const struct save_lines *save = game->save_lines;
	void (__cdecl *log)(const char *) = (void (__cdecl *)(const char *))(DWORD_PTR)save->log;
	const char *path = (const char *)(DWORD_PTR)save->path;
	/* wsprintfA writes at most 1024 bytes. */
	char name[MAX_PATH], sentence[1024], line[LOG_LINE_LENGTH + 1];
	const char *at = sentence;
	size_t length = 0, start = 0;

	while (length < save->path_size && path[length]) {
		if (path[length] == '\\' || path[length] == '/')
			start = length + 1;
		length++;
	}
	if (length == start || length - start >= sizeof(name)) {
		log(text);
		return;
	}
	memcpy(name, path + start, length - start);
	name[length - start] = 0;
	wsprintfA(sentence, format, name);
	while (next_log_line(sentence, &at, line))
		log(line);
}

static void __cdecl saved_line(const char *text)
{
	write_save_line("Save: Game saved to %s.", text);
}

static void __cdecl loaded_line(const char *text)
{
	write_save_line("Load: Game loaded from %s.", text);
}

static void start_save_lines(const struct save_lines *save)
{
	redirect_call(save->saved, save->log, saved_line);
	redirect_call(save->loaded, save->log, loaded_line);
}

/*
 * A completed quest and its reward come as one line: "Quest completed: Get
 * Research Books. Reward: 100 coins, 150 experience each, reputation +1 (now
 * 54).", in
 * place of "A quest has been completed." and the lines of the reward. While a
 * script routine runs, the reward lines and the level lines are held back; as
 * the outermost one returns, the line goes to the log if a quest was
 * completed, followed by the level lines, and otherwise the held lines go as
 * the game wrote them. An added quest comes as "Quest added: Get Research
 * Books.", after those, so that a quest that follows on from a completed one
 * comes after it. A reputation change that reaches another word says so:
 * "Your reputation is now "Well Known".", at the end of the quest's line or
 * after the game's reputation line.
 */
#define QUEST_SCRIPTS 16
#define HELD_LINES 32
#define NOTED_QUESTS 8

enum reward { REWARD_GOLD, REWARD_EXPERIENCE, REWARD_LEVEL, REWARD_REPUTATION };

/*
 * A reward line held back: what it gives, the arguments of the call that
 * writes it, and for a reputation change, the reputation before it.
 */
struct held_line {
	enum reward reward;
	DWORD arguments[7];
	int reputation_before;
};

typedef void (__cdecl *line_function)(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD);
typedef void (__cdecl *coloured_line_function)(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD);

static struct hook quest_script_hooks[QUEST_SCRIPTS], quest_set_hook, reputation_change_hook;
/*
 * How many script routines the game is inside, the quest that set last
 * started on, and the reputation as the last reputation change started.
 */
static int quest_depth;
static int quest_number;
static int reputation_change_before;
/*
 * While a script runs: the held lines, the quests completed and added and the
 * flag of their lines, and the reputation as it started.
 */
static struct held_line held_lines[HELD_LINES];
static int held_count;
static int completed_quests[NOTED_QUESTS], added_quests[NOTED_QUESTS];
static int completed_count, added_count, quest_flag;
static int reputation_before;

static int party_reputation(void)
{
	return *(const short *)(DWORD_PTR)game->quest_lines->reputation;
}

/*
 * Writes "Your reputation is now "Well Known"." into sentence, which holds
 * size bytes, if the reputation's word changed from before to after, and
 * otherwise leaves it empty. The word is quoted as the character screen shows
 * it: some only rank one step against the next, such as "More Popular" below
 * "Very Popular", which would read wrongly as a plain adjective after a fall.
 */
static void reputation_word_sentence(int before, int after, char *sentence, int size)
{
	const struct quest_lines *quests = game->quest_lines;
	char word[64], text[128];

	sentence[0] = 0;
	if (before < 0 || after < 0 || before / (int)quests->reputation_step == after / (int)quests->reputation_step)
		return;
	if (LoadStringA(GetModuleHandleW(NULL), quests->reputation_words + after / quests->reputation_step, word, sizeof(word)) <= 0)
		return;
	wsprintfA(text, "Your reputation is now \"%s\".", word);
	lstrcpynA(sentence, text, size);
}

static void write_held_line(const struct held_line *held)
{
	const DWORD *a = held->arguments;
	char sentence[128];

	if (held->reward == REWARD_GOLD) {
		((line_function)(DWORD_PTR)game->quest_lines->line)(a[0], a[1], a[2], a[3], a[4], a[5]);
		return;
	}
	((coloured_line_function)(DWORD_PTR)game->quest_lines->coloured_line)(a[0], a[1], a[2], a[3], a[4], a[5], a[6]);
	/* The game takes the total as 16 bits; the word's line has the reputation line's colour. */
	if (held->reward == REWARD_REPUTATION) {
		reputation_word_sentence(held->reputation_before, (short)a[4], sentence, sizeof(sentence));
		if (sentence[0])
			((void (__cdecl *)(const char *, int))(DWORD_PTR)game->quest_lines->log)(sentence, (int)a[6]);
	}
}

/* Holds a reward line while a script runs, or else writes it. */
static void hold_line(enum reward reward, const DWORD arguments[7])
{
	struct held_line held;

	held.reward = reward;
	held.reputation_before = reputation_change_before;
	memcpy(held.arguments, arguments, sizeof(held.arguments));
	if (quest_depth == 0 || held_count == HELD_LINES) {
		write_held_line(&held);
		return;
	}
	held_lines[held_count++] = held;
}

static void __cdecl gold_line(DWORD a, DWORD b, DWORD c, DWORD d, DWORD amount, DWORD e)
{
	DWORD arguments[7] = {a, b, c, d, amount, e, 0};

	hold_line(REWARD_GOLD, arguments);
}

static void __cdecl experience_line(DWORD a, DWORD b, DWORD c, DWORD d, DWORD amount, DWORD e, DWORD colour)
{
	DWORD arguments[7] = {a, b, c, d, amount, e, colour};

	hold_line(REWARD_EXPERIENCE, arguments);
}

/* The name argument points at the member's record, which doesn't change before the line goes out. */
static void __cdecl level_line(DWORD a, DWORD name, DWORD b, DWORD c, DWORD level, DWORD d, DWORD colour)
{
	DWORD arguments[7] = {a, name, b, c, level, d, colour};

	hold_line(REWARD_LEVEL, arguments);
}

static void __cdecl reputation_line(DWORD a, DWORD b, DWORD c, DWORD d, DWORD total, DWORD e, DWORD colour)
{
	DWORD arguments[7] = {a, b, c, d, total, e, colour};

	hold_line(REWARD_REPUTATION, arguments);
}

static int __cdecl quest_set_entered(struct hook *hook, uint32_t *stack)
{
	quest_number = (short)stack[1];
	return 0;
}

static int __cdecl reputation_change_entered(struct hook *hook, uint32_t *stack)
{
	reputation_change_before = party_reputation();
	return 0;
}

/* Appends text to out, which holds size bytes, cutting it short where it doesn't fit. */
static void append_text(char *out, size_t size, const char *text)
{
	size_t length = strlen(out);

	if (length + 1 < size)
		lstrcpynA(out + length, text, (int)(size - length));
}

/* Appends a space and the quest's name, as a sentence, to out, which holds size bytes. */
static void append_quest_name(char *out, size_t size, int quest)
{
	char name[256], *mark;
	size_t length;

	if (LoadStringA(GetModuleHandleW(NULL), game->quest_lines->quest_names + quest, name, sizeof(name)) <= 0)
		wsprintfA(name, "quest %d", quest);
	/* The game's texts write quotation marks as '_'. */
	for (mark = name; *mark; mark++) {
		if (*mark == '_')
			*mark = '"';
	}
	length = strlen(name);
	while (length > 0 && name[length - 1] == ' ')
		name[--length] = 0;
	append_text(out, size, " ");
	append_text(out, size, name);
	if (length > 0 && name[length - 1] != '.')
		append_text(out, size, ".");
}

/* Writes a quest's sentence to the log with flag, in lines of at most LOG_LINE_LENGTH characters. */
static void write_quest_sentence(const char *sentence, int flag)
{
	char line[LOG_LINE_LENGTH + 1];
	const char *at = sentence;

	while (next_log_line(sentence, &at, line))
		((void (__cdecl *)(const char *, int))(DWORD_PTR)game->quest_lines->log)(line, flag);
}

static void write_quest_added(int quest, int flag)
{
	char sentence[512] = "Quest added:";

	append_quest_name(sentence, sizeof(sentence), quest);
	write_quest_sentence(sentence, flag);
}

/* Replaces "A quest has been added to your list.": in a script, the quest is noted for a line written as it returns. */
static void __cdecl added_line(const char *text, int flag)
{
	quest_flag = flag;
	if (quest_depth > 0 && added_count < NOTED_QUESTS) {
		added_quests[added_count++] = quest_number;
		return;
	}
	write_quest_added(quest_number, flag);
}

/* Replaces "A quest has been completed.": in a script, the quest is noted for the line written as it returns. */
static void __cdecl completed_line(const char *text, int flag)
{
	if (quest_depth > 0 && completed_count < NOTED_QUESTS) {
		completed_quests[completed_count++] = quest_number;
		quest_flag = flag;
		return;
	}
	((void (__cdecl *)(const char *, int))(DWORD_PTR)game->quest_lines->log)(text, flag);
}

/* Writes "Quest completed: <name> Reward: <reward>." to the log. */
static void write_quest_completed(void)
{
	char sentence[1024], part[128];
	int gold = 0, experience = 0, parts = 0, i;
	int reputation = party_reputation() - reputation_before;

	lstrcpynA(sentence, completed_count > 1 ? "Quests completed:" : "Quest completed:", sizeof(sentence));
	for (i = 0; i < completed_count; i++)
		append_quest_name(sentence, sizeof(sentence), completed_quests[i]);
	for (i = 0; i < held_count; i++) {
		/* The game takes the amount as 16 bits. */
		short amount = (short)held_lines[i].arguments[4];

		if (held_lines[i].reward == REWARD_GOLD)
			gold += amount;
		else if (held_lines[i].reward == REWARD_EXPERIENCE)
			experience += amount;
	}
	if (gold != 0) {
		wsprintfA(part, "%s%d coins", parts++ ? ", " : " Reward: ", gold);
		append_text(sentence, sizeof(sentence), part);
	}
	if (experience != 0) {
		wsprintfA(part, "%s%d experience each", parts++ ? ", " : " Reward: ", experience);
		append_text(sentence, sizeof(sentence), part);
	}
	if (reputation != 0) {
		wsprintfA(part, "%sreputation %s%d (now %d)", parts++ ? ", " : " Reward: ", reputation > 0 ? "+" : "", reputation,
			party_reputation());
		append_text(sentence, sizeof(sentence), part);
	}
	if (parts > 0)
		append_text(sentence, sizeof(sentence), ".");
	reputation_word_sentence(reputation_before, party_reputation(), part, sizeof(part));
	if (part[0]) {
		append_text(sentence, sizeof(sentence), " ");
		append_text(sentence, sizeof(sentence), part);
	}
	write_quest_sentence(sentence, quest_flag);
}

static int __cdecl quest_script_entered(struct hook *hook, uint32_t *stack)
{
	if (quest_depth++ == 0) {
		held_count = 0;
		completed_count = 0;
		added_count = 0;
		reputation_before = party_reputation();
	}
	return 1;
}

static void __cdecl quest_script_returned(struct hook *hook, int returned, uint32_t result)
{
	int i;

	if (--quest_depth > 0)
		return;
	if (completed_count > 0)
		write_quest_completed();
	for (i = 0; i < held_count; i++) {
		if (completed_count == 0 || held_lines[i].reward == REWARD_LEVEL)
			write_held_line(&held_lines[i]);
	}
	for (i = 0; i < added_count; i++)
		write_quest_added(added_quests[i], quest_flag);
	held_count = 0;
	completed_count = 0;
	added_count = 0;
}

static void start_quest_lines(const struct quest_lines *quests)
{
	struct hook set = {.function = quests->set.address, .length = quests->set.length, .enter = quest_set_entered};
	struct hook change = {.function = quests->reputation_change.address, .length = quests->reputation_change.length,
		.enter = reputation_change_entered};
	size_t i, installed = 0;

	if (quests->script_count > QUEST_SCRIPTS)
		return;
	memcpy(set.start, quests->set.start, quests->set.length);
	memcpy(change.start, quests->reputation_change.start, quests->reputation_change.length);
	quest_set_hook = set;
	reputation_change_hook = change;
	if (!hook_install(&quest_set_hook))
		return;
	if (!hook_install(&reputation_change_hook)) {
		hook_remove(&quest_set_hook);
		return;
	}
	for (i = 0; i < quests->script_count; i++) {
		struct hook script = {.function = quests->scripts[i].address, .length = quests->scripts[i].length,
			.enter = quest_script_entered, .exit = quest_script_returned};

		memcpy(script.start, quests->scripts[i].start, quests->scripts[i].length);
		quest_script_hooks[i] = script;
		if (!hook_install(&quest_script_hooks[i]))
			break;
		installed++;
	}
	/* Without every script routine, a reward could go out without its quest; the lines stay as they are. */
	if (installed < quests->script_count) {
		for (i = 0; i < installed; i++)
			hook_remove(&quest_script_hooks[i]);
		hook_remove(&reputation_change_hook);
		hook_remove(&quest_set_hook);
		return;
	}
	redirect_call(quests->added_line, quests->log, added_line);
	redirect_call(quests->completed_line, quests->log, completed_line);
	redirect_call(quests->gold_line, quests->line, gold_line);
	redirect_call(quests->experience_line, quests->coloured_line, experience_line);
	redirect_call(quests->level_line, quests->coloured_line, level_line);
	redirect_call(quests->reputation_line, quests->coloured_line, reputation_line);
}

static void start(HINSTANCE instance, const struct game *started)
{
	game = started;
	module_instance = instance;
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
	hook("USER32.dll", "CreateDialogParamA", hooked_CreateDialogParamA);
	hook("USER32.dll", "GetDialogBaseUnits", hooked_GetDialogBaseUnits);
	hook("USER32.dll", "MoveWindow", hooked_MoveWindow);
	hook("USER32.dll", "ShowWindow", hooked_ShowWindow);
	hook("USER32.dll", "GetWindowRect", hooked_GetWindowRect);
	hook("USER32.dll", "GetClientRect", hooked_GetClientRect);
	hook("USER32.dll", "ScreenToClient", hooked_ScreenToClient);
	hook("USER32.dll", "InvalidateRect", hooked_InvalidateRect);
	hook("USER32.dll", "ValidateRect", hooked_ValidateRect);
	hook("USER32.dll", "GetDC", hooked_GetDC);
	hook("USER32.dll", "ReleaseDC", hooked_ReleaseDC);
	hook("USER32.dll", "LoadCursorA", hooked_LoadCursorA);
	hook("USER32.dll", "SetCursor", hooked_SetCursor);
	hook("USER32.dll", "DrawTextA", hooked_DrawTextA);
	hook("GDI32.dll", "DeleteDC", hooked_DeleteDC);
	hook("GDI32.dll", "BitBlt", hooked_BitBlt);
	hook("GDI32.dll", "StretchBlt", hooked_StretchBlt);
	hook("GDI32.dll", "Rectangle", hooked_Rectangle);
	hook("GDI32.dll", "LineTo", hooked_LineTo);
	patch_code();
	automap.available = game->automap && check_routine(&game->automap->draw) && check_routine(&game->automap->blit);
	if (automap.available && game->automap->panel_copy)
		redirect_call(game->automap->panel_copy, game->automap->blit.address, copy_panel);
	if (game->look_click && start_look_click(game->look_click) && game->containers)
		start_containers(game->containers);
	start_gold(game->gold);
	if (game->item_lore)
		start_item_lore(game->item_lore);
	if (game->carry_refusal)
		start_carry_refusal(game->carry_refusal);
	if (game->save_lines)
		start_save_lines(game->save_lines);
	if (game->quest_lines)
		start_quest_lines(game->quest_lines);
}

void avernum1_window_start(HINSTANCE instance)
{
	start(instance, &avernum1);
}

void avernum2_window_start(HINSTANCE instance)
{
	start(instance, &avernum2);
}

void avernum3_window_start(HINSTANCE instance)
{
	start(instance, &avernum3);
}

void blades_window_start(HINSTANCE instance)
{
	start(instance, &blades);
}
