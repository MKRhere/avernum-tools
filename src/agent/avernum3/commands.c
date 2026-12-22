/*
 * Commands built from the game's keys: answering dialogs and conversations,
 * looking, talking, attacking, firing, casting, making potions and getting
 * items. Each step presses one key and reads what the game asks next, so
 * targets are chosen by the letters the game puts on them rather than by
 * screen positions.
 */
#include <stdio.h>

#include "avernum3.h"
#include "game.h"

#define MAX_TARGETS 8

/* The screen rectangle of a map position, relative to the view; the game clicks at (left + 0x17, top + 0x18). */
#define tile_rect GAME_FUNCTION(0x431640, void, RECT *, uint32_t)
/* Converts a point in the view to the main window, returning x in EAX and y in EDX. */
#define view_to_window GAME_FUNCTION(0x4A64E0, uint64_t, int, int)
/* The game's click handler: a main window point, wParam, lParam (-1 for a click made from a key), 0, 0. */
#define game_click GAME_FUNCTION(0x491680, void, int, int, int, int, int, int)

static void call_click(void *argument)
{
	uint32_t point = (uint32_t)(uintptr_t)argument;

	game_click((int)(point & 0xFFFF), (int)(point >> 16), 0, -1, 0, 0);
}

/*
 * Clicks a target's tile the way the game's letter keys do (0x4959E0), for
 * targets beyond the 26 that have letters. Returns 0 if it is outside the view.
 */
static int click_target(int x, int y)
{
	RECT rect, view;
	uint64_t point;
	int left, top;

	tile_rect(&rect, (uint32_t)x | (uint32_t)y << 8);
	memcpy(&view, (const void *)(uintptr_t)TERRAIN_VIEW, sizeof(view));
	left = rect.left + 0x17;
	top = rect.top + 0x18;
	if (left < view.left || left >= view.right || top < view.top || top >= view.bottom)
		return 0;
	point = view_to_window(left, top);
	input_call(call_click, (void *)(uintptr_t)(((uint32_t)point & 0xFFFF) | ((uint32_t)(point >> 32) & 0xFFFF) << 16));
	return 1;
}

static struct {
	/* Target position for look, talk and fire. */
	int x, y;
	/* cast */
	int priest;
	int spell;
	int caster;
	int targets[MAX_TARGETS];
	int target_count;
	int target_pc;
	/* get_items: names to take, or all. */
	int all;
	char names[8][64];
	unsigned char exact[8];
	int name_count;
	/* choose */
	int number;
	char label[128];
} request;

static int contains(const char *text, const char *part)
{
	size_t length = strlen(part), i;

	for (i = 0; text[i]; i++)
		if (_strnicmp(text + i, part, length) == 0)
			return 1;
	return length == 0;
}

/* Reads "creature" (a creature id) or "position" ([x, y]) into request.x, request.y. */
static int read_target(struct action *action)
{
	int position = json_get(action->request, 0, "position");
	int index = request_int(action, "creature", -1);

	if (index >= FIRST_TOWN_CREATURE && index < CREATURE_COUNT && GAME_I16((uintptr_t)creature(index) + CREATURE_STATUS) == 1) {
		request.x = creature(index)[CREATURE_POSITION];
		request.y = creature(index)[CREATURE_POSITION + 1];
		return 1;
	}
	if (json_type_of(action->request, position) == JSON_ARRAY && action->request->tokens[position].size == 2) {
		int offset_x, offset_y;

		/* Outdoors the game targets window positions, and the state reports world positions. */
		map_offset(&offset_x, &offset_y);
		request.x = json_int(action->request, json_element(action->request, position, 0), -1) - offset_x;
		request.y = json_int(action->request, json_element(action->request, position, 1), -1) - offset_y;
		if (request.x >= 0 && request.y >= 0)
			return 1;
	}
	if (index >= 0) {
		char message[128];

		snprintf(message, sizeof(message), "there is no creature %d here; give a creature id from the state, or a position [x, y]",
			index);
		fail(action, message);
	} else {
		fail(action, "give a creature id from the state, or a position [x, y]");
	}
	return 0;
}

static int ready_for_command(struct action *action)
{
	int mode = GAME_I16(MODE);

	if (mode != MODE_OUTDOORS && mode != MODE_TOWN && mode != MODE_COMBAT) {
		fail(action, "no game is in progress");
		return 0;
	}
	if (top_dialog() >= 0) {
		fail(action, "a dialog is open; answer it with choose first");
		return 0;
	}
	if (GAME_I16(SCREEN) != SCREEN_NORMAL) {
		fail(action, "another screen is open; close it with escape first");
		return 0;
	}
	return 1;
}

/* look, talk and fire: press the command key, then the letter the game put on the target. */

/* values[2] after the target was looked up: why the command was left. */
#define NOT_OFFERED 1
#define REFUSED 2
#define DESCRIBE 3

/* The game's description of a location for Look, written to the log (0x4A4DF0): what stands and lies there, and the terrain. */
#define describe_location GAME_FUNCTION(0x4A4DF0, void, uint32_t)

static enum step_result target_step(struct action *action)
{
	int expected = action->values[0];
	int letter;
	char key[2];

	switch (action->stage++) {
	case 0:
		key[0] = (char)action->values[1];
		key[1] = '\0';
		queue_key_name(key);
		return STEP_WAIT;
	case 1:
		if (GAME_I16(SCREEN) != expected) {
			json_key(action->out, "note");
			json_write_string(action->out, "the game didn't offer any targets");
			break;
		}
		letter = target_letter(request.x, request.y);
		if (!letter && target_index(request.x, request.y) >= 0 && click_target(request.x, request.y))
			return STEP_WAIT;
		/* A tile that Look doesn't offer but the view draws gets the game's description of it all the same. */
		if (!letter && expected == SCREEN_LOOK && tile_in_view(request.x, request.y)) {
			action->values[2] = DESCRIBE;
			queue_key_name("escape");
			return STEP_WAIT;
		}
		if (!letter) {
			action->values[2] = NOT_OFFERED;
			json_key(action->out, "offered");
			write_targets(action->out);
			queue_key_name("escape");
			return STEP_WAIT;
		}
		key[0] = (char)letter;
		key[1] = '\0';
		queue_key_name(key);
		return STEP_WAIT;
	case 2:
		/* Still asking for a target: the game refused this one, for example for want of ammunition. */
		if (!action->values[2] && GAME_I16(SCREEN) == expected && top_dialog() < 0) {
			action->values[2] = REFUSED;
			queue_key_name("escape");
			return STEP_WAIT;
		}
		if (action->values[2] == DESCRIBE && GAME_I16(SCREEN) == SCREEN_NORMAL) {
			int town = town_entrance(request.x, request.y);

			describe_location((uint32_t)request.x | (uint32_t)request.y << 8);
			json_key(action->out, "described");
			json_write_bool(action->out, 1);
			/* The game's description names only the terrain, so an entrance is told as map tells it. */
			if (town >= 0) {
				char name[GAME_TEXT_SIZE(64)];

				json_key(action->out, "town_entrance");
				json_write_bool(action->out, 1);
				json_key(action->out, "town");
				json_write_int(action->out, town);
				if (town_name(town, name, sizeof(name))) {
					json_key(action->out, "town_name");
					json_write_string(action->out, name);
				}
			}
		}
		/* fall through */
	default:
		if (action->values[2] == NOT_OFFERED)
			fail(action, "that isn't one of the targets the game offered, and the view doesn't draw that tile now; the "
				"game only takes the targets it offers, on tiles within 8 that the party can see into");
		else if (action->values[2] == REFUSED)
			fail(action, "the game didn't take the target: it may be out of range or out of sight, or, for a missile, "
				"there may be no ammunition. The log gives the game's reason when it shows one; \"Action canceled.\" is the agent leaving targeting");
		break;
	}
	write_outcome(action);
	return STEP_DONE;
}

static int target_begin(struct action *action, int command, int screen)
{
	if (!ready_for_command(action) || !read_target(action))
		return 0;
	action->values[0] = screen;
	action->values[1] = command;
	action->step = target_step;
	return 1;
}

/* choose: a dialog button or a conversation option. */

static enum step_result choose_step(struct action *action)
{
	if (action->stage++ == 0)
		return STEP_WAIT;
	write_outcome(action);
	return STEP_DONE;
}

static int choose_dialog(struct action *action, int slot)
{
	int item = -1, number;

	if (request.number > 0) {
		item = dialog_button(slot, request.number);
	} else if (request.label[0]) {
		/* Button numbers are small; the label is matched against each button's text. */
		for (number = 1; number < 100 && item < 0; number++) {
			int candidate = dialog_button(slot, number);
			struct buffer label = {0};
			struct json_writer writer;

			if (candidate < 0)
				continue;
			json_writer_init(&writer, &label);
			json_array_begin(&writer);
			/* The label as the state shows it. */
			write_dialog_button_label(&writer, candidate);
			json_array_end(&writer);
			if (contains(label.data, request.label))
				item = candidate;
			buffer_free(&label);
		}
	}
	if (item < 0) {
		fail(action, "the dialog has no such button");
		return 0;
	}
	/* With a text box open, a letter would be typed into the box, so such buttons are clicked. */
	if (dialog_item_key(item) && key_name(dialog_item_key(item)) &&
		(!dialog_text_field(slot) || dialog_item_key(item) < ' ' || dialog_item_key(item) >= 127)) {
		queue_key_name(key_name(dialog_item_key(item)));
	} else {
		RECT rect = dialog_item_rect(item);

		input_click(dialog_window(slot), (rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2, 0);
	}
	action->step = choose_step;
	return 1;
}

static int choose_option(struct action *action)
{
	int option = request.number;
	char text[GAME_TEXT_SIZE(TALK_OPTION_TEXT_SIZE)], key[2];
	int i;

	if (option <= 0 && request.label[0]) {
		for (i = 0; i < 8 && option <= 0; i++)
			if (talk_option(i, text, sizeof(text)) && contains(text, request.label))
				option = i + 1;
	}
	if (option < 1 || option > 8 || !talk_option(option - 1, text, sizeof(text))) {
		fail(action, "the conversation has no such option");
		return 0;
	}
	key[0] = (char)('0' + option);
	key[1] = '\0';
	queue_key_name(key);
	action->step = choose_step;
	return 1;
}

/* Fills the open dialog's text box and presses Enter, which the box turns into the dialog's OK. */
static int answer_text_field(struct action *action, int slot)
{
	char text[256];
	wchar_t wide[256];
	HWND edit = slot >= 0 ? dialog_text_field(slot) : NULL;

	if (!edit) {
		fail(action, "no dialog with a text box is open");
		return 0;
	}
	json_string(action->request, json_get(action->request, 0, "text"), text, sizeof(text));
	text_to_wide(text, wide, sizeof(wide) / sizeof(wide[0]));
	SetWindowTextW(edit, wide);
	queue_key_name("enter");
	action->step = choose_step;
	return 1;
}

static int choose_begin(struct action *action)
{
	int slot = top_dialog();

	if (json_type_of(action->request, json_get(action->request, 0, "text")) == JSON_STRING)
		return answer_text_field(action, slot);
	request.number = request_int(action, "option", 0);
	request.label[0] = '\0';
	json_string(action->request, json_get(action->request, 0, "label"), request.label, sizeof(request.label));
	if (request.number <= 0 && !request.label[0]) {
		fail(action, "give option (the number), label (part of the text), or text for a dialog's text box");
		return 0;
	}
	if (slot >= 0)
		return choose_dialog(action, slot);
	if (GAME_I16(SCREEN) == SCREEN_TALK)
		return choose_option(action);
	fail(action, "no dialog or conversation is open");
	return 0;
}

/* cast */

static enum step_result cast_step(struct action *action)
{
	int screen = GAME_I16(SCREEN);
	char key[2] = {0, 0};
	int i;

	switch (action->stage++) {
	case 0:
		if (request.caster >= 0 && GAME_I16(MODE) != MODE_COMBAT && request.caster != GAME_I16(ACTIVE_PC)) {
			key[0] = (char)('1' + request.caster);
			queue_key_name(key);
			return STEP_WAIT;
		}
		/* Already the active party member. */
		return cast_step(action);
	case 1:
		queue_key_name(request.priest ? "p" : "m");
		return STEP_WAIT;
	case 2:
		if (screen != (request.priest ? SCREEN_PRIEST_SPELLS : SCREEN_MAGE_SPELLS)) {
			fail(action, "the spell list didn't open (see the log)");
			break;
		}
		if (!can_cast_now(GAME_I16(ACTIVE_PC), request.priest, request.spell)) {
			queue_key_name("escape");
			action->values[0] = 1;
			action->stage = 10;
			return STEP_WAIT;
		}
		/* The caster's spell points tell afterwards whether the spell went off. */
		action->values[1] = GAME_I16(ACTIVE_PC);
		memcpy(&action->values[2], creature(action->values[1]) + CREATURE_SP, sizeof(int16_t));
		action->values[2] = (int16_t)action->values[2];
		action->values[3] = 1;
		key[0] = (char)('a' + request.spell);
		queue_key_name(key);
		return STEP_WAIT;
	case 3:
		if (screen == SCREEN_CHOOSE_PC) {
			if (request.target_pc < 0) {
				queue_key_name("escape");
				action->values[0] = 2;
				action->stage = 10;
				return STEP_WAIT;
			}
			key[0] = (char)('1' + request.target_pc);
			queue_key_name(key);
			return STEP_WAIT;
		}
		if (screen == SCREEN_SPELL_TARGET) {
			int queued = 0, skipped = 0;

			for (i = 0; i < request.target_count; i++) {
				const uint8_t *record = creature(request.targets[i]);
				int letter = target_letter(record[CREATURE_POSITION], record[CREATURE_POSITION + 1]);

				if (letter) {
					key[0] = (char)letter;
					queue_key_name(key);
					queued++;
					continue;
				}
				/* The game only offers targets in range and in sight; the others are listed in the result. */
				if (!skipped++) {
					json_key(action->out, "not_targetable");
					json_array_begin(action->out);
				}
				json_write_int(action->out, request.targets[i]);
			}
			if (skipped)
				json_array_end(action->out);
			if (!queued) {
				queue_key_name("escape");
				action->values[0] = 3;
				action->stage = 10;
				return STEP_WAIT;
			}
			return STEP_WAIT;
		}
		/* The spell went off without a target, or the game refused it. */
		break;
	case 4:
		/* Casts with the targets chosen so far, if the spell allows more. */
		if (screen == SCREEN_SPELL_TARGET) {
			queue_key_name("space");
			return STEP_WAIT;
		}
		break;
	case 10:
		if (action->values[0] == 1)
			fail(action, "that party member can't cast this spell now: unknown, not enough spell points or skill, or not here");
		else if (action->values[0] == 2)
			fail(action, "the spell needs a party member as its target: give target_pc");
		else
			fail(action, "none of the targets can be targeted: out of range or out of sight");
		break;
	default:
		break;
	}
	if (action->values[3] && GAME_I16(SCREEN) == SCREEN_NORMAL && top_dialog() < 0) {
		int16_t points;

		memcpy(&points, creature(action->values[1]) + CREATURE_SP, sizeof(points));
		if (points == action->values[2])
			fail(action, "the spell wasn't cast; the log says why");
	}
	write_outcome(action);
	return STEP_DONE;
}

static int cast_begin(struct action *action)
{
	char kind[16] = "", name[128] = "";
	int token = json_get(action->request, 0, "spell"), list, i;

	if (!ready_for_command(action))
		return 0;
	json_string(action->request, json_get(action->request, 0, "kind"), kind, sizeof(kind));
	if (strcmp(kind, "mage") != 0 && strcmp(kind, "priest") != 0) {
		fail(action, "kind must be mage or priest");
		return 0;
	}
	request.priest = strcmp(kind, "priest") == 0;
	if (json_string(action->request, token, name, sizeof(name)) >= 0)
		request.spell = spell_number(request.priest, name);
	else
		request.spell = json_int(action->request, token, -1);
	if (request.spell < 0 || request.spell >= 20) {
		fail(action, "spell must be the name of a spell, as the state lists them");
		return 0;
	}
	if (GAME_I16(MODE) != MODE_COMBAT && buff_spell(request.priest, request.spell)) {
		spell_name(request.priest, request.spell, name, sizeof(name));
		snprintf(action->text, sizeof(action->text), "%s is a buff, which wears off as time passes, so the agent casts it "
			"only in combat", name);
		fail(action, action->text);
		return 0;
	}
	request.caster = request_int(action, "caster", -1);
	if (request.caster >= 0 && !check_pc(action, request.caster))
		return 0;
	request.target_pc = request_int(action, "target_pc", -1);
	request.target_count = 0;
	list = json_get(action->request, 0, "targets");
	if (json_type_of(action->request, list) == JSON_ARRAY) {
		for (i = 0; i < action->request->tokens[list].size && request.target_count < MAX_TARGETS; i++) {
			int index = json_int(action->request, json_element(action->request, list, i), -1);

			if (index < FIRST_TOWN_CREATURE || index >= CREATURE_COUNT) {
				fail(action, "targets must be creature ids from the state");
				return 0;
			}
			request.targets[request.target_count++] = index;
		}
	}
	action->step = cast_step;
	return 1;
}

/* Whether the game wrote a line with this text since start, a position in its ring of lines. */
static int logged_since(unsigned start, const char *text)
{
	unsigned count = (log_position() + LOG_LINE_COUNT - start) % LOG_LINE_COUNT, i;

	for (i = 0; i < count; i++) {
		char line[GAME_TEXT_SIZE(LOG_TEXT_SIZE)];

		log_line(start + i, line, sizeof(line));
		if (strstr(line, text))
			return 1;
	}
	return 0;
}

/* brew: values: 0 who makes the potion, 1 the recipe, 2 the log position before the recipe's key. */

static enum step_result brew_list_step(struct action *action)
{
	json_key(action->out, "pc");
	json_write_int(action->out, action->values[0]);
	json_key(action->out, "potions");
	write_potions(action->out, action->values[0], action->values[1]);
	return STEP_DONE;
}

static enum step_result brew_step(struct action *action)
{
	int pc = action->values[0], recipe = action->values[1], screen = GAME_I16(SCREEN), made;
	char key[2] = {0, 0}, name[128];

	switch (action->stage++) {
	case 0:
		if (pc != GAME_I16(ACTIVE_PC)) {
			key[0] = (char)('1' + pc);
			queue_key_name(key);
			return STEP_WAIT;
		}
		/* Already the active party member. */
		return brew_step(action);
	case 1:
		queue_key_name("u");
		return STEP_WAIT;
	case 2:
		if (screen != SCREEN_ABILITIES)
			break;
		/* The first ability: Make a Potion. */
		queue_key_name("a");
		return STEP_WAIT;
	case 3:
		if (screen != SCREEN_POTIONS)
			break;
		action->values[2] = (int)log_position();
		key[0] = (char)('a' + recipe);
		queue_key_name(key);
		return STEP_WAIT;
	case 4:
		made = logged_since((unsigned)action->values[2], "Making Potion: Successful") ||
			logged_since((unsigned)action->values[2], "Potion placed on floor");
		if (!made && !logged_since((unsigned)action->values[2], "Making Potion: Failed"))
			break;
		recipe_name(recipe, name, sizeof(name));
		json_key(action->out, "potion");
		json_write_string(action->out, name);
		json_key(action->out, "pc");
		json_write_int(action->out, pc);
		json_key(action->out, "made");
		json_write_bool(action->out, made);
		write_outcome(action);
		return STEP_DONE;
	default:
		fail(action, "the game didn't make the potion; the log says why");
		write_outcome(action);
		return STEP_DONE;
	}
	/* The game refused a key: leave the list it opened, if any. */
	action->stage = 10;
	if (screen != SCREEN_ABILITIES && screen != SCREEN_POTIONS)
		return brew_step(action);
	queue_key_name("escape");
	return STEP_WAIT;
}

static int brew_begin(struct action *action)
{
	int pc = request_int(action, "pc", -1), mode = GAME_I16(MODE), recipe;
	char name[128] = "";

	if (mode != MODE_OUTDOORS && mode != MODE_TOWN && mode != MODE_COMBAT) {
		fail(action, "no game is in progress");
		return 0;
	}
	if (json_get(action->request, 0, "pc") < 0)
		pc = best_potion_maker();
	if (!check_pc(action, pc))
		return 0;
	action->values[0] = pc;
	if (json_get(action->request, 0, "potion") < 0) {
		action->values[1] = json_bool(action->request, json_get(action->request, 0, "include_unknown"), 0);
		action->step = brew_list_step;
		return 1;
	}
	if (!ready_for_command(action))
		return 0;
	if (mode == MODE_COMBAT) {
		fail(action, "potions can only be made outside combat");
		return 0;
	}
	json_string(action->request, json_get(action->request, 0, "potion"), name, sizeof(name));
	recipe = recipe_number(name);
	if (recipe < 0) {
		fail(action, "potion must be the name of a potion, as brew lists them");
		return 0;
	}
	if (recipe_refused(pc, recipe, action->text, sizeof(action->text))) {
		fail(action, action->text);
		return 0;
	}
	action->values[1] = recipe;
	action->step = brew_step;
	return 1;
}

/* get_items */

/* Whether an item in the get items list, on any page of the window, has exactly this name. */
static int list_has_exact(const char *wanted_name)
{
	int entry;

	for (entry = 0; entry < GROUND_ITEM_COUNT; entry++) {
		int index = GAME_I16(GET_ITEMS_LIST + 2 * entry);
		struct game_item item;
		char name[GAME_TEXT_SIZE(ITEM_TYPE_NAME_SIZE)];

		if (index < 0 || index >= GROUND_ITEM_COUNT || GAME_I16(GROUND_ITEMS + index * ITEM_SIZE) <= 0)
			continue;
		item = load_item((const void *)(uintptr_t)(GROUND_ITEMS + index * ITEM_SIZE));
		item_name(&item, name, sizeof(name));
		if (_stricmp(name, wanted_name) == 0)
			return 1;
	}
	return 0;
}

/*
 * A requested name takes items with exactly that name if there were any when
 * the window opened, otherwise items whose name contains it. Deciding once
 * keeps "Leather Armor" from taking "Poor Leather Armor" after the exact one
 * is picked up.
 */
static int wanted(const struct game_item *item)
{
	char name[GAME_TEXT_SIZE(ITEM_TYPE_NAME_SIZE)];
	int i;

	if (request.all)
		return 1;
	item_name(item, name, sizeof(name));
	for (i = 0; i < request.name_count; i++) {
		if (request.exact[i] ? _stricmp(name, request.names[i]) == 0 : contains(name, request.names[i]))
			return 1;
	}
	return 0;
}

/* Floor items tried once already, which the game didn't hand over (too heavy, no room). */
static unsigned char tried[GROUND_ITEM_COUNT];

/*
 * Whether the game wrote since start that the pack is full, after which it
 * refuses every other item too: "Character has too many items.", which
 * ddraw.dll writes with the member's name, as "Garrick has too many items.".
 */
static int pack_full_since(unsigned start)
{
	return logged_since(start, " has too many items.");
}

/*
 * values: 0 steal, 1 the window was closed, 2 the exact names were decided, 3
 * preview, 4 the log position before the last item's key plus 1, 5 the pack is
 * full. Each step takes one item, on whichever page of the window it is: the
 * step scrolls the window there as its arrows would, then presses the item's
 * key.
 */
static enum step_result get_items_step(struct action *action)
{
	int entry;

	if (action->stage++ == 0) {
		memset(tried, 0, sizeof(tried));
		queue_key_name("g");
		return STEP_WAIT;
	}
	if (GAME_I16(SCREEN) == SCREEN_GET_ITEMS && top_dialog() < 0 && action->stage < GROUND_ITEM_COUNT + 10) {
		if (!action->values[2]) {
			int i;

			action->values[2] = 1;
			for (i = 0; i < request.name_count; i++)
				request.exact[i] = (unsigned char)list_has_exact(request.names[i]);
		}
		if (action->values[4] && pack_full_since((unsigned)action->values[4] - 1))
			action->values[5] = 1;
		for (entry = 0; entry < GROUND_ITEM_COUNT && !action->values[3] && !action->values[5]; entry++) {
			int index = get_items_entry(entry);
			int scroll = entry / GET_ITEMS_SCROLL_STEP;
			struct game_item item;
			char key[2];

			if (index < 0 || tried[index])
				continue;
			item = load_item((const void *)(uintptr_t)(GROUND_ITEMS + index * ITEM_SIZE));
			/* Taking something that isn't yours asks first; the agent leaves that to an explicit request. */
			if ((item.flags & ITEM_NOT_YOURS) && !action->values[0])
				continue;
			if (!wanted(&item))
				continue;
			tried[index] = 1;
			if (scroll > GET_ITEMS_SCROLL_MAX)
				scroll = GET_ITEMS_SCROLL_MAX;
			/* Past the last page the window can show; left behind. */
			if (entry - scroll * GET_ITEMS_SCROLL_STEP >= GET_ITEMS_CELLS)
				continue;
			if (GAME_I16(GET_ITEMS_SCROLL) != scroll) {
				GAME_I16(GET_ITEMS_SCROLL) = (int16_t)scroll;
				draw_terrain();
			}
			key[0] = (char)('a' + entry - scroll * GET_ITEMS_SCROLL_STEP);
			key[1] = '\0';
			action->values[4] = (int)log_position() + 1;
			queue_key_name(key);
			return STEP_WAIT;
		}
		/* Nothing left that was asked for, or no room for it: close the window. */
		if (!action->values[1]) {
			action->values[1] = 1;
			if (action->values[5]) {
				json_key(action->out, "stopped");
				json_write_string(action->out, "pack full");
			}
			json_key(action->out, action->values[3] ? "items" : "left_behind");
			write_get_items(action->out);
			queue_key_name("escape");
			return STEP_WAIT;
		}
	}
	write_outcome(action);
	return STEP_DONE;
}

static int get_items_begin(struct action *action)
{
	int list = json_get(action->request, 0, "names"), i;

	/* An open get items window is used as it is. */
	if (GAME_I16(SCREEN) == SCREEN_GET_ITEMS && top_dialog() < 0) {
		memset(tried, 0, sizeof(tried));
		action->stage = 1;
	} else if (!ready_for_command(action)) {
		return 0;
	}
	request.all = json_type_of(action->request, list) != JSON_ARRAY;
	request.name_count = 0;
	if (!request.all) {
		for (i = 0; i < action->request->tokens[list].size && request.name_count < 8; i++)
			if (json_string(action->request, json_element(action->request, list, i), request.names[request.name_count],
				sizeof(request.names[0])) > 0)
				request.name_count++;
	}
	action->values[0] = json_bool(action->request, json_get(action->request, 0, "steal"), 0);
	action->values[3] = json_bool(action->request, json_get(action->request, 0, "preview"), 0);
	action->step = get_items_step;
	return 1;
}

/* attack: in Avernum 3 a character attacks by moving into the creature. */

UINT direction_key(int dx, int dy)
{
	static const UINT keys[3][3] = {
		/* dy = -1, 0, +1 for dx = -1 */
		{VK_NUMPAD8, VK_LEFT, VK_NUMPAD4},
		/* dx = 0 */
		{VK_UP, 0, VK_DOWN},
		/* dx = +1 */
		{VK_NUMPAD6, VK_RIGHT, VK_NUMPAD2},
	};

	return keys[dx + 1][dy + 1];
}

static enum step_result attack_step(struct action *action)
{
	if (action->stage++ == 0) {
		input_key(direction_key(action->values[0], action->values[1]), 0);
		return STEP_WAIT;
	}
	write_outcome(action);
	return STEP_DONE;
}

static int attack_begin(struct action *action)
{
	int index = request_int(action, "creature", -1);
	int mode = GAME_I16(MODE);
	const uint8_t *record;
	int x, y, dx, dy;
	int16_t attitude;

	if (mode != MODE_COMBAT && mode != MODE_TOWN) {
		fail(action, "attacking needs combat, or town mode where the leader attacks");
		return 0;
	}
	if (top_dialog() >= 0 || GAME_I16(SCREEN) != SCREEN_NORMAL) {
		fail(action, "a dialog or screen is open; answer or close it first");
		return 0;
	}
	if (mode == MODE_COMBAT && (GAME_I16(COMBAT_ACTIVE) < 0 || GAME_I16(COMBAT_ACTIVE) >= PARTY_SIZE)) {
		fail(action, "it isn't a party member's turn");
		return 0;
	}
	if (index < FIRST_TOWN_CREATURE || index >= CREATURE_COUNT || !creature_visible(index)) {
		fail(action, "creature must be the id of a creature the party can see");
		return 0;
	}
	record = creature(index);
	memcpy(&attitude, record + CREATURE_ATTITUDE, sizeof(attitude));
	if (attitude < ATTITUDE_HOSTILE && !json_bool(action->request, json_get(action->request, 0, "force"), 0)) {
		fail(action, "that creature isn't hostile; attacking it may turn others against the party (pass force to do it anyway)");
		return 0;
	}
	party_position(&x, &y);
	dx = record[CREATURE_POSITION] - x;
	dy = record[CREATURE_POSITION + 1] - y;
	if (dx < -1 || dx > 1 || dy < -1 || dy > 1 || (!dx && !dy)) {
		snprintf(action->text, sizeof(action->text),
			"the creature is at [%d, %d], not next to the attacker at [%d, %d]; move closer, or use fire or cast",
			record[CREATURE_POSITION], record[CREATURE_POSITION + 1], x, y);
		fail(action, action->text);
		return 0;
	}
	action->values[0] = dx;
	action->values[1] = dy;
	action->step = attack_step;
	return 1;
}

int command_begin(struct action *action, const char *op)
{
	if (strcmp(op, "attack") == 0)
		return attack_begin(action);
	if (strcmp(op, "choose") == 0)
		return choose_begin(action);
	if (strcmp(op, "look") == 0)
		return target_begin(action, 'l', SCREEN_LOOK);
	if (strcmp(op, "talk") == 0) {
		if (GAME_I16(MODE) != MODE_TOWN) {
			fail(action, "talking is only possible in town mode");
			return 0;
		}
		return target_begin(action, 't', SCREEN_TALK_TARGET);
	}
	if (strcmp(op, "fire") == 0) {
		if (GAME_I16(MODE) != MODE_COMBAT) {
			fail(action, "firing missiles is only possible in combat; start combat with press f");
			return 0;
		}
		return target_begin(action, 'f', SCREEN_FIRE_TARGET);
	}
	if (strcmp(op, "cast") == 0)
		return cast_begin(action);
	if (strcmp(op, "brew") == 0)
		return brew_begin(action);
	return get_items_begin(action);
}
