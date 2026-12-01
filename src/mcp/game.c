#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "game.h"
#include "protocol.h"

static HANDLE pipe = INVALID_HANDLE_VALUE;
/* Bytes read from the pipe after the last complete line. */
static struct buffer unread;

static void set_error(char *error, size_t size, const char *format, const char *detail)
{
	snprintf(error, size, format, detail ? detail : "");
}

static DWORD find_game(void)
{
	HWND window = FindWindowA("Avernum 3", NULL);
	DWORD process = 0;

	if (window)
		GetWindowThreadProcessId(window, &process);
	return process;
}

static void disconnect(void)
{
	if (pipe != INVALID_HANDLE_VALUE)
		CloseHandle(pipe);
	pipe = INVALID_HANDLE_VALUE;
	buffer_clear(&unread);
}

/* Opens the agent's pipe, waiting up to timeout milliseconds for it to appear. */
static HANDLE open_pipe(DWORD process, DWORD timeout, DWORD *last_error)
{
	DWORD start = GetTickCount();
	char name[64];

	snprintf(name, sizeof(name), AGENT_PIPE_FORMAT, process);
	for (;;) {
		HANDLE handle = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);

		if (handle != INVALID_HANDLE_VALUE)
			return handle;
		*last_error = GetLastError();
		if (GetTickCount() - start >= timeout)
			return INVALID_HANDLE_VALUE;
		if (*last_error == ERROR_PIPE_BUSY)
			WaitNamedPipeA(name, 500);
		else
			Sleep(50);
	}
}

/* The folder of this executable, with a trailing backslash. */
static void program_folder(char *path, size_t size)
{
	char *slash;

	GetModuleFileNameA(NULL, path, (DWORD)size);
	slash = strrchr(path, '\\');
	if (slash)
		slash[1] = '\0';
}

/*
 * Copies the agent DLL to a new file for this load, so that the game holds
 * that copy open and the build can replace avernum3-agent.dll.
 */
static int copy_agent(DWORD process, char *copy, size_t size, char *error, size_t error_size)
{
	char folder[MAX_PATH], source[MAX_PATH], pattern[MAX_PATH];
	WIN32_FIND_DATAA found;
	HANDLE search;

	program_folder(folder, sizeof(folder));
	snprintf(source, sizeof(source), "%savernum3-agent.dll", folder);
	snprintf(pattern, sizeof(pattern), "%sloaded", folder);
	CreateDirectoryA(pattern, NULL);
	/* Copies that no game holds open any more. */
	snprintf(pattern, sizeof(pattern), "%sloaded\\avernum3-agent-*.dll", folder);
	search = FindFirstFileA(pattern, &found);
	if (search != INVALID_HANDLE_VALUE) {
		do {
			char old[MAX_PATH];

			snprintf(old, sizeof(old), "%sloaded\\%s", folder, found.cFileName);
			DeleteFileA(old);
		} while (FindNextFileA(search, &found));
		FindClose(search);
	}
	snprintf(copy, size, "%sloaded\\avernum3-agent-%lu-%lu.dll", folder, process, GetTickCount());
	if (!CopyFileA(source, copy, FALSE)) {
		set_error(error, error_size, "can't copy %s", source);
		return 0;
	}
	return 1;
}

/* Loads the agent into the game: LoadLibraryA runs in a thread created in the game process. */
static int inject(DWORD process, char *error, size_t error_size)
{
	char path[MAX_PATH];
	HANDLE handle, thread;
	void *remote;
	DWORD code = 0;
	SIZE_T size;
	FARPROC load_library = GetProcAddress(GetModuleHandleA("kernel32.dll"), "LoadLibraryA");

	if (!copy_agent(process, path, sizeof(path), error, error_size))
		return 0;
	handle = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
		PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, process);
	if (!handle) {
		set_error(error, error_size, "can't open the game process%s", NULL);
		return 0;
	}
	size = strlen(path) + 1;
	remote = VirtualAllocEx(handle, NULL, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
	if (remote && WriteProcessMemory(handle, remote, path, size, NULL)) {
		thread = CreateRemoteThread(handle, NULL, 0, (LPTHREAD_START_ROUTINE)(void *)load_library, remote, 0, NULL);
		if (thread) {
			WaitForSingleObject(thread, 10000);
			GetExitCodeThread(thread, &code);
			CloseHandle(thread);
		}
	}
	if (remote)
		VirtualFreeEx(handle, remote, 0, MEM_RELEASE);
	CloseHandle(handle);
	if (!code) {
		set_error(error, error_size, "LoadLibraryA failed in the game process for %s", path);
		return 0;
	}
	return 1;
}

static int write_line(const char *text, size_t length)
{
	DWORD written;

	return WriteFile(pipe, text, (DWORD)length, &written, NULL) && written == length &&
		WriteFile(pipe, "\n", 1, &written, NULL) && written == 1;
}

static int read_line(struct buffer *line)
{
	for (;;) {
		char *newline = unread.data ? memchr(unread.data, '\n', unread.length) : NULL;
		char chunk[8192];
		DWORD length;

		if (newline) {
			size_t size = newline - unread.data;

			buffer_clear(line);
			buffer_append(line, unread.data, size);
			memmove(unread.data, newline + 1, unread.length - size - 1);
			unread.length -= size + 1;
			return 1;
		}
		if (!ReadFile(pipe, chunk, sizeof(chunk), &length, NULL) || !length)
			return 0;
		buffer_append(&unread, chunk, length);
	}
}

static int connect_agent(char *error, size_t error_size)
{
	DWORD process, last_error = 0;
	struct buffer line = {0};
	int ok;

	if (pipe != INVALID_HANDLE_VALUE)
		return 1;
	process = find_game();
	if (!process) {
		set_error(error, error_size, "Avernum 3 isn't running; start it with the launch tool%s", NULL);
		return 0;
	}
	pipe = open_pipe(process, 200, &last_error);
	if (pipe == INVALID_HANDLE_VALUE && last_error == ERROR_PIPE_BUSY) {
		set_error(error, error_size, "another MCP server is connected to the game's agent%s", NULL);
		return 0;
	}
	if (pipe == INVALID_HANDLE_VALUE) {
		if (!inject(process, error, error_size))
			return 0;
		pipe = open_pipe(process, 5000, &last_error);
	}
	if (pipe == INVALID_HANDLE_VALUE) {
		set_error(error, error_size, "the agent was loaded into the game but its pipe didn't open%s", NULL);
		return 0;
	}
	ok = write_line("{\"op\":\"hello\"}", 14) && read_line(&line);
	if (ok && !strstr(line.data, "\"agent\"")) {
		set_error(error, error_size, "the agent can't run in this game: %s", line.data);
		ok = 0;
	}
	buffer_free(&line);
	if (!ok) {
		if (!error[0])
			set_error(error, error_size, "the agent didn't answer%s", NULL);
		disconnect();
	}
	return ok;
}

int game_request(const char *request, struct buffer *response, char *error, size_t error_size)
{
	int attempt;

	error[0] = '\0';
	for (attempt = 0; attempt < 2; attempt++) {
		if (!connect_agent(error, error_size))
			return 0;
		if (write_line(request, strlen(request)) && read_line(response))
			return 1;
		/* The game or the agent went away; the second attempt connects again. */
		disconnect();
	}
	set_error(error, error_size, "lost the connection to the game's agent%s", NULL);
	return 0;
}

int game_launch(const char *executable, char *error, size_t error_size)
{
	char folder[MAX_PATH];
	char *slash;
	STARTUPINFOA startup;
	PROCESS_INFORMATION process;
	DWORD start;

	memset(&startup, 0, sizeof(startup));
	startup.cb = sizeof(startup);
	char path[MAX_PATH];
	char *c;

	if (find_game())
		return 1;
	snprintf(path, sizeof(path), "%s", executable);
	for (c = path; *c; c++)
		if (*c == '/')
			*c = '\\';
	/* The game finds its Data folder through the working directory. */
	snprintf(folder, sizeof(folder), "%s", path);
	slash = strrchr(folder, '\\');
	if (slash)
		*slash = '\0';
	if (!CreateProcessA(path, NULL, NULL, NULL, FALSE, 0, NULL, folder, &startup, &process)) {
		snprintf(error, error_size, "can't start %s (Windows error %lu)", path, GetLastError());
		return 0;
	}
	CloseHandle(process.hThread);
	CloseHandle(process.hProcess);
	for (start = GetTickCount(); GetTickCount() - start < 30000; Sleep(200)) {
		HWND window = FindWindowA("Avernum 3", NULL);

		if (window && IsWindowVisible(window))
			return 1;
	}
	set_error(error, error_size, "the game started but its window didn't appear within 30 seconds%s", NULL);
	return 0;
}

int game_reload_agent(char *error, size_t error_size)
{
	struct buffer line = {0};
	DWORD process = find_game(), start, last_error;

	error[0] = '\0';
	if (pipe != INVALID_HANDLE_VALUE || connect_agent(error, error_size)) {
		if (!write_line("{\"op\":\"unload\"}", 15) || !read_line(&line) || !strstr(line.data, "\"unloaded\"")) {
			set_error(error, error_size, "the agent didn't unload: %s", line.data);
			buffer_free(&line);
			disconnect();
			return 0;
		}
		buffer_free(&line);
		disconnect();
	}
	/* The old agent's pipe closes as it unloads. */
	for (start = GetTickCount(); GetTickCount() - start < 3000; Sleep(50)) {
		HANDLE handle = open_pipe(process, 0, &last_error);

		if (handle == INVALID_HANDLE_VALUE && last_error == ERROR_FILE_NOT_FOUND)
			break;
		if (handle != INVALID_HANDLE_VALUE)
			CloseHandle(handle);
	}
	error[0] = '\0';
	return connect_agent(error, error_size);
}
