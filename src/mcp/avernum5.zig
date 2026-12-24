//! Avernum 5 v1.0.1 (Spiderweb Software, 2008), as GOG sells it for Windows.

const game = @import("game.zig");
const watch = @import("watch.zig");
const Tool = game.Tool;
const text = game.text;

pub const description = game.Game{
	.title = "Avernum 5",
	.server_name = "avernum5",
	.instructions =
		\\Plays Avernum 5 (Spiderweb Software, 2008) through an agent inside the running game.
		\\Call state to see the party and what the game is asking, inventory for its items and map for the ground around it, move to walk, and press for the game's keys.
		\\Every action returns once the game takes input again, with the new message log lines.
		\\To follow a person playing instead, call watch, and call it again after each result.
	,
	// Avernum 4 and 6 have windows of the same class.
	.window_class = "WINXCLASS",
	.window_title = "Avernum 5",
	.dialog_class = null,
	.default_executable = "C:\\GOG Games\\Avernum 5\\Avernum 5.exe",
	.executable_variable = "AVERNUM5_EXE",
	.tools = &tools,
	// The symbols that the map tool's description explains.
	.map = .{
		.rows = "map",
		.tiles = &.{
			.{ .symbols = "01234567", .name = "party, 0 to 7", .meaning = .party },
			.{ .symbols = "E", .name = "hostile creature", .meaning = .hostile },
			.{ .symbols = "A", .name = "friendly creature", .meaning = .ally },
			.{ .symbols = "N", .name = "neutral creature", .meaning = .creature },
			.{ .symbols = "d", .name = "open door", .meaning = .open_door },
			.{ .symbols = "D", .name = "closed door", .meaning = .closed_door },
			.{ .symbols = "O", .name = "portal", .meaning = .entrance },
			.{ .symbols = "^", .name = "stairs or trapdoor", .meaning = .slope },
			.{ .symbols = "C", .name = "container", .meaning = .container },
			.{ .symbols = "!", .name = "switch or lever", .meaning = .lever },
			.{ .symbols = "S", .name = "sign", .meaning = .sign },
			.{ .symbols = "x", .name = "trap", .meaning = .damaging },
			.{ .symbols = "o", .name = "other object", .meaning = .object },
			.{ .symbols = "#", .name = "impassable", .meaning = .impassable },
			.{ .symbols = ".", .name = "open ground", .meaning = .ground },
		},
		.wall = "blocked step",
	},
};

/// When move stops in the world for enemies.
const enemy_stop =
	\\In the world it doesn't take a step while the party sees a hostile creature (stopped: enemies), unless ignore_enemies is true.
;

const ignore_enemies_property = "\"ignore_enemies\":{\"type\":\"boolean\",\"description\":\"Walk on in the world " ++
	"while the party sees a hostile creature. Default false.\"}";

/// The frontiers member of map, move and goto.
const frontiers_meaning =
	\\In the world, frontiers lists up to 20 spots in the loaded area where explored ground meets unexplored ground that a step can reach, nearest first by walking distance over explored ground: in each stretch of such ground, the tile nearest its middle that the party can walk to.
	\\A stretch the party can't walk to isn't listed.
	\\A closed door counts as ground to walk on, since a step into it opens it, so a frontier can be a closed door, which use opens and goto doesn't walk through; a locked door is listed as well.
	\\An empty list means no explored ground the party can walk to borders open unexplored ground.
;

/// What every action returns.
const action_result =
	\\Returns the mode, the screen and the script's message if one is open, in combat the party member acting, the position of the party member who moves, and the message log lines written meanwhile.
	\\In combat an action returns once it is a party member's turn again.
;

const tools = [_]Tool{
	.{
		.name = "state",
		.kind = .{ .agent = "state" },
		.description =
			\\Returns the mode (title, world or combat), the screen open over the world by its number, with the text and options of a script's message (screen 18; press the option's number to choose it) or an open shop (screen 27: its name, prices, the shopper's slot, and each entry's number, name, kind, price, how many are left unless they don't run out, and for a spell or skill the shopper's level in it), the area, the coins, the party (slot, name, position, hp, energy, level, skill_points when there are some to spend with train, and in combat the action points left of 8 a turn), in combat the slot of the party member acting (space ends that member's turn, and f ends combat), and the creatures within 12 tiles that the party can see (id, name, attitude, position, distance, hp).
			\\
			\\The inventory tool lists the items the party carries, and the map tool draws the map and lists the items on the ground.
			\\Positions are [x, y] on the map: x grows to the east and y to the south; on the screen north is up and to the right.
		,
		.schema = "{\"type\":\"object\",\"properties\":{}}",
	},
	.{
		.name = "inventory",
		.kind = .{ .agent = "inventory" },
		.description =
			\\Lists the items each party member carries, by slot: equipped, quick (the quick use slots) and pack, each counted from 0; an equipped item has its slot's name too: weapon, cloak, armour, shield, gloves, belt, boots, ring, leggings, necklace, missile weapon or helmet.
			\\
			\\An item has charges when it is a stack or has uses, its weight for one in pounds, and not_yours when taking it is stealing.
			\\While a merchant's conversation has the inventory open to sell (screen 10), each pack item the merchant buys has sell_price, for all of it.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"member\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3," ++
			"\"description\":\"Only this party member, by slot. Default: every member.\"}}}",
	},
	.{
		.name = "map",
		.kind = .{ .agent = "map" },
		.description = text(
			\\Draws the map around the party as text, with north at the top.
			\\
			\\Positions are [x, y] as in the state; position is the party member's who moves.
			\\The rows run north to south and are labelled with y; the ruler lines above give the digits of x for each tile column.
			\\Each tile is one character, and the character between two tiles says whether a step from one to the other is blocked.
			\\The map stops at the edges of the loaded area, 192 tiles across.
			\\Creatures show only while the party can see them, and the game's walk doesn't go through unexplored tiles.
			\\
			\\Tiles: 0 to 7 party members; E hostile creature; A friendly creature; N neutral creature; objects the party can use (the use tool): D closed door, d open door, C container such as a box or a crate (use it to search it), ! lever, switch or wheel, S sign, ^ stairs, ladder or trapdoor, O portal, x trap, o other; # impassable (wall, rock or an object such as a pillar or a table); . open ground; , unexplored.
			\\
			\\Between tiles: | and - a step between the two tiles is blocked, as at the edge of a raised floor; + where those meet.
			\\
			\\features lists the usable objects on tiles the party has seen, with the ids that use takes.
			\\items lists the items on the ground in the map that the party has seen, with the ids that get_items takes, each with its position, distance and what inventory gives for an item; items still hidden, such as in a container that hasn't been searched, aren't listed.
			\\{[frontiers_meaning]s}
		, .{ .frontiers_meaning = frontiers_meaning }),
		.schema = "{\"type\":\"object\",\"properties\":{\"radius\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":20," ++
			"\"description\":\"How many tiles around the party. Default 10.\"}}}",
	},
	.{
		.name = "move",
		.kind = .{ .agent = "move" },
		.description = text(
			\\Moves the party one or more steps in a compass direction: n (y - 1), s (y + 1), e (x + 1), w (x - 1), or a diagonal, with the keypad.
			\\
			\\In combat the acting party member moves.
			\\Each step waits until the game takes input again.
			\\Stops early when the party is blocked, when a screen opens, when the mode changes, when another party member's turn begins, or when a message appears.
			\\{[enemy_stop]s}
			\\After each step it centres the view on the party member who moves: the leader in the world, or the member whose turn it is in combat.
			\\Returns the steps taken, why it stopped, and frontiers as the map tool gives them.
			\\{[action_result]s}
		, .{ .enemy_stop = enemy_stop, .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{" ++
			"\"direction\":{\"type\":\"string\",\"enum\":[\"n\",\"ne\",\"e\",\"se\",\"s\",\"sw\",\"w\",\"nw\"]}," ++
			"\"steps\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":64,\"description\":\"Default 1.\"}," ++
			ignore_enemies_property ++ "},\"required\":[\"direction\"]}",
	},
	.{
		.name = "goto",
		.kind = .{ .agent = "goto" },
		.description = text(
			\\Walks to a position by the game's own path, as a click on the ground does, and returns once the walk ends: whether the position was reached and, if not, how far it still is and why it stopped (screen: a special encounter or a creature opened one on the way; no path: the game didn't start the walk, as for a blocked tile).
			\\
			\\The game walks fewer than 40 tiles at a time, and says in the log why it can't get somewhere when it does.
			\\In the world it doesn't start while the party sees a hostile creature (stopped: enemies), unless ignore_enemies is true; the game's walk can't be stopped part of the way, but a creature that notices the party on the way starts combat, which ends the walk.
			\\When the walk ends it centres the view on the party member who moves.
			\\Returns frontiers as the map tool gives them.
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"position\":{\"type\":\"array\",\"items\":{\"type\":\"integer\"," ++
			"\"minimum\":0},\"minItems\":2,\"maxItems\":2,\"description\":\"[x, y] on the map.\"}," ++
			ignore_enemies_property ++ "},\"required\":[\"position\"]}",
	},
	.{
		.name = "press",
		.kind = .{ .agent = "keys" },
		.description = text(
			\\Presses keys in the game one at a time, waiting after each until the game takes input again.
			\\
			\\Key names: one character ("g", "1", "?"), left, right, up, down, escape, enter, space, tab, backspace, delete, home, end, pageup, pagedown, numpad0 to numpad9, f1 to f12, each with optional ctrl+ or shift+ prefixes.
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"keys\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}," ++
			"\"minItems\":1,\"maxItems\":64}},\"required\":[\"keys\"]}",
	},
	.{
		.name = "click",
		.kind = .{ .agent = "click" },
		.description = text(
			\\Clicks a point in the game, in the screenshot's 1024 by 768 coordinates, once the game takes input.
			\\
			\\The mouse is the user's again after the click.
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"x\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":1023}," ++
			"\"y\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":767},\"button\":{\"type\":\"string\"," ++
			"\"enum\":[\"left\",\"right\"]}},\"required\":[\"x\",\"y\"]}",
	},
	.{
		.name = "wait",
		.kind = .{ .agent = "wait" },
		.description = text(
			\\Waits until the game takes input, with nothing moving that keeps it from doing so.
			\\
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{}}",
	},
	.{
		.name = "attack",
		.kind = .{ .agent = "attack" },
		.description = text(
			\\Attacks a hostile creature by the id the state gives it, as a click on it does: in combat the acting party member attacks with the default attack, walking up to the creature first when it fights with a melee weapon.
			\\
			\\An attack costs 9 action points, and any action is allowed while any are left.
			\\Returns once it is a party member's turn again, with the creature's hp, or dead, and what everyone did in between in the log.
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"id\":{\"type\":\"integer\",\"minimum\":8}},\"required\":[\"id\"]}",
	},
	.{
		.name = "fire",
		.kind = .{ .agent = "fire" },
		.description = text(
			\\In combat, the acting party member shoots or throws their missile weapon (equipment slot 10) at a hostile creature by the id the state gives it, as a click on it does with the missile weapon as the default attack; the default attack is the same afterwards.
			\\
			\\A bow doesn't use ammunition; a thrown weapon, such as a stack of javelins, loses a charge with each throw and is gone when none are left.
			\\A target out of range or out of the line of fire shows in the log.
			\\Returns once it is a party member's turn again, with the creature's hp, or dead.
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"id\":{\"type\":\"integer\",\"minimum\":8}},\"required\":[\"id\"]}",
	},
	.{
		.name = "talk",
		.kind = .{ .agent = "talk" },
		.description = text(
			\\Talks to a creature that isn't hostile, by the id the state gives it, as a click on it does; the party walks up to it first.
			\\
			\\The conversation shows as screen 18 in the result, and the number keys choose its options.
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"id\":{\"type\":\"integer\",\"minimum\":8}},\"required\":[\"id\"]}",
	},
	.{
		.name = "use",
		.kind = .{ .agent = "use" },
		.description = text(
			\\Uses an object by the id the map's features give it, as a click on it does: opens or closes a door, searches a container, pulls a lever, reads a sign, climbs stairs.
			\\
			\\The party walks up to it first.
			\\Returns the object, and for a door whether it is open.
			\\Searching a container leaves the inventory open (screen 10) with the container's contents, which the result lists with ids for get_items; escape closes it.
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"id\":{\"type\":\"integer\",\"minimum\":0}},\"required\":[\"id\"]}",
	},
	.{
		.name = "get_items",
		.kind = .{ .agent = "get_items" },
		.description = text(
			\\Picks up items within reach of the party, through the game's inventory screen as a player would, and closes it again: all of them, or the ones whose ids the map lists, or the ones a searched container holds while use has the inventory open.
			\\
			\\Items go to member's pack, or without member to the pack of the member whose inventory the game opens, and coins to the party's coins.
			\\Items that aren't the party's are left unless steal is true; the game then checks whether anyone sees the theft.
			\\In combat each item costs action points.
			\\Returns the member, the names of the items picked up, and the ones left with why: not_yours, not_in_reach, pack_full, or not_taken when the game didn't take it.
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"ids\":{\"type\":\"array\",\"items\":{\"type\":\"integer\"," ++
			"\"minimum\":0},\"minItems\":1,\"maxItems\":64,\"description\":\"Ids of items on the ground from the " ++
			"map. Default: every item in reach.\"},\"member\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3," ++
			"\"description\":\"The party member whose pack gets the items.\"},\"steal\":{\"type\":\"boolean\"," ++
			"\"description\":\"Take items that aren't the party's too.\"}}}",
	},
	.{
		.name = "equip",
		.kind = .{ .agent = "equip" },
		.description = text(
			\\Equips an item from a party member's pack, by its pack slot in inventory, through the game's own routine.
			\\
			\\An item already in that place goes to the pack, and a stack of the same kind, such as arrows, takes the new ones in.
			\\In combat only the acting member can, for 1 action point.
			\\Returns the item equipped and the one it replaced.
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"member\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":7}," ++
			"\"slot\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":32}},\"required\":[\"member\",\"slot\"]}",
	},
	.{
		.name = "unequip",
		.kind = .{ .agent = "unequip" },
		.description = text(
			\\Takes off an item a party member has equipped, by its slot in inventory's equipped list, into their pack.
			\\
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"member\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":7}," ++
			"\"slot\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":12}},\"required\":[\"member\",\"slot\"]}",
	},
	.{
		.name = "use_item",
		.kind = .{ .agent = "use_item" },
		.description = text(
			\\Uses an item, such as a potion, a scroll or a wand, from a party member's pack by its slot, or from their quick use slots by quick, through the game's own routine, as the inventory's sun button and the quick use buttons do.
			\\
			\\In combat only the acting member can, for 5 action points.
			\\An item for oneself, such as a healing potion, takes effect at once.
			\\For an item for another party member the game asks whom (screen 2), which target answers; without it the result has screen 2 open, where the number keys 1 to 4 choose and escape cancels.
			\\An item aimed at a creature or a space leaves the game asking for it (screen 3 or 7).
			\\In the world, an item aimed at a creature starts combat first.
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"member\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":7}," ++
			"\"slot\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":32,\"description\":\"The item's pack slot.\"}," ++
			"\"quick\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3,\"description\":\"The item's quick use slot, " ++
			"in place of slot.\"},\"target\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3,\"description\":" ++
			"\"The party member an item for someone else is for.\"}},\"required\":[\"member\"]}",
	},
	.{
		.name = "give",
		.kind = .{ .agent = "give" },
		.description = text(
			\\Gives an item from a party member's pack, by its slot in inventory, or count of a stack, to another party member's pack, as the inventory screen does when the item is put on their portrait.
			\\
			\\In combat only the acting member can give.
			\\Returns the item, the count for part of a stack, and who got it.
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"member\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":7}," ++
			"\"slot\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":32},\"to\":{\"type\":\"integer\",\"minimum\":0," ++
			"\"maximum\":7,\"description\":\"The party member who gets the item.\"},\"count\":{\"type\":\"integer\"," ++
			"\"minimum\":1,\"description\":\"How many of a stack. Default: all of it.\"}},\"required\":[\"member\",\"slot\",\"to\"]}",
	},
	.{
		.name = "drop",
		.kind = .{ .agent = "drop" },
		.description = text(
			\\Drops an item from a party member's pack, by its slot in inventory, or count of a stack, on the ground where the member stands, or on the nearest free spot, as the inventory screen does.
			\\
			\\In combat only the acting member can drop.
			\\Returns the item and the count for part of a stack; the map lists it on the ground.
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"member\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":7}," ++
			"\"slot\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":32},\"count\":{\"type\":\"integer\",\"minimum\":1," ++
			"\"description\":\"How many of a stack. Default: all of it.\"}},\"required\":[\"member\",\"slot\"]}",
	},
	.{
		.name = "spells",
		.kind = .{ .agent = "spells" },
		.description =
			\\Lists a party member's 20 mage or 20 priest spells: each one's name; the level the member knows it at (0 when not known); can_cast, whether the member can cast it now, with why when not (the spell isn't known, the skill or the energy is too low, or two summoned creatures are already here); cost, the energy it takes; the Mage Spells or Priest Spells skill it needs; aim, what it is aimed at (creature, space or party_member; left out for a spell with no target); and what it hits.
			\\
			\\targets is how many creatures a spell aimed at a creature or a party member hits: for a spell that fires several missiles, such as Lightning Spray, the target and other foes within 2 spaces of it.
			\\radius is for a spell that hits everything of a kind, hits (foes, allies, doors or barriers), within that many spaces of the space it is aimed at, or of the caster when it has no aim.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"member\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3}," ++
			"\"kind\":{\"type\":\"string\",\"enum\":[\"mage\",\"priest\"]}," ++
			"\"include_uncastable\":{\"type\":\"boolean\",\"description\":\"Also list the spells the member can't cast " ++
			"now, unknown ones included. false lists only the spells the member can cast now.\"}}," ++
			"\"required\":[\"member\",\"kind\",\"include_uncastable\"]}",
	},
	.{
		.name = "cast",
		.kind = .{ .agent = "cast" },
		.description = text(
			\\Casts a spell by its name, as the spells tool lists them, through the game's own routine, as the spell screen does.
			\\
			\\In the world the caster becomes the selected party member; in combat only the acting member can cast.
			\\A spell aimed at a party member needs target_pc, one aimed at a creature needs target, a creature's id from the state, and one aimed at a space needs position; cast answers the game's question for it (screen 2, 3 or 7).
			\\Returns cast with the spell's name when the game cast it, or not_cast and why: in the world a spell aimed at a creature or a space only starts combat, and is cast again on the caster's turn; a target out of sight or out of range shows in the log.
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"spell\":{\"type\":\"string\",\"description\":\"Spell name, " ++
			"such as Bolt of Fire or Minor Heal.\"},\"caster\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3," ++
			"\"description\":\"Default: in combat the acting member, otherwise the selected one.\"},\"target\":{" ++
			"\"type\":\"integer\",\"minimum\":8,\"description\":\"The creature a spell is aimed at.\"},\"target_pc\":{" ++
			"\"type\":\"integer\",\"minimum\":0,\"maximum\":3,\"description\":\"The party member a spell is for.\"}," ++
			"\"position\":{\"type\":\"array\",\"items\":{\"type\":\"integer\",\"minimum\":0},\"minItems\":2,\"maxItems\":2," ++
			"\"description\":\"[x, y] on the map that a spell is aimed at.\"}},\"required\":[\"spell\"]}",
	},
	.{
		.name = "skills",
		.kind = .{ .agent = "skills" },
		.description =
			\\Lists a party member's level, skill points and skills as the training window does: each skill's name, level and the skill points its next level costs, and trainable when the member can buy that level now.
			\\
			\\A special skill shows once the member has trained the skills it needs.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"member\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":7}}," ++
			"\"required\":[\"member\"]}",
	},
	.{
		.name = "train",
		.kind = .{ .agent = "train" },
		.description = text(
			\\Buys levels of a skill for a party member with skill points, by the training window's rules: a level costs the skill's base cost and one more for every two levels bought, and a skill goes up to 40.
			\\
			\\Works in combat too, for any member.
			\\Returns the skill's new level and the skill points left.
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"member\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":7}," ++
			"\"skill\":{\"type\":\"string\",\"description\":\"Skill name, such as Melee Weapons or Mage Spells.\"}," ++
			"\"levels\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":40,\"description\":\"Default 1.\"}}," ++
			"\"required\":[\"member\",\"skill\"]}",
	},
	.{
		.name = "buy",
		.kind = .{ .agent = "buy" },
		.description = text(
			\\Buys an entry from the open shop (screen 27) by its number in the state's shop entries, as a click on its Buy button does: the game takes the price from the coins and puts an item in the shopper's pack, or teaches the shopper a spell or skill.
			\\
			\\With member, that party member becomes the shopper first, as its number key makes them; prices of spells and skills depend on the shopper.
			\\A shop opens from a merchant's conversation; escape closes it.
			\\Returns whether it was bought, the price, the coins left and the shop's message, such as why it wasn't.
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"entry\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":23}," ++
			"\"member\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3,\"description\":\"Who buys. Default: the " ++
			"shopper.\"}},\"required\":[\"entry\"]}",
	},
	.{
		.name = "sell",
		.kind = .{ .agent = "sell" },
		.description = text(
			\\Sells an item from a party member's pack, by its slot in inventory, or count of a stack, while a merchant's conversation has the inventory open to sell (screen 10; inventory then gives each pack item's sell_price, for all of it), as a click on the item's Coins icon does.
			\\
			\\Items without a sell_price aren't bought.
			\\Returns the item, how many, the price and the coins.
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"member\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3}," ++
			"\"slot\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":32},\"count\":{\"type\":\"integer\",\"minimum\":1," ++
			"\"description\":\"How many of a stack. Default: all of it.\"}},\"required\":[\"member\",\"slot\"]}",
	},
	.{
		.name = "quests",
		.kind = .{ .agent = "quests" },
		.description =
			\\Lists the party's current quests, as the game's quest list shows them: each one's name, description, and a note when it has one.
			\\
			\\Completed quests aren't listed.
		,
		.schema = "{\"type\":\"object\",\"properties\":{}}",
	},
	.{
		.name = "saves",
		.kind = .{ .agent = "saves" },
		.description =
			\\Lists the slots that hold a saved game, with each one's name and area.
			\\
			\\Slot 18 holds the game's quick save and slot 19 its autosave.
		,
		.schema = "{\"type\":\"object\",\"properties\":{}}",
	},
	.{
		.name = "save",
		.kind = .{ .agent = "save" },
		.description =
			\\Saves the game in the world, outside combat, with no screen open.
			\\
			\\Without a slot it saves to the first empty slot; a slot that holds a game is saved over.
			\\Returns the slot, the name and the area.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"slot\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":17}," ++
			"\"name\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":39,\"description\":\"Default: Saved Game.\"}}}",
	},
	.{
		.name = "load",
		.kind = .{ .agent = "load" },
		.description = text(
			\\Loads the game in a slot, from the title screen or during a game, and returns once the game takes input.
			\\
			\\The progress since the last save is lost.
			\\{[action_result]s}
		, .{ .action_result = action_result }),
		.schema = "{\"type\":\"object\",\"properties\":{\"slot\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":19}}," ++
			"\"required\":[\"slot\"]}",
	},
	.{
		.name = "screenshot",
		.kind = .{ .picture = .{ .op = "screenshot", .default_scale = 1 } },
		.description =
			\\Returns a picture of the game's screen as the game last drew it, 1024 by 768 game pixels before scaling.
			\\
			\\The game doesn't need to be in front.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"scale\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":2," ++
			"\"description\":\"Pixels per game pixel. Default 1.\"}}}",
	},
	.{
		.name = "launch",
		.kind = .launch,
		.description =
			\\Starts Avernum 5 from executable, or takes the game already running from there, and keeps the server to that game's process, so that the agent never goes into another game, such as a copy. Returns the process id.
			\\
			\\With pid, keeps the server to the game already running in that process.
			\\Without launch, the server keeps to the first game it finds, preferring one started from the default executable. Once the game exits, the server takes a game started again from the same executable, and no other.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"executable\":{\"type\":\"string\"," ++
			"\"description\":\"Path of Avernum 5.exe. Default: C:\\\\GOG Games\\\\Avernum 5\\\\Avernum 5.exe.\"}," ++
			"\"pid\":{\"type\":\"integer\",\"description\":\"Process id of a running game, in place of executable.\"}}}",
	},
	.{
		.name = "watch",
		.kind = .watch,
		.description = watch.description(text(
			\\{[log_event]s}
			\\{[common_events]s}
			\\dialog (a script's message or a conversation, which share a screen, with its text as state gives it, but without the options, which the person playing answers and state gives),
			\\party (a party member dying or coming back to life),
			\\{[last_events]s}
		, .{ .log_event = watch.log_event, .common_events = watch.common_events, .last_events = watch.last_events }),
			\\mode, the screen over the world if any, area, position, each member's health and energy, and in combat the acting member and the enemies' names.
		),
		.schema = watch.schema,
	},
	.{
		.name = "reload_agent",
		.kind = .reload_agent,
		.description =
			\\Unloads the agent from the running game and loads the current build of it, and tells the client to fetch the tool list again, also when no game is running.
			\\
			\\For development.
		,
		.schema = "{\"type\":\"object\",\"properties\":{}}",
	},
};
