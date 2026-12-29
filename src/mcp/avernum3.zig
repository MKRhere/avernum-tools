//! Avernum 3 (Spiderweb Software, 2002), as GOG sells it for Windows.

const game = @import("game.zig");
const watch = @import("watch.zig");
const Tool = game.Tool;
const text = game.text;

pub const description = game.Game{
	.title = "Avernum 3",
	.server_name = "avernum3",
	.instructions =
		\\Plays Avernum 3 (Spiderweb Software, 2002) through an agent inside the running game.
		\\Call state to see the party, inventory for its items and map for the ground around it, move to walk, and press for the game's keyboard commands.
		\\Every action returns once the game is ready for input again, with the new message log lines.
		\\The log gives each creature outside the party its id, as "Rogue Warrior #40", and in combat adds what the game's lines leave out: whom an attack was aimed at, free attacks, the health a hit left, deaths, effects with their turns as they take hold or wear off, healing, the moves of the creatures in sight, and at the start of each round the health and effects of the party, its allies and the enemies. Look's line gives the tile it describes, as "You look at [12,14] and see:". When the get items window opens, the log lists the items it shows and where, as "Get items at [26,36]:" for a container and "Get items around [19,33]:" for the g key.
		\\A result gives screen only when it isn't normal, or as normal when the action closed a screen or dialog.
		\\To follow a person playing instead, call watch, and call it again after each result.
	,
	.window_class = "Avernum 3",
	.dialog_class = "Avernum 3 Dialogs",
	.default_executable = "C:\\GOG Games\\Avernum 3\\Avernum 3.exe",
	.executable_variable = "AVERNUM3_EXE",
	.tools = &tools,
	// The symbols that the map tool's description explains.
	.map = .{
		.rows = "rows",
		.tiles = &.{
			.{ .symbols = "@", .name = "party", .meaning = .party },
			.{ .symbols = "0123", .name = "party, 0 to 3", .meaning = .party },
			.{ .symbols = "E", .name = "hostile creature", .meaning = .hostile },
			.{ .symbols = "A", .name = "allied creature", .meaning = .ally },
			.{ .symbols = "N", .name = "other creature", .meaning = .creature },
			// The tool doesn't say whether a group is hostile.
			.{ .symbols = "G", .name = "wandering group", .meaning = .creature },
			.{ .symbols = "T", .name = "town entrance", .meaning = .entrance },
			.{ .symbols = "b", .name = "boat", .meaning = .vehicle },
			.{ .symbols = "h", .name = "horses", .meaning = .vehicle },
			.{ .symbols = "v", .name = "trapdoor", .meaning = .trapdoor },
			.{ .symbols = "X", .name = "edge of the town", .meaning = .entrance },
			.{ .symbols = "^", .name = "slope or stairs", .meaning = .slope },
			.{ .symbols = "C", .name = "container", .meaning = .container },
			.{ .symbols = "*", .name = "items", .meaning = .items },
			.{ .symbols = "!", .name = "switch or lever", .meaning = .lever },
			.{ .symbols = "S", .name = "sign", .meaning = .sign },
			.{ .symbols = "?", .name = "special encounter", .meaning = .event },
			.{ .symbols = "c", .name = "crate", .meaning = .object },
			.{ .symbols = "o", .name = "barrel", .meaning = .object },
			.{ .symbols = "╱", .name = "mirror", .meaning = .mirror },
			.{ .symbols = "╲", .name = "mirror", .meaning = .mirror },
			.{ .symbols = "P", .name = "beam projector", .meaning = .beam_device },
			.{ .symbols = "Q", .name = "energy source", .meaning = .beam_device },
			.{ .symbols = "R", .name = "energy receiver", .meaning = .beam_device },
			.{ .symbols = "I", .name = "beam, north-south", .meaning = .beam },
			.{ .symbols = "_", .name = "beam, east-west", .meaning = .beam },
			.{ .symbols = "%", .name = "beams crossing", .meaning = .beam },
			.{ .symbols = "f", .name = "spell field", .meaning = .spell_field },
			.{ .symbols = "B", .name = "magic barrier", .meaning = .barrier },
			.{ .symbols = "w", .name = "web", .meaning = .web },
			.{ .symbols = "x", .name = "damaging ground", .meaning = .damaging },
			.{ .symbols = "~", .name = "water", .meaning = .water },
			.{ .symbols = "r", .name = "road", .meaning = .road },
			.{ .symbols = "#", .name = "impassable", .meaning = .impassable },
			.{ .symbols = ".", .name = "open ground", .meaning = .ground },
			.{ .symbols = ";", .name = "Far Sight ground", .meaning = .far_sight },
		},
		.doors = &.{
			.{ .symbols = "d", .name = "open door", .meaning = .open_door },
			.{ .symbols = "D", .name = "closed door", .meaning = .closed_door },
			.{ .symbols = "L", .name = "locked door", .meaning = .locked_door },
		},
		.wall = "wall",
	},
};

const no_arguments = "{\"type\":\"object\",\"properties\":{}}";

const pc_property = "\"pc\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3,\"description\":\"Party member number from the state.\"}";

const slot_property = "\"slot\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":31," ++
	"\"description\":\"Item slot from inventory: 0 to 12 equipped, 13 to 31 in the pack. Pack slots shift after every change.\"}";

/// The frontiers member of map, move and goto.
const frontiers_meaning =
	\\In town and outdoors, frontiers lists up to 20 spots where explored ground meets unexplored ground that a step can reach, nearest first by walking distance over explored ground: in each stretch of such ground, the tile nearest its middle that goto can walk to.
	\\A stretch the party can't walk to isn't listed.
	\\In a town, explored ground is ground a party member has seen into: a wall stands on a tile's edge, so the tile behind a wall face the party has only seen from one side is unexplored, though the map draws it.
	\\A closed door counts as a way through, since goto opens it on the way, so the tile in front of a closed door with unexplored ground behind it can be a frontier; a locked door doesn't count.
	\\An empty list means no explored ground the party can walk to borders open unexplored ground.
;

/// The buffs that cast, use_item and press refuse outside combat.
const buffs =
	\\Buffs wear off as time passes, so they are refused outside combat: the spells Haste, Arcane Shield, War Blessing and Radiant Shield, the abilities Go Berzerk and Divine Aid, and the Strength, Haste, Invulnerability and Resistance Potions and Elixirs, Protection Brew, Heroic Brew, Bliss Elixir and Rogue's Elixir.
;

const item_property = "\"item\":{\"type\":\"string\",\"description\":\"The item's name as inventory gives it for that " ++
	"slot. The action is refused when the slot holds another item, such as after the pack has shifted.\"}";

const item_arguments = "{\"type\":\"object\",\"properties\":{" ++ pc_property ++ "," ++ slot_property ++ "," ++ item_property ++
	"},\"required\":[\"pc\",\"slot\",\"item\"]}";

/// The target of look, talk and fire: a creature by its id, or the creature or thing on a tile.
const target_arguments = "{\"type\":\"object\",\"properties\":{\"creature\":{\"type\":\"integer\",\"description\":\"Creature id " ++
	"from the state.\"},\"position\":{\"type\":\"array\",\"items\":{\"type\":\"integer\"},\"minItems\":2," ++
	"\"maxItems\":2,\"description\":\"A tile [x, y], in place of creature.\"}}}";

/// What counts as an enemy in enemies lists, by the monsters' own rule for what they go for.
const enemies_meaning =
	\\each hostile creature the party can see, or that can go for the party (within 7 tiles of a party member on a clear line, light or not, invisible ones included)
;

/// When a walk in town stops for enemies.
const enemy_stop =
	\\an enemy is on screen (within the view's reach) or can go for the party, other than one in a forcecage
;

/// Appended to the descriptions of the combat actions.
const combat_turns = text(
	\\The last action in a party member's turn succeeds even without enough action points for it.
	\\In combat, enemies in the result lists {[enemies_meaning]s} with its distance from the acting party member and walk_distance, the steps to a tile next to it (left out when there is no way there).
	\\in_forcecage marks one that can't be attacked or fired at, and can't attack either; in_dark one the game doesn't draw or offer as a target until there is light on its tile, though a party member's line of sight reaches it; out_of_sight one that a wall, or more than 10 tiles, hides from every party member, which light doesn't change; invisible one the game never draws or offers as a target, though it attacks.
, .{ .enemies_meaning = enemies_meaning });

const ignore_enemies_property = "\"ignore_enemies\":{\"type\":\"boolean\",\"description\":\"Walk on in town while " ++
	"enemies threaten the party. Default false: in town mode, the walk stops before any step while " ++ enemy_stop ++ ".\"}";

/// The steps that move and goto don't take without accept_damaging_terrain.
const harmful_step =
	\\onto ground that hurts (x on the map, such as lava, an icy or zap floor, or swamp), into a spell field that hurts (f on the map), into a beam (I, _ or % on the map) in a town where beams don't block steps, or, outside combat, off a ledge into a fall
;

const harmful_step_safe =
	\\In town the party walks in a line, each member stepping onto the tile of the one ahead, so the steps of the members behind the leader count too.
	\\Hovering feet on any party member makes such ground safe, safe travel makes swamp safe, and featherfall makes a fall safe; those steps aren't stopped.
;

const accept_damaging_terrain_property = "\"accept_damaging_terrain\":{\"type\":\"boolean\",\"description\":\"Step " ++
	harmful_step ++ " anyway. Only with a strong reason, such as there being no other way on. Refused when the walk " ++
	"has no such step.\"}";

/// The steps that move and goto don't take without leave_adjacent_enemy.
const free_attack_step =
	\\Unless leave_adjacent_enemy is true, it doesn't take a step that gives an enemy a free attack: in town and combat the game lets each hostile creature next to a moving party member attack it when the step leaves the creature behind, if the creature is on the same level with no wall between and isn't asleep, paralyzed or in a forcecage.
	\\In town the members walking behind the leader count too, and a switch of places gives no free attacks.
	\\Such a first step is refused with the reason, and a walk under way stops before one (stopped: free attack ahead).
;

const leave_adjacent_enemy_property = "\"leave_adjacent_enemy\":{\"type\":\"boolean\",\"description\":\"Take a step " ++
	"that gives an enemy next to a moving party member a free attack anyway. Refused when no step of the walk does.\"}";

const count_property = "\"count\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":100," ++
	"\"description\":\"How many of a stack to move; the rest stay in the slot. Default: the whole slot.\"}";

const tools = [_]Tool{
	.{
		.name = "state",
		.kind = .{ .agent = "state" },
		.description =
			\\Returns the game state as JSON: mode (outdoors, town, combat), screen, area, date, gold, reputation, the number of current quests (the quests tool lists them), the party (HP, SP, conditions, level and skill points, with overloaded when a member carries more than it can), the creatures the game's view shows with their attitude, the open dialog, conversation, shop or targets, and the latest log lines.
			\\
			\\The inventory tool lists the items the party carries, and the map tool draws the map and lists the items on the ground.
			\\screen is normal when the map takes keys and clicks, or else one of: look: choose a target, talk: choose who, talking, shopping, getting items, spell: choose targets, spell: choose a party member, fire: choose a target, first aid: choose a party member, mage spells, priest spells, potion recipes, abilities, character info, help, file menu; a screen the agent doesn't name comes as a number.
			\\The view reaches 8 tiles from the party, or 9 in town and 10 outdoors with the game's larger view.
			\\Every enemy that can go for the party is listed too, even beyond the view.
			\\The game doesn't draw or offer as a target an enemy with in_dark, which a party member's line of sight reaches but which has no light on its tile, or one with out_of_sight, which a wall, or more than 10 tiles, hides from every party member; light shows only the first.
			\\An invisible one, which the game never draws or offers as a target though it attacks, has invisible.
			\\light has turns, the party's light, which the Light spell raises and each turn lowers by 1; in town and in combat in town also radius, the party's light reaching the tiles closer than that to a party member (2 without Light, and up to 9 as turns rise), and lighting: lit, where every tile has light, or dark, drains_light (the party's light runs out faster) or no_light (it goes out each turn), where an underground tile has only the light of lamps and of the party.
			\\underground marks a town the sky doesn't light; elsewhere the sky lights every tile, day and night, and nothing is in the dark.
			\\Positions are [x, y]: x grows to the east and y to the south, so north is y - 1; outdoors they are world coordinates.
		,
		.schema = "{\"type\":\"object\",\"properties\":{" ++
			"\"log_lines\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":69,\"description\":\"Default 12.\"}}}",
	},
	.{
		.name = "inventory",
		.kind = .{ .agent = "inventory" },
		.description =
			\\Lists the items each party member carries, by slot: equipped (0 to 12) and pack (13 to 31), with the pounds carried (weight) and the limit (weight_max), and overloaded when over it.
			\\
			\\An item has its name, charges for a stack or an item with uses, its weight in pounds, identified false until it is identified, cursed when it is, and not_yours when taking it is stealing.
			\\While a shop that buys items is open, each pack item has sell_price, for the whole stack, or sellable false.
			\\Pack slots shift after every change, such as a give, drop or sale.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"pc\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3," ++
			"\"description\":\"Only this party member. Default: every member.\"}}}",
	},
	.{
		.name = "map",
		.kind = .{ .agent = "map" },
		.description = text(
			\\Draws the map around the party as text, with north at the top, and lists the features in view.
			\\
			\\Positions are [x, y] as in the state; position is the party's.
			\\The rows run north to south and are labelled with y; the ruler lines above give the digits of x for each tile column.
			\\Each tile is one character, and the character between two tiles says what separates them.
			\\The map stops at the edges of the town or of the loaded outdoor area, and creatures show only while the party can see them.
			\\
			\\Tiles: 0 to 3 party members; @ the party outdoors; E hostile creature; A allied creature; N other creature; G wandering group; T town or dungeon entrance; b boat and h horses (walk onto them to use them); ! switch or lever; C container (look at it to search); S sign (look at it to read); ^ slope or stairs; v trapdoor (walking onto it opens it); X edge of the town or dungeon (walking onto it leaves); ? special encounter; B magic barrier; w web; c crate and o barrel (both pushable); ╱ and ╲ mirrors, which turn a beam as their slant does on this map; P beam projector; Q energy source; R energy receiver; I, _ and % a beam running north-south, east-west or both, which hurts whoever stands in it each turn; f spell field; x damaging ground; * items on the ground; ~ water; # impassable (wall, rock, boulder, darkness or pit); r road; . open ground; , unexplored; ; open ground that only Far Sight revealed, which the map draws with include_far_sight.
			\\
			\\Between tiles: | and - a wall or fence; D closed door (walk through it to open it); L locked door; d open door; : and = a ledge, whose higher side can't be reached from the lower, while walking off the higher side asks whether to jump; + where walls meet.
			\\A door's entry in features gives the tile it belongs to and its side.
			\\
			\\features names the doors, signs, containers, boats, horses, town entrances (with town_name) and special encounters in view.
			\\A town entrance or special encounter covers a rectangle of tiles, all drawn as T or ?, and a step into the rectangle enters the town or starts the encounter.
			\\features lists each rectangle once, at its centre, with area giving its top left and bottom right corners when it covers more than one tile.
			\\A special encounter over more than 4 tiles, mostly a room with a message on entering, isn't drawn as ?, and features lists it without a symbol; goto keeps out of it all the same.
			\\The map leaves out a special encounter that won't run again: one the game has marked done, or a description of the place that has already shown.
			\\Most others, such as a wheel, a lever or beds, run each time the party steps in.
			\\
			\\In a town and in combat, items lists the items on the ground in the map that the party has seen, each with its position and what inventory gives for an item, and in_reach false when get_items can't pick it up from where the party stands; what lies in a container shows once it has been searched.
			\\
			\\In a town, the map draws only what the party has seen; with include_far_sight it also draws the ground that only Far Sight revealed, with its walls and terrain, its open ground as ;, and its features marked far_sight, though no items or spell fields there, since the party hasn't seen them.
			\\goto and frontiers count that ground as explored either way.
			\\
			\\In a town with beam puzzles, beams has block_steps where the game doesn't let anyone walk into a beam: there move and push don't step into one (stopped: beam ahead) and goto goes around, though a beam that a pushed mirror turns onto the party still hurts until it steps out.
			\\beams lists the pieces in view, each with its position and name: a projector's facing, and powered when an energy source stands on one of its four sides; a mirror's slant and pushable.
			\\paths gives the beams that run over explored tiles in the view, each from a powered projector (starts: unexplored when the party hasn't seen it) as segments with their heading.
			\\The segments cover explored tiles only, so a gap between two of them is unexplored ground.
			\\A beam keeps to its projector's height; over stairs or ground at another height it hurts no one, and the rows don't draw it there.
			\\Each path ends where the beam stops: stops_at, the first tile past it, with stops_on naming a piece or impassable terrain there (on open ground, a wall on the edge between the tiles stops it), or stops unexplored or at the edge of the town.
			\\A beam that reaches an energy receiver turns it into an energy source, which powers the projectors beside it; a beam that reaches a projector breaks it.
			\\
			\\In a town or dungeon, explored says how much of it the party has seen: walkable_tiles counts the tiles of the town proper (inside the X edge) that aren't impassable, and seen how many of those the party has seen.
			\\Solid rock and darkness aren't counted; well below 100 percent, much of the town is still unexplored.
			\\{[frontiers_meaning]s}
		, .{ .frontiers_meaning = frontiers_meaning }),
		.schema = "{\"type\":\"object\",\"properties\":{\"radius\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":20," ++
			"\"description\":\"How many tiles around the party. Default: as far as the game's view reaches, 8, or 9 in " ++
			"town and 10 outdoors with the larger view.\"}," ++
			"\"include_far_sight\":{\"type\":\"boolean\",\"description\":\"In a town, also draw the ground that only " ++
			"Far Sight revealed. Default false.\"}}}",
	},
	.{
		.name = "quests",
		.kind = .{ .agent = "quests" },
		.description =
			\\Lists the party's current quests, as the character info screen shows them under Current Quests.
		,
		.schema = no_arguments,
	},
	.{
		.name = "skills",
		.kind = .{ .agent = "skills" },
		.description =
			\\Lists a party member's skills.
			\\
			\\The trainable ones come under the character screen's headings (attributes, weaponry, magical, useful and special, where a special skill shows once the member has it), each with level, as the game uses it with the bonuses of equipped items and traits and the penalties of statuses, and trained, the level that training raises.
			\\derived gives the skills the game works out from others and that items and traits raise, which can't be trained: Health, Spell Energy, Poison Resistance, Magic Resistance, Willpower, Resist Elements, Item Lore and Rune Reading.
			\\Some count for the whole party, added up: learning a spell where the game teaches it needs the party's total Rune Reading.
			\\Also gives the unspent skill_points, and abilities, the entries the game's abilities list offers the member, with the keys that choose them there.
		,
		.schema = "{\"type\":\"object\",\"properties\":{" ++ pc_property ++ "},\"required\":[\"pc\"]}",
	},
	.{
		.name = "spells",
		.kind = .{ .agent = "spells" },
		.description =
			\\Lists a party member's mage or priest spells, as the character info screen describes them: the level the member knows each at (0 if not known, otherwise 1 to 3); can_cast, whether the member can cast it now, with enough spell points and skill, in this place, outside an antimagic field, without encumbering armour for a mage spell stronger than Slow, with a soul crystal where the spell needs one, and for Return Life with Balm of Life on someone in the party and a party member it can raise; cost, the spell points it takes; aim, what it is aimed at (creatures, party_member or dead_party_member; left out for a spell with no target); targets, how many it is aimed at, which for some spells on creatures grows with the member's spell power and the level they know the spell at (left out for a spell with no aim or one the member doesn't know); the Mage Spells or Priest Spells skill needed to cast it; when it can be cast; and its description.
		,
		.schema = "{\"type\":\"object\",\"properties\":{" ++ pc_property ++ "," ++
			"\"kind\":{\"type\":\"string\",\"enum\":[\"mage\",\"priest\"]}," ++
			"\"include_uncastable\":{\"type\":\"boolean\",\"description\":\"Also list the spells the member can't cast " ++
			"now, unknown ones included. false lists only the spells the member can cast now.\"}}," ++
			"\"required\":[\"pc\",\"kind\",\"include_uncastable\"]}",
	},
	.{
		.name = "move",
		.kind = .{ .agent = "move" },
		.description = text(
			\\Moves the party one or more steps in a compass direction: n (y - 1), s (y + 1), e (x + 1), w (x - 1), or a diagonal.
			\\
			\\Each step waits until the game has finished with it.
			\\Stops early when the party is blocked, when the mode changes (for example when combat starts) or when a dialog opens.
			\\A step into a special encounter opens its dialog before the party moves (stopped: dialog opened, with moved 0), and the answer decides whether the party then takes the step; leaving often lets it.
			\\A step into a closed door opens it and leaves the party where it was (stopped: door opened), whether the door is on the tile ahead or on the party's own tile; the next step goes through.
			\\In town mode it doesn't take a step while {[enemy_stop]s} (stopped: enemies near), unless ignore_enemies is true.
			\\Unless accept_damaging_terrain is true, it doesn't step {[harmful_step]s}: such a first step is refused with the reason, and a walk under way stops before one (stopped: damaging terrain ahead).
			\\{[harmful_step_safe]s}
			\\{[free_attack_step]s}
			\\It doesn't walk into a crate, barrel or mirror, which would push it: such a first step is refused, and a walk under way stops before one (stopped: crate ahead, barrel ahead or mirror ahead); use push.
			\\In the same way it doesn't walk into a beam where beams block steps (stopped: beam ahead).
			\\Returns the number of steps taken, why it stopped, the enemies ({[enemies_meaning]s}, or outdoors the wandering groups the view shows; left out when there are none), in town explored as the map tool gives it, frontiers as the map tool gives them, the new position and the new message log lines.
		, .{ .enemy_stop = enemy_stop, .harmful_step = harmful_step, .harmful_step_safe = harmful_step_safe, .free_attack_step = free_attack_step, .enemies_meaning = enemies_meaning }),
		.schema = "{\"type\":\"object\",\"properties\":{" ++
			"\"direction\":{\"type\":\"string\",\"enum\":[\"n\",\"ne\",\"e\",\"se\",\"s\",\"sw\",\"w\",\"nw\"]}," ++
			"\"steps\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":64,\"description\":\"Default 1.\"}," ++ ignore_enemies_property ++ "," ++
			accept_damaging_terrain_property ++ "," ++ leave_adjacent_enemy_property ++ "}," ++
			"\"required\":[\"direction\"]}",
	},
	.{
		.name = "push",
		.kind = .{ .agent = "push" },
		.description = text(
			\\Pushes the crate, barrel or mirror next to the party in a compass direction one tile on.
			\\
			\\After a crate or barrel the party steps into the tile it left; after a mirror the party stays where it was, as in the game.
			\\times repeats the push on the same object, and before each push of a mirror after the first, the party steps into the tile the mirror left, which a beam may now run through (stopped: beam ahead where beams block steps).
			\\The object goes straight on unless something blocks the tile beyond: then the game puts it on a free tile next to it, chosen at random, or on the party's tile, and push stops (stopped: blocked beyond).
			\\It refuses to push an object into water or a pit, where the game destroys it.
			\\The party's steps follow the rules of move: a step isn't taken {[harmful_step]s}, or when it gives an enemy a free attack (stopped: damaging terrain ahead, free attack ahead), and in town mode no push is made while {[enemy_stop]s} (stopped: enemies near), unless ignore_enemies is true.
			\\A first push that can't be made is refused with the reason.
			\\It also stops when a message other than the push's own appears, when the mode changes or a dialog opens.
			\\Returns pushed, each push with the object, from and to (or destroyed), moved, the party's steps, why it stopped, the new position and the new message log lines.
		, .{ .harmful_step = harmful_step, .enemy_stop = enemy_stop }),
		.schema = "{\"type\":\"object\",\"properties\":{" ++
			"\"direction\":{\"type\":\"string\",\"enum\":[\"n\",\"ne\",\"e\",\"se\",\"s\",\"sw\",\"w\",\"nw\"]}," ++
			"\"times\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":64,\"description\":\"Default 1.\"}," ++
			ignore_enemies_property ++ "}," ++
			"\"required\":[\"direction\"]}",
	},
	.{
		.name = "goto",
		.kind = .{ .agent = "goto" },
		.description = text(
			\\Walks the party to a position in the current town, or anywhere in the outdoor world, by the shortest route over tiles it has explored, opening closed doors on the way.
			\\
			\\Outdoors the game keeps only a 96 by 96 area around the party loaded, and loads the sections ahead once the party is within 9 tiles of its edge; for a position beyond it, or not yet explored, goto heads for the explored ground nearest the position and goes on as more loads, with distance_left giving the straight distance meanwhile, and stops with stopped: no closer route where the explored ground comes no nearer.
			\\It keeps off damaging ground, spell fields, objects, trapdoors, creatures, the town's edge (X on the map, which leaves the town) and, outdoors, town entrances and wandering groups, unless the position is one of them; it never jumps off a ledge.
			\\Outdoors it also keeps off the 8 tiles around a wandering group, where the game starts the group's encounter after every step, unless the position is one of them or the way around is about 30 steps longer; a group that moves can still reach the party.
			\\A position with a crate, barrel or mirror is refused, since walking into it would push it; use push.
			\\A position on ground that hurts or in a spell field that hurts needs accept_damaging_terrain, and so do members walking behind the leader on such ground: without it, the walk stops before that step (stopped: damaging terrain ahead), or is refused with the reason when it is the first.
			\\{[harmful_step_safe]s}
			\\{[free_attack_step]s}
			\\It steps into a special encounter's rectangle only when the position is inside it, or when the way around is about 30 steps longer or there is none; that includes larger rectangles that the map doesn't draw as ?, such as the one on a portal's dais.
			\\The game starts a special encounter when a step enters its rectangle from outside, so steps within one or out of it start nothing.
			\\It stops when it arrives, when the mode changes (combat, a town entered), when a dialog or screen opens, in town when {[enemy_stop]s} (before the first step too, unless ignore_enemies is true), when a message appears, or when the way is blocked; stopped says which, and steps_left how far the position still is.
			\\enemies lists {[enemies_meaning]s}, or outdoors the wandering groups the view shows, and is left out when there are none; in town, explored is as the map tool gives it; frontiers is as the map tool gives it.
			\\Not in combat or in a boat.
		, .{ .harmful_step_safe = harmful_step_safe, .free_attack_step = free_attack_step, .enemy_stop = enemy_stop, .enemies_meaning = enemies_meaning }),
		.schema = "{\"type\":\"object\",\"properties\":{\"position\":{\"type\":\"array\",\"items\":{\"type\":\"integer\"}," ++
			"\"minItems\":2,\"maxItems\":2,\"description\":\"[x, y] as the state gives positions.\"}," ++
			"\"steps\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":250,\"description\":\"The most steps to take. Default 100.\"}," ++
			ignore_enemies_property ++ "," ++ accept_damaging_terrain_property ++ "," ++ leave_adjacent_enemy_property ++ "}," ++
			"\"required\":[\"position\"]}",
	},
	.{
		.name = "press",
		.kind = .{ .agent = "keys" },
		.description = text(
			\\Presses keys in the game one at a time, waiting after each until the game is ready for input again, so no key is dropped.
			\\
			\\Keys go to the open game dialog if there is one.
			\\Key names: one character ("g", "1", "?"), left, right, up, down, escape, enter, space, tab, backspace, numpad0 to numpad9, f1 to f12, each with optional ctrl+ or shift+ prefixes (ctrl+s saves the game).
			\\In an outdoor combat with items on the ground, e is refused unless skip_outdoor_loot is true, because ending the combat loses those items; pick them up with get_items first.
			\\skip_outdoor_loot is refused when no items would be left behind.
			\\In combat, d (defend) ends the acting party member's turn, so it is refused while that member has action points left and an enemy is adjacent, or a missile is ready and an enemy is in missile range, unless skip_attack_and_defend is true; that flag is refused otherwise.
			\\Outside combat, a key that chooses a buff from the open spell or abilities list is refused, and the keys before it stay pressed.
			\\escape with nothing open for it to close (no dialog, screen, target, wait or item on the mouse cursor) is refused the same way, since on the map it only opens the file menu.
			\\{[buffs]s}
			\\{[combat_turns]s}
		, .{ .buffs = buffs, .combat_turns = combat_turns }),
		.schema = "{\"type\":\"object\",\"properties\":{\"keys\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}," ++
			"\"minItems\":1,\"maxItems\":64},\"skip_outdoor_loot\":{\"type\":\"boolean\",\"description\":\"End an " ++
			"outdoor combat with e even though items lie on the ground, which are then lost. Only accepted when " ++
			"that is the case.\"},\"skip_attack_and_defend\":{\"type\":\"boolean\",\"description\":\"Defend with d " ++
			"even though the acting party member could still attack. Only accepted when that is the case.\"}}," ++
			"\"required\":[\"keys\"]}",
	},
	.{
		.name = "choose",
		.kind = .{ .agent = "choose" },
		.description =
			\\Answers the open dialog (a button by its number or part of its label) or the conversation (an option by its number or part of its text).
			\\
			\\For a dialog with a text box (text_field in the state), text fills the box and confirms it.
			\\The result shows what the game shows next.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"option\":{\"type\":\"integer\",\"minimum\":1}," ++
			"\"label\":{\"type\":\"string\"},\"text\":{\"type\":\"string\",\"description\":\"What to type into " ++
			"the dialog's text box.\"}}}",
	},
	.{
		.name = "look",
		.kind = .{ .agent = "look" },
		.description =
			\\Writes to the log what is on a tile: "You look at [x,y] and see:", then any creatures, party members, items, crates, webs, blood stains, bones or rubble, and the terrain.
			\\
			\\Takes a creature id from the state or a position, on a tile the view draws now.
			\\Outdoors, a tile of a town or dungeon entrance also returns town_entrance, town_name and town (the town's number).
			\\It only reports the tile it is given: to find where a place or an object is, read map and automap.
			\\
			\\Tiles that the game's Look command accepts go through that command; for other tiles the result has described: true.
			\\Look accepts tiles within 8 that a party member can see into, with light on them, holding a sign or obelisk, a container (box, desk, dresser, bookshelf, sacks, pots, cart, sarcophagus, body, beehive oven), an open door or fence gate, or a fence, pile of wood, pillar, altar, potted plant, statue, cauldron, pot of coals or watchtower; in town and combat also a creature that isn't a party member, items on the ground, or a crate, barrel, web, magic barrier or ╱ mirror (not ╲); outdoors also the party's own tile or a wandering group.
			\\On such a tile next to a party member, outside combat, Look also searches a container, crate or barrel, reads a sign, clears a web, or closes an open door or gate.
			\\A sign further away isn't read.
		,
		.schema = target_arguments,
	},
	.{
		.name = "talk",
		.kind = .{ .agent = "talk" },
		.description =
			\\Starts a conversation with a creature in town, by its id from the state or its position.
			\\
			\\The result has the conversation: what is said and the numbered options for choose.
			\\Escape (press) ends it.
		,
		.schema = target_arguments,
	},
	.{
		.name = "attack",
		.kind = .{ .agent = "attack" },
		.description = text(
			\\Attacks a creature next to the attacker with the equipped melee weapon, the way the game does: by moving into it.
			\\
			\\In combat the attacker is the party member whose turn it is; in town it is the leader.
			\\Returns the log with the hits and, in combat, whose turn it is now (the monsters may have acted in between).
			\\Refuses creatures that aren't hostile unless force is true.
			\\{[combat_turns]s}
		, .{ .combat_turns = combat_turns }),
		.schema = "{\"type\":\"object\",\"properties\":{\"creature\":{\"type\":\"integer\",\"description\":\"Creature id " ++
			"from the state.\"},\"force\":{\"type\":\"boolean\"}},\"required\":[\"creature\"]}",
	},
	.{
		.name = "fire",
		.kind = .{ .agent = "fire" },
		.description = text(
			\\In combat, the acting party member shoots or throws the equipped missile weapon at a creature, by its id from the state or its position.
			\\
			\\Missiles reach creatures up to distance 8, with a clear line of fire.
			\\{[combat_turns]s}
		, .{ .combat_turns = combat_turns }),
		.schema = target_arguments,
	},
	.{
		.name = "cast",
		.kind = .{ .agent = "cast" },
		.description = text(
			\\Casts a spell.
			\\
			\\Outside combat the caster becomes the active party member; in combat the acting party member casts.
			\\Give targets for spells on creatures, or target_pc for spells on a party member.
			\\The spells tool lists the spells a party member can cast.
			\\{[buffs]s}
			\\{[combat_turns]s}
		, .{ .buffs = buffs, .combat_turns = combat_turns }),
		.schema = "{\"type\":\"object\",\"properties\":{\"kind\":{\"type\":\"string\",\"enum\":[\"mage\",\"priest\"]}," ++
			"\"spell\":{\"type\":\"string\",\"description\":\"Spell name, such as Bolt of Fire or Healing.\"}," ++
			"\"caster\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3},\"targets\":{\"type\":\"array\"," ++
			"\"items\":{\"type\":\"integer\"},\"description\":\"Creature ids.\"},\"target_pc\":{\"type\":\"integer\"," ++
			"\"minimum\":0,\"maximum\":3}},\"required\":[\"kind\",\"spell\"]}",
	},
	.{
		.name = "get_items",
		.kind = .{ .agent = "get_items" },
		.description =
			\\Picks up items within reach, like the game's Get command, into the active party member's pack, from every page of the game's Get window.
			\\
			\\Without names it takes everything that is yours to take; items marked not_yours are left unless steal is true (taking them in sight of their owner turns the town hostile).
			\\It stops at the first item the game refuses because the pack is full (stopped: pack full).
			\\The result's left_behind lists what is still within reach afterwards.
			\\With preview it takes nothing and lists everything within reach in items.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"names\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}," ++
			"\"description\":\"Parts of item names to take.\"},\"steal\":{\"type\":\"boolean\"}," ++
			"\"preview\":{\"type\":\"boolean\",\"description\":\"List the items within reach without taking any.\"}}}",
	},
	.{
		.name = "click",
		.kind = .{ .agent = "click" },
		.description =
			\\Clicks a point in the game.
			\\
			\\x and y are in the game's own coordinates: 0 to 799 and 0 to 599 in the main window, or the dialog's client area when window is "dialog".
			\\Use the other tools where they cover what you need.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"x\":{\"type\":\"integer\",\"minimum\":0}," ++
			"\"y\":{\"type\":\"integer\",\"minimum\":0},\"window\":{\"type\":\"string\",\"enum\":[\"main\",\"dialog\"]}," ++
			"\"button\":{\"type\":\"string\",\"enum\":[\"left\",\"right\"]}},\"required\":[\"x\",\"y\"]}",
	},
	.{
		.name = "scroll",
		.kind = .{ .agent = "scroll" },
		.description =
			\\Scrolls a list as the mouse wheel does: the message log, the inventory, a shop, or a list on the Character Info screen.
			\\
			\\Clicking a scrollbar doesn't scroll.
			\\x and y are a point on the list's rows or on its scrollbar, in the coordinates click takes.
			\\The result's scroll has the list's new position (0 at the top) and its maximum.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"x\":{\"type\":\"integer\",\"minimum\":0}," ++
			"\"y\":{\"type\":\"integer\",\"minimum\":0},\"lines\":{\"type\":\"integer\",\"minimum\":-100," ++
			"\"maximum\":100,\"description\":\"Rows to move; positive scrolls down.\"}},\"required\":[\"x\",\"y\",\"lines\"]}",
	},
	.{
		.name = "wait",
		.kind = .{ .agent = "wait" },
		.description =
			\\Waits until the game is ready for input, then returns the mode, the position and the message log lines written since the call started.
		,
		.schema = no_arguments,
	},
	.{
		.name = "equip",
		.kind = .{ .agent = "equip" },
		.description =
			\\Equips an item from a party member's pack.
			\\
			\\An item already in that body position goes back to the pack.
			\\In town and combat this takes a turn, as in the game.
		,
		.schema = item_arguments,
	},
	.{
		.name = "unequip",
		.kind = .{ .agent = "unequip" },
		.description =
			\\Takes off an equipped item and puts it in the pack.
		,
		.schema = item_arguments,
	},
	.{
		.name = "give",
		.kind = .{ .agent = "give" },
		.description =
			\\Gives an item to another party member, or part of a stack.
			\\
			\\In combat the two must stand next to each other, and it costs an action point.
			\\For a stack, the result's note says how many moved.
		,
		.schema = "{\"type\":\"object\",\"properties\":{" ++ pc_property ++ "," ++ slot_property ++ "," ++ item_property ++
			",\"to\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3,\"description\":\"The party member who receives the " ++
			"item.\"}," ++ count_property ++ "},\"required\":[\"pc\",\"slot\",\"item\",\"to\"]}",
	},
	.{
		.name = "drop",
		.kind = .{ .agent = "drop" },
		.description =
			\\Drops an item, or part of a stack, on the party member's tile, in town or combat.
			\\
			\\Refused outdoors, where the game destroys dropped items, and for the Orb of Thralni, a quest item.
			\\For a stack, the result's note says how many moved.
		,
		.schema = "{\"type\":\"object\",\"properties\":{" ++ pc_property ++ "," ++ slot_property ++ "," ++ item_property ++ "," ++
			count_property ++ "},\"required\":[\"pc\",\"slot\",\"item\"]}",
	},
	.{
		.name = "use_item",
		.kind = .{ .agent = "use" },
		.description = text(
			\\Uses an item from the pack, like its use button: potions, food, candles, scrolls and wands.
			\\
			\\A scroll or wand that needs a target leaves the game waiting for one; answer with press (party member numbers, target letters, space or escape).
			\\{[buffs]s}
		, .{ .buffs = buffs }),
		.schema = item_arguments,
	},
	.{
		.name = "brew",
		.kind = .{ .agent = "brew" },
		.description =
			\\Lists the potions the party can make, or with potion, makes one from the party's ingredients.
			\\
			\\The list has the recipes the party knows, or with include_unknown every recipe, those it doesn't know with known false.
			\\Each has the potion's description, min_skill (the Potion Making it needs), its ingredients with how many the living party members have between them, and can_make, how many potions those are enough for: 0 when the party doesn't know the recipe or pc lacks the skill.
			\\item gives the potion's name in the pack where it differs, such as Haste Potion for the Hasting Potion; potion takes either name.
			\\chance is the percent chance that pc succeeds: 50 at min_skill and 8 more for each level above it.
			\\Making a potion uses up one of each ingredient, also when it fails (made false), and makes pc the active party member.
			\\The potion goes into pc's pack, which needs a free slot even when the potion would stack, or on the ground when pc can't carry it.
			\\Potions can only be made outside combat.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"potion\":{\"type\":\"string\",\"description\":\"The potion to " ++
			"make, by name. Without it, brew lists the potions.\"},\"pc\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3," ++
			"\"description\":\"The party member who makes it. Default: the one with the most Potion Making.\"}," ++
			"\"include_unknown\":{\"type\":\"boolean\",\"description\":\"Also list the recipes the party doesn't know. " ++
			"Default false.\"}}}",
	},
	.{
		.name = "select",
		.kind = .{ .agent = "select" },
		.description =
			\\Makes a party member the active one: the first to try spells and getting items, and the shopper.
		,
		.schema = "{\"type\":\"object\",\"properties\":{" ++ pc_property ++ "},\"required\":[\"pc\"]}",
	},
	.{
		.name = "switch_places",
		.kind = .{ .agent = "switch_places" },
		.description =
			\\Swaps two party members' places in the marching order.
			\\
			\\Not in combat.
		,
		.schema = "{\"type\":\"object\",\"properties\":{" ++ pc_property ++ ",\"with\":{\"type\":\"integer\",\"minimum\":0," ++
			"\"maximum\":3}},\"required\":[\"pc\",\"with\"]}",
	},
	.{
		.name = "train",
		.kind = .{ .agent = "train" },
		.description =
			\\Buys levels of a skill with skill points and gold.
			\\
			\\Only works in a training hall.
		,
		.schema = "{\"type\":\"object\",\"properties\":{" ++ pc_property ++ ",\"skill\":{\"type\":\"string\"," ++
			"\"description\":\"Skill name, such as Melee Weapons or Mage Spells.\"},\"levels\":{\"type\":\"integer\"," ++
			"\"minimum\":1,\"maximum\":20,\"description\":\"Default 1.\"}},\"required\":[\"pc\",\"skill\"]}",
	},
	.{
		.name = "buy",
		.kind = .{ .agent = "buy" },
		.description =
			\\Buys an entry from the open shop (items, spells, recipes, training or healing).
			\\
			\\The state lists the entries with their prices when a shop is open; a spell entry also has the level the shopper knows the spell at.
			\\The result says how much gold was paid, with the shop's own line (message) and the party's gold afterwards, and for a spell which level the shopper learned.
			\\When the shop refuses, for example for a skill above the level it teaches, buy fails with the shop's line as the reason.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"entry\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":29}," ++
			"\"pc\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":3,\"description\":\"Who buys. Default: the " ++
			"active party member. Changing the shopper can change the entries.\"}},\"required\":[\"entry\"]}",
	},
	.{
		.name = "sell",
		.kind = .{ .agent = "sell" },
		.description =
			\\Sells an identified, uncursed item from a pack to the open shop, if the shop buys items.
			\\
			\\inventory gives each pack item's sell_price while such a shop is open; the price is for the whole stack.
			\\The result has the party's gold and the seller's pack after the sale, because the items after the sold one move up a slot.
			\\A party can't have more than 30,000 gold (15,000 without this project's ddraw.dll) and the game drops the rest, so sell is refused when the price would take the party's gold over that.
			\\Refused for the Orb of Thralni, a quest item.
		,
		.schema = item_arguments,
	},
	.{
		.name = "identify",
		.kind = .{ .agent = "identify" },
		.description =
			\\Pays the fee to identify an item, after choosing the identification service in a conversation.
			\\
			\\Works on the active party member's pack.
		,
		.schema = item_arguments,
	},
	.{
		.name = "leave_shop",
		.kind = .{ .agent = "leave_shop" },
		.description =
			\\Leaves the open shop, like its Done button.
		,
		.schema = no_arguments,
	},
	.{
		.name = "save",
		.kind = .{ .agent = "save" },
		.description =
			\\Saves the game.
			\\
			\\Without a path it overwrites the file the game last loaded or saved, like Ctrl+S; with a path it saves to that file instead, like Save As, and later saves go there.
			\\Returns the file.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"," ++
			"\"description\":\"Absolute path of a .sav file to save to.\"}}}",
	},
	.{
		.name = "load",
		.kind = .{ .agent = "load" },
		.description =
			\\Loads a saved game from a file.
			\\
			\\If the game asks to confirm first, the result has dialog_open true; answer the dialog with press.
			\\On the death screen, after the whole party has died, it presses the screen's Restore, which loads the file and closes the screen.
			\\Under any other dialog of a game in progress it is refused, since the game would still wait for that dialog's answer; answer it with choose first.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"," ++
			"\"description\":\"Absolute path of a .sav file.\"}},\"required\":[\"path\"]}",
	},
	.{
		.name = "screenshot",
		.kind = .window_screenshot,
		.description =
			\\Returns a picture of the game window and its open dialogs.
			\\
			\\The game doesn't need to be in front.
			\\The state tool is the reliable source for positions and walls; use the picture for context.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"max_width\":{\"type\":\"integer\",\"minimum\":200," ++
			"\"maximum\":3000,\"description\":\"Scales the picture down to this width. Default 800.\"}}}",
	},
	.{
		.name = "automap",
		.kind = .{ .picture = .{ .op = "automap", .tile_pixels = 4 } },
		.description =
			\\Returns the game's AutoMap as a picture, drawn by the game itself without showing it on screen: the explored part of the town, or of the outdoors around the party, 4 pixels per tile before scaling.
			\\
			\\The text part gives the party's position and the area, and in a town or dungeon explored, as the map tool gives it.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"scale\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":4," ++
			"\"description\":\"Pixels per AutoMap pixel. Default 2.\"}}}",
	},
	.{
		.name = "terrain",
		.kind = .{ .picture = .{ .op = "terrain" } },
		.description =
			\\Returns the terrain area, the part of the screen that shows the party and what is around it, as the game last drew it: 496 by 376 game pixels before scaling, without the rest of the window.
			\\
			\\Use it to look closer than a screenshot shows.
			\\The text part gives the party's position and the area.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"scale\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":4," ++
			"\"description\":\"Pixels per game pixel. Default 2.\"}}}",
	},
	.{
		.name = "launch",
		.kind = .launch,
		.description =
			\\Starts Avernum 3 from executable, or takes the game already running from there, and keeps the server to that game's process, so that the agent never goes into another game, such as a copy. Returns the process id.
			\\
			\\With pid, keeps the server to the game already running in that process.
			\\Without launch, the server keeps to the first game it finds, preferring one started from the default executable. Once the game exits, the server takes a game started again from the same executable, and no other.
		,
		.schema = "{\"type\":\"object\",\"properties\":{\"executable\":{\"type\":\"string\"," ++
			"\"description\":\"Path of Avernum 3.exe. Default: " ++ "C:\\\\GOG Games\\\\Avernum 3\\\\Avernum 3.exe" ++ ".\"}," ++
			"\"pid\":{\"type\":\"integer\",\"description\":\"Process id of a running game, in place of executable.\"}}}",
	},
	.{
		.name = "watch",
		.kind = .watch,
		.description = watch.description(text(
			\\{[log_event]s}
			\\{[common_events]s}
			\\dialog and conversation (what the game shows, with its text as state gives it, but without the buttons or options, which the person playing answers and state gives),
			\\chose (a dialog button or conversation option picked, by the player or by choose, but not a plain OK, Done, Leave or Cancel or a button without a label; it comes before what it led to),
			\\conversation_ended (the conversation closing, by an option, the end button or escape),
			\\shop (a shop opening: its title, who is shopping, and what it sells, with prices in gold),
			\\shop_changed (what changed in the open shop: another shopper, entries no longer for sale, such as one that sold out, new entries, and changed prices),
			\\purchase (gold spent while a shop is open: who bought what for how much, and the shop's line when it says more than that an item was bought),
			\\sale (gold gained while a shop is open: who sold what for how much; the game itself says nothing of a sale),
			\\shop_message (the shop's line changing with no gold spent, such as a refusal: "Not enough cash."),
			\\inventory (what happened to the party's items that the log doesn't say or tells as a find: who used up an item from a pack, such as a potion drunk, which the log's "Use:" line leaves out; who gave an item to whom and who unequipped one, in place of the log's find line ("gets"), which watch leaves out for them; who equipped an item; who dropped one, unless the log says so ("Garrick puts Bread on the floor."), and who threw one away outdoors, where a drop loses it. These come from the game's item routines as they run: an item on the cursor counts only where it lands, and putting it back counts as nothing. Ammunition and other items used up from an equipped slot aren't counted),
			\\training (skill levels bought in one visit to a training hall, which can train several members, as the character screen closes with Done: who trained which skills from which trained level to which, with the level and its bonuses where they differ, as the screen shows it, each member's skill points left, and the gold paid and left; levels bought and given back in one visit don't count),
			\\identified (an item identified for a fee, by the service a conversation offers: whose it is, its name before and after, the fee and the gold left; what Item Lore identifies comes in the log as "(Item Lore identifies ...)"),
			\\party (a party member's status changing, such as dying),
			\\beams (in a beam puzzle, on tiles the party has seen: mirror_moved, from and to, or mirrors_removed and mirrors_added; changed, pieces that turned into others, such as a receiver charged into an energy source or a broken projector; paths, the beams whose path changed, as map gives them; and stopped, the projectors that no longer fire),
			\\{[last_events]s}
			\\area also has town when the party enters a town, and left_town when it leaves one for the outdoors; the log leaves out the game's "Now entering:" line, which says the same.
		, .{ .log_event = watch.log_event, .common_events = watch.common_events, .last_events = watch.last_events }),
			\\mode, area, position, each member's health and spell points, the party's gold, the date, which a result also gives as each day begins, and in combat the acting member and the enemies' names.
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
		.schema = no_arguments,
	},
};
