//! equip, unequip, use_item, give and drop: a party member's items, through the
//! game's own routines, as the inventory screen and the quick use buttons call
//! them.
//!
//! The screen equips the item held on the cursor (0x40F8B2) and takes an
//! equipped item off onto the cursor (0x40FE63); equip and unequip do the same
//! with the pack in place of the cursor. The screen's sun button (0x40F7F3) and
//! the quick use buttons (0x45167E) use an item with one routine, which
//! use_item calls for an item in the pack or in a quick use slot. The screen
//! gives the item on the cursor to the member whose portrait is clicked
//! (0x40EC20), and drops it when the On Ground area is clicked (0x40F09A);
//! give and drop do the same with an item from the pack.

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

/// Calls the game's routine that puts an item on the ground (0x437730), at a
/// point or on the free spot nearest it, which takes on the stack the item
/// itself, the level, a flag that the inventory screen sets for the ground and
/// clears for a container, and the point in 256ths of a tile. The routine
/// keeps the registers that C functions keep.
fn groundRoutine() callconv(.naked) void {
	asm volatile (
		\\pushl %%esi
		\\pushl %%edi
		\\pushl 28(%%esp)
		\\pushl 28(%%esp)
		\\pushl 28(%%esp)
		\\pushl 28(%%esp)
		\\movl 28(%%esp), %%esi
		\\subl $0x44, %%esp
		\\movl %%esp, %%edi
		\\movl $0x11, %%ecx
		\\rep movsl
		\\movl $0x437730, %%eax
		\\calll *%%eax
		\\addl $0x54, %%esp
		\\popl %%edi
		\\popl %%esi
		\\retl
	);
}

/// Calls the game's test of whether an item is a stack, whose charges are a
/// count of items (0x436580), which takes the item in EDX and answers in AX.
fn stackRoutine() callconv(.naked) void {
	asm volatile (
		\\movl 4(%%esp), %%edx
		\\movl $0x436580, %%eax
		\\calll *%%eax
		\\retl
	);
}

const Equip = *const fn (record: usize, item: *const Item, replaced: *Item) callconv(.c) u8;
const Pack = *const fn (record: usize, item: *const Item) callconv(.c) u8;
const Ground = *const fn (item: *const Item, level: i32, flag: i32, x: i32, y: i32) callconv(.c) u8;
const Stack = *const fn (item: *const Item) callconv(.c) i16;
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
/// The party member that use_item's item is for, or -1; and the one who gets give's item.
const target = 7;
/// How many of a stack give and drop move, or 0 for the whole item.
const count = 8;

/// The name of the item that use_item uses, read before the game uses it up, with a terminating zero.
var used_name: game.Text = undefined;

fn writeItem(action: *core.Action, key: []const u8, bytes: *const Item) void {
	const item = game.Item{ .address = @intFromPtr(bytes) };
	var name: game.Text = undefined;
	if (!item.exists())
		return;
	action.out.key(key);
	action.out.string(item.name(&name));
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

			_ = item.name(&used_name);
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
	action.out.string(std.mem.sliceTo(&used_name, 0));
	return actions.finish(action);
}

fn setCharges(item: *Item, charges: c_int) void {
	@as(*align(1) i16, @ptrCast(&item[0x40])).* = @intCast(charges);
}

/// What give and drop move: the whole item, or part of a stack.
fn portion(action: *const core.Action, source: game.Item) Item {
	var item: Item = itemBytes(source).*;
	if (action.values[count] > 0)
		setCharges(&item, action.values[count]);
	return item;
}

/// Takes what give or drop moved out of the pack.
fn takePortion(action: *const core.Action, source: game.Item) void {
	if (action.values[count] > 0)
		setCharges(itemBytes(source), source.charges() - action.values[count])
	else
		clear(source);
}

fn redraw(index: usize) void {
	if (index < redraw_portraits.len)
		redraw_portraits[index] = 1;
}

fn writePortion(action: *core.Action, key: []const u8, item: *const Item) void {
	writeItem(action, key, item);
	if (action.values[count] > 0) {
		action.out.key("count");
		action.out.int(action.values[count]);
	}
}

fn giveStep(action: *core.Action) callconv(.c) core.StepResult {
	if (actions.timedOut(action))
		return .done;
	if (!actions.isReady(action))
		return .wait;
	const index: usize = @intCast(action.values[member]);
	const receiver: usize = @intCast(action.values[target]);
	const source = game.memberItem(index, @intCast(action.values[place]));
	const item = portion(action, source);
	const pack: Pack = @ptrCast(&packRoutine);
	var name: game.Text = undefined;

	if (pack(game.creature(receiver).address, &item) == 0) {
		const message: [:0]const u8 = std.mem.printSentinel(&action.text, "{s} has no room for it", .{game.creature(receiver).name(&name)}, 0) catch "the receiver has no room for it";
		core.fail(action, message);
		return actions.finish(action);
	}
	takePortion(action, source);
	redraw(index);
	redraw(receiver);
	writePortion(action, "given", &item);
	action.out.key("to");
	action.out.string(game.creature(receiver).name(&name));
	return actions.finish(action);
}

/// A member's point on the map in 256ths of a tile, where the inventory screen drops their items (0x40F076).
fn point(index: usize) [2]i32 {
	const address = game.creature(index).address;
	return .{ @as(*const volatile i32, @ptrFromInt(address + 0x28)).*, @as(*const volatile i32, @ptrFromInt(address + 0x2C)).* };
}

/// The flag that the inventory screen passes to the ground routine for the ground, not a container.
const on_ground = 1;

fn dropStep(action: *core.Action) callconv(.c) core.StepResult {
	if (actions.timedOut(action))
		return .done;
	if (!actions.isReady(action))
		return .wait;
	const index: usize = @intCast(action.values[member]);
	const source = game.memberItem(index, @intCast(action.values[place]));
	const item = portion(action, source);
	const ground: Ground = @ptrCast(&groundRoutine);
	const at = point(index);

	if (ground(&item, game.level.*, on_ground, at[0], at[1]) == 0) {
		core.fail(action, "the game can't drop any more items here");
		return actions.finish(action);
	}
	takePortion(action, source);
	redraw(index);
	writePortion(action, "dropped", &item);
	return actions.finish(action);
}

/// Whether an item is a stack, whose charges count its items.
pub fn isStack(item: game.Item) bool {
	const stack: Stack = @ptrCast(&stackRoutine);
	return stack(itemBytes(item)) != 0;
}

/// The part of a stack that the request's count names, or 0 for the whole
/// item; or null after writing why it won't do.
fn requestedCount(action: *core.Action, source: game.Item) ?c_int {
	const token = action.request.get(0, "count");
	if (token < 0)
		return 0;
	const number = action.request.int(token, -1);
	if (!isStack(source)) {
		var name: game.Text = undefined;
		const message: [:0]const u8 = std.mem.printSentinel(&action.text, "count is for a stack, and {s} isn't one", .{source.name(&name)}, 0) catch "count is for a stack";
		core.fail(action, message);
		return null;
	}
	if (number < 1 or number > source.charges()) {
		const message: [:0]const u8 = std.mem.printSentinel(&action.text, "count must be from 1 to {d}", .{source.charges()}, 0) catch "count must be within the stack";
		core.fail(action, message);
		return null;
	}
	return if (number == source.charges()) 0 else number;
}

/// Checks the member and the item that the request names by a key, among
/// the slots from first; returns the member and the item's place, or null
/// after writing why they won't do.
fn requestedItem(action: *core.Action, key: []const u8, first: usize, slots: usize, area: []const u8) ?struct { member: usize, place: usize } {
	const request = action.request;
	const index = request.int(request.get(0, "member"), -1);
	const number = request.int(request.get(0, key), -1);

	if (index < 0 or index >= game.party_slots or !game.inParty(@intCast(index))) {
		core.fail(action, "member must be the slot of a party member who is alive");
		return null;
	}
	if (number < 0 or number >= slots or !game.memberItem(@intCast(index), first + @as(usize, @intCast(number))).exists()) {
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
		var name: game.Text = undefined;
		const message: [:0]const u8 = std.mem.printSentinel(&action.text, "{s} isn't worn or wielded", .{item.name(&name)}, 0) catch "that item isn't worn or wielded";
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
		var name: game.Text = undefined;
		const message: [:0]const u8 = std.mem.printSentinel(&action.text, "{s} can't be used", .{item.name(&name)}, 0) catch "that item can't be used";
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

pub fn beginGive(action: *core.Action) bool {
	const requested = requestedItem(action, "slot", game.first_pack_slot, game.pack_slots, "pack") orelse return false;
	const receiver = action.request.int(action.request.get(0, "to"), -1);

	if (receiver < 0 or receiver >= game.party_slots or receiver == requested.member or !game.inParty(@intCast(receiver))) {
		core.fail(action, "to must be the slot of another party member who is alive");
		return false;
	}
	const amount = requestedCount(action, game.memberItem(requested.member, requested.place)) orelse return false;
	begin(action, requested, &giveStep);
	action.values[target] = receiver;
	action.values[count] = amount;
	return true;
}

pub fn beginDrop(action: *core.Action) bool {
	const requested = requestedItem(action, "slot", game.first_pack_slot, game.pack_slots, "pack") orelse return false;
	const amount = requestedCount(action, game.memberItem(requested.member, requested.place)) orelse return false;

	begin(action, requested, &dropStep);
	action.values[count] = amount;
	return true;
}
