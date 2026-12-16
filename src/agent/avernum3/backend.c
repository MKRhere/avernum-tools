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

/* Where the game's input came from, INPUT_FROM_ bits: gathered until the next check, and for the message being handled. */
static int sources_since_check, message_from;
/*
 * Whether the last input was the tools' key press. The game's TranslateMessage
 * makes a WM_CHAR of a WM_KEYDOWN, such as Escape's, and posts it to the game's
 * own queue, where it would look like the player's; the agent hands over input
 * only when that queue is empty, so the character comes next.
 */
static int tools_key_down;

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
 * then discards, so the agent copies them on their way to the drawing function.
 * TALK_DRAW_WRAPPER only forwards its arguments to talk_draw, and its one caller
 * is the dialogue node handler, so the agent replaces it with a jump.
 */
#define TALK_DRAW_WRAPPER 0x464E30u
#define talk_draw GAME_FUNCTION(0x464E60, void, char *, char *, char *, int, int)
#define TALK_TEXT_SIZE 256

static const BYTE talk_draw_wrapper_start[5] = {0x55, 0x89, 0xE5, 0x8B, 0x45};
/* As UTF-8. */
static char talk_drawn[2][GAME_TEXT_SIZE(TALK_TEXT_SIZE)];
static int talk_drawn_any;
/* 0 not tried yet, 1 patched, 2 the code wasn't as expected. */
static int talk_patch;

static void __cdecl hooked_talk_draw(char *first, char *second, char *options, int a, int b)
{
	text_from_game(first, TALK_TEXT_SIZE, talk_drawn[0], sizeof(talk_drawn[0]));
	text_from_game(second, TALK_TEXT_SIZE, talk_drawn[1], sizeof(talk_drawn[1]));
	talk_drawn_any = 1;
	talk_draw(first, second, options, a, b);
}

/* What the game drew as text 1 or 2 of the conversation, which may be empty; NULL if it hasn't drawn one since the agent was loaded. */
const char *talk_drawn_text(int second)
{
	return talk_drawn_any ? talk_drawn[second ? 1 : 0] : NULL;
}

/* Runs on the game thread, which therefore isn't inside the wrapper. */
static void patch_talk_draw(void)
{
	BYTE *code = (BYTE *)(uintptr_t)TALK_DRAW_WRAPPER;
	BYTE jump[5] = {0xE9};
	int32_t offset = (int32_t)((uintptr_t)hooked_talk_draw - ((uintptr_t)code + sizeof(jump)));

	if (memcmp(code, talk_draw_wrapper_start, sizeof(talk_draw_wrapper_start)) != 0) {
		talk_patch = 2;
		return;
	}
	memcpy(jump + 1, &offset, sizeof(offset));
	write_code(code, jump, sizeof(jump));
	talk_patch = 1;
}

static void unpatch_talk_draw(void)
{
	if (talk_patch == 1)
		write_code((void *)(uintptr_t)TALK_DRAW_WRAPPER, talk_draw_wrapper_start, sizeof(talk_draw_wrapper_start));
	talk_patch = 0;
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
	/* Before a call runs, since a dialog it opens is checked inside it. */
	sources_since_check |= INPUT_FROM_TOOLS;
	message_from = INPUT_FROM_TOOLS;
	tools_key_down = !input->function && input->message == WM_KEYDOWN;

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

/*
 * Where the game's input came from: the agent's queue, which the tools fill,
 * or the player. The agent gives the game input only when its message queue
 * is empty, one message or call at a time, and record_events runs each time
 * the queue is empty, so each check sees what followed the input since the
 * one before. sources_since_check gathers the sources until the next check
 * takes them; message_from is the source of the message the game is handling.
 * The game also takes a key or click off the queue in 0x438B00, only to learn
 * that one came to cut something short, and in 0x454E10 to throw them away;
 * neither passes this hook.
 */
int take_input_sources(void)
{
	int sources = sources_since_check;

	sources_since_check = 0;
	return sources;
}

int current_message_source(void)
{
	return message_from;
}

/* Keys and mouse buttons, which act; mouse moves and timers don't. */
static int player_input(UINT message)
{
	switch (message) {
	case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_CHAR:
	case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP:
	case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_LBUTTONDBLCLK: case WM_RBUTTONDBLCLK: case WM_MOUSEWHEEL:
		return 1;
	default:
		return 0;
	}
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
	if (!talk_patch && !agent_unloading())
		patch_talk_draw();
	if (!calls_patched && !agent_unloading())
		patch_calls();
	if (keyboard_changed) {
		SetKeyboardState(saved_keyboard);
		keyboard_changed = 0;
	}
	for (;;) {
		if (agent_unloading()) {
			restore_hooks();
			unpatch_talk_draw();
			unpatch_calls();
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
		if (result > 0 && message->message == WM_CHAR && tools_key_down)
			message_from = INPUT_FROM_TOOLS;
		else
			message_from = result > 0 && player_input(message->message) ? INPUT_FROM_PLAYER : 0;
		/* A key that makes no character, such as an arrow, leaves the flag set until the player's own key. */
		if (message_from)
			tools_key_down = 0;
		sources_since_check |= message_from;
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

static struct hook {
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

static int begin(struct action *action)
{
	action->log_start = log_position();
	return action_begin(action);
}

const struct backend avernum3_backend = {check, start, wake, begin};
