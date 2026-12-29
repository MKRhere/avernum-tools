/*
 * Addresses and record layouts in Avernum 3.exe (Windows, 2002, GOG).
 *
 * The executable has no relocations applied: it always loads at 0x400000, so
 * its globals have fixed addresses. check_game() in agent.c compares a few
 * code bytes before the agent touches anything.
 */
#ifndef GAME_H
#define GAME_H

#include <stdint.h>
#include <string.h>

#define GAME_BYTE(address) (*(volatile uint8_t *)(address))
#define GAME_I16(address) (*(volatile int16_t *)(address))
#define GAME_U32(address) (*(volatile uint32_t *)(address))

/* The import address table entry of GetMessageA. */
#define IAT_GET_MESSAGE_A 0xBEE450u

/* The call to GetMessageA in the main loop: call dword ptr [0xBEE450]. */
#define MAIN_LOOP_CALL 0x4088B0u

#define MAIN_WINDOW 0xC5C980u
/* The main window's DC, which the game draws the screen to. */
#define WINDOW_DC 0xC5C97Cu
/* The window procedure of the main window and the dialogs, before any subclassing. */
#define WINDOW_PROC 0x4089A0u

/*
 * The WM_KEYDOWN handler ignores a key while this is set, and sets it after
 * each key. A timer clears it, so quick keys are dropped.
 */
#define KEY_HELD 0xC8B73Du
/* Set once a game has started; the window procedure ignores input before that. */
#define GAME_STARTED 0xC8B726u
/* Set while a modal dialog loop runs (0x423FD8). */
#define MODAL_LOOP 0xC8AEE9u

/* void save_game(short ask_for_name): 0 saves to SAVE_PATH, 1 asks for a file name first (Save As). */
#define SAVE_GAME 0x4257C0u
/* void load_game(void): may ask to confirm, then asks for a file and loads it. */
#define LOAD_GAME 0x424EC0u
/* char[0x400]: the file the game last loaded or saved, which Save writes to. */
#define SAVE_PATH 0x4B8F3Cu
#define SAVE_PATH_SIZE 0x400

/* i16: 10 outdoors, 20 town, 30 combat; below 10 the title screen and party creation. */
#define MODE 0xC7B970u
#define MODE_OUTDOORS 10
#define MODE_TOWN 20
#define MODE_COMBAT 30
/* i16: how the main window takes keys and clicks: the map, a targeting step, or a screen over the map. */
#define SCREEN 0xC6C3EE
#define SCREEN_NORMAL 0
#define SCREEN_LOOK 1
#define SCREEN_TALK_TARGET 2
#define SCREEN_TALK 3
#define SCREEN_SPELL_TARGET 4
#define SCREEN_SHOP 5
#define SCREEN_MAGE_SPELLS 6
#define SCREEN_POTIONS 7
#define SCREEN_GET_ITEMS 8
#define SCREEN_CHARACTER 13
#define SCREEN_HELP 14
#define SCREEN_ABILITIES 16
#define SCREEN_CHOOSE_PC 17
#define SCREEN_FIRE_TARGET 18
#define SCREEN_FIRST_AID 19
#define SCREEN_PRIEST_SPELLS 20
#define SCREEN_FILE_MENU 21
/* i32: the party's age in turns, which is the game's clock. Saved with the game. */
#define PARTY_AGE 0xC5CA94u
/* i16: the active party member, whose inventory is shown and who shops. */
#define ACTIVE_PC 0xC6DD7Cu
/* i16: the creature whose turn it is in combat, -1 otherwise. */
#define COMBAT_ACTIVE 0xC89568u
/* i16: the current town. */
#define TOWN_NUMBER 0xC64A78u
/* i16: 0..GOLD_LIMIT. */
#define GOLD 0xC5CA98u
/* i32: the most gold a party can have, as the game's code for a sale has it (push 15000 at 0x4946A4), which the windowing DLL changes to 30000. */
#define GOLD_LIMIT 0x4946A5u
/* i16: 0..100. */
#define REPUTATION 0xC5CA9Cu
/* u8[100]: 1 for a current quest; its text is string resource QUEST_NAMES + its number. */
#define QUESTS 0xC65F8Cu
#define QUEST_COUNT 100
#define QUEST_NAMES 600
/* 4 jobs taken under Work For Hire, 12 bytes apart; the i16 is above 0 while one is open. */
#define JOBS 0xC64CD6u
#define JOB_COUNT 4
#define JOB_SIZE 12
/* String resources: the word for the reputation, at REPUTATION_NAMES + reputation / 6. */
#define REPUTATION_NAMES 1600
/* i16: the inventory page: 0 normal, 2 identify, 3..5 sell. */
#define INVENTORY_PAGE 0xC6C352u
#define INVENTORY_PAGE_IDENTIFY 2
/* i16: the fee of the identification service. */
#define IDENTIFY_FEE 0xC6C390u

/* The return address of the main loop's call to GetMessageA. */
#define MAIN_LOOP_RETURN 0x4088B6u

/* The party's position in town: x, y bytes. */
#define TOWN_POSITION 0xC6C476u

/* Creature records: the party is 0 to 3 (4 and 5 unused), town creatures from 6. */
#define CREATURES 0xC1BF70u
#define CREATURE_SIZE 0x3D0u
#define CREATURE_COUNT 120
#define PARTY_SIZE 4
#define FIRST_TOWN_CREATURE 6

/* i16: 0 absent, 1 alive, 2 dead, 3 dust, 4 stone. */
#define CREATURE_STATUS 0x000
#define STATUS_DEAD 2
#define STATUS_DUST 3
#define STATUS_STONE 4
#define CREATURE_NAME 0x002
#define CREATURE_NAME_SIZE 20
/* i16[50]: skills with traits and items applied. */
#define CREATURE_SKILLS 0x016
/* i16[50]: trained skill levels. */
#define CREATURE_BASE_SKILLS 0x07A
#define CREATURE_HP_MAX 0x0DE
#define CREATURE_HP 0x0E0
#define CREATURE_SP_MAX 0x0E2
#define CREATURE_SP 0x0E4
/* i32 */
#define CREATURE_EXPERIENCE 0x0E8
#define CREATURE_SKILL_POINTS 0x0EC
#define CREATURE_LEVEL 0x0F0
/* i16: above 0, the creature is in a forcecage and can't use its inventory. */
#define CREATURE_FORCECAGE 0x12C
#define CREATURE_ITEMS 0x138
#define CREATURE_ITEM_SIZE 10
#define CREATURE_ITEM_COUNT 32
/* Slots 0..12 are equipped, one per body position; 13..31 are the pack, kept sorted and without gaps. */
#define FIRST_PACK_SLOT 13
/* u8[20] each: spell levels, 0 = unknown, up to 3. */
#define CREATURE_MAGE_SPELLS 0x278
#define CREATURE_PRIEST_SPELLS 0x28C
#define SPELL_COUNT 20

/*
 * Spells as the Character Info screen describes them (0x462160). u8[20] by
 * spell: the Mage Spells or Priest Spells skill needed to cast it, and which
 * of the strings SPELL_PLACES + 0..5 says where it can be cast.
 */
#define MAGE_SPELL_SKILLS 0x4C85F8u
#define PRIEST_SPELL_SKILLS 0x4C860Cu
#define MAGE_SPELL_PLACES 0x4C8620u
#define PRIEST_SPELL_PLACES 0x4C8634u
/* u8[20] by spell: the spell points it costs, whatever the level the caster knows it at (0x414342). */
#define MAGE_SPELL_COSTS 0x4C85D0u
#define PRIEST_SPELL_COSTS 0x4C85E4u
/*
 * u8[25] for mage spells, then u8[25] for priest spells: what a spell is
 * aimed at, one of the AIM_ values (0x482330). Haste, mage spell 4, needs no
 * target at level 3.
 */
#define SPELL_AIMS 0x4C8648u
#define SPELL_AIM_ROW 25
#define AIM_NONE 0
#define AIM_PARTY_MEMBER 1
#define AIM_DEAD_PARTY_MEMBER 2
#define AIM_CREATURES 3
/* u8: the party has a soul crystal, which mage spells 11 and 12 need (0x4927B0). */
#define SOUL_CRYSTAL 0xC64864u
/* The priest spell that needs Balm of Life. */
#define RETURN_LIFE 16
/* u8 in a creature: above 0, encumbering armour doesn't stop its mage spells, and its spell power is higher (0x414480). */
#define CREATURE_ARMOR_CASTER 0x2A7
/* String resources: spell names and descriptions, mage from 1801 and 1841, priest from 2101 and 2141. */
#define MAGE_SPELL_NAMES 1801
#define MAGE_SPELL_DESCRIPTIONS 1841
#define PRIEST_SPELL_NAMES 2101
#define PRIEST_SPELL_DESCRIPTIONS 2141
#define SPELL_PLACES 1864
/* i16: action points in combat. */
#define CREATURE_ACTION_POINTS 0x2CE
#define CREATURE_POSITION 0x2DA
#define CREATURE_SPEECH_1 0x380
#define CREATURE_SPEECH_2 0x3A8
#define CREATURE_SPEECH_SIZE 40

/* Town map: four 64 x 64 byte layers, indexed x * 64 + y. */
#define TOWN_SIZE 64
#define TOWN_TERRAIN 0xC029E0u
#define TOWN_FLOOR 0xC039E0u
#define TOWN_LIGHT 0xC059E0u
/* i16: the party's light. The Light spell raises it, and each turn lowers it by 1 (0x40E2C0). */
#define PARTY_LIGHT 0xC6055Eu
/*
 * i16: the current town's lighting. At LIGHTING_LIT every tile has light; in
 * the others a tile underground has only the light of lamps and of the party
 * (0x453F80). LIGHTING_DRAINS also lowers PARTY_LIGHT faster, and
 * LIGHTING_NONE sets it to 0 each turn (0x40E2C0).
 */
#define TOWN_LIGHTING 0xC897E6u
#define LIGHTING_LIT 0
#define LIGHTING_DARK 1
#define LIGHTING_DRAINS 2
#define LIGHTING_NONE 3

/* i16: the current town's index into TOWN_SIZES, i16 {64, 48, 32, 48, 28}, as 0x4552A0 reads them. */
#define TOWN_SIZE_INDEX 0xC6C3DEu
#define TOWN_SIZES 0x4B42C0u
#define TOWN_SIZE_COUNT 5
/* Movement mask: bit d set means side d of the tile blocks movement; 0xFF is impassable. */
#define TOWN_MOVEMENT 0xC0B100u
/*
 * Bits 0x10 a creature, 0x20 items, 0x40 seen, 0x80 seen fully. A party member
 * has seen a tile's edge (sight value 2) or into it (3), with light either way
 * (0x453370); a wall seen from one side is seen but not seen fully.
 */
#define TOWN_FLAGS 0xBFBC68u
#define TOWN_FLAG_ITEMS 0x20
#define TOWN_FLAG_SEEN 0x40
#define TOWN_FLAG_SEEN_FULLY 0x80
/* Objects: 0x01 monster barrier, 0x02 and 0x80 mirrors, 0x04 and 0x08 magic barriers, 0x10 web, 0x20 crate, 0x40 barrel. */
#define TOWN_OBJECTS 0xC3DC30u
/* The pushable mirrors, which turn a beam as / and \ do on a map with north at the top. */
#define OBJECT_MIRROR_SLASH 0x80
#define OBJECT_MIRROR_BACKSLASH 0x02
/*
 * Walking into a crate, barrel or mirror pushes it (0x47FB10). After a crate
 * or barrel the party steps into its tile; after a mirror the party stays.
 */
#define OBJECT_CRATE 0x20
#define OBJECT_BARREL 0x40
/* i8 per tile, indexed as the town map: the floor's height level (0x452C00). */
#define TOWN_HEIGHTS 0xC049E0u

/*
 * Beam puzzles (0x49E1B0). In a town where TOWN_BEAMS isn't 0, the town's own
 * terrains 240 to 249 are their pieces. A projector fires a beam the way it
 * faces while an energy source stands next to it, on one of its four sides; a
 * mirror turns the beam; a receiver that a beam reaches becomes an energy
 * source, and the game traces the beams again until nothing changes. A beam
 * that reaches a projector breaks it. TOWN_BEAM_GRID holds where the beams
 * run, as the level (TOWN_HEIGHTS) × 10 plus BEAM_NORTH_SOUTH, BEAM_EAST_WEST
 * or both; a beam hurts every creature standing in it on its level each turn
 * (0x49E950, 0x49E800).
 */
#define TOWN_BEAMS 0xC89F50u
#define TOWN_BEAM_GRID 0xC44120u
#define BEAM_NORTH_SOUTH 1
#define BEAM_EAST_WEST 2
enum {
	/* 240 to 243, facing north, west, south and east. */
	TERRAIN_BEAM_PROJECTOR = 240,
	TERRAIN_ENERGY_SOURCE = 244,
	TERRAIN_DESTROYED_SOURCE = 245,
	TERRAIN_MIRROR_SLASH = 246,
	TERRAIN_MIRROR_BACKSLASH = 247,
	TERRAIN_ENERGY_RECEIVER = 248,
	TERRAIN_BROKEN_PROJECTOR = 249,
};
/* Spell fields: 0x02 sleep cloud, 0x04 fire wall, 0x08 antimagic, 0x10 stinking cloud, 0x20 ice wall, 0x40 blade wall, 0x80 quickfire. */
#define TOWN_FIELDS 0xC430F0u
#define FIELD_ANTIMAGIC 0x08

/* Terrain records: 80 bytes. Ids 240..255 in town and combat come from the town record. Floor records: 22 bytes. */
#define TERRAIN_TYPES 0xC751AEu
#define TOWN_TERRAIN_TYPES 0xC8A7FAu
#define TERRAIN_TYPE_SIZE 80
#define TERRAIN_BLOCKS 48
/* 4 bytes like TERRAIN_BLOCKS for sight; an open door in a wall marks its side with 2. */
#define TERRAIN_BLOCKS_SIGHT 52
#define TERRAIN_COVERS_FLOOR 58
#define TERRAIN_OPEN_DOOR 61
#define TERRAIN_SPECIAL 74
#define FLOOR_TYPES 0xC7A1AEu
#define FLOOR_TYPE_SIZE 22
#define FLOOR_IMPASSABLE 2
#define FLOOR_SPECIAL 8

/*
 * Specials 1 to 5 hurt a party member who walks onto the tile (0x47FB10):
 * fire, cold and shock deal damage unless a party member has hovering feet;
 * poison and disease strike by chance unless one has safe travel or hovering
 * feet. A skill roll sometimes finds a safe path instead.
 */
enum terrain_special {
	SPECIAL_FIRE = 1,
	SPECIAL_COLD = 2,
	SPECIAL_SHOCK = 3,
	SPECIAL_POISON = 4,
	SPECIAL_DISEASE = 5,
	SPECIAL_CONTAINER = 11,
	SPECIAL_SIGN = 12,
	SPECIAL_DOOR = 13,
	SPECIAL_LOCKED_DOOR = 15,
	SPECIAL_STRONGLY_LOCKED_DOOR = 16,
	SPECIAL_SWITCH = 17,
	SPECIAL_FIRST_SLOPE = 19,
	SPECIAL_LAST_SLOPE = 30,
	SPECIAL_BRIDGE = 34,
};

/* i16 top, left, bottom, right: the town proper. A tile on its edge or outside it is out of town (0x44F830). */
#define TOWN_RECT 0xC897F8u

/*
 * The current town's special-node rectangles: walking into one starts its
 * scripted node (0x47FB10), such as a trapdoor's dialog. 60 rectangles of four
 * i16 (top, left, bottom, right), inclusive, and their node numbers as bytes,
 * 250 and above unused.
 */
#define TOWN_SPECIAL_RECTS 0xC895ACu
#define TOWN_SPECIAL_NODES 0xC8978Cu
#define TOWN_SPECIAL_COUNT 60
#define TOWN_SPECIAL_UNUSED 250

/*
 * One-time flags of special nodes, 30 bytes for each town and for each
 * outdoor section, counted as town 200 + section. The node runners
 * (0x47EC60 in town, 0x46DC00 and 0x4729D0 outdoors) do nothing for a node
 * below 10 whose flag is set; in town node 0 has no flag.
 */
#define NODE_DONE 0xC5CA9Eu
#define NODE_DONE_SIZE 30
#define NODE_DONE_FLAGS 10
#define NODE_DONE_SECTIONS 200

/*
 * Special nodes from 100 show a description once, one string from 100 and two
 * from 200, and the runners set a byte when it shows, at 100 * group + node %
 * 100: in town the group is the town's string list (TOWN_MESSAGE_LIST), and
 * outdoors the section / 10. Nodes 10 to 99 run the town's or section's own
 * code each time, and have no such flag.
 */
#define MESSAGE_NODES 100
#define TOWN_MESSAGE_SHOWN 0xC64BD2u
#define OUTDOOR_MESSAGE_SHOWN 0xC668BAu

/* The "Road" terrains in the terrain table; 218 to 221, "Hill with Road", are slopes. */
#define FIRST_ROAD 13
#define LAST_ROAD 23

/* Names in the scenario data block that ITEM_TYPES points to: creature types, terrains and floors, 20 bytes each. */
#define CREATURE_TYPE_NAMES 0xABE0
#define TERRAIN_NAMES 0xBFE0
#define FLOOR_NAMES 0xD3E0
#define TYPE_NAME_SIZE 20

/*
 * The lines under the map view hold the area name and the date, but the game
 * also writes button help there while the mouse is over a button, so the
 * agent works both out the way 0x42E1D0 does.
 */
/* 16 area rectangles of the current town (top, left, bottom, right as i16); area i is town string i + 1. */
#define TOWN_AREA_RECTS 0xC89F5Au
#define TOWN_AREA_COUNT 16
/* i16: added to the day count to find the day of the year (280 days, 8 months of 35). */
#define CALENDAR_OFFSET 0xC5CA9Au
/* String resources: month names from 1560. */
#define MONTH_NAMES 1560

/*
 * Outdoors: a 96 x 96 window of four 48 x 48 sections, indexed x * 96 + y.
 * World position = corner * 48 + window position.
 */
#define OUTDOOR_CORNER 0xC60560u
/* x, y bytes: which section of the window the party is in, and its position in that section. */
#define OUTDOOR_QUARTER 0xC60562u
#define OUTDOOR_POSITION 0xC60564u
#define OUTDOOR_SECTION_POSITION 0xC60566u
#define OUTDOOR_SIZE 96
/* Sections are numbered y * 9 + x across the world (0x483301). */
#define OUTDOOR_SECTIONS_WIDE 9
/*
 * The world is 10 sections high. After a step, the outdoor move code (0x4975D0)
 * moves the window one section towards an edge that the party has come within 9
 * tiles of, while the window's corner isn't at the world's edge: x 0 to 7, y 0 to 8.
 */
#define OUTDOOR_SECTIONS_HIGH 10
#define OUTDOOR_TERRAIN 0xC070D0u
#define OUTDOOR_FLOOR 0xC40988u
#define OUTDOOR_EXPLORED 0xC19B70u
/* Loaded sections, slot = quarter x * 2 + quarter y. */
#define SECTIONS 0xBF3B78u
#define SECTION_SIZE 0x203C
/*
 * 30 special-node rectangles per section, i16 (top, left, bottom, right) in
 * the section, used when right is above 0, and their node numbers as i16. A
 * move from outside a rectangle into it runs its node (0x47F440).
 */
#define SECTION_SPECIAL_RECTS 0x1B00
#define SECTION_SPECIAL_NODES 0x1BF0
#define SECTION_SPECIAL_COUNT 30
#define SECTION_TOWN_RECTS 0x1C2C
#define SECTION_TOWN_NUMBERS 0x1C6C
/* 8 area rectangles per section; an area counts when its right edge is above 0. */
#define SECTION_AREA_RECTS 0x1F34
#define SECTION_AREA_COUNT 8
/* Per loaded section: its name and then the names of its 8 areas, 256 bytes each. */
#define SECTION_STRINGS 0xC3B098u
#define SECTION_STRINGS_SIZE 0x900
/* Wandering groups: 30 records of 0x34 bytes; +0 exists, +4 4 monster types, +0xC 4 counts, +0x30 window position. */
#define OUTDOOR_GROUPS 0xC638E4u
#define OUTDOOR_GROUP_SIZE 0x34
#define OUTDOOR_GROUP_COUNT 30

/*
 * Boats and horses: 30 records of 10 bytes each, of which the game uses 25.
 * +0 town position, +2 position in its section, +4 section, +6 i16 town (below
 * 0 outdoors), +8 exists, +9 not the party's. The i16 after each array is the
 * record the party is in or riding, -1 for none.
 */
#define BOATS 0xC64A7Au
#define HORSES 0xC64BA8u
#define VEHICLE_SIZE 10
#define VEHICLE_NOT_YOURS 9
#define BOAT_IN_USE 0xC64BA6u
#define HORSES_IN_USE 0xC64CD4u
/* int16_t boat_at(loc), horses_at(loc): the record at a town or window position, -1 for none. Read only. */
#define boat_at GAME_FUNCTION(0x4A6A20, int16_t, uint32_t)
#define horses_at GAME_FUNCTION(0x4A6B80, int16_t, uint32_t)

/* Combat: creature numbers in turn order, -1 unused, and the next slot. */
#define TURN_ORDER 0xC0C218u
#define TURN_NEXT 0xC8AE6Au
/* i16: 1 for a combat in town, 0 for an outdoor combat, which loads its arena into the town layers. */
#define COMBAT_IN_TOWN 0xC6C354u

/*
 * uint8_t shows_creatures(loc): whether the party can see creatures on the
 * tile (0x44F9A0): outdoors always, elsewhere when the tile's sight value is
 * 3, the value at which the view draws creatures and the fire command offers
 * them. At 2 the view draws the tile but not the creatures on it. Fills the
 * game's sight values as needed.
 */
#define shows_creatures GAME_FUNCTION(0x44F9A0, uint8_t, uint32_t)
/*
 * int16_t height_step(from, to), locations as x | y << 8 (window positions
 * outdoors): 1 for a step on the same level or along a slope, 0 for a step up
 * that can't be taken, 2 for a drop. Reads only.
 */
#define height_step GAME_FUNCTION(0x452C00, int16_t, uint32_t, uint32_t)
/*
 * uint8_t step_blocked(loc, side): whether entering loc through its side
 * (0 north, 1 north-west, 2 west, … 7 north-east) is blocked, by the town's
 * movement mask or, outdoors, the terrain; side + 10 ignores creatures. The
 * game's core move check (0x453850). Reads only.
 */
#define step_blocked GAME_FUNCTION(0x453850, uint8_t, uint32_t, int)
#define SIDE_IGNORING_CREATURES 10

/*
 * Surfaces: the game's offscreen bitmaps. A surface is a block of at least
 * SURFACE_SIZE bytes with the value at SURFACE_MAGIC at +4 and its HBITMAP at
 * SURFACE_BITMAP (checked by 0x4154C0).
 */
#define SURFACE_SIZE 0x7C
#define SURFACE_MAGIC 0x4B5B48u
#define SURFACE_BITMAP 8
/*
 * void blit(source, left, top, right, bottom, destination, left, top, right,
 * bottom, raster, kind): raster 0 copies; kind 0 means the destination is a
 * surface, kind 1 that it is the window, drawn through WINDOW_DC.
 */
#define blit GAME_FUNCTION(0x437130, void, void *, int, int, int, int, void *, int, int, int, int, int, int)

/*
 * The AutoMap, which the inventory panel shows instead of the inventory.
 * draw_automap(mode) draws it 4 pixels per tile into PANEL_SURFACE, copies it to
 * the window and adds the party's markers; mode 10 redraws it all, other modes
 * add the tiles not drawn yet. While the panel shows the inventory, mode 10
 * only sets AUTOMAP_REDRAW.
 */
#define draw_automap GAME_FUNCTION(0x49C370, void, int)
#define AUTOMAP_FULL_REDRAW 10
/* i16: 1 while the panel shows the AutoMap. */
#define AUTOMAP_SHOWN 0xC6C310u
/* Pointer to the panel's surface. */
#define PANEL_SURFACE 0xC6C230u
/* u8[512]: bits for the tiles already drawn on the AutoMap. */
#define AUTOMAP_DRAWN 0xC388F0u
#define AUTOMAP_DRAWN_SIZE 512
/* u8: a full redraw waits for the AutoMap to be shown. */
#define AUTOMAP_REDRAW 0x4CA088u
/* u8[2], cleared by each redraw. */
#define AUTOMAP_FLAGS 0x4CA0CCu
/*
 * The terrain area: the game draws it into this surface and copies it to the
 * window. TERRAIN_VIEW is the RECT of the surface that the terrain area shows;
 * a margin surrounds it.
 */
#define TERRAIN_SURFACE 0xC69F54u
#define TERRAIN_VIEW 0x4B4304u
/* The game draws the screen as 800 by 600 pixels. */
#define SCREEN_WIDTH 800
#define SCREEN_HEIGHT 600

/*
 * The message log: a ring of 70 lines of 0x48 bytes, each 0x46 bytes of text
 * and an i16 kind. LOG_NEXT is the line the game writes next (0x4A57D0).
 */
#define LOG_LINES 0xC3EC48u
#define LOG_LINE_SIZE 0x48
#define LOG_TEXT_SIZE 0x46
#define LOG_LINE_COUNT 70
#define LOG_NEXT 0x4CC638u
/* Byte: while 0, the game's log functions write nothing (0x4A57D8). */
#define LOG_ON 0x4CC744u
/* The return address of the melee attack that the move code gives a creature next to a mover (0x47F970). */
#define FREE_ATTACK_RETURN 0x47FA22u

/* Skills: 0..3 are Strength, Dexterity, Intelligence and Endurance. */
#define SKILL_COUNT 30
/* The i16s each member has for skills, of which the first SKILL_COUNT are trained. */
#define SKILL_SLOTS 50
/*
 * The character screen's backups, made as it opens (0x415F40) for Cancel to
 * put back (0x416240): every member's trained skill levels, i16[6][SKILL_SLOTS],
 * skill points, i16[6], and the gold, i16. Its mode: 0 to look, 1 to train,
 * which costs skill points and gold, 2 and 3 to create a character.
 */
#define CHARACTER_SCREEN_SKILLS 0xC59920u
#define CHARACTER_SCREEN_SKILL_POINTS 0xC67F5Cu
#define CHARACTER_SCREEN_GOLD 0xC6C46Cu
#define CHARACTER_SCREEN_MODE 0xC8AEC8u
#define CHARACTER_SCREEN_TRAINING 1
/*
 * Skills 35 to 42 aren't trained: the game derives them from other skills and
 * items and traits raise them, such as Rune Reading (42). Their names are
 * string resources 2436 to 2443, after the trainable skills' at 2401.
 */
#define FIRST_DERIVED_SKILL 35
#define DERIVED_SKILL_COUNT 8
/*
 * int16_t skill_level(pc, skill): a skill as the game uses it (0x45EBD0): the
 * level at CREATURE_SKILLS with the bonuses of equipped items and traits and
 * the penalties of statuses, for any skill up to 49. It changes nothing but a
 * negative value at +0x10C of the record, which it sets to 0.
 */
#define skill_level GAME_FUNCTION(0x45EBD0, int16_t, int, int)

/* Items. */
#define ITEM_TYPES 0xC69C88u
#define ITEM_TYPE_SIZE 0x58
#define ITEM_TYPE_COUNT 500
#define ITEM_TYPE_VARIETY 0x00
/* i16: above 0, the item is encumbering armour (0x482330). */
#define ITEM_TYPE_ENCUMBRANCE 0x08
/* i16: what the item does, as the game looks for it among the party's items (0x4435A0). */
#define ITEM_TYPE_ABILITY 0x16
/* Balm of Life's ability, which Return Life uses up one of (0x4140E2). */
#define ITEM_ABILITY_BALM_OF_LIFE 33
#define ITEM_TYPE_WEIGHT 0x1A
#define ITEM_TYPE_ALWAYS_IDENTIFIED 0x1E
#define ITEM_TYPE_NAME 0x26
#define ITEM_TYPE_NAME_SIZE 30
#define ITEM_TYPE_UNIDENTIFIED_NAME 0x44
#define ITEM_TYPE_UNIDENTIFIED_NAME_SIZE 20
/* A quest item, which the agent doesn't drop or sell. */
#define ITEM_ORB_OF_THRALNI 378
/* Creature fields from the movement and combat code. */
#define CREATURE_STATUS_EFFECTS 0x0F2
#define STATUS_EFFECT_COUNT 35
/* Status effects that protect the whole party when any living member has one (0x483880). */
#define EFFECT_FEATHERFALL 24
#define EFFECT_SAFE_TRAVEL 26
#define EFFECT_HOVERING_FEET 27
/* A creature that is asleep or paralyzed doesn't attack (0x40A812). */
#define EFFECT_ASLEEP 10
#define EFFECT_PARALYZED 11
#define CREATURE_ATTITUDE 0x2C4
/*
 * i16: the creature's kind, copied from its type. Kind 24 is invisible, such
 * as a Black shade: the game never draws it (0x432682), and Look and target
 * lists leave it out (0x482650), but it fights like any other creature.
 */
#define CREATURE_KIND 0x2C0
#define KIND_INVISIBLE 24
/* i16: the creature's dialogue; 0 or more (and not summoned) means it can be talked to. */
#define CREATURE_DIALOGUE 0x2CA
#define CREATURE_SUMMONED 0x2E0
/* Attitude: 10 and above hostile, 4 to 9 allied, below 4 friendly or neutral. */
#define ATTITUDE_HOSTILE 10
#define ATTITUDE_ALLY 4

/* Byte per variety: whether it can be equipped. */
#define EQUIPPABLE 0x4C4604u
/* The item on the mouse cursor, and where it came from (0..3 a party member, 10 the ground). */
#define CURSOR_ITEM 0x4B4424u
#define CURSOR_ITEM_SOURCE 0xC8956Au
/*
 * u8 x, y: the tile the get items window gathers at or around, in the game's
 * own coordinates. 0x444FE0 sets it to the tile Look passes, or for the g key
 * to the first party member's position (0x4A69D0), not to the tile the key
 * passes.
 */
#define GET_ITEMS_PLACE 0xC6C474u
/* Items on the ground of the current town or combat map. */
#define GROUND_ITEMS 0xC01E28u
#define GROUND_ITEM_COUNT 300

enum item_flag {
	ITEM_IDENTIFIED = 0x01,
	ITEM_NOT_YOURS = 0x02,
	ITEM_CONTAINED = 0x04,
	ITEM_CURSED = 0x08,
};

/*
 * An item in an inventory or on the ground. The game stores 10 bytes and
 * passes an item by value as three dwords, which the padding makes up; use
 * load_item and store_item to copy only the 10 bytes.
 */
struct game_item {
	int16_t type;
	uint8_t x, y;
	uint8_t charges;
	uint8_t flags;
	int8_t offset_x, offset_y;
	int16_t enchantment;
	int16_t padding;
};
_Static_assert(sizeof(struct game_item) == 12, "an item is passed as three dwords");

#define ITEM_SIZE 10

/*
 * Game dialogs: the dialog engine of Blades of Exile. 15 dialog slots and 500
 * dialog items shared between them; an item belongs to the dialog whose
 * template id it holds.
 */
#define DIALOG_SLOTS 15
/* i16[15]: -1 for a free slot, otherwise the order the dialog was opened in. */
#define DIALOG_ORDER 0xC6C32Au
/* i16[15]: template id (900 for the custom choice dialog). */
#define DIALOG_TEMPLATE 0xC6C3F6u
#define DIALOG_WINDOW 0xC5C7F0u
#define DIALOG_ITEMS 500
#define DIALOG_ITEM_TEMPLATE 0xBF33A8u
#define DIALOG_ITEM_NUMBER 0xBFDD08u
#define DIALOG_ITEM_TYPE 0xC69C8Cu
#define DIALOG_ITEM_FLAG 0xBF3790u
#define DIALOG_ITEM_ACTIVE 0xC5C52Cu
#define DIALOG_ITEM_KEY 0xC5C31Cu
#define DIALOG_ITEM_RECT 0xBFE0F0u
/* Text of items 0..9 (256 bytes each) and 10..139 (35 bytes each). */
#define DIALOG_LONG_TEXT 0xC508C8u
#define DIALOG_SHORT_TEXT 0xC67F80u
/* char *[150]: labels of the template button types. */
#define BUTTON_LABELS 0x4B83A8u
/* The edit control of a dialog's text field. */
#define DIALOG_TEXT_FIELD 0xC5C82Cu

/* The conversation, while SCREEN is SCREEN_TALK. */
#define TALK_HEADER 0xC8AE92u
#define TALK_PERSONALITY 0xC8AE88u
#define TALK_SPEAKER 0xC6C3F2u
/* i16[8]: the dialogue node of each option, -1 to end the conversation; RECT[8]: shown when right > 0. */
#define TALK_OPTION_NODES 0xC563A0u
#define TALK_OPTION_RECTS 0xC56320u
#define TALK_OPTION_COUNT 8
/* Pointer to the town's dialogue block: node text at +n*512 and +n*512+256, option text at +0xC800+n*0x78. */
#define TALK_BLOCK 0xC69C84u
#define TALK_OPTION_TEXT 0xC800
#define TALK_OPTION_TEXT_SIZE 0x78
/* i16[20]: the first node of each personality of the town. */
#define TALK_FIRST_NODES 0xC670CCu
/* i16: string ids of the two texts shown. */
#define TALK_TEXT_1 0xC6C464u
#define TALK_TEXT_2 0xC6C460u
/* u8: the conversation was ended by the other side. */
#define TALK_ENDED 0xC8B729u
/* i16: the dialogue node being shown; node records are 32 bytes, with the node type at +0x14. */
#define TALK_NODE 0x4B6AB8u
#define TALK_NODES 0xC6711Cu
#define TALK_NODE_SIZE 32
#define TALK_NODE_TYPE 0x14
/* The identification service, which shows the node's own text but marks it as not recordable (text id -1). */
#define TALK_NODE_IDENTIFY 16
/* Pointer to the town strings, 256 bytes each. */
#define TOWN_STRINGS 0xC5CA88u
/* The data folder, in the system's code page and ending in a backslash, that the game puts in front of its data files' names. */
#define DATA_FOLDER 0xC8AEECu
#define DATA_FOLDER_SIZE 256

/*
 * Targets of look, talk, fire and spells: 50 (x, y) pairs, x = 0xFF for none.
 * Entry i below 26 has the letter 'a' + i. A click in look, talk or fire mode
 * only counts inside the tile of an entry (0x492420).
 */
#define TARGETS 0xC67DE4u
#define TARGET_COUNT 50
#define TARGET_LETTERS 26

/*
 * The get items window: i16[300] floor item indices (310 = none), shown 20 at
 * a time from 12 * scroll. Its arrows move the scroll by 1 between 0 and 16
 * and redraw (0x492F58, 0x492F94), so entries past 16 * 12 + 19 never show.
 */
#define GET_ITEMS_LIST 0xC00460u
#define GET_ITEMS_SCROLL 0xC6C38Cu
#define GET_ITEMS_CELLS 20
#define GET_ITEMS_SCROLL_STEP 12
#define GET_ITEMS_SCROLL_MAX 16

/* Shops. */
/*
 * char[]: the line the shop window shows, which 0x464A00 copies each outcome
 * of a purchase into, such as "Not enough cash." or "You can't buy this skill
 * above level 5 here."; the game writes these nowhere else.
 */
#define SHOP_MESSAGE 0xC59DF8u
#define SHOP_MESSAGE_SIZE 128
#define SHOP_TYPE 0xC8AE90u
#define SHOP_TITLE 0xC38B00u
/* i16[30]: the entries on offer, -1 for none; and their prices. */
#define SHOP_ENTRIES 0xC6C0C4u
#define SHOP_PRICES 0xC6C100u
#define SHOP_ENTRY_COUNT 30

static inline uint8_t *creature(int index)
{
	return (uint8_t *)(uintptr_t)(CREATURES + (uint32_t)index * CREATURE_SIZE);
}

static inline uint8_t *item_slot(int index, int slot)
{
	return creature(index) + CREATURE_ITEMS + slot * CREATURE_ITEM_SIZE;
}

static inline struct game_item load_item(const void *stored)
{
	struct game_item item = {0};

	memcpy(&item, stored, ITEM_SIZE);
	return item;
}

static inline void store_item(void *stored, const struct game_item *item)
{
	memcpy(stored, item, ITEM_SIZE);
}

static inline const uint8_t *item_type(int type)
{
	if (type <= 0 || type >= ITEM_TYPE_COUNT)
		type = 0;
	return (const uint8_t *)(uintptr_t)(GAME_U32(ITEM_TYPES) + (uint32_t)type * ITEM_TYPE_SIZE);
}

/*
 * Game functions. All are cdecl; short and char arguments are passed as
 * ints, and char results come back in AL.
 */
#define GAME_FUNCTION(address, result, ...) ((result (__cdecl *)(__VA_ARGS__))(uintptr_t)(address))

#define is_outdoors GAME_FUNCTION(0x424210, uint8_t, void)
#define is_town GAME_FUNCTION(0x424230, uint8_t, void)
#define is_combat GAME_FUNCTION(0x424250, uint8_t, void)
#define creature_present GAME_FUNCTION(0x454C80, uint8_t, int)
#define item_variety GAME_FUNCTION(0x441FE0, int16_t, int)
/* Locations are x | y << 8. The distance is the straight line between the tiles, rounded (0x44F5A0). */
#define tiles_adjacent GAME_FUNCTION(0x44F650, uint8_t, uint32_t, uint32_t)
#define tile_distance GAME_FUNCTION(0x44F550, int16_t, uint32_t, uint32_t)
/* Line of sight; with walk set, every step must also be passable and level, as for a missile. */
#define clear_path GAME_FUNCTION(0x44FCC0, uint8_t, uint32_t, uint32_t, int, int)
/*
 * The radius of the party's light: 200 outdoors, and elsewhere 2, plus 1 for
 * each of 1, 10, 20, 50, 75, 110 and 140 that PARTY_LIGHT is above
 * (0x453EF0). A party member's light reaches the tiles at a tile_distance
 * below the radius.
 */
#define light_level GAME_FUNCTION(0x453EF0, int16_t, void)
/*
 * Whether no sky light reaches the map, as in a cave; in town this is a flag
 * of each town (0x4242B0). Elsewhere the sky adds 2 to 10 to the light of
 * every tile, by the time of day, so no tile is dark (0x453F80).
 */
#define underground GAME_FUNCTION(0x4242B0, uint8_t, void)
/*
 * Whether two creatures are on opposite sides by their attitudes, counting a
 * charmed creature, and a confused one on even turns, on the other side
 * (0x40DCB0). Reads only.
 */
#define creatures_hostile GAME_FUNCTION(0x40DCB0, uint8_t, int, int)
/* Whether a creature can hit one on another tile in melee: adjacent, with no wall or corner between (0x453CA0). Reads only. */
#define melee_reach GAME_FUNCTION(0x453CA0, uint8_t, uint32_t, uint32_t)

/*
 * Firing (0x494780, 0x40A770): the missile weapon is in slot 2. A bow can't
 * use bolts and a crossbow can't use arrows from the ammunition slot; other
 * missile weapons are thrown and need no ammunition.
 */
#define MISSILE_SLOT 2
#define AMMUNITION_SLOT 12
/*
 * The fire command offers targets within this tile_distance, with
 * clear_path(from, to, 1, 0) between them, and not in a forcecage (0x482650).
 */
#define MISSILE_RANGE 8
#define VARIETY_BOW 6
/* A wand, whose charges are uses rather than how many a stack holds. */
#define VARIETY_WAND 9
#define VARIETY_CROSSBOW 22
#define VARIETY_ARROWS 23
#define VARIETY_BOLTS 24
#define free_pack_slot GAME_FUNCTION(0x443AE0, int16_t, int)
#define item_is_cursed GAME_FUNCTION(0x442200, uint8_t, struct game_item)
#define give_item_to_pc GAME_FUNCTION(0x442E80, uint8_t, int, struct game_item, int, int)
#define take_item GAME_FUNCTION(0x443CD0, void, int, int, int)
#define equip_item GAME_FUNCTION(0x443EC0, uint8_t, int, struct game_item, int)
#define give_item GAME_FUNCTION(0x444AC0, uint8_t, int, int, struct game_item)
#define drop_item GAME_FUNCTION(0x444490, void, int, struct game_item, uint32_t)
#define pick_up_item GAME_FUNCTION(0x447210, void, int, int, int, int)
#define release_cursor_item GAME_FUNCTION(0x447060, void, int)
#define use_item GAME_FUNCTION(0x480E90, uint8_t, int, int)
#define set_active_pc GAME_FUNCTION(0x4A2A10, void, int)
#define draw_inventory GAME_FUNCTION(0x4A2AB0, void, int, int)
#define draw_terrain GAME_FUNCTION(0x42E9B0, void, void)
#define draw_party GAME_FUNCTION(0x4A1680, void, void)
#define flush_messages GAME_FUNCTION(0x4A59B0, void, void)
#define add_message GAME_FUNCTION(0x4A57D0, void, const char *)
#define spend_ap GAME_FUNCTION(0x47D570, void, int, int)
#define close_item_popup GAME_FUNCTION(0x436E30, void, void)
#define play_sound GAME_FUNCTION(0x401260, void, int)

#define shop_buy GAME_FUNCTION(0x417300, void, int, int, int)
#define shop_build_list GAME_FUNCTION(0x418200, void, void)
#define shop_draw GAME_FUNCTION(0x463870, void, int)
#define end_shop GAME_FUNCTION(0x4170A0, void, void)
#define sell_price GAME_FUNCTION(0x4A3D00, int16_t, struct game_item)
/*
 * Weights in tenths of a pound: what a party member carries in all 32 slots,
 * what they can carry (3500, less below Strength 10), and one item, a stack
 * counting each of its charges. The inventory shows pounds, rounded down.
 */
#define carried_weight GAME_FUNCTION(0x4438B0, int16_t, int)
#define weight_capacity GAME_FUNCTION(0x443860, int16_t, int)
#define item_weight GAME_FUNCTION(0x443920, int16_t, struct game_item)
#define shop_take_item GAME_FUNCTION(0x418060, void, int)
#define pay_gold GAME_FUNCTION(0x443AB0, uint8_t, int, int)
#define set_identified GAME_FUNCTION(0x4422C0, void, struct game_item *, int)
#define talk_message GAME_FUNCTION(0x465310, void, const char *)
#define open_character_screen GAME_FUNCTION(0x415F40, void, int, int)
#define close_character_screen GAME_FUNCTION(0x416240, void, int)
#define can_change_skill GAME_FUNCTION(0x460FB0, uint8_t, int, int)
#define change_skill GAME_FUNCTION(0x416BC0, void, int, int)
#define can_train_here GAME_FUNCTION(0x4A6910, uint8_t, void)
#define switch_places GAME_FUNCTION(0x496690, void, int)
#define leave_screen GAME_FUNCTION(0x499030, void, void)

#endif
