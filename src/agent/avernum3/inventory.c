/*
 * Inventory actions: equip, unequip, give, drop and use. Each calls the
 * game's own item routines the way its inventory click handler does, so the
 * game's rules and messages apply.
 */
#include <stdio.h>

#include "avernum3.h"
#include "game.h"

/* Functions used by the game's click handler after an action that takes time. */
#define after_action_refresh GAME_FUNCTION(0x49C370, void, int)
#define party_gone GAME_FUNCTION(0x436DC0, uint8_t, void)
#define next_combatant GAME_FUNCTION(0x40C330, void, int)
#define redraw_combat GAME_FUNCTION(0x42E1D0, void, int)
#define pass_turn GAME_FUNCTION(0x496670, void, void)
#define screen_started GAME_FUNCTION(0x4A6CE0, uint8_t, void)
#define update_light GAME_FUNCTION(0x44F8B0, void, void)
#define outdoor_turn GAME_FUNCTION(0x45E020, void, int)
#define town_creatures_act GAME_FUNCTION(0x40DAA0, void, void)
#define outdoor_update GAME_FUNCTION(0x40E8F0, void, void)
/* Set when the creatures already acted this turn. */
#define CREATURES_ACTED 0xC8B71Bu

/*
 * The tail of the game's click handler (0x491C3D to 0x491DC6) for an action
 * that takes time. It leaves out the branch for a combat in which the whole
 * party is gone, which an inventory action can't cause.
 */
void after_action(void)
{
	after_action_refresh(5);
	if (is_combat()) {
		if (!party_gone()) {
			int active = GAME_I16(COMBAT_ACTIVE);
			int16_t points;

			memcpy(&points, creature(active) + CREATURE_ACTION_POINTS, sizeof(points));
			if (points <= 0 || !creature_present(active)) {
				close_item_popup();
				GAME_I16(COMBAT_ACTIVE) = -1;
				next_combatant(0);
			} else {
				redraw_combat(1);
			}
		}
	} else {
		int16_t light = light_level();

		pass_turn();
		/* A conversation or shop started; the game's handler returns here too. */
		if (screen_started())
			return;
		if (light_level() != light) {
			update_light();
			draw_terrain();
		}
		if (is_outdoors()) {
			if ((int32_t)GAME_U32(PARTY_AGE) % 10 == 0) {
				if (!GAME_BYTE(CREATURES_ACTED))
					outdoor_turn(1);
				GAME_BYTE(CREATURES_ACTED) = 0;
			}
		} else if (!is_combat()) {
			if (!GAME_BYTE(CREATURES_ACTED))
				town_creatures_act();
			else
				GAME_BYTE(CREATURES_ACTED) = 0;
		}
	}
	if (is_outdoors() && GAME_I16(SCREEN) == SCREEN_NORMAL)
		outdoor_update();
}

/*
 * Strength, Haste, Invulnerability and Resistance Potions and Elixirs,
 * Protection Brew, Heroic Brew, Bliss Elixir and Rogue's Elixir.
 */
static const int16_t buff_items[] = {222, 225, 226, 227, 230, 233, 234, 235, 238, 239, 427, 428};

int buff_item(int type)
{
	size_t i;

	for (i = 0; i < sizeof(buff_items) / sizeof(buff_items[0]); i++)
		if (buff_items[i] == type)
			return 1;
	return 0;
}

static struct {
	int pc;
	int slot;
	int to;
	/* For give and drop: how many of a stack to move; 0 moves the whole slot. */
	int count;
} request;

static struct game_item cursor_item(void)
{
	return load_item((const void *)(uintptr_t)CURSOR_ITEM);
}

/* A stack the game splits with its How many? dialog (0x447210): more than one, and not a wand, whose charges are uses. */
static int is_stack(const struct game_item *item)
{
	return item->charges > 1 && item_variety(item->type) != VARIETY_WAND;
}

static int moves_part(const struct game_item *item)
{
	return request.count > 0 && request.count < item->charges;
}

/*
 * Takes what give or drop moves out of the slot: the whole slot, or part of a
 * stack, which leaves the rest in the slot as the game's dialog does (0x447407).
 */
static struct game_item take_from_slot(void)
{
	uint8_t *slot = item_slot(request.pc, request.slot);
	struct game_item item = load_item(slot);

	if (moves_part(&item)) {
		struct game_item rest = item;

		rest.charges = (uint8_t)(item.charges - request.count);
		store_item(slot, &rest);
		item.charges = (uint8_t)request.count;
	} else {
		take_item(request.pc, request.slot, 0);
	}
	return item;
}

/* Puts back what take_from_slot took, when the game refused to move it. */
static void put_back(const struct game_item *before, struct game_item item)
{
	uint8_t *slot = item_slot(request.pc, request.slot);

	if (moves_part(before)) {
		struct game_item rest = load_item(slot);

		rest.charges = (uint8_t)(rest.charges + item.charges);
		store_item(slot, &rest);
	} else if (request.slot < FIRST_PACK_SLOT) {
		store_item(slot, &item);
	} else {
		give_item_to_pc(request.pc, item, 0, 1);
	}
}

/* The game logs who got an item, but not how many of a stack moved. */
static void note_moved(const char *verb, const struct game_item *before, const struct game_item *moved)
{
	char name[GAME_TEXT_SIZE(ITEM_TYPE_NAME_SIZE)], note[160];

	if (!is_stack(before))
		return;
	item_name(moved, name, sizeof(name));
	if (moved->charges < before->charges)
		snprintf(note, sizeof(note), "%s %d of the %d %s; %d stay in slot %d", verb, moved->charges, before->charges,
			name, before->charges - moved->charges, request.slot);
	else
		snprintf(note, sizeof(note), "%s all %d %s", verb, moved->charges, name);
	call_note(note);
}

static void redraw_inventory(void)
{
	draw_inventory(GAME_I16(INVENTORY_PAGE), 0);
}

static void run_equip(void)
{
	struct game_item item = load_item(item_slot(request.pc, request.slot));
	uint8_t equipped;

	/* What the inventory does when an item is clicked: the item goes onto the cursor. */
	store_item((void *)(uintptr_t)CURSOR_ITEM, &item);
	GAME_I16(CURSOR_ITEM_SOURCE) = (int16_t)request.pc;
	take_item(request.pc, request.slot, 0);
	equipped = equip_item(request.pc, cursor_item(), 1);
	if (equipped)
		release_cursor_item(0);
	else if (cursor_item().type > 0)
		/* Either the equip failed, or the item replaced an equipped one, which is now on the cursor. */
		release_cursor_item(1);
	redraw_inventory();
	if (equipped && !is_outdoors())
		after_action();
}

static void run_unequip(void)
{
	struct game_item item = load_item(item_slot(request.pc, request.slot));

	if (free_pack_slot(request.pc) < 0) {
		call_failed("the pack is full");
		return;
	}
	take_item(request.pc, request.slot, 0);
	if (!give_item_to_pc(request.pc, item, 1, 0)) {
		store_item(item_slot(request.pc, request.slot), &item);
		call_failed("the item can't go into the pack (see the log)");
	} else {
		note_unequipped(request.pc, &item);
	}
	redraw_inventory();
}

static void run_give(void)
{
	struct game_item before = load_item(item_slot(request.pc, request.slot));
	struct game_item item = take_from_slot();

	if (give_item(request.pc, request.to, item)) {
		note_moved("gave", &before, &item);
	} else {
		put_back(&before, item);
		call_failed("the item wasn't given (see the log)");
	}
	redraw_inventory();
	if (is_combat()) {
		spend_ap(request.pc, 1);
		after_action();
	}
}

static void run_drop(void)
{
	struct game_item before = load_item(item_slot(request.pc, request.slot));
	const uint8_t *position = creature(request.pc) + CREATURE_POSITION;
	struct game_item item = take_from_slot();

	drop_item(request.pc, item, (uint32_t)position[0] | (uint32_t)position[1] << 8);
	note_moved("dropped", &before, &item);
	if (is_combat()) {
		spend_ap(request.pc, 1);
		after_action();
	}
}

static void run_use(void)
{
	uint8_t used;

	close_item_popup();
	used = use_item(request.pc, request.slot);
	if (used) {
		redraw_inventory();
		spend_ap(GAME_I16(COMBAT_ACTIVE), 3);
		after_action();
	} else if (GAME_I16(SCREEN) == SCREEN_NORMAL) {
		call_failed("the item wasn't used (see the log)");
	}
	draw_party();
	redraw_inventory();
}

int inventory_begin(struct action *action, const char *op)
{
	int mode = GAME_I16(MODE);
	int dropping = strcmp(op, "drop") == 0;
	struct game_item item;
	int variety;

	request.pc = request_int(action, "pc", -1);
	request.slot = request_int(action, "slot", -1);
	request.to = request_int(action, "to", -1);
	request.count = request_int(action, "count", 0);
	if (!check_pc(action, request.pc))
		return 0;
	if (request.slot < 0 || request.slot >= CREATURE_ITEM_COUNT) {
		fail(action, "slot must be an item slot number from the state (0 to 12 equipped, 13 to 31 in the pack)");
		return 0;
	}
	item = load_item(item_slot(request.pc, request.slot));
	if (item.type <= 0) {
		fail(action, "that slot is empty");
		return 0;
	}
	if (!check_item_name(action, &item, request.slot))
		return 0;
	if (mode != MODE_OUTDOORS && mode != MODE_TOWN && mode != MODE_COMBAT) {
		fail(action, "no game is in progress");
		return 0;
	}
	if (GAME_I16(SCREEN) != SCREEN_NORMAL && GAME_I16(SCREEN) != SCREEN_GET_ITEMS) {
		fail(action, "close the conversation, shop or other screen first");
		return 0;
	}
	if (GAME_I16(CURSOR_ITEM) > 0) {
		fail(action, "an item is on the mouse cursor; press escape to put it back");
		return 0;
	}
	{
		int16_t forcecage;

		memcpy(&forcecage, creature(request.pc) + CREATURE_FORCECAGE, sizeof(forcecage));
		if (forcecage > 0) {
			fail(action, "that party member is in a forcecage and can't use the inventory");
			return 0;
		}
	}
	variety = item_variety(item.type);
	if (request.count != 0) {
		if (request.count < 1) {
			fail(action, "count must be 1 or more");
			return 0;
		}
		if (!is_stack(&item) && request.count > 1) {
			fail(action, "the item isn't a stack, so it moves as one; leave count out");
			return 0;
		}
		if (is_stack(&item) && request.count > item.charges) {
			snprintf(action->text, sizeof(action->text), "the stack holds only %d", item.charges);
			fail(action, action->text);
			return 0;
		}
	}
	if (mode == MODE_COMBAT && strcmp(op, "give") != 0 && request.pc != GAME_I16(COMBAT_ACTIVE)) {
		fail(action, "in combat only the party member whose turn it is can do this");
		return 0;
	}
	if (request.slot < FIRST_PACK_SLOT && strcmp(op, "equip") != 0 && strcmp(op, "use") != 0) {
		if (item_is_cursed(item)) {
			fail(action, "the item is cursed and can't be removed");
			return 0;
		}
		if (mode == MODE_COMBAT && variety == 13) {
			fail(action, "armor can't be taken off in combat");
			return 0;
		}
	}

	if (strcmp(op, "equip") == 0) {
		if (request.slot < FIRST_PACK_SLOT) {
			fail(action, "the item is already equipped");
			return 0;
		}
		if (!GAME_BYTE(EQUIPPABLE + variety)) {
			fail(action, "the item can't be equipped");
			return 0;
		}
		if (mode == MODE_COMBAT && variety == 13) {
			fail(action, "armor can't be put on in combat");
			return 0;
		}
		return begin_game_call(action, run_equip);
	}
	if (strcmp(op, "unequip") == 0) {
		if (request.slot >= FIRST_PACK_SLOT) {
			fail(action, "the item isn't equipped");
			return 0;
		}
		return begin_game_call(action, run_unequip);
	}
	if (strcmp(op, "give") == 0) {
		if (request.to == request.pc || !check_pc(action, request.to))
			return 0;
		return begin_game_call(action, run_give);
	}
	if (dropping) {
		if (mode == MODE_OUTDOORS) {
			fail(action, "items dropped outdoors are lost for good, so the agent doesn't drop them there");
			return 0;
		}
		if (item.type == ITEM_ORB_OF_THRALNI) {
			fail(action, "the Orb of Thralni is a quest item, so the agent doesn't drop it");
			return 0;
		}
		return begin_game_call(action, run_drop);
	}
	/* use */
	if (request.slot < FIRST_PACK_SLOT) {
		fail(action, "only items in the pack can be used; unequip it first");
		return 0;
	}
	if (GAME_I16(INVENTORY_PAGE) != 0) {
		fail(action, "the inventory is in identify or sell mode");
		return 0;
	}
	if (mode != MODE_COMBAT && buff_item(item.type)) {
		char name[GAME_TEXT_SIZE(ITEM_TYPE_NAME_SIZE)];

		item_name(&item, name, sizeof(name));
		snprintf(action->text, sizeof(action->text), "%s is a buff, which wears off as time passes, so the agent uses it "
			"only in combat", name);
		fail(action, action->text);
		return 0;
	}
	return begin_game_call(action, run_use);
}
