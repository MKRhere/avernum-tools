//! The agent's core, which works the same in every game: the named pipes to the
//! MCP servers, handing each request to the game's thread, and running it there
//! as an action, one step at a time.
//!
//! An MCP server loads the agent into the running game with LoadLibraryW. Each
//! server that connects gets a pipe and a thread of its own, which hands its
//! requests to the game's thread, one server's at a time. There a request runs
//! on the turns that the game's backend gives it. Each game has a backend, in C
//! against core.h or in Zig, which puts in the hooks that give the core its
//! turns and does each request's work.

const std = @import("std");
const common = @import("common");
const json = common.json;
const protocol = common.protocol;
const windows = common.windows;

/// Inside the game there is nowhere to show a panic's message, and the default handler's stack traces add over 300 KB.
pub const panic = std.debug.no_panic;

comptime {
	// The backends' C code uses the JSON functions through json.h, the text conversions through text.h, and the hooks
	// through hook.h.
	_ = json;
	_ = common.text;
	_ = common.hook;
}

const max_tokens = 2048;
/// How long the pipe waits for the game to finish a request before it gives up on it.
const request_timeout = 60000;

pub const StepResult = enum(c_int) {
	wait,
	done,
};

/// One request, as core.h declares it. The core calls step on the game's
/// thread when the request starts and then on each of its turns, until step
/// returns done. The step writes the response members to out.
pub const Action = extern struct {
	step: ?*const fn (*Action) callconv(.c) StepResult,
	request: *const json.Json,
	out: *json.Writer,
	stage: c_int,
	count: c_int,
	limit: c_int,
	values: [16]c_int,
	text: [256]u8,
	start_time: u32,
	/// The log line the game was going to write next when the action started.
	log_start: c_uint,
};

/// What a game's backend provides, as core.h declares it.
pub const Backend = extern struct {
	/// Why the agent can't run in this build of the game, or null; called first, on a pipe thread.
	check: *const fn () callconv(.c) ?[*:0]const u8,
	/// Puts in the hooks through which the game's thread calls agent_turn; called once, on a pipe thread.
	start: *const fn () callconv(.c) void,
	/// Makes the game's thread come to the backend's hook soon; called on any pipe thread.
	wake: *const fn () callconv(.c) void,
	/// Sets up the action for its request. Returns 0 after writing "error" for an unknown or invalid request.
	begin: *const fn (*Action) callconv(.c) c_int,
};

extern const avernum3_backend: Backend;
const avernum5 = @import("avernum5/backend.zig");

var module: windows.HMODULE = undefined;
var backend: ?*const Backend = null;
/// Keeps two pipe threads from putting in the backend's hooks at once, or one from putting them in while another unloads the agent.
var start_lock: windows.CRITICAL_SECTION = undefined;
/// Whether the backend has put in its hooks.
var started = false;

/// How many servers are connected.
var servers: u32 = 0;

/// Signalled while no pipe thread uses the game's thread. A pipe thread waits
/// for it before it leaves a request for the game, or unloads the agent, and
/// signals it again afterwards.
var turn: windows.HANDLE = undefined;
// Requests pass from the pipe thread whose turn it is to the game thread through these, under lock.
var lock: windows.CRITICAL_SECTION = undefined;
/// The request, until the game thread has finished it.
var pending_request: ?[:0]u8 = null;
var request_taken = false;
/// The pipe stopped waiting; the game thread discards the response.
var request_abandoned = false;
var response: json.Buffer = .{};
var response_ready: windows.HANDLE = undefined;

// Unloading: the game thread takes out the backend's hooks and then stops
// entering them, and then every pipe thread closes its pipe and ends.
var unload_requested: bool = false;
var hook_released: windows.HANDLE = undefined;
/// Signalled once the hooks are out, for the pipe threads to end.
var stopping: windows.HANDLE = undefined;

// Events, which the backend records on the game thread and the pipe threads
// answer the events request with, pass under a lock of their own, so that
// recording never waits for a response being written to a pipe.
const event_capacity = 256;
/// The most events one response carries; the server asks again for the rest.
const events_per_response = 64;
var events_lock: windows.CRITICAL_SECTION = undefined;
/// Event n, counted from 0 since the agent was loaded, is events[n % event_capacity].
var events: [event_capacity]json.Buffer = @splat(.{});
var event_count: u32 = 0;
/// The state the backend last wrote, or empty.
var snapshot: json.Buffer = .{};
/// Tells the server that this load of the agent counts its events from 0 again.
var load_time: u32 = 0;
// The event or snapshot the game thread is writing.
var record_buffer: json.Buffer = .{};
var record_writer: json.Writer = undefined;

// Game thread state.
var current: Action = undefined;
var action_running = false;
var out_buffer: json.Buffer = .{};
var out: json.Writer = undefined;
var request: json.Json = undefined;
var tokens: [max_tokens]json.Token = undefined;
var request_text: ?[:0]u8 = null;

const allocator = std.heap.c_allocator;

pub export fn fail(action: *Action, message: [*:0]const u8) void {
	action.out.key("error");
	action.out.string(std.mem.span(message));
}

/// Reads an integer member of the request; returns fallback if it is absent.
pub export fn request_int(action: *Action, key: [*:0]const u8, fallback: c_int) c_int {
	return action.request.int(action.request.get(0, std.mem.span(key)), fallback);
}

export fn import_slot(library: [*:0]const u8, function: [*:0]const u8) ?*usize {
	return common.image.importSlot(std.mem.span(library), .{ .name = std.mem.span(function) });
}

/// Replaces an import of the game and returns what was there.
export fn replace_import(library: [*:0]const u8, function: [*:0]const u8, replacement: usize) usize {
	return common.image.replaceImport(std.mem.span(library), .{ .name = std.mem.span(function) }, replacement);
}

/// Overwrites the game's code.
export fn write_code(address: [*]u8, bytes: [*]const u8, size: usize) void {
	var protection: windows.DWORD = undefined;

	_ = windows.VirtualProtect(address, size, windows.PAGE_EXECUTE_READWRITE, &protection);
	@memcpy(address[0..size], bytes[0..size]);
	_ = windows.VirtualProtect(address, size, protection, &protection);
	_ = windows.FlushInstructionCache(windows.GetCurrentProcess(), address, size);
}

/// Takes the request that a pipe thread left, if any.
fn takeRequest() ?[:0]u8 {
	windows.EnterCriticalSection(&lock);
	defer windows.LeaveCriticalSection(&lock);
	if (pending_request == null or request_taken)
		return null;
	request_taken = true;
	return pending_request;
}

fn finishRequest() void {
	out.objectEnd();
	action_running = false;
	windows.EnterCriticalSection(&lock);
	if (!request_abandoned) {
		response.clear();
		response.append(out_buffer.items());
		_ = windows.SetEvent(response_ready);
	}
	request_abandoned = false;
	pending_request = null;
	request_taken = false;
	windows.LeaveCriticalSection(&lock);
	if (request_text) |text|
		allocator.free(text);
	request_text = null;
}

/// The backend's hook calls this on the game's thread whenever the game is in a
/// consistent state: it takes the next request, or runs the next step of the
/// current one.
pub export fn agent_turn() void {
	if (!action_running) {
		const text = takeRequest() orelse return;

		request_text = text;
		out_buffer.clear();
		out = json.Writer.init(&out_buffer);
		out.objectBegin();
		if (request.parse(text, &tokens) < 0 or tokens[0].type != .object) {
			out.key("error");
			out.string("the request is not a JSON object");
			finishRequest();
			return;
		}
		current = .{
			.step = null,
			.request = &request,
			.out = &out,
			.stage = 0,
			.count = 0,
			.limit = 0,
			.values = @splat(0),
			.text = @splat(0),
			.start_time = windows.GetTickCount(),
			.log_start = 0,
		};
		if (backend.?.begin(&current) == 0) {
			finishRequest();
			return;
		}
		action_running = true;
	}
	if (current.step.?(&current) == .done)
		finishRequest();
}

/// Whether a server asked the agent to unload. The backend's hook then takes
/// out its hooks and calls agent_released once nothing of the agent's runs on
/// the game's thread any more.
pub export fn agent_unloading() c_int {
	return @intFromBool(@atomicLoad(bool, &unload_requested, .seq_cst));
}

pub export fn agent_released() void {
	_ = windows.SetEvent(hook_released);
}

/// Starts an event of a kind on the game thread; the backend writes the
/// event's other members to the writer and then calls event_end.
pub export fn event_begin(kind: [*:0]const u8) *json.Writer {
	record_buffer.clear();
	record_writer = json.Writer.init(&record_buffer);
	record_writer.objectBegin();
	record_writer.key("kind");
	record_writer.string(std.mem.span(kind));
	return &record_writer;
}

pub export fn event_end() void {
	record_writer.objectEnd();
	windows.EnterCriticalSection(&events_lock);
	defer windows.LeaveCriticalSection(&events_lock);
	const slot = &events[event_count % event_capacity];
	slot.clear();
	slot.append(record_buffer.items());
	event_count += 1;
}

/// Starts the state that the events request returns, as an object's members.
pub export fn snapshot_begin() *json.Writer {
	record_buffer.clear();
	record_writer = json.Writer.init(&record_buffer);
	record_writer.objectBegin();
	return &record_writer;
}

pub export fn snapshot_end() void {
	record_writer.objectEnd();
	windows.EnterCriticalSection(&events_lock);
	defer windows.LeaveCriticalSection(&events_lock);
	snapshot.clear();
	snapshot.append(record_buffer.items());
}

/// Answers the events request on the pipe thread, without the game's thread:
/// the events from number since, or none if since is absent or negative, and
/// the latest state. next is the number to ask from next time, which each
/// server keeps for itself; missed counts the events since that were replaced
/// before it asked for them.
fn writeEvents(connection: *const Connection, text: []const u8) void {
	var parsed: json.Json = undefined;
	var parsed_tokens: [16]json.Token = undefined;
	var line: json.Buffer = .{};
	defer line.free();
	var writer = json.Writer.init(&line);
	const since: c_int = if (parsed.parse(text, &parsed_tokens) > 0) parsed.int(parsed.get(0, "since"), -1) else -1;

	windows.EnterCriticalSection(&events_lock);
	const oldest = event_count -| event_capacity;
	var first = if (since < 0) event_count else @min(@as(u32, @intCast(since)), event_count);
	writer.objectBegin();
	writer.key("instance");
	writer.int(load_time);
	if (first < oldest) {
		writer.key("missed");
		writer.int(oldest - first);
		first = oldest;
	}
	const last = @min(event_count, first + events_per_response);
	writer.key("next");
	writer.int(last);
	writer.key("events");
	writer.arrayBegin();
	for (first..last) |number|
		writer.raw(events[number % event_capacity].items());
	writer.arrayEnd();
	writer.key("now");
	if (snapshot.length > 0)
		writer.raw(snapshot.items())
	else
		writer.@"null"();
	writer.objectEnd();
	windows.LeaveCriticalSection(&events_lock);
	connection.writeLine(line.items());
}

/// Waits for handle, or returns false once the agent is unloading.
fn waitFor(handle: windows.HANDLE) bool {
	const handles = [_]windows.HANDLE{ stopping, handle };

	return windows.WaitForMultipleObjects(handles.len, &handles, 0, windows.INFINITE) == windows.WAIT_OBJECT_0 + 1;
}

/// The agent's end of a pipe that one server connects to. Its calls on the
/// pipe are overlapped, so that a pipe thread waiting in one can still end when
/// the agent unloads.
const Connection = struct {
	pipe: windows.HANDLE,
	/// Signalled when the call under way on the pipe ends.
	ended: windows.HANDLE,

	/// Makes a pipe for the next server. flags is FILE_FLAG_FIRST_PIPE_INSTANCE to fail if the pipe's name is taken, or 0.
	fn open(flags: windows.DWORD) ?*Connection {
		var name_buffer: [64]u8 = undefined;
		var wide_name: [64]u16 = undefined;
		const name = common.text.toWide(protocol.pipeName(&name_buffer, windows.GetCurrentProcessId()), &wide_name);
		const ended = windows.CreateEventW(null, 1, 0, null) orelse return null;
		const pipe = windows.CreateNamedPipeW(name, windows.PIPE_ACCESS_DUPLEX | windows.FILE_FLAG_OVERLAPPED | flags,
			windows.PIPE_TYPE_BYTE | windows.PIPE_READMODE_BYTE | windows.PIPE_WAIT | windows.PIPE_REJECT_REMOTE_CLIENTS,
			windows.PIPE_UNLIMITED_INSTANCES, 1 << 16, 1 << 16, 0, null);

		if (pipe == windows.INVALID_HANDLE_VALUE) {
			_ = windows.CloseHandle(ended);
			return null;
		}
		const connection = allocator.create(Connection) catch @panic("out of memory");
		connection.* = .{ .pipe = pipe, .ended = ended };
		return connection;
	}

	fn close(connection: *Connection) void {
		// The server reads the last response before the pipe goes.
		_ = windows.FlushFileBuffers(connection.pipe);
		// Without this, the pipe's name would last until the server closes its end too.
		_ = windows.DisconnectNamedPipe(connection.pipe);
		_ = windows.CloseHandle(connection.pipe);
		_ = windows.CloseHandle(connection.ended);
		allocator.destroy(connection);
	}

	/// Waits for the call that was made on the pipe to end. result is what the call returned. Returns how many bytes
	/// it moved, or null if it failed or the agent is unloading.
	fn finish(connection: *const Connection, result: windows.BOOL, overlapped: *windows.OVERLAPPED) ?windows.DWORD {
		var count: windows.DWORD = 0;

		if (result == 0) {
			if (windows.GetLastError() != windows.ERROR_IO_PENDING)
				return null;
			if (!waitFor(connection.ended))
				_ = windows.CancelIoEx(connection.pipe, overlapped);
		}
		// A cancelled call uses overlapped and its buffer until it has ended, so this waits for that too.
		return if (windows.GetOverlappedResult(connection.pipe, overlapped, &count, 1) != 0) count else null;
	}

	/// Waits for a server to connect. Returns false if that failed or the agent is unloading.
	fn accept(connection: *const Connection) bool {
		var overlapped: windows.OVERLAPPED = .{ .event = connection.ended };
		const result = windows.ConnectNamedPipe(connection.pipe, &overlapped);

		if (result == 0 and windows.GetLastError() == windows.ERROR_PIPE_CONNECTED)
			return true;
		return connection.finish(result, &overlapped) != null;
	}

	/// Reads what has arrived, or null once the server has gone or the agent is unloading.
	fn read(connection: *const Connection, buffer: []u8) ?[]const u8 {
		var overlapped: windows.OVERLAPPED = .{ .event = connection.ended };
		const result = windows.ReadFile(connection.pipe, buffer.ptr, @intCast(buffer.len), null, &overlapped);
		const length = connection.finish(result, &overlapped) orelse return null;

		return if (length != 0) buffer[0..length] else null;
	}

	fn writeLine(connection: *const Connection, text: []const u8) void {
		for ([_][]const u8{ text, "\n" }) |part| {
			var overlapped: windows.OVERLAPPED = .{ .event = connection.ended };
			const result = windows.WriteFile(connection.pipe, part.ptr, @intCast(part.len), null, &overlapped);

			if (connection.finish(result, &overlapped) == null)
				return;
		}
	}

	fn writeError(connection: *const Connection, message: []const u8) void {
		var line: json.Buffer = .{};
		defer line.free();

		line.append("{\"error\":");
		line.jsonString(message);
		line.append("}");
		connection.writeLine(line.items());
	}

	/// Whether the server still has its end open.
	fn isOpen(connection: *const Connection) bool {
		return windows.PeekNamedPipe(connection.pipe, null, 0, null, null, null) != 0;
	}
};

/// Takes out the backend's hooks for good. Returns false, leaving them in, if the game thread didn't let go of them.
fn unhook() bool {
	windows.EnterCriticalSection(&start_lock);
	defer windows.LeaveCriticalSection(&start_lock);
	@atomicStore(bool, &unload_requested, true, .seq_cst);
	if (!started)
		return true;
	backend.?.wake();
	if (windows.WaitForSingleObject(hook_released, 5000) == windows.WAIT_OBJECT_0)
		return true;
	@atomicStore(bool, &unload_requested, false, .seq_cst);
	return false;
}

/// Answers a request to unload the agent, once the other servers' requests before it are done.
fn unload(connection: *const Connection) void {
	if (!waitFor(turn))
		return;
	if (!unhook()) {
		_ = windows.SetEvent(turn);
		connection.writeError("the game didn't return to its message loop, so the agent can't unload safely");
		return;
	}
	connection.writeLine("{\"unloaded\":true}");
	// The turn stays taken, so requests that wait for one end here, and their servers send them to the next agent.
	_ = windows.SetEvent(stopping);
}

/// Runs a request on the game's thread once it is this server's turn, and writes the response.
fn runRequest(connection: *const Connection, text: [:0]u8) void {
	if (!waitFor(turn)) {
		allocator.free(text);
		return;
	}
	// A server that has gone while its request waited, such as a command stopped with Ctrl+C, no longer wants it done.
	if (!connection.isOpen()) {
		_ = windows.SetEvent(turn);
		allocator.free(text);
		return;
	}
	var reply: json.Buffer = .{};
	defer reply.free();
	const failure = runInGame(text, &reply);

	// Before the write, which could wait for the server to read.
	_ = windows.SetEvent(turn);
	if (failure) |message|
		connection.writeError(message)
	else
		connection.writeLine(reply.items());
}

/// Hands a request to the game thread and moves its response into reply, or returns why there is none.
fn runInGame(text: [:0]u8, reply: *json.Buffer) ?[]const u8 {
	windows.EnterCriticalSection(&lock);
	if (pending_request != null) {
		windows.LeaveCriticalSection(&lock);
		allocator.free(text);
		return "an earlier request is still running";
	}
	pending_request = text;
	request_taken = false;
	request_abandoned = false;
	_ = windows.ResetEvent(response_ready);
	windows.LeaveCriticalSection(&lock);

	backend.?.wake();
	_ = windows.WaitForSingleObject(response_ready, request_timeout);

	windows.EnterCriticalSection(&lock);
	defer windows.LeaveCriticalSection(&lock);
	// The game thread may have finished it just after the wait gave up.
	if (pending_request == null) {
		std.mem.swap(json.Buffer, reply, &response);
		return null;
	}
	if (!request_taken) {
		pending_request = null;
		allocator.free(text);
		return "the game didn't wait for input within 60 seconds; it may be showing an animation or a cutscene";
	}
	request_abandoned = true;
	return "the game didn't finish the request within 60 seconds";
}

fn contains(text: []const u8, part: []const u8) bool {
	return std.mem.find(u8, text, part) != null;
}

/// The backend for the game this process runs, or the reason there is none.
fn findBackend() union(enum) { found: *const Backend, missing: []const u8 } {
	return switch (common.games.identify()) {
		.avernum_1 => .{ .missing = "the agent doesn't play Avernum 1" },
		.avernum_2 => .{ .missing = "the agent doesn't play Avernum 2" },
		.avernum_3 => .{ .found = &avernum3_backend },
		.avernum_4 => .{ .missing = "the agent doesn't play Avernum 4" },
		.avernum_5 => .{ .found = &avernum5.backend },
		.avernum_6 => .{ .missing = "the agent doesn't play Avernum 6" },
		.blades => .{ .missing = "the agent doesn't play Blades of Avernum" },
		.unknown => .{ .missing = "this is not an Avernum game that the agent knows" },
	};
}

/// Starts the backend if it hasn't started, and returns why it can't, or null.
/// The server may load the agent while the game is still starting, so a
/// request that finds the backend not started tries again.
fn start() ?[]const u8 {
	windows.EnterCriticalSection(&start_lock);
	defer windows.LeaveCriticalSection(&start_lock);
	// Once the agent unloads, a request waits for a turn that doesn't come, until its connection closes.
	if (started or agent_unloading() != 0)
		return null;
	switch (findBackend()) {
		.found => |found| {
			backend = found;
			if (found.check()) |message|
				return std.mem.span(message);
		},
		.missing => |message| return message,
	}
	backend.?.start();
	// The game thread may be waiting for input; this sends it round its loop into the backend's hook.
	backend.?.wake();
	started = true;
	return null;
}

/// Answers a server's requests until it disconnects or the agent unloads.
fn serve(connection: *const Connection) void {
	var line: json.Buffer = .{};
	defer line.free();
	var chunk: [4096]u8 = undefined;

	while (connection.read(&chunk)) |bytes| {
		line.append(bytes);
		while (std.mem.findScalar(u8, line.items(), '\n')) |size| {
			const text = allocator.allocSentinel(u8, size, 0) catch @panic("out of memory");
			const data = line.data.?;

			@memcpy(text, data[0..size]);
			std.mem.copyForwards(u8, data[0 .. line.length - size - 1], data[size + 1 .. line.length]);
			line.length -= size + 1;

			if (contains(text, "\"op\":\"unload\"")) {
				allocator.free(text);
				unload(connection);
			} else if (contains(text, "\"op\":\"hello\"")) {
				var hello: [128]u8 = undefined;

				connection.writeLine(std.fmt.bufPrint(&hello, "{{\"agent\":\"avernum-agent\",\"protocol\":{d},\"pid\":{d},\"servers\":{d}}}", .{
					protocol.version, windows.GetCurrentProcessId(), @atomicLoad(u32, &servers, .seq_cst),
				}) catch unreachable);
				allocator.free(text);
			} else if (start()) |message| {
				var reason: [256]u8 = undefined;

				connection.writeError(std.fmt.bufPrint(&reason, "the agent can't run in this game: {s}", .{message}) catch message);
				allocator.free(text);
			} else if (contains(text, "\"op\":\"events\"")) {
				writeEvents(connection, text);
				allocator.free(text);
			} else {
				runRequest(connection, text);
			}
		}
	}
}

/// Serves one connection. The thread holds the DLL loaded until it ends, since the agent may unload meanwhile.
fn connectionThread(parameter: ?*anyopaque) callconv(.winapi) windows.DWORD {
	const connection: *Connection = @ptrCast(@alignCast(parameter.?));

	_ = @atomicRmw(u32, &servers, .Add, 1, .seq_cst);
	serve(connection);
	_ = @atomicRmw(u32, &servers, .Sub, 1, .seq_cst);
	connection.close();
	windows.FreeLibraryAndExitThread(module, 0);
}

/// Waits for a server to connect and serves it on a thread of its own.
fn listen(connection: *Connection) void {
	var held: ?windows.HMODULE = null;

	if (connection.accept() and windows.GetModuleHandleExW(windows.GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, @ptrCast(module), &held) != 0) {
		if (windows.CreateThread(null, 0, &connectionThread, connection, 0, null)) |thread| {
			_ = windows.CloseHandle(thread);
			return;
		}
		_ = windows.FreeLibrary(module);
	}
	connection.close();
}

/// Takes each server's connection, from when the agent is loaded until it unloads.
fn listenerThread(_: ?*anyopaque) callconv(.winapi) windows.DWORD {
	// When another agent in this game has the pipe's name already, this one ends without putting in its hooks.
	if (Connection.open(windows.FILE_FLAG_FIRST_PIPE_INSTANCE)) |first| {
		_ = start();
		listen(first);
		while (windows.WaitForSingleObject(stopping, 0) != windows.WAIT_OBJECT_0) {
			if (Connection.open(0)) |connection|
				listen(connection)
			else
				_ = windows.WaitForSingleObject(stopping, 1000);
		}
	}
	windows.FreeLibraryAndExitThread(module, 0);
}

pub export fn DllMain(instance: windows.HINSTANCE, reason: windows.DWORD, reserved: ?*anyopaque) callconv(.winapi) windows.BOOL {
	_ = reserved;
	if (reason == windows.DLL_PROCESS_ATTACH) {
		module = instance;
		_ = windows.DisableThreadLibraryCalls(instance);
		windows.InitializeCriticalSection(&start_lock);
		windows.InitializeCriticalSection(&lock);
		windows.InitializeCriticalSection(&events_lock);
		load_time = windows.GetTickCount();
		// An auto-reset event, so that one waiting thread at a time gets the turn.
		turn = windows.CreateEventW(null, 0, 1, null) orelse return 0;
		response_ready = windows.CreateEventW(null, 1, 0, null) orelse return 0;
		hook_released = windows.CreateEventW(null, 1, 0, null) orelse return 0;
		stopping = windows.CreateEventW(null, 1, 0, null) orelse return 0;
		// The thread starts once the loader lock is released.
		const thread = windows.CreateThread(null, 0, &listenerThread, null, 0, null) orelse return 0;
		_ = windows.CloseHandle(thread);
	}
	return 1;
}
