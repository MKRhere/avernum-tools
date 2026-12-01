#include "json.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_DEPTH 64

struct parser {
	const char *text;
	int length;
	int position;
	struct json_token *tokens;
	int max;
	int count;
};

static void skip_space(struct parser *p)
{
	while (p->position < p->length) {
		char c = p->text[p->position];

		if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
			break;
		p->position++;
	}
}

static int add_token(struct parser *p, enum json_type type, int start)
{
	struct json_token *token;

	if (p->count >= p->max)
		return -1;
	token = &p->tokens[p->count];
	token->type = type;
	token->start = start;
	token->end = start;
	token->size = 0;
	token->next = 0;
	return p->count++;
}

static int parse_string(struct parser *p)
{
	int index = add_token(p, JSON_STRING, p->position + 1);

	if (index < 0)
		return -1;
	p->position++;
	while (p->position < p->length) {
		unsigned char c = (unsigned char)p->text[p->position];

		if (c == '"') {
			p->tokens[index].end = p->position;
			p->tokens[index].next = p->count;
			p->position++;
			return index;
		}
		if (c < 0x20)
			return -1;
		/* An escape is skipped whole. The digits of \uXXXX are ordinary characters. */
		p->position += c == '\\' ? 2 : 1;
	}
	return -1;
}

static int parse_literal(struct parser *p, const char *literal, enum json_type type)
{
	int length = (int)strlen(literal);
	int index;

	if (p->position + length > p->length || strncmp(p->text + p->position, literal, length) != 0)
		return -1;
	index = add_token(p, type, p->position);
	if (index < 0)
		return -1;
	p->position += length;
	p->tokens[index].end = p->position;
	p->tokens[index].next = p->count;
	return index;
}

static int parse_number(struct parser *p)
{
	int index = add_token(p, JSON_NUMBER, p->position);

	if (index < 0)
		return -1;
	while (p->position < p->length && strchr("+-0123456789.eE", p->text[p->position]))
		p->position++;
	p->tokens[index].end = p->position;
	p->tokens[index].next = p->count;
	return p->tokens[index].end > p->tokens[index].start ? index : -1;
}

static int parse_value(struct parser *p, int depth);

static int parse_container(struct parser *p, int depth, int object)
{
	int index = add_token(p, object ? JSON_OBJECT : JSON_ARRAY, p->position);
	char close = object ? '}' : ']';

	if (index < 0 || depth > MAX_DEPTH)
		return -1;
	p->position++;
	skip_space(p);
	if (p->position < p->length && p->text[p->position] == close) {
		p->position++;
	} else {
		for (;;) {
			skip_space(p);
			if (object) {
				if (p->position >= p->length || p->text[p->position] != '"' || parse_string(p) < 0)
					return -1;
				skip_space(p);
				if (p->position >= p->length || p->text[p->position] != ':')
					return -1;
				p->position++;
			}
			if (parse_value(p, depth + 1) < 0)
				return -1;
			p->tokens[index].size++;
			skip_space(p);
			if (p->position >= p->length)
				return -1;
			if (p->text[p->position] == ',') {
				p->position++;
				continue;
			}
			if (p->text[p->position] != close)
				return -1;
			p->position++;
			break;
		}
	}
	p->tokens[index].end = p->position;
	p->tokens[index].next = p->count;
	return index;
}

static int parse_value(struct parser *p, int depth)
{
	char c;

	skip_space(p);
	if (p->position >= p->length)
		return -1;
	c = p->text[p->position];
	switch (c) {
	case '{':
		return parse_container(p, depth, 1);
	case '[':
		return parse_container(p, depth, 0);
	case '"':
		return parse_string(p);
	case 't':
		return parse_literal(p, "true", JSON_TRUE);
	case 'f':
		return parse_literal(p, "false", JSON_FALSE);
	case 'n':
		return parse_literal(p, "null", JSON_NULL);
	default:
		if (c == '-' || (c >= '0' && c <= '9'))
			return parse_number(p);
		return -1;
	}
}

int json_parse(struct json *json, const char *text, int length, struct json_token *tokens, int max)
{
	struct parser p = {text, length, 0, tokens, max, 0};

	json->text = text;
	json->tokens = tokens;
	json->count = 0;
	if (parse_value(&p, 0) < 0)
		return -1;
	skip_space(&p);
	if (p.position != p.length)
		return -1;
	json->count = p.count;
	return p.count;
}

int json_get(const struct json *json, int object, const char *key)
{
	int i, member;

	if (object < 0 || object >= json->count || json->tokens[object].type != JSON_OBJECT)
		return -1;
	member = object + 1;
	for (i = 0; i < json->tokens[object].size; i++) {
		if (json_equals(json, member, key))
			return member + 1;
		member = json->tokens[member + 1].next;
	}
	return -1;
}

int json_element(const struct json *json, int array, int index)
{
	int i, element;

	if (array < 0 || array >= json->count || json->tokens[array].type != JSON_ARRAY)
		return -1;
	if (index < 0 || index >= json->tokens[array].size)
		return -1;
	element = array + 1;
	for (i = 0; i < index; i++)
		element = json->tokens[element].next;
	return element;
}

enum json_type json_type_of(const struct json *json, int token)
{
	if (token < 0 || token >= json->count)
		return JSON_NONE;
	return json->tokens[token].type;
}

static int hex_digit(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static unsigned read_hex4(const char *s)
{
	unsigned value = 0;
	int i;

	for (i = 0; i < 4; i++) {
		int digit = hex_digit(s[i]);

		if (digit < 0)
			return 0xFFFD;
		value = value << 4 | (unsigned)digit;
	}
	return value;
}

/* Writes a code point as UTF-8. Returns the number of bytes. */
static int put_utf8(char *out, unsigned code)
{
	if (code < 0x80) {
		out[0] = (char)code;
		return 1;
	}
	if (code < 0x800) {
		out[0] = (char)(0xC0 | code >> 6);
		out[1] = (char)(0x80 | (code & 0x3F));
		return 2;
	}
	if (code < 0x10000) {
		out[0] = (char)(0xE0 | code >> 12);
		out[1] = (char)(0x80 | (code >> 6 & 0x3F));
		out[2] = (char)(0x80 | (code & 0x3F));
		return 3;
	}
	out[0] = (char)(0xF0 | code >> 18);
	out[1] = (char)(0x80 | (code >> 12 & 0x3F));
	out[2] = (char)(0x80 | (code >> 6 & 0x3F));
	out[3] = (char)(0x80 | (code & 0x3F));
	return 4;
}

int json_string(const struct json *json, int token, char *out, int size)
{
	const char *s, *end;
	int length = 0;

	if (json_type_of(json, token) != JSON_STRING || size <= 0)
		return -1;
	s = json->text + json->tokens[token].start;
	end = json->text + json->tokens[token].end;
	while (s < end) {
		char bytes[4];
		int count = 1;

		if (*s != '\\') {
			bytes[0] = *s++;
		} else {
			char c = s[1];

			s += 2;
			switch (c) {
			case 'b': bytes[0] = '\b'; break;
			case 'f': bytes[0] = '\f'; break;
			case 'n': bytes[0] = '\n'; break;
			case 'r': bytes[0] = '\r'; break;
			case 't': bytes[0] = '\t'; break;
			case 'u': {
				unsigned code = end - s >= 4 ? read_hex4(s) : 0xFFFD;

				s += end - s >= 4 ? 4 : end - s;
				if (code >= 0xD800 && code < 0xDC00 && end - s >= 6 && s[0] == '\\' && s[1] == 'u') {
					unsigned low = read_hex4(s + 2);

					if (low >= 0xDC00 && low < 0xE000) {
						code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
						s += 6;
					}
				}
				count = put_utf8(bytes, code);
				break;
			}
			default: bytes[0] = c; break;
			}
		}
		if (length + count >= size)
			break;
		memcpy(out + length, bytes, count);
		length += count;
	}
	out[length] = '\0';
	return length;
}

int json_equals(const struct json *json, int token, const char *text)
{
	char value[512];
	int length = json_string(json, token, value, sizeof(value));

	return length >= 0 && (size_t)length < sizeof(value) - 4 && strcmp(value, text) == 0;
}

double json_number(const struct json *json, int token, double fallback)
{
	char text[64];
	int length;

	if (json_type_of(json, token) != JSON_NUMBER)
		return fallback;
	length = json->tokens[token].end - json->tokens[token].start;
	if (length >= (int)sizeof(text))
		return fallback;
	memcpy(text, json->text + json->tokens[token].start, length);
	text[length] = '\0';
	return strtod(text, NULL);
}

int json_int(const struct json *json, int token, int fallback)
{
	return json_type_of(json, token) == JSON_NUMBER ? (int)json_number(json, token, fallback) : fallback;
}

int json_bool(const struct json *json, int token, int fallback)
{
	switch (json_type_of(json, token)) {
	case JSON_TRUE:
		return 1;
	case JSON_FALSE:
		return 0;
	default:
		return fallback;
	}
}

void buffer_append(struct buffer *buffer, const char *data, size_t length)
{
	if (buffer->length + length + 1 > buffer->capacity) {
		size_t capacity = buffer->capacity ? buffer->capacity : 256;

		while (capacity < buffer->length + length + 1)
			capacity *= 2;
		buffer->data = realloc(buffer->data, capacity);
		buffer->capacity = capacity;
	}
	memcpy(buffer->data + buffer->length, data, length);
	buffer->length += length;
	buffer->data[buffer->length] = '\0';
}

void buffer_puts(struct buffer *buffer, const char *text)
{
	buffer_append(buffer, text, strlen(text));
}

void buffer_printf(struct buffer *buffer, const char *format, ...)
{
	char small[256];
	va_list args;
	int length;

	va_start(args, format);
	length = vsnprintf(small, sizeof(small), format, args);
	va_end(args);
	if (length < 0)
		return;
	if ((size_t)length < sizeof(small)) {
		buffer_append(buffer, small, length);
		return;
	}
	{
		char *large = malloc(length + 1);

		va_start(args, format);
		vsnprintf(large, length + 1, format, args);
		va_end(args);
		buffer_append(buffer, large, length);
		free(large);
	}
}

void buffer_clear(struct buffer *buffer)
{
	buffer->length = 0;
	if (buffer->data)
		buffer->data[0] = '\0';
}

void buffer_free(struct buffer *buffer)
{
	free(buffer->data);
	buffer->data = NULL;
	buffer->length = 0;
	buffer->capacity = 0;
}

static const char base64_digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

void buffer_base64(struct buffer *buffer, const unsigned char *data, size_t length)
{
	size_t i;

	for (i = 0; i < length; i += 3) {
		unsigned value = (unsigned)data[i] << 16;
		char quad[4];

		if (i + 1 < length)
			value |= (unsigned)data[i + 1] << 8;
		if (i + 2 < length)
			value |= data[i + 2];
		quad[0] = base64_digits[value >> 18 & 63];
		quad[1] = base64_digits[value >> 12 & 63];
		quad[2] = i + 1 < length ? base64_digits[value >> 6 & 63] : '=';
		quad[3] = i + 2 < length ? base64_digits[value & 63] : '=';
		buffer_append(buffer, quad, 4);
	}
}

size_t base64_decode(const char *text, size_t length, unsigned char *out)
{
	size_t i, count = 0;
	unsigned value = 0;
	int bits = 0;

	for (i = 0; i < length && text[i] != '='; i++) {
		const char *digit = memchr(base64_digits, text[i], 64);

		if (!digit)
			continue;
		value = value << 6 | (unsigned)(digit - base64_digits);
		bits += 6;
		if (bits >= 8) {
			bits -= 8;
			out[count++] = (unsigned char)(value >> bits);
		}
	}
	return count;
}

/* Windows-1252 code points for bytes 0x80 to 0x9F. */
static const unsigned short windows_1252[32] = {
	0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
	0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
	0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
	0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
};

void buffer_json_string(struct buffer *buffer, const char *text, size_t length)
{
	size_t i;

	buffer_append(buffer, "\"", 1);
	for (i = 0; i < length; i++) {
		unsigned char c = (unsigned char)text[i];
		char bytes[8];
		int count;

		if (c == '"' || c == '\\') {
			bytes[0] = '\\';
			bytes[1] = (char)c;
			count = 2;
		} else if (c == '\n') {
			memcpy(bytes, "\\n", 2);
			count = 2;
		} else if (c == '\r') {
			memcpy(bytes, "\\r", 2);
			count = 2;
		} else if (c == '\t') {
			memcpy(bytes, "\\t", 2);
			count = 2;
		} else if (c < 0x20) {
			count = snprintf(bytes, sizeof(bytes), "\\u%04x", c);
		} else if (c < 0x80) {
			bytes[0] = (char)c;
			count = 1;
		} else {
			count = put_utf8(bytes, c < 0xA0 ? windows_1252[c - 0x80] : c);
		}
		buffer_append(buffer, bytes, count);
	}
	buffer_append(buffer, "\"", 1);
}

void json_writer_init(struct json_writer *writer, struct buffer *buffer)
{
	memset(writer, 0, sizeof(*writer));
	writer->buffer = buffer;
}

/* Writes the comma before a member or element, unless it is the first or follows its key. */
static void separate(struct json_writer *writer)
{
	if (writer->after_key) {
		writer->after_key = 0;
		return;
	}
	if (writer->depth > 0) {
		if (writer->started[writer->depth - 1])
			buffer_append(writer->buffer, ",", 1);
		writer->started[writer->depth - 1] = 1;
	}
}

static void begin(struct json_writer *writer, const char *bracket)
{
	separate(writer);
	buffer_puts(writer->buffer, bracket);
	if (writer->depth < JSON_WRITER_DEPTH)
		writer->started[writer->depth] = 0;
	writer->depth++;
}

static void end(struct json_writer *writer, const char *bracket)
{
	writer->depth--;
	buffer_puts(writer->buffer, bracket);
}

void json_object_begin(struct json_writer *writer)
{
	begin(writer, "{");
}

void json_object_end(struct json_writer *writer)
{
	end(writer, "}");
}

void json_array_begin(struct json_writer *writer)
{
	begin(writer, "[");
}

void json_array_end(struct json_writer *writer)
{
	end(writer, "]");
}

void json_key(struct json_writer *writer, const char *key)
{
	separate(writer);
	buffer_json_string(writer->buffer, key, strlen(key));
	buffer_append(writer->buffer, ":", 1);
	writer->after_key = 1;
}

void json_write_string(struct json_writer *writer, const char *text)
{
	separate(writer);
	buffer_json_string(writer->buffer, text, strlen(text));
}

void json_write_string_n(struct json_writer *writer, const char *text, size_t length)
{
	separate(writer);
	buffer_json_string(writer->buffer, text, length);
}

void json_write_int(struct json_writer *writer, long long value)
{
	separate(writer);
	buffer_printf(writer->buffer, "%lld", value);
}

void json_write_bool(struct json_writer *writer, int value)
{
	separate(writer);
	buffer_puts(writer->buffer, value ? "true" : "false");
}

void json_write_null(struct json_writer *writer)
{
	separate(writer);
	buffer_puts(writer->buffer, "null");
}

void json_write_raw(struct json_writer *writer, const char *json)
{
	separate(writer);
	buffer_puts(writer->buffer, json);
}
