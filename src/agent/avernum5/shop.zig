//! The shop screen that a conversation opens (0x41D920): its entries for the
//! state, and buy, which clicks an entry's Buy button as a player does, so
//! that the game itself checks the coins, puts the item in the shopper's pack,
//! takes the price and counts the stock down (0x41DD1C, 0x41DFB1).

const std = @import("std");
const json = @import("common").json;
const core = @import("root");
const actions = @import("actions.zig");
const game = @import("game.zig");
const spells = @import("spells.zig");

pub const screen_shop = 27;

const shop_number: *const volatile i16 = @ptrFromInt(0x4B6760);
const markup_level: *const volatile i16 = @ptrFromInt(0x4B0588);
/// The party member whose pack gets what is bought: the one selected when the shop opened.
const shopper: *const volatile i16 = @ptrFromInt(0x4B393C);
const shop_name = 0x4AEC50;
/// The line at the foot of the screen, which says what the last click did.
const shop_message = 0x4B3838;
/// Each markup level's price factor in tenths, and its name.
const markups = 0x4A3818;
const markup_names = 0x4A37FC;

/// Every shop's entries, 25 each, of which the screen shows 24 (0x41E0DD).
/// An entry is the item type, or 500 more than a statistic that the shop
/// teaches, such as a spell, and a thousand for each one left after the first;
/// from 25 left the screen shows no count, as for a stock that doesn't run out.
const entries = 0x161A4EE;
const shop_entries = 25;
pub const page_entries = 24;
const unlimited = 25;
const statistic_entry = 500;
/// The base cost of learning each statistic.
const statistic_costs = 0x4A3570;
/// The first statistic that is a spell, as the spells tool counts them.
const first_spell = 40;
const spell_count = 40;

/// Each entry's rectangles on the screen, 0x50 bytes; the last is its Buy button.
const entry_rectangles = 0x4AEDF8;
const entry_rectangles_size = 0x50;
const buy_button = 0x40;

const Entry = struct {
	/// The item type, or for a statistic statistic_entry more than the statistic.
	what: i32,
	left: i32,

	fn statistic(self: Entry) ?usize {
		return if (self.what >= statistic_entry) @intCast(self.what - statistic_entry) else null;
	}
};

fn entry(index: usize) ?Entry {
	const number: usize = @intCast(shop_number.*);
	const value = @as(*const volatile i16, @ptrFromInt(entries + (number * shop_entries + index) * 2)).*;
	if (value < 0)
		return null;
	return .{ .what = @rem(value, 1000), .left = @divTrunc(value, 1000) + 1 };
}

fn markup() i32 {
	return @as(*const volatile i16, @ptrFromInt(markups + @as(usize, @intCast(markup_level.*)) * 2)).*;
}

/// Calls the game's routine for an item's value in coins (0x436620), which takes the item in EAX.
fn valueRoutine() callconv(.naked) void {
	asm volatile (
		\\movl 4(%%esp), %%eax
		\\movl $0x436620, %%ecx
		\\calll *%%ecx
		\\retl
	);
}

const Value = *const fn (item: *const [0x44]u8) callconv(.c) i16;

/// What an entry costs, as the screen works it out (0x41E51A, 0x41DC0B): an
/// item's value, or the statistic's cost, more for each time the shopper has
/// trained in it, times the markup.
fn price(item_entry: Entry) i32 {
	if (item_entry.statistic()) |statistic| {
		const cost = @as(*const volatile i16, @ptrFromInt(statistic_costs + statistic * 2)).*;
		const trained = @as(*const volatile i16, @ptrFromInt(game.creature(@intCast(shopper.*)).address + 0x362 + statistic * 2)).*;
		return @divTrunc(@divTrunc(@as(i32, cost) * (trained + 10), 10) * markup(), 10);
	}
	// The item as the shop makes it: of that type, with the charges that its type starts with.
	var item: [0x44]u8 = @splat(0);
	const kind: usize = @intCast(item_entry.what);
	@as(*align(1) i16, @ptrCast(&item[0])).* = @intCast(item_entry.what);
	@as(*align(1) i16, @ptrCast(&item[0x40])).* = @as(*const volatile i16, @ptrFromInt(game.item_types + kind * game.item_type_size + 0x2C)).*;
	const value: Value = @ptrCast(&valueRoutine);
	return @divTrunc(@as(i32, value(&item)) * markup(), 10);
}

fn writeEntryName(out: *json.Writer, item_entry: Entry) void {
	var buffer: [256]u8 = undefined;
	out.key("name");
	if (item_entry.statistic()) |statistic| {
		if (statistic >= first_spell and statistic < first_spell + spell_count)
			out.string(spells.name(statistic - first_spell))
		else
			out.string(game.text(3, @intCast(statistic + 1), &buffer));
	} else {
		const kind: usize = @intCast(item_entry.what);
		out.string(game.cString(game.item_types + kind * game.item_type_size, 0x28));
	}
}

/// The open shop's name, prices, shopper and entries, each by its number.
pub fn write(out: *json.Writer) void {
	out.key("shop");
	out.objectBegin();
	out.key("name");
	out.string(game.cString(shop_name, 256));
	out.key("prices");
	const names: *const [7]usize = @ptrFromInt(markup_names);
	out.string(game.cString(names[@intCast(markup_level.*)], 40));
	out.key("shopper");
	out.int(shopper.*);
	out.key("entries");
	out.arrayBegin();
	for (0..page_entries) |index| {
		const item_entry = entry(index) orelse continue;
		out.objectBegin();
		out.key("entry");
		out.int(@intCast(index));
		writeEntryName(out, item_entry);
		out.key("kind");
		out.string(if (item_entry.statistic()) |statistic| (if (statistic >= first_spell) "spell" else "skill") else "item");
		out.key("price");
		out.int(price(item_entry));
		if (item_entry.left < unlimited) {
			out.key("left");
			out.int(item_entry.left);
		}
		if (item_entry.statistic()) |statistic| {
			out.key("level");
			out.int(game.statistic(@intCast(shopper.*), statistic));
		}
		out.objectEnd();
	}
	out.arrayEnd();
	out.objectEnd();
}

// buy: action.values from 3 on, around the one that actions.clickAt uses.
const bought_entry = 3;
const coins_before = 4;
const left_button = 0;

fn buyStep(action: *core.Action) callconv(.c) core.StepResult {
	if (actions.timedOut(action))
		return .done;
	const index: usize = @intCast(action.values[bought_entry]);
	const button: *const [4]i32 = @ptrFromInt(entry_rectangles + index * entry_rectangles_size + buy_button);
	if (!actions.clickAt(action, @divTrunc(button[0] + button[2], 2), @divTrunc(button[1] + button[3], 2), left_button))
		return .wait;
	const spent = action.values[coins_before] - game.coins.*;
	action.out.key("bought");
	action.out.boolean(spent > 0);
	if (spent > 0) {
		action.out.key("price");
		action.out.int(spent);
	}
	action.out.key("coins");
	action.out.int(game.coins.*);
	action.out.key("message");
	action.out.string(game.cString(shop_message, 256));
	return actions.finish(action);
}

pub fn beginBuy(action: *core.Action) bool {
	const index = action.request.int(action.request.get(0, "entry"), -1);

	if (game.screen.* != screen_shop) {
		core.fail(action, "no shop is open; ask a merchant to trade, then choose to buy");
		return false;
	}
	if (index < 0 or index >= page_entries or entry(@intCast(index)) == null) {
		core.fail(action, "entry must be the number of one of the shop's entries, as the state lists them");
		return false;
	}
	action.values[bought_entry] = index;
	action.values[coins_before] = game.coins.*;
	actions.begin(action, &buyStep);
	return true;
}
