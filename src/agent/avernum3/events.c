/*
 * What happens in Avernum 3 while a person plays, for the events request that
 * the MCP server's watch tool reads (core.h).
 *
 * record_events runs each time the game waits for input with nothing in its
 * queue, so the game's state is consistent. It compares the state with what
 * it saw the time before and records what changed: new message log lines,
 * which tell each attack, spell and find, the mode, the area, the dialog or
 * conversation on screen, a party member's status and the quests. While the
 * game sits waiting, the game doesn't return to its message loop and nothing
 * is recorded.
 */
#include <string.h>

#include "avernum3.h"
#include "game.h"

/* How often the snapshot is written again while nothing else is recorded, in milliseconds. */
#define SNAPSHOT_INTERVAL 1000

/*
 * What the snapshot shows that changes without an event, such as a step: the
 * turn, the position, the mode and screen, and in combat the acting creature
 * and its action points. The snapshot is written again when one changes, so
 * watch's now doesn't lag behind an action that has finished.
 */
struct moment {
	int turn, x, y, mode, screen, acting, action_points;
};

static int started;
static unsigned last_log;
static int last_mode;
static char last_area[256];
static int last_status[PARTY_SIZE];
/* The dialog, conversation and quests as JSON, compared whole, since their texts change in place. */
static struct buffer last_dialog, last_conversation, last_quests, current;
static DWORD last_snapshot;
static struct moment last_moment;
/* For purchases and sales: the gold, every member's items, the shop's line and whether a shop was open. */
static int last_gold, last_in_shop;
static struct game_item last_items[PARTY_SIZE][CREATURE_ITEM_COUNT];
static char last_shop_message[GAME_TEXT_SIZE(SHOP_MESSAGE_SIZE)];

/* A shop entry: what it offers (its code), its price, and for a spell the level the shopper knows it at, which its name shows. */
struct shop_entry {
	int code, price, level;
};

/* The open shop as last seen, so that only what changes in it is told after it opens. */
static int last_shop_open, last_shopper;
static char last_shop_title[GAME_TEXT_SIZE(64)];
static struct shop_entry last_entries[SHOP_ENTRY_COUNT];

static int playing(int mode)
{
	return mode == MODE_OUTDOORS || mode == MODE_TOWN || mode == MODE_COMBAT;
}

static int status_of(int pc)
{
	int16_t status;

	memcpy(&status, creature(pc) + CREATURE_STATUS, sizeof(status));
	return status;
}

static void write_mode(struct json_writer *out, int mode)
{
	json_key(out, "mode");
	if (mode_name(mode))
		json_write_string(out, mode_name(mode));
	else
		json_write_int(out, mode);
}

/* The names of the enemies in a combat, which say how the fight goes without the detail of write_enemies. */
static void write_enemy_names(struct json_writer *out)
{
	int i;

	json_key(out, "enemies");
	json_array_begin(out);
	for (i = FIRST_TOWN_CREATURE; i < CREATURE_COUNT; i++)
		if (is_enemy(i))
			write_game_text(out, (const char *)creature(i) + CREATURE_NAME, CREATURE_NAME_SIZE);
	json_array_end(out);
}

static void dialog_member(struct json_writer *out)
{
	if (top_dialog() < 0)
		return;
	json_key(out, "dialog");
	write_dialog(out);
}

static void conversation_member(struct json_writer *out)
{
	if (GAME_I16(SCREEN) != SCREEN_TALK)
		return;
	json_key(out, "conversation");
	write_conversation(out);
}

static void quests_member(struct json_writer *out)
{
	if (playing(GAME_I16(MODE)))
		write_quests(out);
}

/* Writes the members that write writes into buffer, as an object. */
static void capture(struct buffer *buffer, void (*write)(struct json_writer *out))
{
	struct json_writer out;

	buffer_clear(buffer);
	json_writer_init(&out, buffer);
	json_object_begin(&out);
	write(&out);
	json_object_end(&out);
}

/*
 * Records an event of a kind with the members that write writes, if they
 * changed since last held them. Nothing is recorded when they are gone, such
 * as after a dialog closes, or on the first call.
 */
static int record_change(const char *kind, struct buffer *last, void (*write)(struct json_writer *out))
{
	int changed;

	capture(&current, write);
	changed = current.length != last->length || memcmp(current.data, last->data, current.length) != 0;
	buffer_clear(last);
	buffer_append(last, current.data, current.length);
	if (!changed || !started || current.length <= 2)
		return 0;
	write(event_begin(kind));
	event_end();
	return 1;
}

static int record_log(void)
{
	unsigned next = log_position(), line;
	struct json_writer *out = NULL;

	for (line = last_log; line != next; line = (line + 1) % LOG_LINE_COUNT) {
		char text[GAME_TEXT_SIZE(LOG_TEXT_SIZE)];
		size_t length = log_line(line, text, sizeof(text));

		if (!length || log_line_routine(text))
			continue;
		if (!out) {
			out = event_begin("log");
			json_key(out, "lines");
			json_array_begin(out);
		}
		json_write_string_n(out, text, length);
	}
	last_log = next;
	if (!out)
		return 0;
	json_array_end(out);
	event_end();
	return 1;
}

static int record_mode_and_area(void)
{
	int mode = GAME_I16(MODE), recorded = 0;
	char area[256] = "";

	if (playing(mode))
		area_name(area, sizeof(area));
	if (started && mode != last_mode) {
		struct json_writer *out = event_begin("mode");

		write_mode(out, mode);
		if (mode == MODE_COMBAT)
			write_enemy_names(out);
		event_end();
		recorded = 1;
	}
	if (started && area[0] && strcmp(area, last_area) != 0) {
		struct json_writer *out = event_begin("area");

		json_key(out, "area");
		json_write_string(out, area);
		event_end();
		recorded = 1;
	}
	last_mode = mode;
	strcpy(last_area, area);
	return recorded;
}

static int record_party(void)
{
	int pc, recorded = 0;

	for (pc = 0; pc < PARTY_SIZE; pc++) {
		int status = status_of(pc);

		/* A member that joins or leaves, as when a game is loaded, isn't news. */
		if (started && status != last_status[pc] && status != 0 && last_status[pc] != 0) {
			struct json_writer *out = event_begin("party");

			json_key(out, "name");
			write_game_text(out, (const char *)creature(pc) + CREATURE_NAME, CREATURE_NAME_SIZE);
			json_key(out, "status");
			json_write_string(out, status_name(status));
			event_end();
			recorded = 1;
		}
		last_status[pc] = status;
	}
	return recorded;
}

/* How many of a kind of item a member holds: its charges, as the state gives them for a stack or a wand, or else 1 each. */
static int quantity(const struct game_item *items, int type)
{
	int slot, total = 0;

	for (slot = 0; slot < CREATURE_ITEM_COUNT; slot++)
		if (items[slot].type == type)
			total += items[slot].charges ? items[slot].charges : 1;
	return total;
}

/*
 * Writes the items that more of are in to than in from, each with the member
 * holding them and, for more than one, how many. Comparing by kind rather than
 * by slot keeps a pack that closed up after a sale from counting as changed.
 */
static void write_items_gained(struct json_writer *out, struct game_item (*from)[CREATURE_ITEM_COUNT],
	struct game_item (*to)[CREATURE_ITEM_COUNT])
{
	int pc, slot, other, listed = 0;

	for (pc = 0; pc < PARTY_SIZE; pc++) {
		for (slot = 0; slot < CREATURE_ITEM_COUNT; slot++) {
			int type = to[pc][slot].type, gained;
			char name[GAME_TEXT_SIZE(ITEM_TYPE_NAME_SIZE)];

			if (type <= 0)
				continue;
			/* Each kind once, at its first slot. */
			for (other = 0; other < slot && to[pc][other].type != type; other++)
				;
			if (other < slot)
				continue;
			gained = quantity(to[pc], type) - quantity(from[pc], type);
			if (gained <= 0)
				continue;
			/* Training and healing change no items, and leave items out. */
			if (!listed++) {
				json_key(out, "items");
				json_array_begin(out);
			}
			item_name(&to[pc][slot], name, sizeof(name));
			json_object_begin(out);
			json_key(out, "pc");
			json_write_int(out, pc);
			json_key(out, "name");
			json_write_string(out, name);
			if (to[pc][slot].charges) {
				json_key(out, "charges");
				json_write_int(out, gained);
			} else if (gained > 1) {
				json_key(out, "count");
				json_write_int(out, gained);
			}
			json_object_end(out);
		}
	}
	if (listed)
		json_array_end(out);
}

/*
 * While a shop is open, a drop in gold is a purchase and a rise is a sale; the
 * game says nothing of a sale and tells a purchase only in the shop window. A
 * change in the shop's line with no gold spent is a refusal or other notice,
 * such as "Not enough cash.".
 */
static int record_trade(void)
{
	static struct game_item items[PARTY_SIZE][CREATURE_ITEM_COUNT];
	char message[GAME_TEXT_SIZE(SHOP_MESSAGE_SIZE)] = "";
	int gold = GAME_I16(GOLD), in_shop = GAME_I16(SCREEN) == SCREEN_SHOP, pc, slot, recorded = 0;

	for (pc = 0; pc < PARTY_SIZE; pc++)
		for (slot = 0; slot < CREATURE_ITEM_COUNT; slot++)
			items[pc][slot] = load_item(item_slot(pc, slot));
	if (in_shop)
		text_from_game((const char *)(uintptr_t)SHOP_MESSAGE, SHOP_MESSAGE_SIZE, message, sizeof(message));
	if (started && in_shop && last_in_shop) {
		struct json_writer *out = NULL;

		if (gold < last_gold) {
			out = event_begin("purchase");
			json_key(out, "paid");
			json_write_int(out, last_gold - gold);
			if (message[0]) {
				json_key(out, "message");
				json_write_string(out, message);
			}
			write_items_gained(out, last_items, items);
		} else if (gold > last_gold) {
			out = event_begin("sale");
			json_key(out, "price");
			json_write_int(out, gold - last_gold);
			write_items_gained(out, items, last_items);
		} else if (message[0] && strcmp(message, last_shop_message) != 0) {
			out = event_begin("shop_message");
			json_key(out, "message");
			json_write_string(out, message);
		}
		if (out) {
			if (gold != last_gold) {
				json_key(out, "gold");
				json_write_int(out, gold);
			}
			event_end();
			recorded = 1;
		}
	}
	last_gold = gold;
	last_in_shop = in_shop;
	memcpy(last_items, items, sizeof(items));
	strcpy(last_shop_message, message);
	return recorded;
}

/* The entry that offers code, or -1. */
static int find_entry(const struct shop_entry *entries, int code)
{
	int i;

	for (i = 0; i < SHOP_ENTRY_COUNT; i++)
		if (entries[i].code == code)
			return i;
	return -1;
}

/* Begins the shop_changed event the first time a change is found. */
static struct json_writer *shop_change(struct json_writer **out)
{
	if (!*out)
		*out = event_begin("shop_changed");
	return *out;
}

/*
 * A shop that opens comes whole, as shop; after that only what changes in it,
 * as shop_changed: another shopper, the entries no longer offered, such as
 * one that sold out, new entries, and entries whose price or name changed, as
 * a spell's does with the level the shopper knows it at.
 */
static int record_shop(void)
{
	struct shop_entry entries[SHOP_ENTRY_COUNT];
	char title[GAME_TEXT_SIZE(64)] = "";
	int open = GAME_I16(SCREEN) == SCREEN_SHOP, shopper = GAME_I16(ACTIVE_PC), i, listed;
	struct json_writer *out = NULL;

	memset(entries, 0, sizeof(entries));
	if (open) {
		text_from_game((const char *)(uintptr_t)SHOP_TITLE, 64, title, sizeof(title));
		for (i = 0; i < SHOP_ENTRY_COUNT; i++) {
			entries[i].code = GAME_I16(SHOP_ENTRIES + 2 * i);
			entries[i].price = GAME_I16(SHOP_PRICES + 2 * i);
			entries[i].level = shop_spell_level(shopper, entries[i].code);
		}
	}
	if (started && open && (!last_shop_open || strcmp(title, last_shop_title) != 0)) {
		out = event_begin("shop");
		json_key(out, "shop");
		write_shop(out);
	} else if (started && open) {
		if (shopper != last_shopper) {
			json_key(shop_change(&out), "shopper");
			json_write_int(out, shopper);
		}
		for (i = 0, listed = 0; i < SHOP_ENTRY_COUNT; i++) {
			if (last_entries[i].code <= 0 || find_entry(entries, last_entries[i].code) >= 0)
				continue;
			if (!listed++) {
				json_key(shop_change(&out), "gone");
				json_array_begin(out);
			}
			write_shop_entry_name(out, last_entries[i].code);
		}
		if (listed)
			json_array_end(out);
		for (i = 0, listed = 0; i < SHOP_ENTRY_COUNT; i++) {
			if (entries[i].code <= 0 || find_entry(last_entries, entries[i].code) >= 0)
				continue;
			if (!listed++) {
				json_key(shop_change(&out), "added");
				json_array_begin(out);
			}
			write_shop_entry(out, i);
		}
		if (listed)
			json_array_end(out);
		for (i = 0, listed = 0; i < SHOP_ENTRY_COUNT; i++) {
			int was = entries[i].code > 0 ? find_entry(last_entries, entries[i].code) : -1;

			if (was < 0 || (last_entries[was].price == entries[i].price && last_entries[was].level == entries[i].level))
				continue;
			if (!listed++) {
				json_key(shop_change(&out), "changed");
				json_array_begin(out);
			}
			write_shop_entry(out, i);
		}
		if (listed)
			json_array_end(out);
	}
	if (out)
		event_end();
	last_shop_open = open;
	last_shopper = shopper;
	strcpy(last_shop_title, title);
	memcpy(last_entries, entries, sizeof(entries));
	return out != NULL;
}

/* Whether the moment changed since the last call. */
static int moment_changed(void)
{
	struct moment moment;
	int changed;

	memset(&moment, 0, sizeof(moment));
	moment.turn = (int)GAME_U32(PARTY_AGE);
	party_position(&moment.x, &moment.y);
	moment.mode = GAME_I16(MODE);
	moment.screen = GAME_I16(SCREEN);
	if (moment.mode == MODE_COMBAT) {
		moment.acting = GAME_I16(COMBAT_ACTIVE);
		if (moment.acting >= 0 && moment.acting < CREATURE_COUNT) {
			int16_t points;

			memcpy(&points, creature(moment.acting) + CREATURE_ACTION_POINTS, sizeof(points));
			moment.action_points = points;
		}
	}
	changed = memcmp(&moment, &last_moment, sizeof(moment)) != 0;
	last_moment = moment;
	return changed;
}

static void write_snapshot(void)
{
	struct json_writer *out = snapshot_begin();

	write_summary(out);
	json_key(out, "gold");
	json_write_int(out, GAME_I16(GOLD));
	if (GAME_I16(MODE) == MODE_COMBAT)
		write_enemy_names(out);
	snapshot_end();
	last_snapshot = GetTickCount();
}

void record_events(void)
{
	int recorded = 0, due, moved;

	if (!started)
		last_log = log_position();
	recorded |= record_log();
	recorded |= record_mode_and_area();
	recorded |= record_party();
	recorded |= record_change("dialog", &last_dialog, dialog_member);
	recorded |= record_change("conversation", &last_conversation, conversation_member);
	recorded |= record_trade();
	recorded |= record_shop();
	recorded |= record_beams();
	moved = moment_changed();
	due = !started || recorded || GetTickCount() - last_snapshot >= SNAPSHOT_INTERVAL;
	/* The quests change with what the log or a dialog says, so they are compared only this often. */
	if (due)
		record_change("quests", &last_quests, quests_member);
	if (due || moved)
		write_snapshot();
	started = 1;
}
