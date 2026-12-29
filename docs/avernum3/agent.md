# Avernum 3's agent

This document describes how the agent's backend for Avernum 3 (`src/agent/avernum3`) works, and the game state and routines of `Avernum 3.exe` from the GOG install that it uses.
The addresses come from static analysis and were checked against the running game.
`src/agent/avernum3/game.h` holds the same addresses with the record layouts.

## Contents

1. The backend
2. Input
3. Modes and screens
4. Creatures and the party
5. Items
6. Maps
7. Dialogs, conversations and targeting
8. Game functions the agent calls

## 1. The backend

The backend replaces the game's import of `GetMessageA`.
The game calls it in its main loop and in its dialog loop, so the backend runs on the game's thread whenever the game waits for input.
When the game's message queue is empty there, the game has finished with everything it was given.
The core runs requests at that point, and the backend hands the game queued keys one message at a time, so none is lost to the game's key-repeat limit or its input flushes.

At the same point, `src/agent/avernum3/events.c` records the events that the `watch` tool reports, by comparing the game's state with what it saw the time before.
New lines of the transcript (below) other than routine ones, such as "You switch places.", are one event, and so is a change of the mode, the area under the map, the dialog or conversation on screen, a party member's status, the current quests, or a beam puzzle ("Beams" in section 6).
The dialog, the conversation and the quests are compared as the JSON that `state` writes for them, since their texts change in place.
The snapshot that goes with the events is the summary that actions return, with the party's gold, the date while a game is under way, and the enemies' names in combat; it is written again with each event, when the turn, the position, the mode, the screen or in combat the acting creature or its action points change, and otherwise once a second.
The quests are compared with each event and once a second.
While the game sits waiting in `GetMessageA`, the backend doesn't run, so nothing is recorded.
Each event has the party's tile in town or outdoors as `at` (`party_event_begin`), since `watch` gives an event in a result that may go out after the party has walked on; in combat, events keep the tile where the fight began, since the party's moves are on the combat map and the log tells them.
`watch` writes "At [25,36]:" before an event whose tile differs from the last one a result gave, in such a line or in a now line outside combat, and keeps the log lines of different tiles in separate events.
An event whose first line gives a tile itself, as Look's, the get items window's and a conversation's start do, places the party well enough, so it gets no "At" line, and the party's tile counts as given.

The backend also replaces one function in the game's code, the wrapper that passes a conversation's text to the drawing code.
The game builds some answers in code and keeps them nowhere else, so the agent copies them on the way.
Unloading the agent puts the original code back.

For `automap`, the agent has the game redraw its AutoMap once into bitmaps of the agent's own, by pointing the game's panel surface and window DC at them for the length of the call.
It then puts back everything the drawing touches, so the screen and the game's own AutoMap stay as they were.

### The transcript

Results and `watch` give the message log as the transcript (`src/agent/avernum3/combat.c`), which adds what the game's lines leave out.
For it, the backend hooks the start of the game's two log functions and of the functions that change creatures, with the hooks that `ddraw.dll` can use too (`src/common/hook.zig`).
A jump replaces each function's first instructions and leads to a stub, which tells `combat.c` of the call with its stack, runs the replaced instructions and jumps on into the function.
For a hook around a function, the stub also swaps the return address for an exit of its own, so `combat.c` hears when the call returns and reads in memory what the call changed.
All the hooked functions are cdecl and return with a plain `ret`, so the hooks need no knowledge of their arguments.
A function that another hook already starts with a jump, such as one of `ddraw.dll`'s, is hooked in a chain: the stub follows that jump instead of running the function's own instructions, so both hooks run.
Unloading the agent puts back what its jumps replaced, and turns its stubs into plain jumps on, so a hook chained to one of them keeps working.
The agent's own checks, such as whether a walk met a message, read the game's ring of lines, which the transcript's additions would confuse.

| Address | Function |
|---|---|
| `0x4A57D0`, `0x4A58A0` | write a log line, `(text)` and `(text, flag)`, as `"%-69.69s"`; they write nothing while the byte at `0x4CC744` is 0, and the second also before a game is under way (mode below 10) |
| `0x47BF60` | damage a creature, `(creature, amount, type, ...)`, writing "takes N damage from fire." and the like |
| `0x47CB40` | the death check: kills each living creature below 0 health with `0x47CBC0(creature, 3, 1)` below −25 and `(creature, 2, 1)` otherwise |
| `0x47CBC0` | kill a creature, `(creature, kind, flag)`; for a party member it shows the death window before it returns |
| `0x479AC0` | heal a creature |
| `0x479CA0` to `0x47BD60` | put an effect on a creature: bless and curse (`0x479CA0`), sleep (`0x47A050`), paralysis (`0x47A1F0`), charm (`0x47A330`), slow and haste (`0x47A420`), webs (`0x47A530`), acid (`0x47A640`), forcecage (`0x47A8E0`), dumbfounding, terror, regeneration and others (`0x47AC90`), poison (`0x47BD60`), and the resistances (`0x479DB0`, `0x479EC0`); the creature is among the first three arguments, at a place that differs |
| `0x40A770`, `0x40B970` | attack in melee and with a missile, `(attacker, target)`; the free attacks of the move code (`0x47F970`) call `0x40A770` from `0x47FA1D` |
| `0x411240`, `0x40FF10`, `0x40C700` | cast a spell or use an item's, a monster's special ability, and a monster's turn |
| `0x40DEE0` | a creature's upkeep as its turn starts, `(creature)`: effects count down, poison, acid and regeneration |
| `0x40DD70` | start a round, writing "Starting new round." |
| `0x46D840`, `0x47F440` | a creature's step, `(creature, position, dx, dy)`, and the party's move |
| `0x45F410` | summon a creature |
| `0x444FE0` | open the get items window, `(member, at, place)`: from Look (`0x482C60`) with `at` 1 and the tile looked at, or from the g key (`0x494780`) with `at` 0, which gathers around the first party member's position (`0x4A69D0`) instead of `place`; it keeps the tile it used at `0xC6C474`; while it gathers the items, Item Lore may identify some, and it writes "(Item Lore ID's some items.)" |
| `0x4A4DF0` | describe a tile for Look, `(place)`, writing "You look at this space and see:" first |

The game writes the line for a hit after the damage, so the transcript holds the lines a hooked call writes until the outermost one returns, then puts each death and the health a hit left after the line that tells it.
A creature the party summons has attitude 0, below the allies' 4 to 9, with the turns it has left at +0x2E0.

So that a reader can place what the party finds, the transcript gives tiles where the game's lines leave them out: Look's line as "You look at [12,14] and see:", and the items the get items window opens with as "Get items at [26,36]:" or "Get items around [19,33]:".
The game passes a tile as x in the low byte and y in the high byte, outdoors counted from the loaded window, so the transcript adds the window's corner, as the state does.
The conversation in the state and in `watch`'s events has the speaker's position, which `watch` writes as "Talking to Provisioner at [12,14]".

## 2. Input

The game reads input only through window messages.
It doesn't call `GetKeyState`, `GetAsyncKeyState` or DirectInput.

| Address | What |
|---|---|
| `0x4088B0` | `GetMessageA` in the main loop; the return address is `0x4088B6` |
| `0x42401A` | `GetMessageA` in the modal dialog loop `0x423FD0` |
| `0x438B00` | Polls `PeekMessageA` for a key or a click, and removes it |
| `0x454EE0` | Removes every queued key and mouse message |

Both loops call `TranslateAcceleratorA`, `TranslateMessage` and `DispatchMessageA`.
The main window's `WM_KEYDOWN` handler only maps the numpad, the arrows, Escape and F1; letters, digits and punctuation act through `WM_CHAR`.
A `WM_KEYDOWN` and a `WM_CHAR` for the same letter therefore deliver it twice.

The `WM_KEYDOWN` handler ignores a key while the byte at `0xC8B73D` is set, and sets it after each key.
`WM_TIMER` 3, a 50 ms timer that only fires when the queue is empty, clears it.
Together with the two input flushes above, this is why quick or queued keys get lost.
The agent clears the byte before each key it gives the game, and gives the next key only when the game is waiting for input again.

The game runs four timers on its main window: 1 every 250 ms, 2 every 200 ms, 3 every 50 ms and 4 every 100 ms.
Timer 1 starts the next music track (`0x401830`) and lets creatures say their lines (`0x43E630`), and timer 2 runs AutoCombat (`0x40C520`), but only while the byte at `0x4B4278` is 1.
`WM_ACTIVATE` clears that byte when the main window loses focus (`0x408DF7`); nothing else reads it, and animations run regardless.
Sounds play through DirectSound buffers that `0x401F60` creates with flags `0xE2` (`0x401FA3`), without `DSBCAPS_GLOBALFOCUS`, so DirectSound mutes them while another window has focus.

Directions: north is y − 1, south y + 1, east x + 1, west x − 1.
The arrow keys move north, south, east and west; numpad 6, 8, 2 and 4 move north-east, north-west, south-east and south-west.
The game draws north towards the upper right of the screen, so numpad keys move by screen direction.

## 3. Modes and screens

| Address | Values |
|---|---|
| `0xC7B970` (i16) | 0 title screen, 2 party creation, 10 outdoors, 20 town, 30 combat |
| `0xC6C3EE` (i16) | 0 normal (the map takes keys and clicks), 1 look target, 2 talk target, 3 talking, 4 spell targets, 5 shop, 6 mage spells, 7 potion recipes, 8 get items, 13 character info, 14 help (F1, `0x41DD60`, which keeps the screen before it in `0xC6C31C` and puts it back), 16 abilities, 17 spell on a party member, 18 missile target, 19 first aid on a party member (`0x4990F6`), 20 priest spells, 21 file menu |
| `0xC5CA94` (i32) | The party's age in turns, the game's clock |
| `0x4BA2EC`, `0x4BA3EC` | The area name and the date shown under the map; button help replaces them while the mouse is over a button, so `0x42E1D0` is the way to work them out |
| `0xC64A78` (i16) | Current town; its strings are at `[0xC5CA88]`, 256 bytes each, string 0 the town name |
| `0xC6DD7C` (i16) | Active party member |
| `0xC89568` (i16) | Creature whose turn it is in combat; the turn order is `i16[120]` at `0xC0C218`, from slot `[0xC8AE6A]` |

## 4. Creatures and the party

120 records of `0x3D0` bytes at `0xC1BF70`.
Records 0 to 3 are the party, 4 and 5 are unused, and 6 onwards are the creatures of the current town or combat.
The save file stores these records as they are.

| Offset | Field |
|---|---|
| `+0x000` | i16 status: 0 absent, 1 alive, 2 dead, 3 dust, 4 stone |
| `+0x002` | name, `char[20]` |
| `+0x016`, `+0x07A` | effective and trained skills, `i16[50]`; the effective levels add bonuses, such as Intelligence's to Arcane Lore and Dexterity's to Tool Use |
| `+0x0DE`, `+0x0E0` | maximum and current HP |
| `+0x0E2`, `+0x0E4` | maximum and current SP |
| `+0x0E8`, `+0x0EC`, `+0x0F0` | experience (i32), skill points, level |
| `+0x0F2` | status effects, `i16[35]` (poisoned, blessed, hasted, webbed, …) |
| `+0x138` | 32 items of 10 bytes: slots 0 to 12 equipped, 13 to 31 the pack |
| `+0x278`, `+0x28C` | mage and priest spell levels, `u8[20]` |
| `+0x2C4` | attitude: 10 and above hostile, 4 to 9 allied, below 4 friendly |
| `+0x2CA` | dialogue; 0 or above means the creature talks |
| `+0x2CE` | action points in combat |
| `+0x2DA` | position, x and y bytes |
| `+0x380`, `+0x3A8` | the two lines the creature says, `char[40]` |

The party's leader is the first living party member.
`0xC6C476` is the centre of the view and lags behind when members switch places.
Gold is the i16 at `0xC5CA98`, reputation the i16 at `0xC5CA9C`.
The word the info screen gives the reputation is string resource 1600 + reputation / 6 ("Neutral" for 18 to 23).
Quest i (1 to 99) is current while the byte at `0xC65F8C + i` is 1, and its text is string resource 600 + i; jobs taken under Work For Hire are 4 records of 12 bytes from `0xC64CD6`, open while the first i16 is above 0.
The info screen builds its lists in `0x45FA90`.

Skills go up to 49.
The 30 that can be trained, 0 to 29, are named by string resources 2401 to 2430, and the info screen lists them in the order of the table at `0x4B6E00`, under the headings "Weaponry Skills:", "Magical Skills:", "Useful Skills:" (Tool Use, Nature Lore, First Aid and Luck) and "Special Skills:"; a special skill, 19 to 29, shows only once the member has it.
Skills 35 to 42 can't be trained: the game derives them from other skills, and items and traits raise them.
They are Health, Spell Energy, Poison Resistance, Magic Resistance, Willpower, Resist Elements, Item Lore and Rune Reading, named by strings 2436 to 2443 and described by 2485 to 2492, which give each one's base value, such as INT / 2 + PRI / 2 + ARC for Rune Reading.
`0x45EBD0(pc, skill)` gives a skill as the game uses it: the level at +0x016 with the bonuses of equipped items (`0x442630(pc, skill + 1, 1)`) and traits and the penalties of statuses; besides that, it only sets a negative value at +0x10C of the record to 0.
`0x446790(skill)` adds it up over the living party members, as when a place that teaches a spell needs the party's total Rune Reading (`0x4A0610`).
`skills` calls `0x45EBD0` for each skill.

## 5. Items

An item is 10 bytes: i16 type, x and y on the ground, charges (0 for a single item, otherwise the stack size or the uses left; the game only shows 2 and above), flags (1 identified, 2 not yours, 4 in a container, 8 cursed), a drawing offset, and an i16 enchantment.
The game passes an item by value as three dwords.
Item types are 500 records of `0x58` bytes at `[0xC69C88]`: +0 variety, +0x1A weight, +0x1E always identified, +0x26 name, +0x44 unidentified name.
Each variety has one equipment slot.
The pack is kept sorted without gaps, so pack slot numbers change after every change.
A stack is an item with charges above 1 that isn't a wand (variety 9), whose charges are uses.
Picking one up with Control held (`0x447210`) asks how many to take, lowers the slot's charges by that much (`0x447407`), and removes the slot only when all of it goes; the agent splits a stack the same way for `give` and `drop`.
While a shop that buys items is open, the inventory page `[0xC6C352]` is 5, and the inventory (`0x4A2AB0`) draws a sell button beside each identified, uncursed pack item, with the price `0x4A3D00(item)` returns.
That price depends on the item, the party's Barter and the shop, not on which party member carries the item.
Items on the ground of the current town are 300 records at `0xC01E28`.
Get items (`0x444FE0`) offers an item when a living party member is next to it, or within 5 tiles while no hostile creature is in view (`0x454650`), and the path to it is clear (`0x44FCC0(from, to, 1, 1)`).
While it tests a table, counter, bed or altar (terrain special 32), it clears that tile's movement mask, since items lie on them.

## 6. Maps

### Town and combat

64 × 64 bytes per layer, indexed x × 64 + y; the town size is the i16 at `0x4B42C0` + 2 × `[0xC6C3DE]`, from {64, 48, 32, 48, 28}.

| Address | Layer |
|---|---|
| `0xC029E0` | terrain |
| `0xC039E0` | floor |
| `0xC0B100` | movement mask: bit d set means side d blocks movement (0 north, 2 west, 4 south, 6 east, odd bits the corners); `0xFF` impassable |
| `0xC57320` | sight mask, laid out like the movement mask |
| `0xBFBC68` | 0x20 items here, 0x40 seen, 0x80 seen fully |
| `0xC3DC30` | barriers, webs, crates, barrels, mirrors |
| `0xC430F0` | spell fields |
| `0xC049E0` | heights |
| `0xC44120` | beams, in a town with beam puzzles |

Moving from tile A to its neighbour B in direction d is blocked when A's mask has bit d or B's mask has bit (d + 4) mod 8, or when a creature, a force barrier or a horse is on B.
The game's own check is `0x453850(loc, side)`, "is entering loc through side blocked", with loc as x | y << 8 and the sides numbered 0 north, 1 north-west, 2 west, 3 south-west, 4 south, 5 south-east, 6 east, 7 north-east (as `0x453D80(loc, dir)` steps); side + 10 ignores creatures, and outdoors it uses the terrain records, water floors and wandering groups instead of the mask.
`0x452C00(A, B)` compares the heights (`0xC049E0`, or `0xC59EF8` outdoors): 1 for the same level or along a slope, 0 for a step up that can't be taken, 2 for a drop, which the game offers as a jump.
The move code (`0x47F440`) asks first, then says "You fall." and deals damage by the height of the drop, or "You float to the ground." when a party member has featherfall; in combat it refuses with "You can't jump down in combat."
In town mode the party walks in a line: each living party member steps onto the tile of the living member before it.
A step onto another party member's tile switches the two ("You switch places."), and nobody else moves.
`0x44F940(x | y << 8)` tells whether the party can see a tile, and `0x44F9A0` whether it can see the creatures on it; "Sight and light" in section 6 describes both.
`0x453370` marks the tiles within 5 of the view's centre as they come into view: seen (0x40, `0x4240F0(x, y, 0)`) where `0x44F940` holds, a sight value of 2 or more, and seen fully (0x80) where `0x44F9A0` holds, a sight value of 3, so a party member saw into the tile and not only its edge.
A wall stands on a tile's edge, so the party sees a wall tile from the wall's side as seen but not seen fully, although the tile is ground to walk on from its other sides.
Routes and frontiers walk only on tiles seen fully (`route_seen`): taking seen as explored let frontiers walk out past the Tower of Magi's gate along the outer wall's tiles, whose outer side nobody had seen, and list the unexplored ground beyond them all round the tower.
The map, the explored count and everything else still take seen tiles as explored.
The Far Sight spell (`0x412F80` outdoors, `0x413082` in town) marks the tiles around its target seen fully and never seen (`0x413142`), so a tile with 0x80 and not 0x40 is ground that only Far Sight revealed.
Routes and frontiers count it as explored; `map` draws it only with `include_far_sight`, with its open ground as `;` and without the items or spell fields on it.

Every ordinary step that the move code makes gives free attacks (`0x47F970`), in town mode and in combat, to party members and creatures alike, and to each party member who follows the leader.
Before the mover leaves its tile, each creature that meets all of these attacks it with the melee attack routine `0x40A770(attacker, target)`:

- it is alive (`0x454C80`);
- it is on the other side (`0x40DCB0(mover, creature)`): attitudes below 4 are friendly and 10 or more hostile, two hostile creatures with different attitudes are on opposite sides, and a charmed creature, or a confused one when the game's turn counter at `0xC5CA94` is even, counts as on the other side from its own;
- it is on the same level as the tile left (`0x452C00` gives 1);
- it is not next to the tile entered (`0x44F650`);
- it can see the tile left (`0x44FCC0(creature, tile, 0, 0)`);
- the attack routine itself refuses an attacker that is asleep or paralyzed, one that isn't adjacent to the target with no wall or corner between (`0x453CA0`), and one in a forcecage, and it refuses to attack a target in a forcecage.

A target with sanctuary turns the attack away three times in four ("Attack failed: Target has sanctuary."), and an attacker with sanctuary loses it.
When the attacker is a party member, `0xC8B2F5` is 1 for the length of the attack.
A drop, which the game offers as a jump, a step to a tile that isn't adjacent, and a switch of places give no free attacks.

Terrain records are 80 bytes at `0xC751AE`; ids 240 to 255 in town come from `0xC8A7FA`.
+48 to +51 block the north, west, south and east sides, +52 to +55 block sight on them, +58 means the terrain covers the floor, and +74 is the special property: 11 container, 12 sign, 13 closed door, 15 and 16 locked doors, 17 switch or open door, 19 to 30 slopes and stairs, 32 table, counter, bed or altar, 34 bridge.
A door in a wall ("Wall w. Door", one terrain per side) blocks only the side it sits on, and the movement mask includes that side; an open one blocks nothing and marks its side with 2 in the sight bytes.
The game's sight test stops at a solid wall tile, so such tiles never get the seen flag, although the game draws them.
Floor records are 22 bytes at `0xC7A1AE`; +2 = 1 means the floor can't be walked on (water, darkness, pits), and +8 is the special property, as for terrain.
Specials 1 to 5 hurt a party member who walks onto the tile (`0x47FB10`), from the terrain, or from the floor where the terrain doesn't cover it.
Fire (1, Lava), cold (2, Icy Floor) and shock (3, Zap Floor) deal damage unless a party member has hovering feet (status 27); poison (4) and disease (5), both Swamp, strike by chance unless one has safe travel (26) or hovering feet.
A skill roll sometimes finds a safe path instead ("You navigate a safe path through this dangerous terrain.").
`0x483880(status)` is the party-wide check: whether any living party member has the status effect.
Terrains 13 to 23 are roads, and 218 to 221 roads on slopes.
A trapdoor is one of a town's own terrains (240 to 255) named "Trapdoor", with no special property; walking onto it starts the special node of the rectangle on its tile.
A town's special-node rectangles are 60 at `0xC895AC` (top, left, bottom, right as i16), with their node numbers as bytes at `0xC8978C`, 250 and above unused; entering one starts its node (`0x47FB10`).
The move code runs the node only for a step whose new tile is inside the rectangle and whose old tile isn't (`0x480115` to `0x480142`), and when the node refuses the step (`0x47EC60` returns 0), the party stays where it was.
The loader reads the town's record of `0x18F2` bytes into `0xC89570` (`0x426111`), so the rectangles are at +0x3C in the record and the node numbers at +0x21C.
The map marks only rectangles of up to 4 tiles, as larger ones are mostly rooms with a message on entering, and lists the larger ones in `features` without a symbol (`write_large_events`); routes keep out of all of them (`route_step_cost`): in the Portal Fortress, rectangle 16 (node 2) covers the 3 by 3 tiles x7–9, y41–43 on the portal's dais, and stepping into it asks whether to step into the portal.
Terrain names are at `[0xC69C88] + 0xBFE0 + id × 20` and floor names at `[0xC69C88] + 0xD3E0 + id × 20`.

### Beams

In a town where the i16 at `0xC89F50` isn't 0 (1 or 2), the town's own terrains 240 to 249 make up beam puzzles, which the game traces in `0x49E1B0`:

| Terrain | Piece |
|---|---|
| 240 to 243 | Beam Projector, facing north, west, south and east |
| 244 | Energy Source |
| 245 | Destroyed Source |
| 246, 247 | Mirror, fixed |
| 248 | Energy Receiver |
| 249 | Broken Projector |

The pushable mirrors are bits 0x80 and 0x02 of the object layer (`0x424600`, `0x424730` read them), and turn a beam as terrains 246 and 247 do: 0x80 takes a beam heading north to east, east to north, south to west and west to south, as `/` does on a map with north at the top, and 0x02 takes north to west, west to north, south to east and east to south, as `\` does.
Pushing one, in the move code (`0x4805C8`), logs a line, moves the bit to where `0x454720` says the mirror stops ("Pushing"), and traces the beams again.

The tracer clears the beam layer, `0xC44120`, and then starts a beam at each projector that has an energy source on one of its four sides, heading the way the projector faces.
A beam keeps to the height of the projector's tile and steps with `0x453D80`; on each tile it passes, it writes into the beam layer the height × 10 plus 1 for a beam heading north or south, 2 for one heading east or west, or 3 where both cross, and a mirror turns it.
It stops where `0x49EA30` says it can't go on, or at the next tile when that is an Energy Receiver, which it turns into an Energy Source with "One of the energy crystals has been charged." if the party can see it, a projector, which it turns into a Broken Projector, or one of terrains 101 to 105, which it turns into 109, each on its height.
The tracer starts again until a pass changes nothing, since a new energy source can power more projectors.
Called with 1, as at the end of a turn (`0x414B20`), it then hurts each creature standing in a beam on its tile's height (`0x410E10`); `0x49E950`, called when a creature has acted (`0x498BC5`), does the same for one tile.

`map` draws the pieces and the beams from the beam layer and the tile's height, the game's own test, and follows each powered projector's beam through the layer at the projector's height, turning at mirrors, until the next tile holds no beam heading its way; the tile past the end is where the beam stopped.
Following the beam at the tile's height instead would end it at stairs, or anywhere the ground changes height under it.
The path goes on through tiles the party hasn't seen, which its segments leave out, and `map` lists it when a tile of it that the party has seen, or its projector once seen, is in view.
It draws the mirrors as the box drawing diagonals `╱` and `╲`, since JSON would write `\` as `\\` and shift the rest of the row.

For `watch`, `record_beams` (`src/agent/avernum3/beams.c`) keeps a copy of the beam, object and terrain layers, and when one of them changes, compares the puzzle with the last one it saw: the mirrors, the pieces, and a hash of each powered projector's path.
On tiles the party has seen, the beams event gives a mirror that moved, or the mirrors removed and added; the pieces that turned into others; the paths that changed; and the projectors that stopped firing.
Entering a town with beams isn't an event; changes after that are.
With the setting at 2, the game's step check (`0x453850`, from `0x453BC0`) also blocks a step onto a tile with a beam on its level, unless a pushable mirror stands there; a beam turned onto a creature still hurts it until it steps out.
`move` and `goto` count a tile with a beam as ground that hurts where the setting is 1, and as blocked where it is 2: `move` and `push` don't step into it, and `goto`'s route already keeps to the game's step check.

### Pushing

Walking into a crate (bit 0x20 of the object layer), a barrel (0x40) or a pushable mirror (0x80, 0x02) pushes it, in `0x47FB10`, which the town move code calls before the mover steps; a monster whose i16 at +0x2CC is below 0 doesn't push.
A party member's push logs "You push a crate.", "You push a barrel." or "You push a mirror.".
After a crate or barrel, the move goes on and the mover steps into the tile the object left; after a mirror, `0x47FB10` returns no (`0x480669`) and the mover stays where it was.

`0x454720(mover, object)` decides where the object goes, starting from the tile beyond it, the object's tile plus its offset from the mover:

1. When the floor there is water (23 to 36, 60 and 61) and `0x44FCC0(mover, beyond, 0, 0)` holds: "It sinks into the water.", and the object is gone.
2. When the floor there is a pit (56 and 80) and `0x453C50(object, beyond)` allows the step: "It falls into the pit.", and the object is gone.
3. When `0x453C50` allows the step there, the tile has no crate, barrel or mirror, and `0x452C00` doesn't call it a step up too high: the tile beyond.
   A beam on that tile doesn't count, since the check clears the beam layer there and puts it back afterwards.
4. Otherwise `0x45E5F0(object, 1)` tries random tiles up to two away from the object for a free one, and the object goes there if it is next to the object (`0x44F650`), or else onto the mover's tile.

`0x453C50(from, to)` holds when the tiles are next to each other (`0x44F650`) and `0x453850` doesn't block `to` on its side facing `from`, creatures included.
Tested on mirrors in the Concealed Tunnel: a diagonal push goes straight on like any other; a party member on the tile beyond blocks it, so the mirror lands elsewhere; and a push across a wall between the party and the mirror doesn't happen at all.
A mirror against a wall isn't stuck, since pushing it into the wall still moves it to a free tile next to it.
`push` (`actions.c`) finds where the object went by comparing the object layer on the 3 × 3 tiles around it before and after the push.
It refuses floors 23 to 36, 56, 60, 61 and 80 beyond the object without the other checks of steps 1 and 2.
After a mirror it leaves the party where the game does, since a beam may now run through the mirror's old tile, and only steps into that tile itself before pushing the mirror again.
`move` refuses a step into one of these objects, and `goto` refuses one as its target; its route keeps off objects already (`route_cost`).

### Outdoors

A 96 × 96 window of four 48 × 48 sections: terrain `0xC070D0`, floor `0xC40988`, explored `0xC19B70`, indexed x × 96 + y.
The world is 9 sections wide and 10 high.
After each step, the outdoor move code (`0x4975D0`) moves the window one section west, east, north or south (`0x428410`, `0x428AD0`, `0x4290B0`, `0x429690`) when the party's window position is below 9 or above 86 on that axis and the window's corner, 0 to 7 across and 0 to 8 down, isn't at the world's edge.
So `goto` takes a position anywhere in the world: while it is beyond the window or unexplored, each step heads for the explored tile the party can reach that is nearest it (`far_goal`), and the window moves on as the party nears its edge.
The party's window position is at `0xC60564` and the window's corner section at `0xC60560`; world coordinates are corner × 48 + position.
The loaded sections are at `0xBF3B78 + slot × 0x203C`, with 8 town entrance rectangles at +0x1C2C and their town numbers at +0x1C6C.
The party enters the town when a move ends inside a rectangle (`0x492270`), so every tile the party can step onto in it is an entrance, not only the one drawn as the entrance.
Each section also has 30 special-node rectangles at +0x1B00 (top, left, bottom, right as i16, used when right is above 0) and their node numbers as i16 at +0x1BF0.
A move from outside one of the party's section's rectangles into it runs its node (`0x47F440`).
Using a Look target next to the party (`0x482C60`) also runs the node of each of the first 20 rectangles of the party's section that holds the target's tile.
Its only caller is the click handler's Look case (`0x4924B7`), which a click reaches only inside the tile of one of the targets the game offers (`0x492420` tests each target's tile in turn), and outdoors those are the party's own tile, signs and wandering groups.
So only a target with a node on its tile runs it, such as a container, statue or body in a town or dungeon; a tile that isn't a target, such as a pile of bones outdoors, never does.
The agent marks the rectangles of up to 4 tiles as special encounters, and routes keep out of rectangles of any size, as in towns.

Special nodes below 10 have one-time flags, 30 bytes for each town at `0xC5CA9E + town × 30`, and for each outdoor section as town 200 + section, where sections are numbered y × 9 + x across the world.
The node runners do nothing for a node whose flag is set: `0x47EC60` in town for nodes 1 to 9, with the current town from `0xC64A78`, and `0x46DC00` (sections below 45) and `0x4729D0` outdoors for nodes 0 to 9.

The node number also says what kind of event it is:

| Node | What runs | Flag |
|---|---|---|
| 1–9 | the town's or section's own code | the one-time flag above |
| 10–99 | the town's or section's own code, each time; in town `0x47EC60` picks the town's function from the table at `0x4C72F0` | none, though the code may keep a flag of its own, such as byte 11 of the Portal Fortress's 30 for its coded scroll |
| 100–199 | a description of the place, one string, once (`0x49F7A0`) | shown, at 100 × group + node % 100 |
| 200–249 | the same with two strings (`0x49F7D0`) | the same |

In town the shown flags are at `0xC64BD2`, and the group is the town's string list: `0x34` + (town − town % 4) / 5 below town 20, `0x34` + town / 5 below 40, and `0x3C` + (town − 40) / 10 from 40.
The string is 15000 + (list − `0x34`) × 200 + node % 100 in the game's string table (`0x4A5F60`).
Outdoors the shown flags are at `0xC668BA` and the group is the section / 10, whose strings are in list `0x50` + group.
`0x478F00` clears both sets of flags for a new game.
Most nodes from 10 to 99 are things the party can use again: in Lorelei the wheels at the four gates (20 to 23, which open and close the gates), in the Portal Fortress the beds, the book pedestals and a lever.

The map, `features` and routes leave out an event whose node has its flag set, and a description that has shown.
Only the current town's name is in memory.
Wandering groups are 30 records of `0x34` bytes at `0xC638E4`: +0 active, +2 heading, +4 four monster types, +0xC four counts, +0x26 contact from afar, +0x2A behaviour, +0x30 the window position.
After each of the party's actions outdoors, the click handler calls `0x40E8F0` (`0x491DC1`), which starts the encounter of a group within one tile of the party (`0x44F650`), or within 8 tiles (`0x44F550`) when +0x26 is 1 or more: a fight, or the group's own dialog, as the giant lizards by the Portal Fortress have.
A group whose dialog the party leaves stays where it is, so every step beside it starts the encounter again; routes keep off the 8 tiles around each group (`route_step_cost`).
`0x45E020` moves the groups by their behaviour % 10: 0 steps toward the party, 1 stays, 2 mostly keeps its heading, and 3 moves in a way not read here.

### Boats and horses

Boats are records of 10 bytes at `0xC64A7A` and horses at `0xC64BA8`; there is room for 30 of each, and the game uses 25.
Each holds the town position (+0), the position in its section (+2), the section (+4), the town as an i16 (+6, below 0 outdoors), whether it exists (+8) and whether it belongs to someone else (+9).
The i16 after each array, `0xC64BA6` for boats and `0xC64CD4` for horses, is the record the party is using, or −1.
`0x4A6A20(loc)` and `0x4A6B80(loc)` return the boat or horses at a town or window position that the party isn't using, or −1.

### Leaving a town

The town proper is the rectangle at `0xC897F8`: i16 top, left, bottom, right.
`0x44F830(loc)` says a tile is out of town when it lies on that rectangle's edge or outside it; when a town loads, creatures and items out of town are removed.
After a step in town mode, the click handler (`0x4921EC`) leaves the town through `0x49AC90` when the party stands out of town and not on the map's outer edge; it doesn't ask first.

### Sight and light

The sight values (`0xC46B68`, 96 bytes to a column even in town) are filled as needed by `0x44FA70` and cleared after each move by `0x44F8B0`.
On the town map a tile's value is 3 when a living party member's line of sight, `0x44FCF0(from, to, 1, 0, &side, &inside)`, reaches into it, 2 when the line reaches only the side of the tile, and 1 otherwise.
`0x44F940` tests for a value of 2 or more, and `0x44F9A0` for 3, or true outdoors; the agent counts a creature as seen by `0x44F9A0`, as the view and the fire command do.
The line reaches 10 tiles (`0x44F610`), sees everything in an outdoor combat, and with its third argument set needs light on the tile: `0x453F80(loc, 0)`, the light from the neighbours the tile is open to, or `0x453F80(loc, 1)`, its own, above 0.
A dark tile therefore gets the same value as a tile behind a wall, so to tell an enemy in the dark from one out of sight the agent draws the line again without light, `0x44FCC0(from, to, 0, 0)`.

On the town map a tile's light (`0x453F80`) is its value in the light layer (`0xC059E0`), plus 2 to 10 from the sky by the time of day (`0x454460`) unless the town is underground (`0x4242B0`, the per-town flag at `0x4B8A70`), plus the most that a living party member gives: `0x453EF0()` minus its `tile_distance` from the tile.
When the town's lighting, the i16 at `0xC897E6`, is 0, every tile has a light of at least 4.
`0x453EF0` is 200 outdoors, and elsewhere 2, plus 1 for each of 1, 10, 20, 50, 75, 110 and 140 that the party's light, the i16 at `0xC6055E`, is above.
The Light spell raises the party's light (`0x4121F1`); each turn `0x40E2C0` lowers it by 1, by 9 more at lighting 2 while the i16 at `0xC6C354` is 1, and sets it to 0 at lighting 3.

## 7. Dialogs, conversations and targeting

The dialog engine is the one of Blades of Exile.
A dialog slot (15 of them) is open while its i16 at `0xC6C32A` is 0 or above; the open dialog with the highest value takes the input.
Its 500 items share arrays by template id: text at `0xC508C8` and `0xC67F80`, keys at `0xC5C31C`, rectangles at `0xBFE0F0`.
Template buttons take their labels from `0x4B83A8`; the custom choice dialog (900), used for locked doors and special encounters, from string resources 300 onwards.

Once no party member is alive (`0x436DC0`), the click handler opens the death screen (`0x491E58` calls `0x497340`): dialog 1072, or 1085 after the game is won, asking "Care to try again?" with Restore (1), Restart (2) and Quit (3).
Restore calls `0x424EC0` to load a game, and the screen returns once a living party has loaded; otherwise it asks again.
Calling `0x424EC0` from inside the screen's dialog loop loads the game but leaves the screen waiting for its answer, so `load` presses Restore instead, and refuses under any other dialog of a game in progress.

The conversation is drawn in the main window while the screen is 3.
The option nodes are at `0xC563A0` and the dialogue block at `[0xC69C84]`; `0xC6C464` and `0xC6C460` say which texts are shown.
The keys `1` to `8` choose an option and Escape ends the conversation.
The node handler `0x419070` draws the two texts and the options through `0x464E30`, which only passes them on to `0x464E60(text 1, text 2, options, 0, 0)`.
A text built in code, such as gold handed out or a refusal, has the id −1 and lives only in the handler's stack, so the agent replaces `0x464E30` with a jump to a copy of its own.

For `watch`'s `chose`, the agent redirects the calls that find what a key or click picks, and records the pick before the game acts on it (`backend.c`):

- The dialog engine's input handler `0x498F10` finds the item a key, a character or a click hits with `0x421390`, `0x421530` and `0x4212A0` (calls at `0x499689`, `0x4996A7`, `0x4996D9` and `0x499712`), which return the dialog's template, or −1, and write the item's number in the dialog, the `number` the state gives a button, through their last argument.
- Every conversation option is picked through `0x41DAD0(x, y, …)`, which tests the point against each option's rectangle at `0xC56320` with `PtInRect` and runs the option's node: from the click handler (`0x491869`), which takes 235 off a click's y in the conversation area `[0xC0A4D0]` after taking off the interface offset below, and from the key handler (`0x495F97`, `0x495FD7`), which turns the keys `1` to `8` into a point in that option.

Each redirected call checks that its site still calls the game's function before changing it, and the agent puts the calls back when it unloads; a wrapper on the stack keeps the agent loaded like the `GetMessageA` hook does, since the game may open a dialog inside the call it wraps.

The main window procedure passes a click to the click handler `0x491680` with the position in the message (`0x408C09`), which ddraw.dll has scaled to the game's 800 × 600 client area, and the click handler first takes off the interface offset with `0x4A6530`: x less the i16 at `0x4B42B8`, y less the i16 at `0x4B42BC`, and both less the i16 at `0xC6C34E`, (10, 10) in play.
Rectangles such as the conversation's options are in these interface coordinates, so a click at one with the `click` tool, which takes client coordinates as a screenshot shows them, adds the offset; tested with Carson's options, where a click 10 pixels short landed on the option above.

Look, talk, missiles and spells list their targets as 50 x, y pairs at `0xC67DE4` (window positions outdoors), and put the letter `a` + i on entry i of the first 26.
A letter key clicks the target's tile through the click handler `0x491680(x, y, 0, -1, 0, 0)`: `0x431640` gives the tile's rectangle in the view, and the click lands at its left + 0x17, top + 0x18.
A click in these modes only counts inside the tile of an entry (`0x492420`), so open ground and water can't be looked at, and the entries after the 26th can only be clicked.
In town, a click in a corner of the view scrolls it instead (`0x4973F0`).

`0x482650(kind, range)` builds the list in rings of growing distance (`0x44F550`, rounded) from the centre, the acting member in combat, the party outdoors and otherwise the active member, out to the range: 8 for Look.
It only takes tiles on the map (`0x44F830`) whose sight value (`0x44FA00`) is above 2.
The sight value is cached at `0xC46B68` (x × 96 + y); in town `0x44FA70` sets it to 3 when a living party member sees into the tile with light on it (`0x44FCF0` with need_light 1), 2 when one only sees its edge, and 1 otherwise, so an explored tile out of sight now isn't offered.
For Look (kind 1), a tile is a target when it has:

- in town and combat, a creature (`0x453DE0`) that isn't a party member or of kind 24, items on the ground (bit 0x20 of the tile flags, `0x452E60`), or an object of the layer's bits 0x04 to 0x80 (`0x424330`): magic barriers, webs, crates, barrels and the 0x80 mirrors, but not the 0x02 ones;
- anywhere, a terrain whose record has byte +61 or +62 set, or special 11, 12 or 17;
- outdoors, the party's own position or a wandering group's (`OUTDOOR_GROUPS`, `0xC638E4`, active when the first byte is 1, with the position at +0x30).

Among the game's own terrains (0 to 239), byte +61 and special 17 mark the open doors (69 to 72, 85 to 88), and special 17 alone the Fence Gate (132).
Special 11 marks the containers: Box (133, 134) alone, and with +62 Body, Desk, Dresser, Bookshelf, Beehive Oven, Pile of Sacks, Pots, Cart and Sarcophagus.
Special 12 marks the Signs (148 to 150) and the Obelisk (151).
Byte +62 alone marks Fence, Pile of Wood, Pillar, Huge Pillar, Shining Altar, Potted Plant, Statue, Empty Cauldron, Pot of Coals, Watchtower and Cauldron of Goo.
No other terrain is a Look target, so tables, beds and most furniture are offered only with items on them, and a town or dungeon on the outdoor map isn't offered at all.
Outdoors the terrain flags count as in town, so a sign by a road is offered; next to the Portal Fortress the game offered the party's tile, a sign and a wandering group, and none of the fortress's entrance tiles.
Kind 1 runs only the branch from `0x482932` to `0x482A2E` (the jump table at `0x4C7710`); there is no check for boats or horses.

Looking at a target (`0x4924B7`) writes its description to the log (`0x4A4DF0`).
`0x4A4DF0(location)` describes any location: "You look at this space and see:", then the party or a group, creatures, items ("Many items" past a few), webs, crates, barrels, barriers, blood stains, slime, bones and rubble, and the terrain.
For a position or creature that the game doesn't offer, `look` leaves Look mode and calls it itself when the view draws the tile (within its reach, sight value above 1).
Its text names only the terrain, so outdoors `look` adds the town whose entrance rectangle takes in the tile, as `map` draws `T`, with its name.

The game keeps a town's strings, string 0 its name, only while the party is in it, so `towns.c` reads other towns' names from the data files where the loader `0x425F80` finds them.
The folder is the text at `0xC8AEEC`, such as `C:\GOG Games\Avernum 3\Data\`; towns 0 to 199 are in `Town.dat`, and the rest in `Avernum3.dat` as town − 200.
The file starts with a header of `0xDBEA` bytes, whose numbers are big-endian (`0x42B750` swaps them): byte 6 + n is town n's size class (0, 1 or 2 for 64, 48 or 32 tiles across), the i16s from +0xCE are five sizes for each town, and the 200 i16s from +0x89E sizes that come before the towns.
Town n starts at `0xDBEA` + `0xE7E0` + the 200 sizes + the five sizes of each town before it.
There a record of `0x18F2` bytes holds the lengths of the town's 140 strings from +0x920; the terrain follows, `0x4000`, `0x2400` or `0x1000` bytes by size class, and then the strings.
When the target is next to the centre or a living party member stands within one tile of it (`0x45D950`), the game then also uses it (`0x483010`, `0x482C60`), and in combat says "Can't search during combat." instead.
Using clears a web ("You clear the webs."), searches a crate, barrel or container (`0x444FE0`), reads a sign (`0x41DF00`), and changes a switch's terrain (`0x454970`), which closes an open door or gate.

The message log is a ring of 70 lines of `0x48` bytes at `0xC3EC48`; the game writes the line `[0x4CC638]` next.

The lists scroll with five scrollbar controls, children of the main window: the message log `[0xC5C780]`, the inventory `[0xC5C524]`, the shop `[0xC66E0C]`, and the Character Info screen's list in the middle `[0xC69FC0]` and list at the lower right `[0xC67E84]`.
The lower right list shows the traits or the spells, by the screen's tab.
Its spell tabs list all 20 spells of a circle, and the description `0x462160` shows for a spell is built from string resources and tables.
Mage spell n has its name at string 1801 + n and its description at 1841 + n; for priest spells they are 2101 + n and 2141 + n.
The bytes at `0x4C85F8` (mage) and `0x4C860C` (priest) give the Mage Spells or Priest Spells skill needed to cast it, and those at `0x4C8620` and `0x4C8634` pick which of the strings 1864 to 1869 says when it can be cast.
They send the main window `WM_VSCROLL`, which moves the list and redraws it; a click on them through the game's click handler does nothing.

The Get window (screen 8) lists the floor items within reach as i16 entries at `0xC00460`, 310 for none, and shows 20 of them, keys a to t, from entry 12 × the i16 at `0xC6C38C`.
Its two arrows, drawn while entry 18 is in use, move that value by 1 between 0 and 16 and redraw the view (`0x492F58`, `0x492F94`), so entries past 16 × 12 + 19 never show.
Taking an item closes up the list, and when entry 18 is no longer in use the window scrolls back to 0 (`0x493532`).
`get_items` sets the value as the arrows would before pressing the key of an item on a later page.

### The AutoMap

The inventory panel shows either the inventory or the AutoMap; the i16 at `0xC6C310` is 1 for the AutoMap.
`0x49C370(mode)` draws the AutoMap, 4 pixels per tile, into the panel's surface `[0xC6C230]`, copies it to the window and adds the party's markers.
In combat the jump at `0x49DEE7` leaves the markers out; `ddraw.dll` takes it out, so with that DLL the agent's `automap` shows them in combat too.
It shows the whole town (offset 6, 38 or 70 pixels for towns of 64, 48 or 32 tiles), or 48 by 48 tiles outdoors.
Mode 10 redraws it all and clears the 512-byte record of drawn tiles at `0xC388F0`; other modes add the tiles not drawn yet.
While the panel shows the inventory, mode 10 only sets the byte at `0x4CA088`, which makes the next showing redraw it all.
It changes no game state: its only writes are that record, the bytes `0x4CA088`, `0x4CA0CC` and `0x4CA0CD`, and six brushes and pens it creates once.

The terrain area is drawn into the surface `[0xC69F54]` (512 by 392, first loaded from graphic 801) and copied to the window from there (`0x431CB3`); the part the terrain area shows is the RECT at `0x4B4304`, 8 to 504 by 8 to 384.

The game's offscreen bitmaps are surfaces: blocks of at least `0x7C` bytes with the value at `0x4B5B48` at +4 and an `HBITMAP` at +8.
`0x437130(source, rect, destination, rect, raster, kind)` copies between them (rectangles as four ints, raster 0 for a plain copy); with kind 1 the destination is the window, drawn through the DC at `0xC5C97C`.

### Spells

`0x47B5E0(pc, priest, spell)` tells whether a party member can cast a spell: whether the place allows it (`0x4C8620` for outdoors, town and combat), the member has the Mage Spells or Priest Spells skill (`0x4C85F8`), knows the spell, and has the spell points it costs.
The cost is the byte at `0x4C85D0` (mage) or `0x4C85E4` (priest), whatever the level the spell is known at, and casting subtracts it (`0x414342`).
Choosing a spell from the list (`0x4927B0`) also needs a soul crystal, the byte at `0xC64864`, for mage spells 11 and 12.
`0x482330(pc, priest, spell, item)` then starts the spell.
It refuses in an antimagic field (bit 0x08 of the spell fields at `0xC430F0`), and refuses a mage spell after 5, "stronger than Slow", while the member wears an item whose type has an i16 above 0 at +8, unless the member's byte at +0x2A7 is above 0 or the game picks the member's targets itself (`0x414A80`: charmed, or confused on even turns).

Return Life, priest spell 16, takes a party member who is dead, dust or stone (`0x4938BB`).
It raises the dead from level 2 on and dust from level 3 on, and in every case needs Balm of Life, whose item type has ability 33 in the i16 at +0x16 (`0x41406F`).
`0x4435A0(ability, keep)` looks through the items of every party member present for that ability, and without keep uses up one of the first it finds, so the balm can be in anyone's pack.

What a spell is aimed at is the byte at `0x4C8648` + 25 × priest + spell: 0 nothing, so the spell goes off at once; 1 a party member and 2 a dead one, through the screen that asks for a party member (17); 3 creatures, through the spell target screen (4).
Haste, mage spell 4, needs no target when the caster knows it at level 3.
For creatures, `0x414530` sets how many targets the spell takes, the i16 at `0xC6C3DC`, which each target chosen lowers; at 0 the spell goes off.
The number comes from the caster's spell power, `0x414480(pc, priest)`: Intelligence, Mage Spells or Priest Spells, and Magery, plus the level / 7 + 3 when the byte at +0x2A7 is above 0, plus 3 for an equipped item with ability 47 (mage) or 48 (priest).
With power p and the level l the spell is known at, mage spell 5 takes p / 10 + 1 + l targets, mage spells 6, 10 and 16 and priest spell 13 p / 8 + l, mage spell 19 p / 12 + l, priest spell 4 p / 4 + 1 from level 2 on, priest spell 5 three from level 2 on, priest spell 14 p / 12 + 1, priest spell 15 l, priest spell 17 p / 12 + 2, and every other spell one; the result is kept between 1 and 8.

### Potions

Make a Potion is the first of a party member's abilities (`u`, then `a`), offered outside combat to one with Potion Making (`0x47DA60`).
It opens the recipes, screen 7, where the letter `a` + *r* makes recipe *r* of 17 (`0x492C8B`), if the party knows it, the byte at `0xC64836` + *r*, and the member has the Potion Making it needs, the i16 at `0x4C86C4` + 2 × *r*.

`0x47B7D0(pc, recipe)` makes the potion.
It refuses without a free pack slot, even when the potion would stack, and without the ingredients, and leaves the recipes open then.
A recipe has up to four ingredients, as the abilities that `0x4435A0` looks for among the party's items, in tables of 17 i16 at `0x4C3F5C`, `0x4C3F80`, `0x4C3FA4` and `0x4C3FC8`: 214 Healing Herbs, 215 Spiritual Herbs, 216 Energetic Herbs, 217 Graymold, 218 Toadstools and 219 Mandrake, which are also the numbers of those item types.
The game uses up one of each, then rolls 0 to 100 against 50, plus 8 for each level of Potion Making above the one needed; a higher roll fails, and the ingredients are lost.
The potion, the item type in the table at `0x4C3FEC`, goes into the member's pack, or on the ground when the member can't carry it.
String 7501 + *r* names the recipe and 7518 + *r* describes it; the item can have another name, as the Hasting Potion makes a Haste Potion.

## 8. Game functions the agent calls

All are cdecl.
The agent calls them from its `GetMessageA` hook, at the main loop, as the game's own click handlers do.

| Address | Function |
|---|---|
| `0x4257C0` | save the game (1 asks for a file name first) |
| `0x424EC0` | load a game |
| `0x443EC0`, `0x443CD0`, `0x442E80` | equip, take an item from a slot, add an item to a pack |
| `0x444AC0`, `0x444490`, `0x480E90` | give, drop, use an item |
| `0x417300`, `0x4170A0` | buy a shop entry, leave the shop |
| `0x4A3D00` | what the open shop pays for an item |
| `0x4438B0`, `0x443860`, `0x443920` | the weight a party member carries, the most they can carry, and an item's weight, all in tenths of a pound |
| `0x44F650`, `0x44F550` | whether two tiles are adjacent, and the straight-line distance between them, rounded |
| `0x415F40`, `0x416BC0`, `0x416240` | open the character screen, raise a skill, close the screen |
| `0x496690` | switch places (called once for each of the two members) |
| `0x4A2A10` | set the active party member |

Spending action points (`0x47D570`) subtracts the cost and stops at 0, so a party member with any points left can still attack or cast as the last action of the turn.
Firing (`0x494780`, `0x40A770`) needs a missile weapon in slot 2; a bow (variety 6) also needs ammunition in slot 12 that isn't bolts (24), and a crossbow (22) ammunition that isn't arrows (23).
The fire command offers as targets (`0x482650`, called with range 8) the creatures within `tile_distance` 8 on tiles with a sight value above 2 and a clear line of fire, `0x44FCC0(from, to, 1, 0)`, leaving out creatures in a forcecage (+0x12C above 0) and creatures of kind 24.
A creature in a forcecage can't be attacked in melee either.

Each creature's turn in town chooses what to go for with `0x40C700`: every living creature within `tile_distance` 7 on a clear line, `0x44FCC0(from, to, 0, 0)`, that isn't of kind 24 or in a forcecage, and of those the nearest hostile one.
Light plays no part, so a monster in the dark can go for the party while the view doesn't draw it.
In an outdoor combat (`0x424300`) there is no distance limit.
The terrain view draws tiles up to 8 from the party, or 9 in town and combat and 10 outdoors with the larger view, which the i16 at `0x4B4300` selects (`0x42F1D4`); it draws creatures only on tiles whose sight value (`0x44FA00`) is above 2.
A creature's kind is the i16 at +0x2C0, copied from its type.
Kind 24 is invisible, such as a Black shade: the game never draws it (`0x432682`), and Look, target lists and the creature details at a tile (`0x4A4FE6`) all leave it out, but it fights like any other creature.
The agent never shows it on the map, and lists it as an enemy, marked invisible, once it can go for the party.

A shop lists mage spell n as entry code 800 + n and priest spell n as 900 + n.
Spells go up to level 3.
`0x417300` raises a spell from level 0 to 1 or from 1 to 2, and at level 2 or above it refuses with a message in the shop window only; the list (`0x418200`) prices such a spell at 0, and the shop shows "Can't learn spell better here." (`0x463870`).
The agent doesn't apply this rule itself: `buy` reports the level the shopper has after the game's routine returns.

`0x417300` gives every outcome of a purchase through `0x464A00(text)`, which copies the text into `0xC59DF8` and draws it as the shop window's line: "You purchase an item.", "Can't carry any more items.", "Not enough cash.", "Item is too heavy.", "You own too many of this.", "You can't buy this skill above level 5 here.", "You pay the healer." and the like.
`buy` clears the first byte of that text before calling the routine, reads it back afterwards, and takes a purchase as made when the party's gold went down.
Selling adds the price to the gold and caps it at the limit in the inventory's click handler (`push 15000` at `0x4946A4`, which `ddraw.dll` changes to 30,000), as that does, so near the cap the shop takes the item and pays less than its price; `sell` refuses a sale that would go over.
The click handler's sale (`0x49465B`) writes nothing to the log or the shop's line, so for `watch`, `record_trade` (`events.c`) takes a rise in gold while a shop is open as a sale and a drop as a purchase, and finds the items by comparing each member's items, kind by kind, with the last time.
Using an item logs "Use: Healing Potion" without the user's name, giving an item logs "Tamsin gets Bread." as a find does, and dropping, equipping and unequipping log nothing.

So the `inventory` event comes from the item routines themselves, which the backend hooks (`event_call_entered` and `event_call_returned` in `events.c`), rather than from comparing packs, which took an item on the cursor for one used up:

| Routine | Arguments | Event |
|---|---|---|
| `0x447210` pick up | `(member, slot, source, whole stack)`, member -1 for the ground | none: the item on the cursor is noted as lifted, with its member, or the ground, and whether from an equipped slot |
| `0x444AC0` give | `(from, to, item)`, returning 1 when it went | given, from the member it was lifted from; to the member it came from, unequipped if it was lifted from an equipped slot, otherwise none |
| `0x443EC0` equip | `(member, item, print)`, returning 1 when it went into an empty slot | equipped, and given before it when lifted from another member; returning 0 with another item on the cursor, it swapped them, and the old one is lifted from the equipped slot |
| `0x444490` drop | `(member, item, place)` | dropped in town and combat; outdoors, where the game asks first, thrown away once the cursor is empty |
| `0x447060` let go | `(back to where it came from)` | unequipped when an item lifted from an equipped slot goes back, into the pack; otherwise none |
| `0x443E10` use a charge | `(member, slot)` | used, named as it is before the charge goes; not for an equipped slot, so that arrows fired don't count |

Where no item was lifted, as when the agent's tools call give, equip and drop, the routine's member is whose the item is; the unequip tool moves the item without these routines and notes the move itself.
For a give or an equip to count only when it worked, the hooks' exit has what the function returned in eax, which the exit stub pushes into the slot that then takes the return address (`src/common/hook.zig`).

Training writes nothing to the log either.
Opening the character screen (`0x415F40(mode, member)`) backs up every member's trained skill levels at `0xC59920` (`i16[6][50]`), their skill points at `0xC67F5C` and the gold at `0xC6C46C`, and its mode is at `0xC8AEC8`: 1 in a training hall, where each level costs skill points and gold and can be given back until the screen closes.
`0x416240(cancel)` closes it, restoring the backups for Cancel (1).
So the `training` event comes from a hook at the start of `0x416240`: for Done (0) in mode 1, each level that differs from its backup, the member's skill points left and the gold paid, with the level with the bonuses of items and traits (+0x16) that the screen shows.

Paid identification writes nothing to the log either; the conversation only says "You have an item identified.".
On the inventory's identify page (2), which talk node type 16 opens with the fee in its first argument, the click handler's ID button pays the fee with `0x443AB0(amount, print)` and, when the party had it, marks the item with `0x4422C0(item, 1)`, which Item Lore uses too.
So the `identified` event comes from hooks on both: a payment that returns 1 on the identify page for exactly the fee notes it, and the next marking of an unidentified item writes the event, with the item's name before and after, whose it is, the fee and the gold left.
The note is cleared each time the game waits for input, so it can't reach an Item Lore marking later.

After an action that takes time, the game's click handler runs the tail at `0x491C3D`, which the agent repeats in `after_action`.
