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
| `src/agent` | `avernum3-agent.dll` | Runs inside the game. It answers requests from the MCP server on the game's own thread. |
| `src/mcp` | `avernum3-mcp.exe` | The MCP server. It loads the agent into the running game and passes tool calls to it over a named pipe. |
| `src/common` | – | JSON and pipe protocol code shared by the agent and the server. |

## 2. Building

```powershell
zig build
```

The build needs Zig 0.17.0.
The three files go to `zig-out\bin`, together with `README.md` and `LICENSE`.
Everything is built for 32-bit x86, like the game.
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
claude mcp add --scope user avernum3 -- "$PWD\zig-out\bin\avernum3-mcp.exe"
```

Windows keeps `avernum3-mcp.exe` locked while it runs, so `zig build` can't replace it until the server is disconnected; reconnect the server after the build.
The agent is loaded from a copy in `zig-out\bin\loaded`, so `zig build` can replace `avernum3-agent.dll` while the game runs; `reload_agent` then swaps the new build into the game.

## 4. How it works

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
