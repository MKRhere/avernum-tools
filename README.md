# Avernum Tools

Tools for Spiderweb Software's Avernum games: a resizable window, and an MCP server that lets a Claude session play the game.

The window works with Avernum 1 to 6 and Blades of Avernum, in the Windows versions that GOG sells.
The MCP server plays Avernum 3 and Avernum 5, with tools of its own for each.
The tools rely on addresses in those executables, and check that they are running in one of those exact builds before they change anything.

To build the tools from source, see [DEVELOPMENT.md](https://github.com/MKRhere/avernum-tools/blob/master/DEVELOPMENT.md).
The [docs](https://github.com/MKRhere/avernum-tools/tree/master/docs) folder describes the games' code that the tools work with.

## Contents

1. Files
2. The window
3. The MCP server
4. Wine and Proton
5. License

## 1. Files

Download `avernum-tools.zip` from the [latest release](https://github.com/MKRhere/avernum-tools/releases/latest) and extract it into a folder.
It holds these files, with this README and the license:

| File | What it is |
|---|---|
| `ddraw.dll` | Replaces the game's DirectDraw so that it runs in a scaled, resizable window. |
| `opengl32.dll` | Replaces Avernum 6's OpenGL so that it runs in a resizable window. |
| `avernum-mcp.exe` | The MCP server. It loads the agent into the running game and passes tool calls to it. |
| `avernum-agent.dll` | Runs inside the game. It answers requests from the MCP server on the game's own thread. |

The window and the MCP server are independent: each works without the other.
Keep `avernum-mcp.exe` and `avernum-agent.dll` together in a folder you can write to, because the server copies the agent into a `loaded` folder next to it before loading it into the game.

## 2. The window

Copy `ddraw.dll` into the game folder, next to `Avernum.exe`, `Avernum 2.exe`, `Avernum 3.exe`, `Avernum 4.exe`, `Avernum 5.exe` or `Blades of Avernum.exe`.
For Avernum 6, copy `opengl32.dll` instead, next to `Avernum 6.exe`.
The game then runs in a resizable window, or in a borderless window that covers the monitor.
F11 switches between the two while playing.
Avernum 1 to 5 and Blades of Avernum keep the picture at 4:3, scaled to the window's size.
In any other program each DLL passes DirectDraw or OpenGL on to Windows' own and changes nothing.

### Avernum 1, 2 and 3 and Blades of Avernum

The game's "takes up full screen" setting chooses which window the game starts in, and applies again when it changes.
Either way, the game's screen is centred in the window.
The mouse wheel scrolls the list under the pointer: the message log, the inventory, a shop, or a list on the character info screen.
Tab shows the game's AutoMap enlarged over the game, drawn by the game itself; Tab, Escape or a click hides it, and other keys still reach the game.
In Avernum 1 and 2, the game's own AutoMap in the inventory panel also keeps showing where the party is, as Avernum 3's does.

The DLL also keeps the game going while its window isn't focused: sounds keep playing, and AutoCombat carries on, as do Avernum 3's music and creatures' speech.
For this and for centring the screen, it changes a few bytes of the game's code, and only where that code is what the DLL expects.

### Avernum 4 and 5

The game starts in the resizable window, at the largest whole-number scale that fits the screen, and never changes the display's resolution or colours.
Avernum 4 no longer crashes at startup, as the GOG release does on current Windows without the DLL.
Its own cursor follows the mouse over the game while the window is in front, and the Windows cursor shows everywhere else, also over the game while another window is in front.
In Avernum 5, pointing at the edge of the game's picture scrolls the view, as the edge of the screen does in fullscreen, and so does the black area beside a picture narrower than the window.
The view stops scrolling as soon as the mouse leaves the window's inside, onto the title bar, the frame or anything else, and while another window is in front.
The game keeps running while its window isn't focused, with its sounds and music, and it doesn't take keys or clicks meant for other windows.
In the inventory window, Ctrl-click moves an item from the ground straight into the pack, as the item's letter key does, and from the pack onto the ground or into the open container; right-click still shows an item's description.

### Avernum 6

The game no longer asks for a resolution at startup, and never changes the display's.
It starts in a window that covers the screen, and lays itself out to fill the window at whatever size the window has, as it would at that resolution.
The game's preferences offer Interface Size in place of Game Area Size: 2x, the default, 3x or 1x.
In a window too small for the chosen size, the interface gets smaller, so that the game's screen is at least 1024 × 768.
Pointing at the window's edge scrolls the view, and the view stops scrolling as soon as the mouse leaves the window, and while another window is in front.
The game keeps running while its window isn't focused, with its sounds, and it doesn't take keys or clicks meant for other windows.
In the inventory window, Ctrl-click moves an item from the pack onto the ground or into the open container, as a click on an item on the ground already moves it into the pack; Shift-click still splits a stack.
The DLL doesn't change `Avernum 6 DX.exe`, the DirectX version.

## 3. The MCP server

### Connecting

Any MCP client that starts local servers over stdio can run the server, with the full path of `avernum-mcp.exe` as the command and `--game 3` or `--game 5` as the arguments.
`--game` chooses the game the server plays, and each game has its own tools, so each is a server of its own.
The examples add Avernum 3; add Avernum 5 the same way, as `avernum5` with `--game 5`.

Claude Code adds the server with a command, run from the folder that holds `avernum-mcp.exe`:

```powershell
claude mcp add --scope user avernum3 -- "$PWD\avernum-mcp.exe" --game 3
```

With `--scope user` the server is available in every project.
To add it to one project only, leave out `--scope user`, run the command in that project's folder, and give the full path of `avernum-mcp.exe`.

Claude Desktop, Antigravity, Cursor and Gemini CLI list servers under `mcpServers` in a JSON file:

| Client | File |
|---|---|
| Claude Desktop | `claude_desktop_config.json`, opened from Settings → Developer → Edit Config |
| Antigravity | `.gemini\config\mcp_config.json` in the user's folder, opened from … → MCP Servers → Manage MCP Servers → View raw config in the agent panel, or `.agents\mcp_config.json` in a project's folder for that project only |
| Cursor | `.cursor\mcp.json` in the user's folder, or in a project's folder for that project only |
| Gemini CLI | `.gemini\settings.json` in the user's folder, or in a project's folder for that project only |

```json
{
	"mcpServers": {
		"avernum3": {
			"command": "C:\\Tools\\avernum-tools\\avernum-mcp.exe",
			"args": ["--game", "3"]
		}
	}
}
```

VS Code lists servers under `servers`, with their type, in the `mcp.json` that the command "MCP: Open User Configuration" opens:

```json
{
	"servers": {
		"avernum3": {
			"type": "stdio",
			"command": "C:\\Tools\\avernum-tools\\avernum-mcp.exe",
			"args": ["--game", "3"]
		}
	}
}
```

Codex lists servers in `.codex\config.toml` in the user's folder.
An action can take up to a minute, which is also Codex's default limit for a tool call, so give it more time:

```toml
[mcp_servers.avernum3]
command = 'C:\Tools\avernum-tools\avernum-mcp.exe'
args = ["--game", "3"]
tool_timeout_sec = 120
```

The server finds the running game by its window, or starts it with the `launch` tool.
On its first tool call it loads the agent into the game.
The game doesn't need to be in front, and nothing is written to the game folder.

Windows keeps `avernum-mcp.exe` locked while it runs, so disconnect the server before replacing it with a new version, and reconnect it afterwards.
`reload_agent` then swaps the new agent into a game that is already running.
Clients such as Claude Code can keep the old list of tools even past a restart of the server, so the server tells the client to fetch the list again whenever it connects and after every `reload_agent`.
The server also unloads an agent from before the rename to `avernum-agent.dll` before it loads its own.

### Avernum 3's tools

Positions are `[x, y]` on the map: x grows to the east and y to the south, so north is y − 1.
The game draws north towards the upper right of the screen; the tools never use screen directions.

Every action waits until the game is ready for input again and returns the mode, the party's position and condition, and the message log lines it caused.
A result gives `screen` only when it isn't `normal`, or as `normal` when the action closed a screen or dialog, such as `get_items` closing the window that looking at the items opened.
`press` refuses `escape` with nothing open for it to close, since on the map it only opens the file menu.
Log lines, there and in `state` and `watch`, leave out what says nothing about the game: a prompt to pick a space or a target, the lines for each spell target picked, the line that says a prompt was cancelled, and party members switching places.
In Avernum 3, the item information window's text is one line without the item's description, such as `Firewalker Band (Ring, 0.2lb, worth 1300 coins). Abilities: +40% Resistance: Elements, Magic`.

| Tool | What it does |
|---|---|
| `state` | Mode, screen, area, date, the party's light, gold, reputation, the number of current quests, the party (HP, SP, conditions, equipment, pack), visible creatures with their attitude, items on the ground, and whatever the game is asking: a dialog, conversation, shop, targets, or the spell, ability or potion list with the keys that choose from it. |
| `map` | The map around the party as text, and the doors, signs, containers and other features in view. |
| `quests` | The party's current quests, as the character info screen lists them. |
| `skills` | One party member's skills under the character screen's headings, each at the level the game uses and as trained, the derived skills that can't be trained, such as Rune Reading, and the abilities. |
| `spells` | One party member's mage or priest spells, as the character info screen describes them: the level known, whether the member can cast it now, its cost in spell points, what it is aimed at and at how many, the skill needed, when it can be cast, and the description. With `include_uncastable` false, only the spells the member can cast now. |
| `goto` | Walks to a position in the current town or anywhere outdoors by the shortest route over explored tiles, heading for the nearest explored ground while the position is beyond the loaded area, opening doors and keeping off hazards, out of scripted events' rectangles, and outdoors a tile away from wandering groups, unless the position is there or the way around is much longer. Stops like `move`, and says how far the position still is. |
| `move` | Walks one or more steps in a compass direction. Stops when blocked, when a door opens, when the mode or the combat turn changes, when a dialog or screen opens, or when a message appears. |
| `push` | Pushes the crate, barrel or mirror next to the party, once or several times in a row, and says where it went. |
| `talk`, `choose` | Starts a conversation with a creature; answers conversation options and dialog buttons by number or by part of their text, and fills in a dialog's text box. |
| `look` | Says what is on a tile the view draws, and outdoors the name of the town whose entrance the tile is part of. Tiles that the game's Look command accepts go through it: signs, containers, open doors and a few objects such as statues and pillars; in town and combat also creatures, items on the ground, crates, barrels and webs; outdoors also the party's own tile and wandering groups. Next to the party, Look also searches containers, crates and barrels, reads signs, clears webs and closes open doors. |
| `get_items` | Picks up items in reach, all of them or by name, from every page of the Get window, leaving others' property alone unless asked; `preview` lists them without taking any. |
| `attack`, `fire`, `cast` | Attacks a creature next to the acting party member, fires a missile, or casts a mage or priest spell on creatures or a party member. In combat each returns once it is a party member's turn again, with what the monsters did in between. |
| `equip`, `unequip`, `give`, `drop`, `use_item` | Inventory actions, through the game's own item routines. |
| `select`, `switch_places`, `train` | Party actions. |
| `buy`, `sell`, `identify`, `leave_shop` | Shop actions. |
| `press` | Presses the game's keys, one at a time, without dropping any: `f` and `e` start and end combat, `d` parries, `w` waits, `r` rests, `escape` cancels. In an outdoor combat with items on the ground, `e` needs `skip_outdoor_loot`, because ending the combat loses them; the flag is refused anywhere else. In combat, `d` needs `skip_attack_and_defend` while the acting party member could still attack an adjacent enemy or fire at one in range, and that flag too is refused anywhere else. |
| `click` | Clicks a point in the game's 800 × 600 coordinates. |
| `scroll` | Scrolls the list at a point, as the mouse wheel does: the message log, the inventory, a shop, or a list on the Character Info screen. |
| `wait` | Waits until the game is ready for input. |
| `save`, `load` | Saves to the current file or a new one; loads a file, also from the death screen through its Restore button, but not under another dialog. |
| `screenshot` | A picture of the game window and its dialogs, for context. |
| `automap` | The game's AutoMap as a picture, drawn by the game itself without showing it on screen. |
| `terrain` | The terrain area, where the party is shown, as the game last drew it, at its own 496 × 376 size without the rest of the window. |
| `watch` | Follows a person playing: waits until something happens in the game and returns what happened since the last result; see Watching a person play. |
| `launch` | Starts the game if it isn't running. |
| `reload_agent` | Loads a new build of the agent into the running game. |

In town mode, `move` and `goto` don't take a step while an enemy is on screen (within the view's reach) or can go for the party, unless `ignore_enemies` is true.
That leaves time to start combat before the enemy gets a free attack; an enemy in a forcecage doesn't stop the walk, since it can't attack.
Outdoors combat starts only when a wandering group meets the party, so the walk goes on there.
Their results, and every result in combat, list the enemies under `enemies`.
In town and combat an enemy is a hostile creature the party can see, or one that can go for the party by the monsters' own rule: within 7 tiles of a party member on a clear line, lit or not, invisible ones included.
Outdoors it is a wandering group the view shows, within its reach of the party and on a tile the game would draw creatures on.
A creature's entry has its `distance` from the party, or from the acting party member in combat, and `walk_distance`, the steps to a tile next to it around walls and other creatures; `in_forcecage` marks one that can't be attacked or fired at, and `invisible` one the game never draws or offers as a target, such as a Black shade, though it attacks.
The game doesn't draw or offer as a target an enemy marked `in_dark` or `out_of_sight`.
A party member's line of sight reaches one `in_dark`, but its tile has no light, so light would show it.
A wall, or more than 10 tiles, hides one `out_of_sight` from every party member, and light doesn't change that.

The state's `light` has `turns`, the party's light, which the Light spell raises and each turn lowers by 1.
In town and in combat in town it also has `radius`, `lighting` and `underground`.
The party's light reaches the tiles closer than `radius` to a party member: 2 without Light, and up to 9 as `turns` rise.
`lighting` is `lit` when every tile in the town has light; otherwise it is `dark`, `drains_light`, where the party's light also runs out faster, or `no_light`, where it goes out each turn.
`underground` marks a town the sky doesn't light; there a tile of a town that isn't `lit` has only the light of lamps and of the party.
Elsewhere the sky lights every tile, day and night, and nothing is in the dark.

`move` and `goto` don't step onto ground that hurts, such as lava, an icy or zap floor or swamp, into a spell field that hurts, into a beam, or, outside combat, off a ledge into a fall, unless `accept_damaging_terrain` is true.
A first step like that is refused with the reason, and a walk under way stops before one.
In town the party walks in a line, each member stepping onto the tile of the one ahead, so the steps of the members behind the leader count too; a step onto another member's tile switches places with it, and only that member moves.
A status effect that makes the step safe lifts the stop: hovering feet for such ground, safe travel for swamp, and featherfall for a fall.
The flag is refused for a walk that has no such step.

`move` and `goto` don't take a step that gives an enemy a free attack, unless `leave_adjacent_enemy` is true.
In town and in combat, the game lets each hostile creature next to a moving party member attack it when the step leaves that creature behind, if the creature is on the same level with no wall between them and isn't asleep, paralyzed or in a forcecage.
In town the members walking behind the leader count too, and a switch of places gives no free attacks.
As with ground that hurts, a first step like that is refused with the reason, a walk under way stops before one, and the flag is refused for a walk that has no such step.

The state lists the creatures and items the game's view shows: within 8 tiles of the party, or 9 in town and 10 outdoors with the game's larger view.
It also lists every enemy, wherever it is; `map` draws as far as the view reaches unless given a `radius`.
The last action in a party member's turn succeeds even without enough action points for it.

Party members are numbered 0 to 3 in every tool, and on the map.
Creatures are identified by the `id` the state gives them.
A creature or party member at 0 HP is at death's door, as the game puts it: still standing, and the next hit kills it.
An item on the ground has `in_reach: false` when `get_items` won't offer it from where the party stands.
The item actions, `equip`, `unequip`, `give`, `drop`, `use_item`, `sell` and `identify`, take the item's name with its slot, and refuse when the slot holds another item, since pack slots shift after every change.
`give` and `drop` take a `count` to move part of a stack, leaving the rest in the slot.
Outside combat, `cast`, `use_item` and `press` refuse buffs, whose effects wear off as time passes: the spells Haste, Arcane Shield, War Blessing and Radiant Shield, the abilities Go Berzerk and Divine Aid, and the Strength, Haste, Invulnerability and Resistance Potions and Elixirs, Protection Brew, Heroic Brew, Bliss Elixir and Rogue's Elixir.
Each party member has the `weight` they carry and their `weight_max`, in pounds, with `overloaded` when the weight is over the limit; each item has its `weight`, the whole stack's for a stack.
While a shop that buys items is open, each pack item has the `sell_price` the shop pays for its whole stack, or `sellable: false`, and `sell` returns the party's gold and the seller's pack after the sale.
A party can't have more than 15,000 gold and the game drops the rest, so `sell` refuses a sale whose price would take the party's gold over that.
A spell entry in a shop has the level the shopper knows the spell at, `known_level`, and `buy` says which level a spell purchase gave.
The game shows how a purchase went only in the shop window, so `buy` returns that line as `message`, with the gold paid and the party's gold afterwards, and fails with the line as the reason when the shop refuses.

### Avernum 3's map

The `map` tool draws the map with north at the top, one character per tile, and a row label with y on each line; the ruler lines above give the digits of x for each column.
It is a tool of its own so that `state`, which is called often, stays short.
The map stops at the edges of the town.
Avernum 3 puts walls, doors and fences on the sides of tiles, and draws the near ones cut away; between two tiles the map shows `|` or `-` where movement between them is blocked.
A change of height that can't be walked, such as a ledge or the edge of a raised floor, shows as `:` or `=` between the tiles.
A door in a wall shows as `D`, `L` or `d` on that edge, and `features` gives the tile it belongs to and its side.
Walls bordering explored ground show even when what lies beyond them is unexplored.
Roads show as `r`, and water shows as `~` only where nothing solid stands in it.
In towns, a trapdoor shows as `v`; in towns and outdoors, `?` marks a tile where walking in starts a scripted event; both are listed in `features`.
A town entrance or scripted event covers a rectangle of tiles, all marked on the map, and `features` lists each rectangle once, at its centre, with `area` giving its corners when it covers more than one tile.
The map leaves out an event that won't run again, one the game has marked done or a description of the place that has already shown, and `goto` no longer keeps off it.
Most other events, such as a wheel, a lever or beds, run each time the party steps in.
The map marks only rectangles of up to 4 tiles, since larger ones are mostly rooms with a message on entering, and `features` lists the larger ones without a symbol.
`goto` keeps out of every rectangle, such as the 3 by 3 one on the Portal Fortress's portal dais, which asks whether to step into the portal each time.
The game starts the event when a step enters the rectangle from outside, so `goto` only avoids that step.
`X` marks the edge of a town or dungeon, where a step leaves it; `goto` keeps off it unless it is the target.
The `map` tool's description is the legend of all the characters, so a map result doesn't repeat it; `features` names the doors, signs, containers, boats and horses in view.
The state says `in_boat` or `on_horseback` while the party is using one.
Tiles the party hasn't explored show as `,`, and creatures appear only while the party can see them.
In a town, ground that only the Far Sight spell revealed shows as `,` too; with `include_far_sight`, `map` draws it with its walls and terrain, its open ground as `;`, and its features marked `far_sight`.
`goto` and `frontiers` count that ground as explored either way.
In a town or dungeon, `explored` gives the number of walkable tiles in the town proper and how many of those the party has seen; `map`, `automap`, `move` and `goto` all include it.
A tile is walkable unless the map would draw it as `#` or `~`; the void between a dungeon's caves is Darkness, an impassable floor, so it isn't counted.
The count reads the whole town's terrain but gives only the numbers, so it shows how much is left without showing where.

In town and outdoors, `state`, `map`, `move` and `goto` include `frontiers`: up to 20 spots where explored ground meets unexplored ground that a step can reach, nearest first by walking distance over explored ground.
Each stretch of such ground gives one spot, the tile nearest its middle that `goto` can walk to, and a stretch the party can't walk to isn't listed.
In a town, `goto` and `frontiers` take as explored only tiles a party member has seen into, not only the edge of: a wall stands on a tile's edge, so the tile behind a wall face seen from one side counts as unexplored, though the map draws it.
A closed door counts as a way through, since `goto` opens it on the way, so the tile in front of a closed door with unexplored ground behind it can be a frontier; a locked door doesn't count.
Walls and other impassable tiles beyond the explored ground don't count, and an empty list means no explored ground the party can walk to borders open unexplored ground.

Some dungeons hold beam puzzles.
A beam projector, `P`, fires a beam the way it faces while an energy source, `Q`, stands on one of its sides; mirrors, `╱` and `╲`, turn the beam as their slant does on the map, and some can be pushed.
A beam that reaches an energy receiver, `R`, turns it into an energy source, and one that reaches another projector breaks it.
The map draws a beam as `I`, `_` or `%`, running north–south, east–west or both, and `move` and `goto` keep out of beams, which hurt whoever stands in them each turn.
In some towns, such as the Concealed Tunnel, the game doesn't let anyone walk into a beam at all, and the map's `beams` says `block_steps`; a beam that a pushed mirror turns onto the party still hurts there until it steps out.
In such a town, the map's `beams` lists the pieces in view and the paths of the beams that run through it, from the game's own record of where they run: each path's segments and headings, and where the beam stops.
A beam keeps to its projector's height, so over stairs or ground at another height it hurts no one and the map doesn't draw it, but its path goes on.
A path lists explored tiles only, and gives a projector the party hasn't seen as unexplored.

In the game, walking into a crate, barrel or mirror pushes it.
After a crate or barrel the party steps into the tile it left, but after a mirror the party stays where it was.
`move` and `goto` don't walk into these objects; `push` pushes one, with the party staying put after a mirror as in the game, and `times` pushes the same object on, stepping into a mirror's old tile before each push after the first.
When the tile beyond is blocked, the game puts the object on a random free tile next to it, or on the party's tile, and `push` stops.
`push` refuses to push an object into water or a pit, where the game destroys it.

### Watching a person play

With `watch`, a model follows a person playing Avernum 3 or 5 instead of playing itself, in any MCP client.
A call waits until something happens and returns what happened since the last result; the model calls it again after each result, and writes any comment in the same message as that call, since ending its turn stops the watching.
Other tools answer while a `watch` call waits, and the first call returns at once with where the party is.
Between two calls, the events wait in the game, so a model that played through the other tools in between gets its own play again in the next result, unless it passes `skip_pending`, which leaves out what happened before the call.

A result is text, with a line for each event in order, which a model reads as well as JSON without its quotes, keys and brackets: the game's message log lines, which tell each attack, hit, spell and find, combat starting and ending, the party entering an area, the dialogs and conversations the game shows, a party member's status changing, the current quests when they change, and the game closing or starting.
Avernum 5 shows a script's message and a conversation on the same screen, and both come as `dialog`.
In Avernum 3, `chose` gives the dialog button or conversation option picked, before what it led to, and `conversation_ended` the conversation closing.
In Avernum 3, `area` also has `town` when the party enters a town and `left_town` when it leaves one for the outdoors, so the log leaves out the game's "Now entering:" line.
A dialog or conversation comes without its buttons or options, which the person playing answers; `state` gives them.
In an Avernum 3 beam puzzle, `beams` tells a mirror moving, a receiver charging or a projector breaking, and the beams whose path changed, with the paths as `map` gives them.
In Avernum 3, `shop` gives a shop's list when it opens, and `shop_changed` only what changes in it after that: another shopper, entries gone, such as one that sold out, new entries, and new prices.
`purchase` and `sale` tell gold changing hands while a shop is open, with the items that came into or left whose pack, and `shop_message` the shop's line when it changes with no gold spent, such as a refusal.
`inventory` tells what the log leaves out about the party's items: who used up an item from a pack, such as a potion, items handed between party members, which the log tells as a find, items equipped and unequipped, and items dropped.
Ammunition fired and other items used up from an equipped slot aren't counted, so a fight doesn't bring one for every shot.
A log line comes as the game wrote it, a dialog as `dialog:` and its text, a button picked in a dialog as `You pick` and its name, and any other event as its kind and what it holds, such as `area: Lair of Athron`.
An Avernum 3 conversation comes as a script: `Talking to` and the name when it starts, each text as the name and what was said, each option picked as `You:` and the option, and `Conversation ended` at its end.
A shop opened from a conversation comes in between, and then `Talking to` the name `again` when the conversation comes back, without the text it shows again.
In Avernum 3, a pick of a plain OK, Done, Leave or Cancel button is left out, since it says no more than the dialog closing, and so is a pick of a button without a label, such as the arrows that step through the items in the item information window.
The last line, `now:`, gives the mode, area and position, each member's health and spell points (energy in Avernum 5), the party's gold in Avernum 3, and in combat the acting member and the enemies' names.
The first result gives all of it; after that, `now:` has only what changed since the previous result's: not the turn, which each step changes, or the area, which `area` tells, and of the party only the members whose line changed.
Something that went away comes as `none`, the screen as `normal`, and with nothing changed there is no `now:` line.
In combat, results after the first have no `now:` line, since the log lines tell the fight.

A result goes out half a second after an event worth telling at once, such as combat starting or a conversation's next text, so that what follows straight after comes with it.
Log lines alone, such as a fight's attacks, go out after two quiet seconds, or after 30 seconds while more keep coming, so a fight comes over several results.
While the party walks about with nothing else happening, a result with only the `now:` line says where it is, every three minutes at most.
While the game sits idle, nothing goes out: when the call's `wait` passes, 50 seconds unless the call or the server's `AVERNUM_WATCH_WAIT` environment variable says otherwise, the result is `nothing happened`.
A client that allows long tool calls can wait longer.

### Avernum 5's tools

| Tool | What it does |
|---|---|
| `state` | Mode, the screen open over the world, with the text and options of a script's message or a conversation, or the open shop's entries and prices, area, coins, the party (position, HP, energy, level, skill points to spend, equipment, quick-use items and pack), the party member acting in combat, the creatures within 12 tiles that the party can see, and the items on the ground within 12 tiles that it has seen. |
| `map` | The map around the party as text, with north at the top, drawn as Avernum 3's map is: walls and objects that block the way, the edges of raised floors between tiles, unexplored tiles, the party, the creatures by attitude, and the objects the party can use, such as doors, containers, levers, signs and stairs, which `features` lists with their ids. |
| `goto` | Walks to a position by the game's own path, as a click on the ground does, fewer than 40 tiles away. Says whether the position was reached and, if not, how far it still is and why the walk stopped. In the world it doesn't start while the party sees a hostile creature, unless `ignore_enemies` is true. |
| `move` | Walks one or more steps in a compass direction. Stops when blocked, when a screen opens, when the mode changes, when another party member's turn begins in combat, or when a message appears; in the world also before a step while the party sees a hostile creature, unless `ignore_enemies` is true. |
| `press` | Presses the game's keys, one at a time, without dropping any. |
| `click` | Clicks a point in the screenshot's 1024 × 768 coordinates, with the left or right button. |
| `wait` | Waits until the game takes input. |
| `attack` | Attacks a hostile creature by its id, as a click on it does: in combat the acting party member walks up to it if needed and attacks. |
| `fire` | In combat, the acting party member shoots or throws their missile weapon at a hostile creature by its id; the game says when the target is out of range or out of the line of fire. |
| `talk` | Talks to a creature that isn't hostile, by its id, walking up to it first. |
| `use` | Uses an object by its id, walking up to it first: opens or closes a door, searches a container and lists what it holds for `get_items`, pulls a lever, reads a sign. |
| `get_items` | Picks up items in reach through the game's inventory screen, all of them or by the ids the state gives them, into a chosen party member's pack, leaving others' property alone unless asked. |
| `equip`, `unequip` | Equips an item from a party member's pack, the item it replaces going to the pack, or takes an equipped item off into the pack, through the game's own routines; in combat only the acting member can, and equipping costs an action point. |
| `use_item` | Uses an item, such as a potion, a scroll or a wand, from a party member's pack or quick use slots, as the inventory's sun button and the quick use buttons do; an item for another party member goes to the one named. |
| `give`, `drop` | Gives an item from a party member's pack, or part of a stack, to another member's pack, or drops it on the ground where the member stands, as the inventory screen does; in combat only the acting member can. |
| `spells` | One party member's mage or priest spells: the level known, whether the member can cast it now and why not, its cost in energy, the skill needed, what it is aimed at, and how many creatures it hits or the radius of the circle it hits them in. With `include_uncastable` false, only the spells the member can cast now. |
| `cast` | Casts a spell by its name, as the spell screen does, and answers the game's question of its target: a party member, a creature or a space. Says whether the game cast it; in the world a spell aimed at a creature or a space only starts combat. |
| `skills`, `train` | Lists a party member's skill points and skills with the cost of each one's next level, as the training window does; buys levels of a skill with skill points by the window's rules. |
| `quests` | The party's current quests with their descriptions, as the Current Quests page of the records screen shows them. |
| `buy` | Buys an entry from the open shop for a party member, as a click on its Buy button does; the state lists the shop's entries with their prices while it is open. |
| `sell` | Sells an item from a party member's pack, or part of a stack, while a merchant has the inventory open to sell, as a click on its Coins icon does; the state gives each pack item's sell price then. |
| `saves`, `save`, `load` | Lists the slots that hold a game; saves to a slot, the first empty one unless one is given; loads a slot, also from the title screen. |
| `screenshot` | The game's screen as the game last drew it, 1024 × 768 pixels before scaling. The game doesn't need to be in front. |
| `watch` | Follows a person playing: waits until something happens in the game and returns what happened since the last result; see Watching a person play. |
| `launch` | Starts the game if it isn't running. |
| `reload_agent` | Loads a new build of the agent into the running game. |

Positions are `[x, y]` on the map, as in Avernum 3: x grows to the east and y to the south.
The game draws north towards the upper right of the screen.

Every action waits until the game takes input again and returns the mode, the screen and what it asks, the position of the party member who moves, and the message log lines it caused.
`move` and `goto` leave the view centred on the party member who moves: the leader in the world, or in combat the member whose turn it is.
In the world, `state`, `map`, `move` and `goto` include `frontiers`, as in Avernum 3: up to 20 spots in the loaded area, nearest first by walking distance over explored ground, each the middle of a stretch where explored open ground meets unexplored open ground that a step can reach.
A closed door counts as ground to walk on, since a step into it opens it, so a closed door with unexplored ground behind it is listed as a frontier.
`goto` doesn't walk through a closed door, so open it with `use` first.
Locked doors aren't told apart, and `use` says when one is locked.
The game takes input once nothing keeps it from doing so: the party isn't walking a path, no scene holds the game's input, and in combat nothing is moving and it is the turn of a party member who can act: one with action points left, and not charmed or terrified, since the game plays those turns itself.
In combat every action therefore returns once it is a party member's turn again, with what the creatures did in between in the log; the state then gives the acting member and each member's action points.
Scripts' messages and conversations are one kind of screen, screen 18, and the number keys choose their options.

The game keeps 20 save slots in `Avernum 5 Saved Games` in the user's documents.
`save` writes to slots 0 to 17 only, since the game itself writes its quick save (F3) to slot 18 and its autosave to slot 19.
Keys and clicks go to the game alone, not to the real keyboard and mouse, and the game window doesn't need to be in front.
A click takes the game's cursor for a few frames, and then the mouse is the user's again.

The agent works between the game's frames, which the game runs only while its window is active, unless `ddraw.dll` keeps it running in the background.

## 4. Wine and Proton

The tools are Windows programs, and they haven't been tried under Wine or Proton yet.
This section describes what they need there.

### The window

Wine uses its own `ddraw.dll` and ignores the one in the game folder, unless the DLL override for `ddraw` says native then builtin.
For Avernum 6 the override is for `opengl32`.
Set it in `winecfg`'s Libraries tab, or with `WINEDLLOVERRIDES` in the game's environment, such as in a launcher's environment variables or in Steam's launch options for the game:

```
WINEDLLOVERRIDES="ddraw=n,b" %command%
```

Without the override the game still runs, but it stops while its window isn't active, and the agent can only act while it runs.

### The MCP server

The server finds the game by its window, loads the agent into the game's process and talks to it over a Windows named pipe, so it has to run inside the game's Wine session: in the game's prefix, with the same Wine or Proton build, while the game runs.
The command in the MCP client is therefore a shell script that starts `avernum-mcp.exe` there, for example with Claude Code:

```sh
claude mcp add --scope user avernum5 -- "$HOME/avernum-tools/avernum5.sh"
```

The script must be executable, and the tools must be in a folder that the game's Wine can reach; Steam's container shares the home folder, but usually not folders outside it.
Wine's own messages must not reach the server's output, which carries the MCP messages, so the scripts set `WINEDEBUG=-all`.
Start the game from its launcher, since `launch` looks for it in `C:\GOG Games\Avernum 5` unless it is given a path.

With Wine, including a Wine build that Lutris or Heroic runs the game with, the script runs that build's `wine` in the game's prefix:

```sh
#!/bin/sh
export WINEPREFIX="$HOME/Games/avernum-5"
export WINEDEBUG=-all
exec wine "$HOME/avernum-tools/avernum-mcp.exe" --game 5
```

Steam runs Proton inside a container, and a program joins a running game's container through Steam's launcher service.
The launch option `STEAM_COMPAT_LAUNCHER_SERVICE=proton` turns the service on, together with the override:

```
STEAM_COMPAT_LAUNCHER_SERVICE=proton WINEDLLOVERRIDES="ddraw=n,b" %command%
```

The script then runs the server through the service, which names the game by its Steam app id.
For a game added to Steam as a non-Steam game, the app id is the number that names its folder in `steamapps/compatdata`.
Proton 11 and newer run in Steam Linux Runtime 4.0 instead of `SteamLinuxRuntime_sniper`.

```sh
#!/bin/sh
exec "$HOME/.steam/steam/steamapps/common/SteamLinuxRuntime_sniper/pressure-vessel/bin/steam-runtime-launch-client" \
	--bus-name=com.steampowered.App<app id> -- \
	env WINEDEBUG=-all wine "$HOME/avernum-tools/avernum-mcp.exe" --game 5
```

With umu, which Heroic and Lutris can run Proton with, the script runs `umu-run` with the same `WINEPREFIX`, `GAMEID`, `PROTONPATH` and `STORE` as the game, and `PROTON_VERB=runinprefix`, so that umu doesn't wait for the game to exit.

On macOS, CrossOver's `wine`, `/Applications/CrossOver.app/Contents/SharedSupport/CrossOver/bin/wine`, takes the game's bottle with `--bottle` in place of `WINEPREFIX`.

## 5. License

MIT; see `LICENSE`.
