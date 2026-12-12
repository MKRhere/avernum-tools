/*
 * The C interface of the JSON reader and writer in json.zig, for the agent's
 * backends. The types here must stay laid out as json.zig declares them.
 *
 * The reader splits a text into tokens without copying it, like jsmn. The
 * writer appends to a growable buffer and places commas itself. Strings are
 * UTF-8 both ways.
 */
#ifndef JSON_H
#define JSON_H

#include <stddef.h>

enum json_type {
	JSON_NONE,
	JSON_OBJECT,
	JSON_ARRAY,
	JSON_STRING,
	JSON_NUMBER,
	JSON_TRUE,
	JSON_FALSE,
	JSON_NULL,
};

struct json_token {
	enum json_type type;
	/* The token's text, without the quotes of a string. */
	int start, end;
	/* The number of members of an object or elements of an array. */
	int size;
	/* The index of the first token after this token and its children. */
	int next;
};

struct json {
	const char *text;
	struct json_token *tokens;
	int count;
};

/* Returns the number of tokens, or -1 if the text isn't valid JSON or has more than max tokens. */
int json_parse(struct json *json, const char *text, int length, struct json_token *tokens, int max);

/* Returns the token of an object member's value, or -1. */
int json_get(const struct json *json, int object, const char *key);
/* Returns the token of an array element, or -1. */
int json_element(const struct json *json, int array, int index);
enum json_type json_type_of(const struct json *json, int token);
/* Copies a string token, unescaped, as UTF-8. Returns its length, or -1 if the token isn't a string. */
int json_string(const struct json *json, int token, char *out, int size);
/* Compares a string token with text. */
int json_equals(const struct json *json, int token, const char *text);
double json_number(const struct json *json, int token, double fallback);
int json_int(const struct json *json, int token, int fallback);
int json_bool(const struct json *json, int token, int fallback);

struct buffer {
	char *data;
	size_t length;
	size_t capacity;
};

void buffer_append(struct buffer *buffer, const char *data, size_t length);
void buffer_puts(struct buffer *buffer, const char *text);
void buffer_clear(struct buffer *buffer);
void buffer_free(struct buffer *buffer);
/*
 * Appends a quoted JSON string of UTF-8 text; a byte that doesn't start a valid
 * UTF-8 sequence becomes U+FFFD. Text from the game is converted first (text.h).
 */
void buffer_json_string(struct buffer *buffer, const char *text, size_t length);
void buffer_base64(struct buffer *buffer, const unsigned char *data, size_t length);
/* Decodes base64 into out, which needs length * 3 / 4 bytes; returns the number of bytes. */
size_t base64_decode(const char *text, size_t length, unsigned char *out);

#define JSON_WRITER_DEPTH 32

struct json_writer {
	struct buffer *buffer;
	int depth;
	/* Whether the container at each depth has had a member or element yet. */
	unsigned char started[JSON_WRITER_DEPTH];
	/* A key was written and its value is next. */
	int after_key;
};

void json_writer_init(struct json_writer *writer, struct buffer *buffer);
void json_object_begin(struct json_writer *writer);
void json_object_end(struct json_writer *writer);
void json_array_begin(struct json_writer *writer);
void json_array_end(struct json_writer *writer);
void json_key(struct json_writer *writer, const char *key);
void json_write_string(struct json_writer *writer, const char *text);
void json_write_string_n(struct json_writer *writer, const char *text, size_t length);
void json_write_int(struct json_writer *writer, long long value);
void json_write_bool(struct json_writer *writer, int value);
void json_write_null(struct json_writer *writer);
/* Writes text that is already JSON. */
void json_write_raw(struct json_writer *writer, const char *json);

#endif
