//! Avernum 5's state that the agent reads, and whether the game takes input.
//!
//! The game's texts are Windows-1252; each reader here converts one to UTF-8
//! through common.text into a buffer that the caller passes.

const std = @import("std");
const common = @import("common");

/// A buffer for one of the game's texts as UTF-8.
pub const Text = common.text.Buffer;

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
/// The loaded sectors' tiles, 192 by 192, in the grids the game keeps for them.
pub const loaded_size = 192;

/// The tile at the north-west corner of the loaded sectors.
pub fn loadedOrigin() struct { x: i32, y: i32 } {
	return .{ .x = loaded_x.* * 64, .y = loaded_y.* * 64 };
}

/// A tile's place in the grids of the loaded sectors, or null outside them.
pub fn loadedIndex(x: i32, y: i32) ?usize {
	const column = x - loaded_x.* * 64;
	const row = y - loaded_y.* * 64;

	if (column < 0 or column >= loaded_size or row < 0 or row >= loaded_size)
		return null;
	return @intCast(column * loaded_size + row);
}

/// Whether the party has seen a tile, as the game's AutoMap shows it.
pub fn seen(x: i32, y: i32) bool {
	const index = loadedIndex(x, y) orelse return false;
	return @as(*const volatile u8, @ptrFromInt(0x4E7530 + index)).* != 0;
}

/// The directions in which a step out of a tile is blocked, such as over the
/// edge of a raised floor, a bit for each: 0 north, then counter-clockwise
/// 1 north-west, 2 west, 3 south-west, 4 south, 5 south-east, 6 east, 7 north-east (0x42A8B0).
pub fn blockedSteps(x: i32, y: i32) u8 {
	const index = loadedIndex(x, y) orelse return 0;
	return @as(*const volatile u8, @ptrFromInt(0x4CC530 + index)).*;
}

pub const step_north = 0;
pub const step_west = 2;
pub const step_south = 4;
pub const step_east = 6;

/// The game's test of whether a box is clear of walls, objects and, with
/// creatures set, creatures (0x42A180). The box is a Mac rectangle in 256ths
/// of a tile. If it isn't clear, blocker gets the creature, 1000 more than the
/// object, or -1 for a wall.
const box_clear: *const fn (blocker: ?*i16, creatures: c_int, top: i32, left: i32, bottom: i32, right: i32) callconv(.c) u8 =
	@ptrFromInt(0x42A180);

pub const Ground = enum { open, wall, object, outside };

/// What stands on a tile, by the same box around its middle that the game's walk tests (0x46BEB1).
pub fn ground(x: i32, y: i32) Ground {
	var blocker: i16 = -1;

	if (loadedIndex(x, y) == null)
		return .outside;
	if (box_clear(&blocker, 0, y * 256 + 0x40, x * 256 + 0x40, y * 256 + 0xC0, x * 256 + 0xC0) != 0)
		return .open;
	return if (blocker >= 1000) .object else .wall;
}

/// The name of the sector that a tile lies in, as a save names its area (0x42A070).
pub fn area(x: i32, y: i32, buffer: *Text) []const u8 {
	const column = @divTrunc(x, 64) - loaded_x.*;
	const row = @divTrunc(y, 64) - loaded_y.*;

	if (column < 0 or column > 2 or row < 0 or row > 2)
		return "";
	return common.text.gameAt(sectors + @as(usize, @intCast(column * 3 + row)) * sector_size + 6, 40, buffer);
}

pub const coins: *const volatile i32 = @ptrFromInt(0x1618DF8);
/// The level of the area that the party is on; creatures on other levels are loaded too.
pub const level: *const volatile i16 = @ptrFromInt(0x161A2DA);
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

	pub fn name(self: Creature, buffer: *Text) []const u8 {
		return common.text.gameAt(self.address + 4, 32, buffer);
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

	/// Whether a spell summoned the creature, by the field that the game counts
	/// summoned creatures by (0x440284).
	pub fn summoned(self: Creature) bool {
		return self.word(0x1526) > 0;
	}

	/// What the creature has left of its action points in combat, in thousandths.
	pub fn actionPoints(self: Creature) i16 {
		return self.word(0x125C);
	}

	/// Frames left of the creature's current action, such as walking a path.
	fn actionFrames(self: Creature) i16 {
		return self.word(0x122A);
	}

	/// Whether the party sees the creature now, by the test that the game
	/// draws creatures by and lists them as targets with (0x4270BA, 0x458FE1).
	pub fn visible(self: Creature) bool {
		const box: *align(1) const volatile [4]i32 = @ptrFromInt(self.address + 0x44);
		return in_sight(creature_box, box[0], box[1], box[2], box[3]) != 0;
	}
};

/// Whether the party sees a hostile creature.
pub fn enemyInSight() bool {
	for (party_slots..creature_count) |index| {
		const other = creature(index);
		if (other.exists() and other.onLevel() and other.attitude() == .hostile and other.visible())
			return true;
	}
	return false;
}

/// The game's test of whether a box on the map, in 256ths of a tile, is in the
/// party's sight (0x42B400), from the grid of the tiles that it can see now.
const in_sight: *const fn (kind: i32, left: i32, top: i32, right: i32, bottom: i32) callconv(.c) u8 = @ptrFromInt(0x42B400);
/// The test's kind for a creature's box; objects have a test of their own.
const creature_box = 0;

pub fn creature(index: usize) Creature {
	return .{ .address = creatures + index * creature_size };
}

/// An item, 0x44 bytes, as party members hold them and as they lie on the ground.
pub const Item = struct {
	address: usize,

	fn word(self: Item, offset: usize) i16 {
		return @as(*const volatile i16, @ptrFromInt(self.address + offset)).*;
	}

	fn long(self: Item, offset: usize) i32 {
		return @as(*const volatile i32, @ptrFromInt(self.address + offset)).*;
	}

	fn itemType(self: Item) usize {
		return @intCast(self.word(0));
	}

	pub fn exists(self: Item) bool {
		return self.word(0) >= 0;
	}

	pub fn name(self: Item, buffer: *Text) []const u8 {
		return common.text.gameAt(item_types + self.itemType() * item_type_size, 40, buffer);
	}

	/// The equipment slot that an item of this kind goes in, or null for one
	/// that isn't worn or wielded, such as a potion; the equip routine's table (0x447023).
	pub fn equipmentSlot(self: Item) ?usize {
		const kind: usize = @intCast(@as(*const volatile i16, @ptrFromInt(item_types + self.itemType() * item_type_size + 0x28)).*);
		const slot = @as(*const volatile i16, @ptrFromInt(0x4A2658 + kind * 2)).*;
		return if (slot < 0) null else @intCast(slot);
	}

	/// The ability that using the item calls, such as healing for a potion, or
	/// -1 for an item that can't be used (0x4365E0).
	pub fn ability(self: Item) i16 {
		return @as(*const volatile i16, @ptrFromInt(item_types + self.itemType() * item_type_size + 0x32)).*;
	}

	/// The weight of one, in tenths of a pound.
	pub fn weight(self: Item) i16 {
		return @as(*const volatile i16, @ptrFromInt(item_types + self.itemType() * item_type_size + 0x2E)).*;
	}

	/// How many there are of a stackable item, or the charges left; 0 for a single item.
	pub fn charges(self: Item) i16 {
		return self.word(0x40);
	}

	/// The item belongs to someone, and taking it is stealing (0x40F1F7).
	pub fn notYours(self: Item) bool {
		return self.word(0x42) & 1 != 0;
	}

	/// The item isn't drawn and can't be taken until the party finds it, such as in a container (0x40E971).
	pub fn hidden(self: Item) bool {
		return self.word(0x42) & 2 != 0;
	}

	/// The tile of an item on the ground.
	pub fn x(self: Item) i32 {
		return self.long(0xC);
	}

	pub fn y(self: Item) i32 {
		return self.long(0x10);
	}

	pub fn onLevel(self: Item) bool {
		return self.long(0x14) == level.*;
	}
};

/// What an object is for, by the script its type names.
pub const ObjectKind = enum { door, container, @"switch", sign, stairs, portal, trap, other };

const object_kinds = [_]struct { script: []const u8, kind: ObjectKind }{
	.{ .script = "door", .kind = .door },
	.{ .script = "box", .kind = .container },
	.{ .script = "basin", .kind = .container },
	.{ .script = "dirt", .kind = .container },
	.{ .script = "eggsac", .kind = .container },
	.{ .script = "doorlever", .kind = .@"switch" },
	.{ .script = "secdoor", .kind = .@"switch" },
	.{ .script = "wheel", .kind = .@"switch" },
	.{ .script = "talkobj", .kind = .sign },
	.{ .script = "jobboard", .kind = .sign },
	.{ .script = "stairs", .kind = .stairs },
	.{ .script = "portal", .kind = .portal },
	.{ .script = "teleport", .kind = .portal },
	.{ .script = "floortrap", .kind = .trap },
};

/// Object types, 100 bytes each: the class, then the name and the script's name.
const object_types = 0x16DDE48;
const object_type_size = 0x64;
/// The class of the objects that the party can use, such as doors, boxes and levers.
const usable_class = 11;

/// An object in the area, such as a door, a box, a lever or a lamp, 0x350 bytes.
pub const Object = struct {
	address: usize,

	fn word(self: Object, offset: usize) i16 {
		return @as(*const volatile i16, @ptrFromInt(self.address + offset)).*;
	}

	fn long(self: Object, offset: usize) i32 {
		return @as(*const volatile i32, @ptrFromInt(self.address + offset)).*;
	}

	fn objectType(self: Object) usize {
		return @intCast(self.word(2));
	}

	pub fn exists(self: Object) bool {
		return self.word(2) >= 0;
	}

	pub fn name(self: Object, buffer: *Text) []const u8 {
		return common.text.gameAt(object_types + self.objectType() * object_type_size + 2, 0x1C, buffer);
	}

	/// Whether the party can use the object, as a click on it does.
	pub fn usable(self: Object) bool {
		return @as(*const volatile i16, @ptrFromInt(object_types + self.objectType() * object_type_size)).* == usable_class;
	}

	pub fn kind(self: Object) ObjectKind {
		var buffer: Text = undefined;
		const script = common.text.gameAt(object_types + self.objectType() * object_type_size + 0x1E, 0x22, &buffer);
		for (object_kinds) |entry| {
			if (std.mem.eql(u8, script, entry.script))
				return entry.kind;
		}
		return .other;
	}

	/// Whether the object stands in the way, as a closed door does.
	pub fn blocks(self: Object) bool {
		return self.word(6) != 0;
	}

	pub fn x(self: Object) i32 {
		return self.long(0x14);
	}

	pub fn y(self: Object) i32 {
		return self.long(0x18);
	}

	pub fn onLevel(self: Object) bool {
		return self.word(0x1C) == level.*;
	}
};

pub const object_count = 1000;
const objects = 0xD63830;

pub fn object(index: usize) Object {
	return .{ .address = objects + index * 0x350 };
}

/// Item types: the name in the first 40 bytes, and the weight of one at 0x2E.
pub const item_types = 0x16D2A68;
pub const item_type_size = 0x5C;

/// The items on the ground in the loaded area.
pub const ground_item_count = 2000;
const ground_items = 0xE328B0;

pub fn groundItem(index: usize) Item {
	return .{ .address = ground_items + index * 0x44 };
}

/// A party member's items: 13 equipped, 4 for quick use, and 33 in the pack.
pub const equipment_slots = 13;
pub const quick_slots = 4;
pub const pack_slots = 33;
pub const first_quick_slot = equipment_slots;
pub const first_pack_slot = equipment_slots + quick_slots;
/// The equipment slot of the missile weapon that a member fires (0x43E3B6).
pub const missile_weapon_slot = 10;
/// The equipment slots' names, by the kinds of item that the equip routine's
/// table puts in each (0x447023): one-handed and two-handed weapons go in the
/// weapon slot, robes and armour in the armour slot, bows and thrown weapons
/// in the missile weapon slot, and nothing in the last slot.
pub const equipment_slot_names = [equipment_slots][]const u8{
	"weapon", "cloak",    "armour",   "shield",         "gloves", "belt", "boots",
	"ring",   "leggings", "necklace", "missile weapon", "helmet", "",
};

pub fn memberItem(member: usize, slot: usize) Item {
	return .{ .address = creature(member).address + 0x4C0 + slot * 0x44 };
}

/// Calls the game's routine for a creature's statistic (0x4465D0), which takes
/// the record in ESI and the statistic in DI and adds the bonuses of items and
/// species to the base value.
fn statisticRoutine() callconv(.naked) void {
	asm volatile (
		\\pushl %%esi
		\\pushl %%edi
		\\movl 12(%%esp), %%esi
		\\movl 16(%%esp), %%edi
		\\movl $0x4465D0, %%eax
		\\calll *%%eax
		\\popl %%edi
		\\popl %%esi
		\\retl
	);
}

/// A creature's statistic as the game counts it: its skills, and from 40 on
/// the level at which it knows each spell. The type must say that it
/// returns: Zig calls the routine directly and trusts its own type.
pub fn statistic(index: usize, which: usize) i16 {
	const routine: *const fn (record: usize, which: u32) callconv(.c) i16 = @ptrCast(&statisticRoutine);
	return routine(creature(index).address, @intCast(which));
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

/// One of the game's texts, the string resource 300 × group + number, as the
/// game loads it; empty if there is none.
pub fn text(group: i32, number: i32, buffer: *Text) []const u8 {
	const routine: *const fn (buffer: *[256]u8, group: i32, number: i32) callconv(.c) void = @ptrCast(&textRoutine);
	var loaded: [256]u8 = @splat(0);

	routine(&loaded, group, number);
	const converted = common.text.fromGame(&loaded, buffer);
	// The routine turns the texts' bars into the carriage returns that the game breaks lines at.
	for (buffer[0..converted.len]) |*character| {
		if (character.* == '\r')
			character.* = '\n';
	}
	return converted;
}

/// Calls the game's test of whether the player controls a creature (0x43C6F0),
/// which takes the record in EAX and answers in AL.
fn controlledRoutine() callconv(.naked) void {
	asm volatile (
		\\movl 4(%%esp), %%eax
		\\movl $0x43C6F0, %%ecx
		\\calll *%%ecx
		\\retl
	);
}

/// Whether the player controls a creature. In combat a party member who is
/// charmed or terrified isn't controlled: the game ignores the player's input
/// on their turn (0x44EC96) and plays it as a creature's turn.
pub fn controlled(index: usize) bool {
	const routine: *const fn (record: usize) callconv(.c) u8 = @ptrCast(&controlledRoutine);
	return routine(creature(index).address) != 0;
}

/// Calls the game's routine that centres the view on a point (0x42F500),
/// which takes the point in EAX and ECX, in 256ths of a tile.
fn centreRoutine() callconv(.naked) void {
	asm volatile (
		\\movl 4(%%esp), %%eax
		\\movl 8(%%esp), %%ecx
		\\movl $0x42F500, %%edx
		\\calll *%%edx
		\\retl
	);
}

/// Centres the view on a creature, as the game does for the party member who
/// walks when its Auto Scroll Terrain View While Walk setting is on (0x46BB11).
pub fn centreView(index: usize) void {
	const routine: *const fn (x: i32, y: i32) callconv(.c) void = @ptrCast(&centreRoutine);
	const record = creature(index);

	routine(record.long(0x28), record.long(0x2C));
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

/// Whether it is the turn of a party member who can act in combat. The game's
/// combat update (0x4071B0), which runs at the end of every other tick, passes
/// the turn on once the one acting has no action points left, and plays the
/// turn of a creature that the player doesn't control. The game reads input
/// all the while, so the input handler's reads don't show when it passes.
fn partyTurn() bool {
	const index = acting.*;

	if (index < 0 or index >= party_slots or !inParty(@intCast(index)))
		return false;
	const member = creature(@intCast(index));
	return member.onLevel() and member.actionPoints() > 0 and controlled(@intCast(index));
}

/// Whether the game is in the middle of something and won't take the next key or click.
pub fn busy() bool {
	const shown = mode.*;

	if (input_delay.* > 0)
		return true;
	// In combat the world takes input only on the party's turns; the creatures' turns come in between.
	// A screen such as a script's message takes input on anyone's turn.
	if (shown == mode_combat and (animating() != 0 or (screen.* == 0 and !partyTurn())))
		return true;
	if ((shown == mode_world or shown == mode_combat) and screen.* == 0)
		return script_holds_input.* != 0 or partyActing();
	return false;
}

/// A script's message (screen 18): up to 8 paragraphs and 8 options, each in 256 bytes.
const dialog_text = 0x4B3028;
const dialog_options = 0x4B12F0;
pub const dialog_lines = 8;

pub fn dialogText(index: usize, buffer: *Text) []const u8 {
	return common.text.gameAt(dialog_text + index * 0x100, 0x100, buffer);
}

pub fn dialogOption(index: usize, buffer: *Text) []const u8 {
	return common.text.gameAt(dialog_options + index * 0x100, 0x100, buffer);
}

/// The message log: 60 lines of 90 bytes, written in a ring.
pub const log_lines = 60;
const log_line_size = 90;
const log_text = 0x4FCC60;
/// The line the game writes next.
pub const log_next: *const volatile i16 = @ptrFromInt(0x559604);

pub fn logLine(index: usize, buffer: *Text) []const u8 {
	return common.text.gameAt(log_text + index * log_line_size, log_line_size, buffer);
}
