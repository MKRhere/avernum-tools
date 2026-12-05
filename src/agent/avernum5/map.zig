//! The map around the party as text, with north at the top, drawn as Avernum
//! 3's map is: a character for each tile and, between tiles, '|' or '-' where
//! a step from one to the other is blocked. The map tool's description in the
//! server (src/mcp/avernum5.zig) is the legend of its characters.
//!
//! Avernum 5 makes its walls of boxes in whole tiles, and keeps for each tile
//! the directions in which a step out of it is blocked, such as over the edge
//! of a raised floor. Tiles the party hasn't seen show as unexplored.

const std = @import("std");
const core = @import("root");
const game = @import("game.zig");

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

	fn place(view: *View, x: i32, y: i32, symbol: u8) void {
		const column = x - view.left;
		const row = y - view.top;

		if (column < 0 or column >= view.columns or row < 0 or row >= view.rows)
			return;
		const index: usize = @intCast(row * max_columns + column);
		// A party member shows over another creature.
		if (view.creatures[index] == 0 or std.ascii.isDigit(symbol))
			view.creatures[index] = symbol;
	}

	fn placeCreatures(view: *View) void {
		for (0..game.party_slots) |index| {
			const member = game.creature(index);
			if (game.inParty(index))
				view.place(member.x(), member.y(), '0' + @as(u8, @intCast(index)));
		}
		for (game.party_slots..game.creature_count) |index| {
			const creature = game.creature(index);
			if (!creature.exists() or !creature.onLevel())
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
		const creature = view.creatures[@intCast((y - view.top) * max_columns + (x - view.left))];
		if (creature != 0)
			return creature;
		return switch (game.ground(x, y)) {
			.open => '.',
			.wall, .object, .outside => '#',
		};
	}
};

/// Whether a step from a tile to its neighbour on one side is blocked, from either tile.
fn stepBlocked(x: i32, y: i32, side: u3) bool {
	const nx = x + @as(i32, if (side == game.step_east) 1 else 0) - @as(i32, if (side == game.step_west) 1 else 0);
	const ny = y + @as(i32, if (side == game.step_south) 1 else 0) - @as(i32, if (side == game.step_north) 1 else 0);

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

	action.out.key("area");
	action.out.string(game.area(centre.x(), centre.y()));
	action.out.key("position");
	action.out.arrayBegin();
	action.out.int(centre.x());
	action.out.int(centre.y());
	action.out.arrayEnd();
	action.out.key("map");
	action.out.arrayBegin();
	writeRows(action, &view);
	action.out.arrayEnd();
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
