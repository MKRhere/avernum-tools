/*
 * avernum3-mcp.exe: an MCP server over stdio for playing Avernum 3.
 *
 * Messages are JSON-RPC 2.0, one per line on stdin and stdout. Diagnostics go
 * to stderr.
 */
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json.h"
#include "tools.h"

#define MAX_TOKENS 4096
/* SERVER_VERSION comes from build.zig's version option. */

static const char *const protocol_versions[] = {"2025-06-18", "2025-03-26", "2024-11-05"};

static const char instructions[] =
	"Plays Avernum 3 (Spiderweb Software, 2002) through an agent inside the running game. "
	"Call state to see the party and the map, move to walk, and press for the game's keyboard commands. "
	"Every action returns once the game is ready for input again, with the new message log lines.";

static int read_line(struct buffer *line)
{
	int c;

	buffer_clear(line);
	while ((c = getchar()) != EOF) {
		char byte = (char)c;

		if (byte == '\n')
			return 1;
		buffer_append(line, &byte, 1);
	}
	return line->length > 0;
}

static void send_message(struct buffer *message)
{
	fwrite(message->data, 1, message->length, stdout);
	fputc('\n', stdout);
	fflush(stdout);
}

/* Starts a response: {"jsonrpc":"2.0","id":<id>, */
static void begin_response(struct json_writer *out, const struct json *json, int id)
{
	json_object_begin(out);
	json_key(out, "jsonrpc");
	json_write_string(out, "2.0");
	json_key(out, "id");
	if (id >= 0) {
		/* The id is echoed as it was sent: a number, or a string with its quotes. */
		const struct json_token *token = &json->tokens[id];
		int quoted = token->type == JSON_STRING;
		int length = token->end - token->start + 2 * quoted;
		char *raw = malloc(length + 1);

		memcpy(raw, json->text + token->start - quoted, length);
		raw[length] = '\0';
		json_write_raw(out, raw);
		free(raw);
	} else {
		json_write_null(out);
	}
}

static void send_error(const struct json *json, int id, int code, const char *message)
{
	struct buffer buffer = {0};
	struct json_writer out;

	json_writer_init(&out, &buffer);
	begin_response(&out, json, id);
	json_key(&out, "error");
	json_object_begin(&out);
	json_key(&out, "code");
	json_write_int(&out, code);
	json_key(&out, "message");
	json_write_string(&out, message);
	json_object_end(&out);
	json_object_end(&out);
	send_message(&buffer);
	buffer_free(&buffer);
}

static void initialize(const struct json *json, int params, struct json_writer *out)
{
	const char *version = protocol_versions[0];
	int requested = json_get(json, params, "protocolVersion");
	size_t i;

	for (i = 0; i < sizeof(protocol_versions) / sizeof(protocol_versions[0]); i++)
		if (json_equals(json, requested, protocol_versions[i]))
			version = protocol_versions[i];
	json_key(out, "protocolVersion");
	json_write_string(out, version);
	json_key(out, "capabilities");
	json_write_raw(out, "{\"tools\":{\"listChanged\":false}}");
	json_key(out, "serverInfo");
	json_write_raw(out, "{\"name\":\"avernum3\",\"version\":\"" SERVER_VERSION "\"}");
	json_key(out, "instructions");
	json_write_string(out, instructions);
}

static void handle(const struct json *json)
{
	int id = json_get(json, 0, "id");
	int method = json_get(json, 0, "method");
	int params = json_get(json, 0, "params");
	struct buffer buffer = {0};
	struct json_writer out;

	if (json_type_of(json, method) != JSON_STRING) {
		/* A response from the client, which this server never asks for. */
		return;
	}
	/* Notifications have no id and get no response. */
	if (id < 0)
		return;

	json_writer_init(&out, &buffer);
	begin_response(&out, json, id);
	json_key(&out, "result");
	json_object_begin(&out);
	if (json_equals(json, method, "initialize")) {
		initialize(json, params, &out);
	} else if (json_equals(json, method, "ping")) {
		/* An empty result. */
	} else if (json_equals(json, method, "tools/list")) {
		write_tools(&out);
	} else if (json_equals(json, method, "tools/call")) {
		call_tool(json, json_get(json, params, "name"), json_get(json, params, "arguments"), &out);
	} else {
		buffer_free(&buffer);
		send_error(json, id, -32601, "method not found");
		return;
	}
	json_object_end(&out);
	json_object_end(&out);
	send_message(&buffer);
	buffer_free(&buffer);
}

int main(void)
{
	static struct json_token tokens[MAX_TOKENS];
	struct buffer line = {0};
	struct json json;

	_setmode(_fileno(stdin), _O_BINARY);
	_setmode(_fileno(stdout), _O_BINARY);
	/* Window sizes and screenshots in real pixels, whatever the display scaling. */
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	while (read_line(&line)) {
		while (line.length && (line.data[line.length - 1] == '\r' || line.data[line.length - 1] == ' '))
			line.data[--line.length] = '\0';
		if (!line.length)
			continue;
		if (json_parse(&json, line.data, (int)line.length, tokens, MAX_TOKENS) < 0 || tokens[0].type != JSON_OBJECT) {
			json.text = line.data;
			json.count = 0;
			send_error(&json, -1, -32700, "parse error");
			continue;
		}
		handle(&json);
	}
	buffer_free(&line);
	return 0;
}
