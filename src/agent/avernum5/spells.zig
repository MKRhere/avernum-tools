//! spells and cast: the 20 mage and 20 priest spells, and casting them as the
//! spell screen does (0x41ECC0), through the routine that uses items too.
//!
//! A spell aimed at a party member, a creature or a space makes the game ask
//! for its target on a screen of its own, and the act routine, as a click,
//! answers it: cast does both.

const std = @import("std");
const core = @import("root");
const act = @import("act.zig");
const actions = @import("actions.zig");
const game = @import("game.zig");
const inventory = @import("inventory.zig");

const spell_count = 40;
/// Mage spells are 0 to 19, priest spells 20 to 39.
const first_priest_spell = 20;

fn table(address: usize, spell: usize) i16 {
	return @as(*const volatile i16, @ptrFromInt(address + spell * 2)).*;
}

/// The statistic that holds the level at which a creature knows the spell.
fn knowledge(spell: usize) usize {
	return @intCast(table(0x4A36D8, spell));
}

/// The statistic of the skill that casting the spell needs, Mage Spells or Priest Spells, and the level needed.
fn skill(spell: usize) usize {
	return @intCast(table(0x4A3638, spell));
}

fn skillNeeded(spell: usize) i16 {
	return table(0x4A3688, spell);
}

/// The ability that casting the spell calls.
fn ability(spell: usize) i16 {
	return table(0x4A3728, spell);
}

/// Abilities, 0x58 bytes each: the name, how it is aimed, and the energy it costs.
const abilities = 0x16E4248;
const ability_size = 0x58;

fn abilityAddress(spell: usize) usize {
	return abilities + @as(usize, @intCast(ability(spell))) * ability_size;
}

pub fn name(spell: usize) []const u8 {
	const text: *const [0x14]u8 = @ptrFromInt(abilityAddress(spell));
	return text[0 .. std.mem.findScalar(u8, text, 0) orelse text.len];
}

fn cost(spell: usize) i16 {
	return @as(*const volatile i16, @ptrFromInt(abilityAddress(spell) + 0x22)).*;
}

/// What a spell must be aimed at, by how its ability is aimed (0x440377).
const Aim = enum { creature, space, party_member, none };

fn aim(spell: usize) Aim {
	const kind = @as(*const volatile i16, @ptrFromInt(abilityAddress(spell) + 0x14)).*;
	return switch (kind) {
		1...3 => .creature,
		4 => .space,
		10, 11 => .party_member,
		else => .none,
	};
}

fn knownLevel(member: usize, spell: usize) i16 {
	return game.statistic(member, knowledge(spell));
}

/// Why a member can't cast a spell now, or null, by the game's own tests (0x4495D0).
fn cannotCast(member: usize, spell: usize) ?[]const u8 {
	if (knownLevel(member, spell) <= 0)
		return "doesn't know the spell";
	if (game.statistic(member, skill(spell)) < skillNeeded(spell))
		return "hasn't the skill for it";
	if (game.creature(member).energy() < cost(spell))
		return "hasn't the energy for it";
	return null;
}

/// The spell a request names, by its name, ignoring case; or null.
fn find(text: []const u8) ?usize {
	for (0..spell_count) |spell| {
		if (std.ascii.eqlIgnoreCase(name(spell), text))
			return spell;
	}
	return null;
}

fn spellsStep(action: *core.Action) callconv(.c) core.StepResult {
	const member: usize = @intCast(action.values[0]);

	action.out.key("spells");
	action.out.arrayBegin();
	for (0..spell_count) |spell| {
		action.out.objectBegin();
		action.out.key("name");
		action.out.string(name(spell));
		action.out.key("kind");
		action.out.string(if (spell < first_priest_spell) "mage" else "priest");
		action.out.key("level");
		action.out.int(@max(knownLevel(member, spell), 0));
		action.out.key("skill_needed");
		action.out.int(skillNeeded(spell));
		action.out.key("energy");
		action.out.int(cost(spell));
		if (aim(spell) != .none) {
			action.out.key("aim");
			action.out.string(@tagName(aim(spell)));
		}
		if (cannotCast(member, spell)) |reason| {
			if (knownLevel(member, spell) > 0) {
				action.out.key("cannot_cast");
				action.out.string(reason);
			}
		} else {
			action.out.key("castable");
			action.out.boolean(true);
		}
		action.out.objectEnd();
	}
	action.out.arrayEnd();
	return .done;
}

pub fn beginSpells(action: *core.Action) bool {
	const member = action.request.int(action.request.get(0, "member"), -1);

	if (member < 0 or member >= game.party_slots or !game.creature(@intCast(member)).exists()) {
		core.fail(action, "member must be the slot of a party member");
		return false;
	}
	action.values[0] = member;
	action.step = &spellsStep;
	return true;
}

/// The member the game counts as selected in the world, who casts there (0x41ED3E).
const selected: *const volatile i16 = @ptrFromInt(0x4A2880);

// cast: action.values from 3 on, around the one that actions.pressKey uses.
const phase = 3;
const caster = 4;
const spell_value = 5;
const target_pc = 7;
const target = 8;
const target_x = 9;
const target_y = 10;
/// The caster's energy before the cast, which tells whether the game cast the spell.
const energy_before = 11;
const mode_before = 12;

const selecting = 0;
const casting = 1;
const asked = 2;
const answering_pc = 3;
const answered = 4;

/// The screens in which the game asks for a spell's target (0x440385, 0x4403EF, 0x440452).
const screen_party_member = 2;
const screen_creature = 3;
const screen_space = 7;

/// Every spell costs energy, which the game takes once it has cast it.
fn finishCast(action: *core.Action) core.StepResult {
	const spell_name = name(@intCast(action.values[spell_value]));
	if (game.creature(@intCast(action.values[caster])).energy() < action.values[energy_before]) {
		action.out.key("cast");
		action.out.string(spell_name);
		return actions.finish(action);
	}
	action.out.key("not_cast");
	action.out.string(spell_name);
	action.out.key("why");
	if (action.values[mode_before] == game.mode_world and game.mode.* == game.mode_combat) {
		// Out of combat the game starts combat for a spell aimed at a creature or a space, and casts nothing.
		action.out.string("the spell started combat; cast it again on the caster's turn");
	} else if (game.screen.* == screen_party_member or game.screen.* == screen_creature or game.screen.* == screen_space) {
		action.out.string("the game still asks for the target");
	} else {
		action.out.string("the game didn't cast it; the log may say why");
	}
	return actions.finish(action);
}

fn castStep(action: *core.Action) callconv(.c) core.StepResult {
	if (actions.timedOut(action))
		return .done;
	const member: usize = @intCast(action.values[caster]);
	switch (action.values[phase]) {
		// In the world the game casts with the selected member, whom the number keys select.
		selecting => if (game.mode.* == game.mode_combat or selected.* == action.values[caster]) {
			action.values[phase] = casting;
		} else if (actions.pressKey(action, .{ .code = 0x02 + @as(u8, @intCast(member)) })) {
			action.values[phase] = casting;
		},
		casting => if (actions.isReady(action)) {
			const spell: usize = @intCast(action.values[spell_value]);
			inventory.useAbility(inventory.no_item, game.creature(member).address, inventory.from_spell, ability(spell));
			action.values[phase] = asked;
			actions.waitAgain(action);
		},
		asked => if (actions.isReady(action)) {
			switch (game.screen.*) {
				screen_party_member => if (action.values[target_pc] >= 0) {
					action.values[phase] = answering_pc;
					return .wait;
				},
				screen_creature => if (action.values[target] >= 0) {
					const creature = game.creature(@intCast(action.values[target]));
					act.act(@intCast(action.values[target]), creature.x(), creature.y());
					action.values[phase] = answered;
					actions.waitAgain(action);
					return .wait;
				},
				screen_space => if (action.values[target_x] >= 0) {
					act.act(act.nothing, action.values[target_x], action.values[target_y]);
					action.values[phase] = answered;
					actions.waitAgain(action);
					return .wait;
				},
				else => {},
			}
			return finishCast(action);
		},
		answering_pc => if (actions.pressKey(action, .{ .code = 0x02 + @as(u8, @intCast(action.values[target_pc])) }))
			return finishCast(action),
		answered => if (actions.isReady(action))
			return finishCast(action),
		else => unreachable,
	}
	return .wait;
}

pub fn beginCast(action: *core.Action) bool {
	const request = action.request;
	var text: [32]u8 = undefined;
	const length = request.string(request.get(0, "spell"), &text);
	const spell = (if (length > 0) find(text[0..@intCast(length)]) else null) orelse {
		core.fail(action, "spell must be a spell's name, as the spells tool lists them");
		return false;
	};
	if (game.mode.* != game.mode_world and game.mode.* != game.mode_combat) {
		core.fail(action, "there is no game to cast in");
		return false;
	}
	if (game.screen.* != 0) {
		core.fail(action, "a screen is open over the world; answer or close it first");
		return false;
	}
	const default_caster: i32 = if (game.mode.* == game.mode_combat) game.acting.* else selected.*;
	const member = request.int(request.get(0, "caster"), default_caster);
	if (member < 0 or member >= game.party_slots or !game.inParty(@intCast(member))) {
		core.fail(action, "caster must be the slot of a party member who is alive");
		return false;
	}
	if (game.mode.* == game.mode_combat and member != game.acting.*) {
		core.fail(action, "in combat only the party member whose turn it is can cast");
		return false;
	}
	if (cannotCast(@intCast(member), spell)) |reason| {
		const message: [:0]const u8 = std.mem.printSentinel(&action.text, "{s} {s}", .{ game.creature(@intCast(member)).name(), reason }, 0) catch "the caster can't cast that";
		core.fail(action, message);
		return false;
	}

	action.values[target_pc] = request.int(request.get(0, "target_pc"), -1);
	action.values[target] = request.int(request.get(0, "target"), -1);
	const position = request.get(0, "position");
	action.values[target_x] = request.int(request.element(position, 0), -1);
	action.values[target_y] = request.int(request.element(position, 1), -1);
	const missing: ?[:0]const u8 = switch (aim(spell)) {
		.party_member => if (action.values[target_pc] < 0 or action.values[target_pc] > 3 or !game.inParty(@intCast(action.values[target_pc])))
			"the spell is for a party member: give target_pc, a party member's slot"
		else
			null,
		.creature => if (action.values[target] < game.party_slots or action.values[target] >= game.creature_count or !game.creature(@intCast(action.values[target])).exists())
			"the spell is aimed at a creature: give target, a creature's id from the state"
		else if (!game.creature(@intCast(action.values[target])).visible())
			"that creature isn't in sight"
		else
			null,
		.space => if (action.values[target_x] < 0 or action.values[target_y] < 0)
			"the spell is aimed at a space: give position, [x, y] on the map"
		else
			null,
		.none => null,
	};
	if (missing) |message| {
		core.fail(action, message);
		return false;
	}
	action.values[caster] = member;
	action.values[spell_value] = @intCast(spell);
	action.values[energy_before] = game.creature(@intCast(member)).energy();
	action.values[mode_before] = game.mode.*;
	action.values[phase] = selecting;
	actions.begin(action, &castStep);
	return true;
}
