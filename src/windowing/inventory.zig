//! Ctrl-click in the inventory window of Avernum 4, 5 and 6 moves an item
//! between the On Ground area and the pack of the member whose inventory is
//! open. In Avernum 4 and 5 the game's own Ctrl-click shows the item's
//! description, which right-click shows too. In Avernum 6 it splits a stack,
//! which Shift-click does too.
//!
//! On the ground in Avernum 4 and 5, the item's letter key already takes it
//! straight into the pack: it calls the window's click handler with the area's
//! box as a button, 100 and up, where a click picks the item up onto the
//! cursor. Ctrl-click takes the same path, by a change to the handler's code,
//! so the game's own rules hold: coins go to the party, combat costs action
//! points, an item that isn't the party's can be seen taken, and a full pack
//! leaves the item on the cursor. In Avernum 6 a click already takes the item
//! into the pack.
//!
//! In the pack, Ctrl-click picks the item up onto the cursor as a click does,
//! and then calls the handler with the On Ground area's first box as the
//! button, which puts the item on the cursor down on the ground or in the open
//! container. If the game can't put it down, the item goes back where it was.
//! While the On Ground area isn't there, Ctrl-click does what the game's own
//! does.

const std = @import("std");
const common = @import("common");

const item_size = 0x44;
const Item = [item_size]u8;
/// The handler's button for the On Ground area's first box; the next boxes count on from it.
const first_ground_box = 100;

pub const Patch = struct {
	address: usize,
	expected: []const u8,
	replacement: []const u8,
};

pub const Register = enum { ebp, edi };

pub const Handler = union(enum) {
	/// handler(button, mode, x, y)
	button_first: usize,
	/// handler(x, y, button, mode)
	position_first: usize,
};

/// What differs between the games.
pub const Game = struct {
	/// Ctrl-click on the ground: in place of the description, the box's letter key's button, and on to the plain click.
	/// Null where a click already takes the item into the pack.
	ground: ?Patch,
	/// Ctrl-click in the pack: the call of the Ctrl routine, the test, and the jump.
	pack_branch: usize,
	pack_branch_expected: []const u8,
	/// The register that holds the item's slot in the pack's branch, and what
	/// to multiply it by for the item's offset from the member's first item.
	slot_register: Register,
	slot_scale: usize,
	/// Where the pack's click goes on: to Shift and the plain click, to the game's own Ctrl-click, and to its end.
	plain: usize,
	ctrl: usize,
	done: usize,
	/// The game's routine that tells whether Ctrl is down.
	ctrl_down: usize,
	handler: Handler,
	/// An i16, not 0 while the inventory window shows no On Ground area, as in a shop.
	ground_area_hidden: usize,
	/// An i16, the member whose inventory is open.
	member: usize,
	/// The first item of the first member, and the size of a member's record.
	member_items: usize,
	member_size: usize,
	/// The item on the cursor.
	cursor: usize,
	/// The game's routine that empties an item, taking it in ECX, or 0 to set its first word to -1.
	empty_item: usize,
};

/// Avernum 4 v1.0.1: the click handler 0x41E280, the ground boxes' Ctrl branch
/// at 0x41E740 and the pack's at 0x41F7C7.
pub const avernum4: Game = .{
	.ground = .{
		.address = 0x41E749,
		.expected = "\x8B\x85\xD0\xF9\xFF\xFF\x50\x6A\x01\x0F\xBF\x1C\x5D\xB8\xFA\x96\x00\x89\xD8\xC1\xE0\x04\x01\xD8\x83\x0C\x24\x00\x83\xEC\x44\x8D\x34\x85\x68\xA9\x4B\x01\x89\xE7\xB9\x11\x00\x00\x00\xF3\xA5\xE8\x03\x21\x00\x00\x83\xC4\x4C\xE9\xC5\x02\x00\x00",
		// mov eax, [ebp-0x630], the box; add eax, 100; mov [ebp+0x10], ax, the button; jmp 0x41E785
		.replacement = &padded("\x8B\x85\xD0\xF9\xFF\xFF" ++ "\x83\xC0\x64" ++ "\x66\x89\x45\x10" ++ "\xEB\x2D", 60),
	},
	.pack_branch = 0x41F7C7,
	.pack_branch_expected = "\xE8\x64\xA8\xFE\xFF\x84\xC0\x74\x40",
	.slot_register = .edi,
	.slot_scale = item_size,
	.plain = 0x41F810,
	.ctrl = 0x41F7D0,
	.done = 0x41F903,
	.ctrl_down = 0x40A030,
	.handler = .{ .position_first = 0x41E280 },
	.ground_area_hidden = 0x15F25AE,
	.member = 0x15F2618,
	.member_items = 0xEC5D64,
	.member_size = 0x1420,
	.cursor = 0x15F21AC,
	.empty_item = 0x43F2F0,
};

/// Avernum 5 v1.0.1: the click handler 0x40EDB0, the ground boxes' Ctrl branch
/// at 0x40F26A and the pack's at 0x4100B9.
pub const avernum5: Game = .{
	.ground = .{
		.address = 0x40F273,
		.expected = "\x8B\x54\x24\x14\x0F\xBF\xC1\x52\x8B\xC8\xC1\xE1\x04\x03\xC8\x6A\x01\x8D\x34\x8D\xB0\x28\xE3\x00\x83\xEC\x44\xB9\x11\x00\x00\x00\x8B\xFC\xF3\xA5\xE8\xB4\x1F\x00\x00\x83\xC4\x4C\xE9\x5F\x02\x00\x00",
		// mov eax, [esp+0x14], the box; add eax, 100; mov [esp+0x5C0], ax, the button; jmp 0x40F2A4
		.replacement = &padded("\x8B\x44\x24\x14" ++ "\x83\xC0\x64" ++ "\x66\x89\x84\x24\xC0\x05\x00\x00" ++ "\xEB\x20", 49),
	},
	.pack_branch = 0x4100B9,
	.pack_branch_expected = "\xE8\x72\x6E\x04\x00\x84\xC0\x0F\x84\xAB\x00\x00\x00",
	.slot_register = .ebp,
	.slot_scale = 1,
	.plain = 0x410171,
	.ctrl = 0x4100C6,
	.done = 0x41026C,
	.ctrl_down = 0x456F30,
	.handler = .{ .button_first = 0x40EDB0 },
	.ground_area_hidden = 0x559158,
	.member = 0x4B3A40,
	.member_items = 0xE56F90,
	.member_size = 0x152C,
	.cursor = 0x71EFE8,
	.empty_item = 0,
};

/// Avernum 6 v1.0.1: the click handler 0x40C610 and the pack's Ctrl branch at
/// 0x40DF12, where Ctrl-click and Shift-click go on to split a stack at
/// 0x40DF28. The On Ground area isn't there while the pack's items can be
/// marked for sale.
pub const avernum6: Game = .{
	.ground = null,
	.pack_branch = 0x40DF12,
	.pack_branch_expected = "\xE8\xF9\xB1\x01\x00\x84\xC0\x75\x0D",
	.slot_register = .edi,
	.slot_scale = 1,
	.plain = 0x40DF1B,
	.ctrl = 0x40DF28,
	.done = 0x40E011,
	.ctrl_down = 0x429110,
	.handler = .{ .button_first = 0x40C610 },
	.ground_area_hidden = 0x76AB48,
	.member = 0x6B3D28,
	.member_items = 0x9A9240,
	.member_size = 0x1620,
	.cursor = 0xF36FB0,
	.empty_item = 0,
};

/// Code followed by NOPs up to a size.
fn padded(comptime code: []const u8, comptime size: usize) [size]u8 {
	var bytes: [size]u8 = @splat(0x90);
	@memcpy(bytes[0..code.len], code);
	return bytes;
}

var game: *const Game = undefined;

fn itemAt(address: usize) *Item {
	return @ptrFromInt(address);
}

fn exists(item: *const Item) bool {
	return std.mem.readInt(i16, item[0..2], .little) >= 0;
}

/// Calls a routine of the game that takes an object in ECX.
fn callWithEcx() callconv(.naked) void {
	asm volatile (
		\\movl 8(%%esp), %%ecx
		\\jmpl *4(%%esp)
	);
}

fn empty(item: *Item) void {
	if (game.empty_item == 0) {
		std.mem.writeInt(i16, item[0..2], -1, .little);
		return;
	}
	const call: *const fn (routine: usize, object: usize) callconv(.c) void = @ptrCast(&callWithEcx);
	call(game.empty_item, @intFromPtr(item));
}

/// Clicks the On Ground area's first box, by the button that its letter key gives, at no point of the window.
fn clickGroundArea() void {
	switch (game.handler) {
		.button_first => |address| {
			const handler: *const fn (button: i32, mode: i32, x: i32, y: i32) callconv(.c) void = @ptrFromInt(address);
			handler(first_ground_box, 0, -1, -1);
		},
		.position_first => |address| {
			const handler: *const fn (x: i32, y: i32, button: i32, mode: i32) callconv(.c) void = @ptrFromInt(address);
			handler(-1, -1, first_ground_box, 0);
		},
	}
}

/// Ctrl-click on an item in the pack, from the pack's click branch, which
/// goes on where this returns. The slot is in the game's slot register.
fn packClick(slot: u32) callconv(.c) usize {
	const ctrl_down: *const fn () callconv(.c) u8 = @ptrFromInt(game.ctrl_down);
	const hidden: *const i16 = @ptrFromInt(game.ground_area_hidden);
	const member: *const i16 = @ptrFromInt(game.member);
	const cursor = itemAt(game.cursor);

	if (ctrl_down() == 0)
		return game.plain;
	if (hidden.* != 0 or member.* < 0 or exists(cursor))
		return game.ctrl;
	const item = itemAt(game.member_items + @as(usize, @intCast(member.*)) * game.member_size + slot * game.slot_scale);
	if (!exists(item))
		return game.ctrl;
	cursor.* = item.*;
	empty(item);
	clickGroundArea();
	if (exists(cursor)) {
		item.* = cursor.*;
		empty(cursor);
	}
	return game.done;
}

comptime {
	@export(&packClick, .{ .name = "inventory_pack_click", .visibility = .hidden });
}

/// The pack's click branch calls this with the slot in EBP, and jumps where EAX says.
fn packClickFromEbp() callconv(.naked) void {
	asm volatile (
		\\pushl %%ebp
		\\calll _inventory_pack_click
		\\addl $4, %%esp
		\\retl
	);
}

/// The pack's click branch calls this with the slot in EDI, and jumps where EAX says.
fn packClickFromEdi() callconv(.naked) void {
	asm volatile (
		\\pushl %%edi
		\\calll _inventory_pack_click
		\\addl $4, %%esp
		\\retl
	);
}

/// Changes the inventory window's code; called once when the DLL is loaded into the game.
pub fn start(started: *const Game) void {
	game = started;
	if (game.ground) |ground|
		_ = common.image.patchCode(ground.address, ground.expected, ground.replacement);

	// call the routine above; jmp eax; and NOPs over the rest of the branch.
	var branch: [16]u8 = @splat(0x90);
	const routine = switch (game.slot_register) {
		.ebp => @intFromPtr(&packClickFromEbp),
		.edi => @intFromPtr(&packClickFromEdi),
	};
	const length = game.pack_branch_expected.len;
	branch[0] = 0xE8;
	std.mem.writeInt(i32, branch[1..5], @intCast(@as(isize, @intCast(routine)) - @as(isize, @intCast(game.pack_branch + 5))), .little);
	branch[5] = 0xFF;
	branch[6] = 0xE0;
	_ = common.image.patchCode(game.pack_branch, game.pack_branch_expected, branch[0..length]);
}
