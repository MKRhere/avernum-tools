//! The shop screen that a conversation opens (0x41D920): its entries for the
//! state, and buy, which clicks an entry's Buy button as a player does, so
//! that the game itself checks the coins, puts the item in the shopper's pack,
//! takes the price and counts the stock down (0x41DD1C, 0x41DFB1).
//!
//! A merchant's conversation can also open the inventory to sell (0x40E768),
//! with a Coins icon by each item; sell does what a click on one does
//! (0x40F65F), through the game's routine that sells an item.

const std = @import("std");
const common = @import("common");
const json = common.json;
const core = @import("root");
const actions = @import("actions.zig");
const game = @import("game.zig");
const inventory = @import("inventory.zig");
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
	var buffer: game.Text = undefined;
	out.key("name");
	if (item_entry.statistic()) |statistic| {
		if (statistic >= first_spell and statistic < first_spell + spell_count)
			out.string(spells.name(statistic - first_spell, &buffer))
		else
			out.string(game.text(3, @intCast(statistic + 1), &buffer));
	} else {
		const kind: usize = @intCast(item_entry.what);
		out.string(common.text.gameAt(game.item_types + kind * game.item_type_size, 0x28, &buffer));
	}
}

/// The open shop's name, prices, shopper and entries, each by its number.
pub fn write(out: *json.Writer) void {
	var buffer: game.Text = undefined;
	out.key("shop");
	out.objectBegin();
	out.key("name");
	out.string(common.text.gameAt(shop_name, 256, &buffer));
	out.key("prices");
	const names: *const [7]usize = @ptrFromInt(markup_names);
	out.string(common.text.gameAt(names[@intCast(markup_level.*)], 40, &buffer));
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
		if (item_entry.statistic()) |statistic| {
			out.key("level");
			out.int(game.statistic(@intCast(shopper.*), statistic));
		} else if (item_entry.left < unlimited) {
			// The screen counts only items; a spell or skill can be learned more than once.
			out.key("left");
			out.int(item_entry.left);
		}
		out.objectEnd();
	}
	out.arrayEnd();
	out.objectEnd();
}

// buy: action.values from 3 on, around the one that actions.pressKey uses.
const bought_entry = 3;
const coins_before = 4;
const buyer = 5;
const buyer_chosen = 7;
const left_button = 0;

// The stages of choosing a party member with the number keys, in an action value.
const unchosen = 0;
const choosing = 1;
const chosen = 2;

/// Presses the number key of the member in the value at wanted unless the
/// screen already has them, which current says; returns true once it does.
/// The game takes a key while it is down, so the member changes before the
/// key is up again, and the step goes on only after that.
fn chooseMember(action: *core.Action, stage: usize, wanted: usize, current: i16) bool {
	if (action.values[stage] == unchosen)
		action.values[stage] = if (current == action.values[wanted]) chosen else choosing;
	if (action.values[stage] == choosing) {
		if (!actions.pressKey(action, .{ .code = 0x02 + @as(u8, @intCast(action.values[wanted])) }))
			return false;
		action.values[stage] = chosen;
	}
	return true;
}

/// The shop's message without the bars at which the screen breaks its lines.
fn writeMessage(out: *json.Writer) void {
	var message: game.Text = undefined;
	var buffer: game.Text = undefined;
	var length: usize = 0;
	for (common.text.gameAt(shop_message, 256, &message)) |character| {
		if (character == '|')
			continue;
		buffer[length] = character;
		length += 1;
	}
	out.key("message");
	out.string(buffer[0..length]);
}

fn buyStep(action: *core.Action) callconv(.c) core.StepResult {
	if (actions.timedOut(action))
		return .done;
	// The number keys choose the shopper while the shop is open, and the entries' prices follow.
	if (!chooseMember(action, buyer_chosen, buyer, shopper.*))
		return .wait;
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
	writeMessage(action.out);
	return actions.finish(action);
}

/// Whether the inventory is open to sell items.
pub fn selling() bool {
	return game.screen.* == screen_inventory and @as(*const volatile i16, @ptrFromInt(0x559158)).* != 0;
}

const screen_inventory = 10;
/// The party member whose items the inventory shows, which the number keys change.
const inventory_member: *const volatile i16 = @ptrFromInt(0x4B3A40);

/// Calls the game's routine for what the party gets for an item, all of a
/// stack (0x436690): a quarter of its value, or nothing for an item that
/// can't be sold. It takes the item in EAX.
fn sellPriceRoutine() callconv(.naked) void {
	asm volatile (
		\\movl 4(%%esp), %%eax
		\\movl $0x436690, %%ecx
		\\calll *%%ecx
		\\retl
	);
}

/// Calls the game's routine that sells some of an item (0x451AE0), which
/// takes how many in EAX and on the stack the item's place among the items of
/// the member that the inventory shows; it takes them from the item and adds
/// their price to the coins.
fn sellRoutine() callconv(.naked) void {
	asm volatile (
		\\movl 4(%%esp), %%eax
		\\pushl 8(%%esp)
		\\movl $0x451AE0, %%ecx
		\\calll *%%ecx
		\\addl $4, %%esp
		\\retl
	);
}

pub fn sellPrice(item: game.Item) i16 {
	const routine: Value = @ptrCast(&sellPriceRoutine);
	return routine(@ptrFromInt(item.address));
}

// sell: action.values from 3 on, around the one that actions.pressKey uses.
const seller = 3;
const sold_place = 4;
const sold_count = 5;
const sell_coins = 7;
const seller_chosen = 8;

fn sellStep(action: *core.Action) callconv(.c) core.StepResult {
	if (actions.timedOut(action))
		return .done;
	const member: usize = @intCast(action.values[seller]);
	// The inventory shows one member's items, and the game sells from those.
	if (!chooseMember(action, seller_chosen, seller, inventory_member.*))
		return .wait;
	if (!actions.isReady(action))
		return .wait;
	const item = game.memberItem(member, @intCast(action.values[sold_place]));
	// Read before the game sells the item and empties its slot.
	var name_buffer: game.Text = undefined;
	const name = item.name(&name_buffer);
	const sell: *const fn (count: i32, place: i32) callconv(.c) void = @ptrCast(&sellRoutine);
	sell(action.values[sold_count], action.values[sold_place]);
	const earned = game.coins.* - action.values[sell_coins];
	action.out.key("sold");
	action.out.string(name);
	action.out.key("count");
	action.out.int(action.values[sold_count]);
	action.out.key("price");
	action.out.int(earned);
	action.out.key("coins");
	action.out.int(game.coins.*);
	return actions.finish(action);
}

pub fn beginSell(action: *core.Action) bool {
	const request = action.request;
	const member = request.int(request.get(0, "member"), -1);
	const slot = request.int(request.get(0, "slot"), -1);

	if (!selling()) {
		core.fail(action, "the inventory isn't open to sell; ask a merchant to trade, then choose to sell");
		return false;
	}
	if (member < 0 or member > 3 or !game.inParty(@intCast(member))) {
		core.fail(action, "member must be the slot of a party member who is alive, 0 to 3");
		return false;
	}
	if (slot < 0 or slot >= game.pack_slots or !game.memberItem(@intCast(member), game.first_pack_slot + @as(usize, @intCast(slot))).exists()) {
		core.fail(action, "slot must be the slot of an item in the member's pack, as the state lists them");
		return false;
	}
	const place = game.first_pack_slot + @as(usize, @intCast(slot));
	const item = game.memberItem(@intCast(member), place);
	var name: game.Text = undefined;
	if (sellPrice(item) <= 0) {
		const message: [:0]const u8 = std.mem.printSentinel(&action.text, "the merchant won't pay anything for {s}", .{item.name(&name)}, 0) catch "the merchant won't pay anything for that";
		core.fail(action, message);
		return false;
	}
	// The game sells all of an item, and asks how many only of a stack (0x40F63D).
	const all = @max(item.charges(), 1);
	const count_token = request.get(0, "count");
	const count = request.int(count_token, all);
	if (count_token >= 0 and !inventory.isStack(item) and count != all) {
		const message: [:0]const u8 = std.mem.printSentinel(&action.text, "count is for a stack, and {s} isn't one", .{item.name(&name)}, 0) catch "count is for a stack";
		core.fail(action, message);
		return false;
	}
	if (count < 1 or count > all) {
		const message: [:0]const u8 = std.mem.printSentinel(&action.text, "count must be from 1 to {d}", .{all}, 0) catch "count must be within the stack";
		core.fail(action, message);
		return false;
	}
	action.values[seller] = member;
	action.values[sold_place] = @intCast(place);
	action.values[sold_count] = count;
	action.values[sell_coins] = game.coins.*;
	action.values[seller_chosen] = unchosen;
	actions.begin(action, &sellStep);
	return true;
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
	const member = action.request.int(action.request.get(0, "member"), shopper.*);
	if (member < 0 or member > 3 or !game.inParty(@intCast(member))) {
		core.fail(action, "member must be the slot of a party member who is alive, 0 to 3");
		return false;
	}
	action.values[bought_entry] = index;
	action.values[coins_before] = game.coins.*;
	action.values[buyer] = member;
	action.values[buyer_chosen] = unchosen;
	actions.begin(action, &buyStep);
	return true;
}
