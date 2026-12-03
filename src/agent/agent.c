/*
 * avernum3-agent.dll runs inside Avernum 3. avernum3-mcp.exe loads it into the
 * game process with LoadLibraryA and sends it requests over a named pipe.
 *
 * The agent replaces the game's import of GetMessageA. The game calls
 * GetMessageA in its main loop and in its modal dialog loop, so the hook runs
 * on the game's thread each time the game waits for input. When the game's
 * message queue is empty there, the game has finished with everything it was
 * given, and its state is consistent. That is where the agent runs requests
 * and where it gives the game queued input, one message at a time.
 *
 * The game's own windowing replacement, ddraw.dll, may be loaded as well. It
 * replaces other imports; the agent calls through whatever is in the import
 * table, so the two work together.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "agent.h"
#include <commdlg.h>
#include "game.h"
#include "protocol.h"

#define MAX_INPUT 128
#define MAX_TOKENS 2048
/* How long the pipe waits for the game to finish a request before it gives up on it. */
#define REQUEST_TIMEOUT 60000

static HMODULE module;
static DWORD game_thread;
static UINT wake_message;

typedef BOOL (WINAPI *get_message_function)(MSG *, HWND, UINT, UINT);
typedef BOOL (WINAPI *get_cursor_pos_function)(POINT *);
typedef BOOL (WINAPI *screen_to_client_function)(HWND, POINT *);
typedef BOOL (WINAPI *file_dialog_function)(OPENFILENAMEA *);

/* What the import table held before the agent's hooks. */
static get_message_function real_get_message;
static get_cursor_pos_function real_get_cursor_pos;
static file_dialog_function real_get_open_file_name;
static file_dialog_function real_get_save_file_name;

static void restore_hooks(void);

/* Requests pass from the pipe thread to the game thread through these, under lock. */
static CRITICAL_SECTION lock;
static char *pending_request;
static int request_taken;
/* The pipe stopped waiting; the game thread discards the response. */
static int request_abandoned;
static struct buffer response;
static HANDLE response_ready;

/* Unloading: the game thread restores the import and then stops entering the hook. */
static volatile LONG unload_requested;
static HANDLE hook_released;
static volatile LONG hook_depth;

/* Game thread state. */
static struct action current;
static int action_running;
static struct buffer out_buffer;
static struct json_writer out;
static struct json request;
static struct json_token tokens[MAX_TOKENS];
static char *request_text;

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

/* Returns the import address table slot of a function the game imports, or NULL. */
static void **import_slot(const char *library, const char *function)
{
	BYTE *base = (BYTE *)GetModuleHandleA(NULL);
	IMAGE_NT_HEADERS *headers = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
	IMAGE_IMPORT_DESCRIPTOR *descriptor = (IMAGE_IMPORT_DESCRIPTOR *)(base +
		headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);

	for (; descriptor->Name; descriptor++) {
		IMAGE_THUNK_DATA *name, *address;

		if (lstrcmpiA((char *)(base + descriptor->Name), library) != 0)
			continue;
		name = (IMAGE_THUNK_DATA *)(base + descriptor->OriginalFirstThunk);
		address = (IMAGE_THUNK_DATA *)(base + descriptor->FirstThunk);
		for (; name->u1.AddressOfData; name++, address++) {
			IMAGE_IMPORT_BY_NAME *import;

			if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal))
				continue;
			import = (IMAGE_IMPORT_BY_NAME *)(base + name->u1.AddressOfData);
			if (lstrcmpA((char *)import->Name, function) == 0)
				return (void **)&address->u1.Function;
		}
	}
	return NULL;
}

/* Replaces an import and returns what was there. */
static void *replace_import(const char *library, const char *function, void *replacement)
{
	void **slot = import_slot(library, function);
	DWORD protection;
	void *previous;

	if (!slot)
		return NULL;
	VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &protection);
	previous = InterlockedExchangePointer(slot, replacement);
	VirtualProtect(slot, sizeof(void *), protection, &protection);
	return previous;
}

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
static char talk_drawn[2][TALK_TEXT_SIZE];
static int talk_drawn_any;
/* 0 not tried yet, 1 patched, 2 the code wasn't as expected. */
static int talk_patch;

static void __cdecl hooked_talk_draw(char *first, char *second, char *options, int a, int b)
{
	lstrcpynA(talk_drawn[0], first, TALK_TEXT_SIZE);
	lstrcpynA(talk_drawn[1], second, TALK_TEXT_SIZE);
	talk_drawn_any = 1;
	talk_draw(first, second, options, a, b);
}

/* What the game drew as text 1 or 2 of the conversation, which may be empty; NULL if it hasn't drawn one since the agent was loaded. */
const char *talk_drawn_text(int second)
{
	return talk_drawn_any ? talk_drawn[second ? 1 : 0] : NULL;
}

static void write_code(void *address, const void *bytes, size_t size)
{
	DWORD protection;

	VirtualProtect(address, size, PAGE_EXECUTE_READWRITE, &protection);
	memcpy(address, bytes, size);
	VirtualProtect(address, size, protection, &protection);
	FlushInstructionCache(GetCurrentProcess(), address, size);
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

/* Checks that this is the executable the addresses in game.h belong to. */
static const char *check_game(void)
{
	static const BYTE main_loop_call[] = {0xFF, 0x15, 0x50, 0xE4, 0xBE, 0x00};
	BYTE *base = (BYTE *)GetModuleHandleA(NULL);
	IMAGE_NT_HEADERS *headers = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);

	if ((uintptr_t)base != 0x400000 || headers->OptionalHeader.SizeOfImage != 0x89C000)
		return "this is not the Avernum 3 executable the agent was written for";
	if (memcmp((void *)MAIN_LOOP_CALL, main_loop_call, sizeof(main_loop_call)) != 0)
		return "the game's main loop is not where the agent expects it";
	if (import_slot("USER32.dll", "GetMessageA") != (void **)IAT_GET_MESSAGE_A)
		return "the game's import table is not where the agent expects it";
	return NULL;
}

HWND main_window(void)
{
	return (HWND)(uintptr_t)GAME_U32(MAIN_WINDOW);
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
		UINT key = input->message == WM_CHAR ? (UINT)(VkKeyScanA((CHAR)input->wparam) & 0xFF) : (UINT)input->wparam;
		LPARAM lparam = 1 | (LPARAM)MapVirtualKeyA(key, MAPVK_VK_TO_VSC) << 16;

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

/* Takes the request that the pipe thread left, if any. */
static char *take_request(void)
{
	char *text = NULL;

	EnterCriticalSection(&lock);
	if (pending_request && !request_taken) {
		text = pending_request;
		request_taken = 1;
	}
	LeaveCriticalSection(&lock);
	return text;
}

static void finish_request(void)
{
	json_object_end(&out);
	action_running = 0;
	EnterCriticalSection(&lock);
	if (!request_abandoned) {
		buffer_clear(&response);
		buffer_append(&response, out_buffer.data, out_buffer.length);
		SetEvent(response_ready);
	}
	request_abandoned = 0;
	pending_request = NULL;
	request_taken = 0;
	LeaveCriticalSection(&lock);
	free(request_text);
	request_text = NULL;
}

/* Runs when the game waits for input with an empty queue and no input of the agent's left to give. */
static void idle(void)
{
	if (!action_running) {
		request_text = take_request();
		if (!request_text)
			return;
		buffer_clear(&out_buffer);
		json_writer_init(&out, &out_buffer);
		json_object_begin(&out);
		if (json_parse(&request, request_text, (int)strlen(request_text), tokens, MAX_TOKENS) < 0 ||
			request.tokens[0].type != JSON_OBJECT) {
			json_key(&out, "error");
			json_write_string(&out, "the request is not a JSON object");
			finish_request();
			return;
		}
		memset(&current, 0, sizeof(current));
		current.request = &request;
		current.out = &out;
		current.start_time = GetTickCount();
		current.log_start = log_position();
		if (!action_begin(&current)) {
			finish_request();
			return;
		}
		action_running = 1;
	}
	if (current.step(&current) == STEP_DONE)
		finish_request();
}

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
	if (!talk_patch && !unload_requested)
		patch_talk_draw();
	if (keyboard_changed) {
		SetKeyboardState(saved_keyboard);
		keyboard_changed = 0;
	}
	for (;;) {
		if (unload_requested) {
			restore_hooks();
			unpatch_talk_draw();
			/* WM_NULL does nothing; the game's next call goes straight to GetMessageA. */
			memset(message, 0, sizeof(*message));
			message->message = WM_NULL;
			if (InterlockedDecrement(&hook_depth) == 0)
				SetEvent(hook_released);
			return TRUE;
		}
		/* A call made from this hook may have entered the hook again from a dialog. */
		caller = return_address;
		if (!queue_has_messages()) {
			enum take_result taken;

			if (!input_pending())
				idle();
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

static char file_dialog_answer[MAX_PATH];

void answer_file_dialog(const char *path)
{
	lstrcpynA(file_dialog_answer, path, sizeof(file_dialog_answer));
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
	if ((DWORD)lstrlenA(file_dialog_answer) >= dialog->nMaxFile)
		return FALSE;
	lstrcpyA(dialog->lpstrFile, file_dialog_answer);
	if (dialog->lpstrFileTitle && dialog->nMaxFileTitle)
		lstrcpynA(dialog->lpstrFileTitle, name, dialog->nMaxFileTitle);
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

static void wake_game(void)
{
	PostThreadMessageA(game_thread, wake_message, 0, 0);
}

static void write_line(HANDLE pipe, const char *text, size_t length)
{
	DWORD written;

	WriteFile(pipe, text, (DWORD)length, &written, NULL);
	WriteFile(pipe, "\n", 1, &written, NULL);
}

static void write_error(HANDLE pipe, const char *message)
{
	struct buffer line = {0};

	buffer_puts(&line, "{\"error\":");
	buffer_json_string(&line, message, strlen(message));
	buffer_puts(&line, "}");
	write_line(pipe, line.data, line.length);
	buffer_free(&line);
}

/* Unloads the agent from the pipe thread. Returns 0 if the game thread didn't let go of the hook. */
static int request_unload(void)
{
	InterlockedExchange(&unload_requested, 1);
	wake_game();
	return WaitForSingleObject(hook_released, 5000) == WAIT_OBJECT_0;
}

/* Hands a request to the game thread and writes its response. */
static void run_request(HANDLE pipe, char *text)
{
	DWORD result;

	EnterCriticalSection(&lock);
	if (pending_request) {
		LeaveCriticalSection(&lock);
		write_error(pipe, "the previous request is still running");
		free(text);
		return;
	}
	pending_request = text;
	request_taken = 0;
	request_abandoned = 0;
	ResetEvent(response_ready);
	LeaveCriticalSection(&lock);

	wake_game();
	result = WaitForSingleObject(response_ready, REQUEST_TIMEOUT);

	EnterCriticalSection(&lock);
	if (result == WAIT_OBJECT_0) {
		write_line(pipe, response.data, response.length);
	} else if (!request_taken) {
		pending_request = NULL;
		free(text);
		write_error(pipe, "the game didn't wait for input within 60 seconds; it may be showing an animation or a cutscene");
	} else {
		request_abandoned = 1;
		write_error(pipe, "the game didn't finish the request within 60 seconds");
	}
	LeaveCriticalSection(&lock);
}

/* Answers requests from one client until it disconnects. Returns 1 if the client asked the agent to unload. */
static int serve(HANDLE pipe, const char *startup_error)
{
	struct buffer line = {0};
	char chunk[4096];
	DWORD length;

	while (ReadFile(pipe, chunk, sizeof(chunk), &length, NULL) && length) {
		char *newline;

		buffer_append(&line, chunk, length);
		while ((newline = memchr(line.data, '\n', line.length))) {
			size_t size = newline - line.data;
			char *text = malloc(size + 1);
			int unload = 0;

			memcpy(text, line.data, size);
			text[size] = '\0';
			memmove(line.data, newline + 1, line.length - size - 1);
			line.length -= size + 1;

			if (strstr(text, "\"op\":\"unload\""))
				unload = 1;
			if (startup_error && !unload) {
				write_error(pipe, startup_error);
				free(text);
			} else if (unload) {
				free(text);
				if (startup_error || request_unload()) {
					write_line(pipe, "{\"unloaded\":true}", 17);
					buffer_free(&line);
					return 1;
				}
				InterlockedExchange(&unload_requested, 0);
				write_error(pipe, "the game didn't return to its message loop, so the agent can't unload safely");
			} else if (strstr(text, "\"op\":\"hello\"")) {
				char hello[128];
				int size = snprintf(hello, sizeof(hello), "{\"agent\":\"avernum3-agent\",\"protocol\":%d,\"pid\":%lu}",
					AGENT_PROTOCOL_VERSION, GetCurrentProcessId());

				write_line(pipe, hello, size);
				free(text);
			} else {
				run_request(pipe, text);
			}
		}
	}
	buffer_free(&line);
	return 0;
}

static DWORD WINAPI pipe_thread(void *parameter)
{
	const char *startup_error = check_game();
	char name[64];

	(void)parameter;
	if (!startup_error && !main_window())
		startup_error = "the game's main window doesn't exist yet";
	if (!startup_error) {
		game_thread = GetWindowThreadProcessId(main_window(), NULL);
		install_hooks();
		/* The game thread may be waiting in GetMessageA; this sends it round its loop into the hook. */
		wake_game();
	}

	snprintf(name, sizeof(name), AGENT_PIPE_FORMAT, GetCurrentProcessId());
	for (;;) {
		HANDLE pipe = CreateNamedPipeA(name, PIPE_ACCESS_DUPLEX,
			PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
			1, 1 << 16, 1 << 16, 0, NULL);
		int unload;

		if (pipe == INVALID_HANDLE_VALUE)
			break;
		if (!ConnectNamedPipe(pipe, NULL) && GetLastError() != ERROR_PIPE_CONNECTED) {
			CloseHandle(pipe);
			continue;
		}
		unload = serve(pipe, startup_error);
		FlushFileBuffers(pipe);
		DisconnectNamedPipe(pipe);
		CloseHandle(pipe);
		if (unload)
			break;
	}
	FreeLibraryAndExitThread(module, 0);
	return 0;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
	(void)reserved;
	if (reason == DLL_PROCESS_ATTACH) {
		HANDLE thread;

		module = instance;
		DisableThreadLibraryCalls(instance);
		InitializeCriticalSection(&lock);
		response_ready = CreateEventA(NULL, TRUE, FALSE, NULL);
		hook_released = CreateEventA(NULL, TRUE, FALSE, NULL);
		wake_message = RegisterWindowMessageA("avernum3-agent-wake");
		/* The thread starts once the loader lock is released. */
		thread = CreateThread(NULL, 0, pipe_thread, NULL, 0, NULL);
		if (!thread)
			return FALSE;
		CloseHandle(thread);
	}
	return TRUE;
}
