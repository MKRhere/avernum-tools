//! The agent's backend for Avernum 5 v1.0.1 (2008).
//!
//! The game's main loop (0x42C850) polls for messages without waiting: it
//! handles one per pass, and when there is none and the game is active it runs
//! one frame (0x454110), which reads the input and does everything else. The
//! backend redirects the loop's call of the frame function to a function of its
//! own, which records what changed for the events request (events.zig), gives
//! the core a turn and then runs the frame. The core so gets a turn before
//! every frame, when the game's state is consistent; the game has no other
//! loop, so it is never somewhere the core can't reach.
//!
//! The loop holds PeekMessageW in a register, so replacing that import, as the
//! Avernum 3 backend replaces GetMessageA, would have no effect.
//!
//! The function also puts in the agent's input hook (input.zig) on its first
//! turn, and takes it out before the agent unloads, both between frames.

const std = @import("std");
const common = @import("common");
const core = @import("root");
const act = @import("act.zig");
const actions = @import("actions.zig");
const events = @import("events.zig");
const game = @import("game.zig");
const input = @import("input.zig");
const inventory = @import("inventory.zig");
const items = @import("items.zig");
const map = @import("map.zig");
const quests = @import("quests.zig");
const saves = @import("saves.zig");
const shop = @import("shop.zig");
const skills = @import("skills.zig");
const spells = @import("spells.zig");
const state = @import("state.zig");
const directx = common.directx;
const json = common.json;
const windows = common.windows;

/// The main loop's call of the frame function: call 0x454110.
const frame_call = 0x42CB9B;
const frame_call_code = [_]u8{ 0xE8, 0x70, 0x75, 0x02, 0x00 };
const frame_function = 0x454110;

/// The game's main window, once it has made it.
const main_window: *const ?windows.HWND = @ptrFromInt(0x5592A0);
/// The offscreen surface that the game draws each frame into before it puts the frame on the screen.
const frame_surface: *const ?*anyopaque = @ptrFromInt(0x559294);

/// Points the main loop's call of the frame function at target. The call's
/// four-byte operand is written in one store, within one cache line, so the
/// game's thread never runs half a change.
fn setFrameCall(target: usize) void {
	const operand: *align(1) volatile u32 = @ptrFromInt(frame_call + 1);
	var protection: windows.DWORD = undefined;

	_ = windows.VirtualProtect(@ptrFromInt(frame_call), frame_call_code.len, windows.PAGE_EXECUTE_READWRITE, &protection);
	operand.* = @truncate(target -% (frame_call + frame_call_code.len));
	_ = windows.VirtualProtect(@ptrFromInt(frame_call), frame_call_code.len, protection, &protection);
	_ = windows.FlushInstructionCache(windows.GetCurrentProcess(), @ptrFromInt(frame_call), frame_call_code.len);
}

/// Runs in place of the frame function, on the game's thread.
fn frame() callconv(.c) void {
	const run_frame: *const fn () callconv(.c) void = @ptrFromInt(frame_function);

	if (core.agent_unloading() != 0) {
		input.unhook();
		setFrameCall(frame_function);
		run_frame();
		// The last thing this function does: the pipe thread may now unload the DLL.
		core.agent_released();
		return;
	}
	input.hook();
	events.record();
	core.agent_turn();
	run_frame();
}

fn check() callconv(.c) ?[*:0]const u8 {
	const code: *const [frame_call_code.len]u8 = @ptrFromInt(frame_call);

	if (!std.mem.eql(u8, code, &frame_call_code))
		return "the game's main loop is not what the agent expects";
	if (main_window.* == null)
		return "the game's main window doesn't exist yet";
	return null;
}

fn start() callconv(.c) void {
	setFrameCall(@intFromPtr(&frame));
}

/// The game's loop runs frames without waiting, so it comes to the hook by itself.
fn wake() callconv(.c) void {}

/// The value of a pixel's colour channel, scaled to 8 bits.
fn channel(pixel: u32, mask: u32) u8 {
	if (mask == 0)
		return 0;
	const shift: u5 = @intCast(@ctz(mask));
	const maximum = mask >> shift;
	return @intCast(((pixel & mask) >> shift) * 255 / maximum);
}

/// screenshot: the frame the game last drew, as pixels in blue, green, red order.
fn screenshotStep(action: *core.Action) callconv(.c) core.StepResult {
	const source = frame_surface.* orelse {
		core.fail(action, "the game hasn't set up its screen yet");
		return .done;
	};
	const lock: directx.surface.Lock = @ptrFromInt(directx.method(source, directx.surface.lock));
	const unlock: directx.surface.Unlock = @ptrFromInt(directx.method(source, directx.surface.unlock));
	var desc = std.mem.zeroes(directx.surface.Desc);

	desc.size = @sizeOf(directx.surface.Desc);
	if (!directx.succeeded(lock(source, null, &desc, directx.surface.lock_wait | directx.surface.lock_read_only, null))) {
		core.fail(action, "the game's screen can't be read now");
		return .done;
	}
	defer _ = unlock(source, desc.surface);
	const format = desc.pixel_format;
	if (format.bit_count != 16 or desc.surface == null) {
		core.fail(action, "the game's screen isn't in the 16-bit format the agent reads");
		return .done;
	}
	const width: usize = desc.width;
	const height: usize = desc.height;
	const bgr = std.heap.c_allocator.alloc(u8, width * height * 3) catch {
		core.fail(action, "not enough memory for the screenshot");
		return .done;
	};
	defer std.heap.c_allocator.free(bgr);
	const pixels: [*]const u8 = @ptrCast(desc.surface.?);

	for (0..height) |y| {
		const row: [*]align(1) const u16 = @ptrCast(pixels + y * @as(usize, @intCast(desc.pitch)));
		for (0..width) |x| {
			const pixel: u32 = row[x];
			const out = bgr[(y * width + x) * 3 ..][0..3];
			out[0] = channel(pixel, format.blue_mask);
			out[1] = channel(pixel, format.green_mask);
			out[2] = channel(pixel, format.red_mask);
		}
	}
	var encoded: json.Buffer = .{};
	defer encoded.free();
	encoded.base64(bgr);
	action.out.key("width");
	action.out.int(@intCast(width));
	action.out.key("height");
	action.out.int(@intCast(height));
	action.out.key("pixels");
	action.out.string(encoded.items());
	return .done;
}

fn beginScreenshot(action: *core.Action) bool {
	action.step = &screenshotStep;
	return true;
}

fn stateStep(action: *core.Action) callconv(.c) core.StepResult {
	state.write(action.out);
	return .done;
}

fn beginState(action: *core.Action) bool {
	action.step = &stateStep;
	return true;
}

fn inventoryStep(action: *core.Action) callconv(.c) core.StepResult {
	state.writeInventory(action.out, if (action.values[0] < 0) null else @intCast(action.values[0]));
	return .done;
}

fn beginInventory(action: *core.Action) bool {
	const member = action.request.int(action.request.get(0, "member"), -1);

	// A dead member's items are listed too, since the party can take them.
	if (action.request.get(0, "member") >= 0 and (member < 0 or member >= game.party_slots or !game.creature(@intCast(member)).exists())) {
		core.fail(action, "member must be the slot of a party member, 0 to 3");
		return false;
	}
	if (game.mode.* != game.mode_world and game.mode.* != game.mode_combat) {
		core.fail(action, "there is no party on the title screen");
		return false;
	}
	action.values[0] = member;
	action.step = &inventoryStep;
	return true;
}

/// Each op sets up its action, or writes "error" and returns false.
const ops = [_]struct { name: []const u8, begin: *const fn (*core.Action) bool }{
	.{ .name = "screenshot", .begin = &beginScreenshot },
	.{ .name = "state", .begin = &beginState },
	.{ .name = "inventory", .begin = &beginInventory },
	.{ .name = "map", .begin = &map.beginMap },
	.{ .name = "keys", .begin = &actions.beginKeys },
	.{ .name = "click", .begin = &actions.beginClick },
	.{ .name = "move", .begin = &actions.beginMove },
	.{ .name = "goto", .begin = &actions.beginGoto },
	.{ .name = "wait", .begin = &actions.beginWait },
	.{ .name = "get_items", .begin = &items.beginGetItems },
	.{ .name = "equip", .begin = &inventory.beginEquip },
	.{ .name = "unequip", .begin = &inventory.beginUnequip },
	.{ .name = "use_item", .begin = &inventory.beginUseItem },
	.{ .name = "give", .begin = &inventory.beginGive },
	.{ .name = "drop", .begin = &inventory.beginDrop },
	.{ .name = "spells", .begin = &spells.beginSpells },
	.{ .name = "cast", .begin = &spells.beginCast },
	.{ .name = "skills", .begin = &skills.beginSkills },
	.{ .name = "train", .begin = &skills.beginTrain },
	.{ .name = "quests", .begin = &quests.beginQuests },
	.{ .name = "buy", .begin = &shop.beginBuy },
	.{ .name = "sell", .begin = &shop.beginSell },
	.{ .name = "attack", .begin = &act.beginAttack },
	.{ .name = "fire", .begin = &act.beginFire },
	.{ .name = "talk", .begin = &act.beginTalk },
	.{ .name = "use", .begin = &act.beginUse },
	.{ .name = "saves", .begin = &saves.beginSaves },
	.{ .name = "save", .begin = &saves.beginSave },
	.{ .name = "load", .begin = &saves.beginLoad },
};

fn begin(action: *core.Action) callconv(.c) c_int {
	var op_buffer: [32]u8 = undefined;
	const length = action.request.string(action.request.get(0, "op"), &op_buffer);

	if (length < 0) {
		core.fail(action, "the request has no op");
		return 0;
	}
	const op = op_buffer[0..@intCast(length)];
	for (ops) |entry| {
		if (std.mem.eql(u8, op, entry.name))
			return @intFromBool(entry.begin(action));
	}
	const message: [:0]const u8 = std.mem.printSentinel(&action.text, "unknown op: {s}", .{op}, 0) catch "unknown op";
	core.fail(action, message);
	return 0;
}

pub const backend = core.Backend{
	.check = &check,
	.start = &start,
	.wake = &wake,
	.begin = &begin,
};
