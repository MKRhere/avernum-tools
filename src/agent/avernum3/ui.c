/*
 * Reads what the game asks of the player: open dialogs, the conversation,
 * targeting letters, the get items window and spell lists.
 */
#include <stdio.h>

#include "avernum3.h"
#include "game.h"

/* Dialog item types. */
enum {
	ITEM_BUTTON = 0,
	ITEM_DEFAULT_BUTTON = 1,
	ITEM_CHECK_BOX = 2,
	ITEM_PICTURE = 5,
	ITEM_TEXT_FIELD = 6,
	ITEM_CLICKABLE_TEXT = 8,
	ITEM_LINK = 10,
	ITEM_LINK_FRAMED = 11,
};

/* Special values of a dialog item's key. */
enum {
	KEY_LEFT = 20,
	KEY_RIGHT = 21,
	KEY_UP = 22,
	KEY_DOWN = 23,
	KEY_ESCAPE = 24,
	KEY_ENTER = 31,
};

#define CUSTOM_DIALOG 900
#define RECORD_BUTTON 1000

int game_string(int id, char *text, int size)
{
	wchar_t wide[1024];
	int length = LoadStringW(GetModuleHandleW(NULL), (UINT)id, wide, (int)(sizeof(wide) / sizeof(wide[0])));

	if (length <= 0) {
		text[0] = '\0';
		return 0;
	}
	return (int)text_from_wide(wide, text, (size_t)size);
}

/* The game's texts write quotation marks as '_' and line breaks as '|'. */
static void plain_text(char *text)
{
	for (; *text; text++) {
		if (*text == '_')
			*text = '"';
		else if (*text == '|')
			*text = '\n';
	}
}

int top_dialog(void)
{
	int best = -1, best_order = -1, slot;

	for (slot = 0; slot < DIALOG_SLOTS; slot++) {
		int order = GAME_I16(DIALOG_ORDER + 2 * slot);

		if (order >= 0 && order > best_order) {
			best = slot;
			best_order = order;
		}
	}
	return best;
}

HWND dialog_window(int slot)
{
	return (HWND)(uintptr_t)GAME_U32(DIALOG_WINDOW + 4 * slot);
}

int dialog_template(int slot)
{
	return GAME_I16(DIALOG_TEMPLATE + 2 * slot);
}

HWND dialog_text_field(int slot)
{
	HWND edit = (HWND)(uintptr_t)GAME_U32(DIALOG_TEXT_FIELD);

	/* The handle stays behind after its dialog closes, so it must still belong to this dialog. */
	if (!edit || !IsWindow(edit) || GetParent(edit) != dialog_window(slot) || !IsWindowVisible(edit))
		return NULL;
	return edit;
}

static int item_is_button(int item)
{
	int type = GAME_BYTE(DIALOG_ITEM_TYPE + item);

	return type == ITEM_BUTTON || type == ITEM_DEFAULT_BUTTON || type == ITEM_CHECK_BOX ||
		type == ITEM_CLICKABLE_TEXT || type == ITEM_LINK || type == ITEM_LINK_FRAMED;
}

/* The text an item shows, or "" for an item without text storage. */
static const char *item_text(int item, size_t *size)
{
	if (item < 10) {
		*size = 256;
		return (const char *)(uintptr_t)(DIALOG_LONG_TEXT + item * 256);
	}
	if (item < 140) {
		*size = 35;
		return (const char *)(uintptr_t)(DIALOG_SHORT_TEXT + (item - 10) * 35);
	}
	*size = 0;
	return "";
}

/* Writes a button's label: template button types have fixed labels, the custom dialog's come from string list 1. */
void write_dialog_button_label(struct json_writer *out, int item)
{
	int flag = GAME_I16(DIALOG_ITEM_FLAG + 2 * item);
	int type = GAME_BYTE(DIALOG_ITEM_TYPE + item);
	char label[300];

	if (type != ITEM_BUTTON && type != ITEM_DEFAULT_BUTTON) {
		size_t size;
		const char *text = item_text(item, &size);

		write_game_text(out, text, size);
		return;
	}
	if (flag == RECORD_BUTTON) {
		json_write_string(out, "Record");
		return;
	}
	if (flag > RECORD_BUTTON) {
		char text[256];

		game_string(300 + flag % 1000, text, sizeof(text));
		snprintf(label, sizeof(label), "%d - %s", flag / 1000, text);
		json_write_string(out, label);
		return;
	}
	if (flag >= 0 && flag < 150) {
		const char *text = (const char *)(uintptr_t)GAME_U32(BUTTON_LABELS + 4 * flag);

		if (text) {
			write_game_text(out, text, 64);
			return;
		}
	}
	json_write_null(out);
}

const char *key_name(int key)
{
	static char character[2];

	switch (key) {
	case KEY_LEFT:
		return "left";
	case KEY_RIGHT:
		return "right";
	case KEY_UP:
		return "up";
	case KEY_DOWN:
		return "down";
	case KEY_ESCAPE:
		return "escape";
	case KEY_ENTER:
		return "enter";
	default:
		if (key > ' ' && key < 127) {
			character[0] = (char)key;
			return character;
		}
		return NULL;
	}
}

/* The key that presses a dialog item, or 0. A default button is pressed by Enter whatever its own key. */
int dialog_item_key(int item)
{
	if (GAME_BYTE(DIALOG_ITEM_TYPE + item) == ITEM_DEFAULT_BUTTON)
		return KEY_ENTER;
	return GAME_BYTE(DIALOG_ITEM_KEY + item) == 255 ? 0 : GAME_BYTE(DIALOG_ITEM_KEY + item);
}

/* Lists a dialog's items ordered by item number. Returns the count. */
static int dialog_items(int template, int *items, int max)
{
	int count = 0, item, i;

	for (item = 0; item < DIALOG_ITEMS && count < max; item++) {
		if (GAME_I16(DIALOG_ITEM_TEMPLATE + 2 * item) != template)
			continue;
		for (i = count; i > 0 && GAME_I16(DIALOG_ITEM_NUMBER + 2 * items[i - 1]) > GAME_I16(DIALOG_ITEM_NUMBER + 2 * item); i--)
			items[i] = items[i - 1];
		items[i] = item;
		count++;
	}
	return count;
}

int dialog_button(int slot, int number)
{
	int items[64], count = dialog_items(dialog_template(slot), items, 64), i;

	for (i = 0; i < count; i++)
		if (item_is_button(items[i]) && GAME_I16(DIALOG_ITEM_NUMBER + 2 * items[i]) == number)
			return items[i];
	return -1;
}

RECT dialog_item_rect(int item)
{
	RECT rect;

	memcpy(&rect, (const void *)(uintptr_t)(DIALOG_ITEM_RECT + item * sizeof(RECT)), sizeof(rect));
	return rect;
}

/* The window that tells about an item, which the item's Info button opens. */
#define ITEM_INFORMATION 998

/* Whether text starts with prefix; if it does, moves text past it. */
static int take(const char **text, const char *prefix)
{
	size_t length = strlen(prefix);

	if (strncmp(*text, prefix, length) != 0)
		return 0;
	*text += length;
	return 1;
}

/*
 * Appends the text up to end, such as the weight in "0.2 pounds.", and moves
 * text past the full stop after it. Returns 0 when the text has no end.
 */
static int take_until(const char **text, const char *end, struct buffer *out)
{
	const char *found = strstr(*text, end), *stop;

	if (!found)
		return 0;
	buffer_append(out, *text, (size_t)(found - *text));
	stop = strchr(found, '.');
	*text = stop ? stop + 1 : found + strlen(found);
	return 1;
}

/*
 * Appends what a line such as "This is a Ring. It weighs 0.2 pounds. It's
 * worth 1300 coins." says, as "Ring, 0.2lb, worth 1300 coins", with "not
 * identified" and "cursed" where the line says so. The rest of a line in
 * another form is appended as it is.
 */
static void append_item_summary(struct buffer *out, const char *line)
{
	const char *end;

	if (!take(&line, "This is ")) {
		buffer_puts(out, line);
		return;
	}
	if (!take(&line, "a ") && !take(&line, "an "))
		take(&line, "some ");
	end = strchr(line, '.');
	if (!end)
		end = line + strlen(line);
	buffer_append(out, line, (size_t)(end - line));
	line = *end ? end + 1 : end;
	for (;;) {
		while (*line == ' ')
			line++;
		if (!*line)
			return;
		if (take(&line, "It's not identified.")) {
			buffer_puts(out, ", not identified");
			continue;
		}
		if (take(&line, "It's cursed.")) {
			buffer_puts(out, ", cursed");
			while (*line == ' ')
				line++;
			take(&line, "You can't sell or unequip it.");
			continue;
		}
		if (take(&line, "It weighs ")) {
			buffer_puts(out, ", ");
			if (take_until(&line, " pound", out)) {
				buffer_puts(out, "lb");
				continue;
			}
		} else if (take(&line, "It's worth ")) {
			buffer_puts(out, ", worth ");
			if (take_until(&line, " coins", out)) {
				buffer_puts(out, " coins");
				continue;
			}
		} else {
			buffer_puts(out, ", ");
		}
		buffer_puts(out, line);
		return;
	}
}

/*
 * Reads the text of the dialog item numbered number on one line, with single
 * spaces between its sentences, or returns 0 when it shows none.
 */
static size_t numbered_text(const int *items, int count, int number, char *out, size_t out_size)
{
	int i;

	for (i = 0; i < count; i++) {
		size_t size, length, c, kept = 0;
		const char *text;

		if (GAME_I16(DIALOG_ITEM_NUMBER + 2 * items[i]) != number)
			continue;
		text = item_text(items[i], &size);
		if (!size || !text[0] || text[0] == ' ')
			return 0;
		length = text_from_game(text, size, out, out_size);
		for (c = 0; c < length; c++) {
			char character = out[c] == '\r' ? ' ' : out[c];

			if (character != ' ' || (kept > 0 && out[kept - 1] != ' '))
				out[kept++] = character;
		}
		out[kept] = 0;
		return kept;
	}
	return 0;
}

/*
 * The item information window as one line, such as "Firewalker Band (Ring,
 * 0.2lb, worth 1300 coins). Abilities: +40% Resistance: Elements, Magic": the
 * item's name (item 2), its kind, weight and worth from the line under the name
 * (item 6), the game's line on damage or protection (item 7), and the
 * abilities (items 10 to 17). The item's description (item 8) is left out: it
 * tells what kind of thing the item is, which the kind already says.
 */
static void write_item_information(struct json_writer *out, const int *items, int count)
{
	struct buffer line = {0};
	char text[GAME_TEXT_SIZE(256)];
	int number, abilities = 0;

	if (numbered_text(items, count, 2, text, sizeof(text)))
		buffer_puts(&line, text);
	if (numbered_text(items, count, 6, text, sizeof(text))) {
		buffer_puts(&line, " (");
		append_item_summary(&line, text);
		buffer_puts(&line, ").");
	}
	/*
	 * Without what every item of a kind says: that an item isn't identified,
	 * which the line above tells, and what food is for.
	 */
	if (numbered_text(items, count, 7, text, sizeof(text)) && strncmp(text, "You won't be able to tell", 25) != 0 &&
		strncmp(text, "This is food.", 13) != 0) {
		buffer_puts(&line, " ");
		buffer_puts(&line, text);
	}
	for (number = 10; number <= 17; number++) {
		if (!numbered_text(items, count, number, text, sizeof(text)) || strcmp(text, "None.") == 0 ||
			strcmp(text, "Not identified.") == 0)
			continue;
		buffer_puts(&line, abilities++ ? "; " : " Abilities: ");
		buffer_puts(&line, text);
	}
	json_write_string_n(out, line.data ? line.data : "", line.length);
	buffer_free(&line);
}

/* Whether dialog item a shows above b, or level with it and to its left. */
static int shows_before(int a, int b)
{
	RECT first = dialog_item_rect(a), second = dialog_item_rect(b);

	return first.top < second.top || (first.top == second.top && first.left < second.left);
}

/*
 * A dialog's text items in the order it shows them, top to bottom: the item
 * numbers don't always follow it, as in a sign's dialog (1014), whose heading
 * "You read the sign:" comes after the sign's text.
 */
static int text_items(const int *items, int count, int *texts)
{
	int found = 0, i, j;

	for (i = 0; i < count; i++) {
		int type = GAME_BYTE(DIALOG_ITEM_TYPE + items[i]);

		if (item_is_button(items[i]) || type == ITEM_PICTURE || type == ITEM_TEXT_FIELD)
			continue;
		for (j = found; j > 0 && shows_before(items[i], texts[j - 1]); j--)
			texts[j] = texts[j - 1];
		texts[j] = items[i];
		found++;
	}
	return found;
}

void write_dialog(struct json_writer *out)
{
	int slot = top_dialog();
	int items[64], texts[64], count, text_count, i;

	if (slot < 0) {
		json_write_null(out);
		return;
	}
	count = dialog_items(dialog_template(slot), items, 64);
	json_object_begin(out);
	json_key(out, "template");
	json_write_int(out, dialog_template(slot));
	/* watch gives an item's information in full each time, since its line is short already and its start names only the item. */
	if (dialog_template(slot) == ITEM_INFORMATION) {
		json_key(out, "item_information");
		json_write_bool(out, 1);
	}
	json_key(out, "text");
	json_array_begin(out);
	if (dialog_template(slot) == ITEM_INFORMATION)
		write_item_information(out, items, count);
	text_count = dialog_template(slot) == ITEM_INFORMATION ? 0 : text_items(items, count, texts);
	for (i = 0; i < text_count; i++) {
		size_t size;
		const char *text = item_text(texts[i], &size);

		if (size && text[0] && text[0] != ' ') {
			char copy[GAME_TEXT_SIZE(256)];
			size_t length = text_from_game(text, size, copy, sizeof(copy)), c;

			/* The game stores a line break as a carriage return. */
			for (c = 0; c < length; c++)
				if (copy[c] == '\r')
					copy[c] = '\n';
			json_write_string_n(out, copy, length);
		}
	}
	json_array_end(out);
	json_key(out, "buttons");
	json_array_begin(out);
	for (i = 0; i < count; i++) {
		const char *key;

		if (!item_is_button(items[i]) || !GAME_BYTE(DIALOG_ITEM_ACTIVE + items[i]))
			continue;
		/* Type 143 is an invisible button. */
		if (GAME_I16(DIALOG_ITEM_FLAG + 2 * items[i]) == 143 && GAME_BYTE(DIALOG_ITEM_TYPE + items[i]) <= ITEM_DEFAULT_BUTTON)
			continue;
		json_object_begin(out);
		json_key(out, "number");
		json_write_int(out, GAME_I16(DIALOG_ITEM_NUMBER + 2 * items[i]));
		json_key(out, "label");
		write_dialog_button_label(out, items[i]);
		key = key_name(dialog_item_key(items[i]));
		if (key) {
			json_key(out, "key");
			json_write_string(out, key);
		}
		json_object_end(out);
	}
	json_array_end(out);
	if (dialog_text_field(slot)) {
		wchar_t wide[256];
		char text[GAME_TEXT_SIZE(256)];

		GetWindowTextW(dialog_text_field(slot), wide, (int)(sizeof(wide) / sizeof(wide[0])));
		text_from_wide(wide, text, sizeof(text));
		json_key(out, "text_field");
		json_write_string(out, text);
	}
	json_object_end(out);
}

/* The type of the dialogue node being shown, or -1. */
static int talk_node_type(void)
{
	int node = GAME_I16(TALK_NODE);

	if (node < 0 || node >= 100)
		return -1;
	return GAME_I16(TALK_NODES + (uint32_t)node * TALK_NODE_SIZE + TALK_NODE_TYPE);
}

/* Writes the text a conversation string id stands for, unless it is empty. second picks the node's second text. */
static void write_talk_text(struct json_writer *out, int id, int second)
{
	char text[GAME_TEXT_SIZE(256)];
	size_t length;

	text[0] = '\0';
	/* A text built in code is only in what the game drew; the agent has that unless it was loaded since. */
	if (id == -1 && talk_drawn_text(second)) {
		snprintf(text, sizeof(text), "%s", talk_drawn_text(second));
		id = 0;
	}
	/* An identify node only hides its own text from Record; that text is what the game shows. */
	if (id == -1 && talk_node_type() == TALK_NODE_IDENTIFY && GAME_U32(TALK_BLOCK))
		id = 2000 + 2 * GAME_I16(TALK_NODE) + second;
	if (id >= 2000 && id < 2200 && GAME_U32(TALK_BLOCK))
		text_from_game((const char *)(uintptr_t)(GAME_U32(TALK_BLOCK) + (id - 2000) * 256), 256, text, sizeof(text));
	else if (id >= 3000)
		game_string(4500 + id - 3000, text, sizeof(text));
	else if (id >= 1 && id < 1000 && GAME_U32(TOWN_STRINGS))
		text_from_game((const char *)(uintptr_t)(GAME_U32(TOWN_STRINGS) + id * 256), 256, text, sizeof(text));
	else if (id == -1)
		snprintf(text, sizeof(text), "%s", "(the agent was loaded after this text was shown; see the screenshot)");
	length = strlen(text);
	while (length > 0 && text[length - 1] == ' ')
		text[--length] = '\0';
	plain_text(text);
	if (length)
		json_write_string(out, text);
}

int talk_option_at(int x, int y)
{
	int i;

	/* As 0x41DAD0 tests them, with PtInRect (0x4A6570): right and bottom are outside. */
	for (i = 0; i < 8; i++) {
		RECT rect;

		memcpy(&rect, (const void *)(uintptr_t)(TALK_OPTION_RECTS + i * sizeof(RECT)), sizeof(rect));
		if (rect.right > 0 && x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom)
			return i;
	}
	return -1;
}

int talk_option(int i, char *text, int size)
{
	int personality = GAME_I16(TALK_PERSONALITY);
	int first_node = GAME_I16(TALK_FIRST_NODES + 2 * (personality % 20));
	int node = GAME_I16(TALK_OPTION_NODES + 2 * i);
	RECT rect;

	memcpy(&rect, (const void *)(uintptr_t)(TALK_OPTION_RECTS + i * sizeof(RECT)), sizeof(rect));
	if (rect.right <= 0)
		return 0;
	text[0] = '\0';
	if (node == -1 && GAME_BYTE(TALK_ENDED)) {
		snprintf(text, (size_t)size, "%s", "The conversation ends.");
	} else if (node == -1) {
		/* Stock lines, used when no other question is left. */
		game_string(1500 + 40 + personality % 7, text, size);
	} else if (node == first_node) {
		game_string(1500 + 30 + personality % 7, text, size);
	} else if (GAME_U32(TALK_BLOCK)) {
		text_from_game((const char *)(uintptr_t)(GAME_U32(TALK_BLOCK) + TALK_OPTION_TEXT + node * TALK_OPTION_TEXT_SIZE),
			TALK_OPTION_TEXT_SIZE, text, (size_t)size);
	}
	return 1;
}

void write_conversation(struct json_writer *out)
{
	int speaker = GAME_I16(TALK_SPEAKER), i;

	json_object_begin(out);
	json_key(out, "with");
	write_game_text(out, (const char *)TALK_HEADER, 64);
	json_key(out, "speaker");
	json_write_int(out, speaker);
	/* Where the speaker stands, so that a reader of the conversation can find them again. */
	if (speaker >= 0 && speaker < CREATURE_COUNT && GAME_I16((uintptr_t)creature(speaker) + CREATURE_STATUS) != 0) {
		const uint8_t *place = creature(speaker) + CREATURE_POSITION;
		int offset_x, offset_y;

		map_offset(&offset_x, &offset_y);
		json_key(out, "position");
		json_array_begin(out);
		json_write_int(out, place[0] + offset_x);
		json_write_int(out, place[1] + offset_y);
		json_array_end(out);
	}
	json_key(out, "text");
	json_array_begin(out);
	if (GAME_I16(TALK_TEXT_1))
		write_talk_text(out, GAME_I16(TALK_TEXT_1), 0);
	if (GAME_I16(TALK_TEXT_2))
		write_talk_text(out, GAME_I16(TALK_TEXT_2), 1);
	json_array_end(out);
	/* After the identification service is chosen, the identify tool works until the conversation ends. */
	if (GAME_I16(INVENTORY_PAGE) == INVENTORY_PAGE_IDENTIFY) {
		json_key(out, "identify_fee");
		json_write_int(out, GAME_I16(IDENTIFY_FEE));
	}
	json_key(out, "options");
	json_array_begin(out);
	for (i = 0; i < TALK_OPTION_COUNT; i++) {
		char text[GAME_TEXT_SIZE(TALK_OPTION_TEXT_SIZE)];

		if (!talk_option(i, text, sizeof(text)))
			continue;
		json_object_begin(out);
		json_key(out, "option");
		json_write_int(out, i + 1);
		json_key(out, "text");
		json_write_string(out, text);
		if (GAME_I16(TALK_OPTION_NODES + 2 * i) == -1) {
			json_key(out, "ends");
			json_write_bool(out, 1);
		}
		json_object_end(out);
	}
	json_array_end(out);
	json_object_end(out);
}

int targeting(void)
{
	int screen = GAME_I16(SCREEN);

	return screen == SCREEN_LOOK || screen == SCREEN_TALK_TARGET || screen == SCREEN_SPELL_TARGET ||
		screen == SCREEN_FIRE_TARGET || screen == 10;
}

/* The entry of the target table at a position, or -1. */
int target_index(int x, int y)
{
	int i;

	for (i = 0; i < TARGET_COUNT; i++)
		if (GAME_BYTE(TARGETS + 2 * i) == x && GAME_BYTE(TARGETS + 2 * i + 1) == y)
			return i;
	return -1;
}

int target_letter(int x, int y)
{
	int i = target_index(x, y);

	return i >= 0 && i < TARGET_LETTERS ? 'a' + i : 0;
}

/* The town creature at a position, or -1. */
int creature_at(int x, int y)
{
	int i;

	for (i = FIRST_TOWN_CREATURE; i < CREATURE_COUNT; i++) {
		const uint8_t *record = creature(i);

		if (GAME_I16((uintptr_t)record + CREATURE_STATUS) == 1 && record[CREATURE_POSITION] == x &&
			record[CREATURE_POSITION + 1] == y)
			return i;
	}
	return -1;
}

void write_targets(struct json_writer *out)
{
	int i, offset_x, offset_y;

	map_offset(&offset_x, &offset_y);
	json_array_begin(out);
	for (i = 0; i < TARGET_COUNT; i++) {
		int x = GAME_BYTE(TARGETS + 2 * i), y = GAME_BYTE(TARGETS + 2 * i + 1);
		char key[2] = {(char)('a' + i), '\0'};
		int index;

		if (x == 0xFF)
			continue;
		json_object_begin(out);
		if (i < TARGET_LETTERS) {
			json_key(out, "key");
			json_write_string(out, key);
		}
		json_key(out, "position");
		json_array_begin(out);
		json_write_int(out, x + offset_x);
		json_write_int(out, y + offset_y);
		json_array_end(out);
		if (GAME_I16(MODE) != MODE_OUTDOORS && (index = creature_at(x, y)) >= 0) {
			json_key(out, "creature");
			json_write_int(out, index);
			json_key(out, "name");
			write_game_text(out, (const char *)creature(index) + CREATURE_NAME, CREATURE_NAME_SIZE);
		}
		json_object_end(out);
	}
	json_array_end(out);
}

int get_items_entry(int entry)
{
	int index;

	if (entry < 0 || entry >= GROUND_ITEM_COUNT)
		return -1;
	index = GAME_I16(GET_ITEMS_LIST + 2 * entry);
	if (index < 0 || index >= GROUND_ITEM_COUNT || GAME_I16(GROUND_ITEMS + index * ITEM_SIZE) <= 0)
		return -1;
	return index;
}

void write_get_items(struct json_writer *out)
{
	int entry, first = GET_ITEMS_SCROLL_STEP * GAME_I16(GET_ITEMS_SCROLL);

	json_array_begin(out);
	for (entry = 0; entry < GROUND_ITEM_COUNT; entry++) {
		int index = get_items_entry(entry);
		struct game_item item;
		char key[2] = {(char)('a' + entry - first), '\0'};

		if (index < 0)
			continue;
		item = load_item((const void *)(uintptr_t)(GROUND_ITEMS + index * ITEM_SIZE));
		json_object_begin(out);
		/* Only the items on the window's current page have a key. */
		if (entry >= first && entry < first + GET_ITEMS_CELLS) {
			json_key(out, "key");
			json_write_string(out, key);
		}
		json_key(out, "name");
		write_item_name(out, item.type, item_identified(&item));
		if (item.charges) {
			json_key(out, "charges");
			json_write_int(out, item.charges);
		}
		if (item.flags & ITEM_NOT_YOURS) {
			json_key(out, "not_yours");
			json_write_bool(out, 1);
		}
		json_object_end(out);
	}
	json_array_end(out);
}

void spell_name(int priest, int spell, char *name, int size)
{
	game_string((priest ? PRIEST_SPELL_NAMES : MAGE_SPELL_NAMES) + spell, name, size);
}

/* Haste and Arcane Shield, War Blessing and Radiant Shield. */
int buff_spell(int priest, int spell)
{
	return priest ? spell == 2 || spell == 12 : spell == 4 || spell == 18;
}

/* Whether a party member can cast a spell now: known, enough SP and skill, allowed here. Reads only. */
#define can_cast GAME_FUNCTION(0x47B5E0, uint8_t, int, int, int)

int can_cast_now(int pc, int priest, int spell)
{
	return creature(pc)[(priest ? CREATURE_PRIEST_SPELLS : CREATURE_MAGE_SPELLS) + spell] && can_cast(pc, priest, spell);
}

void write_spell_menu(struct json_writer *out, int pc, int priest)
{
	const uint8_t *levels = creature(pc) + (priest ? CREATURE_PRIEST_SPELLS : CREATURE_MAGE_SPELLS);
	int spell;

	json_array_begin(out);
	for (spell = 0; spell < SPELL_COUNT; spell++) {
		char name[128];

		if (!levels[spell] || !can_cast(pc, priest, spell))
			continue;
		spell_name(priest, spell, name, sizeof(name));
		json_object_begin(out);
		json_key(out, "spell");
		json_write_string(out, name);
		json_key(out, "level");
		json_write_int(out, levels[spell]);
		json_key(out, "key");
		name[0] = (char)('a' + spell);
		name[1] = '\0';
		json_write_string(out, name);
		json_object_end(out);
	}
	json_array_end(out);
}

/* The caster's spell power: Intelligence, Mage Spells or Priest Spells, and Magery, with bonuses (0x414480). Reads only. */
#define spell_power GAME_FUNCTION(0x414480, int16_t, int, int)
/* Whether the game picks a party member's targets itself: charmed, or confused on even turns (0x414A80). Reads only. */
#define picks_own_targets GAME_FUNCTION(0x414A80, uint8_t, int)

static int spell_aim(int priest, int spell, int level)
{
	if (!priest && spell == 4 && level == 3)
		return AIM_NONE;
	return GAME_BYTE(SPELL_AIMS + priest * SPELL_AIM_ROW + spell);
}

/*
 * The number of creatures a spell can be aimed at, as the game sets it when
 * targeting starts (0x414530). Spells without a rule of their own reach one.
 */
static int spell_targets(int pc, int priest, int spell, int level)
{
	int power = spell_power(pc, priest), count;

	switch (priest * 100 + spell) {
	case 5:
		count = power / 10 + 1 + level;
		break;
	case 6:
	case 10:
	case 16:
	case 113:
		count = power / 8 + level;
		break;
	case 19:
		count = power / 12 + level;
		break;
	case 104:
		count = level > 1 ? power / 4 + 1 : 1;
		break;
	case 105:
		count = level > 1 ? 3 : 1;
		break;
	case 114:
		count = power / 12 + 1;
		break;
	case 115:
		count = level;
		break;
	case 117:
		count = power / 12 + 2;
		break;
	default:
		count = 1;
		break;
	}
	return count < 1 ? 1 : count > 8 ? 8 : count;
}

/* Whether a present party member carries an item with the ability, as the game looks for one (0x4435A0). */
static int party_has_item_ability(int ability)
{
	int pc, slot;

	for (pc = 0; pc < FIRST_TOWN_CREATURE; pc++) {
		if (!creature_present(pc))
			continue;
		for (slot = 0; slot < CREATURE_ITEM_COUNT; slot++) {
			int16_t type = GAME_I16((uintptr_t)item_slot(pc, slot));

			if (type > 0 && GAME_I16((uintptr_t)item_type(type) + ITEM_TYPE_ABILITY) == ability)
				return 1;
		}
	}
	return 0;
}

/*
 * Whether Return Life has someone to raise: it takes a party member who is
 * dead, dust or stone (0x4938BB), and raises the dead from level 2 on and
 * dust from level 3 on (0x41406F).
 */
static int return_life_target(int level)
{
	int pc;

	for (pc = 0; pc < PARTY_SIZE; pc++) {
		int status = GAME_I16((uintptr_t)creature(pc) + CREATURE_STATUS);

		if (status == STATUS_STONE || (status == STATUS_DEAD && level >= 2) || (status == STATUS_DUST && level >= 3))
			return 1;
	}
	return 0;
}

/*
 * The checks the game makes once a spell is chosen, after can_cast: mage
 * spells 11 and 12 need a soul crystal (0x4927B0); no spell works in an
 * antimagic field, and encumbering armour stops mage spells from 6 on
 * (0x482330). Return Life needs Balm of Life with someone in the party, and
 * someone to raise (0x4140E2).
 */
static int spell_blocked(int pc, int priest, int spell)
{
	const uint8_t *record = creature(pc);
	int slot;

	if (!priest && (spell == 11 || spell == 12) && !GAME_BYTE(SOUL_CRYSTAL))
		return 1;
	if (priest && spell == RETURN_LIFE && (!party_has_item_ability(ITEM_ABILITY_BALM_OF_LIFE) ||
		!return_life_target(record[CREATURE_PRIEST_SPELLS + spell])))
		return 1;
	if (!is_outdoors() && (GAME_BYTE(TOWN_FIELDS + record[CREATURE_POSITION] * TOWN_SIZE +
		record[CREATURE_POSITION + 1]) & FIELD_ANTIMAGIC))
		return 1;
	if (priest || spell < 6 || record[CREATURE_ARMOR_CASTER] || picks_own_targets(pc))
		return 0;
	for (slot = 0; slot < FIRST_PACK_SLOT; slot++) {
		int16_t type = GAME_I16((uintptr_t)record + CREATURE_ITEMS + slot * CREATURE_ITEM_SIZE);

		if (type > 0 && GAME_I16((uintptr_t)item_type(type) + ITEM_TYPE_ENCUMBRANCE) > 0)
			return 1;
	}
	return 0;
}

void write_spell_list(struct json_writer *out, int pc, int priest, int uncastable)
{
	const uint8_t *levels = creature(pc) + (priest ? CREATURE_PRIEST_SPELLS : CREATURE_MAGE_SPELLS);
	int spell;

	json_array_begin(out);
	for (spell = 0; spell < SPELL_COUNT; spell++) {
		char text[512];
		int length, level = levels[spell], castable, aim;

		castable = level && can_cast(pc, priest, spell) && !spell_blocked(pc, priest, spell);
		if (!castable && !uncastable)
			continue;
		aim = spell_aim(priest, spell, level);
		json_object_begin(out);
		json_key(out, "spell");
		spell_name(priest, spell, text, sizeof(text));
		json_write_string(out, text);
		json_key(out, "level");
		json_write_int(out, level);
		json_key(out, "can_cast");
		json_write_bool(out, castable);
		json_key(out, "cost");
		json_write_int(out, GAME_BYTE((priest ? PRIEST_SPELL_COSTS : MAGE_SPELL_COSTS) + spell));
		if (aim != AIM_NONE) {
			json_key(out, "aim");
			json_write_string(out, aim == AIM_CREATURES ? "creatures" : aim == AIM_DEAD_PARTY_MEMBER ?
				"dead_party_member" : "party_member");
		}
		/* The number depends on the level the caster knows the spell at. */
		if (level && aim != AIM_NONE) {
			json_key(out, "targets");
			json_write_int(out, aim == AIM_CREATURES ? spell_targets(pc, priest, spell, level) : 1);
		}
		json_key(out, "min_skill");
		json_write_int(out, GAME_BYTE((priest ? PRIEST_SPELL_SKILLS : MAGE_SPELL_SKILLS) + spell));
		json_key(out, "when");
		game_string(SPELL_PLACES + GAME_BYTE((priest ? PRIEST_SPELL_PLACES : MAGE_SPELL_PLACES) + spell), text,
			sizeof(text));
		json_write_string(out, text);
		json_key(out, "description");
		length = game_string((priest ? PRIEST_SPELL_DESCRIPTIONS : MAGE_SPELL_DESCRIPTIONS) + spell, text, sizeof(text));
		plain_text(text);
		while (length > 0 && (text[length - 1] == '\n' || text[length - 1] == ' '))
			text[--length] = '\0';
		json_write_string(out, text);
		json_object_end(out);
	}
	json_array_end(out);
}

/*
 * The abilities list (u): 18 entries, entry i under the letter 'a' + i, named
 * by string 5101 + i. 0 makes a potion, 1 uses first aid, 3 deletes the
 * character, 4 to 15 are special abilities, 16 and 17 change the name and the
 * graphic.
 */
#define ABILITY_COUNT 18
#define ABILITY_NAMES 5101
/* Whether an entry is offered to a party member; it also records abilities that traits give, as the game's list does. */
#define ability_available GAME_FUNCTION(0x47DA60, uint8_t, int, int)

/*
 * The potion recipes (Make a Potion): 17, named by string 7501 + r with the
 * effect at 7518 + r. A shop's entry 500 + r sells recipe r under the same name
 * (0x469070 reads string list 25, item r + 1, which 0x4A5F60 makes string
 * 25 * 300 + r + 1).
 */
#define RECIPE_COUNT 17
#define RECIPE_NAMES 7501
#define RECIPE_EFFECTS 7518
/* u8 per recipe: the party knows it. i16 per recipe: the Potion Making level it needs. */
#define KNOWN_RECIPES 0xC64836u
#define RECIPE_SKILL 0x4C86C4u
#define SKILL_POTION_MAKING 14
/*
 * What making a potion (0x47B7D0) reads: 5 tables of i16 per recipe, the first
 * 4 with an ingredient's ability, or 0, and the last with the type of the item
 * made. An ingredient's ability is the number of its item type too: 214
 * Healing Herbs to 219 Mandrake.
 */
#define RECIPE_TABLES 0x4C3F5Cu
#define RECIPE_TABLE_SIZE 0x24
#define RECIPE_INGREDIENTS 4

/* Go Berzerk ("Awaken your natural rage") and Divine Aid ("Become a mighty warrior"). */
int buff_ability(int ability)
{
	return ability == 8 || ability == 9;
}

void ability_name(int ability, char *name, int size)
{
	game_string(ABILITY_NAMES + ability, name, size);
}

void write_abilities(struct json_writer *out, int pc)
{
	int i;

	json_array_begin(out);
	for (i = 0; i < ABILITY_COUNT; i++) {
		char name[128], key[2] = {(char)('a' + i), '\0'};

		if (!ability_available(pc, i) || !game_string(ABILITY_NAMES + i, name, sizeof(name)))
			continue;
		json_object_begin(out);
		json_key(out, "key");
		json_write_string(out, key);
		json_key(out, "name");
		json_write_string(out, name);
		json_object_end(out);
	}
	json_array_end(out);
}

int recipe_name(int recipe, char *name, int size)
{
	if (recipe < 0 || recipe >= RECIPE_COUNT) {
		name[0] = '\0';
		return 0;
	}
	return game_string(RECIPE_NAMES + recipe, name, size);
}

void write_recipes(struct json_writer *out, int pc)
{
	int skill = skill_level(pc, SKILL_POTION_MAKING), r;

	json_array_begin(out);
	for (r = 0; r < RECIPE_COUNT; r++) {
		char text[128], key[2] = {(char)('a' + r), '\0'};

		if (GAME_BYTE(KNOWN_RECIPES + r) != 1 || skill < GAME_I16(RECIPE_SKILL + 2 * r))
			continue;
		json_object_begin(out);
		json_key(out, "key");
		json_write_string(out, key);
		json_key(out, "name");
		game_string(RECIPE_NAMES + r, text, sizeof(text));
		json_write_string(out, text);
		json_key(out, "effect");
		game_string(RECIPE_EFFECTS + r, text, sizeof(text));
		json_write_string(out, text);
		json_object_end(out);
	}
	json_array_end(out);
}

static int recipe_table(int table, int recipe)
{
	return GAME_I16(RECIPE_TABLES + (uint32_t)table * RECIPE_TABLE_SIZE + 2 * (uint32_t)recipe);
}

static void type_name(int type, char *name, size_t size)
{
	text_from_game(item_type(type) + ITEM_TYPE_NAME, ITEM_TYPE_NAME_SIZE, name, size);
}

/* How many of an ingredient the living party members have, in the slots where the game looks for it (0x4435A0). */
static int ingredient_count(int ability)
{
	int pc, slot, count = 0;

	for (pc = 0; pc < FIRST_TOWN_CREATURE; pc++) {
		if (creature_present(pc) != 1)
			continue;
		for (slot = 0; slot < CREATURE_ITEM_COUNT; slot++) {
			struct game_item item = load_item(item_slot(pc, slot));
			int16_t found;

			if (item.type <= 0)
				continue;
			memcpy(&found, item_type(item.type) + ITEM_TYPE_ABILITY, sizeof(found));
			if (found == ability)
				count += item.charges > 1 ? item.charges : 1;
		}
	}
	return count;
}

/* The chance to make a recipe's potion: 50 percent, and 8 more for each level of skill above the one it needs. */
int recipe_chance(int pc, int recipe)
{
	int chance = 50 + 8 * (skill_level(pc, SKILL_POTION_MAKING) - GAME_I16(RECIPE_SKILL + 2 * recipe));

	return chance > 100 ? 100 : chance;
}

int best_potion_maker(void)
{
	int pc, best = -1;

	for (pc = 0; pc < PARTY_SIZE; pc++) {
		if (creature_present(pc) == 1 &&
			(best < 0 || skill_level(pc, SKILL_POTION_MAKING) > skill_level(best, SKILL_POTION_MAKING)))
			best = pc;
	}
	return best;
}

int recipe_number(const char *name)
{
	int r;

	for (r = 0; r < RECIPE_COUNT; r++) {
		char recipe[128], item[128];

		recipe_name(r, recipe, sizeof(recipe));
		type_name(recipe_table(RECIPE_INGREDIENTS, r), item, sizeof(item));
		if (_stricmp(recipe, name) == 0 || _stricmp(item, name) == 0)
			return r;
	}
	return -1;
}

int recipe_refused(int pc, int recipe, char *reason, size_t size)
{
	int skill = skill_level(pc, SKILL_POTION_MAKING), needed = GAME_I16(RECIPE_SKILL + 2 * recipe), i;
	char potion[128], name[128];

	recipe_name(recipe, potion, sizeof(potion));
	creature_name(pc, name, sizeof(name));
	if (GAME_BYTE(KNOWN_RECIPES + recipe) != 1) {
		snprintf(reason, size, "the party doesn't know the recipe for %s", potion);
		return 1;
	}
	if (skill < needed) {
		snprintf(reason, size, "%s needs Potion Making %d, and %s has %d", potion, needed, name, skill);
		return 1;
	}
	for (i = 0; i < RECIPE_INGREDIENTS; i++) {
		int ability = recipe_table(i, recipe);
		char ingredient[128];

		if (ability <= 0 || ingredient_count(ability))
			continue;
		type_name(ability, ingredient, sizeof(ingredient));
		snprintf(reason, size, "%s needs %s, and the party has none", potion, ingredient);
		return 1;
	}
	/* The game asks for a free slot even when the potion would join a stack. */
	if (free_pack_slot(pc) < 0) {
		snprintf(reason, size, "%s has no free pack slot for the potion", name);
		return 1;
	}
	return 0;
}

void write_potions(struct json_writer *out, int pc, int unknown)
{
	int skill = skill_level(pc, SKILL_POTION_MAKING), r, i;

	json_array_begin(out);
	for (r = 0; r < RECIPE_COUNT; r++) {
		int known = GAME_BYTE(KNOWN_RECIPES + r) == 1, needed = GAME_I16(RECIPE_SKILL + 2 * r), can_make = -1;
		char potion[128], text[128];

		if (!known && !unknown)
			continue;
		json_object_begin(out);
		json_key(out, "potion");
		recipe_name(r, potion, sizeof(potion));
		json_write_string(out, potion);
		type_name(recipe_table(RECIPE_INGREDIENTS, r), text, sizeof(text));
		if (_stricmp(potion, text) != 0) {
			json_key(out, "item");
			json_write_string(out, text);
		}
		json_key(out, "description");
		game_string(RECIPE_EFFECTS + r, text, sizeof(text));
		json_write_string(out, text);
		if (!known) {
			json_key(out, "known");
			json_write_bool(out, 0);
		}
		json_key(out, "min_skill");
		json_write_int(out, needed);
		if (skill >= needed) {
			json_key(out, "chance");
			json_write_int(out, recipe_chance(pc, r));
		}
		json_key(out, "ingredients");
		json_array_begin(out);
		for (i = 0; i < RECIPE_INGREDIENTS; i++) {
			int ability = recipe_table(i, r), have;

			if (ability <= 0)
				continue;
			have = ingredient_count(ability);
			if (can_make < 0 || have < can_make)
				can_make = have;
			json_object_begin(out);
			json_key(out, "name");
			type_name(ability, text, sizeof(text));
			json_write_string(out, text);
			json_key(out, "have");
			json_write_int(out, have);
			json_object_end(out);
		}
		json_array_end(out);
		json_key(out, "can_make");
		json_write_int(out, known && skill >= needed ? can_make : 0);
		json_object_end(out);
	}
	json_array_end(out);
}

int spell_number(int priest, const char *name)
{
	int spell;

	for (spell = 0; spell < 20; spell++) {
		char text[128];

		spell_name(priest, spell, text, sizeof(text));
		if (_stricmp(text, name) == 0)
			return spell;
	}
	return -1;
}
