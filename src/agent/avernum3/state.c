/* Reads the game's state and writes it as JSON. Runs on the game's thread. */
#include <stdio.h>
#include <string.h>

#include "avernum3.h"
#include "game.h"

static const char *const skill_names[] = {
	"Strength", "Dexterity", "Intelligence", "Endurance", "Melee Weapons", "Pole Weapons", "Bows",
	"Thrown Missiles", "Hardiness", "Defense", "Assassination", "Mage Spells", "Priest Spells", "Arcane Lore",
	"Potion Making", "Tool Use", "Nature Lore", "First Aid", "Luck", "Barter", "Find Herbs", "Blademaster",
	"Anatomy", "Gymnastics", "Pathfinder", "Magery", "Resistance", "Dread Curse", "Vahnatai Lore", "Parry",
};

static const char *const healer_services[] = {
	"Heal Damage", "Cure Dumbfounding", "Cure Disease", "Cure Paralysis", "Uncurse Items",
	"Cure Stoned Character", "Raise Dead", "Resurrection",
};

const char *skill_name(int skill)
{
	return skill >= 0 && skill < SKILL_COUNT ? skill_names[skill] : NULL;
}

int skill_number(const char *name)
{
	int i;

	for (i = 0; i < SKILL_COUNT; i++)
		if (_stricmp(name, skill_names[i]) == 0)
			return i;
	return -1;
}

const char *mode_name(int mode)
{
	switch (mode) {
	case MODE_OUTDOORS:
		return "outdoors";
	case MODE_TOWN:
		return "town";
	case MODE_COMBAT:
		return "combat";
	default:
		return NULL;
	}
}

static const char *screen_name(int screen)
{
	switch (screen) {
	case SCREEN_NORMAL:
		return "normal";
	case SCREEN_LOOK:
		return "look: choose a target";
	case SCREEN_TALK_TARGET:
		return "talk: choose who";
	case SCREEN_TALK:
		return "talking";
	case SCREEN_SPELL_TARGET:
		return "spell: choose targets";
	case SCREEN_SHOP:
		return "shopping";
	case SCREEN_MAGE_SPELLS:
		return "mage spells";
	case SCREEN_POTIONS:
		return "potion recipes";
	case SCREEN_GET_ITEMS:
		return "getting items";
	case SCREEN_CHARACTER:
		return "character info";
	case SCREEN_HELP:
		return "help";
	case SCREEN_ABILITIES:
		return "abilities";
	case SCREEN_CHOOSE_PC:
		return "spell: choose a party member";
	case SCREEN_FIRE_TARGET:
		return "fire: choose a target";
	case SCREEN_FIRST_AID:
		return "first aid: choose a party member";
	case SCREEN_PRIEST_SPELLS:
		return "priest spells";
	case SCREEN_FILE_MENU:
		return "file menu";
	default:
		return NULL;
	}
}

const char *status_name(int status)
{
	static const char *const names[] = {"absent", "alive", "dead", "dust", "stone"};

	return status >= 0 && status <= 4 ? names[status] : "unknown";
}

void write_game_text(struct json_writer *out, const char *text, size_t size)
{
	char utf8[GAME_TEXT_SIZE(256)];
	size_t length = text_from_game(text, size, utf8, sizeof(utf8));

	json_write_string_n(out, utf8, length);
}

void creature_name(int index, char *name, size_t size)
{
	text_from_game(creature(index) + CREATURE_NAME, CREATURE_NAME_SIZE, name, size);
}

void write_save_path(struct json_writer *out)
{
	char path[GAME_TEXT_SIZE(SAVE_PATH_SIZE)];
	size_t length = text_from_ansi((const char *)SAVE_PATH, SAVE_PATH_SIZE, path, sizeof(path));

	json_write_string_n(out, path, length);
}

static void write_position(struct json_writer *out, int x, int y)
{
	json_array_begin(out);
	json_write_int(out, x);
	json_write_int(out, y);
	json_array_end(out);
}

static int16_t field16(const uint8_t *record, int offset)
{
	int16_t value;

	memcpy(&value, record + offset, sizeof(value));
	return value;
}

static int32_t field32(const uint8_t *record, int offset)
{
	int32_t value;

	memcpy(&value, record + offset, sizeof(value));
	return value;
}

int item_identified(const struct game_item *item)
{
	return (item->flags & ITEM_IDENTIFIED) || item_type(item->type)[ITEM_TYPE_ALWAYS_IDENTIFIED];
}

void item_name(const struct game_item *item, char *name, int size)
{
	const uint8_t *record = item_type(item->type);
	int identified = item_identified(item);

	if (identified)
		text_from_game(record + ITEM_TYPE_NAME, ITEM_TYPE_NAME_SIZE, name, (size_t)size);
	else
		text_from_game(record + ITEM_TYPE_UNIDENTIFIED_NAME, ITEM_TYPE_UNIDENTIFIED_NAME_SIZE, name, (size_t)size);
}

int check_item_name(struct action *action, const struct game_item *item, int slot)
{
	char wanted[256], name[256];
	size_t length;

	if (json_string(action->request, json_get(action->request, 0, "item"), wanted, sizeof(wanted)) < 0) {
		fail(action, "item is required: the item's name as the state gives it for that slot");
		return 0;
	}
	/* Without the spaces that some names end in, which the state leaves out too (text_from_game). */
	item_name(item, name, sizeof(name));
	for (length = strlen(wanted); length > 0 && wanted[length - 1] == ' '; length--)
		wanted[length - 1] = '\0';
	if (_stricmp(wanted, name) != 0) {
		snprintf(action->text, sizeof(action->text), "slot %d holds %s, not %s; pack slots shift after every change, so "
			"take the slot from the latest state", slot, name, wanted);
		fail(action, action->text);
		return 0;
	}
	return 1;
}

void write_item_name(struct json_writer *out, int type, int identified)
{
	const uint8_t *record = item_type(type);

	if (identified)
		write_game_text(out, (const char *)record + ITEM_TYPE_NAME, ITEM_TYPE_NAME_SIZE);
	else
		write_game_text(out, (const char *)record + ITEM_TYPE_UNIDENTIFIED_NAME, ITEM_TYPE_UNIDENTIFIED_NAME_SIZE);
}

/* A weight in pounds from the game's tenths, with the tenth only when it isn't 0. */
static void write_pounds(struct json_writer *out, int tenths)
{
	char text[16];

	if (tenths % 10)
		snprintf(text, sizeof(text), "%d.%d", tenths / 10, tenths % 10);
	else
		snprintf(text, sizeof(text), "%d", tenths / 10);
	json_write_raw(out, text);
}

/* Writes the members describing an item. */
static void write_item_members(struct json_writer *out, const struct game_item *item)
{
	int identified = item_identified(item);
	int weight = item_weight(*item);

	json_key(out, "name");
	write_item_name(out, item->type, identified);
	/* Single items have 0 charges; stacks, wands and food have 1 or more, though the game only shows 2 and above. */
	if (item->charges) {
		json_key(out, "charges");
		json_write_int(out, item->charges);
	}
	if (weight > 0) {
		json_key(out, "weight");
		write_pounds(out, weight);
	}
	if (!identified) {
		json_key(out, "identified");
		json_write_bool(out, 0);
	}
	if (identified && (item->flags & ITEM_CURSED)) {
		json_key(out, "cursed");
		json_write_bool(out, 1);
	}
	if (item->flags & ITEM_NOT_YOURS) {
		json_key(out, "not_yours");
		json_write_bool(out, 1);
	}
}

static void write_items(struct json_writer *out, int pc, int first, int last)
{
	/* Shops only buy from the pack, where the inventory shows a price beside each item the shop buys. */
	int prices = first >= FIRST_PACK_SLOT && shop_buys_items();
	int slot;

	json_array_begin(out);
	for (slot = first; slot <= last; slot++) {
		struct game_item item = load_item(item_slot(pc, slot));

		if (item.type <= 0)
			continue;
		json_object_begin(out);
		json_key(out, "slot");
		json_write_int(out, slot);
		write_item_members(out, &item);
		if (prices && item_sellable(&item)) {
			json_key(out, "sell_price");
			json_write_int(out, sell_price(item));
		} else if (prices) {
			json_key(out, "sellable");
			json_write_bool(out, 0);
		}
		json_object_end(out);
	}
	json_array_end(out);
}

void write_pack(struct json_writer *out, int pc)
{
	write_items(out, pc, FIRST_PACK_SLOT, CREATURE_ITEM_COUNT - 1);
}

/* Status effects, with the manual's names; a negative value is the opposite effect. */
static const struct {
	const char *name;
	const char *negative;
} conditions[STATUS_EFFECT_COUNT] = {
	{"poisoned", NULL}, {"shielded", "weakened"}, {"blessed", "cursed"}, {"hasted", "slowed"},
	{"invulnerable", NULL}, {"magic resistant", NULL}, {"webbed", NULL}, {"diseased", NULL},
	{"charmed", NULL}, {"effect 9", NULL}, {"asleep", "alert"}, {"paralyzed", NULL}, {"acid", NULL},
	{"dumbfounded", NULL}, {"sanctuary", NULL}, {"martyr's shield", NULL}, {"divinely touched", NULL},
	{"resistant", NULL}, {"confused", NULL}, {"enlightened", NULL}, {"scared", NULL}, {"enfeebled", NULL},
	{"regenerating", NULL}, {"nimble fingers", NULL}, {"featherfall", NULL}, {"flying", NULL},
	{"safe travel", NULL}, {"hovering feet", NULL}, {"drunk", NULL}, {"forcecaged", NULL}, {"terrified", NULL},
	{"effect 31", NULL}, {"effect 32", NULL}, {"effect 33", NULL}, {"effect 34", NULL},
};

const char *condition_name(int effect, int value)
{
	if (effect < 0 || effect >= STATUS_EFFECT_COUNT)
		return "an effect";
	return value < 0 && conditions[effect].negative ? conditions[effect].negative : conditions[effect].name;
}

/* Writes "conditions" with the status effects that are on, if any. */
void write_conditions(struct json_writer *out, const uint8_t *record)
{
	int i, any = 0;

	for (i = 0; i < STATUS_EFFECT_COUNT; i++) {
		int value = field16(record, CREATURE_STATUS_EFFECTS + 2 * i);

		if (!value)
			continue;
		if (!any) {
			json_key(out, "conditions");
			json_object_begin(out);
			any = 1;
		}
		json_key(out, value < 0 && conditions[i].negative ? conditions[i].negative : conditions[i].name);
		json_write_int(out, value < 0 ? -value : value);
	}
	if (any)
		json_object_end(out);
}

static const char *const derived_skill_names[DERIVED_SKILL_COUNT] = {
	"Health", "Spell Energy", "Poison Resistance", "Magic Resistance", "Willpower", "Resist Elements", "Item Lore",
	"Rune Reading",
};

/* The groups of trainable skills under the character screen's headings (0x4B6E00). */
static const struct {
	const char *name;
	int first, last;
} skill_groups[] = {
	{"attributes", 0, 3}, {"weaponry", 4, 10}, {"magical", 11, 14}, {"useful", 15, 18}, {"special", 19, 29},
};

void write_skill_list(struct json_writer *out, int pc)
{
	const uint8_t *record = creature(pc);
	size_t group;
	int skill;

	json_key(out, "skill_points");
	json_write_int(out, field16(record, CREATURE_SKILL_POINTS));
	for (group = 0; group < sizeof(skill_groups) / sizeof(skill_groups[0]); group++) {
		json_key(out, skill_groups[group].name);
		json_object_begin(out);
		for (skill = skill_groups[group].first; skill <= skill_groups[group].last; skill++) {
			int level = skill_level(pc, skill), trained = field16(record, CREATURE_BASE_SKILLS + 2 * skill);

			/* The character screen lists a special skill only once the member has it. */
			if (skill_groups[group].first == 19 && !level && !trained)
				continue;
			json_key(out, skill_names[skill]);
			json_object_begin(out);
			json_key(out, "level");
			json_write_int(out, level);
			json_key(out, "trained");
			json_write_int(out, trained);
			json_object_end(out);
		}
		json_object_end(out);
	}
	json_key(out, "derived");
	json_object_begin(out);
	for (skill = 0; skill < DERIVED_SKILL_COUNT; skill++) {
		json_key(out, derived_skill_names[skill]);
		json_write_int(out, skill_level(pc, FIRST_DERIVED_SKILL + skill));
	}
	json_object_end(out);
	json_key(out, "abilities");
	write_abilities(out, pc);
}

static void write_party_member(struct json_writer *out, int pc)
{
	const uint8_t *record = creature(pc);
	int mode = GAME_I16(MODE);

	json_object_begin(out);
	json_key(out, "pc");
	json_write_int(out, pc);
	json_key(out, "name");
	write_game_text(out, (const char *)record + CREATURE_NAME, CREATURE_NAME_SIZE);
	if (field16(record, CREATURE_STATUS) != 1) {
		json_key(out, "status");
		json_write_string(out, status_name(field16(record, CREATURE_STATUS)));
	}
	if (pc == GAME_I16(ACTIVE_PC)) {
		json_key(out, "active");
		json_write_bool(out, 1);
	}
	json_key(out, "hp");
	json_write_int(out, field16(record, CREATURE_HP));
	json_key(out, "hp_max");
	json_write_int(out, field16(record, CREATURE_HP_MAX));
	if (field16(record, CREATURE_STATUS) == 1 && field16(record, CREATURE_HP) <= 0) {
		json_key(out, "at_deaths_door");
		json_write_bool(out, 1);
	}
	json_key(out, "sp");
	json_write_int(out, field16(record, CREATURE_SP));
	json_key(out, "sp_max");
	json_write_int(out, field16(record, CREATURE_SP_MAX));
	if (mode == MODE_COMBAT) {
		json_key(out, "action_points");
		json_write_int(out, field16(record, CREATURE_ACTION_POINTS));
	}
	if (mode != MODE_OUTDOORS) {
		json_key(out, "position");
		write_position(out, record[CREATURE_POSITION], record[CREATURE_POSITION + 1]);
	}
	write_conditions(out, record);
	json_key(out, "level");
	json_write_int(out, field16(record, CREATURE_LEVEL));
	json_key(out, "experience");
	json_write_int(out, field32(record, CREATURE_EXPERIENCE));
	json_key(out, "skill_points");
	json_write_int(out, field16(record, CREATURE_SKILL_POINTS));
	/* The items themselves are in the inventory, which the state leaves out: most calls don't need them. */
	if (carried_weight(pc) > weight_capacity(pc)) {
		json_key(out, "overloaded");
		json_write_bool(out, 1);
	}
	json_object_end(out);
}

void write_inventory(struct json_writer *out, int only)
{
	int pc;

	json_key(out, "party");
	json_array_begin(out);
	for (pc = 0; pc < PARTY_SIZE; pc++) {
		const uint8_t *record = creature(pc);

		if (!field16(record, CREATURE_STATUS) || (only >= 0 && pc != only))
			continue;
		json_object_begin(out);
		json_key(out, "pc");
		json_write_int(out, pc);
		json_key(out, "name");
		write_game_text(out, (const char *)record + CREATURE_NAME, CREATURE_NAME_SIZE);
		json_key(out, "weight");
		write_pounds(out, carried_weight(pc));
		json_key(out, "weight_max");
		write_pounds(out, weight_capacity(pc));
		if (carried_weight(pc) > weight_capacity(pc)) {
			json_key(out, "overloaded");
			json_write_bool(out, 1);
		}
		json_key(out, "equipped");
		write_items(out, pc, 0, FIRST_PACK_SLOT - 1);
		json_key(out, "pack");
		write_pack(out, pc);
		json_object_end(out);
	}
	json_array_end(out);
}

static void write_creature(struct json_writer *out, int index)
{
	const uint8_t *record = creature(index);

	json_object_begin(out);
	json_key(out, "id");
	json_write_int(out, index);
	json_key(out, "name");
	write_game_text(out, (const char *)record + CREATURE_NAME, CREATURE_NAME_SIZE);
	json_key(out, "attitude");
	json_write_string(out, attitude_name(index));
	json_key(out, "position");
	write_position(out, record[CREATURE_POSITION], record[CREATURE_POSITION + 1]);
	/* Only an enemy that can go for the party is listed while the party can't see it. */
	write_sight(out, index);
	json_key(out, "hp");
	json_write_int(out, field16(record, CREATURE_HP));
	json_key(out, "hp_max");
	json_write_int(out, field16(record, CREATURE_HP_MAX));
	if (GAME_I16(MODE) == MODE_COMBAT) {
		json_key(out, "action_points");
		json_write_int(out, field16(record, CREATURE_ACTION_POINTS));
	}
	/* At 0 HP a creature is still standing; the next blow kills it. */
	if (field16(record, CREATURE_HP) <= 0) {
		json_key(out, "at_deaths_door");
		json_write_bool(out, 1);
	}
	if (record[CREATURE_SUMMONED]) {
		json_key(out, "summoned");
		json_write_bool(out, 1);
	} else if (field16(record, CREATURE_DIALOGUE) >= 0 && GAME_I16(MODE) == MODE_TOWN) {
		json_key(out, "can_talk");
		json_write_bool(out, 1);
	}
	write_conditions(out, record);
	json_object_end(out);
}

/* The game's tests for what the get items window offers (0x444FE0), with tiles_adjacent, tile_distance and clear_path in game.h. */
#define hostiles_in_view GAME_FUNCTION(0x454650, uint8_t, void)
#define tile_special GAME_FUNCTION(0x44F260, int16_t, uint32_t)
/* Tables, counters, beds, altars and the like, which items lie on. */
#define SPECIAL_TABLE 32
#define GET_ITEMS_RANGE 5
#define GET_ITEMS_PCS 6

/* Whether get items would offer an item at this position: next to a party member, or within 5 tiles while no hostile is in view, along a clear path. */
static int item_in_reach(int x, int y)
{
	uint32_t to = (uint32_t)x | (uint32_t)y << 8;
	uint8_t *mask = (uint8_t *)(uintptr_t)(TOWN_MOVEMENT + (uint32_t)x * TOWN_SIZE + (uint32_t)y);
	uint8_t saved = *mask;
	int any_range = !hostiles_in_view(), pc, reach = 0;

	/* The game clears a table's movement mask for the test, as items lie on tables. */
	if (tile_special(to) == SPECIAL_TABLE)
		*mask = 0;
	for (pc = 0; pc < GET_ITEMS_PCS && !reach; pc++) {
		const uint8_t *record = creature(pc);
		uint32_t from = (uint32_t)record[CREATURE_POSITION] | (uint32_t)record[CREATURE_POSITION + 1] << 8;

		if (field16(record, CREATURE_STATUS) != 1)
			continue;
		/* In outdoor combat the game drops the range limit. */
		if (!tiles_adjacent(from, to) && !(any_range && (tile_distance(from, to) <= GET_ITEMS_RANGE ||
			(GAME_I16(MODE) == MODE_COMBAT && !GAME_I16(COMBAT_IN_TOWN)))))
			continue;
		reach = clear_path(from, to, 1, 1) == 1;
	}
	*mask = saved;
	return reach;
}

void write_ground_items(struct json_writer *out, int center_x, int center_y, int radius)
{
	int i;

	json_array_begin(out);
	for (i = 0; i < GROUND_ITEM_COUNT; i++) {
		struct game_item item = load_item((const void *)(uintptr_t)(GROUND_ITEMS + i * ITEM_SIZE));

		if (item.type <= 0 || item.x < center_x - radius || item.x > center_x + radius ||
			item.y < center_y - radius || item.y > center_y + radius)
			continue;
		/* What lies in a container shows up when it is searched; unexplored tiles are unknown. */
		if ((item.flags & ITEM_CONTAINED) || !town_seen(item.x, item.y))
			continue;
		json_object_begin(out);
		json_key(out, "position");
		write_position(out, item.x, item.y);
		write_item_members(out, &item);
		if (!item_in_reach(item.x, item.y)) {
			json_key(out, "in_reach");
			json_write_bool(out, 0);
		}
		json_object_end(out);
	}
	json_array_end(out);
}

void write_shop_entry_name(struct json_writer *out, int code)
{
	char name[64];

	if (code > 0 && code < 500) {
		write_item_name(out, code, 1);
		return;
	}
	if (code >= 500 && code < 600) {
		char recipe[48];

		if (recipe_name(code - 500, recipe, sizeof(recipe)))
			snprintf(name, sizeof(name), "recipe: %s", recipe);
		else
			snprintf(name, sizeof(name), "potion recipe %d", code - 500);
	} else if (code >= 600 && code < 700)
		snprintf(name, sizeof(name), "training: %s", skill_name(code - 600) ? skill_name(code - 600) : "?");
	else if (code >= 700 && code < 708)
		snprintf(name, sizeof(name), "%s", healer_services[code - 700]);
	else if (shop_spell_level(GAME_I16(ACTIVE_PC), code) >= 0) {
		/* As the shop draws it (0x463870): with "(Level n)" for a spell the shopper knows below level 2. */
		int level = shop_spell_level(GAME_I16(ACTIVE_PC), code);
		char spell_text[64];

		spell_name(code >= 900, code % 100, spell_text, sizeof(spell_text));
		if (level >= 2)
			snprintf(name, sizeof(name), "%s", spell_text);
		else
			snprintf(name, sizeof(name), "%s (Level %d)", spell_text, level + 1);
	} else
		snprintf(name, sizeof(name), "entry %d", code);
	json_write_string(out, name);
}

void write_shop_entry(struct json_writer *out, int entry)
{
	int code = GAME_I16(SHOP_ENTRIES + 2 * entry);
	int level = shop_spell_level(GAME_I16(ACTIVE_PC), code);

	json_object_begin(out);
	json_key(out, "entry");
	json_write_int(out, entry);
	json_key(out, "name");
	write_shop_entry_name(out, code);
	json_key(out, "price");
	json_write_int(out, GAME_I16(SHOP_PRICES + 2 * entry));
	if (level >= 0) {
		json_key(out, "known_level");
		json_write_int(out, level);
	}
	json_object_end(out);
}

void write_shop(struct json_writer *out, int by_name)
{
	int i;

	json_object_begin(out);
	json_key(out, "title");
	write_game_text(out, (const char *)SHOP_TITLE, 64);
	json_key(out, "shopper");
	if (by_name)
		write_game_text(out, (const char *)creature(GAME_I16(ACTIVE_PC)) + CREATURE_NAME, CREATURE_NAME_SIZE);
	else
		json_write_int(out, GAME_I16(ACTIVE_PC));
	json_key(out, "entries");
	json_array_begin(out);
	for (i = 0; i < SHOP_ENTRY_COUNT; i++)
		if (GAME_I16(SHOP_ENTRIES + 2 * i) > 0)
			write_shop_entry(out, i);
	json_array_end(out);
	json_object_end(out);
}

unsigned log_position(void)
{
	int next = GAME_I16(LOG_NEXT);

	return next >= 0 && next < LOG_LINE_COUNT ? (unsigned)next : 0;
}

size_t log_line(unsigned line, char *text, size_t size)
{
	return text_from_game((const char *)(uintptr_t)(LOG_LINES + (line % LOG_LINE_COUNT) * LOG_LINE_SIZE), LOG_TEXT_SIZE,
		text, size);
}

/* Whether a line ends with suffix, not counting the spaces after it. */
static int ends_with(const char *line, const char *suffix)
{
	size_t length = strlen(line), size = strlen(suffix);

	while (length > 0 && line[length - 1] == ' ')
		length--;
	return length >= size && memcmp(line + length - size, suffix, size) == 0;
}

int log_line_routine(const char *line)
{
	/* Walking through another party member swaps the two. */
	if (strncmp(line, "You switch places.", 18) == 0)
		return 1;
	/* A tip that picking up a whole stack in the inventory gives (0x447210). */
	if (strncmp(line, "(To split up a stack of items,", 30) == 0)
		return 1;
	/*
	 * Picking the targets of a spell: the line after the prompt and a line for
	 * each target picked. The line that says who cast what tells the outcome.
	 */
	if (strncmp(line, "  Hit space (or use up all targets)", 35) == 0 || strncmp(line, "  Target added.", 15) == 0 ||
		strncmp(line, "Cast on which character?", 24) == 0)
		return 1;
	/*
	 * A prompt to pick a space or a target, such as "Talk: Select a friendly
	 * character. Press Escape to cancel.", and the line that says it was
	 * cancelled, such as "Talk: Canceled.": the lines after a prompt tell what
	 * came of it, and whoever picked or cancelled knows that already.
	 */
	return strstr(line, "Press Escape to cancel") != NULL || strncmp(line, "Look: Select a space.", 21) == 0 ||
		ends_with(line, "anceled.") || ends_with(line, "ancelled.");
}

/* Writes the transcript's count lines from line start, without the routine ones and the moves the next line continues. */
static void write_log_lines(struct json_writer *out, unsigned start, unsigned count)
{
	unsigned end = (start + count) % TRANSCRIPT_COUNT, i;

	json_array_begin(out);
	for (i = 0; i < count; i++) {
		char line[TRANSCRIPT_LINE_SIZE];
		unsigned at = (start + i) % TRANSCRIPT_COUNT;
		size_t length = transcript_line(at, line, sizeof(line));

		if (length && !log_line_routine(line) && !transcript_move_continues(at, end))
			json_write_string_n(out, line, length);
	}
	json_array_end(out);
}

int log_has_news(unsigned start)
{
	unsigned count = (log_position() + LOG_LINE_COUNT - start) % LOG_LINE_COUNT, i;

	for (i = 0; i < count; i++) {
		char line[GAME_TEXT_SIZE(LOG_TEXT_SIZE)];

		log_line(start + i, line, sizeof(line));
		if (!log_line_routine(line))
			return 1;
	}
	return 0;
}

void write_log_since(struct json_writer *out, unsigned start)
{
	write_log_lines(out, start, (transcript_position() + TRANSCRIPT_COUNT - start) % TRANSCRIPT_COUNT);
}

static void write_log_tail(struct json_writer *out, unsigned count)
{
	write_log_lines(out, (transcript_position() + TRANSCRIPT_COUNT - count) % TRANSCRIPT_COUNT, count);
}

/* The date as the game shows it under the map, worked out the way 0x42E1D0 does: 5000 turns a day. */
void game_date(char *text, int size)
{
	int days = (int16_t)((int32_t)GAME_U32(PARTY_AGE) / 5000);
	int day_of_year = (days + GAME_I16(CALENDAR_OFFSET)) % 280;
	char month[64];

	if (day_of_year < 0)
		day_of_year += 280;
	game_string(MONTH_NAMES + day_of_year / 35, month, sizeof(month));
	snprintf(text, size, "%s %d, Year %d (Day %d)", month, day_of_year % 35 + 1, days / 280 + 833, days + 1);
}

/* Whether the party is in a boat or on horseback, in the game's words. */
static void write_transport(struct json_writer *out)
{
	if (GAME_I16(BOAT_IN_USE) >= 0) {
		json_key(out, "in_boat");
		json_write_bool(out, 1);
	}
	if (GAME_I16(HORSES_IN_USE) >= 0) {
		json_key(out, "on_horseback");
		json_write_bool(out, 1);
	}
}

/*
 * The current quests as the character info screen lists them (0x45FA90,
 * 0x4611C0): the quests marked current, then a "Work For Hire" line for each
 * open job. Writes them when out is set, and returns how many there are.
 */
static int quests(struct json_writer *out)
{
	char text[256];
	int i, count = 0;

	for (i = 1; i < QUEST_COUNT; i++) {
		if (GAME_BYTE(QUESTS + i) != 1)
			continue;
		count++;
		if (out && game_string(QUEST_NAMES + i, text, sizeof(text)))
			json_write_string(out, text);
	}
	for (i = 0; i < JOB_COUNT; i++) {
		if (GAME_I16(JOBS + i * JOB_SIZE) <= 0)
			continue;
		count++;
		if (out)
			json_write_string(out, "Work For Hire");
	}
	return count;
}

void write_quests(struct json_writer *out)
{
	int mode = GAME_I16(MODE);

	json_key(out, "quests");
	json_array_begin(out);
	if (mode == MODE_OUTDOORS || mode == MODE_TOWN || mode == MODE_COMBAT)
		quests(out);
	json_array_end(out);
}

/* The reputation's word, as the character info screen shows it, and how many quests the quests tool lists. */
static void write_reputation_and_quest_count(struct json_writer *out)
{
	char text[256];
	int reputation = GAME_I16(REPUTATION);

	if (reputation >= 0 && game_string(REPUTATION_NAMES + reputation / 6, text, sizeof(text))) {
		json_key(out, "reputation_name");
		json_write_string(out, text);
	}
	json_key(out, "quest_count");
	json_write_int(out, quests(NULL));
}

void write_summary(struct json_writer *out)
{
	int mode = GAME_I16(MODE), screen = GAME_I16(SCREEN);
	const char *name = mode_name(mode);
	int x, y, pc;

	json_key(out, "mode");
	if (name)
		json_write_string(out, name);
	else
		json_write_int(out, mode);
	if (screen != SCREEN_NORMAL) {
		json_key(out, "screen");
		if (screen_name(screen))
			json_write_string(out, screen_name(screen));
		else
			json_write_int(out, screen);
	}
	json_key(out, "turn");
	json_write_int(out, (int32_t)GAME_U32(PARTY_AGE));
	if (mode == MODE_OUTDOORS || mode == MODE_TOWN || mode == MODE_COMBAT) {
		char area[256];

		area_name(area, sizeof(area));
		json_key(out, "area");
		json_write_string(out, area);
	}
	party_position(&x, &y);
	json_key(out, "position");
	write_position(out, x, y);
	if (mode == MODE_OUTDOORS || mode == MODE_TOWN)
		write_transport(out);
	if (mode == MODE_COMBAT) {
		int acting = GAME_I16(COMBAT_ACTIVE);

		json_key(out, "acting");
		json_write_int(out, acting);
		if (acting >= 0 && acting < CREATURE_COUNT) {
			json_key(out, "action_points");
			json_write_int(out, field16(creature(acting), CREATURE_ACTION_POINTS));
		}
	}
	json_key(out, "party");
	json_array_begin(out);
	for (pc = 0; pc < PARTY_SIZE; pc++) {
		const uint8_t *record = creature(pc);
		char name[GAME_TEXT_SIZE(CREATURE_NAME_SIZE)], text[128];

		if (!field16(record, CREATURE_STATUS))
			continue;
		creature_name(pc, name, sizeof(name));
		snprintf(text, sizeof(text), "%s %d/%d HP %d/%d SP%s%s", name,
			field16(record, CREATURE_HP), field16(record, CREATURE_HP_MAX),
			field16(record, CREATURE_SP), field16(record, CREATURE_SP_MAX),
			field16(record, CREATURE_STATUS) != 1 ? " " : "",
			field16(record, CREATURE_STATUS) != 1 ? status_name(field16(record, CREATURE_STATUS)) : "");
		json_write_string(out, text);
	}
	json_array_end(out);
}

static const char *lighting_name(int lighting)
{
	switch (lighting) {
	case LIGHTING_LIT:
		return "lit";
	case LIGHTING_DARK:
		return "dark";
	case LIGHTING_DRAINS:
		return "drains_light";
	case LIGHTING_NONE:
		return "no_light";
	}
	return 0;
}

/* Outdoors no tile is dark, so only the turns of light left are written there, for the next cave. */
static void write_light(struct json_writer *out, int mode)
{
	json_key(out, "light");
	json_object_begin(out);
	json_key(out, "turns");
	json_write_int(out, GAME_I16(PARTY_LIGHT));
	if (mode == MODE_TOWN || (mode == MODE_COMBAT && GAME_I16(COMBAT_IN_TOWN))) {
		int lighting = GAME_I16(TOWN_LIGHTING);

		json_key(out, "radius");
		json_write_int(out, light_level());
		json_key(out, "lighting");
		if (lighting_name(lighting))
			json_write_string(out, lighting_name(lighting));
		else
			json_write_int(out, lighting);
		if (underground()) {
			json_key(out, "underground");
			json_write_bool(out, 1);
		}
	}
	json_object_end(out);
}

void write_state(struct json_writer *out, const struct json *request)
{
	int mode = GAME_I16(MODE), screen = GAME_I16(SCREEN);
	int playing = mode == MODE_OUTDOORS || mode == MODE_TOWN || mode == MODE_COMBAT;
	/* The lists cover what the game's view shows, not a size the caller picks. */
	int reach = view_reach();
	int x, y, i;
	party_position(&x, &y);

	json_key(out, "mode");
	if (mode_name(mode))
		json_write_string(out, mode_name(mode));
	else
		json_write_int(out, mode);
	json_key(out, "screen");
	if (screen_name(screen))
		json_write_string(out, screen_name(screen));
	else
		json_write_int(out, screen);
	json_key(out, "turn");
	json_write_int(out, (int32_t)GAME_U32(PARTY_AGE));
	if (playing) {
		char text[256];

		game_date(text, sizeof(text));
		json_key(out, "date");
		json_write_string(out, text);
		area_name(text, sizeof(text));
		json_key(out, "area");
		json_write_string(out, text);
	}
	if (mode == MODE_TOWN || mode == MODE_COMBAT) {
		json_key(out, "town");
		json_write_int(out, GAME_I16(TOWN_NUMBER));
		if (GAME_U32(TOWN_STRINGS)) {
			json_key(out, "town_name");
			write_game_text(out, (const char *)(uintptr_t)GAME_U32(TOWN_STRINGS), 256);
		}
	}
	json_key(out, "position");
	write_position(out, x, y);
	if (mode == MODE_OUTDOORS || mode == MODE_TOWN)
		write_transport(out);
	if (playing)
		write_light(out, mode);
	json_key(out, "gold");
	json_write_int(out, GAME_I16(GOLD));
	json_key(out, "reputation");
	json_write_int(out, GAME_I16(REPUTATION));
	if (playing)
		write_reputation_and_quest_count(out);
	if (mode == MODE_COMBAT) {
		int slot;

		json_key(out, "acting");
		json_write_int(out, GAME_I16(COMBAT_ACTIVE));
		/* Who still acts this round after the current creature; the order is only built once a round starts. */
		json_key(out, "turn_order");
		json_array_begin(out);
		for (slot = GAME_I16(TURN_NEXT); GAME_I16(COMBAT_ACTIVE) >= 0 && slot >= 0 && slot < CREATURE_COUNT; slot++) {
			int index = GAME_I16(TURN_ORDER + 2 * slot);

			if (index < 0 || index >= CREATURE_COUNT)
				break;
			if (index != GAME_I16(COMBAT_ACTIVE) && field16(creature(index), CREATURE_STATUS) == 1 &&
				field16(creature(index), CREATURE_ACTION_POINTS) > 0 && (index < PARTY_SIZE || creature_visible(index)))
				json_write_int(out, index);
		}
		json_array_end(out);
	}
	json_key(out, "save_file");
	write_save_path(out);

	json_key(out, "party");
	json_array_begin(out);
	for (i = 0; i < PARTY_SIZE; i++)
		if (field16(creature(i), CREATURE_STATUS))
			write_party_member(out, i);
	json_array_end(out);

	if (mode == MODE_TOWN || mode == MODE_COMBAT) {
		json_key(out, "creatures");
		json_array_begin(out);
		for (i = FIRST_TOWN_CREATURE; i < CREATURE_COUNT; i++) {
			const uint8_t *record = creature(i);
			int dx, dy;

			if (field16(record, CREATURE_STATUS) != 1)
				continue;
			dx = record[CREATURE_POSITION] - x;
			dy = record[CREATURE_POSITION + 1] - y;
			/* Enemies are listed wherever they are, including those in the dark that can go for the party. */
			if (!is_enemy(i) && (dx < -reach || dx > reach || dy < -reach || dy > reach || !creature_visible(i)))
				continue;
			write_creature(out, i);
		}
		json_array_end(out);
	}
	if (mode == MODE_OUTDOORS) {
		json_key(out, "groups");
		write_outdoor_groups(out);
	}
	if (screen == SCREEN_SHOP) {
		json_key(out, "shop");
		write_shop(out, 0);
	}
	if (screen == SCREEN_TALK) {
		json_key(out, "conversation");
		write_conversation(out);
	}
	if (targeting()) {
		json_key(out, "targets");
		write_targets(out);
	}
	if (screen == SCREEN_GET_ITEMS) {
		json_key(out, "get_items");
		write_get_items(out);
	}
	if (screen == SCREEN_MAGE_SPELLS || screen == SCREEN_PRIEST_SPELLS) {
		json_key(out, "spells");
		write_spell_menu(out, GAME_I16(ACTIVE_PC), screen == SCREEN_PRIEST_SPELLS);
	}
	if (screen == SCREEN_ABILITIES) {
		json_key(out, "abilities");
		write_abilities(out, GAME_I16(ACTIVE_PC));
	}
	if (screen == SCREEN_POTIONS) {
		json_key(out, "recipes");
		write_recipes(out, GAME_I16(ACTIVE_PC));
	}
	json_key(out, "dialog");
	write_dialog(out);
	{
		int lines = json_int(request, json_get(request, 0, "log_lines"), 12);

		json_key(out, "log");
		write_log_tail(out, lines < 0 ? 0 : lines > LOG_LINE_COUNT - 1 ? LOG_LINE_COUNT - 1 : (unsigned)lines);
	}
}
