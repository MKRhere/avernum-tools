/*
 * The transcript: the message log as tool results and watch give it, with
 * what the game's own lines leave out. backend.c's hooks tell this file of
 * each line as the game writes it, and of the calls of the functions that
 * change creatures: attacks, spells, damage, healing, effects, deaths, steps,
 * summoning, a creature's upkeep as its turn starts and the start of a round.
 * A hook around a function runs as the call starts and again as it returns,
 * so the transcript reads in the game's memory what the call changed.
 *
 * So the transcript names each creature outside the party with its id, which
 * the tools take; says whom an attack that missed was aimed at, and which
 * attacks were free attacks on a creature moving away; gives the health a hit
 * left, deaths, effects as they take hold or wear off with their turns, and
 * healing; tells how the creatures the party can see move in combat; and at
 * the start of each round, lists the health and effects of the party, its
 * allies and the enemies. The lines a call writes wait until the outermost
 * hooked call returns, so that a death or the health a hit left goes with the
 * line that tells the hit, which the game writes after the damage.
 *
 * The agent's own checks read the game's ring of lines instead (state.c).
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "avernum3.h"
#include "game.h"

#define NAME_SIZE GAME_TEXT_SIZE(CREATURE_NAME_SIZE)

/* The ring of lines, and for each line, one more than the creature whose move it tells, or 0. */
static char lines[TRANSCRIPT_COUNT][TRANSCRIPT_LINE_SIZE];
static int16_t movers[TRANSCRIPT_COUNT];
static unsigned next_line;
static int started, hooked;
/* While the log functions aren't hooked, the game's ring line up to which the transcript holds its lines. */
static unsigned ring_copied;

struct text {
	char data[TRANSCRIPT_LINE_SIZE];
	size_t length;
};

static void put(struct text *text, const char *part)
{
	size_t length = strlen(part), room = sizeof(text->data) - 1 - text->length;

	if (length > room)
		length = room;
	memcpy(text->data + text->length, part, length);
	text->length += length;
	text->data[text->length] = 0;
}

static void put_number(struct text *text, const char *format, int value)
{
	char number[32];

	snprintf(number, sizeof(number), format, value);
	put(text, number);
}

/* A position as the state writes it: "[12,17]". */
static void put_place(struct text *text, int x, int y)
{
	char place[32];

	snprintf(place, sizeof(place), "[%d,%d]", x, y);
	put(text, place);
}

static void append_line(const char *line, int mover)
{
	snprintf(lines[next_line], TRANSCRIPT_LINE_SIZE, "%s", line);
	movers[next_line] = (int16_t)(mover + 1);
	next_line = (next_line + 1) % TRANSCRIPT_COUNT;
}

/* Copies the game's lines from ring_copied up to the line it writes next. */
static void copy_ring(void)
{
	unsigned next = log_position();

	while (ring_copied != next) {
		char line[GAME_TEXT_SIZE(LOG_TEXT_SIZE)];

		if (log_line(ring_copied, line, sizeof(line)))
			append_line(line, -1);
		ring_copied = (ring_copied + 1) % LOG_LINE_COUNT;
	}
}

/* Starts with the game's whole ring, so that results can give lines from before the agent loaded. */
static void start(void)
{
	unsigned next = log_position(), i;

	started = 1;
	for (i = 0; i < LOG_LINE_COUNT; i++) {
		char line[GAME_TEXT_SIZE(LOG_TEXT_SIZE)];

		if (log_line(next + i, line, sizeof(line)))
			append_line(line, -1);
	}
	ring_copied = next;
}

void transcript_hooked(int on)
{
	if (!started)
		start();
	if (on && !hooked)
		copy_ring();
	if (!on)
		ring_copied = log_position();
	hooked = on;
}

unsigned transcript_position(void)
{
	if (!started)
		start();
	if (!hooked)
		copy_ring();
	return next_line;
}

size_t transcript_line(unsigned line, char *text, size_t size)
{
	const char *stored = lines[line % TRANSCRIPT_COUNT];
	size_t length = strlen(stored);

	if (!size)
		return 0;
	if (length >= size)
		length = size - 1;
	memcpy(text, stored, length);
	text[length] = 0;
	return length;
}

int transcript_move_continues(unsigned line, unsigned end)
{
	unsigned at = line % TRANSCRIPT_COUNT, following = (at + 1) % TRANSCRIPT_COUNT;

	return movers[at] && following != end % TRANSCRIPT_COUNT && movers[following] == movers[at];
}

static int16_t field(int index, int offset)
{
	int16_t value;

	memcpy(&value, creature(index) + offset, sizeof(value));
	return value;
}

/* Whether index is a party member or a town creature that is there, alive or not. */
static int is_creature(int index)
{
	return index >= 0 && index < CREATURE_COUNT && (index < PARTY_SIZE || index >= FIRST_TOWN_CREATURE) &&
		field(index, CREATURE_STATUS) != 0;
}

static int alive(int index)
{
	return field(index, CREATURE_STATUS) == 1;
}

/* A creature's name, with the id of one outside the party: "Rogue Warrior #40". */
static void put_creature(struct text *text, int index)
{
	char name[NAME_SIZE];

	creature_name(index, name, sizeof(name));
	put(text, name);
	if (index >= FIRST_TOWN_CREATURE)
		put_number(text, " #%d", index);
}

/* What a call may change about a creature. */
struct snapshot {
	int16_t status, hp;
	int16_t effects[STATUS_EFFECT_COUNT];
	uint8_t x, y;
};

static void take(int index, struct snapshot *snapshot)
{
	const uint8_t *record = creature(index);

	memcpy(&snapshot->status, record + CREATURE_STATUS, sizeof(snapshot->status));
	memcpy(&snapshot->hp, record + CREATURE_HP, sizeof(snapshot->hp));
	memcpy(snapshot->effects, record + CREATURE_STATUS_EFFECTS, sizeof(snapshot->effects));
	snapshot->x = record[CREATURE_POSITION];
	snapshot->y = record[CREATURE_POSITION + 1];
}

/*
 * The hooked calls that haven't returned, outermost first. actor and target
 * are the creatures acting and acted on, or -1. The effect and healing
 * functions take the creature at different places among their arguments, so
 * each argument that names a creature is a candidate, and the one whose state
 * the call changed is the one it acted on; the other hooks put their creature
 * first among the candidates, whose state as the call began is in before.
 */
#define FRAME_COUNT 32
#define CANDIDATE_COUNT 3

struct frame {
	/* screen: the screen as the call began, for the get items window. */
	int kind, actor, target, free_attack, screen;
	/*
	 * For Look and the get items window: the tile, as the state reports
	 * positions, and whether the window takes the items around it, for the g
	 * key, rather than on it.
	 */
	int x, y, around;
	int candidates[CANDIDATE_COUNT];
	struct snapshot before[CANDIDATE_COUNT];
	/* The first line the call wrote, and how many of its own lines an attack put before what it caused. */
	int first_pending, direct;
	/* For summoning: which creatures were there as the call began. */
	uint8_t present[CREATURE_COUNT];
};
static struct frame frames[FRAME_COUNT];
/* May go past FRAME_COUNT, when the deepest calls aren't followed. */
static int depth;

/* A tile the game passes as x in the low byte and y in the high byte, which outdoors counts from the loaded window. */
static void set_place(struct frame *frame, uint32_t place)
{
	int offset_x, offset_y;

	map_offset(&offset_x, &offset_y);
	frame->x = (int)(place & 0xFF) + offset_x;
	frame->y = (int)((place >> 8) & 0xFF) + offset_y;
}

/*
 * The lines written while a hooked call runs, with the creatures each names,
 * the creature whose health it tells the hit on, and the creature whose move
 * it tells. hurt marks the creatures that damage hurt in these lines, and
 * deaths holds the deaths, so that commit can say what health each hit left,
 * after the line that tells the hit, and each death after the line that last
 * names the creature.
 */
#define PENDING_COUNT 96
#define MENTION_COUNT 8

struct pending {
	struct text text;
	int mover, subject;
	int mentions[MENTION_COUNT];
	int mention_count;
};
static struct pending pending[PENDING_COUNT];
static int pending_count;
static uint8_t hurt[CREATURE_COUNT];
static struct {
	int creature, kind, indent;
} deaths[16];
static int death_count;

static int is_action(int kind)
{
	return kind == HOOK_MELEE || kind == HOOK_MISSILE || kind == HOOK_SPELL || kind == HOOK_SPECIAL ||
		kind == HOOK_MONSTER_TURN;
}

static int is_effect(int kind)
{
	return kind == HOOK_DAMAGE || kind == HOOK_KILL || kind == HOOK_HEAL || kind == HOOK_EFFECT;
}

static struct frame *top(void)
{
	return depth > 0 && depth <= FRAME_COUNT ? &frames[depth - 1] : NULL;
}

/* Whether a call under the top one is an action, whose effects are indented under the line that tells it. */
static int under_action(void)
{
	int i = (depth < FRAME_COUNT ? depth : FRAME_COUNT) - 2;

	for (; i >= 0; i--) {
		if (is_action(frames[i].kind))
			return 1;
	}
	return 0;
}

static void mention(struct pending *line, int index)
{
	int i;

	for (i = 0; i < line->mention_count; i++) {
		if (line->mentions[i] == index)
			return;
	}
	if (line->mention_count < MENTION_COUNT)
		line->mentions[line->mention_count++] = index;
}

/*
 * Finds a creature's name as a whole word in the line, after the occurrences
 * already tagged with an id, and for a creature outside the party, puts its id
 * after it. Returns whether the line names it.
 */
static int tag(struct text *text, int index)
{
	char name[NAME_SIZE], id[16];
	size_t length, id_length;
	char *at = text->data;

	creature_name(index, name, sizeof(name));
	length = strlen(name);
	if (!length)
		return 0;
	snprintf(id, sizeof(id), " #%d", index);
	id_length = strlen(id);
	while ((at = strstr(at, name)) != NULL) {
		size_t offset = (size_t)(at - text->data);
		int starts = offset == 0 || !isalnum((unsigned char)at[-1]);
		int ends = !isalnum((unsigned char)at[length]);

		if (starts && ends && strncmp(at + length, " #", 2) != 0) {
			if (index < FIRST_TOWN_CREATURE)
				return 1;
			if (text->length + id_length < sizeof(text->data)) {
				memmove(at + length + id_length, at + length, text->length - offset - length + 1);
				memcpy(at + length, id, id_length);
				text->length += id_length;
			}
			return 1;
		}
		at += length;
	}
	return 0;
}

/*
 * Puts the id after the name of a living creature that no hooked call named,
 * such as the one a spell the hooks don't cover acted on, when no other living
 * creature in the town has that name.
 */
static void tag_unique_names(struct text *text, struct pending *line)
{
	int index, other;

	for (index = FIRST_TOWN_CREATURE; index < CREATURE_COUNT; index++) {
		char name[NAME_SIZE], other_name[NAME_SIZE];
		int unique = 1;

		if (!alive(index))
			continue;
		creature_name(index, name, sizeof(name));
		if (!name[0] || !strstr(text->data, name))
			continue;
		for (other = FIRST_TOWN_CREATURE; other < CREATURE_COUNT && unique; other++) {
			if (other == index || !alive(other))
				continue;
			creature_name(other, other_name, sizeof(other_name));
			unique = strcmp(name, other_name) != 0;
		}
		if (unique && tag(text, index))
			mention(line, index);
	}
}

/* Replaces count bytes at offset in the line with replacement. */
static void replace(struct text *text, size_t offset, size_t count, const char *replacement)
{
	struct text result = {0};

	memcpy(result.data, text->data, offset);
	result.length = offset;
	result.data[offset] = 0;
	put(&result, replacement);
	put(&result, text->data + offset + count);
	*text = result;
}

/* "(%95)" as "(95% to hit)" in an attack's line, and as "(95%)" in others, such as "Making Potion: Failed. (%66)". */
static void fix_chances(struct text *text, int attack)
{
	char *at = text->data;

	while ((at = strstr(at, "(%")) != NULL) {
		size_t offset = (size_t)(at - text->data), digits = 0;
		char chance[32];

		while (isdigit((unsigned char)at[2 + digits]))
			digits++;
		if (!digits || at[2 + digits] != ')') {
			at += 2;
			continue;
		}
		snprintf(chance, sizeof(chance), "(%.*s%%%s)", (int)digits, at + 2, attack ? " to hit" : "");
		replace(text, offset, digits + 3, chance);
		at = text->data + offset + strlen(chance);
	}
}

/* The game's attack lines that leave out the target: "Rogue Warrior attacks and misses." and the like. */
static void name_target(struct text *text, const struct frame *frame)
{
	static const struct {
		const char *game, *before, *after;
	} forms[] = {
		{" attacks and misses.", " attacks ", " and misses."},
		{" misses.", " misses ", "."},
		{" hits but does no damage.", " hits ", " but does no damage."},
		{" hits and does no damage.", " hits ", " but does no damage."},
		{" punches.", " punches ", "."},
	};
	struct text attacker = {0}, target = {0}, middle = {0};
	size_t i;

	put_creature(&attacker, frame->actor);
	put_creature(&target, frame->target);
	if (strncmp(text->data, attacker.data, attacker.length) != 0)
		return;
	for (i = 0; i < sizeof(forms) / sizeof(forms[0]); i++) {
		size_t length = strlen(forms[i].game);

		if (strncmp(text->data + attacker.length, forms[i].game, length) != 0)
			continue;
		put(&middle, forms[i].before);
		put(&middle, target.data);
		put(&middle, forms[i].after);
		replace(text, attacker.length, length, middle.data);
		return;
	}
}

/* Writes a line, or holds it while a hooked call runs. */
static void commit(void);

static void add(const struct pending *line)
{
	if (depth == 0) {
		append_line(line->text.data, line->mover);
		return;
	}
	if (pending_count == PENDING_COUNT)
		commit();
	pending[pending_count++] = *line;
}

/*
 * An attack's own line, before the lines of what it caused: the game damages
 * the target first, and writes "Churdan hits Garrick but does no damage." after
 * the damage's "Garrick takes no damage.".
 */
static void add_attack_line(struct frame *frame, const struct pending *line)
{
	int at = frame->first_pending + frame->direct;

	if (depth == 0 || pending_count == PENDING_COUNT || at > pending_count) {
		add(line);
		return;
	}
	memmove(&pending[at + 1], &pending[at], (size_t)(pending_count - at) * sizeof(pending[0]));
	pending[at] = *line;
	pending_count++;
	frame->direct++;
}

/* A line the game writes, with ids, the target an attack line leaves out, and plainer wording. */
static void note_line(const char *game_text)
{
	char raw[TRANSCRIPT_LINE_SIZE];
	struct frame *frame = top();
	struct pending line = {0};
	struct text body = {0};
	int active = GAME_I16(COMBAT_ACTIVE), candidates[FRAME_COUNT * 3 + 1], count = 0, i, indent = 0;
	size_t length = text_from_game(game_text, strlen(game_text), raw, sizeof(raw));

	if (!length)
		return;
	while (raw[indent] == ' ')
		indent++;
	put(&body, raw + indent);
	line.mover = -1;
	line.subject = -1;
	if (strncmp(body.data, "Now active: ", 12) == 0 && body.length > 13) {
		struct text turn = {0};

		put(&turn, body.data + 12);
		if (turn.data[turn.length - 1] == '.')
			turn.data[--turn.length] = 0;
		put(&turn, "'s turn.");
		body = turn;
	} else if (strcmp(body.data, "You defend yourself.") == 0 && active >= 0 && active < PARTY_SIZE) {
		body.length = 0;
		body.data[0] = 0;
		put_creature(&body, active);
		put(&body, " defends.");
	} else if (strncmp(body.data, "Parry bonus: %", 14) == 0) {
		struct text parry = {0};

		put(&parry, "Parry bonus: ");
		put(&parry, body.data + 14);
		if (parry.data[parry.length - 1] == '.')
			parry.data[--parry.length] = 0;
		put(&parry, "%.");
		body = parry;
	}
	/* The creatures the hooked calls act with and on, innermost first, then the acting creature. */
	for (i = (depth < FRAME_COUNT ? depth : FRAME_COUNT) - 1; i >= 0; i--) {
		int j;

		if (frames[i].actor >= 0)
			candidates[count++] = frames[i].actor;
		if (frames[i].target >= 0)
			candidates[count++] = frames[i].target;
		for (j = 0; j < CANDIDATE_COUNT && frames[i].kind != HOOK_SUMMON; j++) {
			if (frames[i].candidates[j] >= 0 && frames[i].candidates[j] != frames[i].target)
				candidates[count++] = frames[i].candidates[j];
		}
	}
	if (is_creature(active))
		candidates[count++] = active;
	for (i = 0; i < count; i++) {
		if (is_creature(candidates[i]) && tag(&body, candidates[i]))
			mention(&line, candidates[i]);
	}
	for (i = 0; i < PARTY_SIZE; i++) {
		if (is_creature(i) && tag(&body, i))
			mention(&line, i);
	}
	tag_unique_names(&body, &line);
	if (frame && (frame->kind == HOOK_MELEE || frame->kind == HOOK_MISSILE) && frame->actor >= 0 &&
		frame->target >= 0) {
		name_target(&body, frame);
		mention(&line, frame->actor);
		mention(&line, frame->target);
		line.subject = frame->target;
	}
	if (frame && frame->kind == HOOK_DAMAGE)
		line.subject = frame->target;
	/* The game's Look line doesn't say which tile it describes. */
	if (frame && frame->kind == HOOK_LOOK && strcmp(body.data, "You look at this space and see:") == 0) {
		body.length = 0;
		body.data[0] = 0;
		put(&body, "You look at ");
		put_place(&body, frame->x, frame->y);
		put(&body, " and see:");
	}
	fix_chances(&body, frame && (frame->kind == HOOK_MELEE || frame->kind == HOOK_MISSILE));
	if (frame && is_effect(frame->kind) && under_action())
		indent = 2;
	for (i = 0; i < indent; i++)
		put(&line.text, " ");
	if (frame && frame->kind == HOOK_MELEE && frame->free_attack)
		put(&line.text, "Free attack: ");
	put(&line.text, body.data);
	if (frame && (frame->kind == HOOK_MELEE || frame->kind == HOOK_MISSILE))
		add_attack_line(frame, &line);
	else
		add(&line);
}

/* The last held line from first on that names a creature, or tells a hit on it; -1 for none. */
static int last_mention(int index, int first)
{
	int i, j;

	for (i = pending_count - 1; i >= first; i--) {
		for (j = 0; j < pending[i].mention_count; j++) {
			if (pending[i].mentions[j] == index)
				return i;
		}
	}
	return -1;
}

static int last_hit(int index)
{
	int i;

	for (i = pending_count - 1; i >= 0; i--) {
		if (pending[i].subject == index)
			return i;
	}
	return -1;
}

/* Adds a note to a line: inside the brackets it ends with, or in brackets of its own. */
static void annotate(struct text *text, const char *note)
{
	if (text->length && text->data[text->length - 1] == ')') {
		struct text closing = {0};

		text->data[--text->length] = 0;
		put(&closing, ", ");
		put(&closing, note);
		put(&closing, ")");
		put(text, closing.data);
		return;
	}
	put(text, " (");
	put(text, note);
	put(text, ")");
}

/* A held line about a creature, indented under the action it belongs to unless it tells a move, an action of its own. */
static void add_about(int index, const char *rest, int mover)
{
	struct pending line = {0};

	line.mover = mover;
	line.subject = -1;
	if (mover < 0 && under_action())
		put(&line.text, "  ");
	put_creature(&line.text, index);
	put(&line.text, rest);
	mention(&line, index);
	add(&line);
}

/*
 * What an effect, healing or upkeep call changed about a creature: effects
 * that took hold, with their turns, or wore off, and health it gained. The
 * note goes with the game's line that names the creature, where the call wrote
 * one, and leaves out the effect's name where that line already says it;
 * otherwise the change gets a line of its own. During upkeep, the effects that
 * only count down a turn are left out.
 */
static void tell_changes(const struct frame *frame, int i, int upkeep)
{
	int index = frame->candidates[i], effect, hp = field(index, CREATURE_HP);
	const struct snapshot *before = &frame->before[i];
	int line = upkeep ? -1 : last_mention(index, frame->first_pending);
	struct text notes = {0};

	if (!alive(index))
		return;
	for (effect = 0; effect < STATUS_EFFECT_COUNT; effect++) {
		int was = before->effects[effect], now = field(index, CREATURE_STATUS_EFFECTS + 2 * effect);
		const char *name = condition_name(effect, now ? now : was);
		char note[96];

		if (was == now || (upkeep && now != 0))
			continue;
		if (now == 0)
			snprintf(note, sizeof(note), "no longer %s", name);
		else if (line >= 0 && strstr(pending[line].text.data, name))
			snprintf(note, sizeof(note), "%d turn%s", abs(now), abs(now) == 1 ? "" : "s");
		else
			snprintf(note, sizeof(note), "%s for %d turn%s", name, abs(now), abs(now) == 1 ? "" : "s");
		if (notes.length)
			put(&notes, ", ");
		put(&notes, note);
	}
	if (hp > before->hp) {
		if (notes.length)
			put(&notes, ", ");
		put_number(&notes, line >= 0 ? "now %dhp" : upkeep ? "back to %dhp" : "healed to %dhp", hp);
	}
	if (!notes.length)
		return;
	if (line >= 0) {
		annotate(&pending[line].text, notes.data);
		return;
	}
	{
		struct text rest = {0};

		put(&rest, " is ");
		put(&rest, notes.data);
		put(&rest, ".");
		add_about(index, rest.data, -1);
	}
}

/* A creature's move in combat, which steps of the same creature in a row update, for a creature the party can see. */
static void tell_move(int index, const struct snapshot *before)
{
	const uint8_t *record = creature(index);
	int x = record[CREATURE_POSITION], y = record[CREATURE_POSITION + 1];
	struct text rest = {0};

	if ((x == before->x && y == before->y) || !alive(index) ||
		(index >= FIRST_TOWN_CREATURE && !creature_visible(index)))
		return;
	put_number(&rest, " moves to [%d,", x);
	put_number(&rest, "%d].", y);
	if (pending_count > 0 && pending[pending_count - 1].mover == index) {
		struct text text = {0};

		put_creature(&text, index);
		put(&text, rest.data);
		pending[pending_count - 1].text = text;
		return;
	}
	add_about(index, rest.data, index);
}

/* A creature that a summoning brought: its id in the game's line that names it, or a line of its own. */
static void tell_summoned(const struct frame *frame)
{
	int index, i;

	for (index = FIRST_TOWN_CREATURE; index < CREATURE_COUNT; index++) {
		int named = 0;

		if (frame->present[index] || !alive(index))
			continue;
		named = last_mention(index, frame->first_pending) >= 0;
		for (i = frame->first_pending; i < pending_count && !named; i++) {
			if (tag(&pending[i].text, index)) {
				mention(&pending[i], index);
				named = 1;
			}
		}
		if (!named) {
			struct text rest = {0};

			put_number(&rest, " appears (%dhp).", field(index, CREATURE_HP));
			add_about(index, rest.data, -1);
		}
	}
}

/* "(157/187hp, 69/81sp, blessed 3)": a creature's health, spell points for a party member, and effects. */
static void put_state(struct text *text, int index)
{
	int effect;

	put_number(text, " (%d", field(index, CREATURE_HP));
	if (index < PARTY_SIZE) {
		put_number(text, "/%dhp", field(index, CREATURE_HP_MAX));
		if (field(index, CREATURE_SP_MAX) > 0) {
			put_number(text, ", %d", field(index, CREATURE_SP));
			put_number(text, "/%dsp", field(index, CREATURE_SP_MAX));
		}
	} else {
		put(text, "hp");
	}
	for (effect = 0; effect < STATUS_EFFECT_COUNT; effect++) {
		int value = field(index, CREATURE_STATUS_EFFECTS + 2 * effect);

		if (!value)
			continue;
		put(text, ", ");
		put(text, condition_name(effect, value));
		put_number(text, " %d", abs(value));
	}
	put(text, ")");
}

/* A list of creatures, "Rogue Warrior #40 (65hp), #41 (65hp), Rogue Archer #46 (40hp)", or nothing. */
static void put_side(struct text *text, const char *heading, int enemies)
{
	char last[NAME_SIZE] = "";
	int index, any = 0;

	for (index = FIRST_TOWN_CREATURE; index < CREATURE_COUNT; index++) {
		int attitude = field(index, CREATURE_ATTITUDE);
		char name[NAME_SIZE];

		if (!alive(index))
			continue;
		/* The party's summoned creatures have attitude 0, below the allies'. */
		if (enemies ? !is_enemy(index) : attitude >= ATTITUDE_HOSTILE || !creature_visible(index) ||
			(attitude < ATTITUDE_ALLY && field(index, CREATURE_SUMMONED) <= 0))
			continue;
		put(text, any ? ", " : heading);
		any = 1;
		creature_name(index, name, sizeof(name));
		if (strcmp(name, last) != 0) {
			put(text, name);
			put(text, " ");
			snprintf(last, sizeof(last), "%s", name);
		}
		put_number(text, "#%d", index);
		put_state(text, index);
	}
	if (any)
		put(text, ".");
}

/* After the game's "Starting new round.", everyone's health and effects. */
static void tell_round(const struct frame *frame)
{
	struct pending line = {0};
	int i, started_round = 0, any = 0;

	for (i = frame->first_pending; i < pending_count; i++) {
		if (strcmp(pending[i].text.data, "Starting new round.") == 0)
			started_round = 1;
	}
	if (!started_round)
		return;
	line.mover = -1;
	line.subject = -1;
	put(&line.text, "  Party: ");
	for (i = 0; i < PARTY_SIZE; i++) {
		if (!is_creature(i) || !alive(i))
			continue;
		if (any)
			put(&line.text, ", ");
		any = 1;
		put_creature(&line.text, i);
		put_state(&line.text, i);
	}
	put(&line.text, ".");
	add(&line);
	line.text.length = 0;
	line.text.data[0] = 0;
	put_side(&line.text, "  Allies: ", 0);
	if (line.text.length)
		add(&line);
	line.text.length = 0;
	line.text.data[0] = 0;
	put_side(&line.text, "  Enemies: ", 1);
	if (line.text.length)
		add(&line);
}

/*
 * The items the get items window shows as it opens, which the game shows
 * nowhere else, and where they are: "Get items at [12,17]: Candle (2), Stone
 * Javelin (3), Necklace (not identified)." for a container that Look opens,
 * or "Get items around [19,33]:" for the g key. Each item the party takes
 * from it, the game's log tells as a find, "Garrick gets Candle.".
 */
static void tell_get_items(const struct frame *frame)
{
	struct pending line = {0};
	int entry, any = 0;

	line.mover = -1;
	line.subject = -1;
	put(&line.text, frame->around ? "Get items around " : "Get items at ");
	put_place(&line.text, frame->x, frame->y);
	put(&line.text, ": ");
	for (entry = 0; entry < GROUND_ITEM_COUNT; entry++) {
		int index = get_items_entry(entry);
		struct game_item item;
		struct text notes = {0};
		char name[GAME_TEXT_SIZE(ITEM_TYPE_NAME_SIZE)];

		if (index < 0)
			continue;
		item = load_item((const void *)(uintptr_t)(GROUND_ITEMS + index * ITEM_SIZE));
		item_name(&item, name, sizeof(name));
		if (any)
			put(&line.text, ", ");
		any = 1;
		put(&line.text, name);
		/* A wand's charges are uses; any other item's are how many a stack holds (0x447210). */
		if (item.charges && item_variety(item.type) == VARIETY_WAND)
			put_number(&notes, item.charges == 1 ? "%d charge" : "%d charges", item.charges);
		else if (item.charges > 1)
			put_number(&notes, "%d", item.charges);
		if (!item_identified(&item))
			put(&notes, notes.length ? ", not identified" : "not identified");
		if (item.flags & ITEM_NOT_YOURS)
			put(&notes, notes.length ? ", not yours" : "not yours");
		if (notes.length) {
			put(&line.text, " (");
			put(&line.text, notes.data);
			put(&line.text, ")");
		}
	}
	if (!any)
		return;
	put(&line.text, ".");
	add(&line);
}

static int argument(const uint32_t *stack, int number)
{
	return (int16_t)(stack[number] & 0xFFFF);
}

void transcript_enter(int kind, const uint32_t *stack)
{
	struct frame *frame;
	int active = GAME_I16(COMBAT_ACTIVE), i;

	if (!started)
		start();
	if (kind == HOOK_LOG || kind == HOOK_LOG_FLAGGED) {
		const char *text = (const char *)(uintptr_t)stack[1];

		/* The game writes a line only while its log is on, and the flagged function only once a game is under way. */
		if (!hooked || !GAME_BYTE(LOG_ON) || !text || !text[0] ||
			(kind == HOOK_LOG_FLAGGED && GAME_I16(MODE) < MODE_OUTDOORS))
			return;
		note_line(text);
		return;
	}
	depth++;
	frame = top();
	if (!frame)
		return;
	frame->kind = kind;
	frame->actor = frame->target = -1;
	frame->free_attack = 0;
	frame->screen = GAME_I16(SCREEN);
	frame->first_pending = pending_count;
	frame->direct = 0;
	for (i = 0; i < CANDIDATE_COUNT; i++)
		frame->candidates[i] = -1;
	switch (kind) {
	case HOOK_DAMAGE:
	case HOOK_KILL:
	case HOOK_STEP:
	case HOOK_UPKEEP:
		frame->target = argument(stack, 1);
		break;
	case HOOK_MELEE:
	case HOOK_MISSILE:
		frame->actor = argument(stack, 1);
		frame->target = argument(stack, 2);
		frame->free_attack = kind == HOOK_MELEE && stack[0] == FREE_ATTACK_RETURN;
		break;
	case HOOK_HEAL:
	case HOOK_EFFECT:
		for (i = 0; i < CANDIDATE_COUNT; i++) {
			int value = argument(stack, i + 1), j, seen = 0;

			for (j = 0; j < i; j++)
				seen |= frame->candidates[j] == value;
			if (!seen && is_creature(value))
				frame->candidates[i] = value;
		}
		break;
	case HOOK_SPELL:
	case HOOK_SPECIAL:
	case HOOK_MONSTER_TURN:
		frame->actor = active;
		break;
	case HOOK_PARTY_MOVE:
		if (GAME_I16(MODE) == MODE_COMBAT)
			frame->target = active;
		break;
	case HOOK_SUMMON:
		for (i = 0; i < CREATURE_COUNT; i++)
			frame->present[i] = field(i, CREATURE_STATUS) != 0;
		break;
	case HOOK_LOOK:
		set_place(frame, stack[1]);
		break;
	case HOOK_GET_ITEMS:
		frame->around = (stack[2] & 0xFF) == 0;
		break;
	}
	if (!is_creature(frame->actor))
		frame->actor = -1;
	if (!is_creature(frame->target))
		frame->target = -1;
	if (frame->target >= 0 && kind != HOOK_MELEE && kind != HOOK_MISSILE)
		frame->candidates[0] = frame->target;
	for (i = 0; i < CANDIDATE_COUNT; i++) {
		if (frame->candidates[i] >= 0)
			take(frame->candidates[i], &frame->before[i]);
	}
}

/* What a call changed, as it returns. */
static void finish(const struct frame *frame)
{
	int combat = GAME_I16(MODE) == MODE_COMBAT, i;

	switch (frame->kind) {
	case HOOK_DAMAGE:
		if (frame->target >= 0 && field(frame->target, CREATURE_HP) < frame->before[0].hp)
			hurt[frame->target] = 1;
		break;
	case HOOK_KILL:
		if (frame->target >= 0 && !alive(frame->target) && frame->before[0].status == 1 &&
			death_count < (int)(sizeof(deaths) / sizeof(deaths[0]))) {
			deaths[death_count].creature = frame->target;
			deaths[death_count].kind = field(frame->target, CREATURE_STATUS);
			deaths[death_count].indent = under_action();
			death_count++;
		}
		break;
	case HOOK_HEAL:
	case HOOK_EFFECT:
		for (i = 0; i < CANDIDATE_COUNT; i++) {
			if (frame->candidates[i] >= 0)
				tell_changes(frame, i, 0);
		}
		break;
	case HOOK_UPKEEP:
		if (frame->candidates[0] >= 0)
			tell_changes(frame, 0, 1);
		break;
	case HOOK_STEP:
	case HOOK_PARTY_MOVE:
		if (combat && frame->candidates[0] >= 0)
			tell_move(frame->candidates[0], &frame->before[0]);
		break;
	case HOOK_SUMMON:
		tell_summoned(frame);
		break;
	case HOOK_ROUND:
		if (combat)
			tell_round(frame);
		break;
	case HOOK_GET_ITEMS:
		if (frame->screen != SCREEN_GET_ITEMS && GAME_I16(SCREEN) == SCREEN_GET_ITEMS) {
			struct frame placed = *frame;

			set_place(&placed, GAME_BYTE(GET_ITEMS_PLACE) | (uint32_t)GAME_BYTE(GET_ITEMS_PLACE + 1) << 8);
			tell_get_items(&placed);
		}
		break;
	}
}

static void tell_death(int i)
{
	struct pending line = {0};

	line.mover = -1;
	line.subject = -1;
	if (deaths[i].indent)
		put(&line.text, "  ");
	put_creature(&line.text, deaths[i].creature);
	put(&line.text, deaths[i].kind == STATUS_STONE ? " turns to stone." : " dies.");
	append_line(line.text.data, -1);
}

/* Writes the held lines, with the health each hit left after the line that tells it, and each death in its place. */
static void commit(void)
{
	int index, i, d;

	for (index = 0; index < CREATURE_COUNT; index++) {
		int line;

		if (!hurt[index])
			continue;
		hurt[index] = 0;
		line = alive(index) ? last_hit(index) : -1;
		if (line >= 0) {
			char note[32];

			snprintf(note, sizeof(note), "%dhp left", field(index, CREATURE_HP));
			annotate(&pending[line].text, note);
		}
	}
	for (i = 0; i < pending_count; i++) {
		append_line(pending[i].text.data, pending[i].mover);
		for (d = 0; d < death_count; d++) {
			if (deaths[d].creature >= 0 && last_mention(deaths[d].creature, 0) == i) {
				tell_death(d);
				deaths[d].creature = -1;
			}
		}
	}
	for (d = 0; d < death_count; d++) {
		if (deaths[d].creature >= 0)
			tell_death(d);
	}
	pending_count = 0;
	death_count = 0;
}

void transcript_exit(int kind)
{
	if (depth == 0)
		return;
	if (kind >= 0 && top())
		finish(top());
	depth--;
	if (depth == 0)
		commit();
}
