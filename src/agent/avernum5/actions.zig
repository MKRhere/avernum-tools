//! Avernum 5's actions that press keys and click: each waits until the game
//! takes input, holds the input until the game has read it, lets go, and then
//! waits until the game takes input again.
//!
//! Inputs are held no longer than needed. The game acts on a key once when it
//! goes down, but a direction key held for 15 of the world's ticks moves the
//! party again on every tick.

const std = @import("std");
const windows = @import("common").windows;
const core = @import("root");
const game = @import("game.zig");
const input = @import("input.zig");
const map = @import("map.zig");
const state = @import("state.zig");

/// How long an action waits for the game to take input before it gives up.
const timeout = 30000;
/// Frames in a row in which the game must take input before an action counts it as ready.
const ready_frames = 2;

const max_keys = 64;

pub const Key = struct {
	code: u8,
	ctrl: bool = false,
	shift: bool = false,
};

const scan_ctrl = 0x1D;
const scan_shift = 0x2A;

/// Rows of the US keyboard layout, by the DirectInput scan code of their first key.
const rows = [_]struct { code: u8, plain: []const u8, shifted: []const u8 }{
	.{ .code = 0x02, .plain = "1234567890-=", .shifted = "!@#$%^&*()_+" },
	.{ .code = 0x10, .plain = "qwertyuiop[]", .shifted = "QWERTYUIOP{}" },
	.{ .code = 0x1E, .plain = "asdfghjkl;'`", .shifted = "ASDFGHJKL:\"~" },
	.{ .code = 0x2B, .plain = "\\zxcvbnm,./", .shifted = "|ZXCVBNM<>?" },
};

const names = [_]struct { name: []const u8, code: u8 }{
	.{ .name = "escape", .code = 0x01 },  .{ .name = "esc", .code = 0x01 },
	.{ .name = "enter", .code = 0x1C },   .{ .name = "return", .code = 0x1C },
	.{ .name = "space", .code = 0x39 },   .{ .name = "tab", .code = 0x0F },
	.{ .name = "backspace", .code = 0x0E }, .{ .name = "delete", .code = 0xD3 },
	.{ .name = "left", .code = 0xCB },    .{ .name = "right", .code = 0xCD },
	.{ .name = "up", .code = 0xC8 },      .{ .name = "down", .code = 0xD0 },
	.{ .name = "home", .code = 0xC7 },    .{ .name = "end", .code = 0xCF },
	.{ .name = "pageup", .code = 0xC9 },  .{ .name = "pagedown", .code = 0xD1 },
	.{ .name = "f11", .code = 0x57 },     .{ .name = "f12", .code = 0x58 },
};

/// The keypad's 0 to 9.
const numpad = [_]u8{ 0x52, 0x4F, 0x50, 0x51, 0x4B, 0x4C, 0x4D, 0x47, 0x48, 0x49 };

pub fn parseKey(name: []const u8) ?Key {
	var key = Key{ .code = 0 };
	var text = name;

	while (true) {
		if (std.ascii.startsWithIgnoreCase(text, "ctrl+") and text.len > 5) {
			key.ctrl = true;
			text = text[5..];
		} else if (std.ascii.startsWithIgnoreCase(text, "shift+") and text.len > 6) {
			key.shift = true;
			text = text[6..];
		} else break;
	}
	if (text.len == 1) {
		for (rows) |row| {
			if (std.mem.findScalar(u8, row.plain, text[0])) |column| {
				key.code = row.code + @as(u8, @intCast(column));
				return key;
			}
			if (std.mem.findScalar(u8, row.shifted, text[0])) |column| {
				key.code = row.code + @as(u8, @intCast(column));
				key.shift = true;
				return key;
			}
		}
		if (text[0] == ' ') {
			key.code = 0x39;
			return key;
		}
		return null;
	}
	for (names) |entry| {
		if (std.ascii.eqlIgnoreCase(text, entry.name)) {
			key.code = entry.code;
			return key;
		}
	}
	if (text.len == 7 and std.ascii.startsWithIgnoreCase(text, "numpad") and std.ascii.isDigit(text[6])) {
		key.code = numpad[text[6] - '0'];
		return key;
	}
	if (text.len >= 2 and text.len <= 3 and (text[0] == 'f' or text[0] == 'F')) {
		const number = std.fmt.parseInt(u8, text[1..], 10) catch return null;
		if (number >= 1 and number <= 10) {
			key.code = 0x3B + number - 1;
			return key;
		}
	}
	return null;
}

var keys: [max_keys]Key = undefined;

// The stages of an action, in action.stage.
const ready = 0;
const holding = 1;
const releasing = 2;
const pointing = 3;
/// After an input, waiting until the game takes input again.
const settling = 4;
/// The game has taken the last input and takes the next one.
const settled = 5;

// action.values: the input handler's reads at the start of the stage, the frames in a row that the game took input, and the log line at the start.
// The input steps also use 6 (hold_tick); each action keeps its own values in 3 to 5 and from 7.
const stage_reads = 0;
const ready_count = 1;
const log_start = 2;

fn startStage(action: *core.Action, stage: c_int) void {
	action.stage = stage;
	action.values[stage_reads] = @bitCast(input.handler_reads);
	action.values[ready_count] = 0;
}

fn framesInStage(action: *const core.Action) u32 {
	return input.handler_reads -% @as(u32, @bitCast(action.values[stage_reads]));
}

/// Whether the game has taken input in the last frames in a row without anything moving.
pub fn isReady(action: *core.Action) bool {
	const reads: u32 = @bitCast(action.values[stage_reads]);

	if (input.handler_reads == reads)
		return false;
	action.values[stage_reads] = @bitCast(input.handler_reads);
	if (game.busy()) {
		action.values[ready_count] = 0;
		return false;
	}
	action.values[ready_count] += 1;
	return action.values[ready_count] >= ready_frames;
}

pub fn begin(action: *core.Action, step: *const fn (*core.Action) callconv(.c) core.StepResult) void {
	action.step = step;
	action.values[log_start] = game.log_next.*;
	startStage(action, ready);
}

/// Starts waiting afresh for the game to take input, after the action has done something to the game.
pub fn waitAgain(action: *core.Action) void {
	startStage(action, ready);
}

/// The number of log lines written since a line index that game.log_next had.
fn linesSince(start: c_int) usize {
	return @intCast(@mod(game.log_next.* - start, game.log_lines));
}

/// Writes the mode, the position and the message log's lines since the action started, and ends the action.
pub fn finish(action: *core.Action) core.StepResult {
	const start: usize = @intCast(action.values[log_start]);
	const end: usize = @intCast(game.log_next.*);
	var index = start;
	var line: game.Text = undefined;

	input.release();
	state.writeBrief(action.out);
	action.out.key("log");
	action.out.arrayBegin();
	while (index != end) : (index = (index + 1) % game.log_lines)
		action.out.string(game.logLine(index, &line));
	action.out.arrayEnd();
	return .done;
}

/// Ends the action if it has waited too long for the game.
pub fn timedOut(action: *core.Action) bool {
	if (windows.GetTickCount() -% action.start_time < timeout)
		return false;
	input.release();
	core.fail(action, "the game didn't take input within 30 seconds");
	return true;
}

fn holdKey(key: Key, down: bool) void {
	input.hold(key.code, down);
	if (key.ctrl)
		input.hold(scan_ctrl, down);
	if (key.shift)
		input.hold(scan_shift, down);
}

/// The world's tick when the game first read a held key, or -1 before then.
const hold_tick = 6;

/// Whether the game has read a held key. The world takes the party's moves on
/// its ticks, from the keys that the last frame read, so while it ticks a key
/// stays down until a tick after a frame read it.
fn keyRead(action: *core.Action) bool {
	if (framesInStage(action) == 0)
		return false;
	if (action.values[hold_tick] < 0)
		action.values[hold_tick] = game.ticks.*;
	return !game.ticking() or game.ticks.* != action.values[hold_tick];
}

/// Whether the action may give the game its next input: right after the game
/// took the last one, or once it takes input.
fn mayStart(action: *core.Action) bool {
	return action.stage == settled or (action.stage == ready and isReady(action));
}

/// Presses a key as one step of an action. Returns true once the game has
/// read it and takes input again; call it on each turn until then.
pub fn pressKey(action: *core.Action, key: Key) bool {
	switch (action.stage) {
		ready, settled => if (mayStart(action)) {
			holdKey(key, true);
			action.values[hold_tick] = -1;
			startStage(action, holding);
		},
		holding => if (keyRead(action)) {
			holdKey(key, false);
			startStage(action, settling);
		},
		settling => if (isReady(action)) {
			startStage(action, settled);
			return true;
		},
		else => unreachable,
	}
	return false;
}

/// Clicks a point as one step of an action: puts the game's cursor there, then
/// presses and lets go of the button, each for a frame in which the game takes
/// input; the game clicks when the button goes up, where it went down. Returns
/// true once the game takes input again, with the mouse given back.
pub fn clickAt(action: *core.Action, x: i32, y: i32, button: usize) bool {
	switch (action.stage) {
		ready, settled => if (mayStart(action)) {
			input.takeMouse(x, y);
			startStage(action, pointing);
		},
		pointing => if (framesInStage(action) >= 1) {
			input.holdButton(button, true);
			startStage(action, holding);
		},
		holding => if (framesInStage(action) >= 1) {
			input.holdButton(button, false);
			startStage(action, releasing);
		},
		releasing => if (framesInStage(action) >= 1) {
			input.release();
			startStage(action, settling);
		},
		settling => if (isReady(action)) {
			startStage(action, settled);
			return true;
		},
		else => unreachable,
	}
	return false;
}

/// keys: presses each key in turn.
fn keysStep(action: *core.Action) callconv(.c) core.StepResult {
	if (timedOut(action))
		return .done;
	if (pressKey(action, keys[@intCast(action.count)])) {
		action.count += 1;
		if (action.count == action.limit)
			return finish(action);
	}
	return .wait;
}

pub fn beginKeys(action: *core.Action) bool {
	const request = action.request;
	const list = request.get(0, "keys");
	var name: [32]u8 = undefined;
	var count: usize = 0;

	while (request.element(list, @intCast(count)) >= 0) : (count += 1) {
		if (count == max_keys) {
			core.fail(action, "too many keys: at most 64");
			return false;
		}
		const length = request.string(request.element(list, @intCast(count)), &name);
		const text = if (length < 0) "" else name[0..@intCast(length)];
		keys[count] = parseKey(text) orelse {
			const message: [:0]const u8 = std.mem.printSentinel(&action.text, "unknown key: {s}", .{text}, 0) catch "unknown key";
			core.fail(action, message);
			return false;
		};
	}
	if (count == 0) {
		core.fail(action, "keys must be a list of at least one key");
		return false;
	}
	action.limit = @intCast(count);
	begin(action, &keysStep);
	return true;
}

// click: action.values from 3 on hold the point and the button.
const click_x = 3;
const click_y = 4;
const click_button = 5;

/// click: clicks the point once the game takes input.
fn clickStep(action: *core.Action) callconv(.c) core.StepResult {
	if (timedOut(action))
		return .done;
	if (clickAt(action, action.values[click_x], action.values[click_y], @intCast(action.values[click_button])))
		return finish(action);
	return .wait;
}

pub fn beginClick(action: *core.Action) bool {
	const request = action.request;
	const x = request.int(request.get(0, "x"), -1);
	const y = request.int(request.get(0, "y"), -1);
	const button = request.get(0, "button");

	if (x < 0 or x >= 1024 or y < 0 or y >= 768) {
		core.fail(action, "x must be 0 to 1023 and y 0 to 767");
		return false;
	}
	action.values[click_x] = x;
	action.values[click_y] = y;
	if (button < 0 or request.equals(button, "left")) {
		action.values[click_button] = 0;
	} else if (request.equals(button, "right")) {
		action.values[click_button] = 1;
	} else {
		core.fail(action, "button must be left or right");
		return false;
	}
	begin(action, &clickStep);
	return true;
}

/// The compass directions, with the keypad key that steps that way. On the
/// screen north is up and to the right.
const directions = [_]struct { name: []const u8, key: u8 }{
	.{ .name = "n", .key = 0x49 }, // keypad 9: y - 1
	.{ .name = "ne", .key = 0x4D }, // keypad 6: x + 1, y - 1
	.{ .name = "e", .key = 0x51 }, // keypad 3: x + 1
	.{ .name = "se", .key = 0x50 }, // keypad 2: x + 1, y + 1
	.{ .name = "s", .key = 0x4F }, // keypad 1: y + 1
	.{ .name = "sw", .key = 0x4B }, // keypad 4: x - 1, y + 1
	.{ .name = "w", .key = 0x47 }, // keypad 7: x - 1
	.{ .name = "nw", .key = 0x48 }, // keypad 8: x - 1, y - 1
};

// move: action.values from 3 on.
const move_key = 3;
const step_x = 4;
const step_y = 5;
const step_log = 7;
const start_mode = 8;
const stopped = 9;
const step_mover = 10;
const ignore_enemies = 11;

/// Why a walk stopped before all its steps.
const Stop = enum(c_int) {
	none,
	blocked,
	/// A screen opened, such as a conversation or a script's message.
	screen,
	mode,
	message,
	/// In combat, another party member's turn began.
	turn,
	/// No party member can move.
	nobody,
	/// In the world, the party sees a hostile creature.
	enemies,
};

/// Whether a walk in the world shouldn't take its next step: outside combat
/// a hostile creature in sight may not have seen the party yet, and walking
/// on could bring it into a fight the walk didn't mean.
fn enemiesStop(action: *const core.Action, ignore: usize) bool {
	return action.values[ignore] == 0 and game.mode.* == game.mode_world and game.enemyInSight();
}

fn stopMove(action: *core.Action, reason: Stop) core.StepResult {
	action.values[stopped] = @intFromEnum(reason);
	return finishMove(action);
}

fn finishMove(action: *core.Action) core.StepResult {
	const reason: Stop = @enumFromInt(action.values[stopped]);

	action.out.key("moved");
	action.out.int(action.count);
	if (reason != .none) {
		action.out.key("stopped");
		action.out.string(@tagName(reason));
	}
	map.writeFrontiers(action.out);
	return finish(action);
}

/// After a step: takes it back from the count if the party didn't move, and
/// says whether something should stop the walk.
fn stepStop(action: *core.Action) Stop {
	const member = game.creature(@intCast(action.values[step_mover]));
	const moved = member.x() != action.values[step_x] or member.y() != action.values[step_y];

	if (!moved)
		action.count -= 1;
	if (game.mode.* != action.values[start_mode])
		return .mode;
	const index = game.mover() orelse return .nobody;
	if (index != action.values[step_mover])
		return .turn;
	if (game.screen.* != 0)
		return .screen;
	if (!moved)
		return .blocked;
	if (linesSince(action.values[step_log]) != 0)
		return .message;
	return .none;
}

/// Centres the view on the party member who moves now: the leader in the
/// world, or the member whose turn it is in combat. The game itself follows
/// only a walk in the world, and only with its auto scroll setting on.
fn centreOnMover() void {
	if (game.mover()) |index|
		game.centreView(index);
}

/// move: one step at a time with the keypad, waiting after each until the game takes input again.
fn moveStep(action: *core.Action) callconv(.c) core.StepResult {
	if (timedOut(action))
		return .done;
	switch (action.stage) {
		ready => if (isReady(action)) {
			if (action.count > 0) {
				centreOnMover();
				const reason = stepStop(action);
				if (reason != .none)
					return stopMove(action, reason);
			}
			if (action.count == action.limit)
				return finishMove(action);
			if (enemiesStop(action, ignore_enemies))
				return stopMove(action, .enemies);
			const index = game.mover() orelse return stopMove(action, .nobody);
			const member = game.creature(index);
			action.values[step_mover] = @intCast(index);
			action.values[step_x] = member.x();
			action.values[step_y] = member.y();
			action.values[step_log] = game.log_next.*;
			action.values[start_mode] = game.mode.*;
			input.hold(@intCast(action.values[move_key]), true);
			action.values[hold_tick] = -1;
			startStage(action, holding);
		},
		holding => if (keyRead(action)) {
			input.hold(@intCast(action.values[move_key]), false);
			action.count += 1;
			startStage(action, ready);
		},
		else => unreachable,
	}
	return .wait;
}

pub fn beginMove(action: *core.Action) bool {
	const request = action.request;
	const direction = request.get(0, "direction");
	const steps = request.int(request.get(0, "steps"), 1);

	action.values[move_key] = for (directions) |entry| {
		if (request.equals(direction, entry.name))
			break entry.key;
	} else {
		core.fail(action, "direction must be n, ne, e, se, s, sw, w or nw");
		return false;
	};
	if (steps < 1 or steps > 64) {
		core.fail(action, "steps must be 1 to 64");
		return false;
	}
	if (game.mode.* != game.mode_world and game.mode.* != game.mode_combat) {
		core.fail(action, "the party can only move in the world or in combat");
		return false;
	}
	if (game.screen.* != 0) {
		core.fail(action, "a screen is open over the world; answer or close it first");
		return false;
	}
	action.limit = steps;
	action.values[stopped] = 0;
	action.values[ignore_enemies] = request.boolean(request.get(0, "ignore_enemies"), 0);
	begin(action, &moveStep);
	return true;
}

/// The game's walk to a tile, as a click on the ground or a step with the
/// keypad starts it: it finds a path for the party member who moves and sets
/// them walking it, which the world's ticks then do. It writes in the log why
/// it can't, and doesn't go 40 tiles or more.
const walk_to: *const fn (c_int, c_int) callconv(.c) void = @ptrFromInt(0x46BE70);

/// The game walks to tiles closer than this, counted in steps any way.
const walk_range = 40;

// goto: action.values from 3 on.
const target_x = 3;
const target_y = 4;
const walked = 5;
const start_x = 6;
const start_y = 7;
const walk_log = 8;
const walk_ignore_enemies = 9;

fn distanceTo(member: game.Creature, x: i32, y: i32) u32 {
	return @max(@abs(member.x() - x), @abs(member.y() - y));
}

/// goto: walks to a tile by the game's own path, and waits until the walk ends.
fn gotoStep(action: *core.Action) callconv(.c) core.StepResult {
	if (timedOut(action))
		return .done;
	if (!isReady(action))
		return .wait;
	const index = game.mover() orelse {
		core.fail(action, "no party member can walk");
		return finish(action);
	};
	const member = game.creature(index);
	if (action.values[walked] == 0) {
		if (game.screen.* != 0) {
			core.fail(action, "a screen is open over the world; answer or close it first");
			return finish(action);
		}
		// The game's walk can't be stopped part of the way, so the guard comes before it.
		if (enemiesStop(action, walk_ignore_enemies)) {
			action.out.key("reached");
			action.out.boolean(false);
			action.out.key("distance");
			action.out.int(distanceTo(member, action.values[target_x], action.values[target_y]));
			action.out.key("stopped");
			action.out.string("enemies");
			return finish(action);
		}
		action.values[start_x] = member.x();
		action.values[start_y] = member.y();
		action.values[walk_log] = game.log_next.*;
		walk_to(action.values[target_x], action.values[target_y]);
		action.values[walked] = 1;
		waitAgain(action);
		return .wait;
	}
	const distance = distanceTo(member, action.values[target_x], action.values[target_y]);
	const moved = member.x() != action.values[start_x] or member.y() != action.values[start_y];
	centreOnMover();
	action.out.key("reached");
	action.out.boolean(distance == 0);
	if (distance != 0) {
		action.out.key("distance");
		action.out.int(distance);
		if (game.screen.* != 0) {
			action.out.key("stopped");
			action.out.string("screen");
		} else if (!moved and linesSince(action.values[walk_log]) == 0) {
			// The game turns some walks down without a word, such as one to a tile that is blocked.
			action.out.key("stopped");
			action.out.string("no path");
		}
	}
	map.writeFrontiers(action.out);
	return finish(action);
}

pub fn beginGoto(action: *core.Action) bool {
	const request = action.request;
	const position = request.get(0, "position");
	const x = request.int(request.element(position, 0), -1);
	const y = request.int(request.element(position, 1), -1);

	if (x < 0 or y < 0 or request.element(position, 2) >= 0) {
		core.fail(action, "position must be [x, y] on the map");
		return false;
	}
	if (game.mode.* != game.mode_world and game.mode.* != game.mode_combat) {
		core.fail(action, "the party can only walk in the world or in combat");
		return false;
	}
	if (game.screen.* != 0) {
		core.fail(action, "a screen is open over the world; answer or close it first");
		return false;
	}
	if (game.mover()) |index| {
		if (distanceTo(game.creature(index), x, y) >= walk_range) {
			core.fail(action, "the game walks fewer than 40 tiles at a time; go to a nearer position first");
			return false;
		}
	}
	action.values[target_x] = x;
	action.values[target_y] = y;
	action.values[walked] = 0;
	action.values[walk_ignore_enemies] = request.boolean(request.get(0, "ignore_enemies"), 0);
	begin(action, &gotoStep);
	return true;
}

/// wait: returns once the game takes input.
fn waitStep(action: *core.Action) callconv(.c) core.StepResult {
	if (timedOut(action))
		return .done;
	if (isReady(action))
		return finish(action);
	return .wait;
}

pub fn beginWait(action: *core.Action) bool {
	begin(action, &waitStep);
	return true;
}
