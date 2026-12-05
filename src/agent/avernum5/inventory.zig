//! equip, unequip and use_item: a party member's items, through the game's own
//! routines, as the inventory screen and the quick use buttons call them.
//!
//! The screen equips the item held on the cursor (0x40F8B2) and takes an
//! equipped item off onto the cursor (0x40FE63); equip and unequip do the same
//! with the pack in place of the cursor. The screen's sun button (0x40F7F3) and
//! the quick use buttons (0x45167E) use an item with one routine, which
//! use_item calls for an item in the pack or in a quick use slot.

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

/// Calls the game's routine that uses an item or casts a spell (0x4401C0),
/// which takes the item's place among the member's items in EBX, -1 for a
/// spell, and on the stack the member's record, where the ability comes from
/// and the ability, and pops them.
fn useRoutine() callconv(.naked) void {
	asm volatile (
		\\pushl %%ebx
		\\movl 8(%%esp), %%ebx
		\\pushl 20(%%esp)
		\\pushl 20(%%esp)
		\\pushl 20(%%esp)
		\\movl $0x4401C0, %%eax
		\\calll *%%eax
		\\popl %%ebx
		\\retl
	);
}

const Equip = *const fn (record: usize, item: *const Item, replaced: *Item) callconv(.c) u8;
const Pack = *const fn (record: usize, item: *const Item) callconv(.c) u8;
const Use = *const fn (place: u32, record: usize, source: i32, ability: i32) callconv(.c) void;

/// The use routine's place for a spell, which no item holds.
pub const no_item: u32 = 0xFFFFFFFF;
/// What the use routine is told the ability comes from: an item, or a spell
/// cast from the spell screen or a quick spell button (0x41ECD5, 0x4141A1).
pub const from_item = -1;
pub const from_spell = 1;

/// Calls an ability as the use routine does for the item in a slot among the
/// member's items, or for a spell with no_item.
pub fn useAbility(slot: u32, record: usize, source: i32, ability: i32) void {
	const use: Use = @ptrCast(&useRoutine);
	use(slot, record, source, ability);
}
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
/// The item's place among the member's items: 0 to 12 equipped, 13 to 16 for quick use, then the pack.
const place = 4;
const used = 5;
/// The party member that use_item's item is for, or -1.
const target = 7;

/// The name of the item that use_item uses, copied before the game uses it up.
var used_name: [40]u8 = undefined;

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
	const source = game.memberItem(index, @intCast(action.values[place]));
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
	const source = game.memberItem(index, @intCast(action.values[place]));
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

/// The screen in which the game asks which party member an item or a spell is
/// for, and takes the keys 1 to 4 for them (0x455D39).
const screen_friendly_target = 2;

/// use_item: uses the item, answers the game's question of whom it is for
/// when the request names a target, and waits until the game takes input
/// again, as after a potion's effect.
fn useStep(action: *core.Action) callconv(.c) core.StepResult {
	if (actions.timedOut(action))
		return .done;
	switch (action.values[used]) {
		0 => {
			if (!actions.isReady(action))
				return .wait;
			const index: usize = @intCast(action.values[member]);
			const item = game.memberItem(index, @intCast(action.values[place]));
			const name = item.name();

			used_name = @splat(0);
			@memcpy(used_name[0..name.len], name);
			useAbility(@intCast(action.values[place]), game.creature(index).address, from_item, item.ability());
			action.values[used] = 1;
			actions.waitAgain(action);
		},
		1 => if (actions.isReady(action)) {
			if (game.screen.* != screen_friendly_target or action.values[target] < 0)
				return finishUse(action);
			action.values[used] = 2;
		},
		else => if (actions.pressKey(action, .{ .code = 0x02 + @as(u8, @intCast(action.values[target])) }))
			return finishUse(action),
	}
	return .wait;
}

fn finishUse(action: *core.Action) core.StepResult {
	action.out.key("used");
	action.out.string(used_name[0 .. std.mem.findScalar(u8, &used_name, 0) orelse used_name.len]);
	return actions.finish(action);
}

/// Checks the member and the item that the request names by a key, among
/// count items from first; returns the member and the item's place, or null
/// after writing why they won't do.
fn requestedItem(action: *core.Action, key: []const u8, first: usize, count: usize, area: []const u8) ?struct { member: usize, place: usize } {
	const request = action.request;
	const index = request.int(request.get(0, "member"), -1);
	const number = request.int(request.get(0, key), -1);

	if (index < 0 or index >= game.party_slots or !game.inParty(@intCast(index))) {
		core.fail(action, "member must be the slot of a party member who is alive");
		return null;
	}
	if (number < 0 or number >= count or !game.memberItem(@intCast(index), first + @as(usize, @intCast(number))).exists()) {
		const message: [:0]const u8 = std.mem.printSentinel(&action.text, "{s} must be the slot of an item in the member's {s}, as the state lists them", .{ key, area }, 0) catch "the slot must hold an item";
		core.fail(action, message);
		return null;
	}
	if (game.mode.* != game.mode_world and game.mode.* != game.mode_combat) {
		core.fail(action, "there is no game to change items in");
		return null;
	}
	if (game.screen.* != 0) {
		core.fail(action, "a screen is open over the world; answer or close it first");
		return null;
	}
	if (game.mode.* == game.mode_combat and game.acting.* != index) {
		core.fail(action, "in combat only the party member whose turn it is can do this");
		return null;
	}
	return .{ .member = @intCast(index), .place = first + @as(usize, @intCast(number)) };
}

fn begin(action: *core.Action, requested: anytype, step: *const fn (*core.Action) callconv(.c) core.StepResult) void {
	action.values[member] = @intCast(requested.member);
	action.values[place] = @intCast(requested.place);
	action.values[used] = 0;
	actions.begin(action, step);
}

pub fn beginEquip(action: *core.Action) bool {
	const requested = requestedItem(action, "slot", game.first_pack_slot, game.pack_slots, "pack") orelse return false;
	const item = game.memberItem(requested.member, requested.place);
	if (item.equipmentSlot() == null) {
		const message: [:0]const u8 = std.mem.printSentinel(&action.text, "{s} isn't worn or wielded", .{item.name()}, 0) catch "that item isn't worn or wielded";
		core.fail(action, message);
		return false;
	}
	begin(action, requested, &equipStep);
	return true;
}

pub fn beginUnequip(action: *core.Action) bool {
	const requested = requestedItem(action, "slot", 0, game.equipment_slots, "equipment") orelse return false;
	begin(action, requested, &unequipStep);
	return true;
}

pub fn beginUseItem(action: *core.Action) bool {
	const quick = action.request.get(0, "quick") >= 0;
	const requested = (if (quick)
		requestedItem(action, "quick", game.first_quick_slot, game.quick_slots, "quick use slots")
	else
		requestedItem(action, "slot", game.first_pack_slot, game.pack_slots, "pack")) orelse return false;
	const item = game.memberItem(requested.member, requested.place);
	if (item.ability() < 0) {
		const message: [:0]const u8 = std.mem.printSentinel(&action.text, "{s} can't be used", .{item.name()}, 0) catch "that item can't be used";
		core.fail(action, message);
		return false;
	}
	const target_token = action.request.get(0, "target");
	const receiver = action.request.int(target_token, -1);
	if (target_token >= 0 and (receiver < 0 or receiver > 3 or !game.inParty(@intCast(receiver)))) {
		core.fail(action, "target must be the slot of a party member who is alive, 0 to 3");
		return false;
	}
	begin(action, requested, &useStep);
	action.values[target] = receiver;
	return true;
}
