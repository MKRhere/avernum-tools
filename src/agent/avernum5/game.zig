//! Avernum 5's state that the agent reads, and whether the game takes input.

const std = @import("std");

/// What the game shows: 0 the title screen and its menus, 10 the world, 15 combat.
pub const mode: *const volatile i16 = @ptrFromInt(0x5592E8);
pub const mode_title = 0;
pub const mode_world = 10;
pub const mode_combat = 15;
/// The screen over the world, such as a conversation or a shop; 0 for none.
pub const screen: *const volatile i16 = @ptrFromInt(0x5592EC);
/// A script's message, with numbered options.
pub const screen_dialog = 18;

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

/// The map is made of sectors of 64 by 64 tiles, and the game keeps 3 by 3 of
/// them loaded around the party, from this sector on.
const loaded_x: *const volatile i32 = @ptrFromInt(0x161A2DC);
const loaded_y: *const volatile i32 = @ptrFromInt(0x161A2E0);
const sectors = 0x1621368;
const sector_size = 0xEF58;

/// The name of the sector that a tile lies in, as a save names its area (0x42A070).
pub fn area(x: i32, y: i32) []const u8 {
	const column = @divTrunc(x, 64) - loaded_x.*;
	const row = @divTrunc(y, 64) - loaded_y.*;

	if (column < 0 or column > 2 or row < 0 or row > 2)
		return "";
	return cString(sectors + @as(usize, @intCast(column * 3 + row)) * sector_size + 6, 40);
}

pub const coins: *const volatile i32 = @ptrFromInt(0x1618DF8);
/// The level of the area that the party is on; creatures on other levels are loaded too.
const level: *const volatile i16 = @ptrFromInt(0x161A2DA);
/// The party member whose turn it is in combat.
pub const acting: *const volatile i16 = @ptrFromInt(0x4A4C68);
/// The item that the party holds on the cursor, or -1.
pub const carried_item: *const volatile i16 = @ptrFromInt(0x71EFE8);

/// The creatures: 0 to 3 the party, 4 to 7 for others who join it, then the area's creatures.
pub const creature_count = 700;
pub const party_slots = 8;
const creatures = 0xE56AD0;
const creature_size = 0x152C;

pub const Attitude = enum { friendly, neutral, hostile };

pub const Creature = struct {
	address: usize,

	fn word(self: Creature, offset: usize) i16 {
		return @as(*const volatile i16, @ptrFromInt(self.address + offset)).*;
	}

	fn long(self: Creature, offset: usize) i32 {
		return @as(*const volatile i32, @ptrFromInt(self.address + offset)).*;
	}

	pub fn exists(self: Creature) bool {
		return self.word(2) >= 0;
	}

	pub fn name(self: Creature) []const u8 {
		const text: *const [32]u8 = @ptrFromInt(self.address + 4);
		return text[0 .. std.mem.findScalar(u8, text, 0) orelse text.len];
	}

	/// The tile the creature stands on: x grows to the east and y to the south.
	pub fn x(self: Creature) i32 {
		return self.long(0x30);
	}

	pub fn y(self: Creature) i32 {
		return self.long(0x34);
	}

	pub fn onLevel(self: Creature) bool {
		return self.word(0x38) == level.*;
	}

	/// Below 0 for a party slot that holds no one alive.
	pub fn health(self: Creature) i16 {
		return self.word(0x276);
	}

	pub fn healthMax(self: Creature) i16 {
		return self.word(0x278);
	}

	pub fn energy(self: Creature) i16 {
		return self.word(0x27A);
	}

	pub fn energyMax(self: Creature) i16 {
		return self.word(0x27C);
	}

	/// The game's own classes, as it prints them when the party looks at a
	/// creature (0x458262): from 10 hostile, 4 neutral, and below 4 friendly.
	pub fn attitude(self: Creature) Attitude {
		const value = self.word(0x27E);
		if (value >= 10)
			return .hostile;
		if (value >= 4)
			return .neutral;
		return .friendly;
	}

	/// Frames left of the creature's current action, such as walking a path.
	fn actionFrames(self: Creature) i16 {
		return self.word(0x122A);
	}
};

pub fn creature(index: usize) Creature {
	return .{ .address = creatures + index * creature_size };
}

/// Whether a party slot holds a member who is alive, by the game's own test (0x4499B0).
pub fn inParty(index: usize) bool {
	const member = creature(index);
	return member.exists() and member.health() >= 0;
}

/// The party member who leads the party in the world: the first one alive.
pub fn leader() ?usize {
	for (0..party_slots) |index| {
		if (inParty(index))
			return index;
	}
	return null;
}

/// The party member who moves: the one acting in combat, or the leader.
pub fn mover() ?usize {
	if (mode.* == mode_combat) {
		const index = acting.*;
		if (index >= 0 and index < party_slots and inParty(@intCast(index)))
			return @intCast(index);
		return null;
	}
	return leader();
}

/// Whether a party member is in the middle of an action, which keeps the world
/// from taking the next move; the same test as the game's (0x456F95).
fn partyActing() bool {
	for (0..party_slots) |index| {
		const frames = creature(index).actionFrames();

		if (inParty(index) and frames > 0 and frames <= 10)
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

/// A script's message (screen 18): up to 8 paragraphs and 8 options, each in 256 bytes.
const dialog_text = 0x4B3028;
const dialog_options = 0x4B12F0;
pub const dialog_lines = 8;

fn cString(address: usize, size: usize) []const u8 {
	const text: [*]const u8 = @ptrFromInt(address);
	return text[0 .. std.mem.findScalar(u8, text[0..size], 0) orelse size];
}

pub fn dialogText(index: usize) []const u8 {
	return cString(dialog_text + index * 0x100, 0x100);
}

pub fn dialogOption(index: usize) []const u8 {
	return cString(dialog_options + index * 0x100, 0x100);
}

/// The message log: 60 lines of 90 bytes, written in a ring.
pub const log_lines = 60;
const log_line_size = 90;
const log_text = 0x4FCC60;
/// The line the game writes next.
pub const log_next: *const volatile i16 = @ptrFromInt(0x559604);

pub fn logLine(index: usize) []const u8 {
	// The game pads some lines with spaces.
	return std.mem.trimEnd(u8, cString(log_text + index * log_line_size, log_line_size), " ");
}
