/*
 * The MCP tools. Most tools pass their arguments to the agent as a request
 * with the tool's op; the agent does the work inside the game.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "screenshot.h"
#include "tools.h"

#define DEFAULT_EXECUTABLE "C:\\GOG Games\\Avernum 3\\Avernum 3.exe"

struct tool {
	const char *name;
	/* The agent op, or NULL for a tool the server handles itself. */
	const char *op;
	const char *description;
	/* The JSON schema of the arguments. */
	const char *schema;
};

#define NO_ARGUMENTS "{\"type\":\"object\",\"properties\":{}}"
#define PC_PROPERTY "\"pc\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3,\"description\":\"Party member number from the state.\"}"
#define SLOT_PROPERTY "\"slot\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":31," \
	"\"description\":\"Item slot from the state: 0 to 12 equipped, 13 to 31 in the pack. Pack slots shift after every change.\"}"
#define ITEM_ARGUMENTS "{\"type\":\"object\",\"properties\":{" PC_PROPERTY "," SLOT_PROPERTY "},\"required\":[\"pc\",\"slot\"]}"
/* What counts as an enemy in enemies lists, by the monsters' own rule for what they go for. */
#define ENEMIES_MEANING "each hostile creature the party can see, or that can go for the party (within 7 tiles of a " \
	"party member on a clear line, light or not, invisible ones included)"
/* When a walk in town stops for enemies. */
#define ENEMY_STOP "an enemy is on screen (within the view's reach) or can go for the party, other than one in a " \
	"forcecage"
/* Appended to the descriptions of the combat actions. */
#define COMBAT_TURNS " The last action in a party member's turn succeeds even without enough action points for it. " \
	"In combat, enemies in the result lists " ENEMIES_MEANING " with its distance from the acting party member " \
	"and walk_distance, the steps to a tile next to it (left out when there is no way there). in_forcecage " \
	"marks one that can't be attacked or fired at, and can't attack either; in_dark one the game doesn't draw or " \
	"offer as a target until there is light; invisible one the game never draws or offers as a target, though " \
	"it attacks."
#define IGNORE_ENEMIES_PROPERTY "\"ignore_enemies\":{\"type\":\"boolean\",\"description\":\"Walk on in town while " \
	"enemies threaten the party. Default false: in town mode, the walk stops before any step while " ENEMY_STOP ".\"}"
/* The steps that move and goto don't take without accept_damaging_terrain. */
#define HARMFUL_STEP "onto ground that hurts (x on the map, such as lava, an icy or zap floor, or swamp), into a spell " \
	"field that hurts (f on the map) or, outside combat, off a ledge into a fall"
#define HARMFUL_STEP_SAFE "In town the party walks in a line, each member stepping onto the tile of the one ahead, " \
	"so the steps of the members behind the leader count too. Hovering feet on any party member makes such ground " \
	"safe, safe travel makes swamp safe, and featherfall makes a fall safe; those steps aren't stopped."
#define ACCEPT_DAMAGING_TERRAIN_PROPERTY "\"accept_damaging_terrain\":{\"type\":\"boolean\",\"description\":\"Step " \
	HARMFUL_STEP " anyway. Only with a strong reason, such as there being no other way on. Refused when the walk " \
	"has no such step.\"}"
#define COUNT_PROPERTY "\"count\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":100," \
	"\"description\":\"How many of a stack to move; the rest stay in the slot. Default: the whole slot.\"}"

static const struct tool tools[] = {
	{
		"state", "state",
		"Returns the game state as JSON: mode (outdoors, town, combat), screen, area, date, gold, reputation, "
		"the number of current quests (the quests tool lists them), the party "
		"(HP, SP, conditions, equipped items and pack; weight and weight_max in pounds, with overloaded when "
		"over the limit, and each item's weight), the creatures the game's view shows with their attitude, "
		"items on the ground in view, the open dialog, conversation, shop or targets, and the latest log lines. "
		"The view reaches 8 tiles from the party, or 9 in town and 10 outdoors with the game's larger view. "
		"Every enemy that can go for the party is listed too, even beyond the view; one standing in the dark, "
		"which the game doesn't draw, has in_dark, and an invisible one, which the game never draws or offers as "
		"a target though it attacks, has invisible. The map tool draws the map. Positions are [x, y]: x grows to "
		"the east and y to the south, so north is y - 1; outdoors they are world coordinates.",
		"{\"type\":\"object\",\"properties\":{"
		"\"skills\":{\"type\":\"boolean\",\"description\":\"Also list each party member's skills and spells.\"},"
		"\"log_lines\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":69,\"description\":\"Default 12.\"}}}",
	},
	{
		"map", "map",
		"Draws the map around the party as text, with north at the top, and lists the features in view. "
		"Positions are [x, y] as in the state; position is the party's. The rows run north to south and are "
		"labelled with y; the ruler lines above give the digits of x for each tile column. Each tile is one "
		"character, and the character between two tiles says what separates them. The map stops at the edges "
		"of the town or of the loaded outdoor area, and creatures show only while the party can see them.\n"
		"Tiles: 0 to 3 party members; @ the party outdoors; E hostile creature; A allied creature; N other "
		"creature; G wandering group; T town or dungeon entrance; b boat and h horses (walk onto them to use "
		"them); ! switch or lever; C container (look at it to search); S sign (look at it to read); ^ slope or "
		"stairs; v trapdoor (walking onto it opens it); X edge of the town or dungeon (walking onto it leaves); "
		"? scripted event, which may already have happened; B magic barrier; w web; c crate and o barrel (both "
		"pushable); m mirror; f spell field; x damaging ground; * items on the ground; ~ water; # impassable "
		"(wall, rock, boulder, darkness or pit); r road; . open ground; , unexplored.\n"
		"Between tiles: | and - a wall or fence; D closed door (walk through it to open it); L locked door; d "
		"open door; : and = a ledge, whose higher side can't be reached from the lower, while walking off the "
		"higher side asks whether to jump; + where walls meet. A door's entry in features gives the tile it "
		"belongs to and its side.\n"
		"features names the doors, signs, containers, boats, horses, town entrances and scripted events in view.\n"
		"In a town or dungeon, explored says how much of it the party has seen: walkable_tiles counts the tiles "
		"of the town proper (inside the X edge) that aren't impassable, and seen how many of those the party has "
		"seen. Solid rock and darkness aren't counted; well below 100 percent, much of the town is still "
		"unexplored.",
		"{\"type\":\"object\",\"properties\":{\"radius\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":20,"
		"\"description\":\"How many tiles around the party. Default: as far as the game's view reaches, 8, or 9 in "
		"town and 10 outdoors with the larger view.\"}}}",
	},
	{
		"quests", "quests",
		"Lists the party's current quests, as the character info screen shows them under Current Quests.",
		NO_ARGUMENTS,
	},
	{
		"spells", "spells",
		"Lists every mage and priest spell as the character info screen shows them for a party member: the "
		"level the member knows it at (0 if not known, otherwise 1 to 3), the Mage Spells or Priest Spells skill needed to "
		"cast it, when it can be cast, and its description.",
		"{\"type\":\"object\",\"properties\":{" PC_PROPERTY "},\"required\":[\"pc\"]}",
	},
	{
		"move", "move",
		"Moves the party one or more steps in a compass direction: n (y - 1), s (y + 1), e (x + 1), w (x - 1), "
		"or a diagonal. Each step waits until the game has finished with it. Stops early when the party is "
		"blocked, when the mode changes (for example when combat starts) or when a dialog opens. In town mode "
		"it doesn't take a step while " ENEMY_STOP " (stopped: enemies near), unless ignore_enemies is true. "
		"Unless accept_damaging_terrain is true, it doesn't step " HARMFUL_STEP ": such a first step is refused with "
		"the reason, and a walk under way stops before one (stopped: damaging terrain ahead). " HARMFUL_STEP_SAFE " "
		"Returns the number of steps taken, why it stopped, the enemies (" ENEMIES_MEANING ", or outdoors the "
		"wandering groups the view shows; left out when there are none), in town explored as the map tool gives it, the new position and the new message log "
		"lines.",
		"{\"type\":\"object\",\"properties\":{"
		"\"direction\":{\"type\":\"string\",\"enum\":[\"n\",\"ne\",\"e\",\"se\",\"s\",\"sw\",\"w\",\"nw\"]},"
		"\"steps\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":64,\"description\":\"Default 1.\"}," IGNORE_ENEMIES_PROPERTY ","
		ACCEPT_DAMAGING_TERRAIN_PROPERTY "},"
		"\"required\":[\"direction\"]}",
	},
	{
		"goto", "goto",
		"Walks the party to a position in the current town, or in the loaded outdoor area, by the shortest route "
		"over tiles it has explored, opening closed doors on the way. It keeps off damaging ground, spell fields, "
		"objects, trapdoors, creatures, the town's edge (X on the map, which leaves the town) and, outdoors, town "
		"entrances and wandering groups, unless the position is one of them; it never jumps off a ledge. A position "
		"on ground that hurts or in a spell field that hurts needs accept_damaging_terrain, and so do members walking "
		"behind the leader on such ground: without it, the walk stops before that step (stopped: damaging terrain "
		"ahead), or is refused with the reason when it is the first. " HARMFUL_STEP_SAFE " It crosses a scripted-event tile (? on the map) only when the way around is about 30 steps "
		"longer or there is none. It stops when it arrives, when the mode changes (combat, a town "
		"entered), when a dialog or screen opens, in town when " ENEMY_STOP " (before the first step too, "
		"unless ignore_enemies is true), when a message appears, or when the way is blocked; stopped says which, and "
		"steps_left how far the position still is. enemies lists " ENEMIES_MEANING ", or outdoors the "
		"wandering groups the view shows, and is left out when there are none; in town, explored is as the map tool gives it. Not in combat or in a boat.",
		"{\"type\":\"object\",\"properties\":{\"position\":{\"type\":\"array\",\"items\":{\"type\":\"integer\"},"
		"\"minItems\":2,\"maxItems\":2,\"description\":\"[x, y] as the state gives positions.\"},"
		"\"steps\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":250,\"description\":\"The most steps to take. Default 100.\"},"
		IGNORE_ENEMIES_PROPERTY "," ACCEPT_DAMAGING_TERRAIN_PROPERTY "},"
		"\"required\":[\"position\"]}",
	},
	{
		"press", "keys",
		"Presses keys in the game one at a time, waiting after each until the game is ready for input again, "
		"so no key is dropped. Keys go to the open game dialog if there is one. Key names: one character "
		"(\"g\", \"1\", \"?\"), left, right, up, down, escape, enter, space, tab, backspace, numpad0 to "
		"numpad9, f1 to f12, each with optional ctrl+ or shift+ prefixes (ctrl+s saves the game). In an "
		"outdoor combat with items on the ground, e is refused unless skip_outdoor_loot is true, because ending "
		"the combat loses those items; pick them up with get_items first. skip_outdoor_loot is refused when no "
		"items would be left behind. In combat, d (defend) ends the acting party member's turn, so it is refused "
		"while that member has action points left and an enemy is adjacent, or a missile is ready and an enemy is "
		"in missile range, unless skip_attack_and_defend is true; that flag is refused otherwise." COMBAT_TURNS,
		"{\"type\":\"object\",\"properties\":{\"keys\":{\"type\":\"array\",\"items\":{\"type\":\"string\"},"
		"\"minItems\":1,\"maxItems\":64},\"skip_outdoor_loot\":{\"type\":\"boolean\",\"description\":\"End an "
		"outdoor combat with e even though items lie on the ground, which are then lost. Only accepted when "
		"that is the case.\"},\"skip_attack_and_defend\":{\"type\":\"boolean\",\"description\":\"Defend with d "
		"even though the acting party member could still attack. Only accepted when that is the case.\"}},"
		"\"required\":[\"keys\"]}",
	},
	{
		"choose", "choose",
		"Answers the open dialog (a button by its number or part of its label) or the conversation (an option "
		"by its number or part of its text). For a dialog with a text box (text_field in the state), text fills "
		"the box and confirms it. The result shows what the game shows next.",
		"{\"type\":\"object\",\"properties\":{\"option\":{\"type\":\"integer\",\"minimum\":1},"
		"\"label\":{\"type\":\"string\"},\"text\":{\"type\":\"string\",\"description\":\"What to type into "
		"the dialog's text box.\"}}}",
	},
	{
		"look", "look",
		"Looks at a creature or a tile, as the game's Look command. Next to a container this searches it; "
		"next to a sign it reads it; next to an open door it closes it. The description goes to the log.",
		"{\"type\":\"object\",\"properties\":{\"creature\":{\"type\":\"integer\",\"description\":\"Creature id "
		"from the state.\"},\"position\":{\"type\":\"array\",\"items\":{\"type\":\"integer\"},\"minItems\":2,"
		"\"maxItems\":2}}}",
	},
	{
		"talk", "talk",
		"Starts a conversation with a creature in town. The result has the conversation: what is said and the "
		"numbered options for choose. Escape (press) ends it.",
		"{\"type\":\"object\",\"properties\":{\"creature\":{\"type\":\"integer\"}},\"required\":[\"creature\"]}",
	},
	{
		"attack", "attack",
		"Attacks a creature next to the attacker with the equipped melee weapon, the way the game does: by "
		"moving into it. In combat the attacker is the party member whose turn it is; in town it is the "
		"leader. Returns the log with the hits and, in combat, whose turn it is now (the monsters may have "
		"acted in between). Refuses creatures that aren't hostile unless force is true." COMBAT_TURNS,
		"{\"type\":\"object\",\"properties\":{\"creature\":{\"type\":\"integer\",\"description\":\"Creature id "
		"from the state.\"},\"force\":{\"type\":\"boolean\"}},\"required\":[\"creature\"]}",
	},
	{
		"fire", "fire",
		"In combat, the acting party member shoots or throws the equipped missile weapon at a creature. Missiles "
		"reach creatures up to distance 8, with a clear line of fire." COMBAT_TURNS,
		"{\"type\":\"object\",\"properties\":{\"creature\":{\"type\":\"integer\"}},\"required\":[\"creature\"]}",
	},
	{
		"cast", "cast",
		"Casts a spell. Outside combat the caster becomes the active party member; in combat the acting party "
		"member casts. Give targets for spells on creatures, or target_pc for spells on a party member. With "
		"skills true, the state lists each party member's spells." COMBAT_TURNS,
		"{\"type\":\"object\",\"properties\":{\"kind\":{\"type\":\"string\",\"enum\":[\"mage\",\"priest\"]},"
		"\"spell\":{\"type\":\"string\",\"description\":\"Spell name, such as Bolt of Fire or Healing.\"},"
		"\"caster\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3},\"targets\":{\"type\":\"array\","
		"\"items\":{\"type\":\"integer\"},\"description\":\"Creature ids.\"},\"target_pc\":{\"type\":\"integer\","
		"\"minimum\":0,\"maximum\":3}},\"required\":[\"kind\",\"spell\"]}",
	},
	{
		"get_items", "get_items",
		"Picks up items within reach, like the game's Get command, into the active party member's pack. "
		"Without names it takes everything that is yours to take; items marked not_yours are left unless "
		"steal is true (taking them in sight of their owner turns the town hostile).",
		"{\"type\":\"object\",\"properties\":{\"names\":{\"type\":\"array\",\"items\":{\"type\":\"string\"},"
		"\"description\":\"Parts of item names to take.\"},\"steal\":{\"type\":\"boolean\"}}}",
	},
	{
		"click", "click",
		"Clicks a point in the game. x and y are in the game's own coordinates: 0 to 799 and 0 to 599 in the "
		"main window, or the dialog's client area when window is \"dialog\". Use the other tools where they "
		"cover what you need.",
		"{\"type\":\"object\",\"properties\":{\"x\":{\"type\":\"integer\",\"minimum\":0},"
		"\"y\":{\"type\":\"integer\",\"minimum\":0},\"window\":{\"type\":\"string\",\"enum\":[\"main\",\"dialog\"]},"
		"\"button\":{\"type\":\"string\",\"enum\":[\"left\",\"right\"]}},\"required\":[\"x\",\"y\"]}",
	},
	{
		"scroll", "scroll",
		"Scrolls a list as the mouse wheel does: the message log, the inventory, a shop, or a list on the "
		"Character Info screen. Clicking a scrollbar doesn't scroll. x and y are a point on the list's rows or on "
		"its scrollbar, in the coordinates click takes. The result's scroll has the list's new position (0 at the "
		"top) and its maximum.",
		"{\"type\":\"object\",\"properties\":{\"x\":{\"type\":\"integer\",\"minimum\":0},"
		"\"y\":{\"type\":\"integer\",\"minimum\":0},\"lines\":{\"type\":\"integer\",\"minimum\":-100,"
		"\"maximum\":100,\"description\":\"Rows to move; positive scrolls down.\"}},\"required\":[\"x\",\"y\",\"lines\"]}",
	},
	{
		"wait", "wait",
		"Waits until the game is ready for input, then returns the mode, the position and the message log "
		"lines written since the call started.",
		NO_ARGUMENTS,
	},
	{
		"equip", "equip",
		"Equips an item from a party member's pack. An item already in that body position goes back to the pack. "
		"In town and combat this takes a turn, as in the game.",
		ITEM_ARGUMENTS,
	},
	{
		"unequip", "unequip",
		"Takes off an equipped item and puts it in the pack.",
		ITEM_ARGUMENTS,
	},
	{
		"give", "give",
		"Gives an item to another party member, or part of a stack. In combat the two must stand next to each "
		"other, and it costs an action point. For a stack, the result's note says how many moved.",
		"{\"type\":\"object\",\"properties\":{" PC_PROPERTY "," SLOT_PROPERTY ",\"to\":{\"type\":\"integer\","
		"\"minimum\":0,\"maximum\":3,\"description\":\"The party member who receives the item.\"}," COUNT_PROPERTY "},"
		"\"required\":[\"pc\",\"slot\",\"to\"]}",
	},
	{
		"drop", "drop",
		"Drops an item, or part of a stack, on the party member's tile, in town or combat. Refused outdoors, "
		"where the game destroys dropped items. For a stack, the result's note says how many moved.",
		"{\"type\":\"object\",\"properties\":{" PC_PROPERTY "," SLOT_PROPERTY "," COUNT_PROPERTY "},"
		"\"required\":[\"pc\",\"slot\"]}",
	},
	{
		"use_item", "use",
		"Uses an item from the pack, like its use button: potions, food, candles, scrolls and wands. A scroll or "
		"wand that needs a target leaves the game waiting for one; answer with press (party member numbers, "
		"target letters, space or escape).",
		ITEM_ARGUMENTS,
	},
	{
		"select", "select",
		"Makes a party member the active one: the first to try spells and getting items, and the shopper.",
		"{\"type\":\"object\",\"properties\":{" PC_PROPERTY "},\"required\":[\"pc\"]}",
	},
	{
		"switch_places", "switch_places",
		"Swaps two party members' places in the marching order. Not in combat.",
		"{\"type\":\"object\",\"properties\":{" PC_PROPERTY ",\"with\":{\"type\":\"integer\",\"minimum\":0,"
		"\"maximum\":3}},\"required\":[\"pc\",\"with\"]}",
	},
	{
		"train", "train",
		"Buys levels of a skill with skill points and gold. Only works in a training hall.",
		"{\"type\":\"object\",\"properties\":{" PC_PROPERTY ",\"skill\":{\"type\":\"string\","
		"\"description\":\"Skill name, such as Melee Weapons or Mage Spells.\"},\"levels\":{\"type\":\"integer\","
		"\"minimum\":1,\"maximum\":20,\"description\":\"Default 1.\"}},\"required\":[\"pc\",\"skill\"]}",
	},
	{
		"buy", "buy",
		"Buys an entry from the open shop (items, spells, recipes, training or healing). The state lists the "
		"entries with their prices when a shop is open; a spell entry also has the level the shopper knows the "
		"spell at. After buying a spell, the result says which level the shopper learned, or that the shop "
		"didn't sell it.",
		"{\"type\":\"object\",\"properties\":{\"entry\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":29},"
		"\"pc\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3,\"description\":\"Who buys. Default: the "
		"active party member. Changing the shopper can change the entries.\"}},\"required\":[\"entry\"]}",
	},
	{
		"sell", "sell",
		"Sells an identified, uncursed item from a pack to the open shop, if the shop buys items. The state "
		"gives each pack item's sell_price while such a shop is open; the price is for the whole stack. The "
		"result has the seller's pack after the sale, because the items after the sold one move up a slot.",
		ITEM_ARGUMENTS,
	},
	{
		"identify", "identify",
		"Pays the fee to identify an item, after choosing the identification service in a conversation. "
		"Works on the active party member's pack.",
		ITEM_ARGUMENTS,
	},
	{
		"leave_shop", "leave_shop",
		"Leaves the open shop, like its Done button.",
		NO_ARGUMENTS,
	},
	{
		"save", "save",
		"Saves the game. Without a path it overwrites the file the game last loaded or saved, like Ctrl+S; "
		"with a path it saves to that file instead, like Save As, and later saves go there. Returns the file.",
		"{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\","
		"\"description\":\"Absolute path of a .sav file to save to.\"}}}",
	},
	{
		"load", "load",
		"Loads a saved game from a file. If the game asks to confirm first, the result has dialog_open true; "
		"answer the dialog with press.",
		"{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\","
		"\"description\":\"Absolute path of a .sav file.\"}},\"required\":[\"path\"]}",
	},
	{
		"screenshot", NULL,
		"Returns a picture of the game window and its open dialogs. The game doesn't need to be in front. "
		"The state tool is the reliable source for positions and walls; use the picture for context.",
		"{\"type\":\"object\",\"properties\":{\"max_width\":{\"type\":\"integer\",\"minimum\":200,"
		"\"maximum\":3000,\"description\":\"Scales the picture down to this width. Default 800.\"}}}",
	},
	{
		"automap", NULL,
		"Returns the game's AutoMap as a picture, drawn by the game itself without showing it on screen: the "
		"explored part of the town, or of the outdoors around the party, 4 pixels per tile before scaling. "
		"The text part gives the party's position and the area, and in a town or dungeon explored, as the map "
		"tool gives it.",
		"{\"type\":\"object\",\"properties\":{\"scale\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":4,"
		"\"description\":\"Pixels per AutoMap pixel. Default 2.\"}}}",
	},
	{
		"terrain", NULL,
		"Returns the terrain area, the part of the screen that shows the party and what is around it, as the "
		"game last drew it: 496 by 376 game pixels before scaling, without the rest of the window. Use it to "
		"look closer than a screenshot shows. The text part gives the party's position and the area.",
		"{\"type\":\"object\",\"properties\":{\"scale\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":4,"
		"\"description\":\"Pixels per game pixel. Default 2.\"}}}",
	},
	{
		"launch", NULL,
		"Starts Avernum 3 if it isn't running.",
		"{\"type\":\"object\",\"properties\":{\"executable\":{\"type\":\"string\","
		"\"description\":\"Path of Avernum 3.exe. Default: " "C:\\\\GOG Games\\\\Avernum 3\\\\Avernum 3.exe" ".\"}}}",
	},
	{
		"reload_agent", NULL,
		"Unloads the agent from the running game and loads the current build of it. For development.",
		NO_ARGUMENTS,
	},
};

#define TOOL_COUNT (sizeof(tools) / sizeof(tools[0]))

void write_tools(struct json_writer *out)
{
	size_t i;

	json_key(out, "tools");
	json_array_begin(out);
	for (i = 0; i < TOOL_COUNT; i++) {
		json_object_begin(out);
		json_key(out, "name");
		json_write_string(out, tools[i].name);
		json_key(out, "description");
		json_write_string(out, tools[i].description);
		json_key(out, "inputSchema");
		json_write_raw(out, tools[i].schema);
		json_object_end(out);
	}
	json_array_end(out);
}

static void write_result(struct json_writer *out, const char *text, int is_error)
{
	json_key(out, "content");
	json_array_begin(out);
	json_object_begin(out);
	json_key(out, "type");
	json_write_string(out, "text");
	json_key(out, "text");
	json_write_string(out, text);
	json_object_end(out);
	json_array_end(out);
	json_key(out, "isError");
	json_write_bool(out, is_error);
}

/* Builds the agent request: the tool's arguments with the op added. */
static void build_request(struct buffer *request, const char *op, const struct json *json, int arguments)
{
	buffer_puts(request, "{\"op\":");
	buffer_json_string(request, op, strlen(op));
	if (json_type_of(json, arguments) == JSON_OBJECT && json->tokens[arguments].size > 0) {
		const struct json_token *token = &json->tokens[arguments];

		buffer_puts(request, ",");
		/* The members, without the object's braces. */
		buffer_append(request, json->text + token->start + 1, token->end - token->start - 2);
	}
	buffer_puts(request, "}");
}

static void call_agent(const struct tool *tool, const struct json *json, int arguments, struct json_writer *out)
{
	struct buffer request = {0}, response = {0};
	char error[512];

	build_request(&request, tool->op, json, arguments);
	if (game_request(request.data, &response, error, sizeof(error)))
		write_result(out, response.data, strstr(response.data, "\"error\":") != NULL);
	else
		write_result(out, error, 1);
	buffer_free(&request);
	buffer_free(&response);
}

static void launch(const struct json *json, int arguments, struct json_writer *out)
{
	char executable[512];
	char error[512];
	const char *configured = getenv("AVERNUM3_EXE");

	snprintf(executable, sizeof(executable), "%s", configured ? configured : DEFAULT_EXECUTABLE);
	json_string(json, json_get(json, arguments, "executable"), executable, sizeof(executable));
	if (game_launch(executable, error, sizeof(error)))
		write_result(out, "{\"running\":true}", 0);
	else
		write_result(out, error, 1);
}

static void write_image(struct json_writer *out, const struct buffer *png)
{
	struct buffer encoded = {0};

	buffer_base64(&encoded, (const unsigned char *)png->data, png->length);
	json_object_begin(out);
	json_key(out, "type");
	json_write_string(out, "image");
	json_key(out, "data");
	json_write_string_n(out, encoded.data, encoded.length);
	json_key(out, "mimeType");
	json_write_string(out, "image/png");
	json_object_end(out);
	buffer_free(&encoded);
}

static void screenshot(const struct json *json, int arguments, struct json_writer *out)
{
	struct buffer png = {0};
	char error[256];
	int max_width = json_int(json, json_get(json, arguments, "max_width"), 800);

	if (!capture_png(max_width, &png, error, sizeof(error))) {
		write_result(out, error, 1);
		return;
	}
	json_key(out, "content");
	json_array_begin(out);
	write_image(out, &png);
	json_array_end(out);
	buffer_free(&png);
}

#define PICTURE_TOKENS 512

/*
 * automap and terrain: the agent returns the picture's pixels with the party's
 * summary; the picture goes out as PNG, the summary as text.
 */
static void picture(const char *op, const struct json *json, int arguments, struct json_writer *out)
{
	static struct json_token tokens[PICTURE_TOKENS];
	struct buffer request = {0}, response = {0}, png = {0}, text = {0};
	struct json reply;
	char error[512], field[48];
	int scale = json_int(json, json_get(json, arguments, "scale"), 2);
	int pixels, width, height, member;
	unsigned char *bgr = NULL;
	size_t length;

	if (scale < 1 || scale > 4)
		scale = 2;
	buffer_puts(&request, "{\"op\":\"");
	buffer_puts(&request, op);
	buffer_puts(&request, "\"}");
	if (!game_request(request.data, &response, error, sizeof(error))) {
		write_result(out, error, 1);
		buffer_free(&request);
		return;
	}
	buffer_free(&request);
	if (json_parse(&reply, response.data, (int)response.length, tokens, PICTURE_TOKENS) < 0 ||
		(pixels = json_get(&reply, 0, "pixels")) < 0) {
		write_result(out, response.data, 1);
		goto done;
	}
	width = json_int(&reply, json_get(&reply, 0, "width"), 0);
	height = json_int(&reply, json_get(&reply, 0, "height"), 0);
	length = (size_t)(reply.tokens[pixels].end - reply.tokens[pixels].start);
	bgr = malloc(length * 3 / 4 + 3);
	if (width <= 0 || height <= 0 || !bgr ||
		base64_decode(response.data + reply.tokens[pixels].start, length, bgr) != (size_t)width * height * 3) {
		write_result(out, "the agent returned a malformed picture", 1);
		goto done;
	}
	if (!pixels_png(width, height, bgr, scale, &png, error, sizeof(error))) {
		write_result(out, error, 1);
		goto done;
	}
	/* The text part: the response without the pixels, and the scale; the AutoMap draws 4 pixels per tile. */
	snprintf(field, sizeof(field), "{\"scale\":%d", scale);
	buffer_puts(&text, field);
	if (strcmp(op, "automap") == 0) {
		snprintf(field, sizeof(field), ",\"tile_pixels\":%d", 4 * scale);
		buffer_puts(&text, field);
	}
	for (member = 1; member < reply.count && member < reply.tokens[0].next; member = reply.tokens[member + 1].next) {
		const struct json_token *key = &reply.tokens[member], *value = &reply.tokens[member + 1];
		int quoted = value->type == JSON_STRING;

		if (json_equals(&reply, member, "pixels"))
			continue;
		buffer_puts(&text, ",");
		buffer_append(&text, response.data + key->start - 1, (size_t)(key->end - key->start + 2));
		buffer_puts(&text, ":");
		buffer_append(&text, response.data + value->start - quoted, (size_t)(value->end - value->start + 2 * quoted));
	}
	buffer_puts(&text, "}");
	json_key(out, "content");
	json_array_begin(out);
	write_image(out, &png);
	json_object_begin(out);
	json_key(out, "type");
	json_write_string(out, "text");
	json_key(out, "text");
	json_write_string_n(out, text.data, text.length);
	json_object_end(out);
	json_array_end(out);
done:
	free(bgr);
	buffer_free(&response);
	buffer_free(&png);
	buffer_free(&text);
}

static void reload_agent(struct json_writer *out)
{
	char error[512];

	if (game_reload_agent(error, sizeof(error)))
		write_result(out, "{\"reloaded\":true}", 0);
	else
		write_result(out, error, 1);
}

void call_tool(const struct json *json, int name, int arguments, struct json_writer *out)
{
	size_t i;

	for (i = 0; i < TOOL_COUNT; i++) {
		if (!json_equals(json, name, tools[i].name))
			continue;
		if (tools[i].op)
			call_agent(&tools[i], json, arguments, out);
		else if (strcmp(tools[i].name, "launch") == 0)
			launch(json, arguments, out);
		else if (strcmp(tools[i].name, "screenshot") == 0)
			screenshot(json, arguments, out);
		else if (strcmp(tools[i].name, "automap") == 0 || strcmp(tools[i].name, "terrain") == 0)
			picture(tools[i].name, json, arguments, out);
		else
			reload_agent(out);
		return;
	}
	write_result(out, "unknown tool", 1);
}
