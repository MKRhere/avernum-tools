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
/* The town the party was in, or -1 outdoors. */
static int last_town = -1;
static int last_status[PARTY_SIZE];
/* The dialog, conversation and quests as JSON, compared whole, since their texts change in place. */
static struct buffer last_dialog, last_conversation, last_quests, current;
static DWORD last_snapshot;
static struct moment last_moment;
/* For purchases and sales: the gold, the shop's line and whether a shop was open. */
static int last_gold, last_in_shop;
/* Every member's items now and at the last call, for purchases and sales. */
static struct game_item items[PARTY_SIZE][CREATURE_ITEM_COUNT], last_items[PARTY_SIZE][CREATURE_ITEM_COUNT];
static char last_shop_message[GAME_TEXT_SIZE(SHOP_MESSAGE_SIZE)];
/*
 * The party's tile in town or outdoors as record_events last saw it, which
 * each event gives as at, so that watch can say where it happened: an event
 * waits for its result, by when the party may have walked on. placed is 0
 * while no game is under way.
 */
static int place_x, place_y, placed;

struct json_writer *party_event_begin(const char *kind)
{
	struct json_writer *out = event_begin(kind);

	if (placed) {
		json_key(out, "at");
		json_array_begin(out);
		json_write_int(out, place_x);
		json_write_int(out, place_y);
		json_array_end(out);
	}
	return out;
}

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

/*
 * A choice, recorded as the game takes it (backend.c): before the dialog
 * closes or the conversation's next node shows, which record_events finds
 * only later, so the choice comes before what it led to.
 */
void note_dialog_choice(int number)
{
	int slot = top_dialog(), item = slot >= 0 ? dialog_button(slot, number) : -1;
	struct json_writer *out;

	/* A key or click that hits a text or picture rather than a button picks nothing. */
	if (item < 0)
		return;
	out = party_event_begin("chose");
	json_key(out, "button");
	json_write_int(out, number);
	json_key(out, "label");
	write_dialog_button_label(out, item);
	event_end();
}

void note_talk_choice(int option, const char *text)
{
	struct json_writer *out = party_event_begin("chose");

	json_key(out, "option");
	json_write_int(out, option);
	json_key(out, "text");
	json_write_string(out, text);
	event_end();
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
	write(party_event_begin(kind));
	event_end();
	return 1;
}

static int record_log(void)
{
	unsigned next = transcript_position(), line;
	struct json_writer *out = NULL;

	for (line = last_log; line != next; line = (line + 1) % TRANSCRIPT_COUNT) {
		char text[TRANSCRIPT_LINE_SIZE];
		size_t length = transcript_line(line, text, sizeof(text));

		/* The area event names a town the party enters (record_mode_and_area). */
		if (!length || log_line_routine(text) || strncmp(text, "Now entering: ", 14) == 0 ||
			transcript_move_continues(line, next))
			continue;
		if (!out) {
			out = party_event_begin("log");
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

/* The town the party is in, or -1 outdoors, in an outdoor fight too. */
static int current_town(int mode)
{
	if (mode == MODE_TOWN || (mode == MODE_COMBAT && GAME_I16(COMBAT_IN_TOWN)))
		return GAME_I16(TOWN_NUMBER);
	return -1;
}

/*
 * area: the party entering an area, with town when it enters a town and
 * left_town when it leaves one for the outdoors. record_log leaves out the
 * game's "Now entering:" line, which says the same on the way in only.
 */
static int record_mode_and_area(void)
{
	int mode = GAME_I16(MODE), recorded = 0, town = playing(mode) ? current_town(mode) : last_town;
	char area[256] = "", name[256];

	if (playing(mode))
		area_name(area, sizeof(area));
	if (started && mode != last_mode) {
		struct json_writer *out = party_event_begin("mode");

		write_mode(out, mode);
		if (mode == MODE_COMBAT)
			write_enemy_names(out);
		event_end();
		recorded = 1;
	}
	if (started && area[0] && (strcmp(area, last_area) != 0 || town != last_town)) {
		struct json_writer *out = party_event_begin("area");

		json_key(out, "area");
		json_write_string(out, area);
		if (town >= 0 && town != last_town && town_name(town, name, sizeof(name))) {
			json_key(out, "town");
			json_write_string(out, name);
		} else if (town < 0 && last_town >= 0 && town_name(last_town, name, sizeof(name))) {
			json_key(out, "left_town");
			json_write_string(out, name);
		}
		event_end();
		recorded = 1;
	}
	last_mode = mode;
	last_town = town;
	strcpy(last_area, area);
	return recorded;
}

/*
 * The end of a conversation: the screen leaves it for anything but a shop,
 * which a conversation opens and comes back to when the shop closes. Escape,
 * the end button and an option that ends it all close it this way.
 */
static int record_conversation_end(void)
{
	static int talking;
	int screen = GAME_I16(SCREEN), ended;

	ended = started && talking && screen != SCREEN_TALK && screen != SCREEN_SHOP;
	talking = screen == SCREEN_TALK || (talking && screen == SCREEN_SHOP);
	if (!ended)
		return 0;
	party_event_begin("conversation_ended");
	event_end();
	return 1;
}

static int record_party(void)
{
	int pc, recorded = 0;

	for (pc = 0; pc < PARTY_SIZE; pc++) {
		int status = status_of(pc);

		/* A member that joins or leaves, as when a game is loaded, isn't news. */
		if (started && status != last_status[pc] && status != 0 && last_status[pc] != 0) {
			struct json_writer *out = party_event_begin("party");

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

/*
 * How many of a kind of item a member holds in slots first to end - 1: its
 * charges, as the state gives them for a stack or a wand, or else 1 each.
 */
static int held(const struct game_item *member, int type, int first, int end)
{
	int slot, total = 0;

	for (slot = first; slot < end; slot++)
		if (member[slot].type == type)
			total += member[slot].charges ? member[slot].charges : 1;
	return total;
}

static int quantity(const struct game_item *member, int type)
{
	return held(member, type, 0, CREATURE_ITEM_COUNT);
}

static void write_member_name(struct json_writer *out, int pc)
{
	write_game_text(out, (const char *)creature(pc) + CREATURE_NAME, CREATURE_NAME_SIZE);
}

/*
 * How much of an item an event tells of: a wand's charges, which are uses, or
 * for more than one, how many, as of a stack. The game takes every other item
 * with charges for a stack (0x447210).
 */
static void write_amount(struct json_writer *out, const struct game_item *item, int amount)
{
	if (item->charges && item_variety(item->type) == VARIETY_WAND) {
		json_key(out, "charges");
		json_write_int(out, amount);
	} else if (amount > 1) {
		json_key(out, "count");
		json_write_int(out, amount);
	}
}

/*
 * Writes the items that more of are in to than in from, each with the name of
 * the member holding them in to, under member_key, and, for more than one, how
 * many. Comparing by kind rather than by slot keeps a pack that closed up after
 * a sale from counting as changed.
 */
static void write_items_gained(struct json_writer *out, struct game_item (*from)[CREATURE_ITEM_COUNT],
	struct game_item (*to)[CREATURE_ITEM_COUNT], const char *member_key)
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
			json_key(out, "name");
			json_write_string(out, name);
			json_key(out, member_key);
			write_member_name(out, pc);
			write_amount(out, &to[pc][slot], gained);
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
	char message[GAME_TEXT_SIZE(SHOP_MESSAGE_SIZE)] = "";
	int gold = GAME_I16(GOLD), in_shop = GAME_I16(SCREEN) == SCREEN_SHOP, recorded = 0;

	if (in_shop)
		text_from_game((const char *)(uintptr_t)SHOP_MESSAGE, SHOP_MESSAGE_SIZE, message, sizeof(message));
	if (started && in_shop && last_in_shop) {
		struct json_writer *out = NULL;

		if (gold < last_gold) {
			out = party_event_begin("purchase");
			json_key(out, "paid");
			json_write_int(out, last_gold - gold);
			if (message[0]) {
				json_key(out, "message");
				json_write_string(out, message);
			}
			write_items_gained(out, last_items, items, "to");
		} else if (gold > last_gold) {
			out = party_event_begin("sale");
			json_key(out, "price");
			json_write_int(out, gold - last_gold);
			write_items_gained(out, items, last_items, "from");
		} else if (message[0] && strcmp(message, last_shop_message) != 0) {
			out = party_event_begin("shop_message");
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
	strcpy(last_shop_message, message);
	return recorded;
}

/*
 * What happens to the party's items, as the game's item routines do it, which
 * backend.c's hooks tell of: an item used up, given to another member,
 * equipped, unequipped, dropped, or thrown away by a drop outdoors, where the
 * game warns that the item will be gone forever. The game's log tells finds,
 * such as "Tamsin gets Fish.", but not who used, gave or dropped what. An item
 * put on the cursor is only noted as lifted, with where it came from: where
 * it lands decides the event, and Escape, which puts it back, makes none.
 * Purchases and sales have their own events, and a charge used up from an
 * equipped slot, such as an arrow fired, isn't counted, so that a fight
 * doesn't add an event for every shot.
 */
enum move_kind { MOVE_USED, MOVE_GIVEN, MOVE_EQUIPPED, MOVE_UNEQUIPPED, MOVE_DROPPED, MOVE_THROWN_AWAY, MOVE_KINDS };
static const char *const move_keys[MOVE_KINDS] = {"used", "given", "equipped", "unequipped", "dropped", "thrown_away"};

/* An item that moved, as it was, between two members (the same one but for a give), and how much of it. */
struct item_move {
	struct game_item item;
	int from, to, amount;
};

#define MAX_MOVES 32
/* The moves since the last inventory event. */
static struct item_move moves[MOVE_KINDS][MAX_MOVES];
static int move_counts[MOVE_KINDS];

/* The item on the cursor as it was lifted: from which member, -1 for the ground, and whether from an equipped slot. */
struct lift {
	int active, member, equipped;
	struct game_item item;
};
static struct lift lifted;

/*
 * The calls of the routines that events.c follows that are running: the
 * kind, the arguments, and the mode, cursor and lift as each began.
 */
#define EVENT_CALLS 8
static struct {
	int kind, mode;
	uint32_t arguments[6];
	struct game_item cursor;
	struct lift lifted;
} event_calls[EVENT_CALLS];
static int event_call_count;

/* How much of an item a move tells of: a stack's size or a wand's charges, or 1. */
static int amount_of(const struct game_item *item)
{
	return item->charges > 1 || (item->charges == 1 && item_variety(item->type) == VARIETY_WAND) ? item->charges : 1;
}

static int same_item(const struct game_item *a, const struct game_item *b)
{
	return a->type == b->type && a->charges == b->charges && a->flags == b->flags && a->enchantment == b->enchantment;
}

static void add_move(enum move_kind kind, const struct game_item *item, int from, int to, int amount)
{
	int i;

	if (item->type <= 0 || from < 0 || from >= PARTY_SIZE || to < 0 || to >= PARTY_SIZE)
		return;
	for (i = 0; i < move_counts[kind]; i++) {
		struct item_move *move = &moves[kind][i];

		if (move->item.type == item->type && move->from == from && move->to == to) {
			move->amount += amount;
			return;
		}
	}
	if (move_counts[kind] < MAX_MOVES)
		moves[kind][move_counts[kind]++] = (struct item_move){*item, from, to, amount};
}

void note_unequipped(int pc, const struct game_item *item)
{
	add_move(MOVE_UNEQUIPPED, item, pc, pc, amount_of(item));
}

/*
 * Writes the moves of a kind as a list under its key, each with the item's
 * name as it was, the members as from and to for a give and as by otherwise,
 * and how many uses, or for the others how much moved.
 */
static void write_moves(struct json_writer *out, enum move_kind kind)
{
	int i;

	if (move_counts[kind] == 0)
		return;
	json_key(out, move_keys[kind]);
	json_array_begin(out);
	for (i = 0; i < move_counts[kind]; i++) {
		const struct item_move *move = &moves[kind][i];
		char name[GAME_TEXT_SIZE(ITEM_TYPE_NAME_SIZE)];

		item_name(&move->item, name, sizeof(name));
		json_object_begin(out);
		json_key(out, "name");
		json_write_string(out, name);
		if (kind == MOVE_GIVEN) {
			json_key(out, "from");
			write_member_name(out, move->from);
			json_key(out, "to");
			write_member_name(out, move->to);
		} else {
			json_key(out, "by");
			write_member_name(out, move->to);
		}
		/* Each use takes one, whatever the item holds. */
		if (kind == MOVE_USED) {
			if (move->amount > 1) {
				json_key(out, "count");
				json_write_int(out, move->amount);
			}
		} else {
			write_amount(out, &move->item, move->amount);
		}
		json_object_end(out);
	}
	json_array_end(out);
}

static struct game_item cursor_item(void)
{
	return load_item((const void *)(uintptr_t)CURSOR_ITEM);
}

/*
 * Skill levels bought on the character screen in a training hall, as Done
 * closes it: the levels each member has then against the screen's own
 * backups from when it opened, which Cancel would put back, with the skill
 * points left, the gold paid and the gold left. One visit can train several
 * members, which the screen steps through. Levels bought in the visit and
 * given back in it come to nothing.
 */
static void record_training(void)
{
	struct json_writer *out = NULL;
	int paid = GAME_I16(CHARACTER_SCREEN_GOLD) - GAME_I16(GOLD), pc, skill;

	for (pc = 0; pc < PARTY_SIZE; pc++) {
		const uint8_t *record = creature(pc);
		int listed = 0;

		for (skill = 0; skill < SKILL_COUNT; skill++) {
			int before = GAME_I16(CHARACTER_SCREEN_SKILLS + 2 * (pc * SKILL_SLOTS + skill));
			int after = GAME_I16((uintptr_t)record + CREATURE_BASE_SKILLS + 2 * skill);

			if (before == after)
				continue;
			if (!out) {
				out = party_event_begin("training");
				json_key(out, "members");
				json_array_begin(out);
			}
			if (!listed) {
				json_object_begin(out);
				json_key(out, "name");
				write_member_name(out, pc);
				json_key(out, "skills");
				json_array_begin(out);
				listed = 1;
			}
			json_object_begin(out);
			json_key(out, "skill");
			json_write_string(out, skill_name(skill));
			json_key(out, "from");
			json_write_int(out, before);
			json_key(out, "to");
			json_write_int(out, after);
			/* What the character screen shows: the trained level with the bonuses of items and traits. */
			json_key(out, "level");
			json_write_int(out, GAME_I16((uintptr_t)record + CREATURE_SKILLS + 2 * skill));
			json_object_end(out);
		}
		if (listed) {
			json_array_end(out);
			json_key(out, "skill_points");
			json_write_int(out, GAME_I16((uintptr_t)record + CREATURE_SKILL_POINTS));
			json_object_end(out);
		}
	}
	if (!out)
		return;
	json_array_end(out);
	if (paid > 0) {
		json_key(out, "paid");
		json_write_int(out, paid);
	}
	/* What the party has left, which a reader keeps track of. */
	json_key(out, "gold");
	json_write_int(out, GAME_I16(GOLD));
	event_end();
}

/*
 * Paid identification, the service a conversation offers: on the inventory's
 * identify page, the click handler pays the fee (0x443AB0) and, when the
 * party had it, marks the item identified (0x4422C0), as the identify tool
 * does. identify_paid holds the fee from that payment until the item is
 * marked, so that Item Lore, which marks items too, isn't taken for it; the
 * game writes nothing to the log for either.
 */
static int identify_paid;

/* Writes an item identified for a fee: whose it is, its name before and after, the fee and the gold left. */
static void record_identified(const struct game_item *slot)
{
	uintptr_t address = (uintptr_t)slot;
	struct game_item item = load_item(slot), known = item;
	char before[GAME_TEXT_SIZE(ITEM_TYPE_NAME_SIZE)], after[GAME_TEXT_SIZE(ITEM_TYPE_NAME_SIZE)];
	struct json_writer *out;
	int pc = -1;

	if (address >= CREATURES && address < CREATURES + PARTY_SIZE * CREATURE_SIZE)
		pc = (int)((address - CREATURES) / CREATURE_SIZE);
	known.flags |= ITEM_IDENTIFIED;
	item_name(&item, before, sizeof(before));
	item_name(&known, after, sizeof(after));
	out = party_event_begin("identified");
	json_key(out, "name");
	json_write_string(out, before);
	json_key(out, "as");
	json_write_string(out, after);
	if (pc >= 0) {
		json_key(out, "by");
		write_member_name(out, pc);
	}
	json_key(out, "paid");
	json_write_int(out, identify_paid);
	json_key(out, "gold");
	json_write_int(out, GAME_I16(GOLD));
	event_end();
}

void event_call_entered(int kind, const uint32_t *stack)
{
	if (kind == HOOK_SET_IDENTIFIED) {
		const struct game_item *item = (const struct game_item *)(uintptr_t)stack[1];

		if (identify_paid && item && (stack[2] & 0xFF) == 1 && !(load_item(item).flags & ITEM_IDENTIFIED))
			record_identified(item);
		identify_paid = 0;
		return;
	}
	/* Done keeps what the visit bought; Cancel puts the backups back, and looking or creating a character buys nothing. */
	if (kind == HOOK_CLOSE_CHARACTER_SCREEN) {
		if ((int16_t)stack[1] == 0 && GAME_I16(CHARACTER_SCREEN_MODE) == CHARACTER_SCREEN_TRAINING)
			record_training();
		return;
	}
	if (kind == HOOK_USE_CHARGE) {
		int pc = (int16_t)stack[1], slot = (int16_t)stack[2];

		/* Named as it is before the charge goes, since the last one takes the item away. */
		if (pc >= 0 && pc < PARTY_SIZE && slot >= FIRST_PACK_SLOT && slot < CREATURE_ITEM_COUNT) {
			struct game_item item = load_item(item_slot(pc, slot));

			add_move(MOVE_USED, &item, pc, pc, 1);
		}
		return;
	}
	if (event_call_count < EVENT_CALLS) {
		event_calls[event_call_count].kind = kind;
		event_calls[event_call_count].mode = GAME_I16(MODE);
		memcpy(event_calls[event_call_count].arguments, stack + 1, sizeof(event_calls[0].arguments));
		event_calls[event_call_count].cursor = cursor_item();
		event_calls[event_call_count].lifted = lifted;
	}
	event_call_count++;
}

/*
 * What a call of an item routine did, as it returns: result is what it
 * returned, for a give or an equip whether it worked. The agent's tools call
 * give, equip and drop without lifting the item, so where no item was lifted,
 * the member the routine is given is whose the item is.
 */
void event_call_returned(int kind, int returned, uint32_t result)
{
	struct game_item cursor = cursor_item();

	if (event_call_count == 0)
		return;
	event_call_count--;
	if (event_call_count >= EVENT_CALLS || !returned)
		return;
	{
		const uint32_t *arguments = event_calls[event_call_count].arguments;
		const struct lift *lift = &event_calls[event_call_count].lifted;
		const struct game_item before = event_calls[event_call_count].cursor;
		int mode = event_calls[event_call_count].mode;

		switch (kind) {
		case HOOK_PICK_UP: {
			int pc = (int16_t)arguments[0], slot = (int16_t)arguments[1], source = (int16_t)arguments[2];

			if (cursor.type <= 0)
				break;
			/* pc -1 takes the item from the ground, for the get items window. */
			lifted.active = 1;
			lifted.member = pc >= 0 && source >= 0 && source < PARTY_SIZE ? source : -1;
			lifted.equipped = lifted.member >= 0 && slot < FIRST_PACK_SLOT;
			lifted.item = cursor;
			break;
		}
		case HOOK_GIVE: {
			int from = (int16_t)arguments[0], to = (int16_t)arguments[1];
			struct game_item item = load_item(&arguments[2]);

			if (!(result & 0xFF))
				break;
			if (lift->active)
				from = lift->member;
			/* Back into its own pack: from an equipped slot, that unequips it. */
			if (to != from)
				add_move(MOVE_GIVEN, &item, from, to, amount_of(&item));
			else if (lift->active && lift->equipped)
				add_move(MOVE_UNEQUIPPED, &item, to, to, amount_of(&item));
			lifted.active = 0;
			break;
		}
		case HOOK_EQUIP: {
			int pc = (int16_t)arguments[0], from = lift->active && lift->member >= 0 ? lift->member : pc;
			struct game_item item = load_item(&arguments[1]);

			if (result & 0xFF) {
				if (from != pc)
					add_move(MOVE_GIVEN, &item, from, pc, amount_of(&item));
				add_move(MOVE_EQUIPPED, &item, pc, pc, amount_of(&item));
				lifted.active = 0;
			} else if (before.type > 0 && cursor.type > 0 && !same_item(&before, &cursor)) {
				/* A swap: the cursor's item went into the slot, and the one that was there is on the cursor now. */
				if (from != pc)
					add_move(MOVE_GIVEN, &before, from, pc, amount_of(&before));
				add_move(MOVE_EQUIPPED, &before, pc, pc, amount_of(&before));
				lifted = (struct lift){1, pc, 1, cursor};
			}
			break;
		}
		case HOOK_DROP: {
			int member = lift->active ? lift->member : (int16_t)arguments[0];
			struct game_item item = load_item(&arguments[1]);

			/* Outdoors the game asks first, and a yes clears the cursor; the drop tool takes the item from its slot. */
			if (mode == MODE_TOWN || mode == MODE_COMBAT)
				add_move(MOVE_DROPPED, &item, member, member, amount_of(&item));
			else if (mode == MODE_OUTDOORS && (before.type <= 0 || cursor.type <= 0))
				add_move(MOVE_THROWN_AWAY, &item, member, member, amount_of(&item));
			if (cursor.type <= 0)
				lifted.active = 0;
			break;
		}
		case HOOK_RELEASE:
			/* An item that found no room to go back to stays on the cursor. */
			if (cursor.type > 0)
				break;
			/* Back to where it came from: from an equipped slot, that is the pack, which unequips it. */
			if (lift->active && lift->equipped && (arguments[0] & 0xFF))
				add_move(MOVE_UNEQUIPPED, &lift->item, lift->member, lift->member, amount_of(&lift->item));
			lifted.active = 0;
			break;
		case HOOK_PAY_GOLD: {
			int amount = (int16_t)arguments[0];

			/* Only the identification fee, paid on the identify page, comes before an item marked identified. */
			if ((result & 0xFF) && GAME_I16(INVENTORY_PAGE) == INVENTORY_PAGE_IDENTIFY && amount == GAME_I16(IDENTIFY_FEE))
				identify_paid = amount;
			break;
		}
		}
	}
}

static int record_moves(void)
{
	struct json_writer *out;
	int kind, any = 0;

	for (kind = 0; kind < MOVE_KINDS; kind++)
		any |= move_counts[kind] > 0;
	if (!any)
		return 0;
	out = party_event_begin("inventory");
	for (kind = 0; kind < MOVE_KINDS; kind++)
		write_moves(out, kind);
	event_end();
	memset(move_counts, 0, sizeof(move_counts));
	return 1;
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
		*out = party_event_begin("shop_changed");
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
		out = party_event_begin("shop");
		json_key(out, "shop");
		write_shop(out, 1);
	} else if (started && open) {
		if (shopper != last_shopper) {
			json_key(shop_change(&out), "shopper");
			write_game_text(out, (const char *)creature(shopper) + CREATURE_NAME, CREATURE_NAME_SIZE);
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
	int mode = GAME_I16(MODE);

	write_summary(out);
	json_key(out, "gold");
	json_write_int(out, GAME_I16(GOLD));
	/* For watch, which tells the date as a result's now starts and as each day begins. */
	if (mode == MODE_OUTDOORS || mode == MODE_TOWN || mode == MODE_COMBAT) {
		char date[128];

		game_date(date, sizeof(date));
		json_key(out, "date");
		json_write_string(out, date);
	}
	if (mode == MODE_COMBAT)
		write_enemy_names(out);
	snapshot_end();
	last_snapshot = GetTickCount();
}

void record_events(void)
{
	int recorded = 0, due, moved, pc, slot, mode = GAME_I16(MODE);

	if (!started)
		last_log = transcript_position();
	/* A click pays the fee and marks the item before the game waits for input again. */
	identify_paid = 0;
	/* A fight keeps the tile where it began; its moves are on the combat map, and the log tells them. */
	if (mode == MODE_OUTDOORS || mode == MODE_TOWN) {
		party_position(&place_x, &place_y);
		placed = 1;
	} else if (mode != MODE_COMBAT) {
		placed = 0;
	}
	recorded |= record_log();
	recorded |= record_mode_and_area();
	recorded |= record_party();
	recorded |= record_change("dialog", &last_dialog, dialog_member);
	recorded |= record_change("conversation", &last_conversation, conversation_member);
	recorded |= record_conversation_end();
	for (pc = 0; pc < PARTY_SIZE; pc++)
		for (slot = 0; slot < CREATURE_ITEM_COUNT; slot++)
			items[pc][slot] = load_item(item_slot(pc, slot));
	recorded |= record_trade();
	recorded |= record_moves();
	memcpy(last_items, items, sizeof(items));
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
