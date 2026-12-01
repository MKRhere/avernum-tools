#ifndef MCP_SCREENSHOT_H
#define MCP_SCREENSHOT_H

#include <stddef.h>

#include "json.h"

/* Captures the game window with its open dialogs as PNG, scaled down to max_width if wider. */
int capture_png(int max_width, struct buffer *png, char *error, size_t error_size);

#endif
