/*
 * The C interface of the text conversions in text.zig, for the agent's
 * backends. The tools keep their text in UTF-8; these convert it where it
 * comes in or goes out in another encoding.
 *
 * Each function writes its result to out, cut short at a whole character if
 * out is too small, with a terminating zero after it, and returns its length
 * without the zero.
 */
#ifndef TEXT_H
#define TEXT_H

#include <stddef.h>
#include <wchar.h>

/* The room that size bytes of the game's text take as UTF-8, with the terminating zero. */
#define GAME_TEXT_SIZE(size) ((size) * 3 + 1)

/*
 * Reads the game's text in a field of size bytes: Windows-1252 up to the
 * field's first zero, without the spaces that some of the game's texts end in.
 * Every text the agent takes from the game's memory comes through here.
 */
size_t text_from_game(const void *field, size_t size, char *out, size_t out_size);
/* Reads text in the system's code page, such as a path that the game got from Windows, up to its first zero. */
size_t text_from_ansi(const void *field, size_t size, char *out, size_t out_size);
/* Writes UTF-8 text in the system's code page, for a path that the agent gives the game in place of Windows. */
size_t text_to_ansi(const char *text, char *out, size_t out_size);
/* Reads UTF-16 from one of Windows' wide functions. */
size_t text_from_wide(const wchar_t *text, char *out, size_t out_size);
/* Writes UTF-8 text as UTF-16 for one of Windows' wide functions; out_count counts UTF-16 units. */
size_t text_to_wide(const char *text, wchar_t *out, size_t out_count);

#endif
