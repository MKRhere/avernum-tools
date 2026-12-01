/* The MCP server's connection to the game and the agent inside it. */
#ifndef MCP_GAME_H
#define MCP_GAME_H

#include <stddef.h>

#include "json.h"

/*
 * Sends one request line to the agent and reads its response line. Connects
 * first if needed: finds the running game and loads the agent into it.
 * Returns 0 and fills error on failure.
 */
int game_request(const char *request, struct buffer *response, char *error, size_t error_size);

/* Starts the game if it isn't running. */
int game_launch(const char *executable, char *error, size_t error_size);

/* Asks the agent to unload, then loads the current agent DLL into the game again. */
int game_reload_agent(char *error, size_t error_size);

#endif
