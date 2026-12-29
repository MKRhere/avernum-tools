# Avernum Tools

Tools for Spiderweb Software's Avernum games: a resizable window, and an MCP server that lets a Claude session play the game or follow a person playing it.

The window works with Avernum 1 to 6 and Blades of Avernum, and the MCP server with Avernum 3 and Avernum 5, in the Windows versions that GOG sells.
The tools check that they run in one of those exact builds before they change anything.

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

| File | What it is |
|---|---|
| `ddraw.dll` | The window for Avernum 1 to 5 and Blades of Avernum. |
| `opengl32.dll` | The window for Avernum 6. |
| `avernum-mcp.exe` | The MCP server. |
| `avernum-agent.dll` | The part of the MCP server that runs inside the game. |

The window and the MCP server work without each other.
Keep `avernum-mcp.exe` and `avernum-agent.dll` together in a folder you can write to, because the server copies the agent into a `loaded` folder next to it.

## 2. The window

Copy `ddraw.dll` into the game folder, next to the game's `.exe`, or for Avernum 6 copy `opengl32.dll` next to `Avernum 6.exe`.
The game then runs in a resizable window, and F11 switches between that and a borderless window that covers the monitor.
In Avernum 1, 2 and 3 and Blades of Avernum, the game's "takes up full screen" setting chooses which of the two it starts in.

The DLL also:

- keeps the game running, with its sound, while its window isn't focused;
- in Avernum 1, 2 and 3 and Blades of Avernum, scrolls the list under the pointer with the mouse wheel, shows the AutoMap enlarged with Tab, lets Look take a click on any tile in view, and lets the party drag items into containers, rearrange them there, and put items on tables and counters, with Ctrl+Shift-click puts an item from the inventory into the open container or on the ground, and describes an item in a container, on the ground or in Avernum 1's inventory with a right click;
- in Blades of Avernum, picks an item up with a click in the item window, as the other games do, instead of giving it to the active character, which Ctrl-click and the letter keys still do;
- in Avernum 1, 2 and 3, marks the party on the AutoMap in combat too, as Blades of Avernum does;
- raises the limit on the party's gold to 30,000 in Avernum 1 (from 9,000) and Avernum 2 and 3 (from 15,000);
- in Blades of Avernum, keeps the gold at the game's limit of 30,000 when a gain goes over it, which could leave the party in debt or without any;
- in Avernum 3, names in the message log what the game leaves out: the items that Item Lore identifies, the party member who can't carry an item, the file the game saved or loaded, and the quest added or completed, with a completed quest's reward in the same line;
- in Avernum 4, stops the crash at startup on current Windows;
- in Avernum 5 and 6, scrolls the view when the pointer is at the window's edge, and Ctrl-click in the inventory drops an item from the pack onto the ground or into the open container;
- in Avernum 6, lays the game out to fill the window, with Interface Size (1x, 2x or 3x) in the preferences in place of Game Area Size.

`Avernum 6 DX.exe`, the DirectX version, isn't supported.

## 3. The MCP server

### Connecting

Any MCP client that runs local servers over stdio can run `avernum-mcp.exe`, with `--game 3` or `--game 5` as its arguments.
Each game has its own tools, so each is a server of its own.

In Claude Code, run this in the folder that holds `avernum-mcp.exe`, and the same with `avernum5` and `--game 5` for Avernum 5:

```powershell
claude mcp add --scope user avernum3 -- "$PWD\avernum-mcp.exe" --game 3
```

Other clients list servers in a configuration file:

| Client | File |
|---|---|
| Claude Desktop | `claude_desktop_config.json`, opened from Settings → Developer → Edit Config |
| Cursor | `.cursor\mcp.json` in the user's folder, or in a project's folder for that project only |
| Antigravity | `.gemini\config\mcp_config.json` in the user's folder, opened from the agent panel's … → MCP Servers → Manage MCP Servers → View raw config, or `.agents\mcp_config.json` in a project's folder for that project only |
| Gemini CLI | `.gemini\settings.json` in the user's folder, or in a project's folder for that project only |
| VS Code | `mcp.json`, opened with the command "MCP: Open User Configuration" |
| Codex | `.codex\config.toml` in the user's folder |

The JSON files list servers under `mcpServers`:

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

VS Code's `mcp.json` lists them under `servers` instead, each with `"type": "stdio"`.
Codex's `config.toml` needs a longer tool timeout, since an action can take up to a minute:

```toml
[mcp_servers.avernum3]
command = 'C:\Tools\avernum-tools\avernum-mcp.exe'
args = ["--game", "3"]
tool_timeout_sec = 120
```

The server finds the running game by its window, or starts it with the `launch` tool.
Keys and clicks go to the game itself, so it doesn't need to be in front, and the mouse and keyboard stay yours.
Avernum 5 only runs while its window is active, unless `ddraw.dll` keeps it running, so use the two together.

Windows locks `avernum-mcp.exe` while it runs.
To update, disconnect the server, replace the files, reconnect it, and call `reload_agent` if the game is running.

### Tools

Each tool's description tells the model what it does.

| Purpose | Avernum 3 | Avernum 5 |
|---|---|---|
| Reading the game | `state`, `inventory`, `map`, `quests`, `skills`, `spells`, `screenshot`, `automap`, `terrain` | `state`, `inventory`, `map`, `quests`, `skills`, `spells`, `screenshot` |
| Moving | `goto`, `move`, `push` | `goto`, `move` |
| Talking and exploring | `talk`, `choose`, `look`, `get_items` | `talk`, `use`, `get_items` |
| Combat | `attack`, `fire`, `cast` | `attack`, `fire`, `cast` |
| Items | `equip`, `unequip`, `give`, `drop`, `use_item`, `brew` | `equip`, `unequip`, `give`, `drop`, `use_item` |
| Party | `select`, `switch_places`, `train` | `train` |
| Shops | `buy`, `sell`, `identify`, `leave_shop` | `buy`, `sell` |
| Input | `press`, `click`, `scroll`, `wait` | `press`, `click`, `wait` |
| Saves | `save`, `load` | `saves`, `save`, `load` |
| Watching | `watch` | `watch` |
| The server | `launch`, `reload_agent` | `launch`, `reload_agent` |

### Watching a person play

With `watch`, a model follows a person playing instead of playing itself.
Each call waits until something happens and returns what happened since the last result, a line for each event, with a last `now:` line for what changed in the party's state:

```
Talking to Provisioner
Provisioner: While he waits for your order, the shopkeeper continues to work on producing fresh foodstuffs.
You: "Can I purchase some of your rations?"
shop: title Provisioner, shopper 0, entries Bread (entry 0, price 7) · Dried Meat (entry 1, price 14) · …
now: screen shopping
```

The model calls `watch` again straight after each result.
A call waits up to 50 seconds for something to happen; a client that allows longer tool calls can pass a longer `wait`, or set `AVERNUM_WATCH_WAIT` in the server's environment.

### The command line

`run` calls one tool and prints its result, with the tool's arguments as options of the same names, `map` draws the `map` tool's result in colour, and `watch` prints the `watch` tool's results until stopped with Ctrl+C:

```powershell
.\avernum-mcp.exe --game 3 run talk --position 12,14
```

```powershell
.\avernum-mcp.exe --game 3 map
```

```powershell
.\avernum-mcp.exe --game 3 watch > watch.txt
```

`--help` after any of them lists its options.
Several servers and commands can be connected to a game at the same time, and their tool calls run one after another.

## 4. Wine and Proton

The tools are Windows programs and haven't been tried under Wine or Proton yet.

### The window

Wine ignores the game folder's `ddraw.dll` unless the DLL override for `ddraw` says native then builtin, or for Avernum 6 the override for `opengl32`.
Set it in `winecfg`'s Libraries tab, or in the game's environment, such as Steam's launch options:

```
WINEDLLOVERRIDES="ddraw=n,b" %command%
```

### The MCP server

The server talks to the game over a Windows named pipe, so it has to run in the game's Wine session: in the game's prefix, with the same Wine or Proton build, while the game runs.
The MCP client's command is then a shell script that starts `avernum-mcp.exe` there:

```sh
claude mcp add --scope user avernum5 -- "$HOME/avernum-tools/avernum5.sh"
```

The script must be executable, the tools must be in a folder the game's Wine can reach, and the script sets `WINEDEBUG=-all` so that Wine's messages don't mix with the server's output.
Start the game from its launcher, since `launch` looks for it in `C:\GOG Games\Avernum 5`.

With Wine, including the Wine build that Lutris or Heroic runs the game with:

```sh
#!/bin/sh
export WINEPREFIX="$HOME/Games/avernum-5"
export WINEDEBUG=-all
exec wine "$HOME/avernum-tools/avernum-mcp.exe" --game 5
```

With Steam's Proton, the server joins the game's container through Steam's launcher service, which the launch option `STEAM_COMPAT_LAUNCHER_SERVICE=proton` turns on:

```
STEAM_COMPAT_LAUNCHER_SERVICE=proton WINEDLLOVERRIDES="ddraw=n,b" %command%
```

```sh
#!/bin/sh
exec "$HOME/.steam/steam/steamapps/common/SteamLinuxRuntime_sniper/pressure-vessel/bin/steam-runtime-launch-client" \
	--bus-name=com.steampowered.App<app id> -- \
	env WINEDEBUG=-all wine "$HOME/avernum-tools/avernum-mcp.exe" --game 5
```

For a non-Steam game, the app id is the number that names its folder in `steamapps/compatdata`.
Proton 11 and newer run in Steam Linux Runtime 4.0 instead of `SteamLinuxRuntime_sniper`.

With umu, as Heroic and Lutris can run Proton, the script runs `umu-run` with the game's `WINEPREFIX`, `GAMEID`, `PROTONPATH` and `STORE`, and `PROTON_VERB=runinprefix` so that umu doesn't wait for the game to exit.
On macOS, CrossOver's `wine` in `/Applications/CrossOver.app/Contents/SharedSupport/CrossOver/bin` takes the game's bottle with `--bottle` in place of `WINEPREFIX`.

## 5. License

MIT; see `LICENSE`.
