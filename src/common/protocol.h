/*
 * The named pipe between avernum3-mcp.exe and the agent inside the game, for
 * the server, which is still C. The agent's core takes the same values from
 * protocol.zig.
 *
 * The server writes one request per line and the agent answers each with one
 * line. Both are JSON objects. A request has an "op" member and the op's
 * arguments; a response has "ok" and either the result members or "error".
 */
#ifndef PROTOCOL_H
#define PROTOCOL_H

/* Formatted with the game's process id. */
#define AGENT_PIPE_FORMAT "\\\\.\\pipe\\avernum3-agent-%lu"

#define AGENT_REQUEST_MAX (64 * 1024)

/* Changes whenever a request or response changes shape. */
#define AGENT_PROTOCOL_VERSION 1

#endif
