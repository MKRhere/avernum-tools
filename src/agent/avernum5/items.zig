//! get_items: picks up items through the game's own inventory screen.
//!
//! The g key opens the inventory of the party member who acts, with the items
//! in their reach in the On Ground area, where the keys 1 to 4 switch to
//! another member's. The keys a to l there take the item in that box of the
//! area straight into the pack (0x456000), where a click would only pick it up
//! onto the cursor: as the player's would, coins go into the party's coins, in
//! combat it costs action points, and for an item that isn't the party's the
//! game checks for anyone who sees the theft (0x40F2A4). The action presses the
//! keys for the items it was asked for, one at a time, and closes the screen.

const std = @import("std");
const core = @import("root");
const actions = @import("actions.zig");
const game = @import("game.zig");

/// The inventory screen, which the g key opens, and searching a container too.
pub const screen_inventory = 10;
/// The party member whose inventory is open.
const inventory_member: *const volatile i16 = @ptrFromInt(0x4B3A40);
/// The items that the On Ground area offers, by their index on the ground, -1
/// after the last: those in reach, or a searched container's; the area shows
/// the first 12.
const ground_list: *const volatile [1000]i16 = @ptrFromInt(0x4B70C8);

/// Writes the items that the open inventory's On Ground area offers, with the ids that get_items takes.
pub fn writeOffered(out: anytype) void {
	out.arrayBegin();
	for (ground_list) |id| {
		if (id < 0)
			break;
		const item = game.groundItem(@intCast(id));
		var name: game.Text = undefined;
		out.objectBegin();
		out.key("id");
		out.int(id);
		out.key("name");
		out.string(item.name(&name));
		if (item.charges() > 0) {
			out.key("charges");
			out.int(item.charges());
		}
		if (item.notYours()) {
			out.key("not_yours");
			out.boolean(true);
		}
		out.objectEnd();
	}
	out.arrayEnd();
}
/// The page of the On Ground area: it shows the list from page × 10.
const ground_page: *const volatile i16 = @ptrFromInt(0x559154);
/// The On Ground area's boxes, which the keys a to l take from.
const ground_boxes = 12;

const max_items = 64;

const Reason = enum { not_yours, not_in_reach, pack_full, not_taken };

const Left = struct { id: i16, reason: Reason };

// What the action was asked for and what became of it.
var wanted: [max_items]i16 = undefined;
var wanted_count: usize = 0;
/// Whether the action takes every item in reach rather than the ones asked for.
var take_all = false;
var steal = false;
/// An item's name as UTF-8 with a terminating zero: the game's 40 bytes take at most 120.
const Name = [128]u8;

var tried: [game.ground_item_count]bool = undefined;
var picked: [max_items]Name = undefined;
var picked_count: usize = 0;
var left: [max_items]Left = undefined;
var left_count: usize = 0;

/// The name of the item being clicked, read before the game takes it and empties its entry.
var clicked_name: Name = undefined;

// action.values from 3 on, around the one that actions.pressKey uses.
const phase = 3;
const clicked_item = 4;
const box_key = 5;
/// The party member to give the items to, or -1 for the one whose inventory the g key opens.
const member = 7;
const close_tries = 8;
const max_close_tries = 3;

const opening = 0;
const switching = 1;
const choosing = 2;
const picking = 3;
const closing = 4;

fn isWanted(id: i16) bool {
	if (take_all)
		return true;
	return std.mem.findScalar(i16, wanted[0..wanted_count], id) != null;
}

fn leave(id: i16, reason: Reason) void {
	if (left_count == max_items)
		return;
	left[left_count] = .{ .id = id, .reason = reason };
	left_count += 1;
}

/// Whether a party member's pack has a free slot.
fn packHasRoom(index: usize) bool {
	for (game.first_pack_slot..game.first_pack_slot + game.pack_slots) |slot| {
		if (!game.memberItem(index, slot).exists())
			return true;
	}
	return false;
}

/// The next wanted item that the On Ground area shows and the action hasn't tried, with its box.
fn nextItem() ?struct { id: i16, box: usize } {
	if (ground_page.* != 0)
		return null;
	for (0..ground_boxes) |box| {
		const id = ground_list[box];
		if (id < 0)
			return null;
		if (!tried[@intCast(id)] and isWanted(id))
			return .{ .id = id, .box = box };
	}
	return null;
}

fn writeResults(action: *core.Action) void {
	action.out.key("member");
	action.out.int(inventory_member.*);
	action.out.key("picked_up");
	action.out.arrayBegin();
	for (picked[0..picked_count]) |*name|
		action.out.string(std.mem.sliceTo(name, 0));
	action.out.arrayEnd();
	// The items asked for that the On Ground area never offered weren't in reach.
	if (!take_all) {
		for (wanted[0..wanted_count]) |id| {
			if (!tried[@intCast(id)])
				leave(id, .not_in_reach);
		}
	}
	if (left_count != 0) {
		action.out.key("left");
		action.out.arrayBegin();
		for (left[0..left_count]) |entry| {
			const item = game.groundItem(@intCast(entry.id));
			var name: game.Text = undefined;
			action.out.objectBegin();
			action.out.key("id");
			action.out.int(entry.id);
			if (item.exists()) {
				action.out.key("name");
				action.out.string(item.name(&name));
			}
			action.out.key("reason");
			action.out.string(@tagName(entry.reason));
			action.out.objectEnd();
		}
		action.out.arrayEnd();
	}
}

fn getItemsStep(action: *core.Action) callconv(.c) core.StepResult {
	if (actions.timedOut(action))
		return .done;
	switch (action.values[phase]) {
		opening => if (actions.pressKey(action, actions.parseKey("g").?)) {
			if (game.screen.* != screen_inventory) {
				core.fail(action, "the game didn't open the inventory; the log may say why");
				return actions.finish(action);
			}
			action.values[phase] = if (action.values[member] >= 0 and action.values[member] != inventory_member.*) switching else choosing;
		},
		switching => if (actions.pressKey(action, .{ .code = 0x02 + @as(u8, @intCast(action.values[member])) })) {
			if (inventory_member.* != action.values[member]) {
				core.fail(action, "the game didn't switch to that party member's inventory");
				action.values[phase] = closing;
				return .wait;
			}
			action.values[phase] = choosing;
		},
		choosing => {
			const next = nextItem() orelse {
				action.values[phase] = closing;
				return .wait;
			};
			const item = game.groundItem(@intCast(next.id));
			tried[@intCast(next.id)] = true;
			if (item.notYours() and !steal) {
				leave(next.id, .not_yours);
				return .wait;
			}
			if (!packHasRoom(@intCast(inventory_member.*))) {
				leave(next.id, .pack_full);
				return .wait;
			}
			var buffer: game.Text = undefined;
			const name = item.name(&buffer);
			const length = @min(name.len, clicked_name.len - 1);
			clicked_name = @splat(0);
			@memcpy(clicked_name[0..length], name[0..length]);
			action.values[clicked_item] = next.id;
			action.values[box_key] = @intCast(next.box);
			action.values[phase] = picking;
		},
		picking => if (actions.pressKey(action, actions.parseKey(&.{'a' + @as(u8, @intCast(action.values[box_key]))}).?)) {
			const id = action.values[clicked_item];
			if (game.carried_item.* >= 0) {
				// The game holds an item on the cursor when the pack has no room for it.
				writeResults(action);
				core.fail(action, "the game left the item on the cursor; click an empty pack or ground box to put it down");
				return actions.finish(action);
			}
			if (game.groundItem(@intCast(id)).exists()) {
				leave(@intCast(id), .not_taken);
			} else if (picked_count < max_items) {
				picked[picked_count] = clicked_name;
				picked_count += 1;
			}
			action.values[phase] = choosing;
		},
		closing => {
			if (game.screen.* != screen_inventory or action.values[close_tries] == max_close_tries) {
				writeResults(action);
				return actions.finish(action);
			}
			// The game has once let an escape go by without closing the screen, so the action tries again.
			if (actions.pressKey(action, actions.parseKey("escape").?))
				action.values[close_tries] += 1;
		},
		else => unreachable,
	}
	return .wait;
}

pub fn beginGetItems(action: *core.Action) bool {
	const request = action.request;
	const ids = request.get(0, "ids");

	if (game.mode.* != game.mode_world and game.mode.* != game.mode_combat) {
		core.fail(action, "there is no game to get items in");
		return false;
	}
	// The inventory is open after use searched a container, with the container's items in the On Ground area.
	const open = game.screen.* == screen_inventory;
	if (game.screen.* != 0 and !open) {
		core.fail(action, "a screen is open over the world; answer or close it first");
		return false;
	}
	if (game.carried_item.* >= 0) {
		core.fail(action, "the party holds an item on the cursor; put it down first");
		return false;
	}
	wanted_count = 0;
	take_all = ids < 0;
	while (!take_all and request.element(ids, @intCast(wanted_count)) >= 0) : (wanted_count += 1) {
		const id = request.int(request.element(ids, @intCast(wanted_count)), -1);
		if (wanted_count == max_items) {
			core.fail(action, "too many ids: at most 64");
			return false;
		}
		if (id < 0 or id >= game.ground_item_count or !game.groundItem(@intCast(id)).exists()) {
			core.fail(action, "ids must be the ids of items on the ground, as the state lists them");
			return false;
		}
		wanted[wanted_count] = @intCast(id);
	}
	steal = request.boolean(request.get(0, "steal"), 0) != 0;
	const receiver = request.int(request.get(0, "member"), -1);
	if (request.get(0, "member") >= 0 and (receiver < 0 or receiver > 3 or !game.inParty(@intCast(receiver)))) {
		core.fail(action, "member must be the slot of a party member, 0 to 3");
		return false;
	}
	action.values[member] = receiver;
	action.values[close_tries] = 0;
	tried = @splat(false);
	picked_count = 0;
	left_count = 0;
	action.values[phase] = if (!open) opening else if (receiver >= 0 and receiver != inventory_member.*) switching else choosing;
	actions.begin(action, &getItemsStep);
	return true;
}
