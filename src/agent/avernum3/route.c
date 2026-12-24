/*
 * goto: walks the party to a position in the current town or the outdoor
 * world, over tiles it has explored.
 *
 * Before each step the agent plans the shortest route again, so creatures that
 * moved and doors that opened are taken into account. The route keeps off
 * special encounters, and outdoors the tiles beside wandering groups, where a
 * short detour avoids them. A step is legal when the
 * game's own move check allows it (step_blocked, ignoring creatures, and
 * height_step); a closed door counts as open, since walking into it opens it.
 * The walk stops as move does: when the mode changes, a dialog or screen opens,
 * enemies are in sight in town, a message appears, or the party can't go on.
 */
#include <stdio.h>
#include <string.h>

#include "avernum3.h"
#include "game.h"

#define MAX_SIZE OUTDOOR_SIZE
/* A request has 60 seconds (agent.c); a step takes a fraction of a second. */
#define DEFAULT_STEPS 100
#define MAX_STEPS 250
/* Steps in a row that didn't move the party before the walk gives up. */
#define BLOCKED_TRIES 2

/* By side, as the game numbers them: north, north-west, west, south-west, south, south-east, east, north-east. */
static const int step_dx[8] = {0, -1, -1, -1, 0, 1, 1, 1};
static const int step_dy[8] = {-1, -1, 0, 1, 1, 1, 0, -1};

#define MAX_TILES (MAX_SIZE * MAX_SIZE)

static int16_t came_from[MAX_TILES];
static int32_t cost[MAX_TILES];
/* The tiles reached but not yet settled, as a binary heap ordered by cost, and each tile's place in it (-1 when not there). */
static int16_t heap[MAX_TILES];
static int16_t heap_place[MAX_TILES];
static int heap_size;

static void heap_set(int place, int tile)
{
	heap[place] = (int16_t)tile;
	heap_place[tile] = (int16_t)place;
}

/* Moves a tile towards the top of the heap after its cost went down, or after it was added. */
static void heap_rise(int tile)
{
	int place = heap_place[tile];

	while (place > 0 && cost[heap[(place - 1) / 2]] > cost[tile]) {
		heap_set(place, heap[(place - 1) / 2]);
		place = (place - 1) / 2;
	}
	heap_set(place, tile);
}

/* Removes and returns the tile that costs least. */
static int heap_pop(void)
{
	int top = heap[0], tile = heap[--heap_size], place = 0;

	heap_place[top] = -1;
	if (heap_size == 0)
		return top;
	for (;;) {
		int child = place * 2 + 1;

		if (child + 1 < heap_size && cost[heap[child + 1]] < cost[heap[child]])
			child++;
		if (child >= heap_size || cost[heap[child]] >= cost[tile])
			break;
		heap_set(place, heap[child]);
		place = child;
	}
	heap_set(place, tile);
	return top;
}

static uint32_t loc(int x, int y)
{
	return (uint32_t)x | (uint32_t)y << 8;
}

/* Whether the party may step from a tile to its neighbour on a side. */
static int can_step(int x, int y, int side)
{
	int nx = x + step_dx[side], ny = y + step_dy[side];
	uint32_t from = loc(x, y), to = loc(nx, ny);

	/* A step up that is too high can't be taken, and a drop asks whether to jump. */
	if (height_step(from, to) != 1)
		return 0;
	/* The destination's side that faces the tile the party comes from. */
	if (!step_blocked(to, (side + 4) % 8 + SIDE_IGNORING_CREATURES))
		return 1;
	return side % 2 == 0 && closed_door_edge(x, y, side);
}

/*
 * Plans the cheapest route over explored tiles, in town or outdoor window
 * positions, with each step costing what route_step_cost says. Returns its length
 * in steps and the first step in dx and dy, or -1 if there is none.
 */
static int plan(int x, int y, int target_x, int target_y, int *dx, int *dy)
{
	int size = route_size(), length = 0;
	int start = x * size + y, goal = target_x * size + target_y, tile;

	if (size <= 0 || size > MAX_SIZE)
		return -1;
	for (tile = 0; tile < size * size; tile++) {
		came_from[tile] = -1;
		heap_place[tile] = -1;
	}
	came_from[start] = (int16_t)start;
	cost[start] = 0;
	heap_size = 1;
	heap_set(0, start);
	while (heap_size > 0) {
		int current = heap_pop(), cx = current / size, cy = current % size, side;

		if (current == goal)
			break;
		for (side = 0; side < 8; side++) {
			int nx = cx + step_dx[side], ny = cy + step_dy[side], next = nx * size + ny, step;

			/* A tile reached and no longer in the heap already has its cheapest route. */
			if (nx < 0 || ny < 0 || nx >= size || ny >= size || (came_from[next] >= 0 && heap_place[next] < 0) ||
				!route_seen(nx, ny))
				continue;
			step = next == goal ? 1 : route_step_cost(cx, cy, nx, ny);
			if (step == ROUTE_NEVER || (came_from[next] >= 0 && cost[next] <= cost[current] + step) ||
				!can_step(cx, cy, side))
				continue;
			came_from[next] = (int16_t)current;
			cost[next] = cost[current] + step;
			if (heap_place[next] < 0)
				heap_set(heap_size++, next);
			heap_rise(next);
		}
	}
	if (came_from[goal] < 0)
		return -1;
	for (tile = goal; came_from[tile] != start; tile = came_from[tile])
		length++;
	*dx = tile / size - x;
	*dy = tile % size - y;
	return length + 1;
}

/*
 * Walk distances in town and combat: one breadth-first search from the party
 * gives the steps to every tile, so each enemy's distance is a look-up of the
 * tiles around it. Every step costs the same, so this needs no costs or
 * estimates.
 */
static int16_t walk_steps[MAX_TILES];
static int16_t walk_queue[MAX_TILES];

/* Creatures block a walk; in town the party's own members don't, since the leader switches places with them. */
static int occupied(int x, int y, int start_pc)
{
	int i;

	for (i = 0; i < CREATURE_COUNT; i++) {
		const uint8_t *record = creature(i);

		if (i < PARTY_SIZE && (GAME_I16(MODE) != MODE_COMBAT || i == start_pc))
			continue;
		if (i >= PARTY_SIZE && i < FIRST_TOWN_CREATURE)
			continue;
		if (GAME_I16((uintptr_t)record + CREATURE_STATUS) == 1 && record[CREATURE_POSITION] == x &&
			record[CREATURE_POSITION + 1] == y)
			return 1;
	}
	return 0;
}

void plan_walks(int x, int y, int start_pc)
{
	int size = route_size(), head = 0, tail = 0, tile;

	for (tile = 0; tile < MAX_TILES; tile++)
		walk_steps[tile] = -1;
	if (size <= 0 || size > MAX_SIZE || x < 0 || y < 0 || x >= size || y >= size)
		return;
	walk_steps[x * size + y] = 0;
	walk_queue[tail++] = (int16_t)(x * size + y);
	while (head < tail) {
		int current = walk_queue[head++], cx = current / size, cy = current % size, side;

		for (side = 0; side < 8; side++) {
			int nx = cx + step_dx[side], ny = cy + step_dy[side], next = nx * size + ny;

			if (nx < 0 || ny < 0 || nx >= size || ny >= size || walk_steps[next] >= 0)
				continue;
			if (occupied(nx, ny, start_pc) || !can_step(cx, cy, side))
				continue;
			walk_steps[next] = (int16_t)(walk_steps[current] + 1);
			walk_queue[tail++] = (int16_t)next;
		}
	}
}

int walk_distance(int x, int y)
{
	int size = route_size(), best = -1, side;

	for (side = 0; side < 8; side++) {
		int nx = x + step_dx[side], ny = y + step_dy[side];
		int steps;

		if (nx < 0 || ny < 0 || nx >= size || ny >= size)
			continue;
		steps = walk_steps[nx * size + ny];
		if (steps >= 0 && (best < 0 || steps < best))
			best = steps;
	}
	return best;
}

/* A town tile's terrain, to see a door open; -1 outdoors. */
static int town_terrain(int x, int y)
{
	if (GAME_I16(MODE) == MODE_OUTDOORS || x < 0 || y < 0 || x >= TOWN_SIZE || y >= TOWN_SIZE)
		return -1;
	return GAME_BYTE(TOWN_TERRAIN + x * TOWN_SIZE + y);
}

/* The most frontiers a result lists, nearest first by walking distance. */
#define MAX_FRONTIERS 20

/* Frontier tiles not yet given to a stretch, and the tiles of the stretch being gathered. */
static uint8_t frontier_tiles[MAX_TILES];
static int16_t stretch[MAX_TILES];
/* The steps from the party to each tile over the tiles goto walks on, or -1. */
static int16_t route_steps[MAX_TILES];

/*
 * Fills route_steps from a tile, with walk_queue as the queue. Every step
 * counts the same, so a breadth-first search gives the fewest steps; goto's
 * own route can be a few steps longer where it keeps off special encounters.
 */
static void plan_route_steps(int x, int y)
{
	int size = route_size(), head = 0, tail = 0, tile;

	for (tile = 0; tile < size * size; tile++)
		route_steps[tile] = -1;
	if (x < 0 || y < 0 || x >= size || y >= size)
		return;
	route_steps[x * size + y] = 0;
	walk_queue[tail++] = (int16_t)(x * size + y);
	while (head < tail) {
		int current = walk_queue[head++], cx = current / size, cy = current % size, side;

		for (side = 0; side < 8; side++) {
			int nx = cx + step_dx[side], ny = cy + step_dy[side], next = nx * size + ny;

			if (nx < 0 || ny < 0 || nx >= size || ny >= size || route_steps[next] >= 0 || !route_seen(nx, ny) ||
				route_cost(nx, ny) == ROUTE_NEVER || !can_step(cx, cy, side))
				continue;
			route_steps[next] = (int16_t)(route_steps[current] + 1);
			walk_queue[tail++] = (int16_t)next;
		}
	}
}

/* The distance between two positions in steps on open ground: diagonal steps count as one. */
static int straight_distance(int x, int y, int to_x, int to_y)
{
	int dx = to_x > x ? to_x - x : x - to_x, dy = to_y > y ? to_y - y : y - to_y;

	return dx > dy ? dx : dy;
}

/*
 * Where goto heads for a target outside the loaded outdoor area, or not yet
 * explored in it: the explored tile the party can reach that is nearest the
 * target, fewest steps first among equals. On the way the game loads the
 * sections ahead once the party is within 9 tiles of the area's edge, and the
 * next step looks again. Returns 0 when no tile is nearer than the party's own.
 */
static int far_goal(int x, int y, int target_x, int target_y, int *goal_x, int *goal_y)
{
	int size = route_size(), best = -1, best_distance = straight_distance(x, y, target_x, target_y), tile;

	plan_route_steps(x, y);
	for (tile = 0; tile < size * size; tile++) {
		int distance;

		if (route_steps[tile] <= 0)
			continue;
		distance = straight_distance(tile / size, tile % size, target_x, target_y);
		if (distance < best_distance || (distance == best_distance && best >= 0 && route_steps[tile] < route_steps[best])) {
			best = tile;
			best_distance = distance;
		}
	}
	if (best < 0)
		return 0;
	*goal_x = best / size;
	*goal_y = best % size;
	return 1;
}

/* Whether a target, in route positions, is in the loaded area and explored, so goto can plan its route to it. */
static int target_in_reach(int x, int y)
{
	return x >= 0 && y >= 0 && x < route_size() && y < route_size() && route_seen(x, y);
}

/* Whether a tile is explored ground the party can stand on, next to unexplored ground that a step from it can reach. */
static int on_frontier(int x, int y)
{
	int size = route_size(), side, reaches = 0;

	if (!route_seen(x, y))
		return 0;
	for (side = 0; side < 8 && !reaches; side++) {
		int nx = x + step_dx[side], ny = y + step_dy[side];

		reaches = nx >= 0 && ny >= 0 && nx < size && ny < size && !route_seen(nx, ny) && route_walkable(nx, ny) &&
			can_step(x, y, side);
	}
	return reaches && route_walkable(x, y) && route_cost(x, y) != ROUTE_NEVER;
}

void write_frontiers(struct json_writer *out)
{
	int size = route_size(), mode = GAME_I16(MODE), count = 0, tile, i;
	int party_x, party_y, offset_x, offset_y;
	struct {
		int x, y, distance;
	} nearest[MAX_FRONTIERS];

	if ((mode != MODE_TOWN && mode != MODE_OUTDOORS) || size <= 0 || size > MAX_SIZE)
		return;
	party_position(&party_x, &party_y);
	map_offset(&offset_x, &offset_y);
	plan_route_steps(party_x - offset_x, party_y - offset_y);
	for (tile = 0; tile < size * size; tile++)
		frontier_tiles[tile] = (uint8_t)on_frontier(tile / size, tile % size);
	for (tile = 0; tile < size * size; tile++) {
		int length = 0, gathered = 0, best = -1, x, y, distance, place;
		double centre_x = 0, centre_y = 0, best_offset = -1;

		if (!frontier_tiles[tile])
			continue;
		/* A stretch: the frontier tiles joined to this one by a side or a corner. */
		frontier_tiles[tile] = 0;
		stretch[length++] = (int16_t)tile;
		while (gathered < length) {
			int current = stretch[gathered++], side;

			centre_x += current / size;
			centre_y += current % size;
			for (side = 0; side < 8; side++) {
				int nx = current / size + step_dx[side], ny = current % size + step_dy[side];

				if (nx < 0 || ny < 0 || nx >= size || ny >= size || !frontier_tiles[nx * size + ny])
					continue;
				frontier_tiles[nx * size + ny] = 0;
				stretch[length++] = (int16_t)(nx * size + ny);
			}
		}
		/* Its middle: the tile of the stretch nearest the stretch's centre that the party can walk to. */
		centre_x /= length;
		centre_y /= length;
		for (i = 0; i < length; i++) {
			double dx = stretch[i] / size - centre_x, dy = stretch[i] % size - centre_y;

			if (route_steps[stretch[i]] >= 0 && (best_offset < 0 || dx * dx + dy * dy < best_offset)) {
				best_offset = dx * dx + dy * dy;
				best = stretch[i];
			}
		}
		if (best < 0)
			continue;
		x = best / size + offset_x;
		y = best % size + offset_y;
		distance = route_steps[best];
		/* Kept in order of distance, with the farthest dropped once the list is full. */
		for (place = count; place > 0 && nearest[place - 1].distance > distance; place--)
			if (place < MAX_FRONTIERS)
				nearest[place] = nearest[place - 1];
		if (place >= MAX_FRONTIERS)
			continue;
		nearest[place].x = x;
		nearest[place].y = y;
		nearest[place].distance = distance;
		if (count < MAX_FRONTIERS)
			count++;
	}
	json_key(out, "frontiers");
	json_array_begin(out);
	for (i = 0; i < count; i++) {
		json_array_begin(out);
		json_write_int(out, nearest[i].x);
		json_write_int(out, nearest[i].y);
		json_array_end(out);
	}
	json_array_end(out);
}

/* Whether a step of the route from a tile to the target, within the step limit, gives an enemy a free attack. */
static int free_attack_on_route(int x, int y, int target_x, int target_y, int limit)
{
	static int16_t tiles[MAX_SIZE * MAX_SIZE];
	struct party_line line;
	char text[256];
	int size = route_size(), count = 0, tile, dx, dy, step, previous = x * size + y;

	if (plan(x, y, target_x, target_y, &dx, &dy) < 0)
		return 0;
	/* plan leaves the route in came_from, from the target back to the start. */
	for (tile = target_x * size + target_y; tile != previous; tile = came_from[tile])
		tiles[count++] = (int16_t)tile;
	party_line(&line);
	for (step = 0; step < limit && count > 0; step++) {
		tile = tiles[--count];
		if (line_step(&line, tile / size - previous / size, tile % size - previous % size, text, sizeof(text)))
			return 1;
		previous = tile;
	}
	return 0;
}

/* The terrain of both tiles of a step; a door on the edge between them belongs to one of the two. */
static int step_terrain(int x, int y, int dx, int dy)
{
	return town_terrain(x, y) << 8 | (town_terrain(x + dx, y + dy) & 0xFF);
}

/*
 * values: 0 and 1 the target, 2 and 3 the position before the step (world
 * positions outdoors), 4 the mode at the start, 5 the log line before the
 * step, 6 steps in a row that didn't move the party, 7 and 8 the step, 9 the
 * terrain of the step's two tiles before it, IGNORE_ENEMIES the request's
 * ignore_enemies, ACCEPT_DAMAGING_TERRAIN its accept_damaging_terrain,
 * LEAVE_ADJACENT_ENEMY its leave_adjacent_enemy.
 */
static enum step_result goto_step(struct action *action)
{
	const char *stopped = NULL;
	int x, y, offset_x, offset_y, dx = 0, dy = 0, remaining = -1, door_opened = 0;

	party_position(&x, &y);
	if (action->stage > 0) {
		if (x == action->values[2] && y == action->values[3]) {
			/* A closed door turns into an open one and the party stays put; the next step goes through. */
			door_opened = step_terrain(x, y, action->values[7], action->values[8]) != action->values[9];
			if (!door_opened && ++action->values[6] >= BLOCKED_TRIES)
				stopped = "blocked";
		} else {
			action->count++;
			action->values[6] = 0;
		}
		if (!stopped && GAME_I16(MODE) != action->values[4])
			stopped = "mode changed";
		if (!stopped && top_dialog() >= 0)
			stopped = "dialog opened";
		if (!stopped && GAME_I16(SCREEN) != SCREEN_NORMAL)
			stopped = "screen opened";
	}
	if (!stopped && x == action->values[0] && y == action->values[1])
		stopped = "arrived";
	/* Before every step, the first included, so that a walk doesn't carry on blindly past enemies. */
	if (!stopped && stops_for_enemies(action))
		stopped = "enemies near";
	if (!stopped && action->stage > 0 && !door_opened && log_has_news((unsigned)action->values[5]))
		stopped = "message";
	if (!stopped && action->stage >= action->limit)
		stopped = "step limit";
	if (!stopped) {
		int goal_x, goal_y;

		map_offset(&offset_x, &offset_y);
		goal_x = action->values[0] - offset_x;
		goal_y = action->values[1] - offset_y;
		/* Outdoors a target beyond the loaded area, or not yet explored in it, is approached over the nearest explored ground. */
		if (GAME_I16(MODE) == MODE_OUTDOORS && !target_in_reach(goal_x, goal_y) &&
			!far_goal(x - offset_x, y - offset_y, goal_x, goal_y, &goal_x, &goal_y))
			stopped = "no closer route";
		if (!stopped) {
			remaining = plan(x - offset_x, y - offset_y, goal_x, goal_y, &dx, &dy);
			if (remaining < 0)
				stopped = "no route";
		}
	}
	/*
	 * The route keeps the leader off ground that hurts and spell fields, so only
	 * a target on one gets here, or followers still on ground the leader left.
	 */
	if (!stopped && !action->values[ACCEPT_DAMAGING_TERRAIN]) {
		char harm[256];

		if (walk_harm(x - offset_x, y - offset_y, dx, dy, harm, sizeof(harm))) {
			if (action->stage == 0) {
				refuse_harmful_step(action, harm);
				return STEP_DONE;
			}
			stopped = "damaging terrain ahead";
		}
	}
	if (!stopped && !action->values[LEAVE_ADJACENT_ENEMY]) {
		struct party_line line;
		char reason[256];

		party_line(&line);
		if (line_step(&line, dx, dy, reason, sizeof(reason))) {
			/* As for damaging terrain: the first step is refused with the reason, and a walk under way stops. */
			if (action->stage == 0) {
				fail(action, reason);
				return STEP_DONE;
			}
			stopped = "free attack ahead";
		}
	}
	if (!stopped) {
		action->values[2] = x;
		action->values[3] = y;
		action->values[5] = (int)log_position();
		action->values[7] = dx;
		action->values[8] = dy;
		action->values[9] = step_terrain(x, y, dx, dy);
		action->stage++;
		input_key(direction_key(dx, dy), 0);
		return STEP_WAIT;
	}
	json_key(action->out, "moved");
	json_write_int(action->out, action->count);
	json_key(action->out, "stopped");
	json_write_string(action->out, stopped);
	/* How far the target still is, when the walk ended early on a route. */
	if (strcmp(stopped, "arrived") != 0 && strcmp(stopped, "no route") != 0 && top_dialog() < 0 &&
		GAME_I16(MODE) == action->values[4]) {
		map_offset(&offset_x, &offset_y);
		if (target_in_reach(action->values[0] - offset_x, action->values[1] - offset_y)) {
			remaining = plan(x - offset_x, y - offset_y, action->values[0] - offset_x, action->values[1] - offset_y, &dx, &dy);
			if (remaining > 0) {
				json_key(action->out, "steps_left");
				json_write_int(action->out, remaining);
			}
		} else {
			/* A route beyond the loaded area or over unexplored ground can't be counted, so the straight distance is given. */
			json_key(action->out, "distance_left");
			json_write_int(action->out, straight_distance(x, y, action->values[0], action->values[1]));
		}
	}
	if (GAME_I16(MODE) != MODE_COMBAT)
		write_enemies(action->out);
	write_exploration(action->out);
	write_frontiers(action->out);
	write_outcome(action);
	return STEP_DONE;
}

int goto_begin(struct action *action)
{
	int position = json_get(action->request, 0, "position");
	int mode = GAME_I16(MODE), x, y, offset_x, offset_y, loaded;

	if (mode != MODE_OUTDOORS && mode != MODE_TOWN) {
		fail(action, mode == MODE_COMBAT ? "goto doesn't work in combat; use move" : "no game is in progress");
		return 0;
	}
	if (GAME_I16(SCREEN) != SCREEN_NORMAL || top_dialog() >= 0) {
		fail(action, "a dialog or screen is open; answer or close it first");
		return 0;
	}
	if (GAME_I16(BOAT_IN_USE) >= 0) {
		fail(action, "goto doesn't steer boats; use move");
		return 0;
	}
	if (json_type_of(action->request, position) != JSON_ARRAY || action->request->tokens[position].size != 2) {
		fail(action, "position is required: [x, y] as the state gives positions");
		return 0;
	}
	x = json_int(action->request, json_element(action->request, position, 0), -1);
	y = json_int(action->request, json_element(action->request, position, 1), -1);
	map_offset(&offset_x, &offset_y);
	loaded = x - offset_x >= 0 && y - offset_y >= 0 && x - offset_x < route_size() && y - offset_y < route_size();
	/* Outdoors a position beyond the loaded area is approached as the game loads the sections on the way. */
	if (mode == MODE_OUTDOORS && (x < 0 || y < 0 || x >= OUTDOOR_SECTIONS_WIDE * 48 || y >= OUTDOOR_SECTIONS_HIGH * 48)) {
		fail(action, "the position is outside the world");
		return 0;
	}
	if (mode == MODE_TOWN && !loaded) {
		fail(action, "the position is outside the town");
		return 0;
	}
	if (loaded && !route_seen(x - offset_x, y - offset_y)) {
		fail(action, mode == MODE_TOWN && town_seen(x, y) ?
			"the party has seen only the edge of that position, such as a wall's face, not the ground on it" :
			"the party hasn't explored that position");
		return 0;
	}
	/* The route keeps off objects, so only the last step could push one. */
	if (pushable_at(x, y)) {
		snprintf(action->text, sizeof(action->text), "there's a %s at [%d, %d]; go next to it and push it with push",
			pushable_name(pushable_at(x, y)), x, y);
		fail(action, action->text);
		return 0;
	}
	action->values[0] = x;
	action->values[1] = y;
	action->values[4] = mode;
	action->values[6] = 0;
	action->values[IGNORE_ENEMIES] = json_bool(action->request, json_get(action->request, 0, "ignore_enemies"), 0);
	action->limit = request_int(action, "steps", DEFAULT_STEPS);
	if (action->limit < 1 || action->limit > MAX_STEPS) {
		fail(action, "steps must be between 1 and 250");
		return 0;
	}
	action->values[ACCEPT_DAMAGING_TERRAIN] =
		json_bool(action->request, json_get(action->request, 0, "accept_damaging_terrain"), 0);
	/*
	 * The route keeps the leader off ground that hurts and never jumps, so the
	 * flag only applies to a target that hurts, or to followers still on such
	 * ground.
	 */
	if (action->values[ACCEPT_DAMAGING_TERRAIN] &&
		!tile_harm(x - offset_x, y - offset_y, action->text, sizeof(action->text)) &&
		!followers_harm(action->text, sizeof(action->text))) {
		fail(action, "accept_damaging_terrain is only for a target on ground that hurts or in a spell field, or for "
			"party members walking behind the leader on such ground, since goto keeps off it on the way; neither "
			"applies, so leave it out");
		return 0;
	}
	action->values[LEAVE_ADJACENT_ENEMY] =
		json_bool(action->request, json_get(action->request, 0, "leave_adjacent_enemy"), 0);
	if (action->values[LEAVE_ADJACENT_ENEMY]) {
		int party_x, party_y, goal_x = x - offset_x, goal_y = y - offset_y;

		party_position(&party_x, &party_y);
		if ((!loaded && !far_goal(party_x - offset_x, party_y - offset_y, goal_x, goal_y, &goal_x, &goal_y)) ||
			!free_attack_on_route(party_x - offset_x, party_y - offset_y, goal_x, goal_y, action->limit)) {
			fail(action, "leave_adjacent_enemy is only for a walk with a step that gives an enemy a free attack, and the "
				"route has none, so leave it out");
			return 0;
		}
	}
	action->step = goto_step;
	return 1;
}
