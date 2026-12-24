/*
 * The C interface of the agent's core in core.zig, for the games' backends. The
 * types here must stay laid out as core.zig declares them.
 *
 * The core works the same in every game: the named pipes to the MCP servers,
 * handing each request to the game's thread, and running it there as an
 * action, one step at a time. Each game has a backend. It puts in the hooks
 * through which the game's thread gives the core its turns, at moments when
 * the game's state is consistent, and it does each request's work.
 */
#ifndef CORE_H
#define CORE_H

#include <windows.h>

#include "json.h"

enum step_result {
	STEP_WAIT,
	STEP_DONE,
};

/*
 * One request. The core calls step on the game's thread when the request
 * starts and then on each of its turns, until step returns STEP_DONE. The step
 * writes the response members to out.
 */
struct action {
	enum step_result (*step)(struct action *action);
	const struct json *request;
	struct json_writer *out;
	int stage;
	int count;
	int limit;
	int values[16];
	char text[256];
	DWORD start_time;
	/* The log line the game was going to write next when the action started. */
	unsigned log_start;
};

void fail(struct action *action, const char *message);
/* Reads an integer member of the request; returns fallback if it is absent. */
int request_int(struct action *action, const char *key, int fallback);

struct backend {
	/* Why the agent can't run in this build of the game, or NULL; called first, on a pipe thread. */
	const char *(*check)(void);
	/* Puts in the hooks through which the game's thread calls agent_turn; called once, on a pipe thread. */
	void (*start)(void);
	/* Makes the game's thread come to the backend's hook soon; called on any pipe thread. */
	void (*wake)(void);
	/* Sets up the action for its request. Returns 0 after writing "error" for an unknown or invalid request. */
	int (*begin)(struct action *action);
};

extern const struct backend avernum3_backend;

/*
 * The backend's hook calls this on the game's thread whenever the game is in
 * a consistent state: it takes the next request, or runs the next step of the
 * current one.
 */
void agent_turn(void);
/*
 * Whether a server asked the agent to unload. The backend's hook then takes
 * out its hooks and calls agent_released once nothing of the agent's runs on
 * the game's thread any more.
 */
int agent_unloading(void);
void agent_released(void);

/*
 * The events request returns what happened in the game, for the MCP server's
 * watch tool, which follows a person playing. The backend records each event
 * on the game's thread: event_begin starts an event of a kind and returns the
 * writer for its other members, and event_end adds it to the events that the
 * request reads. The request also returns the state that the backend last
 * wrote between snapshot_begin and snapshot_end.
 */
struct json_writer *event_begin(const char *kind);
void event_end(void);
struct json_writer *snapshot_begin(void);
void snapshot_end(void);

/* The import address table slot of a function the game imports, or NULL. */
void **import_slot(const char *library, const char *function);
/* Replaces an import of the game and returns what was there. */
void *replace_import(const char *library, const char *function, void *replacement);
/* Overwrites the game's code. */
void write_code(void *address, const void *bytes, size_t size);

#endif
