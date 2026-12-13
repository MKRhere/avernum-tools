/*
 * Beam puzzles, as the game traces them (0x49E1B0; game.h): where the beams
 * run, the mirrors that turn them, and the projectors, energy sources and
 * receivers, for the map.
 *
 * The beams come from the game's own grid of them, so the agent never works
 * out where a beam stops. A path follows a projector's beam through that grid,
 * turning at mirrors, until the next tile holds no beam that runs its way.
 */
#include <stdio.h>
#include <string.h>

#include "avernum3.h"
#include "game.h"

#define MAX_PATH_STEPS (TOWN_SIZE * TOWN_SIZE)
#define MAX_SEGMENTS 32

/* The steps of the game's directions, as 0x453D80 takes them: 0 north, 2 west, 4 south, 6 east. */
static const int step_x[8] = {0, -1, -1, -1, 0, 1, 1, 1};
static const int step_y[8] = {-1, -1, 0, 1, 1, 1, 0, -1};
static const char *const headings[8] = {"north", NULL, "west", NULL, "south", NULL, "east", NULL};
/* How the two mirrors turn a beam (0x49E1B0): / takes north to east and west to south, \ north to west and east to south. */
static const int slash_turns[8] = {6, 1, 4, 3, 2, 5, 0, 7};
static const int backslash_turns[8] = {2, 1, 0, 3, 6, 5, 4, 7};

static int inside(int x, int y)
{
	return x >= 0 && y >= 0 && x < town_size() && y < town_size();
}

static int terrain_at(int x, int y)
{
	return GAME_BYTE(TOWN_TERRAIN + x * TOWN_SIZE + y);
}

int beams_on(void)
{
	int mode = GAME_I16(MODE);

	return (mode == MODE_TOWN || (mode == MODE_COMBAT && GAME_I16(COMBAT_IN_TOWN))) && GAME_I16(TOWN_BEAMS) != 0;
}

int beam_at(int x, int y)
{
	int index = x * TOWN_SIZE + y, value;

	if (!beams_on() || !inside(x, y))
		return 0;
	value = GAME_BYTE(TOWN_BEAM_GRID + index);
	/* The game's own test: a beam affects a tile on its level only (0x49E950). */
	if (!value || value / 10 != GAME_BYTE(TOWN_HEIGHTS + index))
		return 0;
	return value % 10;
}

int mirror_at(int x, int y)
{
	int objects, terrain;

	if (!inside(x, y))
		return 0;
	objects = GAME_BYTE(TOWN_OBJECTS + x * TOWN_SIZE + y);
	terrain = beams_on() ? terrain_at(x, y) : 0;
	if ((objects & OBJECT_MIRROR_SLASH) || terrain == TERRAIN_MIRROR_SLASH)
		return '/';
	if ((objects & OBJECT_MIRROR_BACKSLASH) || terrain == TERRAIN_MIRROR_BACKSLASH)
		return '\\';
	return 0;
}

static int projector(int terrain)
{
	return terrain >= TERRAIN_BEAM_PROJECTOR && terrain < TERRAIN_BEAM_PROJECTOR + 4;
}

/* A projector fires while an energy source stands on one of its four sides. */
static int powered(int x, int y)
{
	int side;

	for (side = 0; side < 8; side += 2) {
		int nx = x + step_x[side], ny = y + step_y[side];

		if (inside(nx, ny) && terrain_at(nx, ny) == TERRAIN_ENERGY_SOURCE)
			return 1;
	}
	return 0;
}

const char *mirror_symbol(int mirror)
{
	/* The box drawing diagonals, which JSON doesn't escape as it does \. */
	return mirror == '/' ? "\xE2\x95\xB1" : "\xE2\x95\xB2";
}

char beam_piece_symbol(int x, int y)
{
	int terrain, mirror = mirror_at(x, y);

	if (mirror)
		return (char)mirror;
	if (!beams_on())
		return 0;
	terrain = terrain_at(x, y);
	if (projector(terrain))
		return 'P';
	if (terrain == TERRAIN_ENERGY_SOURCE)
		return 'Q';
	if (terrain == TERRAIN_ENERGY_RECEIVER)
		return 'R';
	return 0;
}

char beam_symbol(int x, int y)
{
	switch (beam_at(x, y)) {
	case BEAM_NORTH_SOUTH:
		return 'I';
	case BEAM_EAST_WEST:
		return '_';
	case BEAM_NORTH_SOUTH | BEAM_EAST_WEST:
		return '%';
	default:
		return 0;
	}
}

static void write_position(struct json_writer *out, const char *key, int x, int y)
{
	json_key(out, key);
	json_array_begin(out);
	json_write_int(out, x);
	json_write_int(out, y);
	json_array_end(out);
}

struct segment {
	int heading;
	int from_x, from_y, to_x, to_y;
};

/* A projector's beam, followed through the game's grid of beams. */
struct path {
	int segment_count;
	struct segment segments[MAX_SEGMENTS];
	/* The first tile past the beam, and whether the party has seen it. */
	int stop_x, stop_y, stop_inside, stop_seen;
	/* Whether any tile of it, the projector's included, lies in the rectangle asked for. */
	int in_view;
};

static int in_rectangle(int x, int y, int left, int top, int right, int bottom)
{
	return x >= left && x <= right && y >= top && y <= bottom;
}

static void follow(int x, int y, struct path *path, int left, int top, int right, int bottom)
{
	int heading = (terrain_at(x, y) - TERRAIN_BEAM_PROJECTOR) * 2, steps;
	struct segment *segment = NULL;

	memset(path, 0, sizeof(*path));
	path->in_view = in_rectangle(x, y, left, top, right, bottom);
	for (steps = 0; steps < MAX_PATH_STEPS; steps++) {
		int nx = x + step_x[heading], ny = y + step_y[heading];
		int axis = heading == 0 || heading == 4 ? BEAM_NORTH_SOUTH : BEAM_EAST_WEST;
		int beam = inside(nx, ny) ? beam_at(nx, ny) : 0;
		int mirror = inside(nx, ny) ? mirror_at(nx, ny) : 0;

		path->stop_x = nx;
		path->stop_y = ny;
		path->stop_inside = inside(nx, ny);
		path->stop_seen = path->stop_inside && town_seen(nx, ny);
		/* A tile that the party hasn't seen ends what the path tells. */
		if (!path->stop_seen || !beam || (!mirror && !(beam & axis)))
			return;
		if (!segment || segment->heading != heading) {
			if (path->segment_count == MAX_SEGMENTS)
				return;
			segment = &path->segments[path->segment_count++];
			segment->heading = heading;
			segment->from_x = nx;
			segment->from_y = ny;
		}
		segment->to_x = nx;
		segment->to_y = ny;
		if (in_rectangle(nx, ny, left, top, right, bottom))
			path->in_view = 1;
		x = nx;
		y = ny;
		if (mirror == '/')
			heading = slash_turns[heading];
		else if (mirror == '\\')
			heading = backslash_turns[heading];
	}
}

/* The pieces in the rectangle, with what each does. */
static void write_pieces(struct json_writer *out, int left, int top, int right, int bottom)
{
	int x, y;

	json_key(out, "pieces");
	json_array_begin(out);
	for (x = left; x <= right; x++) {
		for (y = top; y <= bottom; y++) {
			int terrain, mirror;
			char name[GAME_TEXT_SIZE(TYPE_NAME_SIZE)];

			if (!inside(x, y) || !town_seen(x, y))
				continue;
			terrain = terrain_at(x, y);
			mirror = mirror_at(x, y);
			if (!mirror && (terrain < TERRAIN_BEAM_PROJECTOR || terrain > TERRAIN_BROKEN_PROJECTOR))
				continue;
			json_object_begin(out);
			write_position(out, "position", x, y);
			if (mirror) {
				int pushable = !(terrain == TERRAIN_MIRROR_SLASH || terrain == TERRAIN_MIRROR_BACKSLASH);

				json_key(out, "symbol");
				json_write_string(out, mirror_symbol(mirror));
				json_key(out, "name");
				json_write_string(out, "mirror");
				json_key(out, "pushable");
				json_write_bool(out, pushable);
			} else {
				char symbol = beam_piece_symbol(x, y);

				if (symbol) {
					json_key(out, "symbol");
					json_write_string_n(out, &symbol, 1);
				}
				terrain_name(terrain, name, sizeof(name));
				json_key(out, "name");
				json_write_string(out, name);
				if (projector(terrain)) {
					json_key(out, "facing");
					json_write_string(out, headings[(terrain - TERRAIN_BEAM_PROJECTOR) * 2]);
					json_key(out, "powered");
					json_write_bool(out, powered(x, y));
				}
			}
			json_object_end(out);
		}
	}
	json_array_end(out);
}

/* The beams that run through the rectangle, from the powered projectors the party has seen. */
static void write_paths(struct json_writer *out, int left, int top, int right, int bottom)
{
	static struct path path;
	int x, y, i;

	json_key(out, "paths");
	json_array_begin(out);
	for (x = 0; x < town_size(); x++) {
		for (y = 0; y < town_size(); y++) {
			if (!projector(terrain_at(x, y)) || !town_seen(x, y) || !powered(x, y))
				continue;
			follow(x, y, &path, left, top, right, bottom);
			if (!path.in_view)
				continue;
			json_object_begin(out);
			write_position(out, "projector", x, y);
			json_key(out, "segments");
			json_array_begin(out);
			for (i = 0; i < path.segment_count; i++) {
				const struct segment *segment = &path.segments[i];

				json_object_begin(out);
				json_key(out, "heading");
				json_write_string(out, headings[segment->heading]);
				write_position(out, "from", segment->from_x, segment->from_y);
				write_position(out, "to", segment->to_x, segment->to_y);
				json_object_end(out);
			}
			json_array_end(out);
			if (!path.stop_inside) {
				json_key(out, "stops");
				json_write_string(out, "at the edge of the town");
			} else if (!path.stop_seen) {
				json_key(out, "stops");
				json_write_string(out, "unexplored");
			} else {
				int terrain = terrain_at(path.stop_x, path.stop_y);
				char name[GAME_TEXT_SIZE(TYPE_NAME_SIZE)];

				write_position(out, "stops_at", path.stop_x, path.stop_y);
				/* On open ground, a wall on the edge between the tiles stops it, which the map shows. */
				terrain_name(terrain, name, sizeof(name));
				if (name[0] && ((terrain >= TERRAIN_BEAM_PROJECTOR && terrain <= TERRAIN_BROKEN_PROJECTOR) ||
					GAME_BYTE(TOWN_MOVEMENT + path.stop_x * TOWN_SIZE + path.stop_y) == 0xFF)) {
					json_key(out, "stops_on");
					json_write_string(out, name);
				}
			}
			json_object_end(out);
		}
	}
	json_array_end(out);
}

void write_beams(struct json_writer *out, int left, int top, int right, int bottom)
{
	if (!beams_on())
		return;
	json_key(out, "beams");
	json_object_begin(out);
	write_pieces(out, left, top, right, bottom);
	write_paths(out, left, top, right, bottom);
	json_object_end(out);
}
