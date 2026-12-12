//! attack, fire, talk and use: act on a creature or an object as a click on it
//! does (0x457440), and as a step into it does. The party member who moves walks
//! up to it first when it isn't next to them: in combat the acting member
//! attacks with the default attack; a creature that isn't hostile is talked to;
//! and an object is used: a door opened, a box searched, a lever pulled, a sign
//! read. fire makes the default attack the missile weapon for the one attack.

const std = @import("std");
const core = @import("root");
const actions = @import("actions.zig");
const game = @import("game.zig");
const items = @import("items.zig");

/// Calls the game's routine for acting on a creature or a point (0x457440),
/// which takes the creature in CX, or 1000 more than an object, and four
/// arguments on the stack: a point on the screen, which it only uses to find a
/// creature when none is given, and the point on the map in 256ths of a tile.
/// The routine keeps the registers that C functions keep. The type must say
/// that it returns: Zig calls it directly and trusts its own type.
fn actRoutine() callconv(.naked) void {
	asm volatile (
		\\movl 4(%%esp), %%ecx
		\\pushl 20(%%esp)
		\\pushl 20(%%esp)
		\\pushl 20(%%esp)
		\\pushl 20(%%esp)
		\\movl $0x457440, %%eax
		\\calll *%%eax
		\\addl $16, %%esp
		\\retl
	);
}

const ActOn = *const fn (number: u32, screen_x: i32, screen_y: i32, x: i32, y: i32) callconv(.c) u8;

/// The game's number for an object in the act routine: 1000 more than its id.
const object_target = 1000;
/// The act routine's number for no creature or object: it acts on the tile, as a click on open ground does.
pub const nothing: u32 = 0xFFFF;

/// Acts on the creature or object with the game's number for it, which
/// stands on a tile, or on the tile itself. While the game asks for a spell's
/// target, this is how a click answers it (0x457991, 0x458092).
pub fn act(number: u32, x: i32, y: i32) void {
	const routine: ActOn = @ptrCast(&actRoutine);
	_ = routine(number, 0, 0, x * 256 + 128, y * 256 + 128);
}

// action.values from 3 on.
const target = 3;
const acted = 4;
/// fire: the member who fires, and their default attack before.
const shooter = 5;
const default_before = 7;

fn writePosition(action: *core.Action, x: i32, y: i32) void {
	action.out.key("position");
	action.out.arrayBegin();
	action.out.int(x);
	action.out.int(y);
	action.out.arrayEnd();
}

/// Acts once the game takes input, waits until it takes input again, and returns true then.
fn actStep(action: *core.Action) ?core.StepResult {
	if (actions.timedOut(action))
		return .done;
	if (!actions.isReady(action))
		return .wait;
	if (action.values[acted] != 0)
		return null;
	if (game.screen.* != 0 or game.mover() == null) {
		core.fail(action, "the party can't act now");
		return actions.finish(action);
	}
	const id: u32 = @intCast(action.values[target]);
	if (id >= object_target) {
		const object = game.object(id - object_target);
		act(id, object.x(), object.y());
	} else {
		const creature = game.creature(id);
		act(id, creature.x(), creature.y());
	}
	action.values[acted] = 1;
	actions.waitAgain(action);
	return .wait;
}

/// attack and talk: the creature as it is afterwards.
fn creatureStep(action: *core.Action) callconv(.c) core.StepResult {
	if (actStep(action)) |result|
		return result;
	const creature = game.creature(@intCast(action.values[target]));
	var name: game.Text = undefined;
	action.out.key("target");
	action.out.objectBegin();
	action.out.key("name");
	action.out.string(creature.name(&name));
	if (creature.exists() and creature.health() >= 0) {
		action.out.key("hp");
		action.out.int(creature.health());
		action.out.key("hp_max");
		action.out.int(creature.healthMax());
	} else {
		action.out.key("dead");
		action.out.boolean(true);
	}
	action.out.objectEnd();
	return actions.finish(action);
}

/// use: the object as it is afterwards.
fn objectStep(action: *core.Action) callconv(.c) core.StepResult {
	if (actStep(action)) |result|
		return result;
	const object = game.object(@intCast(action.values[target] - object_target));
	var name: game.Text = undefined;
	action.out.key("target");
	action.out.objectBegin();
	action.out.key("name");
	action.out.string(object.name(&name));
	writePosition(action, object.x(), object.y());
	if (object.kind() == .door) {
		action.out.key("open");
		action.out.boolean(!object.blocks());
	}
	action.out.objectEnd();
	// Searching a container opens the inventory with the container's items in the On Ground area.
	if (game.screen.* == items.screen_inventory) {
		action.out.key("contents");
		items.writeOffered(action.out);
	}
	return actions.finish(action);
}

fn canAct(action: *core.Action) bool {
	if (game.mode.* != game.mode_world and game.mode.* != game.mode_combat) {
		core.fail(action, "there is no game to act in");
		return false;
	}
	if (game.screen.* != 0) {
		core.fail(action, "a screen is open over the world; answer or close it first");
		return false;
	}
	return true;
}

/// The creature that the request's id names, on the party's level; or null after writing why not.
fn requestedCreature(action: *core.Action) ?usize {
	const id = action.request.int(action.request.get(0, "id"), -1);

	if (id < game.party_slots or id >= game.creature_count or !game.creature(@intCast(id)).exists()) {
		core.fail(action, "id must be a creature's id, as the state lists them");
		return null;
	}
	if (!game.creature(@intCast(id)).onLevel()) {
		core.fail(action, "that creature isn't on the party's level");
		return null;
	}
	// The game neither draws a creature out of sight nor takes it as a target.
	if (!game.creature(@intCast(id)).visible()) {
		core.fail(action, "that creature isn't in sight");
		return null;
	}
	return @intCast(id);
}

fn beginOnCreature(action: *core.Action, id: usize) void {
	action.values[target] = @intCast(id);
	action.values[acted] = 0;
	actions.begin(action, &creatureStep);
}

pub fn beginAttack(action: *core.Action) bool {
	const id = requestedCreature(action) orelse return false;

	if (game.creature(id).attitude() != .hostile) {
		core.fail(action, "that creature isn't hostile; talk to it instead");
		return false;
	}
	if (!canAct(action))
		return false;
	beginOnCreature(action, id);
	return true;
}

/// A member's default attack, which the bottom bar's two weapon buttons set
/// (0x450BCD, 0x450C07): 0 the weapon, 1 the missile weapon. The game reads it
/// when the attack begins (0x43E3AD), which can be after a walk.
fn defaultAttack(member: usize) *volatile i16 {
	return @ptrFromInt(game.creature(member).address + 0x1252);
}

const missile_attack = 1;

/// fire: attacks as attack does, and gives the member their default attack back once it is a party member's turn again.
fn fireStep(action: *core.Action) callconv(.c) core.StepResult {
	const result = creatureStep(action);
	if (result == .done)
		defaultAttack(@intCast(action.values[shooter])).* = @intCast(action.values[default_before]);
	return result;
}

pub fn beginFire(action: *core.Action) bool {
	const id = requestedCreature(action) orelse return false;

	if (game.creature(id).attitude() != .hostile) {
		core.fail(action, "that creature isn't hostile");
		return false;
	}
	if (!canAct(action))
		return false;
	if (game.mode.* != game.mode_combat) {
		core.fail(action, "the party fires only in combat");
		return false;
	}
	const member = game.mover() orelse {
		core.fail(action, "it isn't a party member's turn");
		return false;
	};
	if (!game.memberItem(member, game.missile_weapon_slot).exists()) {
		var name: game.Text = undefined;
		const message: [:0]const u8 = std.mem.printSentinel(&action.text, "{s} has no missile weapon equipped", .{game.creature(member).name(&name)}, 0) catch "the acting member has no missile weapon equipped";
		core.fail(action, message);
		return false;
	}
	action.values[shooter] = @intCast(member);
	action.values[default_before] = defaultAttack(member).*;
	defaultAttack(member).* = missile_attack;
	action.values[target] = @intCast(id);
	action.values[acted] = 0;
	actions.begin(action, &fireStep);
	return true;
}

pub fn beginTalk(action: *core.Action) bool {
	const id = requestedCreature(action) orelse return false;

	if (game.creature(id).attitude() == .hostile) {
		core.fail(action, "that creature is hostile; the game would attack it instead");
		return false;
	}
	if (!canAct(action))
		return false;
	beginOnCreature(action, id);
	return true;
}

pub fn beginUse(action: *core.Action) bool {
	const id = action.request.int(action.request.get(0, "id"), -1);

	if (id < 0 or id >= game.object_count or !game.object(@intCast(id)).exists() or !game.object(@intCast(id)).usable()) {
		core.fail(action, "id must be the id of an object the party can use, as the map's features list them");
		return false;
	}
	if (!game.object(@intCast(id)).onLevel()) {
		core.fail(action, "that object isn't on the party's level");
		return false;
	}
	if (!canAct(action))
		return false;
	action.values[target] = id + object_target;
	action.values[acted] = 0;
	actions.begin(action, &objectStep);
	return true;
}
