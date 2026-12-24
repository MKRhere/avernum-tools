/* Declarations shared by the parts of the agent's backend for Avernum 3. */
#ifndef AVERNUM3_H
#define AVERNUM3_H

#include <stdint.h>
#include <windows.h>

#include "core.h"
#include "json.h"
#include "text.h"

/* Modifier keys held down while a key is given to the game. */
enum {
	INPUT_CONTROL = 1,
	INPUT_SHIFT = 2,
};

/*
 * Queues input for the game. The agent gives the game one message each time
 * the game waits for input with nothing in its queue, so the game has finished
 * with the previous message, and no message is lost to the game's input
 * flushes or key-repeat limit.
 */
void input_key(UINT virtual_key, int modifiers);
void input_char(unsigned char character);
/* x and y are in the game's coordinates in the window's client area (800 x 600 for the main window). */
void input_click(HWND window, int x, int y, int right);
/* Converts between game and real coordinates in a window's client area, which differ when ddraw.dll scales the game. */
POINT real_point(HWND window, int x, int y);
POINT game_point(HWND window, POINT real);
/*
 * Queues a call of a game function, made when the game next waits for input.
 * If the function opens a dialog, the game waits for input inside the call;
 * the action's step runs there, so the action can finish while the dialog is
 * open and later requests can answer the dialog. The call returns when the
 * dialog closes.
 */
void input_call(void (*function)(void *), void *argument);
int input_pending(void);

/*
 * The next file dialog the game opens is answered with this path instead of
 * being shown. An empty path clears it.
 */
void answer_file_dialog(const char *path);
/* Whether the path passed to answer_file_dialog is still waiting for a dialog. */
int file_dialog_answer_pending(void);


/* The window that gets keys: the top open game dialog, or the main window. */
HWND key_window(void);
HWND main_window(void);

/*
 * Sets up the action for request->tokens[0]. Returns 0 after writing "error" for an unknown or invalid request.
 * The core gets its turns, and steps the action, each time the game waits for input after the action's queued
 * input has all been delivered.
 */
int action_begin(struct action *action);
/* Whether the game thread is in the game's main loop rather than a dialog or a wait loop. */
int at_main_loop(void);

/*
 * An action that calls game functions. begin_game_call checks that the game
 * is in its main loop and sets the action up to make the call when the game
 * next waits for input. run does the work on the game's thread and reports
 * through call_failed; it may open a dialog, in which case the action
 * finishes with the dialog open.
 */
int begin_game_call(struct action *action, void (*run)(void));
void call_failed(const char *message);
/* Adds a note to an action that worked, for example one that did less than asked. */
void call_note(const char *message);
/* Adds to the action's result whatever write writes, after the call returns. */
void call_write(void (*write)(struct json_writer *out));

struct key {
	UINT code;
	int modifiers;
	/* Sent as WM_CHAR only, the way the game reads letters, digits and punctuation. */
	int character;
};

/* Parses a key such as "g", "1", "left", "numpad5", "f1", "ctrl+a". Returns 0 if unknown. */
int parse_key(const char *text, struct key *key);
void queue_key(const struct key *key);
/* Queues a key given by name; returns 0 if the name is unknown. */
int queue_key_name(const char *name);
/* Writes what an action changed: mode, position, party, new log lines, and whatever the game now asks for. */
void write_outcome(struct action *action);

/* commands.c */
int command_begin(struct action *action, const char *op);

/* events.c: records what changed since the last call, for the events request; called when the game waits for input. */
void record_events(void);
/* Starts an event, with the party's tile in town or outdoors, where the fight began in combat, as at. */
struct json_writer *party_event_begin(const char *kind);
/*
 * A call of a routine that events.c follows starts, with its stack, and
 * returns, with what it returned: the item routines, for the inventory event,
 * the character screen's close, for the training event, and paying gold and
 * marking an item identified, for the identified event.
 */
void event_call_entered(int kind, const uint32_t *stack);
void event_call_returned(int kind, int returned, uint32_t result);
/* The unequip tool's move, which goes through no item routine that a hook follows. */
struct game_item;
void note_unequipped(int pc, const struct game_item *item);
/* The dialog button with this number in the dialog on top was picked; called as the game takes it. */
void note_dialog_choice(int number);
/* Conversation option number, with this text, was picked; called as the game takes it. */
void note_talk_choice(int option, const char *text);

/* ui.c */
int game_string(int id, char *text, int size);
int top_dialog(void);
HWND dialog_window(int slot);
int dialog_template(int slot);
/* The text box of an open dialog, or NULL if it has none. */
HWND dialog_text_field(int slot);
/* The dialog item of a button by its number, or -1. */
int dialog_button(int slot, int number);
int dialog_item_key(int item);
RECT dialog_item_rect(int item);
const char *key_name(int key);
void write_dialog_button_label(struct json_writer *out, int item);
void write_dialog(struct json_writer *out);
/* The text of conversation option i into text; returns 0 if the option isn't shown. */
int talk_option(int i, char *text, int size);
/* The conversation option whose rectangle holds a point, as the game tests it, or -1. */
int talk_option_at(int x, int y);
void write_conversation(struct json_writer *out);
int targeting(void);
/* The letter that targets a map position, or 0. */
const char *talk_drawn_text(int second);
int target_index(int x, int y);
int target_letter(int x, int y);
int creature_at(int x, int y);
void write_targets(struct json_writer *out);
/* The floor item at an entry of the get items window's list, on any page, or -1. */
int get_items_entry(int entry);
/* Every item in the get items window, on every page; those on the page shown have their key. */
void write_get_items(struct json_writer *out);
void spell_name(int priest, int spell, char *name, int size);
int spell_number(int priest, const char *name);
int can_cast_now(int pc, int priest, int spell);
/*
 * Spells, abilities and items that buff a party member for a while. Their
 * effects wear off as time passes, so the agent uses them only in combat.
 */
int buff_spell(int priest, int spell);
int buff_ability(int ability);
int buff_item(int type);
void ability_name(int ability, char *name, int size);
/* The abilities list and the potion recipes a party member is offered, with the keys that choose them. */
void write_abilities(struct json_writer *out, int pc);
void write_recipes(struct json_writer *out, int pc);
/* The name of potion recipe r, which a shop sells as entry 500 + r; returns 0 when there is no such recipe. */
int recipe_name(int recipe, char *name, int size);
/* The recipe with this name, or that makes the item with this name; -1 for neither. */
int recipe_number(const char *name);
/* The living party member with the most Potion Making, or -1. */
int best_potion_maker(void);
/* The percent chance that a party member makes a recipe's potion; its ingredients are used up either way. */
int recipe_chance(int pc, int recipe);
/* Whether the game would refuse to let a party member make a recipe's potion now, with the reason. */
int recipe_refused(int pc, int recipe, char *reason, size_t size);
/* brew's list: the recipes the party knows, or all of them, with their ingredients and what pc can make of each. */
void write_potions(struct json_writer *out, int pc, int unknown);
/* The open spell list: the spells the party member can cast, with the keys that choose them. */
void write_spell_menu(struct json_writer *out, int pc, int priest);
/*
 * A party member's mage or priest spells, as the Character Info screen
 * describes them, with whether each can be cast now, its cost and its
 * targets. Without uncastable, only the spells the member can cast now.
 */
void write_spell_list(struct json_writer *out, int pc, int priest, int uncastable);

/* map.c */
/* The width and height of the current town, in tiles. */
int town_size(void);
/* The party's position: the leader in town, the acting party member in combat, world coordinates outdoors. */
void map_offset(int *x, int *y);
void party_position(int *x, int *y);
/* Routes, in town positions or outdoor window positions (map.c). */
int route_size(void);
int route_seen(int x, int y);
/* Whether the map would draw a tile as ground to walk on, and in town whether it lies in the town proper, as explored counts. */
int route_walkable(int x, int y);
/*
 * The frontiers member in town and outdoors: where explored ground meets
 * unexplored ground that a step can reach, the middle tile of each stretch
 * that the party can walk to, nearest first by walking distance (route.c).
 */
void write_frontiers(struct json_writer *out);
#define ROUTE_NEVER -1
int route_cost(int x, int y);
/*
 * What a step from one tile to the next costs a route: route_cost, and more for
 * a step into a special encounter's rectangle or, outdoors, beside a wandering group.
 */
int route_step_cost(int from_x, int from_y, int x, int y);
/* The object that walking onto a town tile would push: OBJECT_CRATE, OBJECT_BARREL, a mirror's bit, or 0. */
int pushable_at(int x, int y);
/* "crate", "barrel" or "mirror". */
const char *pushable_name(int object);
int closed_door_edge(int x, int y, int side);
/*
 * Whether walking onto a tile hurts, with the tile described in text: ground
 * that deals damage or can poison or infect, unless a status effect protects
 * the party from it, or in town and combat a spell field that hurts.
 */
int tile_harm(int x, int y, char *text, int size);
/*
 * Whether a step from a tile to its neighbour hurts, with the reason written to
 * text: tile_harm for the tile stepped onto, or outside combat a drop, which
 * the game offers as a jump and which is a fall, unless a party member has
 * featherfall.
 */
int step_harm(int x, int y, int dx, int dy, char *text, int size);
/* In town mode, whether a party member walking behind the leader would step onto a tile that hurts on the next step. */
int followers_harm(char *text, int size);
/*
 * Whether the party's next step hurts: step_harm for the leader's step, and in
 * town the member it switches places with, or else followers_harm.
 */
int walk_harm(int x, int y, int dx, int dy, char *text, int size);
/* Refuses a move or goto whose first step walk_harm describes, saying that it needs a strong reason. */
void refuse_harmful_step(struct action *action, const char *harm);
/* The value slot where move and goto keep accept_damaging_terrain. */
#define ACCEPT_DAMAGING_TERRAIN 14
/* The key that moves the party by dx and dy, each -1, 0 or 1 (commands.c). */
UINT direction_key(int dx, int dy);
/* goto: walks the party to a position over explored ground (route.c). */
int goto_begin(struct action *action);
/* Plans walks in town or combat from a position, for a party member or -1 for the party in town. */
void plan_walks(int x, int y, int start_pc);
/* Steps from the planned start to a tile next to a position: 0 when already next to it, -1 when there is no way. */
int walk_distance(int x, int y);
/* The name of the area the party is in, as the game shows it under the map. */
void area_name(char *name, int size);
/* The name of a terrain type in the current town or outdoors, read with text_from_game. */
void terrain_name(int id, char *name, int size);

/* beams.c: beam puzzles (game.h), in town positions. */
/* Whether the town has beam puzzles. */
int beams_on(void);
/* The beam that affects a tile: 0, BEAM_NORTH_SOUTH, BEAM_EAST_WEST, or both. */
int beam_at(int x, int y);
/* Whether the game refuses a step onto a tile for its beam, as in towns where TOWN_BEAMS is 2. Standing in one still hurts. */
int beam_blocks(int x, int y);
/* The mirror on a tile, '/' or '\\', fixed or pushable, or 0. */
int mirror_at(int x, int y);
/* How the map writes a mirror, as UTF-8: ╱ for '/' and ╲ for '\\'. */
const char *mirror_symbol(int mirror);
/* The map's symbol for a mirror ('/' or '\\', written with mirror_symbol), projector (P), energy source (Q) or receiver (R) on a tile, or 0. */
char beam_piece_symbol(int x, int y);
/* The map's symbol for a beam on a tile: I north–south, _ east–west, % both; or 0. */
char beam_symbol(int x, int y);
/* The map's beams member: the pieces in a rectangle, and the beams that run through it. */
void write_beams(struct json_writer *out, int left, int top, int right, int bottom);
/*
 * Records a beams event when the puzzle changed since the last call, on tiles
 * the party has seen: a mirror moving, a piece turning into another, and the
 * beams whose path changed. Returns whether it recorded one.
 */
int record_beams(void);
int creature_visible(int index);
/* Whether the party has explored a tile of the town or combat map. */
int town_seen(int x, int y);
const char *attitude_name(int index);
/* The map tool's result: the party's position, the map's rows and the features in view; with far_sight, the ground only Far Sight revealed too. */
void write_map(struct json_writer *out, int radius, int far_sight);
/* In town mode, the explored member: the town's walkable tiles and how many the party has seen. */
void write_exploration(struct json_writer *out);
void write_outdoor_groups(struct json_writer *out);
/*
 * Whether any enemy is near: a hostile creature the party can see or that can
 * go for the party, or outdoors a wandering group the view shows.
 */
int enemies_near(void);
/* A hostile creature the party can see, or that can go for the party by the monsters' rule. */
int is_enemy(int index);
/*
 * Marks a creature in a list that the party can't see: invisible for one the
 * game never draws, in_dark for one a party member's line of sight reaches but
 * that has no light, and out_of_sight for any other.
 */
void write_sight(struct json_writer *out, int index);
/* How far the game's view reaches from the party, by its view size setting. */
int view_reach(void);
/* Whether the view draws a tile now, in town positions or outdoor window positions: within its reach, with a sight value above 1. */
int tile_in_view(int x, int y);
/* Outdoors, the town whose entrance takes in a window position, as map's T, or -1. */
int town_entrance(int x, int y);
/* towns.c: a town's name, read from the game's data file once and kept; returns 0 if it can't be read. */
int town_name(int town, char *name, int size);
/* The value slot where move and goto keep ignore_enemies. */
#define IGNORE_ENEMIES 15
/* The value slot where move and goto keep leave_adjacent_enemy. */
#define LEAVE_ADJACENT_ENEMY 13
/*
 * The party members who move on a step, in walking order, with their tiles:
 * the acting member in combat, every living member in town mode, and none
 * outdoors.
 */
struct party_line {
	int count;
	/* Up to the four party members (PARTY_SIZE in game.h). */
	int pc[4];
	int x[4], y[4];
};
void party_line(struct party_line *line);
/*
 * Moves the line one step by dx and dy as the game's move code does: the
 * first member steps, and in town each member behind it steps onto the tile
 * of the member ahead, unless the first steps onto a member's tile and the two
 * switch places. Returns whether the step gives a creature a free attack, with
 * the refusal in text.
 */
int line_step(struct party_line *line, int dx, int dy, char *text, int size);
/* Whether a walk in town mode stops for enemies near, unless the request set ignore_enemies. */
int stops_for_enemies(const struct action *action);
/* The enemies member of a combat, move or goto result, left out when no enemy is in sight. */
void write_enemies(struct json_writer *out);
/*
 * Whether the party member acting in combat could attack instead of defending:
 * any action points left, and an enemy adjacent, or a missile ready and an
 * enemy in missile range. Writes the refusal for d into text.
 */
int attack_instead_of_defending(char *text, int size);

/* state.c */
struct game_item;
void write_conditions(struct json_writer *out, const unsigned char *record);
int item_identified(const struct game_item *item);
void write_item_name(struct json_writer *out, int type, int identified);
/* Copies an item's name as the player sees it. */
void item_name(const struct game_item *item, char *name, int size);
/*
 * Checks the request's item, the name of the item it means, against the item
 * in the slot, since pack slots shift after every change. Fails the action
 * and returns 0 when it is missing or names another item.
 */
int check_item_name(struct action *action, const struct game_item *item, int slot);
/* A party member's pack items, with what the open shop pays for each. */
void write_pack(struct json_writer *out, int pc);
/*
 * A party member's skills: the trainable ones under the character screen's
 * headings, each with its level as the game uses it and the level trained, the
 * derived skills, and the abilities.
 */
void write_skill_list(struct json_writer *out, int pc);

/* inventory.c, shop.c, party.c */
int inventory_begin(struct action *action, const char *op);
int shop_begin(struct action *action, const char *op);
/* Whether a shop is open that buys items from the party. */
int shop_buys_items(void);
/* The level a party member knows the spell of a shop entry at, or -1 if the entry isn't a spell. */
int shop_spell_level(int pc, int code);
/* Whether a shop that buys items would buy this one, and the agent sells it. */
int item_sellable(const struct game_item *item);
/*
 * state.c: the open shop's title, shopper and entries with their prices: the
 * shopper as the party member's number, which the tools take, or with
 * by_name, as the name, for watch.
 */
void write_shop(struct json_writer *out, int by_name);
/* One of the open shop's entries, as write_shop gives it. */
void write_shop_entry(struct json_writer *out, int entry);
/* The name of what a shop entry's code offers: an item, a recipe, training, healing or a spell. */
void write_shop_entry_name(struct json_writer *out, int code);
int party_begin(struct action *action, const char *op);
/* Lets time pass after an action, as the game's click handler does. */
void after_action(void);
/* Checks a party member number. Returns 0 after failing the action. */
int check_pc(struct action *action, int pc);

/* state.c */
/* Writes a text field of the game, read with text_from_game. */
void write_game_text(struct json_writer *out, const char *text, size_t size);
/* A creature's name, read with text_from_game; CREATURE_NAME_SIZE bytes of the game's take GAME_TEXT_SIZE(CREATURE_NAME_SIZE). */
void creature_name(int index, char *name, size_t size);
/* The path of the game's saved game, which the game got from Windows in the system's code page. */
void write_save_path(struct json_writer *out);
const char *skill_name(int skill);
/* Returns the skill with this name, or -1. */
int skill_number(const char *name);
void write_state(struct json_writer *out, const struct json *request);
/* inventory: the items each party member carries, or only those of member only when it isn't -1. */
void write_inventory(struct json_writer *out, int only);
/* The items on the ground within radius of a position, that the party has seen. */
void write_ground_items(struct json_writer *out, int center_x, int center_y, int radius);
void write_quests(struct json_writer *out);
/* automap: the game's AutoMap as pixels, drawn without showing it. */
int automap_begin(struct action *action);
/* terrain: the terrain area as pixels, as the game last drew it. */
int terrain_begin(struct action *action);
void write_summary(struct json_writer *out);
/* The date as the game shows it under the map: "Evermoon 20, Year 833 (Day 79)". */
void game_date(char *text, int size);
const char *mode_name(int mode);
/* A creature's status as a word: absent, alive, dead, dust or stone. */
const char *status_name(int status);
/* The message log line the game writes next. */
unsigned log_position(void);
/* Reads a message log line, counted round the ring, into text; returns its length. */
size_t log_line(unsigned line, char *text, size_t size);
/* backend.c: whether a screen other than the normal one, or a dialog, was open when the current action began. */
int action_began_with_screen(void);
/* Whether a log line says nothing about the game: two party members switching places, a prompt to pick a target or its cancellation, or the tip about splitting stacks. */
int log_line_routine(const char *line);
/* Writes the transcript's lines written since transcript_position returned start. */
void write_log_since(struct json_writer *out, unsigned start);

/*
 * combat.c: the transcript, the message log as results give it, with each
 * creature's id and what the game's lines leave out of combat. backend.c's
 * hooks call transcript_enter when a hooked game function starts, with its
 * stack (the return address, then the arguments), and transcript_exit when a
 * call of a function hooked around returns.
 */
#define TRANSCRIPT_COUNT 256
#define TRANSCRIPT_LINE_SIZE 640
enum hook_kind {
	HOOK_LOG, HOOK_LOG_FLAGGED, HOOK_DAMAGE, HOOK_KILL, HOOK_HEAL, HOOK_EFFECT, HOOK_MELEE, HOOK_MISSILE,
	HOOK_SPELL, HOOK_SPECIAL, HOOK_MONSTER_TURN, HOOK_UPKEEP, HOOK_ROUND, HOOK_STEP, HOOK_PARTY_MOVE, HOOK_SUMMON,
	HOOK_GET_ITEMS, HOOK_LOOK,
	/*
	 * The item routines, the character screen's close, and paying gold and
	 * marking an item identified, which go to events.c rather than the
	 * transcript.
	 */
	HOOK_PICK_UP, HOOK_GIVE, HOOK_EQUIP, HOOK_DROP, HOOK_RELEASE, HOOK_USE_CHARGE, HOOK_CLOSE_CHARACTER_SCREEN,
	HOOK_PAY_GOLD, HOOK_SET_IDENTIFIED,
};
#define FIRST_EVENT_HOOK HOOK_PICK_UP
void transcript_enter(int kind, const uint32_t *stack);
void transcript_exit(int kind);
/* Whether the game's log functions are hooked; without them, the transcript copies the game's ring as it is. */
void transcript_hooked(int hooked);
/* The transcript's line written next. */
unsigned transcript_position(void);
/* Reads a transcript line, counted round its ring, into text; returns its length. */
size_t transcript_line(unsigned line, char *text, size_t size);
/* Whether a line tells a creature's move that the next line before end continues, so that readers leave it out. */
int transcript_move_continues(unsigned line, unsigned end);
/* state.c: a status effect's name, such as "slowed" for a negative value of effect 3. */
const char *condition_name(int effect, int value);
/* Whether lines other than routine ones were written since start. */
int log_has_news(unsigned start);

#endif
