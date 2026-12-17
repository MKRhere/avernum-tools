# Avernum Tools app

The app runs `avernum-mcp.exe` and serves its tools over MCP HTTP, so that several clients can share the one connection that the game's agent takes.
It logs every tool call, whoever makes it.

## Running

The app needs [Bun](https://bun.sh) and a build of the tools in `..\zig-out\bin` (`zig build`, see `DEVELOPMENT.md`).

```powershell
cd app
bun install
bun start
```

| Option | Default | What it sets |
|---|---|---|
| `--game` | `3` | The game, as `avernum-mcp.exe --game` takes it |
| `--port` | `8333` | The port of `http://127.0.0.1:<port>/mcp` |
| `--server` | `..\zig-out\bin\avernum-mcp.exe` | The server the app runs |
| `--data` | `data` | The folder of the call log |

The app listens on 127.0.0.1 only.

The game's agent takes one connection at a time.
Once a client calls a tool through the app, the app holds it, and a Claude Code session that runs `avernum-mcp.exe` itself gets "another MCP server is connected".
The other way round, the app's calls get that error while such a session holds the game.

If `avernum-mcp.exe` exits, the app starts it again.

## New builds

The app runs a copy of `avernum-mcp.exe`, named `avernum-mcp-app-<time>.exe`, in the same folder, where the server finds `avernum-agent.dll`.
Windows locks a running executable, so the copy leaves `avernum-mcp.exe` free for `zig build`.
The app deletes the copies of earlier runs when it starts one.

The app checks `avernum-mcp.exe` every 2 seconds.
Once a new build has stayed unchanged for a check, the app switches to it:

1. Calls that arrive meanwhile wait for the new server.
2. Calls in progress finish first, for up to a minute.
   `watch` calls end at once with an error that says to call again.
3. The old server stops and the new one starts, and clients get `notifications/tools/list_changed`.

The new server connects to the game on the next call.
The agent inside the game stays as it was; `reload_agent` loads a new build of it.
A Claude Code session that runs `avernum-mcp.exe` itself still locks it, and `zig build` fails while one runs.

## Connecting Claude Code

In the folder where you play, add the app as a local-scope server with the name the tools already have:

```powershell
claude mcp add --scope local --transport http avernum3 http://127.0.0.1:8333/mcp
```

A local-scope server takes precedence over one of the same name in the project's `.mcp.json` or in user scope, so the tools keep their names, such as `mcp__avernum3__state`.
`/mcp` warns that the name has two definitions.
Start the app before the session; a session that starts without it has no avernum3 tools until `/mcp` reconnects.

To go back to running `avernum-mcp.exe` directly:

```powershell
claude mcp remove --scope local avernum3
```

## watch

Only one client should call `watch` at a time.
`avernum-mcp.exe` keeps one place in the game's events for all its calls, so two clients calling `watch` take each other's events.

Claude Code fails an HTTP tool call that sends nothing for five minutes, and `watch` can wait an hour.
Claude Code sends a progress token with each call, so the app answers it as an event stream and sends a progress notification every 30 seconds until the result, which keeps a long `watch` going.
A client that sends no progress token gets the result as plain JSON, with nothing sent while it waits.

## The call log

`data\calls-<date>.jsonl` gets one line for each finished call, with the caller, the tool, its arguments, how long it took, its result and its error.
An image's data is replaced by its size.
The caller is the client's name from `initialize` with the first characters of its session id, such as `claude-code 3f2a`.
The app also prints one line for each call.

## The MCP endpoint

`/mcp` serves MCP's Streamable HTTP transport, in protocol versions 2025-06-18, 2025-03-26 and 2024-11-05:

| Request | What the app does |
|---|---|
| `POST` | Answers `initialize` with a new session id (`Mcp-Session-Id`), `ping` and `tools/list` itself, and forwards `tools/call` and `notifications/cancelled` to `avernum-mcp.exe`. |
| `GET` | Opens an event stream that carries `notifications/tools/list_changed`, which `avernum-mcp.exe` sends after `reload_agent`. |
| `DELETE` | Ends the session and cancels its calls in progress. |

A request without a session id, such as from curl, works too.
The endpoint refuses requests to any host but 127.0.0.1 or localhost, and requests from a page of another site.
