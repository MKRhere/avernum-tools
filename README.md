# Avernum Tools

Tools for Spiderweb Software's Avernum games: a resizable window, and an MCP server that lets a Claude session play the game.

So far only Avernum 3 has been worked on: the Windows release from 2002, as GOG sells it.
The agent relies on addresses in that executable, and checks that it is running in that exact build before it changes anything.

## Contents

1. Parts
2. Building
3. The window
4. The MCP server
5. Findings
6. License

## 1. Parts

| Path | Output | What it is |
|---|---|---|
| `src/windowing` | `ddraw.dll` | Replaces the game's DirectDraw so that it runs in a scaled, resizable window. |
| `src/agent` | `avernum3-agent.dll` | Runs inside the game. It answers requests from the MCP server on the game's own thread. |
| `src/mcp` | `avernum3-mcp.exe` | The MCP server. It loads the agent into the running game and passes tool calls to it over a named pipe. |
| `src/common` | – | JSON and pipe protocol code shared by the agent and the server. |

The two DLLs are independent: the agent works with or without `ddraw.dll`.

## 2. Building

```powershell
zig build
```

The build needs Zig 0.17.0.
The three files go to `zig-out\bin`.
Everything is built for 32-bit x86, like the game.
`zig build -Doptimize=debug` builds with debug information.

GitHub Actions builds the three files for every push to `master` and every pull request (`.github/workflows/build.yml`), and keeps them as the run's `avernum-tools` artifact.

## 3. The window

Copy `zig-out\bin\ddraw.dll` into the game folder, next to `Avernum 3.exe`.
The game's "Avernum takes up full screen" setting then chooses between a borderless window that covers the monitor and a normal resizable one.
F11 switches between the two while playing, until the game next applies its setting.
The mouse wheel scrolls the list under the pointer: the message log, the inventory, a shop, or a list on the character info screen.
Tab shows the game's AutoMap enlarged over the game, drawn by the game itself; Tab, Escape or a click hides it, and other keys still reach the game.

The DLL also keeps the game going while its window isn't focused: sounds and music keep playing, and creatures' speech and AutoCombat carry on.
It changes one byte of the game's code for each, and only where that code is what the DLL expects.

## 4. The MCP server

### Connecting

Add the server to Claude Code, from the folder of this repository:

```powershell
claude mcp add --scope user avernum3 -- "$PWD\zig-out\bin\avernum3-mcp.exe"
```

With `--scope user` the server is available in every project.
To add it to one project only, leave out `--scope user`, run the command in that project's folder, and give the full path of `avernum3-mcp.exe`.

The server finds the running game by its window, or starts it with the `launch` tool.
On its first tool call it loads the agent into the game.
The game doesn't need to be in front, and nothing is written to the game folder.

Windows keeps `avernum3-mcp.exe` locked while it runs, so reconnect the server after rebuilding it.
The agent is loaded from a copy in `zig-out\bin\loaded`, so `zig build` can replace `avernum3-agent.dll` while the game runs; `reload_agent` then swaps the new build into the game.

### Tools

Positions are `[x, y]` on the map: x grows to the east and y to the south, so north is y − 1.
The game draws north towards the upper right of the screen; the tools never use screen directions.

Every action waits until the game is ready for input again and returns the mode, the party's position and condition, and the message log lines it caused.

| Tool | What it does |
|---|---|
| `state` | Mode, screen, area, date, gold, reputation, the number of current quests, the party (HP, SP, conditions, equipment, pack; with `skills`, also skills with their bonuses and as trained, spells and abilities), visible creatures with their attitude, items on the ground, and whatever the game is asking: a dialog, conversation, shop, targets, or the spell, ability or potion list with the keys that choose from it. |
| `map` | The map around the party as text, and the doors, signs, containers and other features in view. |
| `quests` | The party's current quests, as the character info screen lists them. |
| `spells` | Every mage and priest spell for one party member, as the character info screen shows them: the level known, the skill needed, when it can be cast, and the description. |
| `goto` | Walks to a position in the current town or the loaded outdoor area by the shortest route over explored tiles, opening doors and keeping off hazards, and off event tiles unless the way around is much longer. Stops like `move`, and says how far the position still is. |
| `move` | Walks one or more steps in a compass direction. Stops when blocked, when a door opens, when the mode or the combat turn changes, when a dialog or screen opens, or when a message appears. |
| `talk`, `choose` | Starts a conversation with a creature; answers conversation options and dialog buttons by number or by part of their text, and fills in a dialog's text box. |
| `look` | Looks at a creature or a space the game offers as a target, which also searches containers and reads signs next to the party. The game doesn't look at open ground or water. |
| `get_items` | Picks up items in reach, all of them or by name, leaving others' property alone unless asked. |
| `attack`, `fire`, `cast` | Attacks a creature next to the acting party member, fires a missile, or casts a mage or priest spell on creatures or a party member. In combat each returns once it is a party member's turn again, with what the monsters did in between. |
| `equip`, `unequip`, `give`, `drop`, `use_item` | Inventory actions, through the game's own item routines. |
| `select`, `switch_places`, `train` | Party actions. |
| `buy`, `sell`, `identify`, `leave_shop` | Shop actions. |
| `press` | Presses the game's keys, one at a time, without dropping any: `f` and `e` start and end combat, `d` parries, `w` waits, `r` rests, `escape` cancels. In an outdoor combat with items on the ground, `e` needs `skip_outdoor_loot`, because ending the combat loses them; the flag is refused anywhere else. In combat, `d` needs `skip_attack_and_defend` while the acting party member could still attack an adjacent enemy or fire at one in range, and that flag too is refused anywhere else. |
| `click` | Clicks a point in the game's 800 × 600 coordinates. |
| `scroll` | Scrolls the list at a point, as the mouse wheel does: the message log, the inventory, a shop, or a list on the Character Info screen. |
| `wait` | Waits until the game is ready for input. |
| `save`, `load` | Saves to the current file or a new one; loads a file. |
| `screenshot` | A picture of the game window and its dialogs, for context. |
| `automap` | The game's AutoMap as a picture, drawn by the game itself without showing it on screen. |
| `terrain` | The terrain area, where the party is shown, as the game last drew it, at its own 496 × 376 size without the rest of the window. |
| `launch` | Starts the game if it isn't running. |
| `reload_agent` | Loads a new build of the agent into the running game. |

In town mode, `move` and `goto` don't take a step while an enemy is on screen (within the view's reach) or can go for the party, unless `ignore_enemies` is true.
That leaves time to start combat before the enemy gets a free attack; an enemy in a forcecage doesn't stop the walk, since it can't attack.
Outdoors combat starts only when a wandering group meets the party, so the walk goes on there.
Their results, and every result in combat, list the enemies under `enemies`.
In town and combat an enemy is a hostile creature the party can see, or one that can go for the party by the monsters' own rule: within 7 tiles of a party member on a clear line, lit or not, invisible ones included.
Outdoors it is a wandering group the view shows, within its reach of the party and on a tile the game would draw creatures on.
A creature's entry has its `distance` from the party, or from the acting party member in combat, and `walk_distance`, the steps to a tile next to it around walls and other creatures; `in_forcecage` marks one that can't be attacked or fired at, `in_dark` one in the dark, which the game doesn't draw or offer as a target, and `invisible` one the game never draws or offers as a target, such as a Black shade, though it attacks.

The state lists the creatures and items the game's view shows: within 8 tiles of the party, or 9 in town and 10 outdoors with the game's larger view.
It also lists every enemy, wherever it is; `map` draws as far as the view reaches unless given a `radius`.
The last action in a party member's turn succeeds even without enough action points for it.

Party members are numbered 0 to 3 in every tool, and on the map.
Creatures are identified by the `id` the state gives them.
A creature or party member at 0 HP is at death's door, as the game puts it: still standing, and the next hit kills it.
An item on the ground has `in_reach: false` when `get_items` won't offer it from where the party stands.
`give` and `drop` take a `count` to move part of a stack, leaving the rest in the slot.
Each party member has the `weight` they carry and their `weight_max`, in pounds, with `overloaded` when the weight is over the limit; each item has its `weight`, the whole stack's for a stack.
While a shop that buys items is open, each pack item has the `sell_price` the shop pays for its whole stack, or `sellable: false`, and `sell` returns the seller's pack after the sale.
A spell entry in a shop has the level the shopper knows the spell at, `known_level`, and `buy` says which level a spell purchase gave.

### The map

The `map` tool draws the map with north at the top, one character per tile, and a row label with y on each line; the ruler lines above give the digits of x for each column.
It is a tool of its own so that `state`, which is called often, stays short.
The map stops at the edges of the town.
Avernum 3 puts walls, doors and fences on the sides of tiles, and draws the near ones cut away; between two tiles the map shows `|` or `-` where movement between them is blocked.
A change of height that can't be walked, such as a ledge or the edge of a raised floor, shows as `:` or `=` between the tiles.
A door in a wall shows as `D`, `L` or `d` on that edge, and `features` gives the tile it belongs to and its side.
Walls bordering explored ground show even when what lies beyond them is unexplored.
Roads show as `r`, and water shows as `~` only where nothing solid stands in it.
In towns, a trapdoor shows as `v`, and `?` marks a tile where walking in starts one of the town's scripted events; both are listed in `features`.
`X` marks the edge of a town or dungeon, where a step leaves it; `goto` keeps off it unless it is the target.
The `map` tool's description is the legend of all the characters, so a map result doesn't repeat it; `features` names the doors, signs, containers, boats and horses in view.
The state says `in_boat` or `on_horseback` while the party is using one.
Tiles the party hasn't explored show as `,`, and creatures appear only while the party can see them.
In a town or dungeon, `explored` gives the number of walkable tiles in the town proper and how many of those the party has seen; `map`, `automap`, `move` and `goto` all include it.
A tile is walkable unless the map would draw it as `#` or `~`; the void between a dungeon's caves is Darkness, an impassable floor, so it isn't counted.
The count reads the whole town's terrain but gives only the numbers, so it shows how much is left without showing where.

### Not yet tested in the game

In combat, a missile that actually flies (the party had no ammunition), `use_item`, `give`, and party members dying or fleeing haven't been seen yet.

### How it works

The agent replaces the game's import of `GetMessageA`.
The game calls it in its main loop and in its dialog loop, so the agent runs on the game's thread whenever the game waits for input.
When the game's message queue is empty there, the game has finished with everything it was given.
The agent runs requests at that point and hands the game queued keys one message at a time, so none is lost to the game's key-repeat limit or its input flushes.

The agent also replaces one function in the game's code, the wrapper that passes a conversation's text to the drawing code.
The game builds some answers in code and keeps them nowhere else, so the agent copies them on the way.
Unloading the agent puts the original code back.

For `automap`, the agent has the game redraw its AutoMap once into bitmaps of the agent's own, by pointing the game's panel surface and window DC at them for the length of the call.
It then puts back everything the drawing touches, so the screen and the game's own AutoMap stay as they were.

## 5. Findings

`findings.md` describes the display code that `ddraw.dll` works with.
`game-state.md` describes the game state and functions that the agent uses.

## 6. License

MIT; see `LICENSE`.
