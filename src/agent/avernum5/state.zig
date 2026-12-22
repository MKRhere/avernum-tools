//! Avernum 5's state as JSON: the mode, what the game is asking, the party and
//! the creatures around it; and the items the party carries (the inventory op)
//! and the items on the ground (in the map).

const std = @import("std");
const json = @import("common").json;
const game = @import("game.zig");
const shop = @import("shop.zig");
const skills = @import("skills.zig");

/// How far from the party the state lists creatures, in tiles in any direction;
/// about as far as the game's view shows.
pub const creature_range = 12;

fn writeMode(out: *json.Writer) void {
	const mode = game.mode.*;

	out.key("mode");
	switch (mode) {
		game.mode_title => out.string("title"),
		game.mode_world => out.string("world"),
		game.mode_combat => out.string("combat"),
		else => out.int(mode),
	}
	if (game.screen.* != 0) {
		out.key("screen");
		out.int(game.screen.*);
	}
	if (game.screen.* == game.screen_dialog)
		writeDialog(out);
	if (game.screen.* == shop.screen_shop)
		shop.write(out);
}

/// A script's message and its options, which the number keys choose from 1.
pub fn writeDialog(out: *json.Writer) void {
	var buffer: game.Text = undefined;
	out.key("dialog");
	out.objectBegin();
	out.key("text");
	out.arrayBegin();
	for (0..game.dialog_lines) |index| {
		const text = game.dialogText(index, &buffer);
		if (text.len != 0)
			out.string(text);
	}
	out.arrayEnd();
	out.key("options");
	out.arrayBegin();
	for (0..game.dialog_lines) |index| {
		const text = game.dialogOption(index, &buffer);
		if (text.len != 0)
			out.string(text);
	}
	out.arrayEnd();
	out.objectEnd();
}

fn writePosition(out: *json.Writer, creature: game.Creature) void {
	out.key("position");
	out.arrayBegin();
	out.int(creature.x());
	out.int(creature.y());
	out.arrayEnd();
}

fn writeHealth(out: *json.Writer, creature: game.Creature) void {
	out.key("hp");
	out.int(creature.health());
	out.key("hp_max");
	out.int(creature.healthMax());
}

fn distance(a: game.Creature, b: game.Creature) u32 {
	return @max(@abs(a.x() - b.x()), @abs(a.y() - b.y()));
}

/// A weight in pounds from the game's tenths, with the tenth only when it isn't 0.
fn writePounds(out: *json.Writer, tenths: i16) void {
	var text: [16]u8 = undefined;
	const pounds = @divTrunc(tenths, 10);
	const tenth = @rem(tenths, 10);

	out.raw(if (tenth == 0)
		std.fmt.bufPrint(&text, "{d}", .{pounds}) catch unreachable
	else
		std.fmt.bufPrint(&text, "{d}.{d}", .{ pounds, tenth }) catch unreachable);
}

fn writeItemMembers(out: *json.Writer, item: game.Item) void {
	var name: game.Text = undefined;
	out.key("name");
	out.string(item.name(&name));
	if (item.charges() > 0) {
		out.key("charges");
		out.int(item.charges());
	}
	if (item.weight() > 0) {
		out.key("weight");
		writePounds(out, item.weight());
	}
	if (item.notYours()) {
		out.key("not_yours");
		out.boolean(true);
	}
}

/// A party member's items from one slot to another, each with its slot, and an equipped one with the slot's name.
fn writeMemberItems(out: *json.Writer, member: usize, first: usize, count: usize) void {
	out.arrayBegin();
	for (first..first + count) |slot| {
		const item = game.memberItem(member, slot);
		if (!item.exists())
			continue;
		out.objectBegin();
		out.key("slot");
		out.int(@intCast(slot - first));
		if (first == 0) {
			out.key("slot_name");
			out.string(game.equipment_slot_names[slot]);
		}
		writeItemMembers(out, item);
		if (first == game.first_pack_slot and shop.selling()) {
			const price = shop.sellPrice(item);
			if (price > 0) {
				out.key("sell_price");
				out.int(price);
			}
		}
		out.objectEnd();
	}
	out.arrayEnd();
}

/// The items the party could see on the ground up to range tiles from a creature.
pub fn writeGroundItems(out: *json.Writer, centre: game.Creature, range: u32) void {
	out.arrayBegin();
	for (0..game.ground_item_count) |index| {
		const item = game.groundItem(index);
		if (!item.exists() or item.hidden() or !item.onLevel() or !game.seen(item.x(), item.y()))
			continue;
		const away = @max(@abs(item.x() - centre.x()), @abs(item.y() - centre.y()));
		if (away > range)
			continue;
		out.objectBegin();
		out.key("id");
		out.int(@intCast(index));
		writeItemMembers(out, item);
		out.key("position");
		out.arrayBegin();
		out.int(item.x());
		out.int(item.y());
		out.arrayEnd();
		out.key("distance");
		out.int(away);
		out.objectEnd();
	}
	out.arrayEnd();
}

/// What every action returns besides its own results: the mode, what the game
/// is asking, and where the party member who moves stands.
pub fn writeBrief(out: *json.Writer) void {
	writeMode(out);
	if (game.mode.* == game.mode_combat) {
		out.key("acting");
		out.int(game.acting.*);
	}
	if (game.mode.* != game.mode_title) {
		if (game.mover()) |index|
			writePosition(out, game.creature(index));
	}
}

pub fn write(out: *json.Writer) void {
	var name: game.Text = undefined;

	writeMode(out);
	if (game.mode.* == game.mode_title)
		return;
	if (game.mover()) |index| {
		const member = game.creature(index);
		out.key("area");
		out.string(game.area(member.x(), member.y(), &name));
	}
	out.key("coins");
	out.int(game.coins.*);
	if (game.mode.* == game.mode_combat) {
		out.key("acting");
		out.int(game.acting.*);
	}

	out.key("party");
	out.arrayBegin();
	for (0..game.party_slots) |index| {
		const member = game.creature(index);
		if (!member.exists())
			continue;
		out.objectBegin();
		out.key("slot");
		out.int(@intCast(index));
		out.key("name");
		out.string(member.name(&name));
		if (!game.inParty(index)) {
			out.key("dead");
			out.boolean(true);
		}
		writePosition(out, member);
		writeHealth(out, member);
		out.key("energy");
		out.int(member.energy());
		out.key("energy_max");
		out.int(member.energyMax());
		out.key("level");
		out.int(skills.level(index));
		if (skills.skillPoints(index).* > 0) {
			out.key("skill_points");
			out.int(skills.skillPoints(index).*);
		}
		if (game.mode.* == game.mode_combat) {
			// As the game shows them: whole points, of 8 at the start of a turn.
			out.key("action_points");
			out.int(@divTrunc(member.actionPoints(), 1000));
		}
		out.objectEnd();
	}
	out.arrayEnd();

	const centre = game.creature(game.mover() orelse return);
	out.key("creatures");
	out.arrayBegin();
	for (game.party_slots..game.creature_count) |index| {
		const creature = game.creature(index);
		if (!creature.exists() or !creature.onLevel() or distance(creature, centre) > creature_range or !creature.visible())
			continue;
		out.objectBegin();
		out.key("id");
		out.int(@intCast(index));
		out.key("name");
		out.string(creature.name(&name));
		out.key("attitude");
		out.string(@tagName(creature.attitude()));
		writePosition(out, creature);
		out.key("distance");
		out.int(distance(creature, centre));
		writeHealth(out, creature);
		out.objectEnd();
	}
	out.arrayEnd();
}

/// The items each party member carries, or only the member at slot only.
pub fn writeInventory(out: *json.Writer, only: ?usize) void {
	var name: game.Text = undefined;

	out.key("party");
	out.arrayBegin();
	for (0..game.party_slots) |index| {
		const member = game.creature(index);
		if (!member.exists() or (only != null and only.? != index))
			continue;
		out.objectBegin();
		out.key("slot");
		out.int(@intCast(index));
		out.key("name");
		out.string(member.name(&name));
		out.key("equipped");
		writeMemberItems(out, index, 0, game.equipment_slots);
		out.key("quick");
		writeMemberItems(out, index, game.first_quick_slot, game.quick_slots);
		out.key("pack");
		writeMemberItems(out, index, game.first_pack_slot, game.pack_slots);
		out.objectEnd();
	}
	out.arrayEnd();
}
