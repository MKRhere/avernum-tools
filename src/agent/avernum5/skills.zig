//! skills and train: a party member's skills as the training window lists
//! them, and buying levels of a skill with skill points by the window's rules.
//!
//! The window works on a copy and applies it when OK is pressed (0x4174F0):
//! it raises each skill through the game's routine (0x438780), which also
//! counts the training and brings the member's health and energy up to date,
//! and writes back the skill points that are left. train does the same for
//! one skill, so it needs no screen open, also in combat, where the game opens
//! the window for any member.

const std = @import("std");
const core = @import("root");
const actions = @import("actions.zig");
const game = @import("game.zig");

/// The skills that have names: 0 to 3 the base statistics, then the others,
/// the last ones special skills that need others first.
const skill_count = 32;
/// The most that a skill can be (0x417B92).
const skill_maximum = 40;

/// Calls the game's routine that raises a creature's skill (0x438780), which
/// takes the record in EDI and the levels in CX, and on the stack the skill,
/// whether a game is under way, which has it write the change in the log and
/// bring the member up to date, and whether the levels count as training. It
/// pops them.
fn raiseRoutine() callconv(.naked) void {
	asm volatile (
		\\pushl %%edi
		\\movl 8(%%esp), %%edi
		\\movl 12(%%esp), %%ecx
		\\pushl 24(%%esp)
		\\pushl 24(%%esp)
		\\pushl 24(%%esp)
		\\movl $0x438780, %%eax
		\\calll *%%eax
		\\popl %%edi
		\\retl
	);
}

/// Calls the game's test of whether a creature may train in a skill
/// (0x438BE0), which takes the record in EAX and the skill in CX and answers
/// in AL; a special skill needs other skills trained some number of times.
fn availableRoutine() callconv(.naked) void {
	asm volatile (
		\\movl 4(%%esp), %%eax
		\\movl 8(%%esp), %%ecx
		\\movl $0x438BE0, %%edx
		\\calll *%%edx
		\\retl
	);
}

/// Calls the game's routine that loads one of its texts (0x469D80), which
/// takes the buffer in ESI and the text's group and number in CX and DX.
fn textRoutine() callconv(.naked) void {
	asm volatile (
		\\pushl %%esi
		\\movl 8(%%esp), %%esi
		\\movl 12(%%esp), %%ecx
		\\movl 16(%%esp), %%edx
		\\movl $0x469D80, %%eax
		\\calll *%%eax
		\\popl %%esi
		\\retl
	);
}

const Raise = *const fn (record: usize, levels: i32, skill: i32, in_game: i32, training: i32) callconv(.c) void;
const Available = *const fn (record: usize, skill: i32) callconv(.c) u8;
const Text = *const fn (buffer: *[256]u8, group: i32, number: i32) callconv(.c) void;

/// The group of the game's texts that holds the skills' names, the first being number 1 (0x4192E9).
const skill_names = 3;

fn name(skill: usize, buffer: *[256]u8) []const u8 {
	const text: Text = @ptrCast(&textRoutine);
	buffer.* = @splat(0);
	text(buffer, skill_names, @intCast(skill + 1));
	return buffer[0 .. std.mem.findScalar(u8, buffer, 0) orelse buffer.len];
}

fn available(member: usize, skill: usize) bool {
	const test_skill: Available = @ptrCast(&availableRoutine);
	return test_skill(game.creature(member).address, @intCast(skill)) != 0;
}

fn word(member: usize, offset: usize) *volatile i16 {
	return @ptrFromInt(game.creature(member).address + offset);
}

pub fn skillPoints(member: usize) *volatile i16 {
	return word(member, 0x4A6);
}

pub fn level(member: usize) i16 {
	return word(member, 0x274).*;
}

/// How many levels of a skill the member has bought, which the cost grows with; the levels a member starts with count.
fn trained(member: usize, skill: usize) i16 {
	return word(member, 0x362 + skill * 2).*;
}

/// What the next level of a skill costs after more levels: its base cost, and
/// one more for every two levels bought (0x417B37).
fn cost(member: usize, skill: usize, more: i32) i32 {
	const base = @as(*const volatile i16, @ptrFromInt(0x4A34A8 + skill * 2)).*;
	return base + @divTrunc(trained(member, skill) + more, 2);
}

/// Whether the training window lists a skill: one the member may train in or already has (0x419271).
fn listed(member: usize, skill: usize) bool {
	return available(member, skill) or game.statistic(member, skill) > 0;
}

fn skillsStep(action: *core.Action) callconv(.c) core.StepResult {
	const member: usize = @intCast(action.values[0]);
	const points = skillPoints(member).*;
	var buffer: [256]u8 = undefined;

	action.out.key("level");
	action.out.int(level(member));
	action.out.key("skill_points");
	action.out.int(points);
	action.out.key("skills");
	action.out.arrayBegin();
	for (0..skill_count) |skill| {
		if (!listed(member, skill))
			continue;
		const value = game.statistic(member, skill);
		action.out.objectBegin();
		action.out.key("name");
		action.out.string(name(skill, &buffer));
		action.out.key("level");
		action.out.int(value);
		action.out.key("cost");
		action.out.int(cost(member, skill, 0));
		if (available(member, skill) and cost(member, skill, 0) <= points and value < skill_maximum) {
			action.out.key("trainable");
			action.out.boolean(true);
		}
		action.out.objectEnd();
	}
	action.out.arrayEnd();
	return .done;
}

fn requestedMember(action: *core.Action) ?usize {
	const member = action.request.int(action.request.get(0, "member"), -1);

	if (member < 0 or member >= game.party_slots or !game.inParty(@intCast(member))) {
		core.fail(action, "member must be the slot of a party member who is alive");
		return null;
	}
	return @intCast(member);
}

pub fn beginSkills(action: *core.Action) bool {
	action.values[0] = @intCast(requestedMember(action) orelse return false);
	action.step = &skillsStep;
	return true;
}

// train: action.values from 3 on.
const trainee = 3;
const skill_value = 4;
const levels_value = 5;
const total_cost = 7;

fn trainStep(action: *core.Action) callconv(.c) core.StepResult {
	if (actions.timedOut(action))
		return .done;
	if (!actions.isReady(action))
		return .wait;
	const member: usize = @intCast(action.values[trainee]);
	const skill: usize = @intCast(action.values[skill_value]);
	const raise: Raise = @ptrCast(&raiseRoutine);
	const health_max = word(member, 0x278).*;
	var buffer: [256]u8 = undefined;

	raise(game.creature(member).address, action.values[levels_value], @intCast(skill), 1, 1);
	skillPoints(member).* -= @intCast(action.values[total_cost]);
	// As the window does, the member gains the health that a higher maximum adds.
	const gained = word(member, 0x278).* - health_max;
	if (gained > 0)
		word(member, 0x276).* += gained;
	if (member < redraw_portraits.len)
		redraw_portraits[member] = 1;
	action.out.key("trained");
	action.out.string(name(skill, &buffer));
	action.out.key("level");
	action.out.int(game.statistic(member, skill));
	action.out.key("skill_points");
	action.out.int(skillPoints(member).*);
	return actions.finish(action);
}

/// The party's portraits, which the game redraws where these are set.
const redraw_portraits: *volatile [4]u8 = @ptrFromInt(0x55942C);

pub fn beginTrain(action: *core.Action) bool {
	const member = requestedMember(action) orelse return false;
	const request = action.request;
	var text: [40]u8 = undefined;
	var buffer: [256]u8 = undefined;
	const length = request.string(request.get(0, "skill"), &text);
	const skill = found: {
		if (length > 0) {
			for (0..skill_count) |index| {
				if (std.ascii.eqlIgnoreCase(name(index, &buffer), text[0..@intCast(length)]))
					break :found index;
			}
		}
		core.fail(action, "skill must be a skill's name, as the skills tool lists them");
		return false;
	};
	const levels = request.int(request.get(0, "levels"), 1);

	if (game.mode.* != game.mode_world and game.mode.* != game.mode_combat) {
		core.fail(action, "there is no game to train in");
		return false;
	}
	// The training window applies its own copy of the skill points when it closes.
	if (game.screen.* != 0) {
		core.fail(action, "a screen is open over the world; answer or close it first");
		return false;
	}
	if (levels < 1 or levels > skill_maximum) {
		core.fail(action, "levels must be from 1 to 40");
		return false;
	}
	if (!available(member, skill)) {
		core.fail(action, "the member can't train in that skill yet; a special skill needs others trained first");
		return false;
	}
	if (game.statistic(member, skill) + levels > skill_maximum) {
		core.fail(action, "a skill can't go above 40");
		return false;
	}
	var total: i32 = 0;
	for (0..@intCast(levels)) |more|
		total += cost(member, skill, @intCast(more));
	if (total > skillPoints(member).*) {
		const message: [:0]const u8 = std.mem.printSentinel(&action.text, "that costs {d} skill points, and {s} has {d}", .{ total, game.creature(member).name(), skillPoints(member).* }, 0) catch "not enough skill points";
		core.fail(action, message);
		return false;
	}
	action.values[trainee] = @intCast(member);
	action.values[skill_value] = @intCast(skill);
	action.values[levels_value] = levels;
	action.values[total_cost] = total;
	actions.begin(action, &trainStep);
	return true;
}
