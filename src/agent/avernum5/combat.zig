//! attack: acts on a creature as a click on it does (0x457440). In combat the
//! acting party member attacks it, walking up to it first when it fights with
//! a melee weapon and the creature isn't next to it.

const core = @import("root");
const actions = @import("actions.zig");
const game = @import("game.zig");

/// Calls the game's routine for acting on a creature or a point (0x457440),
/// which takes the creature in CX and four arguments on the stack: a point on
/// the screen, which it only uses to find a creature when none is given, and
/// the point on the map in 256ths of a tile. The routine keeps the registers
/// that C functions keep. The type must say that it returns: Zig calls it
/// directly and trusts its own type.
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

const ActOn = *const fn (creature: u32, screen_x: i32, screen_y: i32, x: i32, y: i32) callconv(.c) u8;

/// Acts on a creature as a click on it does.
fn actOn(index: usize) void {
	const act: ActOn = @ptrCast(&actRoutine);
	const creature = game.creature(index);

	_ = act(@intCast(index), 0, 0, creature.x() * 256 + 128, creature.y() * 256 + 128);
}

// action.values from 3 on.
const target = 3;
const acted = 4;

fn attackStep(action: *core.Action) callconv(.c) core.StepResult {
	if (actions.timedOut(action))
		return .done;
	if (!actions.isReady(action))
		return .wait;
	const index: usize = @intCast(action.values[target]);
	const creature = game.creature(index);
	if (action.values[acted] == 0) {
		if (game.screen.* != 0 or game.mover() == null) {
			core.fail(action, "the party can't act now");
			return actions.finish(action);
		}
		actOn(index);
		action.values[acted] = 1;
		actions.waitAgain(action);
		return .wait;
	}
	action.out.key("target");
	action.out.objectBegin();
	action.out.key("name");
	action.out.string(creature.name());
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

pub fn beginAttack(action: *core.Action) bool {
	const id = action.request.int(action.request.get(0, "id"), -1);

	if (id < game.party_slots or id >= game.creature_count or !game.creature(@intCast(id)).exists()) {
		core.fail(action, "id must be a creature's id, as the state lists them");
		return false;
	}
	const creature = game.creature(@intCast(id));
	if (!creature.onLevel()) {
		core.fail(action, "that creature isn't on the party's level");
		return false;
	}
	if (creature.attitude() != .hostile) {
		core.fail(action, "that creature isn't hostile; the game would talk to it instead");
		return false;
	}
	if (game.mode.* != game.mode_world and game.mode.* != game.mode_combat) {
		core.fail(action, "there is no game to attack in");
		return false;
	}
	if (game.screen.* != 0) {
		core.fail(action, "a screen is open over the world; answer or close it first");
		return false;
	}
	action.values[target] = id;
	action.values[acted] = 0;
	actions.begin(action, &attackStep);
	return true;
}
