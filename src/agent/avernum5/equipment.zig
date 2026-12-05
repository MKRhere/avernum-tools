//! equip and unequip: move items between a party member's pack and their
//! equipment through the game's own routines, as the inventory screen does.
//!
//! The screen equips the item held on the cursor (0x40F8B2) and takes an
//! equipped item off onto the cursor (0x40FE63); these actions do the same
//! with the pack in place of the cursor.

const std = @import("std");
const core = @import("root");
const actions = @import("actions.zig");
const game = @import("game.zig");

const Item = [0x44]u8;

/// Calls the game's routine that equips an item (0x446FD0), which takes the
/// member's record in EAX, the item itself on the stack and a pointer that
/// gets the item it replaced, and pops them. In combat it puts the replaced
/// item in the pack itself and charges 1 action point. The routine keeps the
/// registers that C functions keep.
fn equipRoutine() callconv(.naked) void {
	asm volatile (
		\\pushl %%esi
		\\pushl %%edi
		\\movl 20(%%esp), %%eax
		\\pushl %%eax
		\\movl 20(%%esp), %%esi
		\\subl $0x44, %%esp
		\\movl %%esp, %%edi
		\\movl $0x11, %%ecx
		\\rep movsl
		\\movl 0x54(%%esp), %%eax
		\\movl $0x446FD0, %%ecx
		\\calll *%%ecx
		\\popl %%edi
		\\popl %%esi
		\\retl
	);
}

/// Calls the game's routine that puts an item in a member's pack (0x446AF0),
/// which takes the member's record in EBX and the item itself on the stack,
/// and pops it.
fn packRoutine() callconv(.naked) void {
	asm volatile (
		\\pushl %%ebx
		\\pushl %%esi
		\\pushl %%edi
		\\movl 16(%%esp), %%ebx
		\\movl 20(%%esp), %%esi
		\\subl $0x44, %%esp
		\\movl %%esp, %%edi
		\\movl $0x11, %%ecx
		\\rep movsl
		\\movl $0x446AF0, %%eax
		\\calll *%%eax
		\\popl %%edi
		\\popl %%esi
		\\popl %%ebx
		\\retl
	);
}

const Equip = *const fn (record: usize, item: *const Item, replaced: *Item) callconv(.c) u8;
const Pack = *const fn (record: usize, item: *const Item) callconv(.c) u8;
/// Brings a member up to date after an item comes off (0x447190).
const unequipped: *const fn (record: usize) callconv(.winapi) void = @ptrFromInt(0x447190);

/// The party's portraits, which the game redraws where these are set.
const redraw_portraits: *volatile [4]u8 = @ptrFromInt(0x55942C);

fn itemBytes(item: game.Item) *Item {
	return @ptrFromInt(item.address);
}

fn clear(item: game.Item) void {
	@as(*align(1) i16, @ptrFromInt(item.address)).* = -1;
}

// action.values from 3 on.
const member = 3;
const slot = 4;

fn writeItem(action: *core.Action, key: []const u8, bytes: *const Item) void {
	const item = game.Item{ .address = @intFromPtr(bytes) };
	if (!item.exists())
		return;
	action.out.key(key);
	action.out.string(item.name());
}

fn equipStep(action: *core.Action) callconv(.c) core.StepResult {
	if (actions.timedOut(action))
		return .done;
	if (!actions.isReady(action))
		return .wait;
	const index: usize = @intCast(action.values[member]);
	const source = game.memberItem(index, game.first_pack_slot + @as(usize, @intCast(action.values[slot])));
	const equip: Equip = @ptrCast(&equipRoutine);
	const item: Item = itemBytes(source).*;
	var replaced: Item = undefined;

	@as(*align(1) i16, @ptrCast(&replaced)).* = -1;
	if (equip(game.creature(index).address, &item, &replaced) == 0) {
		core.fail(action, "the game didn't equip it; the log says why");
		return actions.finish(action);
	}
	// Outside combat the game hands back the item it replaced, which takes the place the new one left.
	itemBytes(source).* = replaced;
	if (index < redraw_portraits.len)
		redraw_portraits[index] = 1;
	writeItem(action, "equipped", &item);
	writeItem(action, "replaced", &replaced);
	return actions.finish(action);
}

fn unequipStep(action: *core.Action) callconv(.c) core.StepResult {
	if (actions.timedOut(action))
		return .done;
	if (!actions.isReady(action))
		return .wait;
	const index: usize = @intCast(action.values[member]);
	const source = game.memberItem(index, @intCast(action.values[slot]));
	const pack: Pack = @ptrCast(&packRoutine);
	const item: Item = itemBytes(source).*;

	if (pack(game.creature(index).address, &item) == 0) {
		core.fail(action, "the pack has no room for it");
		return actions.finish(action);
	}
	clear(source);
	unequipped(game.creature(index).address);
	if (index < redraw_portraits.len)
		redraw_portraits[index] = 1;
	writeItem(action, "unequipped", &item);
	return actions.finish(action);
}

/// Checks the member and the slot in the request; null after writing why they won't do.
fn requestedItem(action: *core.Action, first: usize, count: usize, what: []const u8) ?struct { member: usize, slot: usize } {
	const request = action.request;
	const index = request.int(request.get(0, "member"), -1);
	const number = request.int(request.get(0, "slot"), -1);

	if (index < 0 or index >= game.party_slots or !game.inParty(@intCast(index))) {
		core.fail(action, "member must be the slot of a party member who is alive");
		return null;
	}
	if (number < 0 or number >= count or !game.memberItem(@intCast(index), first + @as(usize, @intCast(number))).exists()) {
		const message: [:0]const u8 = std.mem.printSentinel(&action.text, "slot must be the slot of an item in the member's {s}, as the state lists them", .{what}, 0) catch "slot must hold an item";
		core.fail(action, message);
		return null;
	}
	if (game.mode.* != game.mode_world and game.mode.* != game.mode_combat) {
		core.fail(action, "there is no game to change equipment in");
		return null;
	}
	if (game.screen.* != 0) {
		core.fail(action, "a screen is open over the world; answer or close it first");
		return null;
	}
	if (game.mode.* == game.mode_combat and game.acting.* != index) {
		core.fail(action, "in combat only the party member whose turn it is can change equipment");
		return null;
	}
	return .{ .member = @intCast(index), .slot = @intCast(number) };
}

pub fn beginEquip(action: *core.Action) bool {
	const requested = requestedItem(action, game.first_pack_slot, game.pack_slots, "pack") orelse return false;
	const item = game.memberItem(requested.member, game.first_pack_slot + requested.slot);
	if (item.equipmentSlot() == null) {
		const message: [:0]const u8 = std.mem.printSentinel(&action.text, "{s} isn't worn or wielded", .{item.name()}, 0) catch "that item isn't worn or wielded";
		core.fail(action, message);
		return false;
	}
	action.values[member] = @intCast(requested.member);
	action.values[slot] = @intCast(requested.slot);
	actions.begin(action, &equipStep);
	return true;
}

pub fn beginUnequip(action: *core.Action) bool {
	const requested = requestedItem(action, 0, game.equipment_slots, "equipment") orelse return false;
	action.values[member] = @intCast(requested.member);
	action.values[slot] = @intCast(requested.slot);
	actions.begin(action, &unequipStep);
	return true;
}
