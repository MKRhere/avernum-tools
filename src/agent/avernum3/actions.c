/* The requests the agent understands. Each runs on the game's thread. */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "avernum3.h"
#include "game.h"

#define MAX_KEYS 64

static int request_member(struct action *action, const char *key)
{
	return json_get(action->request, 0, key);
}

void write_outcome(struct action *action)
{
	int screen = GAME_I16(SCREEN);

	/* Every combat result lists the enemies; move and goto add them outside combat. */
	if (GAME_I16(MODE) == MODE_COMBAT)
		write_enemies(action->out);
	write_summary(action->out);
	/*
	 * The summary leaves the normal screen out, so a result that closed a
	 * screen or dialog says so: sessions pressed Escape to close a screen that
	 * the call had already closed, which opens the file menu.
	 */
	if (screen == SCREEN_NORMAL && top_dialog() < 0 && action_began_with_screen()) {
		json_key(action->out, "screen");
		json_write_string(action->out, "normal");
	}
	json_key(action->out, "log");
	write_log_since(action->out, action->log_start);
	if (top_dialog() >= 0) {
		json_key(action->out, "dialog");
		write_dialog(action->out);
	} else if (screen == SCREEN_TALK) {
		json_key(action->out, "conversation");
		write_conversation(action->out);
	} else if (targeting()) {
		json_key(action->out, "targets");
		write_targets(action->out);
	} else if (screen == SCREEN_GET_ITEMS) {
		json_key(action->out, "get_items");
		write_get_items(action->out);
	} else if (screen == SCREEN_MAGE_SPELLS || screen == SCREEN_PRIEST_SPELLS) {
		json_key(action->out, "spells");
		write_spell_menu(action->out, GAME_I16(ACTIVE_PC), screen == SCREEN_PRIEST_SPELLS);
	} else if (screen == SCREEN_ABILITIES) {
		json_key(action->out, "abilities");
		write_abilities(action->out, GAME_I16(ACTIVE_PC));
	} else if (screen == SCREEN_POTIONS) {
		json_key(action->out, "recipes");
		write_recipes(action->out, GAME_I16(ACTIVE_PC));
	}
}

/* state */

static enum step_result state_step(struct action *action)
{
	write_state(action->out, action->request);
	return STEP_DONE;
}

static enum step_result inventory_step(struct action *action)
{
	write_inventory(action->out, action->values[0]);
	return STEP_DONE;
}

static enum step_result quests_step(struct action *action)
{
	write_quests(action->out);
	return STEP_DONE;
}

static enum step_result spells_step(struct action *action)
{
	json_key(action->out, "pc");
	json_write_int(action->out, action->values[0]);
	json_key(action->out, "spells");
	write_spell_list(action->out, action->values[0], action->values[1], action->values[2]);
	return STEP_DONE;
}

static enum step_result skills_step(struct action *action)
{
	json_key(action->out, "pc");
	json_write_int(action->out, action->values[0]);
	write_skill_list(action->out, action->values[0]);
	return STEP_DONE;
}

static enum step_result map_step(struct action *action)
{
	write_map(action->out, action->values[0], action->values[1]);
	return STEP_DONE;
}

/* keys */

static const struct {
	const char *name;
	UINT code;
} key_names[] = {
	{"left", VK_LEFT}, {"right", VK_RIGHT}, {"up", VK_UP}, {"down", VK_DOWN},
	{"escape", VK_ESCAPE}, {"esc", VK_ESCAPE}, {"enter", VK_RETURN}, {"return", VK_RETURN},
	{"tab", VK_TAB}, {"backspace", VK_BACK}, {"delete", VK_DELETE},
	{"home", VK_HOME}, {"end", VK_END}, {"pageup", VK_PRIOR}, {"pagedown", VK_NEXT},
};

int parse_key(const char *text, struct key *key)
{
	size_t i;

	memset(key, 0, sizeof(*key));
	for (;;) {
		if (_strnicmp(text, "ctrl+", 5) == 0) {
			key->modifiers |= INPUT_CONTROL;
			text += 5;
		} else if (_strnicmp(text, "shift+", 6) == 0) {
			key->modifiers |= INPUT_SHIFT;
			text += 6;
		} else {
			break;
		}
	}
	if (_stricmp(text, "space") == 0)
		text = " ";
	if (text[0] && !text[1]) {
		SHORT scan;

		/*
		 * The game reads letters, digits and punctuation from WM_CHAR only.
		 * With Ctrl held, the key goes in as WM_KEYDOWN so that the game's
		 * accelerators and TranslateMessage see the modifier.
		 */
		if (!(key->modifiers & INPUT_CONTROL) && (unsigned char)text[0] >= ' ' && (unsigned char)text[0] < 127) {
			key->code = (unsigned char)text[0];
			key->character = 1;
			return 1;
		}
		scan = VkKeyScanW((WCHAR)(unsigned char)text[0]);
		if (scan == -1)
			return 0;
		key->code = scan & 0xFF;
		if (scan & 0x100)
			key->modifiers |= INPUT_SHIFT;
		return 1;
	}
	for (i = 0; i < sizeof(key_names) / sizeof(key_names[0]); i++) {
		if (_stricmp(text, key_names[i].name) == 0) {
			key->code = key_names[i].code;
			return 1;
		}
	}
	if (_strnicmp(text, "numpad", 6) == 0 && text[6] >= '0' && text[6] <= '9' && !text[7]) {
		key->code = VK_NUMPAD0 + (text[6] - '0');
		return 1;
	}
	if ((text[0] == 'f' || text[0] == 'F') && isdigit((unsigned char)text[1])) {
		int number = atoi(text + 1);

		if (number >= 1 && number <= 12) {
			key->code = VK_F1 + number - 1;
			return 1;
		}
	}
	return 0;
}

void queue_key(const struct key *key)
{
	if (key->character)
		input_char((unsigned char)key->code);
	else
		input_key(key->code, key->modifiers);
}

int queue_key_name(const char *name)
{
	struct key key;

	if (!parse_key(name, &key))
		return 0;
	queue_key(&key);
	return 1;
}

static struct key parsed_keys[MAX_KEYS];

/*
 * Outside combat, whether a key chooses a buff from the open spell list or
 * abilities list, where entry i is under the letter 'a' + i. Writes the
 * refusal into text.
 */
static int chooses_buff(const struct key *key, char *text, int size)
{
	int screen = GAME_I16(SCREEN), index;
	char name[64];

	if (GAME_I16(MODE) == MODE_COMBAT || !key->character || top_dialog() >= 0)
		return 0;
	index = tolower((int)key->code) - 'a';
	if (index < 0 || index >= 26)
		return 0;
	if ((screen == SCREEN_MAGE_SPELLS || screen == SCREEN_PRIEST_SPELLS) && index < 20 &&
		buff_spell(screen == SCREEN_PRIEST_SPELLS, index))
		spell_name(screen == SCREEN_PRIEST_SPELLS, index, name, sizeof(name));
	else if (screen == SCREEN_ABILITIES && buff_ability(index))
		ability_name(index, name, sizeof(name));
	else
		return 0;
	snprintf(text, size, "%s is a buff, which wears off as time passes, so the agent uses it only in combat; the list "
		"is still open", name);
	return 1;
}

/*
 * Whether a key is Escape on the map, where it only opens the file menu: in a
 * game, with no dialog, screen, target, wait loop or item on the cursor for it
 * to close. Sessions pressed it to close a screen that an earlier call had
 * already closed, and save and load make the menu unnecessary.
 */
static int escape_opens_file_menu(const struct key *key)
{
	int mode = GAME_I16(MODE);

	return key->code == VK_ESCAPE && !key->character && !key->modifiers &&
		(mode == MODE_OUTDOORS || mode == MODE_TOWN || mode == MODE_COMBAT) && GAME_I16(SCREEN) == SCREEN_NORMAL &&
		top_dialog() < 0 && !targeting() && GAME_I16(CURSOR_ITEM) <= 0 && at_main_loop();
}

static enum step_result keys_step(struct action *action)
{
	if (action->stage < action->count) {
		const struct key *key = &parsed_keys[action->stage];
		int refused = escape_opens_file_menu(key);

		if (refused)
			snprintf(action->text, sizeof(action->text), "nothing is open for escape to close: on the map it opens the "
				"file menu, which save and load make unnecessary");
		else
			refused = chooses_buff(key, action->text, sizeof(action->text));
		if (refused) {
			fail(action, action->text);
			json_key(action->out, "pressed");
			json_write_int(action->out, action->stage);
			write_outcome(action);
			return STEP_DONE;
		}
		queue_key(&parsed_keys[action->stage++]);
		return STEP_WAIT;
	}
	json_key(action->out, "pressed");
	json_write_int(action->out, action->count);
	write_outcome(action);
	return STEP_DONE;
}

/* The items lying in an outdoor combat's arena, which ending the combat leaves behind for good. */
static int outdoor_loot(void)
{
	int i, count = 0;

	if (GAME_I16(MODE) != MODE_COMBAT || GAME_I16(COMBAT_IN_TOWN))
		return 0;
	for (i = 0; i < GROUND_ITEM_COUNT; i++)
		if (GAME_I16(GROUND_ITEMS + i * ITEM_SIZE) > 0)
			count++;
	return count;
}

/* Whether a key is the game's key for a letter, unless a dialog takes the key instead. */
static int game_key(const struct key *key, char letter)
{
	return (key->code == letter || key->code == letter - 'a' + 'A') && !(key->modifiers & INPUT_CONTROL) &&
		top_dialog() < 0;
}

/* e ends combat. */
static int ends_combat(const struct key *key)
{
	return game_key(key, 'e');
}

/* d defends in combat, which ends the acting member's turn. */
static int defends(const struct key *key)
{
	return GAME_I16(MODE) == MODE_COMBAT && game_key(key, 'd');
}

static int keys_begin(struct action *action)
{
	int list = request_member(action, "keys");
	int skip_loot = json_bool(action->request, request_member(action, "skip_outdoor_loot"), 0);
	int skip_attack = json_bool(action->request, request_member(action, "skip_attack_and_defend"), 0);
	int leaves_loot = 0, defending = 0;
	char attack[320];
	int i;

	if (json_type_of(action->request, list) != JSON_ARRAY) {
		fail(action, "keys must be an array of key names");
		return 0;
	}
	action->count = action->request->tokens[list].size;
	if (action->count > MAX_KEYS) {
		fail(action, "too many keys in one request");
		return 0;
	}
	for (i = 0; i < action->count; i++) {
		char name[32];

		if (json_string(action->request, json_element(action->request, list, i), name, sizeof(name)) < 0 ||
			!parse_key(name, &parsed_keys[i])) {
			snprintf(action->text, sizeof(action->text), "unknown key: %s", name);
			fail(action, action->text);
			return 0;
		}
		if (ends_combat(&parsed_keys[i]) && outdoor_loot() > 0)
			leaves_loot = 1;
		if (defends(&parsed_keys[i]))
			defending = 1;
	}
	/* Defending ends the turn, which wastes it while the acting member could still hit an enemy. */
	defending = defending && attack_instead_of_defending(attack, sizeof(attack));
	if (defending && !skip_attack) {
		fail(action, attack);
		return 0;
	}
	if (skip_attack && !defending) {
		fail(action, "skip_attack_and_defend is only for pressing d in combat while the acting party member could "
			"still attack an adjacent enemy or fire at one in range; leave it out");
		return 0;
	}
	if (leaves_loot && !skip_loot) {
		snprintf(action->text, sizeof(action->text),
			"ending an outdoor combat leaves the %d items on the ground behind for good; pick them up with "
			"get_items first, or pass skip_outdoor_loot: true to leave them", outdoor_loot());
		fail(action, action->text);
		return 0;
	}
	/* Passing the flag every time would make the refusal above useless, so it is only taken when it applies. */
	if (skip_loot && !leaves_loot) {
		fail(action, "skip_outdoor_loot is only for pressing e to end an outdoor combat with items on the ground; "
			"no items would be left behind here, so leave it out");
		return 0;
	}
	action->step = keys_step;
	return 1;
}

/* move */

static const struct {
	const char *name;
	int dx, dy;
	UINT key;
} directions[] = {
	{"n", 0, -1, VK_UP}, {"ne", 1, -1, VK_NUMPAD6}, {"e", 1, 0, VK_RIGHT}, {"se", 1, 1, VK_NUMPAD2},
	{"s", 0, 1, VK_DOWN}, {"sw", -1, 1, VK_NUMPAD4}, {"w", -1, 0, VK_LEFT}, {"nw", -1, -1, VK_NUMPAD8},
};

/*
 * The terrain of both town tiles of a step in a direction, or -1 outdoors and
 * off the map. A door on the edge between them belongs to one of the two, such
 * as the party's own tile when the door is on its west side and the step goes
 * west.
 */
static int step_terrain(int x, int y, int direction)
{
	int ahead_x = x + directions[direction].dx, ahead_y = y + directions[direction].dy;

	if (GAME_I16(MODE) == MODE_OUTDOORS || x < 0 || y < 0 || x >= TOWN_SIZE || y >= TOWN_SIZE ||
		ahead_x < 0 || ahead_y < 0 || ahead_x >= TOWN_SIZE || ahead_y >= TOWN_SIZE)
		return -1;
	return GAME_BYTE(TOWN_TERRAIN + x * TOWN_SIZE + y) << 8 | GAME_BYTE(TOWN_TERRAIN + ahead_x * TOWN_SIZE + ahead_y);
}

/*
 * values: 0 direction index, 1 and 2 position before the step, 3 mode at the
 * start, 4 creature acting in combat at the start, 5 log line before the
 * step, 6 the terrain of the step's two tiles before it.
 */
static enum step_result move_step(struct action *action)
{
	const char *stopped = NULL;
	int x, y;

	party_position(&x, &y);
	if (action->stage > 0) {
		int stayed = x == action->values[1] && y == action->values[2];

		if (!stayed)
			action->count++;
		if (GAME_I16(MODE) != action->values[3])
			stopped = "mode changed";
		/* A step into a special encounter opens its dialog before the party moves, and its answer decides whether it does. */
		if (!stopped && top_dialog() >= 0)
			stopped = "dialog opened";
		if (!stopped && GAME_I16(SCREEN) != SCREEN_NORMAL)
			stopped = "screen opened";
		/* A closed door turns into an open one and the party stays put; a step that changed nothing was blocked. */
		if (!stopped && stayed)
			stopped = step_terrain(x, y, action->values[0]) != action->values[6] ? "door opened" : "blocked";
		if (!stopped && GAME_I16(MODE) == MODE_COMBAT && GAME_I16(COMBAT_ACTIVE) != action->values[4])
			stopped = "turn ended";
	}
	/* Before every step, the first included, so that a walk doesn't carry on blindly past enemies. */
	if (!stopped && action->stage < action->limit && stops_for_enemies(action))
		stopped = "enemies near";
	/* Something happened worth a look before walking on: a message other than the step itself. */
	if (!stopped && action->stage > 0 && log_has_news((unsigned)action->values[5]) && action->stage < action->limit)
		stopped = "message";
	action->values[5] = (int)log_position();
	action->values[6] = step_terrain(x, y, action->values[0]);
	/* Walking into an object pushes it, which push does with a result that says where the object went. */
	if (!stopped && action->stage < action->limit) {
		int ahead_x = x + directions[action->values[0]].dx, ahead_y = y + directions[action->values[0]].dy;
		int object = pushable_at(ahead_x, ahead_y);

		if (object && action->stage == 0) {
			snprintf(action->text, sizeof(action->text), "there's a %s at [%d, %d]; push it with push, or go around it",
				pushable_name(object), ahead_x, ahead_y);
			fail(action, action->text);
			return STEP_DONE;
		}
		if (object)
			stopped = object == OBJECT_CRATE ? "crate ahead" : object == OBJECT_BARREL ? "barrel ahead" : "mirror ahead";
		if (!stopped && beam_blocks(ahead_x, ahead_y)) {
			if (action->stage == 0) {
				snprintf(action->text, sizeof(action->text), "the beam at [%d, %d] blocks the step: in this town the game "
					"doesn't let anyone walk into a beam", ahead_x, ahead_y);
				fail(action, action->text);
				return STEP_DONE;
			}
			stopped = "beam ahead";
		}
	}
	if (!stopped && action->stage < action->limit && !action->values[ACCEPT_DAMAGING_TERRAIN]) {
		char harm[256];
		int offset_x, offset_y;

		map_offset(&offset_x, &offset_y);
		if (walk_harm(x - offset_x, y - offset_y, directions[action->values[0]].dx, directions[action->values[0]].dy,
			harm, sizeof(harm))) {
			/* The first step is refused with the reason; a walk under way stops, and going on gets the refusal. */
			if (action->stage == 0) {
				refuse_harmful_step(action, harm);
				return STEP_DONE;
			}
			stopped = "damaging terrain ahead";
		}
	}
	if (!stopped && action->stage < action->limit && !action->values[LEAVE_ADJACENT_ENEMY]) {
		struct party_line line;
		char reason[256];

		party_line(&line);
		if (line_step(&line, directions[action->values[0]].dx, directions[action->values[0]].dy, reason, sizeof(reason))) {
			/* As for damaging terrain: the first step is refused with the reason, and a walk under way stops. */
			if (action->stage == 0) {
				fail(action, reason);
				return STEP_DONE;
			}
			stopped = "free attack ahead";
		}
	}
	if (!stopped && action->stage < action->limit) {
		action->values[1] = x;
		action->values[2] = y;
		action->stage++;
		input_key(directions[action->values[0]].key, 0);
		return STEP_WAIT;
	}
	json_key(action->out, "moved");
	json_write_int(action->out, action->count);
	if (stopped) {
		json_key(action->out, "stopped");
		json_write_string(action->out, stopped);
	}
	if (GAME_I16(MODE) != MODE_COMBAT)
		write_enemies(action->out);
	write_exploration(action->out);
	write_frontiers(action->out);
	write_outcome(action);
	return STEP_DONE;
}

/*
 * Whether any of a walk's steps in a straight line from the party would hurt:
 * the leader's steps, and the followers' steps onto the tiles the party stands
 * on now, which the first step's followers_harm covers.
 */
static int harm_on_line(int direction, int steps)
{
	char harm[256];
	int x, y, offset_x, offset_y, step;

	if (followers_harm(harm, sizeof(harm)))
		return 1;
	party_position(&x, &y);
	map_offset(&offset_x, &offset_y);
	x -= offset_x;
	y -= offset_y;
	for (step = 0; step < steps; step++) {
		if (step_harm(x, y, directions[direction].dx, directions[direction].dy, harm, sizeof(harm)))
			return 1;
		x += directions[direction].dx;
		y += directions[direction].dy;
	}
	return 0;
}

/* Whether any of a walk's steps in a straight line gives an enemy a free attack. */
static int free_attack_on_line(int direction, int steps)
{
	struct party_line line;
	char text[256];
	int step;

	party_line(&line);
	for (step = 0; step < steps; step++)
		if (line_step(&line, directions[direction].dx, directions[direction].dy, text, sizeof(text)))
			return 1;
	return 0;
}

/* The request's direction as an index into directions, or -1 after failing the action. */
static int request_direction(struct action *action)
{
	char name[8];
	int i;

	if (json_string(action->request, request_member(action, "direction"), name, sizeof(name)) < 0) {
		fail(action, "direction is required: n, ne, e, se, s, sw, w or nw");
		return -1;
	}
	for (i = 0; i < (int)(sizeof(directions) / sizeof(directions[0])); i++)
		if (_stricmp(name, directions[i].name) == 0)
			return i;
	fail(action, "direction must be n, ne, e, se, s, sw, w or nw");
	return -1;
}

static int move_begin(struct action *action)
{
	int i = request_direction(action);

	if (i < 0)
		return 0;
	if (GAME_I16(SCREEN) != SCREEN_NORMAL || top_dialog() >= 0) {
		fail(action, "a dialog or screen is open; answer or close it first");
		return 0;
	}
	action->values[0] = i;
	action->values[3] = GAME_I16(MODE);
	action->values[4] = GAME_I16(COMBAT_ACTIVE);
	action->values[IGNORE_ENEMIES] = json_bool(action->request, request_member(action, "ignore_enemies"), 0);
	action->limit = json_int(action->request, request_member(action, "steps"), 1);
	if (action->limit < 1 || action->limit > 64) {
		fail(action, "steps must be between 1 and 64");
		return 0;
	}
	action->values[ACCEPT_DAMAGING_TERRAIN] =
		json_bool(action->request, request_member(action, "accept_damaging_terrain"), 0);
	/* Passing the flag every time would make the refusal useless, so it is only taken when it applies. */
	if (action->values[ACCEPT_DAMAGING_TERRAIN] && !harm_on_line(i, action->limit)) {
		fail(action, "accept_damaging_terrain is only for a walk that steps onto ground that hurts, into a spell "
			"field or off a ledge, and this one doesn't, so leave it out");
		return 0;
	}
	action->values[LEAVE_ADJACENT_ENEMY] = json_bool(action->request, request_member(action, "leave_adjacent_enemy"), 0);
	if (action->values[LEAVE_ADJACENT_ENEMY] && !free_attack_on_line(i, action->limit)) {
		fail(action, "leave_adjacent_enemy is only for a move with a step that gives an enemy a free attack, and this one "
			"has none, so leave it out");
		return 0;
	}
	action->step = move_step;
	return 1;
}

/* push */

#define MAX_PUSHES 64
/* values[9]: what the last key did. */
#define PUSHED 1
#define FOLLOWED 2

/* The pushes so far, with to_x -1 for an object the game destroyed. */
static struct {
	int object, from_x, from_y, to_x, to_y;
} pushes[MAX_PUSHES];
static int push_count;
/* The object layer around the object before the push: the game puts it on one of these tiles (0x454720). */
static uint8_t objects_before[3][3];

static int object_layer(int x, int y)
{
	if (x < 0 || y < 0 || x >= TOWN_SIZE || y >= TOWN_SIZE)
		return 0;
	return GAME_BYTE(TOWN_OBJECTS + x * TOWN_SIZE + y);
}

/*
 * What the game does to an object pushed onto a tile, by the tile's floor
 * (0x454720): water, floors 23 to 36, 60 and 61, sinks it, and a pit, floors
 * 56 and 80, swallows it. The game also checks the line of sight or the step
 * to the tile, which this doesn't, so push refuses a little more than the
 * game would destroy.
 */
static const char *floor_loss(int x, int y)
{
	int floor;

	if (x < 0 || y < 0 || x >= TOWN_SIZE || y >= TOWN_SIZE)
		return NULL;
	floor = GAME_BYTE(TOWN_FLOOR + x * TOWN_SIZE + y);
	if ((floor >= 23 && floor <= 36) || floor == 60 || floor == 61)
		return "the water";
	if (floor == 56 || floor == 80)
		return "the pit";
	return NULL;
}

/* Whether lines other than routine ones and the game's "You push a crate." and the like were written since start. */
static int push_news(unsigned start)
{
	unsigned count = (log_position() + LOG_LINE_COUNT - start) % LOG_LINE_COUNT, i;

	for (i = 0; i < count; i++) {
		char line[GAME_TEXT_SIZE(LOG_TEXT_SIZE)];

		log_line(start + i, line, sizeof(line));
		if (!log_line_routine(line) && strncmp(line, "You push a", 10) != 0)
			return 1;
	}
	return 0;
}

/*
 * Why the party can't push the object ahead, or take the step after a mirror:
 * a short reason for stopped, with the full one written to text. Returns NULL
 * when nothing is in the way.
 */
static const char *push_blocker(struct action *action, int x, int y, int follow, char *text, int size)
{
	int dx = directions[action->values[0]].dx, dy = directions[action->values[0]].dy;
	int object = pushable_at(x + dx, y + dy);
	struct party_line line;
	char harm[256];

	if (!follow) {
		const char *loss = floor_loss(x + 2 * dx, y + 2 * dy);

		if (!object) {
			snprintf(text, size, "there's no crate, barrel or mirror at [%d, %d] to push", x + dx, y + dy);
			return "nothing to push";
		}
		if (loss) {
			snprintf(text, size, "the %s at [%d, %d] would go into %s at [%d, %d], which destroys it", pushable_name(object),
				x + dx, y + dy, loss, x + 2 * dx, y + 2 * dy);
			return strcmp(loss, "the water") == 0 ? "water beyond" : "pit beyond";
		}
		/* After a mirror the party stays put, and the step that follows has its own check. */
		if (object != OBJECT_CRATE && object != OBJECT_BARREL)
			return NULL;
	}
	if (follow && beam_blocks(x + dx, y + dy)) {
		snprintf(text, size, "the beam at [%d, %d] blocks the step after the mirror", x + dx, y + dy);
		return "beam ahead";
	}
	if (walk_harm(x, y, dx, dy, harm, sizeof(harm))) {
		snprintf(text, size, "the party would follow the %s: %s", pushable_name(follow ? action->values[6] : object), harm);
		return "damaging terrain ahead";
	}
	party_line(&line);
	if (line_step(&line, dx, dy, text, size))
		return "free attack ahead";
	return NULL;
}

/* After a push key: where the object went. Returns why the pushing stops, or NULL to go on. */
static const char *find_pushed(struct action *action, int x, int y)
{
	int dx = directions[action->values[0]].dx, dy = directions[action->values[0]].dy;
	int object = action->values[6], from_x = action->values[7], from_y = action->values[8], i, j;

	if (object_layer(from_x, from_y) & object)
		return "blocked";
	pushes[push_count].object = object;
	pushes[push_count].from_x = from_x;
	pushes[push_count].from_y = from_y;
	pushes[push_count].to_x = pushes[push_count].to_y = -1;
	for (i = -1; i <= 1; i++) {
		for (j = -1; j <= 1; j++) {
			if ((object_layer(from_x + i, from_y + j) & object) && !(objects_before[i + 1][j + 1] & object)) {
				pushes[push_count].to_x = from_x + i;
				pushes[push_count].to_y = from_y + j;
			}
		}
	}
	push_count++;
	if (pushes[push_count - 1].to_x < 0)
		return "destroyed";
	/* With the tile beyond blocked, the game puts the object on a free tile next to it, or where the party stands. */
	if (pushes[push_count - 1].to_x != from_x + dx || pushes[push_count - 1].to_y != from_y + dy)
		return "blocked beyond";
	if ((object == OBJECT_CRATE || object == OBJECT_BARREL) && (x != from_x || y != from_y))
		return "blocked";
	return NULL;
}

/*
 * values: 0 direction index, 1 and 2 party position before the last key, 3
 * mode at the start, 4 creature acting in combat at the start, 5 log line
 * before the last key, 6 the object pushed (an OBJECT_ bit), 7 and 8 its tile
 * before the push, 9 what the last key did. count: the party's steps; limit:
 * the pushes asked for.
 */
static enum step_result push_step(struct action *action)
{
	const char *stopped = NULL;
	int x, y, follow = 0, i;

	party_position(&x, &y);
	if (action->stage > 0) {
		int moved = x != action->values[1] || y != action->values[2];

		if (moved)
			action->count++;
		if (action->values[9] == PUSHED) {
			stopped = find_pushed(action, x, y);
			/*
			 * The game leaves the party where it was after pushing a mirror, which is often wanted, such as when a
			 * beam now runs through the mirror's old tile. Pushing it again takes the step into that tile first.
			 */
			follow = !stopped && action->values[6] != OBJECT_CRATE && action->values[6] != OBJECT_BARREL &&
				push_count < action->limit;
		} else if (!moved) {
			stopped = "blocked";
		}
		if (!stopped && GAME_I16(MODE) != action->values[3])
			stopped = "mode changed";
		if (!stopped && top_dialog() >= 0)
			stopped = "dialog opened";
		if (!stopped && GAME_I16(SCREEN) != SCREEN_NORMAL)
			stopped = "screen opened";
		if (!stopped && GAME_I16(MODE) == MODE_COMBAT && GAME_I16(COMBAT_ACTIVE) != action->values[4])
			stopped = "turn ended";
	}
	if (!stopped && (follow || push_count < action->limit)) {
		char text[256];

		if (action->stage > 0 && push_news((unsigned)action->values[5]))
			stopped = "message";
		if (!stopped && !follow && stops_for_enemies(action))
			stopped = "enemies near";
		if (!stopped)
			stopped = push_blocker(action, x, y, follow, text, sizeof(text));
		/* The first push is refused with the reason. */
		if (stopped && action->stage == 0 && strcmp(stopped, "enemies near") != 0) {
			fail(action, text);
			return STEP_DONE;
		}
		if (!stopped) {
			int dx = directions[action->values[0]].dx, dy = directions[action->values[0]].dy, j;

			if (!follow) {
				action->values[6] = pushable_at(x + dx, y + dy);
				action->values[7] = x + dx;
				action->values[8] = y + dy;
				for (i = -1; i <= 1; i++)
					for (j = -1; j <= 1; j++)
						objects_before[i + 1][j + 1] = (uint8_t)object_layer(x + dx + i, y + dy + j);
			}
			action->values[1] = x;
			action->values[2] = y;
			action->values[5] = (int)log_position();
			action->values[9] = follow ? FOLLOWED : PUSHED;
			action->stage++;
			input_key(directions[action->values[0]].key, 0);
			return STEP_WAIT;
		}
	}
	json_key(action->out, "pushed");
	json_array_begin(action->out);
	for (i = 0; i < push_count; i++) {
		json_object_begin(action->out);
		json_key(action->out, "object");
		json_write_string(action->out, pushable_name(pushes[i].object));
		json_key(action->out, "from");
		json_array_begin(action->out);
		json_write_int(action->out, pushes[i].from_x);
		json_write_int(action->out, pushes[i].from_y);
		json_array_end(action->out);
		if (pushes[i].to_x < 0) {
			json_key(action->out, "destroyed");
			json_write_bool(action->out, 1);
		} else {
			json_key(action->out, "to");
			json_array_begin(action->out);
			json_write_int(action->out, pushes[i].to_x);
			json_write_int(action->out, pushes[i].to_y);
			json_array_end(action->out);
		}
		json_object_end(action->out);
	}
	json_array_end(action->out);
	json_key(action->out, "moved");
	json_write_int(action->out, action->count);
	if (stopped) {
		json_key(action->out, "stopped");
		json_write_string(action->out, stopped);
	}
	if (GAME_I16(MODE) != MODE_COMBAT)
		write_enemies(action->out);
	write_outcome(action);
	return STEP_DONE;
}

static int push_begin(struct action *action)
{
	int i = request_direction(action);

	if (i < 0)
		return 0;
	if (GAME_I16(MODE) == MODE_OUTDOORS) {
		fail(action, "there's nothing to push outdoors");
		return 0;
	}
	if (GAME_I16(SCREEN) != SCREEN_NORMAL || top_dialog() >= 0) {
		fail(action, "a dialog or screen is open; answer or close it first");
		return 0;
	}
	action->values[0] = i;
	action->values[3] = GAME_I16(MODE);
	action->values[4] = GAME_I16(COMBAT_ACTIVE);
	action->values[IGNORE_ENEMIES] = json_bool(action->request, request_member(action, "ignore_enemies"), 0);
	action->limit = json_int(action->request, request_member(action, "times"), 1);
	if (action->limit < 1 || action->limit > MAX_PUSHES) {
		fail(action, "times must be between 1 and 64");
		return 0;
	}
	push_count = 0;
	action->step = push_step;
	return 1;
}

/* click */

static enum step_result click_step(struct action *action)
{
	if (action->stage++ == 0) {
		input_click(action->values[2] ? key_window() : main_window(), action->values[0], action->values[1], action->values[3]);
		return STEP_WAIT;
	}
	write_outcome(action);
	return STEP_DONE;
}

static int click_begin(struct action *action)
{
	char target[16] = "main";
	char button[16] = "left";

	action->values[0] = json_int(action->request, request_member(action, "x"), -1);
	action->values[1] = json_int(action->request, request_member(action, "y"), -1);
	json_string(action->request, request_member(action, "window"), target, sizeof(target));
	json_string(action->request, request_member(action, "button"), button, sizeof(button));
	if (action->values[0] < 0 || action->values[1] < 0) {
		fail(action, "x and y are required");
		return 0;
	}
	action->values[2] = strcmp(target, "dialog") == 0;
	action->values[3] = strcmp(button, "right") == 0;
	action->step = click_step;
	return 1;
}

/*
 * scroll: the game's lists scroll with scrollbar controls, children of the
 * main window that send it WM_VSCROLL. A click goes to the main window, not
 * to them, so scroll sends WM_VSCROLL itself, as ddraw.dll does for the
 * mouse wheel.
 */

/* The message log, the inventory, the shop, and the Character Info screen's list in the middle and list at the lower right. */
static const uint32_t scrollbar_handles[] = {0xC5C780u, 0xC5C524u, 0xC66E0Cu, 0xC69FC0u, 0xC67E84u};

static struct {
	HWND scrollbar;
	int lines;
} scroll_request;

#define SCROLLBAR_COUNT (sizeof(scrollbar_handles) / sizeof(scrollbar_handles[0]))

/* A scrollbar that is shown, with its rectangle in the main window's real client coordinates; NULL if it is hidden. */
static HWND visible_scrollbar(size_t index, RECT *rect)
{
	HWND scrollbar = (HWND)(uintptr_t)GAME_U32(scrollbar_handles[index]);

	if (!scrollbar || !IsWindowVisible(scrollbar) || !GetWindowRect(scrollbar, rect))
		return NULL;
	MapWindowPoints(NULL, main_window(), (POINT *)rect, 2);
	return scrollbar;
}

/* As ddraw.dll picks the list under the mouse wheel: the nearest visible scrollbar at or right of the point whose height spans it. */
static HWND scrollbar_at(POINT point)
{
	HWND best = NULL;
	int best_distance = 0;
	size_t i;

	for (i = 0; i < SCROLLBAR_COUNT; i++) {
		RECT rect;
		HWND scrollbar = visible_scrollbar(i, &rect);
		int distance;

		if (!scrollbar || point.y < rect.top || point.y >= rect.bottom || point.x >= rect.right)
			continue;
		distance = rect.left > point.x ? rect.left - point.x : 0;
		if (!best || distance < best_distance) {
			best = scrollbar;
			best_distance = distance;
		}
	}
	return best;
}

/* The error for a point that misses every list says where the visible scrollbars are, in game coordinates. */
static void scrollbar_places(char *text, int size)
{
	const char *separator = "; the visible scrollbars are at ";
	int length = snprintf(text, size, "no list with a scrollbar is at that point");
	size_t i;

	for (i = 0; i < SCROLLBAR_COUNT && length < size; i++) {
		RECT rect;
		POINT top_left, bottom_right;

		if (!visible_scrollbar(i, &rect))
			continue;
		top_left = game_point(main_window(), (POINT){rect.left, rect.top});
		bottom_right = game_point(main_window(), (POINT){rect.right, rect.bottom});
		length += snprintf(text + length, size - length, "%sx %ld to %ld, y %ld to %ld", separator, top_left.x,
			bottom_right.x - 1, top_left.y, bottom_right.y - 1);
		separator = "; ";
	}
}

static void write_scroll_position(struct json_writer *out)
{
	int first = 0, last = 0;

	GetScrollRange(scroll_request.scrollbar, SB_CTL, &first, &last);
	json_key(out, "scroll");
	json_object_begin(out);
	json_key(out, "position");
	json_write_int(out, GetScrollPos(scroll_request.scrollbar, SB_CTL));
	json_key(out, "max");
	json_write_int(out, last);
	json_object_end(out);
}

static void run_scroll(void)
{
	WPARAM code = scroll_request.lines > 0 ? SB_LINEDOWN : SB_LINEUP;
	int count = scroll_request.lines > 0 ? scroll_request.lines : -scroll_request.lines;

	while (count-- > 0)
		SendMessageA(main_window(), WM_VSCROLL, code, (LPARAM)scroll_request.scrollbar);
	call_write(write_scroll_position);
}

static int scroll_begin(struct action *action)
{
	int x = request_int(action, "x", -1), y = request_int(action, "y", -1);

	scroll_request.lines = request_int(action, "lines", 0);
	if (x < 0 || y < 0) {
		fail(action, "x and y are required: a point on the list or its scrollbar, in the coordinates click takes");
		return 0;
	}
	if (scroll_request.lines == 0 || scroll_request.lines < -100 || scroll_request.lines > 100) {
		fail(action, "lines must be between -100 and 100, and not 0");
		return 0;
	}
	scroll_request.scrollbar = scrollbar_at(real_point(main_window(), x, y));
	if (!scroll_request.scrollbar) {
		scrollbar_places(action->text, sizeof(action->text));
		fail(action, action->text);
		return 0;
	}
	return begin_game_call(action, run_scroll);
}

/* save and load */

/* The game's functions, called on the game's thread. A file dialog answer that the game didn't ask for is dropped afterwards. */
static void call_save_game(void *ask_for_name)
{
	((void (__cdecl *)(int))SAVE_GAME)((int)(intptr_t)ask_for_name);
	answer_file_dialog("");
}

static void call_load_game(void *unused)
{
	int mode;

	(void)unused;
	((void (__cdecl *)(void))LOAD_GAME)();
	answer_file_dialog("");
	/*
	 * The game redraws its AutoMap panel in full after saving (0x49665A) but
	 * not after loading, so the panel would keep showing the previous town.
	 */
	mode = GAME_I16(MODE);
	if (mode == MODE_OUTDOORS || mode == MODE_TOWN || mode == MODE_COMBAT)
		draw_automap(AUTOMAP_FULL_REDRAW);
}

static int is_absolute_path(const char *path)
{
	return (isalpha((unsigned char)path[0]) && path[1] == ':' && (path[2] == '\\' || path[2] == '/')) ||
		(path[0] == '\\' && path[1] == '\\');
}

/* Reads the path member into action->text with backslashes. Returns 0 if absent; fails the action if invalid. */
static int read_path(struct action *action, int *ok)
{
	char *c;

	*ok = 1;
	if (json_string(action->request, request_member(action, "path"), action->text, sizeof(action->text)) <= 0)
		return 0;
	for (c = action->text; *c; c++)
		if (*c == '/')
			*c = '\\';
	if (!is_absolute_path(action->text)) {
		fail(action, "path must be an absolute path");
		*ok = 0;
	}
	return 1;
}

/*
 * The death screen (0x497340, opened by the click handler at 0x491E58 once no
 * party member is alive): dialog 1072, or 1085 after the game is won. Its
 * button 1, Restore, calls LOAD_GAME and closes the screen once a living party
 * has loaded. Calling LOAD_GAME from inside the screen's dialog loop instead
 * loads the game but leaves the screen waiting for its answer.
 */
#define DEATH_SCREEN 1072
#define DEATH_SCREEN_AFTER_VICTORY 1085
#define DEATH_SCREEN_RESTORE 1

static int death_screen(int slot)
{
	return slot >= 0 && (dialog_template(slot) == DEATH_SCREEN || dialog_template(slot) == DEATH_SCREEN_AFTER_VICTORY);
}

/* Presses the death screen's Restore, by its key or a click, as choose presses a dialog's button. */
static int press_restore(int slot)
{
	int item = dialog_button(slot, DEATH_SCREEN_RESTORE);
	RECT rect;

	if (item < 0)
		return 0;
	if (dialog_item_key(item) && key_name(dialog_item_key(item)))
		return queue_key_name(key_name(dialog_item_key(item)));
	rect = dialog_item_rect(item);
	input_click(dialog_window(slot), (rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2, 0);
	return 1;
}

/* values: 0 load rather than save, 1 save's ask_for_name, 2 load went through the death screen's Restore. */
static enum step_result file_step(struct action *action)
{
	if (action->stage++ == 0) {
		if (action->text[0])
			answer_file_dialog(action->text);
		if (action->values[0] && death_screen(top_dialog()) && press_restore(top_dialog())) {
			action->values[2] = 1;
			return STEP_WAIT;
		}
		input_call(action->values[0] ? call_load_game : call_save_game, (void *)(intptr_t)action->values[1]);
		return STEP_WAIT;
	}
	if (action->values[2]) {
		int mode = GAME_I16(MODE);

		/* As after call_load_game: an answer the game didn't ask for is dropped, and the AutoMap panel is redrawn. */
		answer_file_dialog("");
		if (top_dialog() < 0 && (mode == MODE_OUTDOORS || mode == MODE_TOWN || mode == MODE_COMBAT))
			draw_automap(AUTOMAP_FULL_REDRAW);
	}
	json_key(action->out, "file");
	write_save_path(action->out);
	write_outcome(action);
	return STEP_DONE;
}

static int save_begin(struct action *action)
{
	int ok;

	action->values[1] = read_path(action, &ok);
	if (!ok)
		return 0;
	action->step = file_step;
	return 1;
}

static int load_begin(struct action *action)
{
	wchar_t path[MAX_PATH];
	int ok, mode;

	if (!read_path(action, &ok)) {
		if (ok)
			fail(action, "path is required");
		return 0;
	}
	if (!ok)
		return 0;
	text_to_wide(action->text, path, MAX_PATH);
	if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) {
		fail(action, "the file doesn't exist");
		return 0;
	}
	/* Under any other dialog of a game in progress, the load would leave that dialog waiting too. */
	mode = GAME_I16(MODE);
	if (top_dialog() >= 0 && !death_screen(top_dialog()) &&
		(mode == MODE_OUTDOORS || mode == MODE_TOWN || mode == MODE_COMBAT)) {
		fail(action, "a dialog is open; answer it with choose first");
		return 0;
	}
	action->values[0] = 1;
	action->step = file_step;
	return 1;
}

/* Actions that call game functions. */

static struct {
	void (*run)(void);
	int running;
	int returned;
	int failed;
	char error[160];
	char note[160];
	void (*write)(struct json_writer *out);
} game_call;

void call_failed(const char *message)
{
	game_call.failed = 1;
	snprintf(game_call.error, sizeof(game_call.error), "%s", message);
}

void call_note(const char *message)
{
	snprintf(game_call.note, sizeof(game_call.note), "%s", message);
}

void call_write(void (*write)(struct json_writer *out))
{
	game_call.write = write;
}

static void make_game_call(void *unused)
{
	(void)unused;
	if (!at_main_loop()) {
		call_failed("the game isn't in its main loop; close the open dialog first");
	} else {
		game_call.running = 1;
		game_call.run();
		flush_messages();
		game_call.running = 0;
	}
	game_call.returned = 1;
}

static enum step_result game_call_step(struct action *action)
{
	if (action->stage++ == 0) {
		input_call(make_game_call, NULL);
		return STEP_WAIT;
	}
	if (!game_call.returned) {
		/* The game waits for input inside the call: a dialog is open. */
		json_key(action->out, "waiting_for_dialog");
		json_write_bool(action->out, 1);
	} else if (game_call.failed) {
		fail(action, game_call.error);
	}
	if (game_call.note[0]) {
		json_key(action->out, "note");
		json_write_string(action->out, game_call.note);
	}
	if (game_call.write)
		game_call.write(action->out);
	write_outcome(action);
	return STEP_DONE;
}

int begin_game_call(struct action *action, void (*run)(void))
{
	if (game_call.running) {
		fail(action, "an earlier action is still waiting for its dialog to close");
		return 0;
	}
	if (top_dialog() >= 0) {
		fail(action, "a dialog is open (see dialog in the state); answer it with choose first");
		return 0;
	}
	if (!at_main_loop()) {
		fail(action, "the game is in a wait loop; try again, or press escape");
		return 0;
	}
	memset(&game_call, 0, sizeof(game_call));
	game_call.run = run;
	action->step = game_call_step;
	return 1;
}

int check_pc(struct action *action, int pc)
{
	if (pc < 0 || pc >= PARTY_SIZE || !creature_present(pc)) {
		fail(action, "pc must be the number (0 to 3) of a living party member");
		return 0;
	}
	return 1;
}

/* wait: returns once the game waits for input. */

static enum step_result wait_step(struct action *action)
{
	write_outcome(action);
	return STEP_DONE;
}

int action_begin(struct action *action)
{
	char op[32];

	if (json_string(action->request, request_member(action, "op"), op, sizeof(op)) < 0) {
		fail(action, "the request has no op");
		return 0;
	}
	if (strcmp(op, "state") == 0) {
		action->step = state_step;
		return 1;
	}
	if (strcmp(op, "inventory") == 0) {
		int pc = request_int(action, "pc", -1);

		/* A dead member's items are listed too, since the party can take them. */
		if (json_get(action->request, 0, "pc") >= 0 && (pc < 0 || pc >= PARTY_SIZE || !*(const int16_t *)creature(pc))) {
			fail(action, "pc must be the number (0 to 3) of a party member");
			return 0;
		}
		action->values[0] = pc;
		action->step = inventory_step;
		return 1;
	}
	if (strcmp(op, "quests") == 0) {
		action->step = quests_step;
		return 1;
	}
	if (strcmp(op, "map") == 0) {
		int mode = GAME_I16(MODE);

		if (mode != MODE_OUTDOORS && mode != MODE_TOWN && mode != MODE_COMBAT) {
			fail(action, "no game is in progress");
			return 0;
		}
		/* By default the map covers what the game's view shows. */
		action->values[0] = request_int(action, "radius", view_reach());
		if (action->values[0] < 1 || action->values[0] > 20) {
			fail(action, "radius must be between 1 and 20");
			return 0;
		}
		action->values[1] = json_bool(action->request, request_member(action, "include_far_sight"), 0);
		action->step = map_step;
		return 1;
	}
	if (strcmp(op, "skills") == 0) {
		action->values[0] = request_int(action, "pc", -1);
		if (!check_pc(action, action->values[0]))
			return 0;
		action->step = skills_step;
		return 1;
	}
	if (strcmp(op, "spells") == 0) {
		char kind[16] = "";
		enum json_type uncastable = json_type_of(action->request, json_get(action->request, 0, "include_uncastable"));

		action->values[0] = request_int(action, "pc", -1);
		if (!check_pc(action, action->values[0]))
			return 0;
		json_string(action->request, json_get(action->request, 0, "kind"), kind, sizeof(kind));
		if (strcmp(kind, "mage") != 0 && strcmp(kind, "priest") != 0) {
			fail(action, "kind must be mage or priest");
			return 0;
		}
		if (uncastable != JSON_TRUE && uncastable != JSON_FALSE) {
			fail(action, "include_uncastable must be true or false");
			return 0;
		}
		action->values[1] = strcmp(kind, "priest") == 0;
		action->values[2] = uncastable == JSON_TRUE;
		action->step = spells_step;
		return 1;
	}
	if (strcmp(op, "automap") == 0)
		return automap_begin(action);
	if (strcmp(op, "terrain") == 0)
		return terrain_begin(action);
	if (strcmp(op, "goto") == 0)
		return goto_begin(action);
	if (strcmp(op, "wait") == 0) {
		action->step = wait_step;
		return 1;
	}
	if (strcmp(op, "keys") == 0)
		return keys_begin(action);
	if (strcmp(op, "move") == 0)
		return move_begin(action);
	if (strcmp(op, "push") == 0)
		return push_begin(action);
	if (strcmp(op, "click") == 0)
		return click_begin(action);
	if (strcmp(op, "scroll") == 0)
		return scroll_begin(action);
	if (strcmp(op, "save") == 0)
		return save_begin(action);
	if (strcmp(op, "load") == 0)
		return load_begin(action);
	if (strcmp(op, "equip") == 0 || strcmp(op, "unequip") == 0 || strcmp(op, "give") == 0 ||
		strcmp(op, "drop") == 0 || strcmp(op, "use") == 0)
		return inventory_begin(action, op);
	if (strcmp(op, "buy") == 0 || strcmp(op, "sell") == 0 || strcmp(op, "identify") == 0 ||
		strcmp(op, "leave_shop") == 0)
		return shop_begin(action, op);
	if (strcmp(op, "select") == 0 || strcmp(op, "switch_places") == 0 || strcmp(op, "train") == 0)
		return party_begin(action, op);
	if (strcmp(op, "choose") == 0 || strcmp(op, "look") == 0 || strcmp(op, "talk") == 0 || strcmp(op, "attack") == 0 ||
		strcmp(op, "fire") == 0 || strcmp(op, "cast") == 0 || strcmp(op, "brew") == 0 || strcmp(op, "get_items") == 0)
		return command_begin(action, op);
	snprintf(action->text, sizeof(action->text), "unknown op: %s", op);
	fail(action, action->text);
	return 0;
}
