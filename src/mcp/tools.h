#ifndef MCP_TOOLS_H
#define MCP_TOOLS_H

#include "json.h"

/* Writes the members of the tools/list result. */
void write_tools(struct json_writer *out);

/* Runs a tool and writes the members of the tools/call result. */
void call_tool(const struct json *request, int name, int arguments, struct json_writer *out);

#endif
