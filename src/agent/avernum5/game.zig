//! Avernum 5's state that the agent reads, and whether the game takes input.

const std = @import("std");

/// What the game shows: 0 the title screen and its menus, 10 the world, 15 combat.
pub const mode: *const volatile i16 = @ptrFromInt(0x5592E8);
pub const mode_world = 10;
pub const mode_combat = 15;
/// The screen over the world, such as a conversation or a shop; 0 for none.
pub const screen: *const volatile i16 = @ptrFromInt(0x5592EC);

/// Counts the world's ticks, every 32 milliseconds, in which creatures act and the party takes
/// its moves from the keys that the last frame read; up to 9999, then from 0 again.
pub const ticks: *const volatile i16 = @ptrFromInt(0x559568);

/// Whether the world is ticking: in the world or in combat, with at most a small screen over it.
pub fn ticking() bool {
	const shown = mode.*;
	return (shown == mode_world or shown == mode_combat) and screen.* >= 0 and screen.* <= 9;
}

/// Frames left in which the game doesn't take input, such as after it loads or changes area.
const input_delay: *const volatile i16 = @ptrFromInt(0x55957C);
/// Set by a script, such as one that plays a scene, while the world doesn't take keys or clicks.
const script_holds_input: *const volatile u8 = @ptrFromInt(0x55913F);

/// The game's test for anything moving in the current area: creatures in an
/// action, missiles, and effects on creatures. In combat the frame doesn't take
/// input while it returns true.
const animating: *const fn () callconv(.c) u8 = @ptrFromInt(0x407580);

/// The creatures: 0 to 3 the party, 4 to 7 unused, then the area's creatures.
const creatures = 0xE56AD0;
const creature_size = 0x152C;
const party_slots = 8;

const Creature = struct {
	address: usize,

	fn word(self: Creature, offset: usize) i16 {
		return @as(*const volatile i16, @ptrFromInt(self.address + offset)).*;
	}

	fn exists(self: Creature) bool {
		return self.word(2) >= 0;
	}

	fn health(self: Creature) i16 {
		return self.word(0x276);
	}

	/// Frames left of the creature's current action, such as a step.
	fn actionFrames(self: Creature) i16 {
		return self.word(0x122A);
	}
};

fn creature(index: usize) Creature {
	return .{ .address = creatures + index * creature_size };
}

/// Whether a party member is in the middle of an action, which keeps the world
/// from taking the next move; the same test as the game's (0x456F95).
fn partyActing() bool {
	for (0..party_slots) |index| {
		const member = creature(index);
		const frames = member.actionFrames();

		if (member.exists() and member.health() >= 0 and frames > 0 and frames <= 10)
			return true;
	}
	return false;
}

/// Whether the game is in the middle of something and won't take the next key or click.
pub fn busy() bool {
	const shown = mode.*;

	if (input_delay.* > 0)
		return true;
	if (shown == mode_combat and animating() != 0)
		return true;
	if ((shown == mode_world or shown == mode_combat) and screen.* == 0)
		return script_holds_input.* != 0 or partyActing();
	return false;
}

/// The message log: 60 lines of 90 bytes, written in a ring.
pub const log_lines = 60;
const log_line_size = 90;
const log_text = 0x4FCC60;
/// The line the game writes next.
pub const log_next: *const volatile i16 = @ptrFromInt(0x559604);

pub fn logLine(index: usize) []const u8 {
	const line: *const [log_line_size]u8 = @ptrFromInt(log_text + index * log_line_size);
	// The game pads some lines with spaces.
	return std.mem.trimEnd(u8, line[0 .. std.mem.findScalar(u8, line, 0) orelse log_line_size], " ");
}
