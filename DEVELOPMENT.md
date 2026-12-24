# Developing Avernum Tools

This document covers building the tools, how their parts fit together, and where to find what.
`README.md` describes how to use them.

## Contents

1. Source
2. Documents
3. Building
4. Trying a build
5. How the parts fit
6. Adding a game

## 1. Source

| Path | Output | What it is |
|---|---|---|
| `src/windowing` | `ddraw.dll` | Replaces the game's DirectDraw so that it runs in a scaled, resizable window. |
| `src/windowing` | `opengl32.dll` | Replaces Avernum 6's OpenGL so that it runs in a resizable window. |
| `src/agent` | `avernum-agent.dll` | Runs inside the game. It answers requests from the MCP server on the game's own thread. |
| `src/mcp` | `avernum-mcp.exe` | The MCP server. It loads the agent into the running game and passes tool calls to it over a named pipe. |
| `src/common` | – | Code that the parts share: JSON, text encodings, the pipe's protocol, identifying the game, hooks on a game's functions, and the Win32 and DirectX declarations. |
| `lib/args` | – | The server's command-line arguments, copied from Gaze's `lib/args`. |

Each game has its own part in the window, the agent and the server:

| Game | Window | Agent backend | Tools |
|---|---|---|---|
| Avernum 1 | `src/windowing/gdi.c` | – | – |
| Avernum 2 | `src/windowing/gdi.c` | – | – |
| Avernum 3 | `src/windowing/gdi.c` | `src/agent/avernum3` | `src/mcp/avernum3.zig` |
| Avernum 4 | `src/windowing/directdraw.zig` | – | – |
| Avernum 5 | `src/windowing/directdraw.zig` | `src/agent/avernum5` | `src/mcp/avernum5.zig` |
| Avernum 6 | `src/windowing/opengl.zig` | – | – |
| Blades of Avernum | `src/windowing/gdi.c` | – | – |

`src/windowing/gdi.c` is the window code of the games that draw with GDI, with a `struct game` for each that holds what differs between them.
`src/windowing/directdraw.zig` is the window code of the games that draw with DirectDraw, with a `Game` for each.
`src/windowing/inventory.zig` changes Ctrl-click in the inventory window of Avernum 4, 5 and 6.
Both it and `src/windowing/opengl.zig` show the game in the resizable window of `src/windowing/window.zig`, scaled or unscaled.
`src/windowing/opengl32.zig` is the root of `opengl32.dll`, which passes the functions that `src/windowing/opengl32_exports.zig` lists on to the system's `opengl32.dll`.
Everything is Zig except Avernum 3's backend and `gdi.c`, which are C.
They reach the Zig code through `src/agent/core.h`, `src/common/json.h` and `src/common/hook.h`, whose types must stay laid out as the Zig code declares them.
New code is written in Zig.

## 2. Documents

The game's code that each part works with is described in `docs`, one folder per game.

| Document | What it describes |
|---|---|
| `docs/avernum1/window.md` | Avernum 1's display code, which `ddraw.dll` works with, and how it differs from Avernum 3's |
| `docs/avernum2/window.md` | Avernum 2's display code, which `ddraw.dll` works with |
| `docs/avernum3/window.md` | Avernum 3's display code, which `ddraw.dll` works with |
| `docs/avernum3/agent.md` | How the agent's Avernum 3 backend works, and the game state and routines it uses |
| `docs/avernum4/window.md` | Avernum 4's display and input code, how it differs from Avernum 5's, and why the GOG release crashes |
| `docs/avernum5/window.md` | Avernum 5's display, input and sound code, and what `ddraw.dll` changes |
| `docs/avernum5/agent.md` | How the agent's Avernum 5 backend works, and the game state and routines it uses |
| `docs/avernum6/window.md` | Avernum 6's display and input code, and what `opengl32.dll` changes |
| `docs/blades/window.md` | Blades of Avernum's display code, which `ddraw.dll` works with |

## 3. Building

```powershell
zig build
```

The build needs Zig 0.17.0.
The four files go to `zig-out\bin`, together with `README.md` and `LICENSE`.
Everything is built for 32-bit x86, like the games.
`zig build -Doptimize=debug` builds with debug information.
`-Dversion` sets the version that the MCP server reports to its client and `avernum-mcp.exe --version` prints.
Without it, the version is the commit's short hash, followed by `-dirty` when tracked files differ from that commit, or `dev` outside a git checkout, so that each build reports a version of its own.

GitHub Actions builds the tools for every push to `master` and every pull request (`.github/workflows/build.yml`), and keeps `zig-out\bin` as the run's `avernum-tools` artifact.
Each push to `master` is also released as `avernum-tools.zip`.
The version is the commit's short hash, the release's tag is `build-` followed by that hash, and its notes list the commits since the previous release.
A newer push to the same branch cancels a run that is still going, so a quick series of pushes makes one release, of the newest commit.
A run cancelled while publishing can leave its release as a draft, and the next release deletes drafts whose tag starts with `build-`.

## 4. Trying a build

To use the server from the repository, add it to Claude Code with the path of the build, from the folder of this repository:

```powershell
claude mcp add --scope user avernum3 -- "$PWD\zig-out\bin\avernum-mcp.exe" --game 3
```

Windows keeps `avernum-mcp.exe` locked while it runs, so `zig build` can't replace it until the server is disconnected; reconnect the server after the build.
The agent is loaded from a copy in `zig-out\bin\loaded`, so `zig build` can replace `avernum-agent.dll` while the game runs; `reload_agent` then swaps the new build into the game.
The server sends `notifications/tools/list_changed` whenever a client connects and after every `reload_agent`, whether the list changed or not, so that a client that acts on it picks up a new build's tools.
Claude Code keeps the definition a tool had when a conversation first loaded it, through reconnects and restarts, until the conversation is compacted.
After changing a tool's arguments or description, run `/compact` in the conversation that uses it, or start a new conversation.

To try a build on a copy of the game while another game is being played, start the server with `--pid` and the copy's process id, or call `launch` with the copy's executable.
The server then keeps to the copy, and never loads the agent into the other game.

## 5. How the parts fit

`ddraw.dll`, `opengl32.dll` and the agent run inside the game, and identify it by its executable's link time stamp and image size (`src/common/games.zig`).
`ddraw.dll` then starts that game's window code (`src/windowing/main.zig`); in any other program it passes DirectDraw on to Windows' own and changes nothing.
`opengl32.dll` does the same for Avernum 6 (`src/windowing/opengl32.zig`), and passes OpenGL on to Windows' own.

The server serves the game that `--game` names (`src/mcp/main.zig`), with the tools that the game's description lists, such as `src/mcp/avernum3.zig`.
Most tools pass their arguments to the agent as a request with the tool's op (`src/mcp/tools.zig`); a few, such as `launch` and the window screenshot, the server does itself.
`src/mcp/agent.zig` finds the game, loads the agent into it with `LoadLibraryW`, and holds the named pipe to it.
It keeps to one game process: the one that `--pid` or `launch` names, or else the first game it finds, and after that process exits, a game started again from the same executable.

The agent's core (`src/agent/core.zig`) gives each server that connects a pipe and a thread of its own, which hands the server's requests to the game's thread, where the backend gives it its turns.
There each request runs as an action, one step on each turn, until the step says it is done.
A request waits until the other servers' requests before it are done.
So does a request to unload the agent, which then closes every connection; the other servers connect again at their next request.
A server takes a named mutex while it loads or reloads the agent, so that two servers don't load it into the game twice.
The agent's answer to a server's greeting has its protocol version and how many servers are connected.
A server that finds another version than its own reloads the agent, unless other servers are connected.
So raise `version` in `src/common/protocol.zig` with every change after which an older agent or server no longer fits.
The server may load the agent while the game is still starting, before the backend can put in its hooks; the core then tries again on each request, and answers the server's greeting and its request to unload in the meantime.

The events request, for the `watch` tool, doesn't go to the game's thread.
The backend records events there as the game changes, through `event_begin`, `event_end`, `snapshot_begin` and `snapshot_end` in `src/agent/core.h`, and the core answers the request on the server's pipe thread from the last 256, so the server can ask often without waiting for the game.
Each server keeps its own place in the events, so several can follow the game at once.
Avernum 3's backend records them in `src/agent/avernum3/events.c` each time the game waits for input, and Avernum 5's in `src/agent/avernum5/events.zig` before each frame.
In the server, a thread reads stdin, so that while a `watch` call waits, the main thread asks the agent for events every 250 milliseconds between the other requests, and answers the call when `src/mcp/watch.zig` says it is due.

The `run`, `map` and `watch` commands (`src/mcp/cli.zig`) go through the same code as the server.
Each tool is a command of `run`, made at compile time from its schema, whose properties become options of the same names, and the command calls the tool with `callTool` in `src/mcp/tools.zig`.
`map` calls the `map` tool the same way, and `src/mcp/map.zig` draws the rows of its result.
What each symbol in the rows means is in the game's description, so a symbol added to a game's `map` tool also goes there.
`watch` calls `src/mcp/watch.zig` over and over, and takes each result through `watch.on_result` in place of a JSON-RPC response.
`run` has no `watch` command, since a new process starts from where the agent's events stand and can't keep its place between calls.

A backend is a `Backend` (`src/agent/core.zig`, and `src/agent/core.h` for C):

| Member | What it does |
|---|---|
| `check` | Says why the agent can't run in this build of the game, or nothing. |
| `start` | Puts in the hooks through which the game's thread gives the core its turns. |
| `wake` | Makes the game's thread come to the backend's hook soon. |
| `begin` | Sets up the action for a request, or writes an error for an unknown or invalid one. |

The documents in section 2 describe how each backend gets its turns, gives the game its input and tells when the game is ready.

The tools keep their text in UTF-8, and JSON strings are UTF-8 both ways.
`src/common/text.zig` converts text, in one place, where it comes in or goes out in another encoding:

| Encoding | Where | Functions |
|---|---|---|
| Windows-1252 | The games' own text: names, messages, dialogs, the message log. Every read of it goes through `fromGame`, or `text_from_game` in C (`src/common/text.h`). | `fromGame`, `gameAt`, `toGame` |
| UTF-16 | Windows' wide functions, which the tools call for paths, environment variables, window classes and loading libraries. | `fromWide`, `toWide`, `environment` |
| The system's code page | A path that a game got from Windows, such as its saved game's. | `fromAnsi`, `toAnsi` |

The games are programs that use the system's code page, so calls on their own windows and message queues, and the hooks of their imports, keep the functions that use it, such as `GetMessageA`.

## 6. Adding a game

A game needs an entry in `src/common/games.zig`, its window code in `src/windowing`, a backend in `src/agent`, and a tool table in `src/mcp`, which `src/mcp/main.zig` lists by the number that `--game` takes.
The backend reads the game's text through `src/common/text.zig`.
A game that draws with GDI needs a `struct game` and a start function in `src/windowing/gdi.c`.
Each game has its own tool table, even where two games share an engine.
Avernum 4 runs on Avernum 5's engine, and Avernum 1 and 2 and Blades of Avernum on Avernum 3's, so their parts can start from those games' parts.
Avernum 6 draws with OpenGL through Phelios' PTK game library, so its window code is its own.
