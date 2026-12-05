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

/// How long an action waits for the game to take input before it gives up.
const timeout = 30000;
/// Frames in a row in which the game must take input before an action counts it as ready.
const ready_frames = 2;

const max_keys = 64;

const Key = struct {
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

fn parseKey(name: []const u8) ?Key {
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

// action.values: the input handler's reads at the start of the stage, the frames in a row that the game took input, and the log line at the start.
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
fn isReady(action: *core.Action) bool {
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

fn begin(action: *core.Action, step: *const fn (*core.Action) callconv(.c) core.StepResult) void {
	action.step = step;
	action.values[log_start] = game.log_next.*;
	startStage(action, ready);
}

/// Writes the message log's lines since the action started, and ends the action.
fn finish(action: *core.Action) core.StepResult {
	const start: usize = @intCast(action.values[log_start]);
	const end: usize = @intCast(game.log_next.*);
	var index = start;

	input.release();
	action.out.key("log");
	action.out.arrayBegin();
	while (index != end) : (index = (index + 1) % game.log_lines)
		action.out.string(game.logLine(index));
	action.out.arrayEnd();
	return .done;
}

/// Ends the action if it has waited too long for the game.
fn timedOut(action: *core.Action) bool {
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

/// keys: presses each key in turn.
fn keysStep(action: *core.Action) callconv(.c) core.StepResult {
	if (timedOut(action))
		return .done;
	switch (action.stage) {
		ready => if (isReady(action)) {
			if (action.count == action.limit)
				return finish(action);
			holdKey(keys[@intCast(action.count)], true);
			action.values[hold_tick] = -1;
			startStage(action, holding);
		},
		holding => if (keyRead(action)) {
			holdKey(keys[@intCast(action.count)], false);
			action.count += 1;
			startStage(action, ready);
		},
		else => unreachable,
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

/// click: puts the game's cursor at the point, then presses and lets go of the
/// button, each for a frame in which the game takes input. The game clicks when
/// the button goes up, where it went down.
fn clickStep(action: *core.Action) callconv(.c) core.StepResult {
	if (timedOut(action))
		return .done;
	const button: usize = @intCast(action.values[click_button]);
	switch (action.stage) {
		ready => if (isReady(action)) {
			if (action.count == 1)
				return finish(action);
			input.takeMouse(action.values[click_x], action.values[click_y]);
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
			action.count = 1;
			startStage(action, ready);
		},
		else => unreachable,
	}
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
