/*
 * Shop actions: buy, sell, identify and leaving the shop. The game has no
 * routines of its own for selling and identifying; they repeat the inline code
 * of its inventory click handler (0x49465B and 0x4945F8).
 */
#include <stdio.h>

#include "avernum3.h"
#include "game.h"

#define MAX_GOLD 15000
/* u8: 3 means the party can't buy mage spells, which the game only finds out after taking the gold. */
#define SPELL_BAN 0xC5CB16u
#define SHOP_TYPE_MAGE_SPELLS 10

static struct {
	int entry;
	int pc;
	int slot;
} request;

/* Spell entries are 800 + n for mage spells and 900 + n for priest spells. */
int shop_spell_level(int pc, int code)
{
	if (code < 800 || code >= 1000 || code % 100 >= SPELL_COUNT)
		return -1;
	return creature(pc)[(code >= 900 ? CREATURE_PRIEST_SPELLS : CREATURE_MAGE_SPELLS) + code % 100];
}

int shop_buys_items(void)
{
	int page = GAME_I16(INVENTORY_PAGE);

	return GAME_I16(SCREEN) == SCREEN_SHOP && page >= 3 && page <= 5;
}

/*
 * As the inventory draws its sell button (0x4A2AB0): only for identified items
 * that aren't cursed. The agent also keeps the Orb of Thralni, a quest item.
 */
int item_sellable(const struct game_item *item)
{
	return item->type > 0 && item->type != ITEM_ORB_OF_THRALNI && (item->flags & ITEM_IDENTIFIED) &&
		!(item->flags & ITEM_CURSED);
}

/* The shop's line about the last purchase, for the result. */
static char message[GAME_TEXT_SIZE(SHOP_MESSAGE_SIZE)];

static void write_gold(struct json_writer *out)
{
	json_key(out, "gold");
	json_write_int(out, GAME_I16(GOLD));
}

static void write_purchase(struct json_writer *out)
{
	if (message[0]) {
		json_key(out, "message");
		json_write_string(out, message);
	}
	write_gold(out);
}

static void write_seller_pack(struct json_writer *out)
{
	write_gold(out);
	json_key(out, "pc");
	json_write_int(out, request.pc);
	json_key(out, "pack");
	write_pack(out, request.pc);
}

static void show_shopper(int pc)
{
	if (pc >= 0 && pc != GAME_I16(ACTIVE_PC)) {
		set_active_pc(pc);
		shop_build_list();
		shop_draw(0);
	}
}

/*
 * Every purchase that goes through takes gold, and every refusal leaves it, so
 * the gold tells which happened; the shop's line says why.
 */
static void run_buy(void)
{
	int code, cost, level, before = GAME_I16(GOLD), paid;
	char note[GAME_TEXT_SIZE(SHOP_MESSAGE_SIZE) + 96];
	uint8_t first;

	show_shopper(request.pc);
	code = GAME_I16(SHOP_ENTRIES + 2 * request.entry);
	cost = GAME_I16(SHOP_PRICES + 2 * request.entry);
	if (code <= 0) {
		call_failed("there is no such entry for this shopper");
		return;
	}
	level = shop_spell_level(GAME_I16(ACTIVE_PC), code);
	/* Cleared first, so that a line the same as the last one still counts as this purchase's. */
	first = GAME_BYTE(SHOP_MESSAGE);
	GAME_BYTE(SHOP_MESSAGE) = 0;
	shop_buy(code, request.entry, cost);
	message[0] = '\0';
	if (GAME_BYTE(SHOP_MESSAGE))
		text_from_game((const char *)(uintptr_t)SHOP_MESSAGE, SHOP_MESSAGE_SIZE, message, sizeof(message));
	else
		GAME_BYTE(SHOP_MESSAGE) = first;
	paid = before - GAME_I16(GOLD);
	if (paid <= 0) {
		snprintf(note, sizeof(note), "the shop didn't sell it: %s", message[0] ? message : "it gave no reason");
		call_failed(note);
		return;
	}
	if (level >= 0) {
		char name[64];

		spell_name(code >= 900, code % 100, name, sizeof(name));
		snprintf(note, sizeof(note), "paid %d gold; learned %s at level %d", paid, name,
			shop_spell_level(GAME_I16(ACTIVE_PC), code));
	} else {
		snprintf(note, sizeof(note), "paid %d gold", paid);
	}
	call_note(note);
	call_write(write_purchase);
}

static void run_sell(void)
{
	uint8_t *slot = item_slot(request.pc, request.slot);
	struct game_item item = load_item(slot);
	int gold, before = GAME_I16(GOLD), price;
	char name[GAME_TEXT_SIZE(ITEM_TYPE_NAME_SIZE)], note[224];

	show_shopper(request.pc);
	play_sound(-0x27);
	price = sell_price(item);
	gold = before + price;
	GAME_I16(GOLD) = (int16_t)(gold > MAX_GOLD ? MAX_GOLD : gold < 0 ? 0 : gold);
	/* The game shows the sale only in the shop window, so the result carries it. */
	item_name(&item, name, sizeof(name));
	if (GAME_I16(GOLD) - before < price)
		snprintf(note, sizeof(note), "sold %s for %d gold; the other %d of its price of %d was lost, since a party can't have more than %d gold",
			name, GAME_I16(GOLD) - before, price - (GAME_I16(GOLD) - before), price, MAX_GOLD);
	else
		snprintf(note, sizeof(note), "sold %s for %d gold", name, price);
	call_note(note);
	shop_take_item(item.type);
	take_item(request.pc, request.slot, 0);
	shop_draw(0);
	draw_party();
	draw_inventory(GAME_I16(INVENTORY_PAGE), 0);
	/* The pack closes up behind the sold item, so the slots after it change. */
	call_write(write_seller_pack);
}

static void run_identify(void)
{
	int fee = GAME_I16(IDENTIFY_FEE);

	if (pay_gold(fee, 0)) {
		struct game_item item;
		char name[GAME_TEXT_SIZE(ITEM_TYPE_NAME_SIZE)], note[160];

		play_sound(0x44);
		set_identified((struct game_item *)item_slot(request.pc, request.slot), 1);
		/* The game shows this in the conversation, not the log, so the result carries it. */
		talk_message("You have an item identified.");
		item = load_item(item_slot(request.pc, request.slot));
		item_name(&item, name, sizeof(name));
		snprintf(note, sizeof(note), "identified as %s for %d gold", name, fee);
		call_note(note);
	} else {
		call_failed("not enough gold for the fee");
	}
	draw_party();
	draw_inventory(GAME_I16(INVENTORY_PAGE), 0);
}

static void run_leave_shop(void)
{
	end_shop();
}

/* Checks an item slot for selling or identifying. */
static int check_pack_item(struct action *action, struct game_item *item)
{
	request.pc = request_int(action, "pc", GAME_I16(ACTIVE_PC));
	request.slot = request_int(action, "slot", -1);
	if (!check_pc(action, request.pc))
		return 0;
	if (request.slot < FIRST_PACK_SLOT || request.slot >= CREATURE_ITEM_COUNT) {
		fail(action, "slot must be a pack slot (13 to 31); unequip the item first");
		return 0;
	}
	*item = load_item(item_slot(request.pc, request.slot));
	if (item->type <= 0) {
		fail(action, "that slot is empty");
		return 0;
	}
	return check_item_name(action, item, request.slot);
}

int shop_begin(struct action *action, const char *op)
{
	int screen = GAME_I16(SCREEN);
	struct game_item item;

	if (strcmp(op, "identify") == 0) {
		if (screen != SCREEN_TALK || GAME_I16(INVENTORY_PAGE) != 2) {
			fail(action, "identifying needs a conversation in which the identification service was chosen");
			return 0;
		}
		if (!check_pack_item(action, &item))
			return 0;
		if (request.pc != GAME_I16(ACTIVE_PC)) {
			fail(action, "only the active party member's items can be identified; select that party member first");
			return 0;
		}
		if (item.flags & ITEM_IDENTIFIED) {
			fail(action, "the item is already identified");
			return 0;
		}
		return begin_game_call(action, run_identify);
	}
	if (screen != SCREEN_SHOP) {
		fail(action, "no shop is open");
		return 0;
	}
	if (strcmp(op, "leave_shop") == 0)
		return begin_game_call(action, run_leave_shop);
	if (strcmp(op, "buy") == 0) {
		request.entry = request_int(action, "entry", -1);
		request.pc = request_int(action, "pc", -1);
		if (request.entry < 0 || request.entry >= SHOP_ENTRY_COUNT) {
			fail(action, "entry must be an entry number from the shop in the state");
			return 0;
		}
		if (request.pc >= 0 && !check_pc(action, request.pc))
			return 0;
		if (GAME_I16(SHOP_TYPE) == SHOP_TYPE_MAGE_SPELLS && GAME_BYTE(SPELL_BAN) == 3) {
			fail(action, "this party can't buy mage spells");
			return 0;
		}
		return begin_game_call(action, run_buy);
	}
	/* sell */
	if (!shop_buys_items()) {
		fail(action, "this shop doesn't buy items");
		return 0;
	}
	if (!check_pack_item(action, &item))
		return 0;
	if (!(item.flags & ITEM_IDENTIFIED)) {
		fail(action, "the item must be identified before it can be sold");
		return 0;
	}
	if (item.flags & ITEM_CURSED) {
		fail(action, "shops don't buy cursed items");
		return 0;
	}
	if (item.type == ITEM_ORB_OF_THRALNI) {
		fail(action, "the Orb of Thralni is a quest item, so the agent doesn't sell it");
		return 0;
	}
	/* The game would take the item and pay nothing. */
	if (GAME_I16(GOLD) >= MAX_GOLD && sell_price(item) > 0) {
		char text[128];

		snprintf(text, sizeof(text), "the party already has %d gold, the most a party can have, so the shop would pay nothing for it",
			MAX_GOLD);
		fail(action, text);
		return 0;
	}
	return begin_game_call(action, run_sell);
}
