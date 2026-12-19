/*
 * The agent's backend for Avernum 3: its hooks and its input.
 *
 * The backend replaces the game's import of GetMessageA. The game calls
 * GetMessageA in its main loop and in its modal dialog loop, so the hook runs
 * on the game's thread each time the game waits for input. When the game's
 * message queue is empty there, the game has finished with everything it was
 * given, and its state is consistent. That is where the core gets its turns
 * and where the backend gives the game queued input, one message at a time.
 *
 * The game's own windowing replacement, ddraw.dll, may be loaded as well. It
 * replaces other imports; the agent calls through whatever is in the import
 * table, so the two work together.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "avernum3.h"
#include <commdlg.h>
#include "game.h"
#include "hook.h"

#define MAX_INPUT 128

static DWORD game_thread;
static UINT wake_message;

typedef BOOL (WINAPI *get_message_function)(MSG *, HWND, UINT, UINT);
typedef BOOL (WINAPI *get_cursor_pos_function)(POINT *);
typedef BOOL (WINAPI *screen_to_client_function)(HWND, POINT *);
typedef BOOL (WINAPI *file_dialog_function)(OPENFILENAMEA *);

/* What the import table held before the backend's hooks. */
static get_message_function real_get_message;
static get_cursor_pos_function real_get_cursor_pos;
static file_dialog_function real_get_open_file_name;
static file_dialog_function real_get_save_file_name;

static void restore_hooks(void);

/* How many calls of the GetMessageA hook are running; a dialog opened from the hook enters it again. */
static volatile LONG hook_depth;

static struct input {
	HWND window;
	/* 0 for a call of function. */
	UINT message;
	WPARAM wparam;
	/* Game coordinates for mouse messages, filled in on delivery. */
	int x, y;
	int modifiers;
	void (*function)(void *);
	void *argument;
} inputs[MAX_INPUT];
static int input_first, input_count;

/* The keyboard state to restore after a key with modifiers. */
static BYTE saved_keyboard[256];
static int keyboard_changed;

/* While set, the game's GetCursorPos returns cursor_position. */
static int cursor_override;
static POINT cursor_position;

/*
 * The conversation's two texts as the game last drew them. The game builds some
 * answers in code (gold handed out, refusals) in stack buffers that it draws and
 * then discards, so the agent copies them on their way to the drawing function,
 * as they go through the wrapper (0x464E30, (first, second, options, ...)) that
 * passes them on and that the dialogue node handler calls.
 */
#define TALK_TEXT_SIZE 256

/* As UTF-8. */
static char talk_drawn[2][GAME_TEXT_SIZE(TALK_TEXT_SIZE)];
static int talk_drawn_any;

static int __cdecl talk_draw_entered(struct hook *hook, uint32_t *stack)
{
	if (GetCurrentThreadId() != game_thread)
		return 0;
	text_from_game((const char *)(uintptr_t)stack[1], TALK_TEXT_SIZE, talk_drawn[0], sizeof(talk_drawn[0]));
	text_from_game((const char *)(uintptr_t)stack[2], TALK_TEXT_SIZE, talk_drawn[1], sizeof(talk_drawn[1]));
	talk_drawn_any = 1;
	return 0;
}

static struct hook talk_draw_hook = {
	.function = 0x464E30u, .start = {0x55, 0x89, 0xE5, 0x8B, 0x45, 0x18}, .length = 6, .enter = talk_draw_entered,
};

/* What the game drew as text 1 or 2 of the conversation, which may be empty; NULL if it hasn't drawn one since the agent was loaded. */
const char *talk_drawn_text(int second)
{
	return talk_drawn_any ? talk_drawn[second ? 1 : 0] : NULL;
}

/*
 * Calls in the game redirected to the agent, so that watch learns which
 * dialog button or conversation option was picked, by the player or by
 * choose. Each wrapper calls the game's own function, which does everything
 * it did before, and tells events.c what was picked.
 *
 * The dialog engine's input handler (0x498F10) finds the item a key, a
 * character or a click hits with 0x421390, 0x421530 and 0x4212A0, which
 * return the dialog's template, or -1 for none, and write the item's number
 * in the dialog through their last argument. The conversation's option clicks
 * (0x491869, from the click handler) and option keys (0x495F97 and 0x495FD7,
 * from the key handler, which turns a key into a point in its option) all go
 * through 0x41DAD0(x, y, ...), which tests the point against each option's
 * rectangle.
 */
#define dialog_key_item GAME_FUNCTION(0x421390, int, int, int, int, int16_t *)
#define dialog_char_item GAME_FUNCTION(0x421530, int, int, int, int, int16_t *)
#define dialog_click_item GAME_FUNCTION(0x4212A0, int, int, int, int, int, int, int16_t *)
#define talk_click GAME_FUNCTION(0x41DAD0, int, int, int, int, int)

/*
 * A wrapper on the stack keeps the agent loaded, as a call of the GetMessageA
 * hook does, since the game may open a dialog inside the call it wraps, and
 * an unload asked for meanwhile finishes when the last of them returns.
 */
static void enter_wrapper(void)
{
	InterlockedIncrement(&hook_depth);
}

static void leave_wrapper(void)
{
	if (InterlockedDecrement(&hook_depth) == 0 && agent_unloading())
		agent_released();
}

static int __cdecl hooked_dialog_key_item(int window, int key, int c, int16_t *item)
{
	int dialog;

	enter_wrapper();
	dialog = dialog_key_item(window, key, c, item);
	if ((int16_t)dialog >= 0)
		note_dialog_choice(*item);
	leave_wrapper();
	return dialog;
}

static int __cdecl hooked_dialog_char_item(int window, int character, int c, int16_t *item)
{
	int dialog;

	enter_wrapper();
	dialog = dialog_char_item(window, character, c, item);
	if ((int16_t)dialog >= 0)
		note_dialog_choice(*item);
	leave_wrapper();
	return dialog;
}

static int __cdecl hooked_dialog_click_item(int window, int x, int y, int flags, int e, int16_t *item)
{
	int dialog;

	enter_wrapper();
	dialog = dialog_click_item(window, x, y, flags, e, item);
	if ((int16_t)dialog >= 0)
		note_dialog_choice(*item);
	leave_wrapper();
	return dialog;
}

static int __cdecl hooked_talk_click(int x, int y, int c, int d)
{
	int option = GAME_I16(SCREEN) == SCREEN_TALK ? talk_option_at(x, y) : -1, result;
	char text[GAME_TEXT_SIZE(TALK_OPTION_TEXT_SIZE)];

	enter_wrapper();
	/* Read before the call, which replaces the options with the next node's. */
	if (option >= 0 && !talk_option(option, text, sizeof(text)))
		option = -1;
	/* Told before the call, which may open a dialog whose own events come after the choice that led to it. */
	if (option >= 0)
		note_talk_choice(option + 1, text);
	result = talk_click(x, y, c, d);
	leave_wrapper();
	return result;
}

static struct call_patch {
	uintptr_t site, target;
	void *wrapper;
	int patched;
} call_patches[] = {
	{0x499689u, 0x421390u, (void *)hooked_dialog_key_item, 0},
	{0x4996A7u, 0x421530u, (void *)hooked_dialog_char_item, 0},
	{0x4996D9u, 0x4212A0u, (void *)hooked_dialog_click_item, 0},
	{0x499712u, 0x4212A0u, (void *)hooked_dialog_click_item, 0},
	{0x491869u, 0x41DAD0u, (void *)hooked_talk_click, 0},
	{0x495F97u, 0x41DAD0u, (void *)hooked_talk_click, 0},
	{0x495FD7u, 0x41DAD0u, (void *)hooked_talk_click, 0},
};
static int calls_patched;

/* The offset a CALL at site takes to reach target. */
static int32_t call_offset(uintptr_t site, uintptr_t target)
{
	return (int32_t)(target - (site + 5));
}

/* Runs on the game thread; a site whose code isn't a CALL of the expected function is left alone. */
static void patch_calls(void)
{
	size_t i;

	for (i = 0; i < sizeof(call_patches) / sizeof(call_patches[0]); i++) {
		struct call_patch *patch = &call_patches[i];
		BYTE *code = (BYTE *)patch->site;
		int32_t offset;

		memcpy(&offset, code + 1, sizeof(offset));
		if (code[0] != 0xE8 || offset != call_offset(patch->site, patch->target))
			continue;
		offset = call_offset(patch->site, (uintptr_t)patch->wrapper);
		write_code(code + 1, &offset, sizeof(offset));
		patch->patched = 1;
	}
	calls_patched = 1;
}

static void unpatch_calls(void)
{
	size_t i;

	for (i = 0; i < sizeof(call_patches) / sizeof(call_patches[0]); i++) {
		struct call_patch *patch = &call_patches[i];

		if (patch->patched) {
			int32_t offset = call_offset(patch->site, patch->target);

			write_code((BYTE *)patch->site + 1, &offset, sizeof(offset));
			patch->patched = 0;
		}
	}
	calls_patched = 0;
}

/*
 * Hooks (hook.h) for the transcript (combat.c): on the game's two functions
 * that write a message log line, which the transcript hears of as they start,
 * and on the functions that change creatures, which it also hears of as they
 * return. Each call hooked around keeps the agent loaded until it returns.
 */
static int __cdecl function_entered(struct hook *hook, uint32_t *stack);
static void __cdecl function_returned(struct hook *hook, int returned, uint32_t result);

/* The first instructions of most of the functions: push ebp; mov ebp, esp; push ebx; push esi; push edi. */
#define SAVES_REGISTERS .start = {0x55, 0x89, 0xE5, 0x53, 0x56, 0x57}, .length = 6
#define AROUND(address, kind) \
	{.function = address, SAVES_REGISTERS, .enter = function_entered, .exit = function_returned, .data = kind}

static struct hook function_hooks[] = {
	/* Write a log line: (text) and (text, flag). */
	{.function = 0x4A57D0u, .start = {0x55, 0x89, 0xE5, 0x56, 0x57}, .length = 5, .enter = function_entered, .data = HOOK_LOG},
	{.function = 0x4A58A0u, .start = {0x55, 0x89, 0xE5, 0x80, 0x3D, 0x44, 0xC7, 0x4C, 0x00, 0x00}, .length = 10,
		.enter = function_entered, .data = HOOK_LOG_FLAGGED},
	/* Damage a creature: (creature, amount, type, ...). Kill one: (creature, kind, ...). */
	AROUND(0x47BF60u, HOOK_DAMAGE),
	AROUND(0x47CBC0u, HOOK_KILL),
	/* Heal a creature, and put effects on it: bless and curse, sleep, paralysis and the like. */
	AROUND(0x479AC0u, HOOK_HEAL),
	AROUND(0x479CA0u, HOOK_EFFECT),
	AROUND(0x479DB0u, HOOK_EFFECT),
	AROUND(0x479EC0u, HOOK_EFFECT),
	AROUND(0x47A050u, HOOK_EFFECT),
	AROUND(0x47A1F0u, HOOK_EFFECT),
	AROUND(0x47A330u, HOOK_EFFECT),
	AROUND(0x47A420u, HOOK_EFFECT),
	AROUND(0x47A530u, HOOK_EFFECT),
	AROUND(0x47A640u, HOOK_EFFECT),
	AROUND(0x47A8E0u, HOOK_EFFECT),
	AROUND(0x47AC90u, HOOK_EFFECT),
	AROUND(0x47BD60u, HOOK_EFFECT),
	/* Attack in melee and with a missile: (attacker, target). */
	AROUND(0x40A770u, HOOK_MELEE),
	AROUND(0x40B970u, HOOK_MISSILE),
	/* Cast a spell or use an item's spell, a monster's special ability, and a monster's turn. */
	AROUND(0x411240u, HOOK_SPELL),
	AROUND(0x40FF10u, HOOK_SPECIAL),
	AROUND(0x40C700u, HOOK_MONSTER_TURN),
	/* A creature's upkeep as its turn starts: (creature). The start of a round. */
	AROUND(0x40DEE0u, HOOK_UPKEEP),
	AROUND(0x40DD70u, HOOK_ROUND),
	/* A monster's step: (creature, position, dx, dy). The party's move. Summoning a creature. */
	{.function = 0x46D840u, .start = {0x55, 0x89, 0xE5, 0x53, 0x56}, .length = 5, .enter = function_entered,
		.exit = function_returned, .data = HOOK_STEP},
	AROUND(0x47F440u, HOOK_PARTY_MOVE),
	{.function = 0x45F410u, .start = {0x55, 0x89, 0xE5, 0x53, 0x56}, .length = 5, .enter = function_entered,
		.exit = function_returned, .data = HOOK_SUMMON},
	/* Open the get items window, from Look or the g key, with the items at or around a place: (member, at, place). */
	AROUND(0x444FE0u, HOOK_GET_ITEMS),
	/* Describe a tile in the log, for Look: (place). */
	AROUND(0x4A4DF0u, HOOK_LOOK),
	/*
	 * The routines that move the party's items, for the inventory event: put
	 * one on the cursor, (member, slot, source, whole stack); give one, (from,
	 * to, item); equip one, (member, item, print); drop one, (member, item,
	 * place); let go of the cursor's item, (back to where it came from); and
	 * use up a charge, (member, slot).
	 */
	AROUND(0x447210u, HOOK_PICK_UP),
	AROUND(0x444AC0u, HOOK_GIVE),
	AROUND(0x443EC0u, HOOK_EQUIP),
	AROUND(0x444490u, HOOK_DROP),
	{.function = 0x447060u, .start = {0x55, 0x89, 0xE5, 0x53, 0x83, 0xCA, 0xFF}, .length = 7, .enter = function_entered,
		.exit = function_returned, .data = HOOK_RELEASE},
	{.function = 0x443E10u, SAVES_REGISTERS, .enter = function_entered, .data = HOOK_USE_CHARGE},
	/* Close the character screen, for the training event: (cancel), 0 for Done, 1 for Cancel. */
	{.function = 0x416240u, .start = {0x55, 0x89, 0xE5, 0x53, 0x56}, .length = 5, .enter = function_entered,
		.data = HOOK_CLOSE_CHARACTER_SCREEN},
	/*
	 * For the identified event: pay gold, (amount, print), returning 1 when
	 * the party had it; and mark an item identified, (item, on), which has no
	 * frame and reads its arguments off the stack.
	 */
	{.function = 0x443AB0u, .start = {0x55, 0x89, 0xE5, 0x8B, 0x4D, 0x08}, .length = 6, .enter = function_entered,
		.exit = function_returned, .data = HOOK_PAY_GOLD},
	{.function = 0x4422C0u, .start = {0x8B, 0x4C, 0x24, 0x04, 0x80, 0x7C, 0x24, 0x08, 0x01}, .length = 9,
		.enter = function_entered, .data = HOOK_SET_IDENTIFIED},
};
#define FUNCTION_HOOK_COUNT (sizeof(function_hooks) / sizeof(function_hooks[0]))
static int functions_patched;

static int __cdecl function_entered(struct hook *hook, uint32_t *stack)
{
	if (GetCurrentThreadId() != game_thread)
		return 0;
	if (hook->data >= FIRST_EVENT_HOOK)
		event_call_entered(hook->data, stack);
	else
		transcript_enter(hook->data, stack);
	if (!hook->exit)
		return 0;
	enter_wrapper();
	return 1;
}

/* A call that a jump left, which the game would only do to leave it, ends as the call it was inside returns. */
static void __cdecl function_returned(struct hook *hook, int returned, uint32_t result)
{
	if (hook->data >= FIRST_EVENT_HOOK)
		event_call_returned(hook->data, returned, result);
	else
		transcript_exit(returned ? hook->data : -1);
	leave_wrapper();
}

/* Runs on the game thread; a function whose first bytes are neither the expected ones nor another hook's jump is left alone. */
static void patch_functions(void)
{
	size_t i;
	int logs = 0;

	functions_patched = 1;
	hook_install(&talk_draw_hook);
	for (i = 0; i < FUNCTION_HOOK_COUNT; i++) {
		struct hook *hook = &function_hooks[i];

		if (hook_install(hook) && (hook->data == HOOK_LOG || hook->data == HOOK_LOG_FLAGGED))
			logs++;
	}
	transcript_hooked(logs == 2);
}

static void unpatch_functions(void)
{
	size_t i;

	for (i = 0; i < FUNCTION_HOOK_COUNT; i++)
		hook_remove(&function_hooks[i]);
	hook_remove(&talk_draw_hook);
	functions_patched = 0;
	transcript_hooked(0);
}

HWND main_window(void)
{
	return (HWND)(uintptr_t)GAME_U32(MAIN_WINDOW);
}

/* Checks that this is the executable the addresses in game.h belong to, and that the game is far enough along. */
static const char *check(void)
{
	static const BYTE main_loop_call[] = {0xFF, 0x15, 0x50, 0xE4, 0xBE, 0x00};
	BYTE *base = (BYTE *)GetModuleHandleW(NULL);
	IMAGE_NT_HEADERS *headers = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);

	if ((uintptr_t)base != 0x400000 || headers->OptionalHeader.SizeOfImage != 0x89C000)
		return "this is not the Avernum 3 executable the agent was written for";
	if (memcmp((void *)MAIN_LOOP_CALL, main_loop_call, sizeof(main_loop_call)) != 0)
		return "the game's main loop is not where the agent expects it";
	if (import_slot("USER32.dll", "GetMessageA") != (void **)IAT_GET_MESSAGE_A)
		return "the game's import table is not where the agent expects it";
	if (!main_window())
		return "the game's main window doesn't exist yet";
	return NULL;
}

HWND key_window(void)
{
	int slot = top_dialog();
	HWND dialog = slot >= 0 ? dialog_window(slot) : NULL;

	/* The game disables the window under an open dialog; keys go to the dialog on top. */
	if (!dialog || !IsWindow(dialog))
		return main_window();
	/* A dialog with a text box has the keyboard focus in it; the box turns Enter and Escape into OK and Cancel. */
	return dialog_text_field(slot) ? dialog_text_field(slot) : dialog;
}

static void push_input(HWND window, UINT message, WPARAM wparam, int x, int y, int modifiers)
{
	struct input *input;

	if (input_count >= MAX_INPUT)
		return;
	input = &inputs[(input_first + input_count++) % MAX_INPUT];
	memset(input, 0, sizeof(*input));
	input->window = window;
	input->message = message;
	input->wparam = wparam;
	input->x = x;
	input->y = y;
	input->modifiers = modifiers;
}

void input_call(void (*function)(void *), void *argument)
{
	struct input *input;

	if (input_count >= MAX_INPUT)
		return;
	input = &inputs[(input_first + input_count++) % MAX_INPUT];
	memset(input, 0, sizeof(*input));
	input->function = function;
	input->argument = argument;
}

void input_key(UINT virtual_key, int modifiers)
{
	push_input(NULL, WM_KEYDOWN, virtual_key, 0, 0, modifiers);
	push_input(NULL, WM_KEYUP, virtual_key, 0, 0, modifiers);
}

void input_char(unsigned char character)
{
	push_input(NULL, WM_CHAR, character, 0, 0, 0);
}

void input_click(HWND window, int x, int y, int right)
{
	push_input(window, WM_MOUSEMOVE, 0, x, y, 0);
	push_input(window, right ? WM_RBUTTONDOWN : WM_LBUTTONDOWN, right ? MK_RBUTTON : MK_LBUTTON, x, y, 0);
	push_input(window, right ? WM_RBUTTONUP : WM_LBUTTONUP, 0, x, y, 0);
}

int input_pending(void)
{
	return input_count > 0;
}

static int is_extended_key(UINT key)
{
	switch (key) {
	case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
	case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
	case VK_INSERT: case VK_DELETE:
		return 1;
	default:
		return 0;
	}
}

/*
 * Converts game coordinates in a window's client area to real ones. The game
 * converts mouse positions with ScreenToClient, which ddraw.dll replaces when
 * it scales the game, so this finds the real point that the game's
 * ScreenToClient turns into the game point.
 */
POINT real_point(HWND window, int x, int y)
{
	screen_to_client_function convert = *(screen_to_client_function *)import_slot("USER32.dll", "ScreenToClient");
	RECT client;
	POINT result;
	int axis;

	GetClientRect(window, &client);
	for (axis = 0; axis < 2; axis++) {
		int low = 0, high = axis ? client.bottom : client.right;
		int target = axis ? y : x;

		/* The first real coordinate that maps to the target or past it. */
		while (low < high) {
			int middle = (low + high) / 2;
			POINT point = {axis ? 0 : middle, axis ? middle : 0};

			ClientToScreen(window, &point);
			convert(window, &point);
			if ((axis ? point.y : point.x) < target)
				low = middle + 1;
			else
				high = middle;
		}
		if (axis)
			result.y = low;
		else
			result.x = low;
	}
	return result;
}

POINT game_point(HWND window, POINT real)
{
	screen_to_client_function convert = *(screen_to_client_function *)import_slot("USER32.dll", "ScreenToClient");

	ClientToScreen(window, &real);
	convert(window, &real);
	return real;
}

enum take_result {
	TOOK_NOTHING,
	TOOK_MESSAGE,
	/* A queued call ran; the message is unchanged. */
	TOOK_CALL,
};

/* Gives the game the next queued input message, or makes the next queued call. */
static enum take_result take_input(MSG *message)
{
	struct input *input;
	HWND window;

	if (!input_count)
		return TOOK_NOTHING;
	input = &inputs[input_first];
	input_first = (input_first + 1) % MAX_INPUT;
	input_count--;
	if (input->function) {
		void (*function)(void *) = input->function;

		function(input->argument);
		return TOOK_CALL;
	}

	window = input->window ? input->window : key_window();
	memset(message, 0, sizeof(*message));
	message->hwnd = window;
	message->message = input->message;
	message->wParam = input->wparam;
	message->time = GetTickCount();
	GetCursorPos(&message->pt);

	if (input->message == WM_KEYDOWN || input->message == WM_KEYUP || input->message == WM_CHAR) {
		UINT key = input->message == WM_CHAR ? (UINT)(VkKeyScanW((WCHAR)(BYTE)input->wparam) & 0xFF) : (UINT)input->wparam;
		LPARAM lparam = 1 | (LPARAM)MapVirtualKeyW(key, MAPVK_VK_TO_VSC) << 16;

		if (is_extended_key(key))
			lparam |= 1 << 24;
		if (input->message == WM_KEYUP)
			lparam |= 3u << 30;
		message->lParam = lparam;
		if (input->message == WM_KEYDOWN) {
			GAME_BYTE(KEY_HELD) = 0;
			if (input->modifiers) {
				BYTE state[256];

				GetKeyboardState(saved_keyboard);
				memcpy(state, saved_keyboard, sizeof(state));
				if (input->modifiers & INPUT_CONTROL)
					state[VK_CONTROL] = state[VK_LCONTROL] = 0x80;
				if (input->modifiers & INPUT_SHIFT)
					state[VK_SHIFT] = state[VK_LSHIFT] = 0x80;
				SetKeyboardState(state);
				keyboard_changed = 1;
			}
		}
	} else {
		POINT point = real_point(window, input->x, input->y);

		message->lParam = MAKELPARAM(point.x, point.y);
		message->pt = point;
		ClientToScreen(window, &message->pt);
		cursor_position = message->pt;
		cursor_override = input->message != WM_LBUTTONUP && input->message != WM_RBUTTONUP;
	}
	return TOOK_MESSAGE;
}

/*
 * The game's message loop uses the functions that take the system's code
 * page, which decides how Windows passes it characters, so the backend's calls
 * on the game's message queue use them too.
 */
static int queue_has_messages(void)
{
	MSG message;

	return PeekMessageA(&message, NULL, 0, 0, PM_NOREMOVE | PM_NOYIELD);
}

/* Where the game called GetMessageA from, in the hook call that is running. */
static uintptr_t caller;

int at_main_loop(void)
{
	return caller == MAIN_LOOP_RETURN;
}

static BOOL WINAPI hooked_GetMessageA(MSG *message, HWND window, UINT first, UINT last)
{
	uintptr_t return_address = (uintptr_t)__builtin_return_address(0);
	BOOL result;

	InterlockedIncrement(&hook_depth);
	if (!calls_patched && !agent_unloading())
		patch_calls();
	if (!functions_patched && !agent_unloading())
		patch_functions();
	if (keyboard_changed) {
		SetKeyboardState(saved_keyboard);
		keyboard_changed = 0;
	}
	for (;;) {
		if (agent_unloading()) {
			restore_hooks();
			unpatch_calls();
			unpatch_functions();
			/* WM_NULL does nothing; the game's next call goes straight to GetMessageA. */
			memset(message, 0, sizeof(*message));
			message->message = WM_NULL;
			if (InterlockedDecrement(&hook_depth) == 0)
				agent_released();
			return TRUE;
		}
		/* A call made from this hook may have entered the hook again from a dialog. */
		caller = return_address;
		if (!queue_has_messages()) {
			enum take_result taken;

			record_events();
			if (!input_pending())
				agent_turn();
			taken = take_input(message);
			if (taken == TOOK_CALL)
				continue;
			if (taken == TOOK_MESSAGE) {
				InterlockedDecrement(&hook_depth);
				return TRUE;
			}
		}
		result = real_get_message(message, window, first, last);
		if (result > 0 && !message->hwnd && message->message == wake_message)
			continue;
		InterlockedDecrement(&hook_depth);
		return result;
	}
}

static BOOL WINAPI hooked_GetCursorPos(POINT *point)
{
	if (cursor_override && GetCurrentThreadId() == game_thread) {
		*point = cursor_position;
		return TRUE;
	}
	return real_get_cursor_pos(point);
}

/* In the system's code page, as the game's file dialog functions return it. */
static char file_dialog_answer[MAX_PATH];

void answer_file_dialog(const char *path)
{
	text_to_ansi(path, file_dialog_answer, sizeof(file_dialog_answer));
}

int file_dialog_answer_pending(void)
{
	return file_dialog_answer[0] != '\0';
}

/* Fills in a file dialog's result as if the player had chosen file_dialog_answer. */
static BOOL answer(OPENFILENAMEA *dialog)
{
	const char *name = strrchr(file_dialog_answer, '\\');
	const char *extension;

	name = name ? name + 1 : file_dialog_answer;
	extension = strrchr(name, '.');
	if (strlen(file_dialog_answer) >= dialog->nMaxFile)
		return FALSE;
	strcpy(dialog->lpstrFile, file_dialog_answer);
	if (dialog->lpstrFileTitle && dialog->nMaxFileTitle)
		snprintf(dialog->lpstrFileTitle, dialog->nMaxFileTitle, "%s", name);
	dialog->nFileOffset = (WORD)(name - file_dialog_answer);
	dialog->nFileExtension = (WORD)(extension ? extension + 1 - file_dialog_answer : 0);
	file_dialog_answer[0] = '\0';
	return TRUE;
}

static BOOL WINAPI hooked_GetOpenFileNameA(OPENFILENAMEA *dialog)
{
	return file_dialog_answer[0] ? answer(dialog) : real_get_open_file_name(dialog);
}

static BOOL WINAPI hooked_GetSaveFileNameA(OPENFILENAMEA *dialog)
{
	return file_dialog_answer[0] ? answer(dialog) : real_get_save_file_name(dialog);
}

static struct import_hook {
	const char *library;
	const char *function;
	void *replacement;
	void **previous;
} hooks[] = {
	{"USER32.dll", "GetCursorPos", hooked_GetCursorPos, (void **)&real_get_cursor_pos},
	{"comdlg32.dll", "GetOpenFileNameA", hooked_GetOpenFileNameA, (void **)&real_get_open_file_name},
	{"comdlg32.dll", "GetSaveFileNameA", hooked_GetSaveFileNameA, (void **)&real_get_save_file_name},
	/* Last, so that the other hooks are in place when the game thread first enters this one. */
	{"USER32.dll", "GetMessageA", hooked_GetMessageA, (void **)&real_get_message},
};

static void install_hooks(void)
{
	size_t i;

	for (i = 0; i < sizeof(hooks) / sizeof(hooks[0]); i++)
		*hooks[i].previous = replace_import(hooks[i].library, hooks[i].function, hooks[i].replacement);
}

static void restore_hooks(void)
{
	size_t i;

	for (i = 0; i < sizeof(hooks) / sizeof(hooks[0]); i++)
		if (*hooks[i].previous)
			replace_import(hooks[i].library, hooks[i].function, *hooks[i].previous);
}

static void start(void)
{
	game_thread = GetWindowThreadProcessId(main_window(), NULL);
	wake_message = RegisterWindowMessageW(L"avernum-agent-wake");
	install_hooks();
}

/* The game thread may be waiting in GetMessageA; a message to the thread sends it round its loop into the hook. */
static void wake(void)
{
	PostThreadMessageA(game_thread, wake_message, 0, 0);
}

/* Whether a screen other than the normal one, or a dialog, was open when the action began. */
static int began_with_screen;

int action_began_with_screen(void)
{
	return began_with_screen;
}

static int begin(struct action *action)
{
	action->log_start = transcript_position();
	began_with_screen = GAME_I16(SCREEN) != SCREEN_NORMAL || top_dialog() >= 0;
	return action_begin(action);
}

const struct backend avernum3_backend = {check, start, wake, begin};
