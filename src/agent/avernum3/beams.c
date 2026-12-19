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

/* The beam the game's grid holds on a tile for a beam at a height, which it writes as height × 10 plus the beam's axes. */
static int beam_on_level(int x, int y, int level)
{
	int value = GAME_BYTE(TOWN_BEAM_GRID + x * TOWN_SIZE + y);

	return value && value / 10 == level ? value % 10 : 0;
}

int beam_at(int x, int y)
{
	if (!beams_on() || !inside(x, y))
		return 0;
	/* The game's own test: a beam affects a tile on its level only (0x49E950). */
	return beam_on_level(x, y, GAME_BYTE(TOWN_HEIGHTS + x * TOWN_SIZE + y));
}

int beam_blocks(int x, int y)
{
	/* The game's step check (0x453850): with the setting at 2, a beam on a tile's level blocks it unless a pushable mirror stands there. */
	return GAME_I16(TOWN_BEAMS) == 2 && beam_at(x, y) &&
		!(GAME_BYTE(TOWN_OBJECTS + x * TOWN_SIZE + y) & (OBJECT_MIRROR_SLASH | OBJECT_MIRROR_BACKSLASH));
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

/* A projector's beam, followed through the game's grid of beams, with segments over the tiles the party has seen. */
struct path {
	int projector_seen;
	int segment_count;
	struct segment segments[MAX_SEGMENTS];
	/* The first tile past the beam, and whether the party has seen it. */
	int stop_x, stop_y, stop_inside, stop_seen;
	/* Whether any tile of it that the party has seen, the projector's included, lies in the rectangle asked for. */
	int in_view;
};

static int in_rectangle(int x, int y, int left, int top, int right, int bottom)
{
	return x >= left && x <= right && y >= top && y <= bottom;
}

static void follow(int x, int y, struct path *path, int left, int top, int right, int bottom)
{
	int heading = (terrain_at(x, y) - TERRAIN_BEAM_PROJECTOR) * 2, steps;
	/* A beam keeps to its projector's height, also over stairs and ground at other heights (0x49E1B0). */
	int level = GAME_BYTE(TOWN_HEIGHTS + x * TOWN_SIZE + y);
	struct segment *segment = NULL;

	memset(path, 0, sizeof(*path));
	path->projector_seen = town_seen(x, y);
	path->in_view = path->projector_seen && in_rectangle(x, y, left, top, right, bottom);
	for (steps = 0; steps < MAX_PATH_STEPS; steps++) {
		int nx = x + step_x[heading], ny = y + step_y[heading];
		int axis = heading == 0 || heading == 4 ? BEAM_NORTH_SOUTH : BEAM_EAST_WEST;
		int beam = inside(nx, ny) ? beam_on_level(nx, ny, level) : 0;
		int mirror = inside(nx, ny) ? mirror_at(nx, ny) : 0;

		path->stop_x = nx;
		path->stop_y = ny;
		path->stop_inside = inside(nx, ny);
		path->stop_seen = path->stop_inside && town_seen(nx, ny);
		if (!beam || (!mirror && !(beam & axis)))
			return;
		/* The beam goes on over tiles the party hasn't seen, which the segments leave out. */
		if (!path->stop_seen) {
			segment = NULL;
		} else {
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
		}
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

/* A projector's beam as a member of paths: its segments and where it stops. */
static void write_path(struct json_writer *out, int x, int y, const struct path *path)
{
	int i;

	json_object_begin(out);
	if (path->projector_seen) {
		write_position(out, "projector", x, y);
	} else {
		json_key(out, "starts");
		json_write_string(out, "unexplored");
	}
	json_key(out, "segments");
	json_array_begin(out);
	for (i = 0; i < path->segment_count; i++) {
		const struct segment *segment = &path->segments[i];

		json_object_begin(out);
		json_key(out, "heading");
		json_write_string(out, headings[segment->heading]);
		write_position(out, "from", segment->from_x, segment->from_y);
		write_position(out, "to", segment->to_x, segment->to_y);
		json_object_end(out);
	}
	json_array_end(out);
	if (!path->stop_inside) {
		json_key(out, "stops");
		json_write_string(out, "at the edge of the town");
	} else if (!path->stop_seen) {
		json_key(out, "stops");
		json_write_string(out, "unexplored");
	} else {
		int terrain = terrain_at(path->stop_x, path->stop_y);
		char name[GAME_TEXT_SIZE(TYPE_NAME_SIZE)];

		write_position(out, "stops_at", path->stop_x, path->stop_y);
		/* On open ground, a wall on the edge between the tiles stops it, which the map shows. */
		terrain_name(terrain, name, sizeof(name));
		if (name[0] && ((terrain >= TERRAIN_BEAM_PROJECTOR && terrain <= TERRAIN_BROKEN_PROJECTOR) ||
			GAME_BYTE(TOWN_MOVEMENT + path->stop_x * TOWN_SIZE + path->stop_y) == 0xFF)) {
			json_key(out, "stops_on");
			json_write_string(out, name);
		}
	}
	json_object_end(out);
}

/* The beams that run over tiles the party has seen in the rectangle, wherever their projectors are. */
static void write_paths(struct json_writer *out, int left, int top, int right, int bottom)
{
	static struct path path;
	int x, y;

	json_key(out, "paths");
	json_array_begin(out);
	for (x = 0; x < town_size(); x++) {
		for (y = 0; y < town_size(); y++) {
			if (!projector(terrain_at(x, y)) || !powered(x, y))
				continue;
			follow(x, y, &path, left, top, right, bottom);
			if (path.in_view)
				write_path(out, x, y, &path);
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
	if (GAME_I16(TOWN_BEAMS) == 2) {
		json_key(out, "block_steps");
		json_write_bool(out, 1);
	}
	write_pieces(out, left, top, right, bottom);
	write_paths(out, left, top, right, bottom);
	json_object_end(out);
}

/*
 * The beams event, for watch. The state of the puzzle as record_beams last
 * saw it: the beam grid, the mirrors, the pieces, and for each projector whose
 * beam map lists a hash of its beam's path, 0 for none.
 */
#define TILES (TOWN_SIZE * TOWN_SIZE)
#define MAX_LISTED 8

struct puzzle {
	uint8_t grid[TILES], mirrors[TILES], pieces[TILES];
	uint32_t paths[TILES];
};

static struct puzzle last, now;
static int tracking, tracked_town;

/* FNV-1a over the path's segments and where it stops, never 0. */
static uint32_t path_hash(const struct path *path)
{
	int values[MAX_SEGMENTS * 5 + 4], count = 0, i;
	uint32_t hash = 2166136261u;

	for (i = 0; i < path->segment_count; i++) {
		values[count++] = path->segments[i].heading;
		values[count++] = path->segments[i].from_x;
		values[count++] = path->segments[i].from_y;
		values[count++] = path->segments[i].to_x;
		values[count++] = path->segments[i].to_y;
	}
	values[count++] = path->stop_x;
	values[count++] = path->stop_y;
	values[count++] = path->stop_inside;
	values[count++] = path->stop_seen;
	for (i = 0; i < count; i++) {
		hash ^= (uint32_t)values[i];
		hash *= 16777619u;
	}
	return hash ? hash : 1;
}

static void read_puzzle(struct puzzle *puzzle)
{
	static struct path path;
	int x, y, size = town_size();

	memset(puzzle, 0, sizeof(*puzzle));
	for (x = 0; x < size; x++) {
		for (y = 0; y < size; y++) {
			int index = x * TOWN_SIZE + y, terrain = terrain_at(x, y);

			puzzle->grid[index] = GAME_BYTE(TOWN_BEAM_GRID + index);
			puzzle->mirrors[index] = (uint8_t)mirror_at(x, y);
			if (terrain >= TERRAIN_BEAM_PROJECTOR && terrain <= TERRAIN_BROKEN_PROJECTOR)
				puzzle->pieces[index] = (uint8_t)terrain;
			if (projector(terrain) && powered(x, y)) {
				follow(x, y, &path, 0, 0, size - 1, size - 1);
				if (path.in_view)
					puzzle->paths[index] = path_hash(&path);
			}
		}
	}
}

/* Starts the event the first time something goes into it. */
static struct json_writer *event(struct json_writer **out)
{
	if (!*out)
		*out = party_event_begin("beams");
	return *out;
}

static void write_mirror_changes(struct json_writer **out)
{
	int removed[MAX_LISTED][2], added[MAX_LISTED][2], removed_count = 0, added_count = 0, x, y, i;

	for (x = 0; x < town_size(); x++) {
		for (y = 0; y < town_size(); y++) {
			int index = x * TOWN_SIZE + y;

			if (last.mirrors[index] == now.mirrors[index] || !town_seen(x, y))
				continue;
			if (last.mirrors[index] && removed_count < MAX_LISTED) {
				removed[removed_count][0] = x;
				removed[removed_count++][1] = y;
			}
			if (now.mirrors[index] && added_count < MAX_LISTED) {
				added[added_count][0] = x;
				added[added_count++][1] = y;
			}
		}
	}
	/* A push takes a mirror from one tile to another. */
	if (removed_count == 1 && added_count == 1) {
		json_key(event(out), "mirror_moved");
		json_object_begin(*out);
		write_position(*out, "from", removed[0][0], removed[0][1]);
		write_position(*out, "to", added[0][0], added[0][1]);
		json_key(*out, "symbol");
		json_write_string(*out, mirror_symbol(now.mirrors[added[0][0] * TOWN_SIZE + added[0][1]]));
		json_object_end(*out);
		return;
	}
	if (removed_count) {
		json_key(event(out), "mirrors_removed");
		json_array_begin(*out);
		for (i = 0; i < removed_count; i++) {
			json_array_begin(*out);
			json_write_int(*out, removed[i][0]);
			json_write_int(*out, removed[i][1]);
			json_array_end(*out);
		}
		json_array_end(*out);
	}
	if (added_count) {
		json_key(event(out), "mirrors_added");
		json_array_begin(*out);
		for (i = 0; i < added_count; i++) {
			json_array_begin(*out);
			json_write_int(*out, added[i][0]);
			json_write_int(*out, added[i][1]);
			json_array_end(*out);
		}
		json_array_end(*out);
	}
}

/* Pieces that turned into others, as a receiver into an energy source or a projector into a broken one. */
static void write_piece_changes(struct json_writer **out)
{
	int x, y, listed = 0;

	for (x = 0; x < town_size(); x++) {
		for (y = 0; y < town_size(); y++) {
			int index = x * TOWN_SIZE + y;
			char name[GAME_TEXT_SIZE(TYPE_NAME_SIZE)];

			if (last.pieces[index] == now.pieces[index] || !last.pieces[index] || !town_seen(x, y) || listed == MAX_LISTED)
				continue;
			if (!listed++) {
				json_key(event(out), "changed");
				json_array_begin(*out);
			}
			json_object_begin(*out);
			write_position(*out, "position", x, y);
			terrain_name(last.pieces[index], name, sizeof(name));
			json_key(*out, "was");
			json_write_string(*out, name);
			terrain_name(terrain_at(x, y), name, sizeof(name));
			json_key(*out, "now");
			json_write_string(*out, name);
			json_object_end(*out);
		}
	}
	if (listed)
		json_array_end(*out);
}

/* The beams whose path changed, and the projectors that stopped firing. */
static void write_path_changes(struct json_writer **out)
{
	static struct path path;
	int x, y, size = town_size(), listed = 0, stopped = 0;

	for (x = 0; x < size; x++) {
		for (y = 0; y < size; y++) {
			int index = x * TOWN_SIZE + y;

			if (!now.paths[index] || now.paths[index] == last.paths[index])
				continue;
			if (!listed++) {
				json_key(event(out), "paths");
				json_array_begin(*out);
			}
			follow(x, y, &path, 0, 0, size - 1, size - 1);
			write_path(*out, x, y, &path);
		}
	}
	if (listed)
		json_array_end(*out);
	for (x = 0; x < size; x++) {
		for (y = 0; y < size; y++) {
			int index = x * TOWN_SIZE + y;

			/* A projector the party hasn't seen keeps its position to itself. */
			if (now.paths[index] || !last.paths[index] || !town_seen(x, y))
				continue;
			if (!stopped++) {
				json_key(event(out), "stopped");
				json_array_begin(*out);
			}
			json_array_begin(*out);
			json_write_int(*out, x);
			json_write_int(*out, y);
			json_array_end(*out);
		}
	}
	if (stopped)
		json_array_end(*out);
}

/* The game's beam, object and terrain layers as last read, so that a turn in which none changed costs three comparisons. */
static uint8_t raw_grid[TILES], raw_objects[TILES], raw_terrain[TILES];

static int raw_changed(void)
{
	const void *grid = (const void *)(uintptr_t)TOWN_BEAM_GRID;
	const void *objects = (const void *)(uintptr_t)TOWN_OBJECTS;
	const void *terrain = (const void *)(uintptr_t)TOWN_TERRAIN;
	int changed = memcmp(grid, raw_grid, TILES) || memcmp(objects, raw_objects, TILES) || memcmp(terrain, raw_terrain, TILES);

	memcpy(raw_grid, grid, TILES);
	memcpy(raw_objects, objects, TILES);
	memcpy(raw_terrain, terrain, TILES);
	return changed;
}

int record_beams(void)
{
	int town = GAME_I16(TOWN_NUMBER);
	struct json_writer *out = NULL;

	if (!beams_on()) {
		tracking = 0;
		return 0;
	}
	/* Entering a town with beams isn't news; what changes in it afterwards is. */
	if (!tracking || town != tracked_town) {
		raw_changed();
		read_puzzle(&last);
		tracking = 1;
		tracked_town = town;
		return 0;
	}
	if (!raw_changed())
		return 0;
	read_puzzle(&now);
	if (!memcmp(now.grid, last.grid, sizeof(now.grid)) && !memcmp(now.mirrors, last.mirrors, sizeof(now.mirrors)) &&
		!memcmp(now.pieces, last.pieces, sizeof(now.pieces)))
		return 0;
	write_mirror_changes(&out);
	write_piece_changes(&out);
	write_path_changes(&out);
	memcpy(&last, &now, sizeof(last));
	if (!out)
		return 0;
	event_end();
	return 1;
}
