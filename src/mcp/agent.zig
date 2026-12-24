//! The server's connection to the agent inside the game: finding the game,
//! loading the agent into it, and the named pipe between them.

const std = @import("std");
const common = @import("common");
const json = common.json;
const windows = common.windows;
const Game = @import("game.zig").Game;

/// Why something failed, as a message for the client.
pub const Failure = struct {
	buffer: [512]u8 = undefined,
	length: usize = 0,

	pub fn set(failure: *Failure, comptime format: []const u8, arguments: anytype) void {
		const written = std.fmt.bufPrint(&failure.buffer, format, arguments) catch blk: {
			const cut = "...";
			@memcpy(failure.buffer[failure.buffer.len - cut.len ..], cut);
			break :blk failure.buffer[0..];
		};
		failure.length = written.len;
	}

	pub fn text(failure: *const Failure) []const u8 {
		return failure.buffer[0..failure.length];
	}
};

var pipe: ?windows.HANDLE = null;
/// Bytes read from the pipe after the last complete line.
var unread: json.Buffer = .{};

/// A path as UTF-8: up to MAX_PATH UTF-16 units of Windows', at most three bytes each.
const Path = [windows.MAX_PATH * 3]u8;
const WidePath = [windows.MAX_PATH]u16;

/// UTF-8 text as UTF-16, for one of Windows' wide functions.
fn wide(text: []const u8, buffer: *WidePath) [:0]const u16 {
	return common.text.toWide(text, buffer);
}

// The server keeps to one game process, so that it never loads the agent into another game, such as a copy started
// for a test beside the one being played: the process that --pid or launch names, or else the first game it finds.
// Once that process exits, a game started again from the same executable takes its place, and no other.

/// The game process the server keeps to.
var pinned: ?windows.DWORD = null;
/// A handle on the pinned process, which tells when it exits and keeps Windows from giving its id to another process,
/// and the process's executable.
var pinned_handle: ?windows.HANDLE = null;
var pinned_executable: WidePath = undefined;
var pinned_executable_length: usize = 0;
/// The process whose agent the pipe is open to.
var pipe_process: windows.DWORD = 0;
/// Whether reload is running, which connects to the old agent and then to the new one.
var reloading = false;

/// The next of the game's main windows after `after`, from the top: windows of its class and, where other games share
/// the class, with its title.
fn nextGameWindow(game: *const Game, after: ?windows.HWND) ?windows.HWND {
	var class: WidePath = undefined;
	var title: WidePath = undefined;
	const wide_title: ?[*:0]const u16 = if (game.window_title) |text| wide(text, &title).ptr else null;

	return windows.FindWindowExW(null, after, wide(game.window_class, &class), wide_title);
}

fn windowProcess(window: windows.HWND) windows.DWORD {
	var process: windows.DWORD = 0;

	_ = windows.GetWindowThreadProcessId(window, &process);
	return process;
}

/// The game's window in process, if it has one.
fn windowOf(game: *const Game, process: windows.DWORD) ?windows.HWND {
	var window = nextGameWindow(game, null);

	while (window) |found| : (window = nextGameWindow(game, found)) {
		if (windowProcess(found) == process)
			return found;
	}
	return null;
}

/// The full path of a process's executable, in buffer.
fn processExecutable(handle: windows.HANDLE, buffer: *WidePath) ?[]const u16 {
	var size: windows.DWORD = buffer.len;

	if (windows.QueryFullProcessImageNameW(handle, 0, buffer, &size) == 0)
		return null;
	return buffer[0..size];
}

fn samePath(first: []const u16, second: []const u16) bool {
	return windows.CompareStringOrdinal(first.ptr, @intCast(first.len), second.ptr, @intCast(second.len), 1) == windows.CSTR_EQUAL;
}

/// The topmost game window whose process runs from executable, a full path.
fn windowFrom(game: *const Game, executable: []const u16) ?windows.HWND {
	var window = nextGameWindow(game, null);

	while (window) |found| : (window = nextGameWindow(game, found)) {
		var buffer: WidePath = undefined;
		const handle = windows.OpenProcess(windows.PROCESS_QUERY_LIMITED_INFORMATION, 0, windowProcess(found)) orelse continue;
		defer _ = windows.CloseHandle(handle);

		if (processExecutable(handle, &buffer)) |running| {
			if (samePath(running, executable))
				return found;
		}
	}
	return null;
}

/// A path as a full path with backslashes, in buffer, or null for one that Windows can't make full.
fn fullPath(text: []const u8, buffer: *WidePath) ?[:0]const u16 {
	var path_buffer: Path = undefined;
	var wide_buffer: WidePath = undefined;
	const given = path(&path_buffer, "{s}", .{text});

	std.mem.replaceScalar(u8, path_buffer[0..given.len], '/', '\\');
	const length = windows.GetFullPathNameW(wide(given, &wide_buffer), buffer.len, buffer, null);
	if (given.len == 0 or length == 0 or length >= buffer.len)
		return null;
	buffer[length] = 0;
	return buffer[0..length :0];
}

/// The executable that launch starts unless told otherwise: the game's environment variable, or its default.
pub fn configuredExecutable(game: *const Game, buffer: *Path) []const u8 {
	return common.text.environment(game.executable_variable, buffer) orelse game.default_executable;
}

/// Keeps the server to process from now on. handle is one the server already holds on it, if any.
fn pinProcess(process: windows.DWORD, handle: ?windows.HANDLE) void {
	if (pinned_handle) |old|
		_ = windows.CloseHandle(old);
	pinned = process;
	pinned_handle = handle orelse windows.OpenProcess(windows.SYNCHRONIZE | windows.PROCESS_QUERY_LIMITED_INFORMATION, 0, process);
	pinned_executable_length = 0;
	if (pinned_handle) |opened| {
		if (processExecutable(opened, &pinned_executable)) |executable|
			pinned_executable_length = executable.len;
	}
	if (pipe != null and pipe_process != process)
		disconnect();
}

/// Keeps the server to process, as --pid asks, whether or not it runs the game yet.
pub fn pin(process: windows.DWORD) void {
	pinProcess(process, null);
}

fn pinnedExited() bool {
	const handle = pinned_handle orelse return true;

	return windows.WaitForSingleObject(handle, 0) == windows.WAIT_OBJECT_0;
}

/// The main window of the game the server keeps to: the pinned process's, or once that has exited, the window of a
/// game started again from the same executable. Without a pin, it is the window of a game running from the executable
/// that launch starts, or else the topmost game window, and the server keeps to that game from then on.
pub fn gameWindow(game: *const Game) ?windows.HWND {
	if (pinned) |process| {
		if (windowOf(game, process)) |window|
			return window;
		if (pinned_executable_length == 0 or !pinnedExited())
			return null;
		const window = windowFrom(game, pinned_executable[0..pinned_executable_length]) orelse return null;
		pinProcess(windowProcess(window), null);
		return window;
	}
	var configured_buffer: Path = undefined;
	var full_buffer: WidePath = undefined;
	const configured = fullPath(configuredExecutable(game, &configured_buffer), &full_buffer);
	const window = (if (configured) |executable| windowFrom(game, executable) else null) orelse
		nextGameWindow(game, null) orelse return null;
	pinProcess(windowProcess(window), null);
	return window;
}

fn findGame(game: *const Game) ?windows.DWORD {
	const window = gameWindow(game) orelse return null;
	const process = windowProcess(window);

	return if (process != 0) process else null;
}

fn disconnect() void {
	if (pipe) |handle|
		_ = windows.CloseHandle(handle);
	pipe = null;
	unread.clear();
}

/// Opens the agent's pipe, waiting up to timeout milliseconds for it to appear; on failure, last_error says why.
fn openPipe(process: windows.DWORD, timeout: windows.DWORD, last_error: *windows.DWORD) ?windows.HANDLE {
	var name_buffer: [64]u8 = undefined;

	return openPipeNamed(common.protocol.pipeName(&name_buffer, process), timeout, last_error);
}

fn openPipeNamed(name: [:0]const u8, timeout: windows.DWORD, last_error: *windows.DWORD) ?windows.HANDLE {
	const start = windows.GetTickCount();
	var name_buffer: WidePath = undefined;
	const wide_name = wide(name, &name_buffer);

	while (true) {
		const handle = windows.CreateFileW(wide_name, windows.GENERIC_READ | windows.GENERIC_WRITE, 0, null, windows.OPEN_EXISTING, 0, null);

		if (handle != windows.INVALID_HANDLE_VALUE)
			return handle;
		last_error.* = windows.GetLastError();
		if (windows.GetTickCount() -% start >= timeout)
			return null;
		if (last_error.* == windows.ERROR_PIPE_BUSY)
			_ = windows.WaitNamedPipeW(wide_name, 500)
		else
			windows.Sleep(50);
	}
}

/// The folder of this executable, with a trailing backslash.
fn programFolder(buffer: *Path) []const u8 {
	var executable_buffer: WidePath = undefined;
	const length = windows.GetModuleFileNameW(null, &executable_buffer, executable_buffer.len);
	const executable = common.text.fromWide(executable_buffer[0..@min(length, executable_buffer.len)], buffer);
	const slash = std.mem.findScalarLast(u8, executable, '\\') orelse return executable[0..0];
	return executable[0 .. slash + 1];
}

/// Formats a path with a terminating zero; paths that don't fit come out empty and fail when used.
fn path(buffer: *Path, comptime format: []const u8, arguments: anytype) [:0]const u8 {
	const text = std.fmt.bufPrint(buffer[0 .. buffer.len - 1], format, arguments) catch buffer[0..0];
	buffer[text.len] = 0;
	return buffer[0..text.len :0];
}

/// Copies the agent DLL to a new file for this load, so that the game holds
/// that copy open and the build can replace avernum-agent.dll.
fn copyAgent(process: windows.DWORD, copy: *Path, failure: *Failure) ?[:0]const u8 {
	var folder_buffer: Path = undefined;
	var source_buffer: Path = undefined;
	var pattern_buffer: Path = undefined;
	var wide_buffer: WidePath = undefined;
	var other_wide_buffer: WidePath = undefined;
	const folder = programFolder(&folder_buffer);
	const source = path(&source_buffer, "{s}avernum-agent.dll", .{folder});

	_ = windows.CreateDirectoryW(wide(path(&pattern_buffer, "{s}loaded", .{folder}), &wide_buffer), null);
	// Copies that no game holds open any more.
	var found: windows.WIN32_FIND_DATAW = undefined;
	const search = windows.FindFirstFileW(wide(path(&pattern_buffer, "{s}loaded\\avernum-agent-*.dll", .{folder}), &wide_buffer), &found);
	if (search != windows.INVALID_HANDLE_VALUE) {
		while (true) {
			var name_buffer: Path = undefined;
			var old_buffer: Path = undefined;
			const name = common.text.fromWide(std.mem.sliceTo(&found.file_name, 0), &name_buffer);

			_ = windows.DeleteFileW(wide(path(&old_buffer, "{s}loaded\\{s}", .{ folder, name }), &wide_buffer));
			if (windows.FindNextFileW(search, &found) == 0)
				break;
		}
		_ = windows.FindClose(search);
	}
	const destination = path(copy, "{s}loaded\\avernum-agent-{d}-{d}.dll", .{ folder, process, windows.GetTickCount() });
	if (windows.CopyFileW(wide(source, &wide_buffer), wide(destination, &other_wide_buffer), 0) == 0) {
		failure.set("can't copy {s}", .{source});
		return null;
	}
	return destination;
}

/// Loads the agent into the game: LoadLibraryW runs in a thread created in the game process.
fn inject(process: windows.DWORD, failure: *Failure) bool {
	var copy_buffer: Path = undefined;
	var wide_buffer: WidePath = undefined;
	const copy = copyAgent(process, &copy_buffer, failure) orelse return false;
	const wide_copy = wide(copy, &wide_buffer);
	const kernel32 = windows.GetModuleHandleW(std.unicode.utf8ToUtf16LeStringLiteral("kernel32.dll")).?;
	const load_library = windows.GetProcAddress(kernel32, "LoadLibraryW").?;
	const handle = windows.OpenProcess(windows.PROCESS_CREATE_THREAD | windows.PROCESS_QUERY_INFORMATION | windows.PROCESS_VM_OPERATION |
		windows.PROCESS_VM_WRITE | windows.PROCESS_VM_READ, 0, process) orelse {
		failure.set("can't open the game process", .{});
		return false;
	};
	defer _ = windows.CloseHandle(handle);
	var code: windows.DWORD = 0;

	const size = (wide_copy.len + 1) * 2;
	if (windows.VirtualAllocEx(handle, null, size, windows.MEM_COMMIT | windows.MEM_RESERVE, windows.PAGE_READWRITE)) |remote| {
		defer _ = windows.VirtualFreeEx(handle, remote, 0, windows.MEM_RELEASE);
		if (windows.WriteProcessMemory(handle, remote, @ptrCast(wide_copy.ptr), size, null) != 0) {
			if (windows.CreateRemoteThread(handle, null, 0, @ptrCast(load_library), remote, 0, null)) |thread| {
				_ = windows.WaitForSingleObject(thread, 10000);
				_ = windows.GetExitCodeThread(thread, &code);
				_ = windows.CloseHandle(thread);
			}
		}
	}
	if (code == 0) {
		failure.set("LoadLibraryW failed in the game process for {s}", .{copy});
		return false;
	}
	return true;
}

fn writeLine(text: []const u8) bool {
	const handle = pipe orelse return false;
	var written: windows.DWORD = 0;

	return windows.WriteFile(handle, text.ptr, @intCast(text.len), &written, null) != 0 and written == text.len and
		windows.WriteFile(handle, "\n", 1, &written, null) != 0 and written == 1;
}

fn readLine(line: *json.Buffer) bool {
	const handle = pipe orelse return false;

	while (true) {
		const pending = unread.items();
		if (std.mem.findScalar(u8, pending, '\n')) |size| {
			line.clear();
			line.append(pending[0..size]);
			std.mem.copyForwards(u8, pending[0 .. pending.len - size - 1], pending[size + 1 ..]);
			unread.length -= size + 1;
			return true;
		}
		var chunk: [8192]u8 = undefined;
		var length: windows.DWORD = 0;
		if (windows.ReadFile(handle, &chunk, chunk.len, &length, null) == 0 or length == 0)
			return false;
		unread.append(chunk[0..length]);
	}
}

/// Agents built before the rename to avernum-agent.dll listen on another pipe.
/// Loading the new agent beside one would hook the game twice, so the older
/// agent is unloaded first, through the same protocol.
fn unloadOlderAgent(process: windows.DWORD, failure: *Failure) bool {
	var name_buffer: [64]u8 = undefined;
	var last_error: windows.DWORD = 0;
	const name = common.protocol.olderPipeName(&name_buffer, process);
	const older = openPipeNamed(name, 0, &last_error) orelse {
		if (last_error != windows.ERROR_PIPE_BUSY)
			return true;
		failure.set("an agent from before avernum-agent.dll is loaded in the game and another MCP server is connected to it; " ++
			"disconnect that server or restart the game", .{});
		return false;
	};
	var reply: [256]u8 = undefined;
	var length: usize = 0;
	var count: windows.DWORD = 0;
	const unload = "{\"op\":\"unload\"}\n";

	_ = windows.WriteFile(older, unload, unload.len, &count, null);
	while (length < reply.len and std.mem.findScalar(u8, reply[0..length], '\n') == null) {
		if (windows.ReadFile(older, reply[length..].ptr, @intCast(reply.len - length), &count, null) == 0 or count == 0)
			break;
		length += count;
	}
	_ = windows.CloseHandle(older);
	if (std.mem.find(u8, reply[0..length], "\"unloaded\"") == null) {
		failure.set("the agent from before avernum-agent.dll didn't unload: {s}", .{reply[0..length]});
		return false;
	}
	// Its pipe closes as it unloads.
	const start = windows.GetTickCount();
	while (windows.GetTickCount() -% start < 3000) : (windows.Sleep(50)) {
		const handle = openPipeNamed(name, 0, &last_error) orelse {
			if (last_error == windows.ERROR_FILE_NOT_FOUND)
				break;
			continue;
		};
		_ = windows.CloseHandle(handle);
	}
	return true;
}

/// Keeps other servers from loading the agent into the game until unlockLoading, since two copies would hook the game
/// twice. The server's thread can lock it again meanwhile, as reload does through connect.
fn lockLoading(process: windows.DWORD, failure: *Failure) ?windows.HANDLE {
	var name_buffer: Path = undefined;
	var wide_buffer: WidePath = undefined;
	const mutex = windows.CreateMutexW(null, 0, wide(path(&name_buffer, "Local\\avernum-agent-loading-{d}", .{process}), &wide_buffer)) orelse {
		failure.set("can't make the lock for loading the agent (Windows error {d})", .{windows.GetLastError()});
		return null;
	};

	switch (windows.WaitForSingleObject(mutex, 30000)) {
		// A server that exited while it had the lock leaves it abandoned.
		windows.WAIT_OBJECT_0, windows.WAIT_ABANDONED => return mutex,
		else => {
			_ = windows.CloseHandle(mutex);
			failure.set("another MCP server is still loading the agent into the game", .{});
			return null;
		},
	}
}

fn unlockLoading(mutex: windows.HANDLE) void {
	_ = windows.ReleaseMutex(mutex);
	_ = windows.CloseHandle(mutex);
}

/// Opens the pipe to the agent in the game's process, after loading the agent if the game has none.
fn openAgent(process: windows.DWORD, failure: *Failure) ?windows.HANDLE {
	var last_error: windows.DWORD = 0;

	if (openPipe(process, 200, &last_error)) |handle|
		return handle;
	// The pipe is busy while another server reloads the agent, which this waits for.
	const loading = lockLoading(process, failure) orelse return null;
	defer unlockLoading(loading);

	// Another server may have loaded the agent meanwhile. While several servers connect at once, its pipe is busy for
	// a moment at a time.
	if (openPipe(process, if (last_error == windows.ERROR_PIPE_BUSY) 1000 else 200, &last_error)) |handle|
		return handle;
	if (last_error == windows.ERROR_PIPE_BUSY) {
		failure.set("another MCP server is connected to the game's agent, an older build that takes one server at a time; " ++
			"call reload_agent from that server, or restart the game", .{});
		return null;
	}
	if (!unloadOlderAgent(process, failure) or !inject(process, failure))
		return null;
	if (openPipe(process, 5000, &last_error)) |handle|
		return handle;
	failure.set("the agent was loaded into the game but its pipe didn't open", .{});
	return null;
}

/// Connects to the agent, loading it into the game first if needed, and in place of an agent with another protocol
/// version that no other server is connected to.
fn connect(game: *const Game, failure: *Failure) bool {
	if (pipe != null)
		return true;
	const process = findGame(game) orelse {
		if (pinned) |kept|
			failure.set("{s} in process {d} isn't running; launch starts it again, or keeps the server to another game", .{ game.title, kept })
		else
			failure.set("{s} isn't running; start it with the launch tool", .{game.title});
		return false;
	};
	pipe_process = process;
	pipe = openAgent(process, failure) orelse return false;
	var line: json.Buffer = .{};
	defer line.free();
	var ok = writeLine("{\"op\":\"hello\"}") and readLine(&line);
	if (ok and std.mem.find(u8, line.items(), "\"agent\"") == null) {
		failure.set("the agent can't run in this game: {s}", .{line.items()});
		ok = false;
	}
	if (!ok) {
		if (failure.length == 0)
			failure.set("the agent didn't answer", .{});
		disconnect();
		return false;
	}
	var hello: json.Json = undefined;
	var tokens: [32]json.Token = undefined;
	if (reloading or hello.parse(line.items(), &tokens) < 0 or hello.int(hello.get(0, "protocol"), 0) == common.protocol.version)
		return true;
	// Agents that don't say how many servers are connected took one at a time.
	if (hello.int(hello.get(0, "servers"), 1) > 1)
		return true;
	// If the agent can't unload now, the connection to it stays open and the server uses that agent.
	_ = reload(game, failure);
	return pipe != null;
}

/// Sends a request to the agent and reads its response, loading the agent into the game first if needed.
pub fn request(game: *const Game, text: []const u8, response: *json.Buffer, failure: *Failure) bool {
	failure.length = 0;
	for (0..2) |_| {
		if (!connect(game, failure))
			return false;
		if (writeLine(text) and readLine(response))
			return true;
		// The game or the agent went away; the second attempt connects again.
		disconnect();
	}
	failure.set("lost the connection to the game's agent", .{});
	return false;
}

/// Starts the game from executable, or takes the game running from there, and keeps the server to its process.
/// Returns the process id.
pub fn launch(game: *const Game, executable: []const u8, failure: *Failure) ?windows.DWORD {
	var full_buffer: WidePath = undefined;
	const full = fullPath(executable, &full_buffer) orelse {
		failure.set("{s} isn't a path to the game", .{executable});
		return null;
	};
	if (pinned) |process| {
		if (windowOf(game, process) != null and samePath(pinned_executable[0..pinned_executable_length], full))
			return process;
	}
	if (windowFrom(game, full)) |window| {
		pinProcess(windowProcess(window), null);
		return pinned;
	}
	// The game finds its Data folder through the working directory.
	var folder_buffer: WidePath = undefined;
	const slash = std.mem.findScalarLast(u16, full, '\\') orelse full.len;
	@memcpy(folder_buffer[0..slash], full[0..slash]);
	folder_buffer[slash] = 0;
	var startup: windows.STARTUPINFOW = .{};
	var process: windows.PROCESS_INFORMATION = undefined;

	if (windows.CreateProcessW(full.ptr, null, null, null, 0, 0, null, folder_buffer[0..slash :0].ptr, &startup, &process) == 0) {
		failure.set("can't start {s} (Windows error {d})", .{ executable, windows.GetLastError() });
		return null;
	}
	_ = windows.CloseHandle(process.thread);
	pinProcess(process.process_id, process.process);
	const start = windows.GetTickCount();
	while (windows.GetTickCount() -% start < 30000) : (windows.Sleep(200)) {
		if (windowOf(game, process.process_id)) |window| {
			if (windows.IsWindowVisible(window) != 0)
				return process.process_id;
		}
	}
	failure.set("the game started in process {d}, but its window didn't appear within 30 seconds", .{process.process_id});
	return null;
}

/// Keeps the server to the game running in process. Fails, keeping to the game before, when no game window belongs to
/// that process.
pub fn attach(game: *const Game, process: windows.DWORD, failure: *Failure) bool {
	if (windowOf(game, process) == null) {
		failure.set("no {s} window belongs to process {d}", .{ game.title, process });
		return false;
	}
	pinProcess(process, null);
	return true;
}

/// Unloads the agent from the game and loads the agent DLL next to this executable instead. Other servers lose their
/// connection to the old agent, and connect to the new one at their next request.
pub fn reload(game: *const Game, failure: *Failure) bool {
	const process = findGame(game) orelse 0;
	var last_error: windows.DWORD = 0;

	failure.length = 0;
	// So that none of them loads an agent of its own between the two.
	const loading = lockLoading(process, failure) orelse return false;
	defer unlockLoading(loading);
	reloading = true;
	defer reloading = false;
	var line: json.Buffer = .{};
	defer line.free();
	if (!request(game, "{\"op\":\"unload\"}", &line, failure))
		return false;
	if (std.mem.find(u8, line.items(), "\"unloaded\"") == null) {
		failure.set("the agent didn't unload: {s}", .{line.items()});
		return false;
	}
	disconnect();
	// The old agent's pipe closes as it unloads.
	const start = windows.GetTickCount();
	while (windows.GetTickCount() -% start < 3000) : (windows.Sleep(50)) {
		const handle = openPipe(process, 0, &last_error);

		if (handle == null and last_error == windows.ERROR_FILE_NOT_FOUND)
			break;
		if (handle) |opened|
			_ = windows.CloseHandle(opened);
	}
	failure.length = 0;
	return connect(game, failure);
}
