/*
 * The map around the party as text, with north at the top. The map tool's
 * description in the server (tools.c) is the legend of its characters.
 *
 * Avernum 3 puts walls, doors and fences on the sides of tiles rather than
 * filling whole tiles, and draws the near ones cut away. The drawing
 * therefore has a character for each tile and, between tiles, '|' or '-'
 * where movement from one tile to the other is blocked. Tiles the party
 * hasn't explored show as UNEXPLORED, and creatures appear only where the
 * party can see them.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "avernum3.h"
#include "game.h"

#define MAX_RADIUS 20
#define MAX_TILES (2 * MAX_RADIUS + 1)
/* The row label, then each tile's separator and symbol, which takes up to three bytes as UTF-8 (mirror_symbol). */
#define LINE_SIZE (8 + 4 * MAX_TILES + 2)
/* Not a blank, which reads the same as the spacing between tiles and as nothing being there. */
#define UNEXPLORED ','
/* Open ground that Far Sight revealed and the party hasn't seen, with include_far_sight. */
#define FAR_SIGHT_GROUND ';'

/* Directions as the game numbers them: 0 north, 2 west, 4 south, 6 east. */
enum {
	SIDE_NORTH = 0,
	SIDE_WEST = 2,
	SIDE_SOUTH = 4,
	SIDE_EAST = 6,
};

/* What lies between a tile and its neighbour. */
enum edge {
	EDGE_NONE,
	EDGE_WALL,
	EDGE_LEDGE,
};

static int16_t read16(const uint8_t *record, int offset)
{
	int16_t value;

	memcpy(&value, record + offset, sizeof(value));
	return value;
}

int town_size(void)
{
	int index = GAME_I16(TOWN_SIZE_INDEX);

	return index >= 0 && index < TOWN_SIZE_COUNT ? GAME_I16(TOWN_SIZES + 2 * index) : TOWN_SIZE;
}

const uint8_t *terrain_record(int id)
{
	if (id >= 240 && GAME_I16(MODE) != MODE_OUTDOORS)
		return (const uint8_t *)(uintptr_t)(TOWN_TERRAIN_TYPES + (uint32_t)(id - 240) * TERRAIN_TYPE_SIZE);
	return (const uint8_t *)(uintptr_t)(TERRAIN_TYPES + (uint32_t)id * TERRAIN_TYPE_SIZE);
}

static const uint8_t *floor_record(int id)
{
	return (const uint8_t *)(uintptr_t)(FLOOR_TYPES + (uint32_t)id * FLOOR_TYPE_SIZE);
}

/* The water floors; other floors that can't be walked on are darkness, pits and deep lava. */
static int water_floor(int id)
{
	return (id >= 23 && id <= 36) || id == 60 || id == 61;
}

/* Terrain that blocks all four sides, such as a boulder, is solid even when it stands in water. */
static int blocks_all_sides(const uint8_t *terrain)
{
	return terrain[TERRAIN_BLOCKS] && terrain[TERRAIN_BLOCKS + 1] && terrain[TERRAIN_BLOCKS + 2] && terrain[TERRAIN_BLOCKS + 3];
}

static int road(const uint8_t *terrain)
{
	return terrain >= terrain_record(FIRST_ROAD) && terrain <= terrain_record(LAST_ROAD);
}

static void type_name(const char *text, char *name, int size)
{
	text_from_game(text, TYPE_NAME_SIZE, name, (size_t)size);
}

void terrain_name(int id, char *name, int size)
{
	if (id >= 240 && GAME_I16(MODE) != MODE_OUTDOORS)
		type_name((const char *)(uintptr_t)(0xC8ACFAu + (uint32_t)(id - 240) * TYPE_NAME_SIZE), name, size);
	else
		type_name((const char *)(uintptr_t)(GAME_U32(ITEM_TYPES) + TERRAIN_NAMES + (uint32_t)id * TYPE_NAME_SIZE), name, size);
}

static void floor_name(int id, char *name, int size)
{
	type_name((const char *)(uintptr_t)(GAME_U32(ITEM_TYPES) + FLOOR_NAMES + (uint32_t)id * TYPE_NAME_SIZE), name, size);
}

/* A trapdoor has a terrain of its own, such as a town's terrain named "Trapdoor"; walking onto it runs a scripted node. */
static int trapdoor(int id)
{
	char name[GAME_TEXT_SIZE(TYPE_NAME_SIZE)];

	terrain_name(id, name, sizeof(name));
	return _stricmp(name, "Trapdoor") == 0;
}

/* The most tiles a special-node rectangle may cover to be marked; larger ones are mostly rooms with an entry message. */
#define SMALL_TRIGGER_TILES 4

static int small_trigger(int top, int left, int bottom, int right)
{
	return right >= left && bottom >= top && (right - left + 1) * (bottom - top + 1) <= SMALL_TRIGGER_TILES;
}

/* Whether the one-time flag of a node below NODE_DONE_FLAGS is set, after which the game doesn't run the node again. */
static int node_done(int place, int node)
{
	return node >= 0 && node < NODE_DONE_FLAGS && GAME_BYTE(NODE_DONE + (uint32_t)(place * NODE_DONE_SIZE + node)) != 0;
}

/* The town's string list, from which its description nodes come, as 0x47EC60 works it out from the town number. */
static int town_message_list(int town)
{
	if (town < 20)
		return 0x34 + (town - town % 4) / 5;
	if (town < 40)
		return 0x34 + town / 5;
	return 0x3C + (town - 40) / 10;
}

/* Whether a town node has run for good: its one-time flag, or for a description its shown flag. */
static int town_node_done(int node)
{
	int town = GAME_I16(TOWN_NUMBER);

	if (node >= MESSAGE_NODES)
		return GAME_BYTE(TOWN_MESSAGE_SHOWN + (uint32_t)(town_message_list(town) * 100 + node % 100)) != 0;
	return node > 0 && node_done(town, node);
}

/* The same for an outdoor section's node; section is numbered across the world. */
static int outdoor_node_done(int section, int node)
{
	if (node >= MESSAGE_NODES)
		return GAME_BYTE(OUTDOOR_MESSAGE_SHOWN + (uint32_t)(section / 10 * 100 + node % 100)) != 0;
	return node_done(NODE_DONE_SECTIONS + section, node);
}

static int inside_rect(int x, int y, const uint8_t *rect);

/* A rectangle of tiles, inclusive. */
struct rect {
	int top, left, bottom, right;
};

static int in_rect(int x, int y, const struct rect *area)
{
	return x >= area->left && x <= area->right && y >= area->top && y <= area->bottom;
}

/*
 * The town's special-node rectangle i: whether it is in use and its node not
 * done, and with small, whether it is small enough for the map to mark.
 */
static int town_event(int i, int small, struct rect *area)
{
	const uint8_t *rect = (const uint8_t *)(uintptr_t)(TOWN_SPECIAL_RECTS + (uint32_t)i * 8);
	int node = GAME_BYTE(TOWN_SPECIAL_NODES + i);

	area->top = read16(rect, 0);
	area->left = read16(rect, 2);
	area->bottom = read16(rect, 4);
	area->right = read16(rect, 6);
	if (node >= TOWN_SPECIAL_UNUSED || area->right < area->left || area->bottom < area->top || town_node_done(node))
		return 0;
	return !small || small_trigger(area->top, area->left, area->bottom, area->right);
}

/*
 * Whether walking onto a town tile leaves the town, as the click handler
 * decides after a step (0x4921EC): the tile is out of town but not on the
 * map's outer edge.
 */
static int town_exit(int x, int y)
{
	int size = town_size();
	int top = GAME_I16(TOWN_RECT), left = GAME_I16(TOWN_RECT + 2);
	int bottom = GAME_I16(TOWN_RECT + 4), right = GAME_I16(TOWN_RECT + 6);

	if (GAME_I16(MODE) != MODE_TOWN || x <= 0 || y <= 0 || x >= size - 1 || y >= size - 1)
		return 0;
	return x <= left || x >= right || y <= top || y >= bottom;
}

/* The small special-node rectangle in use that holds a town tile, or -1; area gets the rectangle. A step into it from outside it starts a special encounter. */
static int town_trigger_record(int x, int y, struct rect *area)
{
	struct rect event;
	int i;

	/* An outdoor combat arena has no special nodes of its own. */
	if (GAME_I16(MODE) == MODE_OUTDOORS || (GAME_I16(MODE) == MODE_COMBAT && !GAME_I16(COMBAT_IN_TOWN)))
		return -1;
	for (i = 0; i < TOWN_SPECIAL_COUNT; i++) {
		if (town_event(i, 1, &event) && in_rect(x, y, &event)) {
			if (area)
				*area = event;
			return i;
		}
	}
	return -1;
}

static int town_trigger(int x, int y)
{
	return town_trigger_record(x, y, NULL) >= 0;
}

/* What to add to the game's own coordinates to get the ones the state reports: the window's corner outdoors, 0 elsewhere. */
void map_offset(int *x, int *y)
{
	int outdoors = GAME_I16(MODE) == MODE_OUTDOORS;

	*x = outdoors ? (int8_t)GAME_BYTE(OUTDOOR_CORNER) * 48 : 0;
	*y = outdoors ? (int8_t)GAME_BYTE(OUTDOOR_CORNER + 1) * 48 : 0;
}

void party_position(int *x, int *y)
{
	int mode = GAME_I16(MODE);

	if (mode == MODE_OUTDOORS) {
		*x = (int8_t)GAME_BYTE(OUTDOOR_CORNER) * 48 + GAME_BYTE(OUTDOOR_POSITION);
		*y = (int8_t)GAME_BYTE(OUTDOOR_CORNER + 1) * 48 + GAME_BYTE(OUTDOOR_POSITION + 1);
		return;
	}
	*x = GAME_BYTE(TOWN_POSITION);
	*y = GAME_BYTE(TOWN_POSITION + 1);
	if (mode == MODE_COMBAT) {
		int pc = GAME_I16(COMBAT_ACTIVE);

		if (pc < 0 || pc >= PARTY_SIZE)
			pc = GAME_I16(ACTIVE_PC);
		if (pc >= 0 && pc < PARTY_SIZE) {
			*x = creature(pc)[CREATURE_POSITION];
			*y = creature(pc)[CREATURE_POSITION + 1];
		}
	} else {
		/* The leader is the first living party member; TOWN_POSITION lags behind when members switch places. */
		int pc;

		for (pc = 0; pc < PARTY_SIZE; pc++) {
			if (read16(creature(pc), CREATURE_STATUS) == 1) {
				*x = creature(pc)[CREATURE_POSITION];
				*y = creature(pc)[CREATURE_POSITION + 1];
				break;
			}
		}
	}
}

/* Rectangles are (top, left, bottom, right) as i16, inclusive. */
static int inside_rect(int x, int y, const uint8_t *rect)
{
	return y >= read16(rect, 0) && x >= read16(rect, 2) && y <= read16(rect, 4) && x <= read16(rect, 6);
}

static void copy_game_text(char *out, int size, const char *text)
{
	text_from_game(text, 256, out, (size_t)size);
}

void area_name(char *name, int size)
{
	int mode = GAME_I16(MODE);
	int i;

	name[0] = '\0';
	if (mode == MODE_OUTDOORS || (mode == MODE_COMBAT && !GAME_I16(COMBAT_IN_TOWN))) {
		int slot = (int8_t)GAME_BYTE(OUTDOOR_QUARTER) * 2 + (int8_t)GAME_BYTE(OUTDOOR_QUARTER + 1);
		int x = GAME_BYTE(OUTDOOR_SECTION_POSITION), y = GAME_BYTE(OUTDOOR_SECTION_POSITION + 1);
		const uint8_t *section;
		const char *strings;

		if (slot < 0 || slot > 3)
			return;
		section = (const uint8_t *)(uintptr_t)(SECTIONS + (uint32_t)slot * SECTION_SIZE);
		strings = (const char *)(uintptr_t)(SECTION_STRINGS + (uint32_t)slot * SECTION_STRINGS_SIZE);
		for (i = 0; i < SECTION_AREA_COUNT; i++) {
			const uint8_t *rect = section + SECTION_AREA_RECTS + i * 8;

			if (read16(rect, 6) > 0 && inside_rect(x, y, rect)) {
				copy_game_text(name, size, strings + (i + 1) * 256);
				return;
			}
		}
		copy_game_text(name, size, strings);
	} else if (GAME_U32(TOWN_STRINGS)) {
		const char *strings = (const char *)(uintptr_t)GAME_U32(TOWN_STRINGS);
		int x = -1, y = -1, pc;

		/* The game uses the first living party member. */
		for (pc = 0; pc < PARTY_SIZE; pc++) {
			if (read16(creature(pc), CREATURE_STATUS) == 1) {
				x = creature(pc)[CREATURE_POSITION];
				y = creature(pc)[CREATURE_POSITION + 1];
				break;
			}
		}
		for (i = 0; i < TOWN_AREA_COUNT; i++) {
			if (inside_rect(x, y, (const uint8_t *)(uintptr_t)(TOWN_AREA_RECTS + i * 8))) {
				copy_game_text(name, size, strings + (i + 1) * 256);
				return;
			}
		}
		copy_game_text(name, size, strings);
	}
}

int creature_visible(int index)
{
	const uint8_t *record = creature(index);

	return read16(record, CREATURE_STATUS) == 1 && read16(record, CREATURE_KIND) != KIND_INVISIBLE &&
		shows_creatures((uint32_t)record[CREATURE_POSITION] | (uint32_t)record[CREATURE_POSITION + 1] << 8);
}

const char *attitude_name(int index)
{
	int attitude = read16(creature(index), CREATURE_ATTITUDE);

	if (attitude >= ATTITUDE_HOSTILE)
		return "hostile";
	if (attitude >= ATTITUDE_ALLY)
		return "ally";
	return "friendly";
}

/* Boats and horses the party isn't using, at a town position or an outdoor window position. */
static char vehicle_symbol(int x, int y)
{
	uint32_t loc = (uint32_t)x | (uint32_t)y << 8;

	if (boat_at(loc) >= 0)
		return 'b';
	if (horses_at(loc) >= 0)
		return 'h';
	return 0;
}

static int vehicle_not_yours(char symbol, int x, int y)
{
	uint32_t loc = (uint32_t)x | (uint32_t)y << 8;
	uint32_t record = symbol == 'b' ? BOATS + (uint32_t)boat_at(loc) * VEHICLE_SIZE : HORSES + (uint32_t)horses_at(loc) * VEHICLE_SIZE;

	return GAME_BYTE(record + VEHICLE_NOT_YOURS) != 0;
}

/* Town and combat. */

static int town_inside(int x, int y)
{
	return x >= 0 && y >= 0 && x < town_size() && y < town_size();
}

static int town_index(int x, int y)
{
	return x * TOWN_SIZE + y;
}

int town_seen(int x, int y)
{
	/* An outdoor combat arena isn't marked as explored, and the game shows all of it. */
	if (GAME_I16(MODE) == MODE_COMBAT && !GAME_I16(COMBAT_IN_TOWN))
		return town_inside(x, y);
	return town_inside(x, y) && (GAME_BYTE(TOWN_FLAGS + town_index(x, y)) & TOWN_FLAG_SEEN);
}

/*
 * Whether a party member has seen into a town tile, not only its edge. Routes
 * and frontiers walk only on such tiles: a wall is on a tile's edge, so the
 * tile behind a wall face the party has seen is ground it hasn't.
 */
static int town_seen_fully(int x, int y)
{
	if (GAME_I16(MODE) == MODE_COMBAT && !GAME_I16(COMBAT_IN_TOWN))
		return town_inside(x, y);
	return town_inside(x, y) && (GAME_BYTE(TOWN_FLAGS + town_index(x, y)) & TOWN_FLAG_SEEN_FULLY);
}

/* Whether only Far Sight revealed a town tile: the spell marks tiles seen fully and never seen (0x413142), as sight doesn't. */
static int far_sight_only(int x, int y)
{
	int flags;

	if (!town_inside(x, y) || GAME_I16(MODE) == MODE_OUTDOORS || (GAME_I16(MODE) == MODE_COMBAT && !GAME_I16(COMBAT_IN_TOWN)))
		return 0;
	flags = GAME_BYTE(TOWN_FLAGS + town_index(x, y));
	return (flags & TOWN_FLAG_SEEN_FULLY) && !(flags & TOWN_FLAG_SEEN);
}

/* Set while write_map draws the ground that only Far Sight revealed (include_far_sight). */
static int draw_far_sight;

/* Whether the map draws a town tile: one the party has seen, and with include_far_sight one Far Sight revealed. */
static int town_drawn(int x, int y)
{
	return town_seen(x, y) || (draw_far_sight && far_sight_only(x, y));
}

static int town_impassable(int x, int y)
{
	int mask = GAME_BYTE(TOWN_MOVEMENT + town_index(x, y));

	return mask == 0xFF || (mask & 0x55) == 0x55;
}

/* Whether moving between two neighbouring tiles is blocked, by the rule of the game's 0x453850. */
static int town_wall(int x, int y, int side)
{
	int nx = x + (side == SIDE_EAST) - (side == SIDE_WEST);
	int ny = y + (side == SIDE_SOUTH) - (side == SIDE_NORTH);

	int here = town_drawn(x, y) && !town_impassable(x, y);
	int there = town_drawn(nx, ny) && !town_impassable(nx, ny);

	/* A wall on the side of an explored tile shows even when the tile beyond it is unexplored. */
	return (here && (GAME_BYTE(TOWN_MOVEMENT + town_index(x, y)) & 1 << side)) ||
		(there && (GAME_BYTE(TOWN_MOVEMENT + town_index(nx, ny)) & 1 << (side + 4) % 8));
}

/* Whether an unexplored solid tile borders explored open ground; the game draws such walls, but its sight test never reaches them. */
static int town_wall_in_view(int x, int y)
{
	int dx, dy;

	if (!town_inside(x, y) || !town_impassable(x, y))
		return 0;
	for (dx = -1; dx <= 1; dx++)
		for (dy = -1; dy <= 1; dy++)
			if ((dx || dy) && town_drawn(x + dx, y + dy) && !town_impassable(x + dx, y + dy))
				return 1;
	return 0;
}

static char door_symbol(const uint8_t *terrain)
{
	switch (read16(terrain, TERRAIN_SPECIAL)) {
	case SPECIAL_DOOR:
		return 'D';
	case SPECIAL_LOCKED_DOOR:
	case SPECIAL_STRONGLY_LOCKED_DOOR:
		return 'L';
	case SPECIAL_SWITCH:
		return terrain[TERRAIN_OPEN_DOOR] ? 'd' : 0;
	default:
		return 0;
	}
}

/*
 * The side of its tile that a door in a wall sits on, or -1 for other terrain
 * and for doors that fill their tile. A closed or locked door blocks that one
 * side; an open door marks it in its sight bytes.
 */
static int door_side(const uint8_t *terrain)
{
	char symbol = door_symbol(terrain);
	int k, side = -1;

	if (!symbol)
		return -1;
	for (k = 0; k < 4; k++) {
		if (symbol == 'd' ? terrain[TERRAIN_BLOCKS_SIGHT + k] == 2 : terrain[TERRAIN_BLOCKS + k] != 0) {
			if (side >= 0)
				return -1;
			side = 2 * k;
		}
	}
	return side;
}

static char terrain_symbol(const uint8_t *terrain, const uint8_t *floor)
{
	int special = read16(terrain, TERRAIN_SPECIAL);
	int floor_special = read16(floor, FLOOR_SPECIAL);

	if (door_symbol(terrain))
		return door_symbol(terrain);
	switch (special) {
	case SPECIAL_SWITCH:
		return '!';
	case SPECIAL_CONTAINER:
	case 36:
		return 'C';
	case SPECIAL_SIGN:
		return 'S';
	default:
		break;
	}
	if (special >= SPECIAL_FIRST_SLOPE && special <= SPECIAL_LAST_SLOPE)
		return '^';
	if ((special >= SPECIAL_FIRE && special <= SPECIAL_DISEASE) ||
		(!terrain[TERRAIN_COVERS_FLOOR] && floor_special >= SPECIAL_FIRE && floor_special <= SPECIAL_DISEASE))
		return 'x';
	return 0;
}

static char town_tile(int x, int y)
{
	int index = town_index(x, y), i;
	const uint8_t *terrain, *floor;
	int objects, fields;
	char symbol;

	if (!town_drawn(x, y))
		return town_wall_in_view(x, y) ? '#' : UNEXPLORED;
	for (i = 0; i < PARTY_SIZE; i++) {
		const uint8_t *record = creature(i);

		if (read16(record, CREATURE_STATUS) == 1 && record[CREATURE_POSITION] == x && record[CREATURE_POSITION + 1] == y)
			return (char)('0' + i);
	}
	i = creature_at(x, y);
	if (i >= 0 && creature_visible(i)) {
		int attitude = read16(creature(i), CREATURE_ATTITUDE);

		return attitude >= ATTITUDE_HOSTILE ? 'E' : attitude >= ATTITUDE_ALLY ? 'A' : 'N';
	}
	symbol = vehicle_symbol(x, y);
	if (symbol)
		return symbol;
	symbol = beam_piece_symbol(x, y);
	if (symbol)
		return symbol;
	terrain = terrain_record(GAME_BYTE(TOWN_TERRAIN + index));
	floor = floor_record(GAME_BYTE(TOWN_FLOOR + index));
	/* A door in a wall is drawn on its edge instead. */
	symbol = door_side(terrain) >= 0 ? 0 : terrain_symbol(terrain, floor);
	if (symbol && symbol != 'x')
		return symbol;
	if (trapdoor(GAME_BYTE(TOWN_TERRAIN + index)))
		return 'v';
	objects = GAME_BYTE(TOWN_OBJECTS + index);
	fields = GAME_BYTE(TOWN_FIELDS + index);
	if (objects & 0x0C)
		return 'B';
	if (objects & 0x10)
		return 'w';
	if (objects & 0x20)
		return 'c';
	if (objects & 0x40)
		return 'o';
	if (beam_symbol(x, y))
		return beam_symbol(x, y);
	/* Spell fields and items come and go, and the party has never seen what lies on ground Far Sight revealed. */
	if ((fields & 0xF6) && town_seen(x, y))
		return 'f';
	if (symbol)
		return symbol;
	if (town_exit(x, y) && !town_impassable(x, y))
		return 'X';
	if ((GAME_BYTE(TOWN_FLAGS + index) & TOWN_FLAG_ITEMS) && town_seen(x, y))
		return '*';
	if (town_impassable(x, y)) {
		int special = read16(terrain, TERRAIN_SPECIAL);

		if (water_floor(GAME_BYTE(TOWN_FLOOR + index)) && !terrain[TERRAIN_COVERS_FLOOR] && special != SPECIAL_BRIDGE &&
			!blocks_all_sides(terrain))
			return '~';
		return '#';
	}
	if (town_trigger(x, y))
		return '?';
	if (far_sight_only(x, y))
		return FAR_SIGHT_GROUND;
	return road(terrain) ? 'r' : '.';
}

/* Outdoors, in window coordinates. */

static int outdoor_inside(int x, int y)
{
	return x >= 0 && y >= 0 && x < OUTDOOR_SIZE && y < OUTDOOR_SIZE;
}

static int outdoor_seen(int x, int y)
{
	return outdoor_inside(x, y) && GAME_BYTE(OUTDOOR_EXPLORED + x * OUTDOOR_SIZE + y);
}

static const uint8_t *outdoor_terrain(int x, int y)
{
	return terrain_record(GAME_BYTE(OUTDOOR_TERRAIN + x * OUTDOOR_SIZE + y));
}

static int outdoor_impassable(int x, int y)
{
	const uint8_t *terrain = outdoor_terrain(x, y);
	const uint8_t *floor = floor_record(GAME_BYTE(OUTDOOR_FLOOR + x * OUTDOOR_SIZE + y));

	if (terrain[TERRAIN_BLOCKS] && terrain[TERRAIN_BLOCKS + 1] && terrain[TERRAIN_BLOCKS + 2] && terrain[TERRAIN_BLOCKS + 3])
		return 1;
	return read16(floor, FLOOR_IMPASSABLE) == 1 && !terrain[TERRAIN_COVERS_FLOOR] &&
		read16(terrain, TERRAIN_SPECIAL) != SPECIAL_BRIDGE;
}

/* Outdoors the sides come straight from the terrain: +48..+51 block north, west, south and east. */
static int outdoor_wall(int x, int y, int side)
{
	int nx = x + (side == SIDE_EAST) - (side == SIDE_WEST);
	int ny = y + (side == SIDE_SOUTH) - (side == SIDE_NORTH);

	if (!outdoor_seen(x, y) || !outdoor_seen(nx, ny) || outdoor_impassable(x, y) || outdoor_impassable(nx, ny))
		return 0;
	return outdoor_terrain(x, y)[TERRAIN_BLOCKS + side / 2] || outdoor_terrain(nx, ny)[TERRAIN_BLOCKS + (side + 4) % 8 / 2];
}

/* Town entrance records in each of the window's four sections. */
#define SECTION_ENTRANCES 8

static const uint8_t *window_section(int slot)
{
	return (const uint8_t *)(uintptr_t)(SECTIONS + (uint32_t)slot * SECTION_SIZE);
}

/* The window's town entrance record whose rectangle holds a window position, or -1; area gets the rectangle in window coordinates. */
static int entrance_record(int x, int y, struct rect *area)
{
	int slot = (x / 48) * 2 + y / 48, i;
	const uint8_t *section = window_section(slot);
	int local_x = x % 48, local_y = y % 48;

	for (i = 0; i < SECTION_ENTRANCES; i++) {
		const uint8_t *rect = section + SECTION_TOWN_RECTS + i * 8;
		int top = read16(rect, 0), left = read16(rect, 2), bottom = read16(rect, 4), right = read16(rect, 6);

		if (right > 0 && local_x >= left && local_x <= right && local_y >= top && local_y <= bottom) {
			if (area) {
				area->top = slot % 2 * 48 + top;
				area->left = slot / 2 * 48 + left;
				area->bottom = slot % 2 * 48 + bottom;
				area->right = slot / 2 * 48 + right;
			}
			return slot * SECTION_ENTRANCES + i;
		}
	}
	return -1;
}

/* The town whose entrance rectangle holds a window position, or -1. The game enters it when a move ends there. */
static int town_entrance_at(int x, int y)
{
	int record = entrance_record(x, y, NULL);

	if (record < 0)
		return -1;
	return read16(window_section(record / SECTION_ENTRANCES), SECTION_TOWN_NUMBERS + record % SECTION_ENTRANCES * 2);
}

int town_entrance(int x, int y)
{
	if (GAME_I16(MODE) != MODE_OUTDOORS || !outdoor_inside(x, y))
		return -1;
	return town_entrance_at(x, y);
}

/*
 * Special-node rectangle i of the section in a window slot, in window
 * coordinates: whether it is in use and its node not done, and with small,
 * whether it is small enough for the map to mark.
 */
static int outdoor_event(int slot, int i, int small, struct rect *area)
{
	const uint8_t *section = window_section(slot);
	const uint8_t *rect = section + SECTION_SPECIAL_RECTS + i * 8;
	int top = read16(rect, 0), left = read16(rect, 2), bottom = read16(rect, 4), right = read16(rect, 6);
	int number = ((int8_t)GAME_BYTE(OUTDOOR_CORNER + 1) + slot % 2) * OUTDOOR_SECTIONS_WIDE +
		(int8_t)GAME_BYTE(OUTDOOR_CORNER) + slot / 2;

	if (right <= 0 || right < left || bottom < top || (small && !small_trigger(top, left, bottom, right)) ||
		outdoor_node_done(number, read16(section, SECTION_SPECIAL_NODES + i * 2)))
		return 0;
	area->top = slot % 2 * 48 + top;
	area->left = slot / 2 * 48 + left;
	area->bottom = slot % 2 * 48 + bottom;
	area->right = slot / 2 * 48 + right;
	return 1;
}

/*
 * The window's small special-node rectangle that holds a window position, or
 * -1; area gets the rectangle in window coordinates. A move into it from
 * outside it starts a special encounter.
 */
static int outdoor_trigger_record(int x, int y, struct rect *area)
{
	int slot = (x / 48) * 2 + y / 48, i;
	struct rect event;

	for (i = 0; i < SECTION_SPECIAL_COUNT; i++) {
		if (outdoor_event(slot, i, 1, &event) && in_rect(x, y, &event)) {
			if (area)
				*area = event;
			return slot * SECTION_SPECIAL_COUNT + i;
		}
	}
	return -1;
}

static int outdoor_group_at(int x, int y)
{
	int i;

	for (i = 0; i < OUTDOOR_GROUP_COUNT; i++) {
		uint32_t group = OUTDOOR_GROUPS + (uint32_t)i * OUTDOOR_GROUP_SIZE;

		if (GAME_BYTE(group) && GAME_BYTE(group + 0x30) == x && GAME_BYTE(group + 0x31) == y)
			return i;
	}
	return -1;
}

/*
 * Whether a window position is on one of the 8 tiles around a wandering group.
 * After each of the party's actions outdoors, the game starts the encounter of
 * every group within one tile (0x40E8F0, 0x44F650), and a group the party left
 * peacefully stays where it is, so each step beside it starts the encounter
 * again.
 */
static int beside_group(int x, int y)
{
	int i;

	for (i = 0; i < OUTDOOR_GROUP_COUNT; i++) {
		uint32_t group = OUTDOOR_GROUPS + (uint32_t)i * OUTDOOR_GROUP_SIZE;
		int dx = GAME_BYTE(group + 0x30) - x, dy = GAME_BYTE(group + 0x31) - y;

		if (GAME_BYTE(group) && dx >= -1 && dx <= 1 && dy >= -1 && dy <= 1 && (dx || dy))
			return 1;
	}
	return 0;
}

static char outdoor_tile(int x, int y)
{
	const uint8_t *terrain, *floor;
	char symbol;

	if (!outdoor_seen(x, y))
		return UNEXPLORED;
	if (x == GAME_BYTE(OUTDOOR_POSITION) && y == GAME_BYTE(OUTDOOR_POSITION + 1))
		return '@';
	if (outdoor_group_at(x, y) >= 0)
		return 'G';
	symbol = vehicle_symbol(x, y);
	if (symbol)
		return symbol;
	if (town_entrance_at(x, y) >= 0)
		return 'T';
	terrain = outdoor_terrain(x, y);
	floor = floor_record(GAME_BYTE(OUTDOOR_FLOOR + x * OUTDOOR_SIZE + y));
	symbol = door_side(terrain) >= 0 ? 0 : terrain_symbol(terrain, floor);
	if (symbol)
		return symbol;
	if (outdoor_impassable(x, y)) {
		if (water_floor(GAME_BYTE(OUTDOOR_FLOOR + x * OUTDOOR_SIZE + y)) && !terrain[TERRAIN_COVERS_FLOOR] &&
			!blocks_all_sides(terrain))
			return '~';
		return '#';
	}
	if (outdoor_trigger_record(x, y, NULL) >= 0)
		return '?';
	return road(terrain) ? 'r' : '.';
}

/* Drawing. */

struct view {
	int outdoors;
	/* Map coordinates of the top left tile, and the offset from map to window coordinates outdoors. */
	int left, top;
	int offset_x, offset_y;
	int columns, rows;
};

static char tile(const struct view *view, int x, int y)
{
	return view->outdoors ? outdoor_tile(x - view->offset_x, y - view->offset_y) : town_tile(x, y);
}

static int wall(const struct view *view, int x, int y, int side)
{
	return view->outdoors ? outdoor_wall(x - view->offset_x, y - view->offset_y, side) : town_wall(x, y, side);
}

/* A wall, or else a change of height that can't be walked: the game's height check in either direction. */
static enum edge edge(const struct view *view, int x, int y, int side)
{
	int nx = x + (side == SIDE_EAST) - (side == SIDE_WEST);
	int ny = y + (side == SIDE_SOUTH) - (side == SIDE_NORTH);
	uint32_t from, to;

	if (wall(view, x, y, side))
		return EDGE_WALL;
	if (view->outdoors) {
		x -= view->offset_x;
		y -= view->offset_y;
		nx -= view->offset_x;
		ny -= view->offset_y;
		if (!outdoor_seen(x, y) || !outdoor_seen(nx, ny) || outdoor_impassable(x, y) || outdoor_impassable(nx, ny))
			return EDGE_NONE;
	} else if (!town_drawn(x, y) || !town_drawn(nx, ny) || town_impassable(x, y) || town_impassable(nx, ny)) {
		return EDGE_NONE;
	}
	from = (uint32_t)x | (uint32_t)y << 8;
	to = (uint32_t)nx | (uint32_t)ny << 8;
	return height_step(from, to) != 1 || height_step(to, from) != 1 ? EDGE_LEDGE : EDGE_NONE;
}

/* The terrain record of a tile the party has explored, or NULL. */
static const uint8_t *seen_terrain(const struct view *view, int x, int y)
{
	if (view->outdoors) {
		x -= view->offset_x;
		y -= view->offset_y;
		return outdoor_seen(x, y) ? outdoor_terrain(x, y) : NULL;
	}
	return town_drawn(x, y) ? terrain_record(GAME_BYTE(TOWN_TERRAIN + town_index(x, y))) : NULL;
}

/* What the map draws between a tile and its neighbour on one side: a door in a wall, a wall, a ledge or nothing. */
static char edge_symbol(const struct view *view, int x, int y, int side)
{
	int nx = x + (side == SIDE_EAST) - (side == SIDE_WEST);
	int ny = y + (side == SIDE_SOUTH) - (side == SIDE_NORTH);
	int vertical = side == SIDE_EAST || side == SIDE_WEST;
	const uint8_t *here = seen_terrain(view, x, y), *there = seen_terrain(view, nx, ny);

	if (here && door_side(here) == side)
		return door_symbol(here);
	if (there && door_side(there) == (side + 4) % 8)
		return door_symbol(there);
	switch (edge(view, x, y, side)) {
	case EDGE_WALL:
		return vertical ? '|' : '-';
	case EDGE_LEDGE:
		return vertical ? ':' : '=';
	default:
		return ' ';
	}
}

static void write_rows(struct json_writer *out, const struct view *view)
{
	char line[LINE_SIZE];
	int row, column, length, place;
	int widest = view->left + view->columns - 1;

	/* Ruler lines above each tile column: hundreds when needed, then tens and ones of x. */
	for (place = widest >= 100 ? 100 : 10; place >= 1; place /= 10) {
		length = snprintf(line, sizeof(line), "%5s", place == 1 ? "x" : "");
		for (column = 0; column < view->columns; column++) {
			int x = view->left + column;

			line[length++] = ' ';
			line[length++] = (char)('0' + x / place % 10);
		}
		line[length] = '\0';
		json_write_string(out, line);
	}
	for (row = 0; row < view->rows; row++) {
		int y = view->top + row;

		length = snprintf(line, sizeof(line), "%4d ", y);
		for (column = 0; column < view->columns; column++) {
			int x = view->left + column;
			char symbol = tile(view, x, y);
			char between = column ? edge_symbol(view, x - 1, y, SIDE_EAST) : ' ';

			line[length++] = between;
			if (symbol == '/' || symbol == '\\') {
				const char *text = mirror_symbol(symbol);

				memcpy(line + length, text, strlen(text));
				length += (int)strlen(text);
			} else {
				line[length++] = symbol;
			}
		}
		line[length] = '\0';
		json_write_string(out, line);
		if (row == view->rows - 1)
			break;
		/* What lies between this row and the next, with a corner wherever walls meet. */
		length = snprintf(line, sizeof(line), "%5s", "");
		for (column = 0; column < view->columns; column++) {
			int x = view->left + column;
			char below = edge_symbol(view, x, y, SIDE_SOUTH);
			int corner = column && (wall(view, x, y, SIDE_SOUTH) || wall(view, x - 1, y, SIDE_SOUTH) ||
				wall(view, x - 1, y, SIDE_EAST) || wall(view, x - 1, y + 1, SIDE_EAST));

			line[length++] = corner ? '+' : ' ';
			line[length++] = below;
		}
		while (length > 0 && line[length - 1] == ' ')
			length--;
		line[length] = '\0';
		json_write_string(out, line);
	}
}

static void write_position(struct json_writer *out, int x, int y)
{
	json_array_begin(out);
	json_write_int(out, x);
	json_write_int(out, y);
	json_array_end(out);
}

/* symbol is 0 for a feature that the map doesn't draw. */
static void write_feature_start(struct json_writer *out, int x, int y, char symbol, int far_sight)
{
	json_object_begin(out);
	json_key(out, "position");
	write_position(out, x, y);
	if (symbol) {
		json_key(out, "symbol");
		json_write_string_n(out, &symbol, 1);
	}
	if (far_sight) {
		json_key(out, "far_sight");
		json_write_bool(out, 1);
	}
}

/* A rectangle of tiles that works as one, such as a town entrance, is listed once, at its centre, with its corners when it covers more than one tile. */
static void write_area_feature_start(struct json_writer *out, struct rect area, char symbol, int far_sight)
{
	write_feature_start(out, (area.left + area.right) / 2, (area.top + area.bottom) / 2, symbol, far_sight);
	if (area.left == area.right && area.top == area.bottom)
		return;
	json_key(out, "area");
	json_array_begin(out);
	write_position(out, area.left, area.top);
	write_position(out, area.right, area.bottom);
	json_array_end(out);
}

/* Whether the party has seen any tile of a town rectangle, rather than only Far Sight. */
static int town_rect_seen(struct rect area)
{
	int x, y;

	for (y = area.top; y <= area.bottom; y++)
		for (x = area.left; x <= area.right; x++)
			if (town_seen(x, y))
				return 1;
	return 0;
}

/*
 * Lists the special encounters over more than SMALL_TRIGGER_TILES tiles that hold
 * a tile, once each, without a symbol: the map doesn't draw them as ?, since
 * most are rooms with a message on entering, but goto keeps out of them all
 * (route_step_cost), so a session can see why a route goes around one.
 */
static void write_large_events(struct json_writer *out, const struct view *view, int x, int y, char *listed,
	char *outdoor_listed)
{
	struct rect area;
	int i;

	if (view->outdoors) {
		int wx = x - view->offset_x, wy = y - view->offset_y, slot = (wx / 48) * 2 + wy / 48;

		for (i = 0; i < SECTION_SPECIAL_COUNT; i++) {
			int record = slot * SECTION_SPECIAL_COUNT + i;

			if (outdoor_listed[record] || !outdoor_event(slot, i, 0, &area) ||
				small_trigger(area.top, area.left, area.bottom, area.right) || !in_rect(wx, wy, &area))
				continue;
			outdoor_listed[record] = 1;
			area.left += view->offset_x;
			area.right += view->offset_x;
			area.top += view->offset_y;
			area.bottom += view->offset_y;
			write_area_feature_start(out, area, 0, 0);
			json_key(out, "name");
			json_write_string(out, "special encounter");
			json_object_end(out);
		}
		return;
	}
	/* An outdoor combat arena has no special nodes of its own. */
	if (GAME_I16(MODE) == MODE_COMBAT && !GAME_I16(COMBAT_IN_TOWN))
		return;
	for (i = 0; i < TOWN_SPECIAL_COUNT; i++) {
		if (listed[i] || !town_event(i, 0, &area) || small_trigger(area.top, area.left, area.bottom, area.right) ||
			!in_rect(x, y, &area))
			continue;
		listed[i] = 1;
		write_area_feature_start(out, area, 0, !town_rect_seen(area));
		json_key(out, "name");
		json_write_string(out, "special encounter");
		json_object_end(out);
	}
}

/* Notable tiles in view, with the names the game gives their terrain. */
static void write_features(struct json_writer *out, const struct view *view)
{
	/* The entrance and event rectangles already listed, by record. */
	char entrance_listed[4 * SECTION_ENTRANCES] = {0};
	char event_listed[TOWN_SPECIAL_COUNT] = {0}, outdoor_event_listed[4 * SECTION_SPECIAL_COUNT] = {0};
	int row, column;

	json_array_begin(out);
	for (row = 0; row < view->rows; row++) {
		for (column = 0; column < view->columns; column++) {
			int x = view->left + column, y = view->top + row;
			int wx = x - view->offset_x, wy = y - view->offset_y;
			int id, record;
			struct rect area;
			char symbol, name[GAME_TEXT_SIZE(TYPE_NAME_SIZE)];

			if (view->outdoors ? !outdoor_seen(wx, wy) : !town_drawn(x, y))
				continue;
			symbol = vehicle_symbol(wx, wy);
			if (symbol) {
				write_feature_start(out, x, y, symbol, far_sight_only(x, y));
				json_key(out, "name");
				json_write_string(out, symbol == 'b' ? "boat" : "horses");
				if (vehicle_not_yours(symbol, wx, wy)) {
					json_key(out, "not_yours");
					json_write_bool(out, 1);
				}
				json_object_end(out);
			}
			write_large_events(out, view, x, y, event_listed, outdoor_event_listed);
			if (view->outdoors) {
				record = entrance_record(wx, wy, &area);
				if (record >= 0) {
					int town = town_entrance_at(wx, wy);
					char town_text[GAME_TEXT_SIZE(64)];

					if (entrance_listed[record])
						continue;
					entrance_listed[record] = 1;
					area.left += view->offset_x;
					area.right += view->offset_x;
					area.top += view->offset_y;
					area.bottom += view->offset_y;
					write_area_feature_start(out, area, 'T', 0);
					json_key(out, "name");
					json_write_string(out, "town entrance");
					json_key(out, "town");
					json_write_int(out, town);
					if (town_name(town, town_text, sizeof(town_text))) {
						json_key(out, "town_name");
						json_write_string(out, town_text);
					}
					json_object_end(out);
					continue;
				}
				id = GAME_BYTE(OUTDOOR_TERRAIN + wx * OUTDOOR_SIZE + wy);
				symbol = terrain_symbol(terrain_record(id), floor_record(GAME_BYTE(OUTDOOR_FLOOR + wx * OUTDOOR_SIZE + wy)));
				record = symbol || outdoor_impassable(wx, wy) ? -1 : outdoor_trigger_record(wx, wy, &area);
				if (record >= 0) {
					if (outdoor_event_listed[record])
						continue;
					outdoor_event_listed[record] = 1;
					area.left += view->offset_x;
					area.right += view->offset_x;
					area.top += view->offset_y;
					area.bottom += view->offset_y;
					write_area_feature_start(out, area, '?', 0);
					json_key(out, "name");
					json_write_string(out, "special encounter");
					json_object_end(out);
					continue;
				}
			} else {
				id = GAME_BYTE(TOWN_TERRAIN + town_index(x, y));
				symbol = terrain_symbol(terrain_record(id), floor_record(GAME_BYTE(TOWN_FLOOR + town_index(x, y))));
				if (!symbol && trapdoor(id))
					symbol = 'v';
				record = symbol ? -1 : town_trigger_record(x, y, &area);
				if (record >= 0) {
					if (event_listed[record])
						continue;
					event_listed[record] = 1;
					write_area_feature_start(out, area, '?', !town_rect_seen(area));
					json_key(out, "name");
					json_write_string(out, "special encounter");
					json_object_end(out);
					continue;
				}
			}
			if (!symbol || symbol == '^' || symbol == 'x')
				continue;
			write_feature_start(out, x, y, symbol, far_sight_only(x, y));
			if (door_side(terrain_record(id)) >= 0) {
				static const char *const sides[] = {"north", "west", "south", "east"};

				json_key(out, "side");
				json_write_string(out, sides[door_side(terrain_record(id)) / 2]);
			}
			terrain_name(id, name, sizeof(name));
			if (name[0]) {
				json_key(out, "name");
				json_write_string(out, name);
			}
			json_object_end(out);
		}
	}
	json_array_end(out);
}

void write_map(struct json_writer *out, int radius, int far_sight)
{
	struct view view;
	int x, y, size, right, bottom;

	if (radius > MAX_RADIUS)
		radius = MAX_RADIUS;
	draw_far_sight = far_sight;
	party_position(&x, &y);
	view.outdoors = GAME_I16(MODE) == MODE_OUTDOORS;
	view.offset_x = view.outdoors ? (int8_t)GAME_BYTE(OUTDOOR_CORNER) * 48 : 0;
	view.offset_y = view.outdoors ? (int8_t)GAME_BYTE(OUTDOOR_CORNER + 1) * 48 : 0;
	/* The view stops at the edges of the town, or of the loaded part of the outdoors. */
	size = view.outdoors ? OUTDOOR_SIZE : town_size();
	view.left = x - radius < view.offset_x ? view.offset_x : x - radius;
	view.top = y - radius < view.offset_y ? view.offset_y : y - radius;
	right = x + radius > view.offset_x + size - 1 ? view.offset_x + size - 1 : x + radius;
	bottom = y + radius > view.offset_y + size - 1 ? view.offset_y + size - 1 : y + radius;
	view.columns = right - view.left + 1;
	view.rows = bottom - view.top + 1;

	json_key(out, "position");
	json_array_begin(out);
	json_write_int(out, x);
	json_write_int(out, y);
	json_array_end(out);
	json_key(out, "rows");
	json_array_begin(out);
	write_rows(out, &view);
	json_array_end(out);
	json_key(out, "features");
	write_features(out, &view);
	draw_far_sight = 0;
	if (!view.outdoors) {
		write_beams(out, view.left, view.top, right, bottom);
		json_key(out, "items");
		write_ground_items(out, x, y, radius);
	}
	write_exploration(out);
	write_frontiers(out);
}

/* Routes, in town positions or outdoor window positions. */

int route_size(void)
{
	return GAME_I16(MODE) == MODE_OUTDOORS ? OUTDOOR_SIZE : town_size();
}

int route_seen(int x, int y)
{
	return GAME_I16(MODE) == MODE_OUTDOORS ? outdoor_seen(x, y) : town_seen_fully(x, y);
}

int route_walkable(int x, int y)
{
	int top = GAME_I16(TOWN_RECT), left = GAME_I16(TOWN_RECT + 2);
	int bottom = GAME_I16(TOWN_RECT + 4), right = GAME_I16(TOWN_RECT + 6);

	if (GAME_I16(MODE) == MODE_OUTDOORS)
		return outdoor_inside(x, y) && !outdoor_impassable(x, y);
	return x > left && x < right && y > top && y < bottom && town_inside(x, y) && !town_impassable(x, y);
}

/*
 * What a step into a special encounter's rectangle costs a route, in steps: a
 * route walks up to this many steps further to keep out of one, but enters it
 * when there is no other way, since some events cover the only doorway into a
 * part of a town.
 */
#define EVENT_COST 30

/*
 * Whether a step enters a special encounter's rectangle from outside it, which is
 * when the game runs the event's node (0x47F440); a step within it or out of
 * it runs nothing. Unlike the map's ?, this takes rectangles of any size: in
 * the Portal Fortress, a 3 by 3 rectangle on the portal's dais asks whether to
 * step into the portal.
 */
static int enters_event(int from_x, int from_y, int x, int y)
{
	struct rect event;
	int i;

	if (GAME_I16(MODE) == MODE_OUTDOORS) {
		int slot = (x / 48) * 2 + y / 48;

		if (!outdoor_inside(x, y))
			return 0;
		for (i = 0; i < SECTION_SPECIAL_COUNT; i++)
			if (outdoor_event(slot, i, 0, &event) && in_rect(x, y, &event) && !in_rect(from_x, from_y, &event))
				return 1;
		return 0;
	}
	if (GAME_I16(MODE) == MODE_COMBAT && !GAME_I16(COMBAT_IN_TOWN))
		return 0;
	for (i = 0; i < TOWN_SPECIAL_COUNT; i++)
		if (town_event(i, 0, &event) && in_rect(x, y, &event) && !in_rect(from_x, from_y, &event))
			return 1;
	return 0;
}

/* What a step that ends beside a wandering group outdoors costs a route, in steps, as for an event. */
#define ENCOUNTER_COST 30

int route_step_cost(int from_x, int from_y, int x, int y)
{
	int cost = route_cost(x, y);

	if (cost == ROUTE_NEVER)
		return ROUTE_NEVER;
	if (enters_event(from_x, from_y, x, y))
		cost += EVENT_COST;
	if (GAME_I16(MODE) == MODE_OUTDOORS && beside_group(x, y))
		cost += ENCOUNTER_COST;
	return cost;
}

/*
 * What stepping onto a tile costs a route: 1, or ROUTE_NEVER for a tile to keep
 * off unless the route ends there. Those are damaging ground; in town spell
 * fields, objects, trapdoors, creatures and the town's edge, which a step
 * leaves by; outdoors town entrances, which a step enters, and wandering
 * groups, which start a fight.
 */
int route_cost(int x, int y)
{
	const uint8_t *terrain, *floor;
	int index, i;

	if (GAME_I16(MODE) == MODE_OUTDOORS) {
		terrain = outdoor_terrain(x, y);
		floor = floor_record(GAME_BYTE(OUTDOOR_FLOOR + x * OUTDOOR_SIZE + y));
		if (town_entrance_at(x, y) >= 0 || outdoor_group_at(x, y) >= 0 || terrain_symbol(terrain, floor) == 'x')
			return ROUTE_NEVER;
		return 1;
	}
	index = town_index(x, y);
	terrain = terrain_record(GAME_BYTE(TOWN_TERRAIN + index));
	floor = floor_record(GAME_BYTE(TOWN_FLOOR + index));
	i = creature_at(x, y);
	/* Bit 0x01 of the objects only keeps monsters out. */
	if (terrain_symbol(terrain, floor) == 'x' || (GAME_BYTE(TOWN_FIELDS + index) & 0xF6) ||
		(GAME_BYTE(TOWN_OBJECTS + index) & 0xFE) || trapdoor(GAME_BYTE(TOWN_TERRAIN + index)) ||
		(i >= 0 && creature_visible(i)) || town_exit(x, y))
		return ROUTE_NEVER;
	return 1;
}

int pushable_at(int x, int y)
{
	static const int objects[] = {OBJECT_CRATE, OBJECT_BARREL, OBJECT_MIRROR_SLASH, OBJECT_MIRROR_BACKSLASH};
	int bits, i;

	if (GAME_I16(MODE) == MODE_OUTDOORS || !town_inside(x, y))
		return 0;
	bits = GAME_BYTE(TOWN_OBJECTS + town_index(x, y));
	/* In the order the move code pushes them. */
	for (i = 0; i < (int)(sizeof(objects) / sizeof(objects[0])); i++)
		if (bits & objects[i])
			return objects[i];
	return 0;
}

const char *pushable_name(int object)
{
	return object == OBJECT_CRATE ? "crate" : object == OBJECT_BARREL ? "barrel" : "mirror";
}

/* Spell fields that hurt whoever walks into them; antimagic (0x08) doesn't. */
static const struct {
	int bit;
	const char *name;
} harmful_fields[] = {
	{0x04, "a fire wall"}, {0x20, "an ice wall"}, {0x40, "a blade wall"}, {0x80, "quickfire"},
	{0x10, "a stinking cloud"}, {0x02, "a sleep cloud"},
};

static int party_has_effect(int effect)
{
	int pc;

	for (pc = 0; pc < PARTY_SIZE; pc++) {
		const uint8_t *record = creature(pc);

		if (read16(record, CREATURE_STATUS) == 1 && read16(record, CREATURE_STATUS_EFFECTS + 2 * effect) > 0)
			return 1;
	}
	return 0;
}

/* Ground specials as 0x47FB10 applies them, statuses as 0x483880 checks them: any living party member protects the party. */
int tile_harm(int x, int y, char *text, int size)
{
	static const char *const damage[] = {"fire", "cold", "shock"};
	int outdoors = GAME_I16(MODE) == MODE_OUTDOORS, terrain_id, floor_id, special, fields, shown_x, shown_y;
	size_t i;
	const uint8_t *terrain;
	char name[GAME_TEXT_SIZE(TYPE_NAME_SIZE)];

	if (outdoors ? !outdoor_inside(x, y) : !town_inside(x, y))
		return 0;
	map_offset(&shown_x, &shown_y);
	shown_x += x;
	shown_y += y;
	if (outdoors) {
		terrain_id = GAME_BYTE(OUTDOOR_TERRAIN + x * OUTDOOR_SIZE + y);
		floor_id = GAME_BYTE(OUTDOOR_FLOOR + x * OUTDOOR_SIZE + y);
	} else {
		terrain_id = GAME_BYTE(TOWN_TERRAIN + town_index(x, y));
		floor_id = GAME_BYTE(TOWN_FLOOR + town_index(x, y));
	}
	/* The same test as the map's x: the terrain's special, or the floor's where the terrain doesn't cover it. */
	terrain = terrain_record(terrain_id);
	special = read16(terrain, TERRAIN_SPECIAL);
	if (special >= SPECIAL_FIRE && special <= SPECIAL_DISEASE) {
		terrain_name(terrain_id, name, sizeof(name));
	} else {
		special = terrain[TERRAIN_COVERS_FLOOR] ? 0 : read16(floor_record(floor_id), FLOOR_SPECIAL);
		floor_name(floor_id, name, sizeof(name));
	}
	if (special >= SPECIAL_FIRE && special <= SPECIAL_SHOCK && !party_has_effect(EFFECT_HOVERING_FEET)) {
		snprintf(text, size, "%s at [%d, %d], which deals %s damage to whoever walks onto it unless a party member "
			"has hovering feet", name, shown_x, shown_y, damage[special - SPECIAL_FIRE]);
		return 1;
	}
	if ((special == SPECIAL_POISON || special == SPECIAL_DISEASE) && !party_has_effect(EFFECT_SAFE_TRAVEL) &&
		!party_has_effect(EFFECT_HOVERING_FEET)) {
		snprintf(text, size, "%s at [%d, %d], which can %s whoever walks onto it unless a party member has safe "
			"travel or hovering feet", name, shown_x, shown_y, special == SPECIAL_POISON ? "poison" : "give disease to");
		return 1;
	}
	if (outdoors)
		return 0;
	/* Where beams block steps, walking into one isn't possible, so it isn't harm that a flag could accept. */
	if (beam_at(x, y) && GAME_I16(TOWN_BEAMS) != 2) {
		snprintf(text, size, "a beam at [%d, %d], which hurts whoever stands in it each turn", shown_x, shown_y);
		return 1;
	}
	fields = GAME_BYTE(TOWN_FIELDS + town_index(x, y));
	for (i = 0; i < sizeof(harmful_fields) / sizeof(harmful_fields[0]); i++) {
		if (fields & harmful_fields[i].bit) {
			snprintf(text, size, "%s at [%d, %d], which hurts whoever walks into it", harmful_fields[i].name, shown_x,
				shown_y);
			return 1;
		}
	}
	return 0;
}

/* A drop is height_step's 2, which the move code (0x47F440) offers as a jump and then deals fall damage for. */
int step_harm(int x, int y, int dx, int dy, char *text, int size)
{
	char harm[200];
	int nx = x + dx, ny = y + dy, shown_x, shown_y;

	if (tile_harm(nx, ny, harm, sizeof(harm))) {
		snprintf(text, size, "the step is onto %s", harm);
		return 1;
	}
	/* The game refuses to jump down in combat ("You can't jump down in combat."). */
	if (GAME_I16(MODE) == MODE_COMBAT || nx < 0 || ny < 0 || nx >= route_size() || ny >= route_size() ||
		height_step((uint32_t)x | (uint32_t)y << 8, (uint32_t)nx | (uint32_t)ny << 8) != 2 ||
		party_has_effect(EFFECT_FEATHERFALL))
		return 0;
	map_offset(&shown_x, &shown_y);
	snprintf(text, size, "the step to [%d, %d] goes off a ledge: the game offers to jump down, and the fall hurts the "
		"party unless a party member has featherfall", nx + shown_x, ny + shown_y);
	return 1;
}

/*
 * In town the party walks in a line, as the game moves it: each living member
 * steps onto the tile of the living member before it, so members behind the
 * leader cross ground that the leader has left.
 */
int followers_harm(char *text, int size)
{
	char harm[200], name[GAME_TEXT_SIZE(CREATURE_NAME_SIZE)];
	int pc, ahead = -1;

	if (GAME_I16(MODE) != MODE_TOWN)
		return 0;
	for (pc = 0; pc < PARTY_SIZE; pc++) {
		const uint8_t *record = creature(pc);

		if (read16(record, CREATURE_STATUS) != 1)
			continue;
		if (ahead >= 0) {
			int x = creature(ahead)[CREATURE_POSITION], y = creature(ahead)[CREATURE_POSITION + 1];

			if ((x != record[CREATURE_POSITION] || y != record[CREATURE_POSITION + 1]) &&
				tile_harm(x, y, harm, sizeof(harm))) {
				creature_name(pc, name, sizeof(name));
				snprintf(text, size, "%s, walking behind, would step onto %s", name, harm);
				return 1;
			}
		}
		ahead = pc;
	}
	return 0;
}

int walk_harm(int x, int y, int dx, int dy, char *text, int size)
{
	char harm[200], name[GAME_TEXT_SIZE(CREATURE_NAME_SIZE)];
	int pc;

	if (step_harm(x, y, dx, dy, text, size))
		return 1;
	if (GAME_I16(MODE) != MODE_TOWN)
		return 0;
	/* A step onto another member's tile switches places with it (0x47F440): only that member moves, onto the leader's tile. */
	for (pc = 0; pc < PARTY_SIZE; pc++) {
		const uint8_t *record = creature(pc);

		if (read16(record, CREATURE_STATUS) != 1 || record[CREATURE_POSITION] != x + dx ||
			record[CREATURE_POSITION + 1] != y + dy)
			continue;
		if (!tile_harm(x, y, harm, sizeof(harm)))
			return 0;
		creature_name(pc, name, sizeof(name));
		snprintf(text, size, "%s, switching places with the leader, would step onto %s", name, harm);
		return 1;
	}
	return followers_harm(text, size);
}

void refuse_harmful_step(struct action *action, const char *harm)
{
	char message[512];

	snprintf(message, sizeof(message), "%s. Stepping onto ground that hurts, into a spell field or off a ledge needs a "
		"strong reason, such as there being no other way on; if there is one, pass accept_damaging_terrain: true",
		harm);
	fail(action, message);
}

static const uint8_t *route_terrain(int x, int y)
{
	if (GAME_I16(MODE) == MODE_OUTDOORS)
		return outdoor_inside(x, y) ? outdoor_terrain(x, y) : NULL;
	return town_inside(x, y) ? terrain_record(GAME_BYTE(TOWN_TERRAIN + town_index(x, y))) : NULL;
}

/* Whether the edge on a side of a tile (0 north, 2 west, 4 south, 6 east) is a closed door, which a step into it opens. */
int closed_door_edge(int x, int y, int side)
{
	int nx = x + (side == SIDE_EAST) - (side == SIDE_WEST);
	int ny = y + (side == SIDE_SOUTH) - (side == SIDE_NORTH);
	const uint8_t *here = route_terrain(x, y), *there = route_terrain(nx, ny);

	return (here && door_symbol(here) == 'D' && door_side(here) == side) ||
		(there && door_symbol(there) == 'D' && door_side(there) == (side + 4) % 8);
}

/*
 * How much of the town the party has seen: the walkable tiles of the town
 * proper, by the same test the map uses for #, and how many of them the party
 * has seen. The count reads the whole town, unseen parts included, but gives
 * away nothing about where the unseen ground lies. Unreachable void is
 * Darkness, an impassable floor, so it isn't counted.
 */
void write_exploration(struct json_writer *out)
{
	int size = town_size(), walkable = 0, seen = 0, x, y;
	int top = GAME_I16(TOWN_RECT), left = GAME_I16(TOWN_RECT + 2);
	int bottom = GAME_I16(TOWN_RECT + 4), right = GAME_I16(TOWN_RECT + 6);

	if (GAME_I16(MODE) != MODE_TOWN)
		return;
	for (x = left + 1; x < right && x < size; x++) {
		for (y = top + 1; y < bottom && y < size; y++) {
			if (town_impassable(x, y))
				continue;
			walkable++;
			if (town_seen(x, y))
				seen++;
		}
	}
	if (!walkable)
		return;
	json_key(out, "explored");
	json_object_begin(out);
	json_key(out, "walkable_tiles");
	json_write_int(out, walkable);
	json_key(out, "seen");
	json_write_int(out, seen);
	json_key(out, "percent");
	json_write_int(out, seen * 100 / walkable);
	json_object_end(out);
}

/* A wandering group as an object: its world position and its creatures, such as "3 Goblin". */
static void write_group(struct json_writer *out, int i)
{
	uint32_t group = OUTDOOR_GROUPS + (uint32_t)i * OUTDOOR_GROUP_SIZE;
	int offset_x = (int8_t)GAME_BYTE(OUTDOOR_CORNER) * 48, offset_y = (int8_t)GAME_BYTE(OUTDOOR_CORNER + 1) * 48;
	int k;

	json_object_begin(out);
	json_key(out, "position");
	json_array_begin(out);
	json_write_int(out, offset_x + GAME_BYTE(group + 0x30));
	json_write_int(out, offset_y + GAME_BYTE(group + 0x31));
	json_array_end(out);
	json_key(out, "creatures");
	json_array_begin(out);
	for (k = 0; k < 4; k++) {
		int type = GAME_I16(group + 4 + 2 * k), count = GAME_I16(group + 0xC + 2 * k);
		char name[GAME_TEXT_SIZE(TYPE_NAME_SIZE)], text[96];

		if (type <= 0 || count <= 0)
			continue;
		type_name((const char *)(uintptr_t)(GAME_U32(ITEM_TYPES) + CREATURE_TYPE_NAMES + (uint32_t)type * TYPE_NAME_SIZE),
			name, sizeof(name));
		snprintf(text, sizeof(text), "%d %s", count, name);
		json_write_string(out, text);
	}
	json_array_end(out);
	json_object_end(out);
}

static int group_in_sight(int i);

/* The wandering groups the outdoor view shows. */
void write_outdoor_groups(struct json_writer *out)
{
	int i;

	json_array_begin(out);
	for (i = 0; i < OUTDOOR_GROUP_COUNT; i++)
		if (group_in_sight(i))
			write_group(out, i);
	json_array_end(out);
}

/*
 * Enemies. Outdoors these are wandering groups the view draws: within its
 * reach of the party, on a tile whose sight value lets it draw creatures
 * (0x4307B0). In town and combat they are hostile creatures the party can see,
 * the ones the map shows as E, and hostile creatures that can go for the party
 * by the monsters' own rule, which needs no light: those can stand in the dark
 * or out of the party's sight, where the game doesn't draw them.
 */

/* The game's sight value of a tile, filled on demand: above 1 the view draws the tile, above 2 the creatures on it. */
#define tile_sight GAME_FUNCTION(0x44FA00, uint8_t, int, int)
/* i16: set for the larger view, which reaches 9 tiles from the party in town and combat, and 10 outdoors (0x42F1D4). */
#define LARGE_VIEW 0x4B4300u
/* How far a creature looks for something to go for, outside an outdoor combat (0x40C700). */
#define TARGET_RANGE 7

int view_reach(void)
{
	if (!GAME_I16(LARGE_VIEW))
		return 8;
	return GAME_I16(MODE) == MODE_OUTDOORS ? 10 : 9;
}

int tile_in_view(int x, int y)
{
	int party_x, party_y, offset_x, offset_y;

	party_position(&party_x, &party_y);
	map_offset(&offset_x, &offset_y);
	return abs(x - (party_x - offset_x)) <= view_reach() && abs(y - (party_y - offset_y)) <= view_reach() &&
		tile_sight(x, y) > 1;
}

static int group_in_sight(int i)
{
	uint32_t group = OUTDOOR_GROUPS + (uint32_t)i * OUTDOOR_GROUP_SIZE;
	int x = GAME_BYTE(group + 0x30), y = GAME_BYTE(group + 0x31);

	return GAME_BYTE(group) == 1 && abs(x - GAME_BYTE(OUTDOOR_POSITION)) <= view_reach() &&
		abs(y - GAME_BYTE(OUTDOOR_POSITION + 1)) <= view_reach() && tile_sight(x, y) > 2;
}

static uint32_t loc(int x, int y)
{
	return (uint32_t)x | (uint32_t)y << 8;
}

/* The party member whose turn it is in combat, or -1. */
static int acting_pc(void)
{
	int pc = GAME_I16(COMBAT_ACTIVE);

	return pc >= 0 && pc < PARTY_SIZE ? pc : -1;
}

/*
 * As creatures choose what to go for (0x40C700): a party member within
 * TARGET_RANGE, or at any distance in an outdoor combat, on a clear line,
 * whether lit or not.
 */
static int reaches_party(int index)
{
	const uint8_t *record = creature(index);
	uint32_t from = loc(record[CREATURE_POSITION], record[CREATURE_POSITION + 1]);
	int any_distance = GAME_I16(MODE) == MODE_COMBAT && !GAME_I16(COMBAT_IN_TOWN);
	int pc;

	for (pc = 0; pc < PARTY_SIZE; pc++) {
		const uint8_t *member = creature(pc);
		uint32_t to = loc(member[CREATURE_POSITION], member[CREATURE_POSITION + 1]);

		if (read16(member, CREATURE_STATUS) == 1 && (any_distance || tile_distance(from, to) <= TARGET_RANGE) &&
			clear_path(from, to, 0, 0) == 1)
			return 1;
	}
	return 0;
}

/* Invisible creatures are never visible, so they count only once they can go for the party. */
int is_enemy(int index)
{
	const uint8_t *record = creature(index);

	if (index < FIRST_TOWN_CREATURE || read16(record, CREATURE_STATUS) != 1 ||
		read16(record, CREATURE_ATTITUDE) < ATTITUDE_HOSTILE)
		return 0;
	return creature_visible(index) || reaches_party(index);
}

/*
 * Whether a party member's line of sight reaches into the creature's tile when
 * light is left out. The game's own test also needs light on the tile
 * (0x44FA70), so a creature the party can't see but that passes this one
 * stands in the dark, and light on its tile would show it.
 */
static int in_dark(int index)
{
	const uint8_t *record = creature(index);
	uint32_t to = loc(record[CREATURE_POSITION], record[CREATURE_POSITION + 1]);
	int pc;

	for (pc = 0; pc < PARTY_SIZE; pc++) {
		const uint8_t *member = creature(pc);

		if (read16(member, CREATURE_STATUS) == 1 &&
			clear_path(loc(member[CREATURE_POSITION], member[CREATURE_POSITION + 1]), to, 0, 0) == 1)
			return 1;
	}
	return 0;
}

void write_sight(struct json_writer *out, int index)
{
	if (read16(creature(index), CREATURE_KIND) == KIND_INVISIBLE) {
		json_key(out, "invisible");
		json_write_bool(out, 1);
	} else if (!creature_visible(index)) {
		json_key(out, in_dark(index) ? "in_dark" : "out_of_sight");
		json_write_bool(out, 1);
	}
}

/*
 * An enemy a walk in town stops for: one on screen, within the view's reach,
 * or one that can go for the party. This leaves time to start combat before
 * the enemy has a free attack. One in a forcecage can't attack until the cage
 * wears off.
 */
static int threatens(int index)
{
	const uint8_t *record = creature(index);
	int x, y;

	if (!is_enemy(index) || read16(record, CREATURE_FORCECAGE) > 0)
		return 0;
	party_position(&x, &y);
	return reaches_party(index) || (abs(record[CREATURE_POSITION] - x) <= view_reach() &&
		abs(record[CREATURE_POSITION + 1] - y) <= view_reach());
}

int enemies_near(void)
{
	int i;

	if (GAME_I16(MODE) == MODE_OUTDOORS) {
		for (i = 0; i < OUTDOOR_GROUP_COUNT; i++)
			if (group_in_sight(i))
				return 1;
		return 0;
	}
	for (i = FIRST_TOWN_CREATURE; i < CREATURE_COUNT; i++)
		if (is_enemy(i))
			return 1;
	return 0;
}

/* As the fire command checks: a missile weapon, and for a bow or crossbow ammunition it can use. */
static int missile_ready(int pc)
{
	struct game_item weapon = load_item(item_slot(pc, MISSILE_SLOT));
	struct game_item ammunition = load_item(item_slot(pc, AMMUNITION_SLOT));
	int variety;

	if (weapon.type <= 0)
		return 0;
	variety = item_variety(weapon.type);
	if (variety != VARIETY_BOW && variety != VARIETY_CROSSBOW)
		return 1;
	return ammunition.type > 0 &&
		item_variety(ammunition.type) != (variety == VARIETY_BOW ? VARIETY_BOLTS : VARIETY_ARROWS);
}

int attack_instead_of_defending(char *text, int size)
{
	int pc = acting_pc(), i, ranged = -1;
	const uint8_t *record;
	int points, missile;
	uint32_t from;
	char name[GAME_TEXT_SIZE(CREATURE_NAME_SIZE)], enemy_name[GAME_TEXT_SIZE(CREATURE_NAME_SIZE)];

	if (GAME_I16(MODE) != MODE_COMBAT || pc < 0)
		return 0;
	record = creature(pc);
	creature_name(pc, name, sizeof(name));
	points = read16(record, CREATURE_ACTION_POINTS);
	if (points <= 0)
		return 0;
	from = loc(record[CREATURE_POSITION], record[CREATURE_POSITION + 1]);
	missile = missile_ready(pc);
	for (i = FIRST_TOWN_CREATURE; i < CREATURE_COUNT; i++) {
		const uint8_t *enemy = creature(i);
		uint32_t to = loc(enemy[CREATURE_POSITION], enemy[CREATURE_POSITION + 1]);

		/* The game offers only creatures the party can see as targets, and none in a forcecage. */
		if (!is_enemy(i) || !creature_visible(i) || read16(enemy, CREATURE_FORCECAGE) > 0)
			continue;
		if (tiles_adjacent(from, to)) {
			creature_name(i, enemy_name, sizeof(enemy_name));
			snprintf(text, size, "%s still has %d action point%s. The last action in a turn succeeds even without "
				"enough action points for it, so %s can still attack %s (id %d), which is adjacent. Attack, "
				"or pass skip_attack_and_defend: true to defend anyway.", name, points, points == 1 ? "" : "s", name,
				enemy_name, i);
			return 1;
		}
		/* As the fire command offers targets: within range, with a clear line of fire. */
		if (missile && ranged < 0 && tile_distance(from, to) <= MISSILE_RANGE && clear_path(from, to, 1, 0) == 1)
			ranged = i;
	}
	if (ranged < 0)
		return 0;
	creature_name(ranged, enemy_name, sizeof(enemy_name));
	snprintf(text, size, "%s still has %d action point%s. The last action in a turn succeeds even without enough "
		"action points for it, so %s can still fire at %s (id %d), which is in range. Fire, or pass "
		"skip_attack_and_defend: true to defend anyway.", name, points, points == 1 ? "" : "s", name, enemy_name,
		ranged);
	return 1;
}

/*
 * The creature that gets a free attack on a party member stepping from one
 * tile to the next, or -1: the move code's free attacks (0x47F970), with the
 * attack routine's own refusals (0x40A7DB). Every living creature on the other
 * side, on the same level, in sight and in melee reach of the tile left, and
 * not next to the tile entered, attacks unless it is asleep, paralyzed or in a
 * forcecage.
 */
static int free_attacker(int pc, uint32_t from, uint32_t to)
{
	int i;

	for (i = 0; i < CREATURE_COUNT; i++) {
		const uint8_t *record = creature(i);
		uint32_t at = loc(record[CREATURE_POSITION], record[CREATURE_POSITION + 1]);

		if (i == pc || read16(record, CREATURE_STATUS) != 1 || !creatures_hostile(pc, i) || height_step(at, from) != 1 ||
			tiles_adjacent(at, to) || clear_path(at, from, 0, 0) != 1 || !melee_reach(at, from) ||
			read16(record, CREATURE_STATUS_EFFECTS + 2 * EFFECT_ASLEEP) > 0 ||
			read16(record, CREATURE_STATUS_EFFECTS + 2 * EFFECT_PARALYZED) > 0 || read16(record, CREATURE_FORCECAGE) > 0)
			continue;
		return i;
	}
	return -1;
}

void party_line(struct party_line *line)
{
	int pc;

	line->count = 0;
	if (GAME_I16(MODE) == MODE_COMBAT) {
		pc = acting_pc();
		if (pc < 0)
			return;
		line->pc[0] = pc;
		line->x[0] = creature(pc)[CREATURE_POSITION];
		line->y[0] = creature(pc)[CREATURE_POSITION + 1];
		line->count = 1;
		return;
	}
	if (GAME_I16(MODE) != MODE_TOWN)
		return;
	for (pc = 0; pc < PARTY_SIZE; pc++) {
		const uint8_t *record = creature(pc);

		if (read16(record, CREATURE_STATUS) != 1)
			continue;
		line->pc[line->count] = pc;
		line->x[line->count] = record[CREATURE_POSITION];
		line->y[line->count] = record[CREATURE_POSITION + 1];
		line->count++;
	}
}

/* A party member's place in a line, or -1 for one who isn't in it. */
static int line_place(const struct party_line *line, int pc)
{
	int place;

	for (place = 0; place < line->count; place++)
		if (line->pc[place] == pc)
			return place;
	return -1;
}

int line_step(struct party_line *line, int dx, int dy, char *text, int size)
{
	int x, y, k, pc, from_x[4], from_y[4];
	char name[GAME_TEXT_SIZE(CREATURE_NAME_SIZE)], attacker_name[GAME_TEXT_SIZE(CREATURE_NAME_SIZE)];

	if (line->count == 0)
		return 0;
	x = line->x[0] + dx;
	y = line->y[0] + dy;
	if (x < 0 || y < 0 || x >= TOWN_SIZE || y >= TOWN_SIZE)
		return 0;
	/* A step onto another member's tile switches the two (0x47F6D3), and a switch gives no free attacks. */
	for (pc = 0; pc < PARTY_SIZE; pc++) {
		const uint8_t *record = creature(pc);
		int place = line_place(line, pc);
		int at_x = place >= 0 ? line->x[place] : record[CREATURE_POSITION];
		int at_y = place >= 0 ? line->y[place] : record[CREATURE_POSITION + 1];

		if (pc == line->pc[0] || read16(record, CREATURE_STATUS) != 1 || at_x != x || at_y != y)
			continue;
		if (place >= 0) {
			line->x[place] = line->x[0];
			line->y[place] = line->y[0];
		}
		line->x[0] = x;
		line->y[0] = y;
		return 0;
	}
	for (k = 0; k < line->count; k++) {
		from_x[k] = line->x[k];
		from_y[k] = line->y[k];
	}
	/* In town each member behind the first steps onto the tile of the member ahead (0x498A6D). */
	for (k = 0; k < line->count; k++) {
		int to_x = k == 0 ? x : from_x[k - 1], to_y = k == 0 ? y : from_y[k - 1], attacker;
		uint32_t from = loc(from_x[k], from_y[k]), to = loc(to_x, to_y);

		line->x[k] = to_x;
		line->y[k] = to_y;
		/* A member that doesn't move, or jumps to a tile that isn't adjacent, gets no free attacks (0x47F54A). */
		if (from == to || !tiles_adjacent(from, to))
			continue;
		attacker = free_attacker(line->pc[k], from, to);
		if (attacker < 0)
			continue;
		creature_name(attacker, attacker_name, sizeof(attacker_name));
		creature_name(line->pc[k], name, sizeof(name));
		snprintf(text, size, "%s (id %d) gets a free attack on %s, who leaves the tile next to it on this step. "
			"Attack it, or pass leave_adjacent_enemy: true to step away anyway.", attacker_name, attacker, name);
		return 1;
	}
	return 0;
}

/*
 * Only town mode stops a walk, for an enemy that threatens the party, since
 * there it can attack while the party moves. Outdoors combat starts only when
 * a group meets the party, so
 * the result lists the groups in sight but the walk goes on; stopping there
 * too would only teach the caller to always pass ignore_enemies.
 */
int stops_for_enemies(const struct action *action)
{
	int i;

	if (GAME_I16(MODE) != MODE_TOWN || action->values[IGNORE_ENEMIES])
		return 0;
	for (i = FIRST_TOWN_CREATURE; i < CREATURE_COUNT; i++)
		if (threatens(i))
			return 1;
	return 0;
}

void write_enemies(struct json_writer *out)
{
	int i, mode = GAME_I16(MODE);

	if ((mode != MODE_OUTDOORS && mode != MODE_TOWN && mode != MODE_COMBAT) || !enemies_near())
		return;
	json_key(out, "enemies");
	json_array_begin(out);
	if (mode == MODE_OUTDOORS) {
		for (i = 0; i < OUTDOOR_GROUP_COUNT; i++)
			if (group_in_sight(i))
				write_group(out, i);
	} else {
		int x, y, walk;

		/* Measured from the party in town, and from the acting party member in combat. */
		party_position(&x, &y);
		plan_walks(x, y, mode == MODE_COMBAT ? acting_pc() : -1);
		for (i = FIRST_TOWN_CREATURE; i < CREATURE_COUNT; i++) {
			const uint8_t *record = creature(i);
			int ex = record[CREATURE_POSITION], ey = record[CREATURE_POSITION + 1];

			if (!is_enemy(i))
				continue;
			json_object_begin(out);
			json_key(out, "id");
			json_write_int(out, i);
			json_key(out, "name");
			write_game_text(out, (const char *)record + CREATURE_NAME, CREATURE_NAME_SIZE);
			json_key(out, "position");
			json_array_begin(out);
			json_write_int(out, ex);
			json_write_int(out, ey);
			json_array_end(out);
			json_key(out, "distance");
			json_write_int(out, tile_distance(loc(x, y), loc(ex, ey)));
			walk = walk_distance(ex, ey);
			if (walk >= 0) {
				json_key(out, "walk_distance");
				json_write_int(out, walk);
			}
			/* Neither melee nor missiles can reach it until the cage wears off. */
			if (read16(record, CREATURE_FORCECAGE) > 0) {
				json_key(out, "in_forcecage");
				json_write_bool(out, 1);
			}
			write_sight(out, i);
			json_object_end(out);
		}
	}
	json_array_end(out);
}
