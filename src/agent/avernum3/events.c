/*
 * What happens in Avernum 3 while a person plays, for the events request that
 * the MCP server's watch tool reads (core.h).
 *
 * record_events runs each time the game waits for input with nothing in its
 * queue, so the game's state is consistent. It compares the state with what
 * it saw the time before and records what changed: new message log lines,
 * which tell each attack, spell and find, the mode, the area, the dialog or
 * conversation on screen, a party member's status and the quests. While the
 * game sits waiting, the game doesn't return to its message loop and nothing
 * is recorded.
 */
#include <string.h>

#include "avernum3.h"
#include "game.h"

/* How often the snapshot is written again while nothing else is recorded, in milliseconds. */
#define SNAPSHOT_INTERVAL 1000

/*
 * What the snapshot shows that changes without an event, such as a step: the
 * turn, the position, the mode and screen, and in combat the acting creature
 * and its action points. The snapshot is written again when one changes, so
 * watch's now doesn't lag behind an action that has finished.
 */
struct moment {
	int turn, x, y, mode, screen, acting, action_points;
};

static int started;
static unsigned last_log;
static int last_mode;
static char last_area[256];
static int last_status[PARTY_SIZE];
/* The dialog, conversation and quests as JSON, compared whole, since their texts change in place. */
static struct buffer last_dialog, last_conversation, last_quests, current;
static DWORD last_snapshot;
static struct moment last_moment;

static int playing(int mode)
{
	return mode == MODE_OUTDOORS || mode == MODE_TOWN || mode == MODE_COMBAT;
}

static int status_of(int pc)
{
	int16_t status;

	memcpy(&status, creature(pc) + CREATURE_STATUS, sizeof(status));
	return status;
}

static void write_mode(struct json_writer *out, int mode)
{
	json_key(out, "mode");
	if (mode_name(mode))
		json_write_string(out, mode_name(mode));
	else
		json_write_int(out, mode);
}

/* The names of the enemies in a combat, which say how the fight goes without the detail of write_enemies. */
static void write_enemy_names(struct json_writer *out)
{
	int i;

	json_key(out, "enemies");
	json_array_begin(out);
	for (i = FIRST_TOWN_CREATURE; i < CREATURE_COUNT; i++)
		if (is_enemy(i))
			write_game_text(out, (const char *)creature(i) + CREATURE_NAME, CREATURE_NAME_SIZE);
	json_array_end(out);
}

static void dialog_member(struct json_writer *out)
{
	if (top_dialog() < 0)
		return;
	json_key(out, "dialog");
	write_dialog(out);
}

static void conversation_member(struct json_writer *out)
{
	if (GAME_I16(SCREEN) != SCREEN_TALK)
		return;
	json_key(out, "conversation");
	write_conversation(out);
}

static void quests_member(struct json_writer *out)
{
	if (playing(GAME_I16(MODE)))
		write_quests(out);
}

/* Writes the members that write writes into buffer, as an object. */
static void capture(struct buffer *buffer, void (*write)(struct json_writer *out))
{
	struct json_writer out;

	buffer_clear(buffer);
	json_writer_init(&out, buffer);
	json_object_begin(&out);
	write(&out);
	json_object_end(&out);
}

/*
 * Records an event of a kind with the members that write writes, if they
 * changed since last held them. Nothing is recorded when they are gone, such
 * as after a dialog closes, or on the first call.
 */
static int record_change(const char *kind, struct buffer *last, void (*write)(struct json_writer *out))
{
	int changed;

	capture(&current, write);
	changed = current.length != last->length || memcmp(current.data, last->data, current.length) != 0;
	buffer_clear(last);
	buffer_append(last, current.data, current.length);
	if (!changed || !started || current.length <= 2)
		return 0;
	write(event_begin(kind));
	event_end();
	return 1;
}

static int record_log(void)
{
	unsigned next = log_position(), line;
	struct json_writer *out = NULL;

	for (line = last_log; line != next; line = (line + 1) % LOG_LINE_COUNT) {
		char text[GAME_TEXT_SIZE(LOG_TEXT_SIZE)];
		size_t length = log_line(line, text, sizeof(text));

		if (!length || log_line_routine(text))
			continue;
		if (!out) {
			out = event_begin("log");
			json_key(out, "lines");
			json_array_begin(out);
		}
		json_write_string_n(out, text, length);
	}
	last_log = next;
	if (!out)
		return 0;
	json_array_end(out);
	event_end();
	return 1;
}

static int record_mode_and_area(void)
{
	int mode = GAME_I16(MODE), recorded = 0;
	char area[256] = "";

	if (playing(mode))
		area_name(area, sizeof(area));
	if (started && mode != last_mode) {
		struct json_writer *out = event_begin("mode");

		write_mode(out, mode);
		if (mode == MODE_COMBAT)
			write_enemy_names(out);
		event_end();
		recorded = 1;
	}
	if (started && area[0] && strcmp(area, last_area) != 0) {
		struct json_writer *out = event_begin("area");

		json_key(out, "area");
		json_write_string(out, area);
		event_end();
		recorded = 1;
	}
	last_mode = mode;
	strcpy(last_area, area);
	return recorded;
}

static int record_party(void)
{
	int pc, recorded = 0;

	for (pc = 0; pc < PARTY_SIZE; pc++) {
		int status = status_of(pc);

		/* A member that joins or leaves, as when a game is loaded, isn't news. */
		if (started && status != last_status[pc] && status != 0 && last_status[pc] != 0) {
			struct json_writer *out = event_begin("party");

			json_key(out, "name");
			write_game_text(out, (const char *)creature(pc) + CREATURE_NAME, CREATURE_NAME_SIZE);
			json_key(out, "status");
			json_write_string(out, status_name(status));
			event_end();
			recorded = 1;
		}
		last_status[pc] = status;
	}
	return recorded;
}

/* Whether the moment changed since the last call. */
static int moment_changed(void)
{
	struct moment moment;
	int changed;

	memset(&moment, 0, sizeof(moment));
	moment.turn = (int)GAME_U32(PARTY_AGE);
	party_position(&moment.x, &moment.y);
	moment.mode = GAME_I16(MODE);
	moment.screen = GAME_I16(SCREEN);
	if (moment.mode == MODE_COMBAT) {
		moment.acting = GAME_I16(COMBAT_ACTIVE);
		if (moment.acting >= 0 && moment.acting < CREATURE_COUNT) {
			int16_t points;

			memcpy(&points, creature(moment.acting) + CREATURE_ACTION_POINTS, sizeof(points));
			moment.action_points = points;
		}
	}
	changed = memcmp(&moment, &last_moment, sizeof(moment)) != 0;
	last_moment = moment;
	return changed;
}

static void write_snapshot(void)
{
	struct json_writer *out = snapshot_begin();

	write_summary(out);
	if (GAME_I16(MODE) == MODE_COMBAT)
		write_enemy_names(out);
	snapshot_end();
	last_snapshot = GetTickCount();
}

void record_events(void)
{
	int recorded = 0, due, moved;

	if (!started)
		last_log = log_position();
	recorded |= record_log();
	recorded |= record_mode_and_area();
	recorded |= record_party();
	recorded |= record_change("dialog", &last_dialog, dialog_member);
	recorded |= record_change("conversation", &last_conversation, conversation_member);
	recorded |= record_beams();
	moved = moment_changed();
	due = !started || recorded || GetTickCount() - last_snapshot >= SNAPSHOT_INTERVAL;
	/* The quests change with what the log or a dialog says, so they are compared only this often. */
	if (due)
		record_change("quests", &last_quests, quests_member);
	if (due || moved)
		write_snapshot();
	started = 1;
}
