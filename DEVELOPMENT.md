# Developing Avernum Tools

This document covers building the tools and how they work.
`README.md` describes how to use them.

## Contents

1. Source
2. Building
3. Trying a build
4. How it works
5. Findings

## 1. Source

| Path | Output | What it is |
|---|---|---|
| `src/windowing` | `ddraw.dll` | Replaces the game's DirectDraw so that it runs in a scaled, resizable window. |
| `src/agent` | `avernum-agent.dll` | Runs inside the game. It answers requests from the MCP server on the game's own thread. |
| `src/mcp` | `avernum-mcp.exe` | The MCP server. It loads the agent into the running game and passes tool calls to it over a named pipe. |
| `src/common` | – | Code that the three share: JSON, the pipe's protocol, identifying the game, and the Win32 declarations. |

Each game has its own part in each of the three.
`ddraw.dll` and the agent identify the game by its executable (`src/common/games.zig`) and start that game's part: its window code in `ddraw.dll`, and its backend in the agent.
The agent's core (`src/agent/core.zig`) answers the pipe and runs each request as an action on the game's thread, at the moments the backend gives it.
The server serves the game that `--game` names, and takes its tools from that game's description, such as `src/mcp/avernum3.zig`.

Everything is Zig except Avernum 3's backend (`src/agent/avernum3`) and its window code (`src/windowing/avernum3.c`), which are C.
They reach the Zig code through `src/agent/core.h` and `src/common/json.h`, whose types must stay laid out as the Zig code declares them.
New code is written in Zig.

## 2. Building

```powershell
zig build
```

The build needs Zig 0.17.0.
The three files go to `zig-out\bin`, together with `README.md` and `LICENSE`.
Everything is built for 32-bit x86, like the games.
`zig build -Doptimize=debug` builds with debug information.
`-Dversion` sets the version the MCP server reports to its client; it is `dev` unless given.

GitHub Actions builds the tools for every push to `master` and every pull request (`.github/workflows/build.yml`), and keeps `zig-out\bin` as the run's `avernum-tools` artifact.
Each push to `master` is also released as `avernum-tools.zip`.
The version is the commit's short hash, the release's tag is `build-` followed by that hash, and its notes list the commits since the previous release.
A newer push to the same branch cancels a run that is still going, so a quick series of pushes makes one release, of the newest commit.
A run cancelled while publishing can leave its release as a draft, and the next release deletes drafts whose tag starts with `build-`.

## 3. Trying a build

To use the server from the repository, add it to Claude Code with the path of the build, from the folder of this repository:

```powershell
claude mcp add --scope user avernum3 -- "$PWD\zig-out\bin\avernum-mcp.exe" --game 3
```

Windows keeps `avernum-mcp.exe` locked while it runs, so `zig build` can't replace it until the server is disconnected; reconnect the server after the build.
The agent is loaded from a copy in `zig-out\bin\loaded`, so `zig build` can replace `avernum-agent.dll` while the game runs; `reload_agent` then swaps the new build into the game.
The client can keep a server's old tools past a restart, so the server sends `notifications/tools/list_changed` whenever a client connects and after every `reload_agent`, whether the list changed or not.

## 4. How it works

The agent's core takes requests from the pipe on a thread of its own and hands them to the game's thread, where the backend gives it its turns.
The server may load the agent while the game is still starting, before the backend can put in its hooks; the core then tries again on each request, and answers the server's greeting and its request to unload in the meantime.

Avernum 3's backend replaces the game's import of `GetMessageA`.
The game calls it in its main loop and in its dialog loop, so the backend runs on the game's thread whenever the game waits for input.
When the game's message queue is empty there, the game has finished with everything it was given.
The core runs requests at that point, and the backend hands the game queued keys one message at a time, so none is lost to the game's key-repeat limit or its input flushes.

The backend also replaces one function in the game's code, the wrapper that passes a conversation's text to the drawing code.
The game builds some answers in code and keeps them nowhere else, so the agent copies them on the way.
Unloading the agent puts the original code back.

For `automap`, the agent has the game redraw its AutoMap once into bitmaps of the agent's own, by pointing the game's panel surface and window DC at them for the length of the call.
It then puts back everything the drawing touches, so the screen and the game's own AutoMap stay as they were.

Avernum 5's main loop never waits: on each pass it handles a message or, when there is none and the game is active, runs one frame.
Its backend (`src/agent/avernum5`) points the loop's call of the frame function at a function of its own, which gives the core a turn and then runs the frame.
The loop holds `PeekMessageW` in a register, so replacing that import would have no effect.
For `screenshot` the backend reads the offscreen surface that the game draws each frame into, so the picture doesn't depend on the window.

The game reads the keyboard and the mouse through DirectInput, once per frame, and moves its own cursor by the mouse's movement.
The backend replaces `GetDeviceState` in the devices' vtable, after `ddraw.dll`'s replacement if there is one, and adds its own keys to each keyboard read; for a click it puts the game's cursor at the point and gives the game its buttons.
It counts the reads of the game's input handler, which the frame calls only while the game takes input, and holds each input until the handler has read it.
The game acts on a key when it goes down, but it takes the party's moves on the world's ticks, every 32 milliseconds, from the keys that the last frame read; a direction key therefore stays down until a tick after the handler read it, and no longer, since one held for 15 ticks moves the party on every tick.
An action counts the game as ready once the handler has run in two frames in a row with nothing keeping the game from taking input: no frames left of the delay after loading or changing area, no script holding the input, no party member in an action such as walking a path, and in combat nothing moving by the game's own test and, unless a screen is open, the turn of a party member who has action points left and whom the player controls.
The game keeps whose turn it is in one variable for the party and the creatures alike, and handles input during a creature's turn too.
It passes the turn on only in its combat update, at the end of every other tick, so for up to two ticks the variable still names a member who has used up their action points.
The update also plays the turn of a party member who is charmed or terrified, whom the game's own test says the player doesn't control, and the game ignores the player's input on that turn.

The state comes from the game's creature records, where the party has the first eight, and from the screen that scripts' messages and conversations share, which keeps up to eight paragraphs and eight options as text.
The area is the name of the 64 × 64-tile map sector that the party stands in, which is also what a save records.
Items are records of 0x44 bytes: 50 in each party member's record (13 equipped, 4 for quick use and 33 in the pack), and 2000 for the loaded area's ground.
The equip routine's table gives the equipment slot for each kind of item, and the state names the slots by those kinds; no kind goes in the last slot.
An item on the ground that is flagged hidden, such as one in a container that hasn't been searched, is one the game neither draws nor offers to pick up.
`get_items` opens the inventory with the g key and presses a to l, the keys that take the items in the On Ground area's boxes straight into the pack; a click there would only pick an item up onto the cursor.
That way the game itself checks the reach, charges action points in combat, and watches for witnesses to a theft.

The game keeps 3 × 3 sectors loaded around the party, and grids of 192 × 192 tiles for them: which tiles the party has seen, which it can see now, and for each tile the directions in which a step out of it is blocked, such as over the edge of a raised floor.
The state, the map and the actions on a creature take only creatures in sight, by the game's own test of a creature's box against the tiles in sight, which it draws creatures by and lists them as targets with.
Walls and objects are boxes in 256ths of a tile; walls run through the middle of whole tiles.
`map` tests each tile with the game's own test of a box around the tile's middle, the one its walk uses for the target, and draws a blocked step between two tiles as A3's map draws a wall.
`goto` calls the routine that a click on the ground and a step with the keypad both end in: it finds a path for the party member who moves and sets them walking it, and the world's ticks then walk it.
Outside combat, `move` stops before a step and `goto` doesn't start while the party sees a hostile creature, by the same test of sight as the state; the game's walk itself can't be stopped part of the way.
`attack`, `talk` and `use` call the routine that a click on a creature or an object runs, and that a step into one runs too; it takes the creature, or 1000 more than the object, in a register, so the backend calls it through a naked function like the save routine's.
Each member has a default attack, the weapon or the missile weapon, which the bottom bar's two weapon buttons set and the game reads when the attack begins.
`fire` sets it to the missile weapon, acts on the creature as `attack` does, and sets it back once it is a party member's turn again.
After a missile attack the game takes one charge from the missile weapon if it has any, and removes it when the last one goes; a bow has none, so it fires without ammunition.
Objects are records of 0x350 bytes, 1000 for the loaded area; their types name the script that says what they are for, such as a door, a box or a lever, and the class of those the party can use.
Searching a container opens the inventory with the container's items in the On Ground area, where `get_items` takes them as it takes items in reach.
`equip` and `unequip` call the routines that the inventory screen uses with the item on the cursor: one that equips an item, handing back the one it replaced, and one that puts an item in the pack.
Both take the member's record in a register and the item's 0x44 bytes on the stack, which their naked functions copy there.
`give` puts an item in the other member's pack with the same pack routine, which adds it to a stack of the same kind there, as the inventory screen does with the item on the cursor when a portrait is clicked.
`drop` calls the routine that the screen's On Ground area calls, which puts an item on the ground at the member's position in 256ths of a tile, or on the nearest free spot.
For part of a stack, both pass a copy of the item with that count as its charges and take the count from the stack.
`use_item` calls the routine that the inventory's sun button and the quick use buttons call, with the item's place among the member's items and the ability it calls.
The ability's record says how it is aimed: at oneself, which takes effect at once, or at a party member, a creature or a space, for which the game asks on a screen of its own.
`cast` calls the same routine with no item, as the spell screen does, and the ability that the game's table gives for the spell; in the world it first selects the caster with the number keys, since the game casts with the selected member there.
It answers the question of a party member with the number keys, and the question of a creature or a space with the routine that a click runs, which `attack` calls too.
`spells` reads the level at which a member knows each spell as one of the statistics that the game's own routine counts, from 40 on, and the skill each spell needs from the game's tables.
The game takes a spell's energy once it has cast it, so `cast` compares the caster's energy to tell whether it did.
The training window works on a copy of the member's skill points and applies it when OK is pressed, raising each skill through the game's routine, which keeps a skill between 0 and 40, counts the levels bought and brings the member's health up to date.
`train` checks a level as the window's plus button does, with the game's own test of whether a special skill's prerequisites are trained, and calls the same routine; a level costs the skill's base cost and one more for every two levels bought, the levels a member starts with included.
`skills` reads the skills' names from the game's string resources, as the window does.
The game keeps a byte for each quest's state; `quests` lists the ones that the records screen lists as current, with the name, description and note that the screen loads from the string resources.
A conversation opens a shop with the shop's number and markup; each shop has 25 entries, each an item type or a statistic to learn, such as a spell, with a count of how many are left.
The state works out each entry's price as the shop screen does, from the item's value or the statistic's cost and the markup, and `buy` clicks the entry's Buy button at the rectangle that the screen keeps for it, so that the game itself takes the coins, fills the pack and counts the stock down.
The number keys choose the shopper while a shop is open, and the prices of spells and skills follow the shopper; `buy` presses the member's key first, and clicks only once the key is up again, since the game takes a key while it is down.
To sell, a merchant's conversation opens the inventory with a flag that shows a Coins icon by each item; `sell` switches the inventory to the member with the number keys and calls the routine that a click on the icon calls, which takes the count from the item and pays a quarter of its value.
`save` and `load` call the game's own routines as its quick save and its load screen do.
The save routine takes its arguments in registers, so the backend calls it through a small naked function that moves a C function's arguments into them.

`ddraw.dll`'s part for Avernum 5 (`src/windowing/avernum5.zig`) forwards DirectDraw to Windows' own in windowed mode, makes every surface 16-bit in system memory, and draws the primary surface into the window after each blit to it.
It hooks DirectDraw, DirectInput and DirectSound by replacing methods in their shared vtables, because DirectDraw checks its interface pointers by their vtables.
The game scrolls its view while its cursor is within 30 pixels of the screen's edge; in a window, the game's cursor stays on the picture's nearest edge while the Windows cursor is in the client area beside the picture, and out of that band when the mouse is outside the client area or another window is in front.

## 5. Findings

`findings.md` describes the display code that `ddraw.dll` works with.
`game-state.md` describes the game state and functions that the agent uses.
