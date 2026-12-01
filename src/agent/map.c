/*
 * The map around the party as text, with north at the top.
 *
 * Avernum 3 puts walls, doors and fences on the sides of tiles rather than
 * filling whole tiles, and draws the near ones cut away. The drawing
 * therefore has a character for each tile and, between tiles, '|' or '-'
 * where movement from one tile to the other is blocked. Tiles the party
 * hasn't explored are blank, and creatures appear only where the party can
 * see them.
 */
#include <stdio.h>

#include "agent.h"
#include "game.h"

#define MAX_RADIUS 20
#define MAX_TILES (2 * MAX_RADIUS + 1)
#define LINE_SIZE (8 + 2 * MAX_TILES + 2)

/* Directions as the game numbers them: 0 north, 2 west, 4 south, 6 east. */
enum {
	SIDE_NORTH = 0,
	SIDE_WEST = 2,
	SIDE_SOUTH = 4,
	SIDE_EAST = 6,
};

static const struct {
	char symbol;
	const char *meaning;
} legend[] = {
	{'0', "party member 0 (1, 2, 3 likewise)"},
	{'@', "the party"},
	{'E', "hostile creature"},
	{'A', "allied creature"},
	{'N', "other creature"},
	{'G', "wandering group"},
	{'T', "town or dungeon entrance"},
	{'D', "closed door: walk into its wall side to open it"},
	{'L', "locked door"},
	{'d', "open door"},
	{'!', "switch or lever"},
	{'C', "container: look at it to search"},
	{'S', "sign: look at it to read"},
	{'^', "slope or stairs"},
	{'B', "magic barrier"},
	{'w', "web"},
	{'c', "crate (pushable)"},
	{'o', "barrel (pushable)"},
	{'m', "mirror"},
	{'f', "spell field"},
	{'x', "damaging ground"},
	{'*', "items on the ground"},
	{'~', "water"},
	{'#', "impassable: solid wall, rock, darkness or pit"},
	{'.', "open ground"},
	{'|', "wall or fence between two tiles"},
	{'-', "wall or fence between two tiles"},
};

static int16_t read16(const uint8_t *record, int offset)
{
	int16_t value;

	memcpy(&value, record + offset, sizeof(value));
	return value;
}

int town_size(void)
{
	static const int sizes[] = {64, 48, 32};
	int index = GAME_I16(TOWN_SIZE_INDEX);

	return index >= 0 && index < 3 ? sizes[index] : TOWN_SIZE;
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

static void terrain_name(int id, char *name, int size)
{
	const char *text;
	int length = 0;

	if (id >= 240 && GAME_I16(MODE) != MODE_OUTDOORS)
		text = (const char *)(uintptr_t)(0xC8ACFAu + (uint32_t)(id - 240) * TYPE_NAME_SIZE);
	else
		text = (const char *)(uintptr_t)(GAME_U32(ITEM_TYPES) + TERRAIN_NAMES + (uint32_t)id * TYPE_NAME_SIZE);
	while (length < TYPE_NAME_SIZE && length < size - 1 && text[length]) {
		name[length] = text[length];
		length++;
	}
	name[length] = '\0';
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

int creature_visible(int index)
{
	const uint8_t *record = creature(index);

	return read16(record, CREATURE_STATUS) == 1 &&
		can_see_tile((uint32_t)record[CREATURE_POSITION] | (uint32_t)record[CREATURE_POSITION + 1] << 8);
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

	if (!town_seen(x, y) || !town_seen(nx, ny) || town_impassable(x, y) || town_impassable(nx, ny))
		return 0;
	return (GAME_BYTE(TOWN_MOVEMENT + town_index(x, y)) & 1 << side) ||
		(GAME_BYTE(TOWN_MOVEMENT + town_index(nx, ny)) & 1 << (side + 4) % 8);
}

static char terrain_symbol(const uint8_t *terrain, const uint8_t *floor)
{
	int special = read16(terrain, TERRAIN_SPECIAL);
	int floor_special = read16(floor, FLOOR_SPECIAL);

	switch (special) {
	case SPECIAL_DOOR:
		return 'D';
	case SPECIAL_LOCKED_DOOR:
	case SPECIAL_STRONGLY_LOCKED_DOOR:
		return 'L';
	case SPECIAL_SWITCH:
		return terrain[TERRAIN_OPEN_DOOR] ? 'd' : '!';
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

	if (!town_seen(x, y))
		return ' ';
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
	terrain = terrain_record(GAME_BYTE(TOWN_TERRAIN + index));
	floor = floor_record(GAME_BYTE(TOWN_FLOOR + index));
	symbol = terrain_symbol(terrain, floor);
	if (symbol && symbol != 'x')
		return symbol;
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
	if (objects & 0x82)
		return 'm';
	if (fields & 0xF6)
		return 'f';
	if (symbol)
		return symbol;
	if (GAME_BYTE(TOWN_FLAGS + index) & TOWN_FLAG_ITEMS)
		return '*';
	if (town_impassable(x, y)) {
		int special = read16(terrain, TERRAIN_SPECIAL);

		if (water_floor(GAME_BYTE(TOWN_FLOOR + index)) && !terrain[TERRAIN_COVERS_FLOOR] && special != SPECIAL_BRIDGE)
			return '~';
		return '#';
	}
	return '.';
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

static int town_entrance_at(int x, int y)
{
	int slot = (x / 48) * 2 + y / 48, i;
	const uint8_t *section = (const uint8_t *)(uintptr_t)(SECTIONS + (uint32_t)slot * SECTION_SIZE);
	int local_x = x % 48, local_y = y % 48;

	for (i = 0; i < 8; i++) {
		const uint8_t *rect = section + SECTION_TOWN_RECTS + i * 8;
		int top = read16(rect, 0), left = read16(rect, 2), bottom = read16(rect, 4), right = read16(rect, 6);

		if (right > 0 && local_x >= left && local_x <= right && local_y >= top && local_y <= bottom)
			return 1;
	}
	return 0;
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

static char outdoor_tile(int x, int y)
{
	const uint8_t *terrain, *floor;
	char symbol;

	if (!outdoor_seen(x, y))
		return ' ';
	if (x == GAME_BYTE(OUTDOOR_POSITION) && y == GAME_BYTE(OUTDOOR_POSITION + 1))
		return '@';
	if (outdoor_group_at(x, y) >= 0)
		return 'G';
	if (town_entrance_at(x, y))
		return 'T';
	terrain = outdoor_terrain(x, y);
	floor = floor_record(GAME_BYTE(OUTDOOR_FLOOR + x * OUTDOOR_SIZE + y));
	symbol = terrain_symbol(terrain, floor);
	if (symbol)
		return symbol;
	if (outdoor_impassable(x, y)) {
		if (water_floor(GAME_BYTE(OUTDOOR_FLOOR + x * OUTDOOR_SIZE + y)) && !terrain[TERRAIN_COVERS_FLOOR])
			return '~';
		return '#';
	}
	return '.';
}

/* Drawing. */

struct view {
	int outdoors;
	/* Map coordinates of the top left tile, and the offset from map to window coordinates outdoors. */
	int left, top;
	int offset_x, offset_y;
	int tiles;
};

static char tile(const struct view *view, int x, int y)
{
	return view->outdoors ? outdoor_tile(x - view->offset_x, y - view->offset_y) : town_tile(x, y);
}

static int wall(const struct view *view, int x, int y, int side)
{
	return view->outdoors ? outdoor_wall(x - view->offset_x, y - view->offset_y, side) : town_wall(x, y, side);
}

static void write_rows(struct json_writer *out, const struct view *view, unsigned *used)
{
	char line[LINE_SIZE];
	int row, column, length, digit;

	/* Two ruler lines: the tens and the ones of x above each tile column. */
	for (digit = 0; digit < 2; digit++) {
		length = snprintf(line, sizeof(line), "%5s", digit ? "x" : "");
		for (column = 0; column < view->tiles; column++) {
			int x = view->left + column;

			line[length++] = ' ';
			line[length++] = (char)('0' + (digit ? x % 10 : x / 10 % 10));
		}
		line[length] = '\0';
		json_write_string(out, line);
	}
	for (row = 0; row < view->tiles; row++) {
		int y = view->top + row;

		length = snprintf(line, sizeof(line), "%4d ", y);
		for (column = 0; column < view->tiles; column++) {
			int x = view->left + column;
			char symbol = tile(view, x, y);

			line[length++] = column && wall(view, x - 1, y, SIDE_EAST) ? '|' : ' ';
			line[length++] = symbol;
			if (symbol >= '0' && symbol <= '3')
				*used |= 1u << 0;
			else
				for (digit = 1; digit < (int)(sizeof(legend) / sizeof(legend[0])); digit++)
					if (legend[digit].symbol == symbol)
						*used |= 1u << digit;
		}
		line[length] = '\0';
		json_write_string(out, line);
		if (row == view->tiles - 1)
			break;
		/* The walls between this row and the next, with a corner wherever walls meet. */
		length = snprintf(line, sizeof(line), "%5s", "");
		for (column = 0; column < view->tiles; column++) {
			int x = view->left + column;
			int below = wall(view, x, y, SIDE_SOUTH);
			int corner = column && (below || wall(view, x - 1, y, SIDE_SOUTH) ||
				wall(view, x - 1, y, SIDE_EAST) || wall(view, x - 1, y + 1, SIDE_EAST));

			line[length++] = corner ? '+' : ' ';
			line[length++] = below ? '-' : ' ';
		}
		while (length > 0 && line[length - 1] == ' ')
			length--;
		line[length] = '\0';
		json_write_string(out, line);
	}
	*used |= 1u << 25;
}

/* Notable tiles in view, with the names the game gives their terrain. */
static void write_features(struct json_writer *out, const struct view *view)
{
	int row, column;

	json_array_begin(out);
	for (row = 0; row < view->tiles; row++) {
		for (column = 0; column < view->tiles; column++) {
			int x = view->left + column, y = view->top + row;
			int wx = x - view->offset_x, wy = y - view->offset_y;
			int id;
			char symbol, name[TYPE_NAME_SIZE + 1];

			if (view->outdoors ? !outdoor_seen(wx, wy) : !town_seen(x, y))
				continue;
			if (view->outdoors) {
				id = GAME_BYTE(OUTDOOR_TERRAIN + wx * OUTDOOR_SIZE + wy);
				symbol = town_entrance_at(wx, wy) ? 'T' :
					terrain_symbol(terrain_record(id), floor_record(GAME_BYTE(OUTDOOR_FLOOR + wx * OUTDOOR_SIZE + wy)));
			} else {
				id = GAME_BYTE(TOWN_TERRAIN + town_index(x, y));
				symbol = terrain_symbol(terrain_record(id), floor_record(GAME_BYTE(TOWN_FLOOR + town_index(x, y))));
			}
			if (!symbol || symbol == '^' || symbol == 'x')
				continue;
			json_object_begin(out);
			json_key(out, "position");
			json_array_begin(out);
			json_write_int(out, x);
			json_write_int(out, y);
			json_array_end(out);
			json_key(out, "symbol");
			json_write_string_n(out, &symbol, 1);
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

void write_map(struct json_writer *out, int radius)
{
	struct view view;
	unsigned used = 0;
	size_t i;
	int x, y;

	if (radius > MAX_RADIUS)
		radius = MAX_RADIUS;
	party_position(&x, &y);
	view.outdoors = GAME_I16(MODE) == MODE_OUTDOORS;
	view.offset_x = view.outdoors ? (int8_t)GAME_BYTE(OUTDOOR_CORNER) * 48 : 0;
	view.offset_y = view.outdoors ? (int8_t)GAME_BYTE(OUTDOOR_CORNER + 1) * 48 : 0;
	view.left = x - radius;
	view.top = y - radius;
	view.tiles = 2 * radius + 1;

	json_object_begin(out);
	json_key(out, "rows");
	json_array_begin(out);
	write_rows(out, &view, &used);
	json_array_end(out);
	json_key(out, "legend");
	json_object_begin(out);
	for (i = 0; i < sizeof(legend) / sizeof(legend[0]); i++) {
		char symbol[2] = {legend[i].symbol, '\0'};

		if (!(used & 1u << (i < 25 ? i : 25)))
			continue;
		json_key(out, symbol);
		json_write_string(out, legend[i].meaning);
	}
	json_object_end(out);
	json_key(out, "features");
	write_features(out, &view);
	json_object_end(out);
}

void write_outdoor_groups(struct json_writer *out, int radius)
{
	int x, y, i, k;
	int offset_x = (int8_t)GAME_BYTE(OUTDOOR_CORNER) * 48, offset_y = (int8_t)GAME_BYTE(OUTDOOR_CORNER + 1) * 48;

	party_position(&x, &y);
	json_array_begin(out);
	for (i = 0; i < OUTDOOR_GROUP_COUNT; i++) {
		uint32_t group = OUTDOOR_GROUPS + (uint32_t)i * OUTDOOR_GROUP_SIZE;
		int gx = offset_x + GAME_BYTE(group + 0x30), gy = offset_y + GAME_BYTE(group + 0x31);

		if (!GAME_BYTE(group) || gx < x - radius || gx > x + radius || gy < y - radius || gy > y + radius)
			continue;
		if (!outdoor_seen(gx - offset_x, gy - offset_y))
			continue;
		json_object_begin(out);
		json_key(out, "position");
		json_array_begin(out);
		json_write_int(out, gx);
		json_write_int(out, gy);
		json_array_end(out);
		json_key(out, "creatures");
		json_array_begin(out);
		for (k = 0; k < 4; k++) {
			int type = GAME_I16(group + 4 + 2 * k), count = GAME_I16(group + 0xC + 2 * k);
			char text[64];

			if (type <= 0 || count <= 0)
				continue;
			snprintf(text, sizeof(text), "%d %.20s", count,
				(const char *)(uintptr_t)(GAME_U32(ITEM_TYPES) + CREATURE_TYPE_NAMES + (uint32_t)type * TYPE_NAME_SIZE));
			json_write_string(out, text);
		}
		json_array_end(out);
		json_object_end(out);
	}
	json_array_end(out);
}
