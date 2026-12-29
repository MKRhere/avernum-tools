# Avernum Tools

Quality-of-life improvements for Spiderweb Software's Avernum 1 to 6 (the originals, not the remakes) and Blades of Avernum, in the Windows versions sold by GOG.

## Improvements

In every game:

- The game runs in a window that you can resize, and F11 switches to a borderless window that covers the monitor.
- The game keeps running, with its sound, while its window isn't focused.

In Avernum 1, 2 and 3 and Blades of Avernum:

- You can drag items into containers, including empty ones, and rearrange them there.
- You can put items on a table or a counter next to the party.
- Ctrl+Shift-click puts an item from the inventory into the open container, or on the ground when none is open.
- The message log says who put an item down and where, such as on the floor, on the bed or in the crate.
- A right click on an item in a container or on the ground opens its description.
- The mouse wheel scrolls the list under the pointer, such as the inventory, the message log or a full container.
- Look takes a click on any tile in view, not only on the lettered ones.
- Tab shows the AutoMap enlarged.

In Avernum 1, 2 and 3:

- The party can have 30,000 gold, instead of 9,000 in Avernum 1 and 15,000 in Avernum 2 and 3.
- The AutoMap marks the party in combat too.
- In Avernum 1, a right click on an item in the inventory opens its description, as it does in the other games.
- In Avernum 3, each set of horses that you own carries up to 40 items: a right click on the horses, when the party is next to them, or on the party, when it rides outdoors, opens their saddlebags.
- In Avernum 3, the message log names the items that Item Lore identifies, the party member who can't carry an item, the file that was saved or loaded, and the quest that was added or completed, with its reward.

In Blades of Avernum:

- A click on an item in a container or on the ground picks it up, as in the other games, instead of giving it to the active character.
  Ctrl-click and the letter keys still give it.
- Pots, sarcophagi and other containers that the game never opened can be opened.
- Gold stops at the game's limit of 30,000, where a large gain could leave the party in debt.

In Avernum 4, 5 and 6:

- Avernum 4 starts on current Windows instead of crashing.
- Ctrl-click in the inventory drops an item from the pack onto the ground or into the open container, and in Avernum 4 and 5 it also takes one from there into the pack.
- The view scrolls when the pointer is at the window's edge in Avernum 5 and 6.
- Avernum 6 fills the window, with Interface Size (1x, 2x or 3x) in the preferences in place of Game Area Size.

## Installing

Download `avernum-tools.zip` from the [latest release](https://github.com/MKRhere/avernum-tools/releases/latest), extract it, and copy one file into the game's folder:

| Game | File | Copy it next to |
|---|---|---|
| Avernum 1 to 5, Blades of Avernum | `ddraw.dll` | The game's `.exe` |
| Avernum 6 | `opengl32.dll` | `Avernum 6.exe` |

In Avernum 1, 2 and 3 and Blades of Avernum, the game's "takes up full screen" setting chooses whether it starts in the borderless window.
`Avernum 6 DX.exe`, the DirectX version, isn't supported.

The tools check that they run in one of the exact builds that GOG sells before they change anything.

## The MCP server

The zip also has an MCP server, with which a Claude session can play Avernum 3 or Avernum 5, or follow a person playing.
The server and the DLLs above work without each other.
Keep its two files, `avernum-mcp.exe` and `avernum-agent.dll`, together in a folder you can write to, because the server copies the agent into a `loaded` folder next to it.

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

## Wine and Proton

The tools are Windows programs and haven't been tried under Wine or Proton yet.

### The DLLs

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

## Development

To build the tools from source, see [DEVELOPMENT.md](https://github.com/MKRhere/avernum-tools/blob/master/DEVELOPMENT.md).
The [docs](https://github.com/MKRhere/avernum-tools/tree/master/docs) folder describes the games' code that the tools work with.

## License

MIT; see `LICENSE`.
