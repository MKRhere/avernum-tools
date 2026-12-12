//! spells and cast: the 20 mage and 20 priest spells, and casting them as the
//! spell screen does (0x41ECC0), through the routine that uses items too.
//!
//! A spell aimed at a party member, a creature or a space makes the game ask
//! for its target on a screen of its own, and the act routine, as a click,
//! answers it: cast does both.

const std = @import("std");
const common = @import("common");
const core = @import("root");
const act = @import("act.zig");
const actions = @import("actions.zig");
const game = @import("game.zig");
const inventory = @import("inventory.zig");

const spell_count = 40;
/// Mage spells are 0 to 19, priest spells 20 to 39.
const first_priest_spell = 20;
const spells_per_kind = 20;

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

/// Abilities, 0x58 bytes each, as the data file defines them (0x45F870): the
/// name, then from 0x14 on numbers such as how it is aimed and the energy it costs.
const abilities = 0x16E4248;
const ability_size = 0x58;

fn abilityAddress(spell: usize) usize {
	return abilities + @as(usize, @intCast(ability(spell))) * ability_size;
}

fn abilityField(spell: usize, offset: usize) i16 {
	return @as(*const volatile i16, @ptrFromInt(abilityAddress(spell) + offset)).*;
}

pub fn name(spell: usize, buffer: *game.Text) []const u8 {
	return common.text.gameAt(abilityAddress(spell), 0x14, buffer);
}

/// ab_abil_type: how the ability is aimed, and what it hits.
fn abilityType(spell: usize) i16 {
	return abilityField(spell, 0x14);
}

/// ab_num_of_missiles: how many creatures a missile spell hits.
fn missiles(spell: usize) i16 {
	return abilityField(spell, 0x18);
}

fn cost(spell: usize) i16 {
	return abilityField(spell, 0x22);
}

/// ab_effect_type: what the ability does to what it hits.
fn effect(spell: usize) i16 {
	return abilityField(spell, 0x2E);
}

/// ab_range: in spaces, how far away the target may be, or how far from the
/// caster a spell that hits everyone around the caster reaches.
fn range(spell: usize) i16 {
	return abilityField(spell, 0x3C);
}

/// What a spell must be aimed at, by how its ability is aimed (0x440377).
const Aim = enum { creature, space, party_member, none };

fn aim(spell: usize) Aim {
	return switch (abilityType(spell)) {
		1...3 => .creature,
		4 => .space,
		10, 11 => .party_member,
		else => .none,
	};
}

// Ability types by what they hit, as the routines that carry abilities out
// treat them (0x440DA0, 0x4414A0, 0x440EE0).
const type_missile = 2;
const type_missile_other = 3;
const type_area = 4;
const type_allies_around = 22;
const type_foes_around = 23;
const type_objects_around = 24;

/// The most creatures that a missile spell hits (0x440FD7).
const most_missiles = 8;
/// In spaces, how far from the space a spell is aimed at it hits foes: 600
/// 256ths of a space from the centre of a foe (0x44176D).
const area_radius = 2;
/// The effect of Dispel Barrier, which hits barriers where Unlock Doors hits doors.
const effect_dispel = 33;

/// Writes how many creatures a spell hits, or the circle in which it hits them.
fn writeTargets(action: *core.Action, spell: usize) void {
	const kind = abilityType(spell);
	switch (kind) {
		1, 10, 11 => {
			action.out.key("targets");
			action.out.int(1);
		},
		// The target, and for each missile after the first another foe within 2 spaces of it.
		type_missile, type_missile_other => {
			action.out.key("targets");
			action.out.int(std.math.clamp(missiles(spell), 1, most_missiles));
		},
		type_area, type_allies_around, type_foes_around, type_objects_around => {
			action.out.key("radius");
			action.out.int(if (kind == type_area) area_radius else range(spell));
			action.out.key("hits");
			action.out.string(switch (kind) {
				type_allies_around => "allies",
				type_objects_around => if (effect(spell) == effect_dispel) "barriers" else "doors",
				else => "foes",
			});
		},
		else => {},
	}
}

/// The effect of the abilities that summon a creature.
const effect_summon = 34;

/// Whether two summoned creatures are on the level, as many as the game lets
/// a caster summon (0x440250).
fn summonsFull() bool {
	var count: usize = 0;
	for (0..game.creature_count) |index| {
		const other = game.creature(index);
		if (index < game.party_slots and other.health() < 0)
			continue;
		if (other.exists() and other.onLevel() and other.summoned())
			count += 1;
	}
	return count > 1;
}

fn knownLevel(member: usize, spell: usize) i16 {
	return game.statistic(member, knowledge(spell));
}

/// Why a member can't cast a spell now, or null, by the game's own tests
/// (0x4495D0, and for summoning 0x440248).
fn cannotCast(member: usize, spell: usize) ?[]const u8 {
	if (knownLevel(member, spell) <= 0)
		return "doesn't know the spell";
	if (game.statistic(member, skill(spell)) < skillNeeded(spell))
		return "hasn't the skill for it";
	if (game.creature(member).energy() < cost(spell))
		return "hasn't the energy for it";
	if (effect(spell) == effect_summon and summonsFull())
		return "can't control more than two summoned creatures";
	return null;
}

/// The spell a request names, by its name, ignoring case; or null.
fn find(text: []const u8) ?usize {
	var buffer: game.Text = undefined;
	for (0..spell_count) |spell| {
		if (std.ascii.eqlIgnoreCase(name(spell, &buffer), text))
			return spell;
	}
	return null;
}

// spells: action.values.
const spells_member = 0;
const spells_first = 1;
const spells_uncastable = 2;

fn spellsStep(action: *core.Action) callconv(.c) core.StepResult {
	const member: usize = @intCast(action.values[spells_member]);
	const first: usize = @intCast(action.values[spells_first]);
	var buffer: game.Text = undefined;

	action.out.key("spells");
	action.out.arrayBegin();
	for (first..first + spells_per_kind) |spell| {
		const reason = cannotCast(member, spell);
		if (reason != null and action.values[spells_uncastable] == 0)
			continue;
		action.out.objectBegin();
		action.out.key("name");
		action.out.string(name(spell, &buffer));
		action.out.key("level");
		action.out.int(@max(knownLevel(member, spell), 0));
		action.out.key("can_cast");
		action.out.boolean(reason == null);
		if (reason) |text| {
			action.out.key("why");
			action.out.string(text);
		}
		action.out.key("cost");
		action.out.int(cost(spell));
		action.out.key("skill_needed");
		action.out.int(skillNeeded(spell));
		if (aim(spell) != .none) {
			action.out.key("aim");
			action.out.string(@tagName(aim(spell)));
		}
		writeTargets(action, spell);
		action.out.objectEnd();
	}
	action.out.arrayEnd();
	return .done;
}

pub fn beginSpells(action: *core.Action) bool {
	const request = action.request;
	const member = request.int(request.get(0, "member"), -1);
	if (member < 0 or member >= game.party_slots or !game.creature(@intCast(member)).exists()) {
		core.fail(action, "member must be the slot of a party member");
		return false;
	}
	const kind = request.get(0, "kind");
	const priest = request.equals(kind, "priest");
	if (!priest and !request.equals(kind, "mage")) {
		core.fail(action, "kind must be mage or priest");
		return false;
	}
	const uncastable = request.boolean(request.get(0, "include_uncastable"), -1);
	if (uncastable < 0) {
		core.fail(action, "include_uncastable must be true or false");
		return false;
	}
	action.values[spells_member] = member;
	action.values[spells_first] = if (priest) first_priest_spell else 0;
	action.values[spells_uncastable] = uncastable;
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
	var buffer: game.Text = undefined;
	const spell_name = name(@intCast(action.values[spell_value]), &buffer);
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
		var caster_name: game.Text = undefined;
		const message: [:0]const u8 = std.mem.printSentinel(&action.text, "{s} {s}", .{ game.creature(@intCast(member)).name(&caster_name), reason }, 0) catch "the caster can't cast that";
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
