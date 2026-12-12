//! Avernum 5's saved games, through the game's own routines.
//!
//! The game keeps 20 slots, each a folder "Save0" to "Save19" in "Avernum 5
//! Saved Games" in the user's documents. Slot 18 holds the quick save (F3) and
//! slot 19 the autosave, which the game writes by itself from time to time.

const std = @import("std");
const common = @import("common");
const core = @import("root");
const actions = @import("actions.zig");
const game = @import("game.zig");

const slot_count = 20;
/// The first of the slots that only the game's own quick save and autosave use.
const quicksave_slot = 18;
const max_name = 39;

/// The start of a slot's header, as the save screen shows it.
const Header = extern struct {
	name: [40]u8,
	area: [46]u8,
};

/// The headers of the slots, which read_headers fills; null for an empty slot.
const headers: *const [slot_count]?*const Header = @ptrFromInt(0x559198);
const read_headers: *const fn () callconv(.c) void = @ptrFromInt(0x425910);
/// Fills the header of the next save: the default name, the area and the date.
const fill_header: *const fn () callconv(.c) void = @ptrFromInt(0x424280);
/// Puts a small picture of the screen in the header of the next save.
const take_picture: *const fn () callconv(.c) void = @ptrFromInt(0x424350);
/// Loads a slot, from the title screen or during a game.
const load_game: *const fn (c_int) callconv(.c) void = @ptrFromInt(0x416620);

/// Calls the game's save routine (0x424470), which takes the name in EDX and
/// the slot in CX, with its arguments as a C function's. The routine keeps the
/// registers that C functions keep and returns to the caller. The type must
/// say that it returns: Zig calls it directly and trusts its own type.
fn saveRoutine() callconv(.naked) void {
	asm volatile (
		\\movl 4(%%esp), %%edx
		\\movl 8(%%esp), %%ecx
		\\movl $0x424470, %%eax
		\\jmpl *%%eax
	);
}

/// Saves the game to a slot, as the game's quick save does (0x424440).
fn saveGame(name: [*:0]const u8, slot: u32) void {
	const save: *const fn ([*:0]const u8, u32) callconv(.c) void = @ptrCast(&saveRoutine);

	fill_header();
	take_picture();
	save(name, slot);
}

fn writeSlot(action: *core.Action, slot: usize) void {
	const header = headers[slot] orelse return;
	var name: game.Text = undefined;
	var area: game.Text = undefined;

	action.out.key("slot");
	action.out.int(@intCast(slot));
	action.out.key("name");
	action.out.string(common.text.fromGame(&header.name, &name));
	action.out.key("area");
	action.out.string(common.text.fromGame(&header.area, &area));
}

/// saves: the slots that hold a game.
fn savesStep(action: *core.Action) callconv(.c) core.StepResult {
	read_headers();
	action.out.key("saves");
	action.out.arrayBegin();
	for (0..slot_count) |slot| {
		if (headers[slot] == null)
			continue;
		action.out.objectBegin();
		writeSlot(action, slot);
		action.out.objectEnd();
	}
	action.out.arrayEnd();
	return .done;
}

pub fn beginSaves(action: *core.Action) bool {
	action.step = &savesStep;
	return true;
}

// save: the slot in action.values[3], and the name in action.text.
const save_slot = 3;

fn saveStep(action: *core.Action) callconv(.c) core.StepResult {
	if (actions.timedOut(action))
		return .done;
	if (!actions.isReady(action))
		return .wait;
	const slot: usize = @intCast(action.values[save_slot]);
	if (game.mode.* != game.mode_world or game.screen.* != 0) {
		core.fail(action, "the game can only save in the world, with no screen open");
		return actions.finish(action);
	}
	saveGame(@ptrCast(&action.text), @intCast(slot));
	read_headers();
	if (headers[slot] == null) {
		core.fail(action, "the game didn't save; the log may say why");
		return actions.finish(action);
	}
	writeSlot(action, slot);
	return actions.finish(action);
}

pub fn beginSave(action: *core.Action) bool {
	const request = action.request;
	const name_token = request.get(0, "name");
	const slot_token = request.get(0, "slot");

	if (game.mode.* == game.mode_combat) {
		core.fail(action, "the game can't save during combat");
		return false;
	}
	if (game.mode.* != game.mode_world) {
		core.fail(action, "there is no game to save");
		return false;
	}
	if (game.screen.* != 0) {
		core.fail(action, "a screen is open over the world; answer or close it first");
		return false;
	}
	if (game.carried_item.* >= 0) {
		core.fail(action, "the party holds an item on the cursor; put it down first");
		return false;
	}
	read_headers();
	var slot: c_int = -1;
	if (slot_token >= 0) {
		slot = request.int(slot_token, -1);
		if (slot < 0 or slot >= quicksave_slot) {
			core.fail(action, "slot must be 0 to 17; 18 and 19 are the game's quick save and autosave");
			return false;
		}
	} else {
		for (0..quicksave_slot) |index| {
			if (headers[index] == null) {
				slot = @intCast(index);
				break;
			}
		}
		if (slot < 0) {
			core.fail(action, "every slot from 0 to 17 holds a game; give a slot to save over");
			return false;
		}
	}
	action.text = @splat(0);
	if (name_token >= 0) {
		var requested: [256]u8 = undefined;
		const length = request.string(name_token, &requested);
		if (length <= 0) {
			core.fail(action, "name must be a string of 1 to 39 characters");
			return false;
		}
		// The game keeps the name in Windows-1252, in 40 bytes with the terminating zero.
		_ = common.text.toGame(requested[0..@intCast(length)], action.text[0 .. max_name + 1]);
	} else {
		@memcpy(action.text[0.."Saved Game".len], "Saved Game");
	}
	action.values[save_slot] = slot;
	actions.begin(action, &saveStep);
	return true;
}

// load: action.values from 3 on.
const load_slot = 3;
const loaded = 4;

fn loadStep(action: *core.Action) callconv(.c) core.StepResult {
	if (actions.timedOut(action))
		return .done;
	if (action.values[loaded] == 0) {
		if (!actions.isReady(action))
			return .wait;
		load_game(action.values[load_slot]);
		action.values[loaded] = 1;
		actions.waitAgain(action);
		return .wait;
	}
	if (!actions.isReady(action))
		return .wait;
	writeSlot(action, @intCast(action.values[load_slot]));
	return actions.finish(action);
}

pub fn beginLoad(action: *core.Action) bool {
	const slot = action.request.int(action.request.get(0, "slot"), -1);

	if (slot < 0 or slot >= slot_count) {
		core.fail(action, "slot must be 0 to 19");
		return false;
	}
	read_headers();
	if (headers[@intCast(slot)] == null) {
		core.fail(action, "that slot holds no game");
		return false;
	}
	action.values[load_slot] = slot;
	action.values[loaded] = 0;
	actions.begin(action, &loadStep);
	return true;
}
