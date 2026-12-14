# Avernum 5's agent

This document describes how the agent's backend for Avernum 5 (`src/agent/avernum5`) works, and the game state and routines of `Avernum 5.exe` from the GOG install that it uses.
The addresses come from static analysis and were checked against the running game.
The backend's sources hold the same addresses, each with the place in the game's code that it was found from.

## Contents

1. The engine and its data
2. The backend
3. Input
4. Readiness and turns
5. The state
6. The map and walking
7. Creatures and objects
8. Items
9. Spells, skills and quests
10. Shops
11. Saving and loading
12. Addresses

## 1. The engine and its data

Avernum 4, 5 and 6 run on the engine of Geneforge; the base script calls itself "Basic Geneforge Script".
The world's definitions are plain text in `Data/Scripts`, read when the game starts, with carriage returns as line endings.
`av5floorster.txt` defines 242 floors and 230 terrains, `av5itemschars.txt` 435 items and 208 creatures, and `av5objsmisc.txt` 232 objects, 121 abilities, 78 projectiles and 97 effects.
Each zone has a script named like `z010vlands.txt`, and each conversation a script ending in `dlg.txt`; there are 426 scripts in all.

A zone's script says what its stairs and its merchants do.
Stairs are states that the script runs when the party steps on them, and they move the party with `change_level`, so the map shows no exit where the game's own data has none; `z17Tblackcr.txt`, for example, holds the stairs out of Blackchasm Outpost's basement.
A merchant's conversation opens a shop with `begin_shop_mode`.
The scripts' commands are in a table at `0x49E8C0`, 149 entries of 30 bytes; the interpreter dispatches them at `0x4624A1` through the byte table at `0x465A60` and the jump table at `0x4658D0`.

The game saves to `Documents\Avernum 5 Saved Games\Save<n>`, with the files `header`, `data`, `items` and `journal`, and keeps its settings in `Avernum5Settings.dat` in that folder, or in `Data` until the first save.

## 2. The backend

`WinMain` (`0x42C850`) runs a single loop from `0x42CAC0`.
On each pass it removes one message with `PeekMessageW` and dispatches it, or, when there is none and the game is active, runs one frame, `0x454110`.
The keyboard and the mouse are read only in the frame, which only the loop calls, so the game has no nested loops for dialogs or targeting: every screen is a state of the frame.

The backend points the loop's call of the frame function (`0x42CB9B`) at a function of its own, which gives the core a turn and then runs the frame.
The loop holds `PeekMessageW` in a register, so replacing that import would have no effect.

Before the core's turn, `src/agent/avernum5/events.zig` records the events that the `watch` tool reports, by comparing the game's state with what it saw before the last frame.
New lines in the message log are one event, and so is a change of the mode, the area of the party member who moves, the text and options on screen 18, a party member dying or coming back to life, or the quests' states.
Screen 18 is compared as the JSON that `state` writes for it, since its text changes in place; loading a game from the title screen brings in its party and quests without events.
The snapshot that goes with the events, with the mode, the screen, the area, the position and the party's health and energy, and the enemies' names in combat, is written again with each event, when the mode, the screen, the position or in combat the party member who moves change, and otherwise once a second.
The frames go on while the game sits idle, but with nothing changing, nothing is recorded.
For `screenshot` the backend reads the offscreen surface that the game draws each frame into (`[0x559294]`), so the picture doesn't depend on the window.

## 3. Input

The game reads the keyboard and the mouse through DirectInput, once per frame, and moves its own cursor by the mouse's movement.
The backend replaces `GetDeviceState` in the devices' vtable, after `ddraw.dll`'s replacement if there is one, and adds its own keys to each keyboard read; for a click it puts the game's cursor at the point and gives the game its buttons.
It counts the reads of the game's input handler (`0x4556A0`), which the frame calls only while the game takes input, and holds each input until the handler has read it.
The game acts on a key when it goes down, but it takes the party's moves on the world's ticks, every 32 milliseconds, from the keys that the last frame read.
A direction key therefore stays down until a tick after the handler read it, and no longer, since one held for 15 ticks moves the party on every tick.

On the keypad, 8 moves the party north on screen, which is x − 1 and y − 1 on the map.
Conversations and the game's message boxes are drawn by the game itself and answered with number keys or clicks.

## 4. Readiness and turns

An action counts the game as ready once the handler has run in two frames in a row with nothing keeping the game from taking input:

- no frames left of the delay after loading or changing area;
- no script holding the input;
- no party member in an action such as walking a path;
- in combat, nothing moving by the game's own test (`0x407580`) and, unless a screen is open, the turn of a party member who has action points left and whom the player controls.

The game keeps whose turn it is in one variable for the party and the creatures alike, and handles input during a creature's turn too.
It passes the turn on only in its combat update (`0x4071B0`), at the end of every other tick, so for up to two ticks the variable still names a member who has used up their action points.
The update also plays the turn of a party member who is charmed or terrified, whom the game's own test (`0x43C6F0`) says the player doesn't control, and the game ignores the player's input on that turn.

## 5. The state

The state comes from the game's creature records, where the party has the first eight, and from the screen that scripts' messages and conversations share, which keeps up to eight paragraphs and eight options as text.
The area is the name of the 64 × 64-tile map sector that the party stands in, which is also what a save records.

Items are records of 0x44 bytes: 50 in each party member's record (13 equipped, 4 for quick use and 33 in the pack), and 2000 for the loaded area's ground.
The equip routine's table gives the equipment slot for each kind of item, and the state names the slots by those kinds; no kind goes in the last slot.
An item on the ground that is flagged hidden, such as one in a container that hasn't been searched, is one the game neither draws nor offers to pick up.

## 6. The map and walking

The game keeps 3 × 3 sectors loaded around the party, and grids of 192 × 192 tiles for them: which tiles the party has seen, which it can see now, and for each tile the directions in which a step out of it is blocked, such as over the edge of a raised floor.
The state, the map and the actions on a creature take only creatures in sight, by the game's own test of a creature's box against the tiles in sight, which it draws creatures by and lists them as targets with.
Walls and objects are boxes in 256ths of a tile; walls run through the middle of whole tiles.
`map` tests each tile with the game's own test of a box around the tile's middle, the one its walk uses for the target, and draws a blocked step between two tiles as A3's map draws a wall.
`frontiers` takes the seen tiles of the loaded area that are passable and have an unseen passable neighbour that no blocked step keeps them from, and gives the middle tile of each stretch of them.
A tile is passable when it is open by the same test or holds a closed door, since a step into a closed door opens it, as `use` does; the game's walk, which `goto` uses, stops at a closed door instead.
It orders them by the fewest steps from the party over seen passable tiles with no blocked step, found with a breadth-first search, and leaves out a stretch that the search doesn't reach.
The door script, `Data/Scripts/door.txt`, keeps a door's lock in the door's memory cells and its own variables, which the agent doesn't read, so a locked door counts as well.

`goto` calls the routine that a click on the ground and a step with the keypad both end in: it finds a path for the party member who moves and sets them walking it, and the world's ticks then walk it.
The routine refuses a target it finds no path to without saying so.
Outside combat, `move` stops before a step and `goto` doesn't start while the party sees a hostile creature, by the same test of sight as the state; the game's walk itself can't be stopped part of the way.

The view's centre is a point in 256ths of a tile, which `0x42F500` sets from EAX and ECX, working out the screen offset from it.
The game moves it to the party member who walks only in the world, when the member is 5 tiles or more from the centre and the setting "Auto Scroll Terrain View While Walk" is on (`0x46BB11`); a click on the ground to walk far away does it too (`0x457406`).
In combat it moves the view to the creature whose turn begins only when that creature is outside the view (`0x4070EB`).
`move` centres the view on the party member who moves after each step, and `goto` when the walk ends, calling the same routine through a naked function.

Ground that hurts is an object with walk damage, which a zone's script sets with `set_walk_damage` and the object's record keeps at +0xB5.
Each party member who overlaps such an object takes that many six-sided dice of damage (`0x4329D0`).
The agent doesn't avoid such ground yet.

## 7. Creatures and objects

`attack`, `talk` and `use` call the routine that a click on a creature or an object runs, and that a step into one runs too; it takes the creature, or 1000 more than the object, in a register, so the backend calls it through a naked function like the save routine's.
Each member has a default attack, the weapon or the missile weapon, which the bottom bar's two weapon buttons set and the game reads when the attack begins.
`fire` sets it to the missile weapon, acts on the creature as `attack` does, and sets it back once it is a party member's turn again.
After a missile attack the game takes one charge from the missile weapon if it has any, and removes it when the last one goes; a bow has none, so it fires without ammunition.

Objects are records of 0x350 bytes, 1000 for the loaded area; their types name the script that says what they are for, such as a door, a box or a lever, and the class of those the party can use.
Searching a container opens the inventory with the container's items in the On Ground area, where `get_items` takes them as it takes items in reach.

## 8. Items

`get_items` opens the inventory with the g key and presses a to l, the keys that take the items in the On Ground area's boxes straight into the pack; a click there would only pick an item up onto the cursor.
That way the game itself checks the reach, charges action points in combat, and watches for witnesses to a theft.

`equip` and `unequip` call the routines that the inventory screen uses with the item on the cursor: one that equips an item, handing back the one it replaced, and one that puts an item in the pack.
Both take the member's record in a register and the item's 0x44 bytes on the stack, which their naked functions copy there.
`give` puts an item in the other member's pack with the same pack routine, which adds it to a stack of the same kind there, as the inventory screen does with the item on the cursor when a portrait is clicked.
`drop` calls the routine that the screen's On Ground area calls, which puts an item on the ground at the member's position in 256ths of a tile, or on the nearest free spot.
For part of a stack, both pass a copy of the item with that count as its charges and take the count from the stack.

`use_item` calls the routine that the inventory's sun button and the quick use buttons call, with the item's place among the member's items and the ability it calls.
The ability's record says how it is aimed: at oneself, which takes effect at once, or at a party member, a creature or a space, for which the game asks on a screen of its own.

## 9. Spells, skills and quests

`cast` calls the same routine as `use_item` with no item, as the spell screen does, and the ability that the game's table gives for the spell; in the world it first selects the caster with the number keys, since the game casts with the selected member there.
It answers the question of a party member with the number keys, and the question of a creature or a space with the routine that a click runs, which `attack` calls too.
`spells` reads the level at which a member knows each spell as one of the statistics that the game's own routine counts, from 40 on, and the skill each spell needs from the game's tables.
It tells whether a member can cast a spell by the game's own tests: the spell is known, the skill is high enough and the energy covers the cost.
The routine that uses abilities also refuses a summoning spell while two summoned creatures are on the level, so `spells` and `cast` test that too.
The game takes a spell's energy once it has cast it, so `cast` compares the caster's energy to tell whether it did.

What a spell hits follows from its ability's type, and doesn't change with the level at which the caster knows the spell.
A spell aimed at a party member, or at a creature without a missile, hits that one.
A missile spell hits the target, and for each missile after the first another foe in sight within 2 spaces of it, up to 8; only Lightning Spray fires more than one.
A spell aimed at a space hits every foe within about 2 spaces of it, 600 256ths of a space from the foe's centre.
The group spells and the dazes have no aim and hit every ally or every foe in sight within the ability's range of the caster; Unlock Doors and Dispel Barrier do the same to doors and barriers.

The training window works on a copy of the member's skill points and applies it when OK is pressed, raising each skill through the game's routine, which keeps a skill between 0 and 40, counts the levels bought and brings the member's health up to date.
Training spends skill points, which members get as they gain levels, and needs no trainer and no coins.
`train` checks a level as the window's plus button does, with the game's own test of whether a special skill's prerequisites are trained, and calls the same routine; a level costs the skill's base cost and one more for every two levels bought, the levels a member starts with included.
`skills` reads the skills' names from the game's string resources, as the window does.

The game keeps a byte for each quest's state; `quests` lists the ones that the records screen lists as current, with the name, description and note that the screen loads from the string resources.

## 10. Shops

A conversation opens a shop with the shop's number and markup; each shop has 25 entries, each an item type or a statistic to learn, such as a spell, with a count of how many are left.
The state works out each entry's price as the shop screen does, from the item's value or the statistic's cost and the markup, and `buy` clicks the entry's Buy button at the rectangle that the screen keeps for it, so that the game itself takes the coins, fills the pack and counts the stock down.
An item costs its value times the markup's factor over 10.
A statistic costs its base cost times the levels already trained plus 10, over 10, and then times the markup's factor over 10.

The number keys choose the shopper while a shop is open, and the prices of spells and skills follow the shopper; `buy` presses the member's key first, and clicks only once the key is up again, since the game takes a key while it is down.
To sell, a merchant's conversation opens the inventory with a flag that shows a Coins icon by each item; `sell` switches the inventory to the member with the number keys and calls the routine that a click on the icon calls, which takes the count from the item and pays a quarter of its value.

## 11. Saving and loading

`save` and `load` call the game's own routines as its quick save and its load screen do.
The save routine takes its arguments in registers, so the backend calls it through a small naked function that moves a C function's arguments into them.

The game writes its autosave into slot 19 by itself (`0x455537`): its world update counts up `[0x5592F0]`, and outside combat, once the count passes 500, sets it to 0 and saves.

## 12. Addresses

### Globals

| Address | What it holds |
|---|---|
| `0x5592E8` | i16 mode: 0 the title screen and its menus, 10 the world, 15 combat |
| `0x5592EC` | i16 screen over the world, 0 for none: 2, 3 and 7 the target screens, 10 the inventory, 16 training, 18 a script's message, 26 the records, 27 a shop, 28 death |
| `0x559568` | i16 ticks of the world, every 32 milliseconds, up to 9999 |
| `0x55957C` | i16 frames left in which the game doesn't take input |
| `0x55913F` | u8 set while a script holds the input |
| `0x55913A` | 1 while the game's window is inactive |
| `0x161A2DC`, `0x161A2E0` | i32 x and y of the first of the 3 × 3 loaded sectors |
| `0x1621368` | sectors, `0xEF58` bytes each; the name at +6 |
| `0x4E7530`, `0x4C3530`, `0x4CC530` | the loaded tiles' grids, 192 × 192 bytes: seen, in sight now, blocked steps |
| `0x1618DF8` | i32 coins |
| `0x161A2DA` | i16 the level that the party is on |
| `0x16DDE3C`, `0x16DDE40` | i32 x and y of the view's centre, in 256ths of a tile |
| `0x71EFD8`, `0x71EFDC` | i32 the view's screen offset, which follows from its centre |
| `0x5592D0` | i16 the setting "Auto Scroll Terrain View While Walk", above 0 when on |
| `0x4A4C68` | i16 the party member whose turn it is in combat |
| `0x4A2880` | i16 the member selected in the world |
| `0x71EFE8` | i16 the item on the cursor |
| `0x4FCC60` | message log: 60 lines of 90 bytes, the next line's index at `[0x559604]` |
| `0x4B3028`, `0x4B12F0` | the text and the options of a script's message or a conversation |
| `0x559284`, `0x559288` | the DirectInput keyboard and mouse |
| `0x4A2768`, `0x4A276C` | i32 the game's cursor |
| `0x5592A0` | the main window |
| `0x559294` | the offscreen surface that the game draws each frame into |
| `0x161DD0C` | u8 for each quest's state; 1 and 2 are current |

### Records

| Record | Address | Size | Fields |
|---|---|---|---|
| Creature | `0xE56AD0`, 700 | `0x152C` | +2 exists, +4 name, +0x28 and +0x2C point in 256ths of a tile, +0x30 and +0x34 tile, +0x38 level, +0x44 box, +0x274 character level, +0x276 and +0x278 health and maximum, +0x27A and +0x27C energy and maximum, +0x27E attitude, +0x29A statistics, +0x362 levels trained, +0x466 statuses (5 charmed, 7 terrified), +0x4A6 skill points, +0x4C0 items, +0x122A frames left of an action, +0x1252 default attack, +0x125C action points in thousandths, +0x1526 summoned |
| Item | in a creature, or `0xE328B0`, 2000 on the ground | `0x44` | +0 type, +0xC and +0x10 tile, +0x14 level, +0x28 and +0x2C point, +0x40 charges or count, +0x42 flags (1 not the party's, 2 hidden) |
| Item type | `0x16D2A68` | `0x5C` | +0 name, +0x28 kind, +0x2C charges, +0x2E weight in tenths of a pound, +0x32 ability, +0x34 sell class (above 12 sellable) |
| Object | `0xD63830`, 1000 | `0x350` | +2 type, +6 blocks, +0x14 and +0x18 tile, +0x1C level, +0xB5 damage to a creature walking onto it |
| Object type | `0x16DDE48` | `0x64` | +0 class, +2 name, +0x1E script |
| Ability | `0x16E4248` | `0x58` | +0 name, +0x14 type (how it is aimed and what it hits), +0x18 missiles, +0x22 energy, +0x2E effect (34 summons), +0x3C range in spaces |

The party members are creatures 0 to 3, and 4 to 7 are for others who join the party.
`0x4A2658` gives the equipment slot for each kind of item, and slot 10 holds the missile weapon.

### Spells, skills and shops

| Address | What it holds |
|---|---|
| `0x4A36D8`, `0x4A3638`, `0x4A3688`, `0x4A3728` | i16 for each spell: the statistic that holds the level at which a creature knows it, the skill that casting it needs, the level of that skill needed, and the ability it calls |
| `0x4A34A8` | i16 each skill's base cost; the names are the game's texts 901 onwards |
| `0x4B6760`, `0x4B0588` | i16 the open shop's number and markup level |
| `0x4A3818`, `0x4A37FC` | the markups' factors and names |
| `0x4B393C` | i16 the shopper |
| `0x4AEC50`, `0x4B8800`, `0x4B3838` | the shop's name, description and message |
| `0x161A4EE` | every shop's 25 entries: (left − 1) × 1000 + what, where what from 500 is statistic what − 500 |
| `0x4AEDF8` | the entries' rectangles, `0x50` bytes each; the Buy button at +0x40 |
| `0x4A3570` | each statistic's cost |
| `0x559158` | set while the inventory shows the Coins icons for selling |
| `0x4B3A40` | i16 the member whose items the inventory shows |
| `0x4B70C8` | the items in the On Ground area |

The quests' names, descriptions and notes are the game's texts 4800, 5100 and 5400 onwards.

### Routines

| Address | Routine |
|---|---|
| `0x42CB9B`, `0x454110` | the main loop's call of the frame, and the frame |
| `0x4556A0` | the input handler, which reads the devices at `0x4556C2` |
| `0x4071B0`, `0x406E50` | the combat update and the next turn |
| `0x43C6F0` | whether the player controls a creature |
| `0x407580` | whether anything is moving in the area |
| `0x42A180`, `0x42B400` | whether a box is clear of walls, objects and creatures, and whether it is in sight |
| `0x457440` | act on a creature, an object or a point |
| `0x46BE70` | walk to a tile |
| `0x42F500` | centre the view on a point, taken in EAX and ECX |
| `0x424470`, `0x424440`, `0x416620` | save, quick save, load |
| `0x559198`, `0x425910` | the save slots' headers, and the routine that reads them |
| `0x446FD0`, `0x446AF0`, `0x447190` | equip, put in the pack, bring a member up to date after an item comes off |
| `0x4401C0` | use an item or cast a spell |
| `0x4495D0` | whether a creature can cast a spell |
| `0x440DA0`, `0x4414A0`, `0x440EE0` | carry out an ability once it is aimed, by its type: on what it hits, and for a missile spell |
| `0x437730`, `0x436580` | put an item on the ground, whether an item is a stack |
| `0x436620`, `0x436690`, `0x451AE0` | an item's value, what a merchant pays for it, sell it |
| `0x4465D0` | a creature's statistic |
| `0x438780`, `0x438BE0` | raise a skill, whether a skill's prerequisites are trained |
| `0x469D80` | load one of the game's texts |
| `0x409DD0` | change level, which only scripts call |
| `0x4329D0` | damage from walking onto an object |
