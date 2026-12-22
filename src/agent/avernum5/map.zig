//! The map around the party as text, with north at the top, drawn as Avernum
//! 3's map is: a character for each tile and, between tiles, '|' or '-' where
//! a step from one to the other is blocked. The map tool's description in the
//! server (src/mcp/avernum5.zig) is the legend of its characters.
//!
//! Avernum 5 makes its walls of boxes in whole tiles, and keeps for each tile
//! the directions in which a step out of it is blocked, such as over the edge
//! of a raised floor. Tiles the party hasn't seen show as unexplored.

const std = @import("std");
const json = @import("common").json;
const core = @import("root");
const game = @import("game.zig");
const state = @import("state.zig");

pub const max_radius = 20;
pub const default_radius = 10;
const max_columns = 2 * max_radius + 1;
const line_size = 5 + 2 * max_columns;
/// Not a blank, which reads the same as the spacing between tiles and as nothing being there.
const unexplored = ',';

const View = struct {
	left: i32,
	top: i32,
	columns: i32,
	rows: i32,
	/// The symbols of the creatures in view, by tile; 0 where none stands.
	creatures: [max_columns * max_columns]u8 = @splat(0),
	/// The symbols of the objects the party can use, by tile; 0 where there is none.
	objects: [max_columns * max_columns]u8 = @splat(0),

	/// A tile's cell in the view's grids, or null outside the view.
	fn cell(view: *const View, x: i32, y: i32) ?usize {
		const column = x - view.left;
		const row = y - view.top;

		if (column < 0 or column >= view.columns or row < 0 or row >= view.rows)
			return null;
		return @intCast(row * max_columns + column);
	}

	fn place(view: *View, x: i32, y: i32, symbol: u8) void {
		const at = view.cell(x, y) orelse return;
		// A party member shows over another creature.
		if (view.creatures[at] == 0 or std.ascii.isDigit(symbol))
			view.creatures[at] = symbol;
	}

	fn placeObjects(view: *View) void {
		for (0..game.object_count) |id| {
			const object = game.object(id);
			if (!object.exists() or !object.usable() or !object.onLevel())
				continue;
			const at = view.cell(object.x(), object.y()) orelse continue;
			view.objects[at] = objectSymbol(object);
		}
	}

	fn placeCreatures(view: *View) void {
		for (0..game.party_slots) |index| {
			const member = game.creature(index);
			if (game.inParty(index))
				view.place(member.x(), member.y(), '0' + @as(u8, @intCast(index)));
		}
		for (game.party_slots..game.creature_count) |index| {
			const creature = game.creature(index);
			if (!creature.exists() or !creature.onLevel() or !creature.visible())
				continue;
			view.place(creature.x(), creature.y(), switch (creature.attitude()) {
				.hostile => 'E',
				.friendly => 'A',
				.neutral => 'N',
			});
		}
	}

	fn tile(view: *const View, x: i32, y: i32) u8 {
		if (!game.seen(x, y))
			return unexplored;
		const at = view.cell(x, y).?;
		if (view.creatures[at] != 0)
			return view.creatures[at];
		if (view.objects[at] != 0)
			return view.objects[at];
		return switch (game.ground(x, y)) {
			.open => '.',
			.wall, .object, .outside => '#',
		};
	}
};

fn objectSymbol(object: game.Object) u8 {
	return switch (object.kind()) {
		.door => if (object.blocks()) 'D' else 'd',
		.container => 'C',
		.@"switch" => '!',
		.sign => 'S',
		.stairs => '^',
		.portal => 'O',
		.trap => 'x',
		.other => 'o',
	};
}

/// The objects the party can use on the tiles of the view that it has seen.
fn writeFeatures(action: *core.Action, view: *const View) void {
	action.out.arrayBegin();
	for (0..game.object_count) |id| {
		const object = game.object(id);
		if (!object.exists() or !object.usable() or !object.onLevel())
			continue;
		if (view.cell(object.x(), object.y()) == null or !game.seen(object.x(), object.y()))
			continue;
		action.out.objectBegin();
		action.out.key("id");
		action.out.int(@intCast(id));
		action.out.key("symbol");
		action.out.string(&.{objectSymbol(object)});
		var name: game.Text = undefined;
		action.out.key("name");
		action.out.string(object.name(&name));
		action.out.key("kind");
		action.out.string(@tagName(object.kind()));
		action.out.key("position");
		action.out.arrayBegin();
		action.out.int(object.x());
		action.out.int(object.y());
		action.out.arrayEnd();
		action.out.objectEnd();
	}
	action.out.arrayEnd();
}

/// Whether a step from a tile to its neighbour on one side is blocked, from either tile.
fn stepBlocked(x: i32, y: i32, side: u3) bool {
	const nx = x + side_dx[side];
	const ny = y + side_dy[side];

	if (!game.seen(x, y) and !game.seen(nx, ny))
		return false;
	return game.blockedSteps(x, y) & (@as(u8, 1) << side) != 0 or
		game.blockedSteps(nx, ny) & (@as(u8, 1) << (side +% 4)) != 0;
}

fn writeRows(action: *core.Action, view: *const View) void {
	var line: [line_size]u8 = undefined;
	const widest = view.left + view.columns - 1;
	var place: i32 = if (widest >= 100) 100 else 10;

	// Ruler lines above each tile column: hundreds when needed, then tens and ones of x.
	while (place >= 1) : (place = @divTrunc(place, 10)) {
		var length: usize = 5;
		@memcpy(line[0..5], if (place == 1) "    x" else "     ");
		var column: i32 = 0;
		while (column < view.columns) : (column += 1) {
			const x = view.left + column;
			line[length] = ' ';
			line[length + 1] = '0' + @as(u8, @intCast(@mod(@divTrunc(x, place), 10)));
			length += 2;
		}
		action.out.string(line[0..length]);
	}
	var row: i32 = 0;
	while (row < view.rows) : (row += 1) {
		const y = view.top + row;
		// Unsigned, since Zig writes a sign before a signed number given a width.
		var length = (std.fmt.bufPrint(&line, "{d:4} ", .{@as(u32, @intCast(y))}) catch unreachable).len;
		var column: i32 = 0;
		while (column < view.columns) : (column += 1) {
			const x = view.left + column;
			line[length] = if (column > 0 and stepBlocked(x - 1, y, game.step_east)) '|' else ' ';
			line[length + 1] = view.tile(x, y);
			length += 2;
		}
		action.out.string(line[0..length]);
		if (row == view.rows - 1)
			break;
		// What lies between this row and the next, with a corner wherever blocked sides meet.
		length = 5;
		@memset(line[0..5], ' ');
		column = 0;
		while (column < view.columns) : (column += 1) {
			const x = view.left + column;
			const corner = column > 0 and (stepBlocked(x, y, game.step_south) or stepBlocked(x - 1, y, game.step_south) or
				stepBlocked(x - 1, y, game.step_east) or stepBlocked(x - 1, y + 1, game.step_east));
			line[length] = if (corner) '+' else ' ';
			line[length + 1] = if (stepBlocked(x, y, game.step_south)) '-' else ' ';
			length += 2;
		}
		while (length > 0 and line[length - 1] == ' ')
			length -= 1;
		action.out.string(line[0..length]);
	}
}

/// The most frontiers a result lists, nearest first by walking distance.
const max_frontiers = 20;
const loaded_tiles = game.loaded_size * game.loaded_size;

/// Frontier tiles not yet given to a stretch, and the tiles of the stretch being gathered.
var frontier_tiles: [loaded_tiles]bool = undefined;
var stretch: [loaded_tiles]u16 = undefined;

/// The steps from the party to each tile of the loaded area, or one of the two
/// values below, and the queue of the walk that finds them.
var walk_steps: [loaded_tiles]u16 = undefined;
var walk_queue: [loaded_tiles]u16 = undefined;
/// A tile the walk hasn't reached.
const unreached = std.math.maxInt(u16);
/// A tile the walk can't stand on: unseen, or not passable.
const impassable = unreached - 1;

/// The tiles of the loaded area with a closed door on the party's level.
var closed_doors: [loaded_tiles]bool = undefined;

/// By side, as the game numbers them in its blocked steps.
const side_dx = [8]i32{ 0, -1, -1, -1, 0, 1, 1, 1 };
const side_dy = [8]i32{ -1, -1, 0, 1, 1, 1, 0, -1 };

fn findClosedDoors() void {
	@memset(&closed_doors, false);
	for (0..game.object_count) |id| {
		const object = game.object(id);
		if (!object.exists() or !object.onLevel() or object.kind() != .door or !object.blocks())
			continue;
		if (game.loadedIndex(object.x(), object.y())) |index|
			closed_doors[index] = true;
	}
}

/// Whether the party can get onto a tile: open ground, or a closed door, which
/// a step into opens as use does. The door script refuses a locked door then,
/// and the agent doesn't tell locked doors apart.
fn passable(x: i32, y: i32) bool {
	const index = game.loadedIndex(x, y) orelse return false;
	return closed_doors[index] or game.ground(x, y) == .open;
}

/// Whether a tile is explored and passable, next to unexplored passable ground that a step from it can reach.
fn onFrontier(x: i32, y: i32) bool {
	if (!game.seen(x, y))
		return false;
	const reaches = for (0..8) |side| {
		const nx = x + side_dx[side];
		const ny = y + side_dy[side];

		if (game.seen(nx, ny) or stepBlocked(x, y, @intCast(side)))
			continue;
		if (passable(nx, ny))
			break true;
	} else false;
	return reaches and passable(x, y);
}

/// Fills walk_steps from a tile, over seen passable ground with no blocked step
/// on the way. Every step counts the same, so a breadth-first search gives the
/// fewest steps. Creatures don't block it, as they don't block a frontier.
fn planWalks(x: i32, y: i32) void {
	const origin = game.loadedOrigin();

	@memset(&walk_steps, unreached);
	const start: u16 = @intCast(game.loadedIndex(x, y) orelse return);
	walk_steps[start] = 0;
	walk_queue[0] = start;
	var head: usize = 0;
	var tail: usize = 1;
	while (head < tail) : (head += 1) {
		const current = walk_queue[head];
		const cx = origin.x + @as(i32, current / game.loaded_size);
		const cy = origin.y + @as(i32, current % game.loaded_size);
		for (0..8) |side| {
			const nx = cx + side_dx[side];
			const ny = cy + side_dy[side];
			const next = game.loadedIndex(nx, ny) orelse continue;
			if (walk_steps[next] != unreached or stepBlocked(cx, cy, @intCast(side)))
				continue;
			if (!game.seen(nx, ny) or !passable(nx, ny)) {
				walk_steps[next] = impassable;
				continue;
			}
			walk_steps[next] = walk_steps[current] + 1;
			walk_queue[tail] = @intCast(next);
			tail += 1;
		}
	}
}

/// The frontiers member in the world: where explored ground meets unexplored
/// ground that a step can reach, the middle tile of each stretch that the party
/// can walk to, nearest first by walking distance. Closed doors count as ground
/// to walk on, so a closed door with unexplored ground behind it is a frontier.
pub fn writeFrontiers(out: *json.Writer) void {
	if (game.mode.* != game.mode_world)
		return;
	const centre = game.creature(game.mover() orelse return);
	const origin = game.loadedOrigin();
	const size: i32 = game.loaded_size;
	var nearest: [max_frontiers]struct { x: i32, y: i32, distance: u16 } = undefined;
	var count: usize = 0;

	findClosedDoors();
	planWalks(centre.x(), centre.y());
	for (0..loaded_tiles) |tile| {
		const column: i32 = @intCast(tile / game.loaded_size);
		const row: i32 = @intCast(tile % game.loaded_size);
		frontier_tiles[tile] = onFrontier(origin.x + column, origin.y + row);
	}
	for (0..loaded_tiles) |tile| {
		if (!frontier_tiles[tile])
			continue;
		// A stretch: the frontier tiles joined to this one by a side or a corner.
		var length: usize = 1;
		var gathered: usize = 0;
		var sum_x: f64 = 0;
		var sum_y: f64 = 0;
		frontier_tiles[tile] = false;
		stretch[0] = @intCast(tile);
		while (gathered < length) : (gathered += 1) {
			const column: i32 = stretch[gathered] / game.loaded_size;
			const row: i32 = stretch[gathered] % game.loaded_size;
			sum_x += @floatFromInt(column);
			sum_y += @floatFromInt(row);
			for (side_dx, side_dy) |dx, dy| {
				const next_column = column + dx;
				const next_row = row + dy;
				if (next_column < 0 or next_row < 0 or next_column >= size or next_row >= size)
					continue;
				const next: usize = @intCast(next_column * size + next_row);
				if (!frontier_tiles[next])
					continue;
				frontier_tiles[next] = false;
				stretch[length] = @intCast(next);
				length += 1;
			}
		}
		// Its middle: the tile of the stretch nearest the stretch's centre that the party can walk to.
		const centre_x = sum_x / @as(f64, @floatFromInt(length));
		const centre_y = sum_y / @as(f64, @floatFromInt(length));
		var best: ?u16 = null;
		var best_offset: f64 = std.math.inf(f64);
		for (stretch[0..length]) |member| {
			const dx = @as(f64, @floatFromInt(member / game.loaded_size)) - centre_x;
			const dy = @as(f64, @floatFromInt(member % game.loaded_size)) - centre_y;
			if (walk_steps[member] < impassable and dx * dx + dy * dy < best_offset) {
				best_offset = dx * dx + dy * dy;
				best = member;
			}
		}
		const middle = best orelse continue;
		const x = origin.x + @as(i32, middle / game.loaded_size);
		const y = origin.y + @as(i32, middle % game.loaded_size);
		const distance = walk_steps[middle];
		// Kept in order of distance, with the farthest dropped once the list is full.
		var place = count;
		while (place > 0 and nearest[place - 1].distance > distance) : (place -= 1) {
			if (place < max_frontiers)
				nearest[place] = nearest[place - 1];
		}
		if (place >= max_frontiers)
			continue;
		nearest[place] = .{ .x = x, .y = y, .distance = distance };
		if (count < max_frontiers)
			count += 1;
	}
	out.key("frontiers");
	out.arrayBegin();
	for (nearest[0..count]) |frontier| {
		out.arrayBegin();
		out.int(frontier.x);
		out.int(frontier.y);
		out.arrayEnd();
	}
	out.arrayEnd();
}

fn mapStep(action: *core.Action) callconv(.c) core.StepResult {
	const index = game.mover() orelse {
		core.fail(action, "there is no party on the map");
		return .done;
	};
	const centre = game.creature(index);
	const radius: i32 = action.values[0];
	var view = View{
		.left = centre.x() - radius,
		.top = centre.y() - radius,
		.columns = 2 * radius + 1,
		.rows = 2 * radius + 1,
	};
	view.placeCreatures();
	view.placeObjects();

	var area: game.Text = undefined;
	action.out.key("area");
	action.out.string(game.area(centre.x(), centre.y(), &area));
	action.out.key("position");
	action.out.arrayBegin();
	action.out.int(centre.x());
	action.out.int(centre.y());
	action.out.arrayEnd();
	action.out.key("map");
	action.out.arrayBegin();
	writeRows(action, &view);
	action.out.arrayEnd();
	action.out.key("features");
	writeFeatures(action, &view);
	action.out.key("items");
	state.writeGroundItems(action.out, centre, @intCast(radius));
	writeFrontiers(action.out);
	return .done;
}

pub fn beginMap(action: *core.Action) bool {
	const radius = action.request.int(action.request.get(0, "radius"), default_radius);

	if (radius < 1 or radius > max_radius) {
		core.fail(action, "radius must be 1 to 20");
		return false;
	}
	if (game.mode.* != game.mode_world and game.mode.* != game.mode_combat) {
		core.fail(action, "there is no map on the title screen");
		return false;
	}
	action.values[0] = radius;
	action.step = &mapStep;
	return true;
}
