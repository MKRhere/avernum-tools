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

/// The game's main window, by its class and, where other games share the class, its title.
pub fn gameWindow(game: *const Game) ?windows.HWND {
	const title: ?[*:0]const u8 = if (game.window_title) |text| text.ptr else null;
	return windows.FindWindowA(game.window_class, title);
}

fn findGame(game: *const Game) ?windows.DWORD {
	const window = gameWindow(game) orelse return null;
	var process: windows.DWORD = 0;

	_ = windows.GetWindowThreadProcessId(window, &process);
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

	while (true) {
		const handle = windows.CreateFileA(name, windows.GENERIC_READ | windows.GENERIC_WRITE, 0, null, windows.OPEN_EXISTING, 0, null);

		if (handle != windows.INVALID_HANDLE_VALUE)
			return handle;
		last_error.* = windows.GetLastError();
		if (windows.GetTickCount() -% start >= timeout)
			return null;
		if (last_error.* == windows.ERROR_PIPE_BUSY)
			_ = windows.WaitNamedPipeA(name, 500)
		else
			windows.Sleep(50);
	}
}

/// The folder of this executable, with a trailing backslash.
fn programFolder(buffer: *[windows.MAX_PATH]u8) []const u8 {
	const length = windows.GetModuleFileNameA(null, buffer, windows.MAX_PATH);
	const executable = buffer[0..length];
	const slash = std.mem.findScalarLast(u8, executable, '\\') orelse return executable[0..0];
	return executable[0 .. slash + 1];
}

/// Formats a path with a terminating zero; paths that don't fit in MAX_PATH come out empty and fail when used.
fn path(buffer: *[windows.MAX_PATH]u8, comptime format: []const u8, arguments: anytype) [:0]const u8 {
	const text = std.fmt.bufPrint(buffer[0 .. buffer.len - 1], format, arguments) catch buffer[0..0];
	buffer[text.len] = 0;
	return buffer[0..text.len :0];
}

/// Copies the agent DLL to a new file for this load, so that the game holds
/// that copy open and the build can replace avernum-agent.dll.
fn copyAgent(process: windows.DWORD, copy: *[windows.MAX_PATH]u8, failure: *Failure) ?[:0]const u8 {
	var folder_buffer: [windows.MAX_PATH]u8 = undefined;
	var source_buffer: [windows.MAX_PATH]u8 = undefined;
	var pattern_buffer: [windows.MAX_PATH]u8 = undefined;
	const folder = programFolder(&folder_buffer);
	const source = path(&source_buffer, "{s}avernum-agent.dll", .{folder});

	_ = windows.CreateDirectoryA(path(&pattern_buffer, "{s}loaded", .{folder}), null);
	// Copies that no game holds open any more.
	var found: windows.WIN32_FIND_DATAA = undefined;
	const search = windows.FindFirstFileA(path(&pattern_buffer, "{s}loaded\\avernum-agent-*.dll", .{folder}), &found);
	if (search != windows.INVALID_HANDLE_VALUE) {
		while (true) {
			var old_buffer: [windows.MAX_PATH]u8 = undefined;
			const name = std.mem.sliceTo(&found.file_name, 0);

			_ = windows.DeleteFileA(path(&old_buffer, "{s}loaded\\{s}", .{ folder, name }));
			if (windows.FindNextFileA(search, &found) == 0)
				break;
		}
		_ = windows.FindClose(search);
	}
	const destination = path(copy, "{s}loaded\\avernum-agent-{d}-{d}.dll", .{ folder, process, windows.GetTickCount() });
	if (windows.CopyFileA(source, destination, 0) == 0) {
		failure.set("can't copy {s}", .{source});
		return null;
	}
	return destination;
}

/// Loads the agent into the game: LoadLibraryA runs in a thread created in the game process.
fn inject(process: windows.DWORD, failure: *Failure) bool {
	var copy_buffer: [windows.MAX_PATH]u8 = undefined;
	const copy = copyAgent(process, &copy_buffer, failure) orelse return false;
	const kernel32 = windows.GetModuleHandleA("kernel32.dll").?;
	const load_library = windows.GetProcAddress(kernel32, "LoadLibraryA").?;
	const handle = windows.OpenProcess(windows.PROCESS_CREATE_THREAD | windows.PROCESS_QUERY_INFORMATION | windows.PROCESS_VM_OPERATION |
		windows.PROCESS_VM_WRITE | windows.PROCESS_VM_READ, 0, process) orelse {
		failure.set("can't open the game process", .{});
		return false;
	};
	defer _ = windows.CloseHandle(handle);
	var code: windows.DWORD = 0;

	const size = copy.len + 1;
	if (windows.VirtualAllocEx(handle, null, size, windows.MEM_COMMIT | windows.MEM_RESERVE, windows.PAGE_READWRITE)) |remote| {
		defer _ = windows.VirtualFreeEx(handle, remote, 0, windows.MEM_RELEASE);
		if (windows.WriteProcessMemory(handle, remote, @ptrCast(copy.ptr), size, null) != 0) {
			if (windows.CreateRemoteThread(handle, null, 0, @ptrCast(load_library), remote, 0, null)) |thread| {
				_ = windows.WaitForSingleObject(thread, 10000);
				_ = windows.GetExitCodeThread(thread, &code);
				_ = windows.CloseHandle(thread);
			}
		}
	}
	if (code == 0) {
		failure.set("LoadLibraryA failed in the game process for {s}", .{copy});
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

fn connect(game: *const Game, failure: *Failure) bool {
	var last_error: windows.DWORD = 0;

	if (pipe != null)
		return true;
	const process = findGame(game) orelse {
		failure.set("{s} isn't running; start it with the launch tool", .{game.title});
		return false;
	};
	pipe = openPipe(process, 200, &last_error);
	if (pipe == null and last_error == windows.ERROR_PIPE_BUSY) {
		failure.set("another MCP server is connected to the game's agent", .{});
		return false;
	}
	if (pipe == null) {
		if (!unloadOlderAgent(process, failure) or !inject(process, failure))
			return false;
		pipe = openPipe(process, 5000, &last_error);
	}
	if (pipe == null) {
		failure.set("the agent was loaded into the game but its pipe didn't open", .{});
		return false;
	}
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
	}
	return ok;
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

pub fn launch(game: *const Game, executable: []const u8, failure: *Failure) bool {
	if (findGame(game) != null)
		return true;
	var path_buffer: [windows.MAX_PATH]u8 = undefined;
	var folder_buffer: [windows.MAX_PATH]u8 = undefined;
	const executable_path = path(&path_buffer, "{s}", .{executable});
	std.mem.replaceScalar(u8, path_buffer[0..executable_path.len], '/', '\\');
	// The game finds its Data folder through the working directory.
	const folder: ?[*:0]const u8 = if (std.mem.findScalarLast(u8, executable_path, '\\')) |slash|
		path(&folder_buffer, "{s}", .{executable_path[0..slash]})
	else
		null;
	var startup: windows.STARTUPINFOA = .{};
	var process: windows.PROCESS_INFORMATION = undefined;

	if (windows.CreateProcessA(executable_path, null, null, null, 0, 0, null, folder, &startup, &process) == 0) {
		failure.set("can't start {s} (Windows error {d})", .{ executable_path, windows.GetLastError() });
		return false;
	}
	_ = windows.CloseHandle(process.thread);
	_ = windows.CloseHandle(process.process);
	const start = windows.GetTickCount();
	while (windows.GetTickCount() -% start < 30000) : (windows.Sleep(200)) {
		if (gameWindow(game)) |window| {
			if (windows.IsWindowVisible(window) != 0)
				return true;
		}
	}
	failure.set("the game started but its window didn't appear within 30 seconds", .{});
	return false;
}

/// Unloads the agent from the game and loads the agent DLL next to this executable instead.
pub fn reload(game: *const Game, failure: *Failure) bool {
	const process = findGame(game) orelse 0;
	var last_error: windows.DWORD = 0;

	failure.length = 0;
	if (pipe != null or connect(game, failure)) {
		var line: json.Buffer = .{};
		defer line.free();

		if (!writeLine("{\"op\":\"unload\"}") or !readLine(&line) or std.mem.find(u8, line.items(), "\"unloaded\"") == null) {
			failure.set("the agent didn't unload: {s}", .{line.items()});
			disconnect();
			return false;
		}
		disconnect();
	}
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
