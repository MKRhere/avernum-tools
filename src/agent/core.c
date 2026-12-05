/*
 * The MCP server loads the agent into the running game with LoadLibraryA and
 * sends it requests over a named pipe. The core answers the pipe on a thread
 * of its own and hands each request to the game's thread, where it runs on the
 * turns that the game's backend gives it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core.h"
#include "games.h"
#include "protocol.h"

#define MAX_TOKENS 2048
/* How long the pipe waits for the game to finish a request before it gives up on it. */
#define REQUEST_TIMEOUT 60000

static HMODULE module;
static const struct backend *backend;

/* Requests pass from the pipe thread to the game thread through these, under lock. */
static CRITICAL_SECTION lock;
static char *pending_request;
static int request_taken;
/* The pipe stopped waiting; the game thread discards the response. */
static int request_abandoned;
static struct buffer response;
static HANDLE response_ready;

/* Unloading: the game thread takes out the backend's hooks and then stops entering them. */
static volatile LONG unload_requested;
static HANDLE hook_released;

/* Game thread state. */
static struct action current;
static int action_running;
static struct buffer out_buffer;
static struct json_writer out;
static struct json request;
static struct json_token tokens[MAX_TOKENS];
static char *request_text;

void fail(struct action *action, const char *message)
{
	json_key(action->out, "error");
	json_write_string(action->out, message);
}

int request_int(struct action *action, const char *key, int fallback)
{
	return json_int(action->request, json_get(action->request, 0, key), fallback);
}

void **import_slot(const char *library, const char *function)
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

void *replace_import(const char *library, const char *function, void *replacement)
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

void write_code(void *address, const void *bytes, size_t size)
{
	DWORD protection;

	VirtualProtect(address, size, PAGE_EXECUTE_READWRITE, &protection);
	memcpy(address, bytes, size);
	VirtualProtect(address, size, protection, &protection);
	FlushInstructionCache(GetCurrentProcess(), address, size);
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

void agent_turn(void)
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
		if (!backend->begin(&current)) {
			finish_request();
			return;
		}
		action_running = 1;
	}
	if (current.step(&current) == STEP_DONE)
		finish_request();
}

int agent_unloading(void)
{
	return unload_requested != 0;
}

void agent_released(void)
{
	SetEvent(hook_released);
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

/* Unloads the agent from the pipe thread. Returns 0 if the game thread didn't let go of the hooks. */
static int request_unload(void)
{
	InterlockedExchange(&unload_requested, 1);
	backend->wake();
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

	backend->wake();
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

/* The backend for the game this process runs, or NULL with the reason in error. */
static const struct backend *find_backend(const char **error)
{
	switch (identify_game()) {
	case GAME_AVERNUM_3:
		return &avernum3_backend;
	case GAME_AVERNUM_5:
		*error = "the agent doesn't support Avernum 5 yet";
		return NULL;
	default:
		*error = "this is not an Avernum game that the agent knows";
		return NULL;
	}
}

static DWORD WINAPI pipe_thread(void *parameter)
{
	const char *startup_error = NULL;
	char name[64];

	(void)parameter;
	backend = find_backend(&startup_error);
	if (backend)
		startup_error = backend->check();
	if (!startup_error) {
		backend->start();
		/* The game thread may be waiting for input; this sends it round its loop into the backend's hook. */
		backend->wake();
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
		/* The thread starts once the loader lock is released. */
		thread = CreateThread(NULL, 0, pipe_thread, NULL, 0, NULL);
		if (!thread)
			return FALSE;
		CloseHandle(thread);
	}
	return TRUE;
}
