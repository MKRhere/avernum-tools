//! avernum-mcp.exe: an MCP server over stdio for playing an Avernum game.
//! `--game 3` or `--game 5` chooses the game; each game has its own tools, and a
//! server serves one game. `--pid` and a process id keep the server to the game
//! in that process (agent.zig).
//!
//! Messages are JSON-RPC 2.0, one per line on stdin and stdout. A thread reads
//! stdin, so that the main thread can poll the game for a watch call that
//! waits (watch.zig) while it answers the other requests in turn.

const std = @import("std");
const common = @import("common");
const build_options = @import("build_options");
const json = common.json;
const windows = common.windows;
const avernum3 = @import("avernum3.zig");
const avernum5 = @import("avernum5.zig");
const tools = @import("tools.zig");
const watch = @import("watch.zig");
const Game = @import("game.zig").Game;

/// A panic stops the server without the default handler's stack traces, which add over 300 KB.
pub const panic = std.debug.no_panic;

const max_tokens = 4096;
const protocol_versions = [_][]const u8{ "2025-06-18", "2025-03-26", "2024-11-05" };

/// The games --game names, by their number; null for one the server doesn't support yet.
const games = [_]struct { number: []const u8, title: []const u8, game: ?*const Game }{
	.{ .number = "3", .title = "Avernum 3", .game = &avernum3.description },
	.{ .number = "5", .title = "Avernum 5", .game = &avernum5.description },
};

const usage = "usage: avernum-mcp.exe --game 3, or --game 5, and --pid with a process id to keep to that game's process\n";

var output: windows.HANDLE = undefined;
var tokens: [max_tokens]json.Token = undefined;

// What the input thread has read from stdin and the main thread hasn't taken yet, under lock.
var input_lock: windows.CRITICAL_SECTION = undefined;
var input_ready: windows.HANDLE = undefined;
var input_read: json.Buffer = .{};
var input_ended = false;

pub fn send(message: *const json.Buffer) void {
	var written: windows.DWORD = 0;
	const text = message.items();

	_ = windows.WriteFile(output, text.ptr, @intCast(text.len), &written, null);
	_ = windows.WriteFile(output, "\n", 1, &written, null);
}

/// An id as it was sent: a number, or a string with its quotes.
fn idText(request: *const json.Json, id: c_int) []const u8 {
	const token = request.tokens[@intCast(id)];
	const quoted: c_int = @intFromBool(token.type == .string);

	return request.text[@intCast(token.start - quoted)..@intCast(token.end + quoted)];
}

/// Starts a response: {"jsonrpc":"2.0","id":<id>,
fn beginResponse(out: *json.Writer, request: *const json.Json, id: c_int) void {
	out.objectBegin();
	out.key("jsonrpc");
	out.string("2.0");
	out.key("id");
	if (id >= 0)
		out.raw(idText(request, id))
	else
		out.@"null"();
}

/// Tells the client to fetch the tool list again, so that a client that acts on
/// it picks up a new build's tools. The server sends this whenever a client
/// connects and after reload_agent, whether or not the list changed. Claude
/// Code doesn't refresh a tool that a conversation has already loaded: it keeps
/// that definition until the conversation is compacted.
fn sendToolsChanged() void {
	var buffer: json.Buffer = .{};
	defer buffer.free();

	buffer.append("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/tools/list_changed\"}");
	send(&buffer);
}

fn sendError(request: *const json.Json, id: c_int, code: i64, message: []const u8) void {
	var buffer: json.Buffer = .{};
	defer buffer.free();
	var out = json.Writer.init(&buffer);

	beginResponse(&out, request, id);
	out.key("error");
	out.objectBegin();
	out.key("code");
	out.int(code);
	out.key("message");
	out.string(message);
	out.objectEnd();
	out.objectEnd();
	send(&buffer);
}

fn initialize(game: *const Game, request: *const json.Json, params: c_int, out: *json.Writer) void {
	const requested = request.get(params, "protocolVersion");
	var version = protocol_versions[0];

	for (protocol_versions) |supported| {
		if (request.equals(requested, supported))
			version = supported;
	}
	out.key("protocolVersion");
	out.string(version);
	out.key("capabilities");
	out.raw("{\"tools\":{\"listChanged\":true}}");
	out.key("serverInfo");
	out.objectBegin();
	out.key("name");
	out.string(game.server_name);
	out.key("version");
	out.string(build_options.version);
	out.objectEnd();
	out.key("instructions");
	out.string(game.instructions);
}

fn handle(game: *const Game, request: *const json.Json) void {
	const id = request.get(0, "id");
	const method = request.get(0, "method");
	const params = request.get(0, "params");

	// A response from the client, which this server never asks for.
	if (request.typeOf(method) != .string)
		return;
	// Notifications have no id and get no response. Once the client has
	// connected, the server may send notifications of its own.
	if (id < 0) {
		if (request.equals(method, "notifications/initialized"))
			sendToolsChanged();
		if (request.equals(method, "notifications/cancelled") and request.get(params, "requestId") >= 0)
			watch.cancel(idText(request, request.get(params, "requestId")));
		return;
	}
	// A watch call answers later, from main's loop.
	if (request.equals(method, "tools/call") and tools.isWatch(game, request, request.get(params, "name"))) {
		watch.begin(request, idText(request, id), request.get(params, "arguments"));
		return;
	}

	var buffer: json.Buffer = .{};
	defer buffer.free();
	var out = json.Writer.init(&buffer);

	beginResponse(&out, request, id);
	out.key("result");
	out.objectBegin();
	if (request.equals(method, "initialize")) {
		initialize(game, request, params, &out);
	} else if (request.equals(method, "ping")) {
		// An empty result.
	} else if (request.equals(method, "tools/list")) {
		tools.writeTools(game, &out);
	} else if (request.equals(method, "tools/call")) {
		tools.callTool(game, request, request.get(params, "name"), request.get(params, "arguments"), &out);
	} else {
		sendError(request, id, -32601, "method not found");
		return;
	}
	out.objectEnd();
	out.objectEnd();
	send(&buffer);
	if (tools.tools_changed) {
		tools.tools_changed = false;
		sendToolsChanged();
	}
}

fn handleLine(game: *const Game, line: []u8) void {
	var end = line.len;
	while (end > 0 and (line[end - 1] == '\r' or line[end - 1] == ' '))
		end -= 1;
	if (end == 0)
		return;
	const text = line[0..end];
	var request: json.Json = undefined;

	if (request.parse(text, &tokens) < 0 or tokens[0].type != .object) {
		request = .{ .text = text.ptr, .tokens = &tokens, .count = 0 };
		sendError(&request, -1, -32700, "parse error");
		return;
	}
	handle(game, &request);
}

fn printError(comptime format: []const u8, arguments: anytype) void {
	var buffer: [256]u8 = undefined;
	const text = std.fmt.bufPrint(&buffer, format, arguments) catch return;
	var written: windows.DWORD = 0;
	const errors = windows.GetStdHandle(windows.STD_ERROR_HANDLE) orelse return;

	_ = windows.WriteFile(errors, text.ptr, @intCast(text.len), &written, null);
}

/// Whether a UTF-16 argument is this ASCII text.
fn argumentIs(argument: [*:0]const u16, text: []const u8) bool {
	const wide = std.mem.span(argument);

	if (wide.len != text.len)
		return false;
	for (wide, text) |w, c| {
		if (w != c)
			return false;
	}
	return true;
}

/// The game that --game names, or null after printing why there is none.
fn chosenGame() ?*const Game {
	var count: c_int = 0;
	const arguments = windows.CommandLineToArgvW(windows.GetCommandLineW(), &count) orelse {
		printError(usage, .{});
		return null;
	};
	defer _ = windows.LocalFree(@ptrCast(arguments));
	var i: usize = 1;

	while (i + 1 < @as(usize, @intCast(count))) : (i += 1) {
		if (!argumentIs(arguments[i], "--game"))
			continue;
		for (games) |choice| {
			if (!argumentIs(arguments[i + 1], choice.number))
				continue;
			if (choice.game == null)
				printError("avernum-mcp.exe doesn't support {s} yet\n", .{choice.title});
			return choice.game;
		}
		break;
	}
	printError(usage, .{});
	return null;
}

/// Keeps the server to the process that --pid names, if any. Returns false after printing the usage for a number that
/// isn't a process id.
fn pinChosenProcess() bool {
	var count: c_int = 0;
	const arguments = windows.CommandLineToArgvW(windows.GetCommandLineW(), &count) orelse return true;
	defer _ = windows.LocalFree(@ptrCast(arguments));
	var i: usize = 1;

	while (i + 1 < @as(usize, @intCast(count))) : (i += 1) {
		if (!argumentIs(arguments[i], "--pid"))
			continue;
		var process: windows.DWORD = 0;
		for (std.mem.span(arguments[i + 1])) |unit| {
			if (unit < '0' or unit > '9' or process > (std.math.maxInt(windows.DWORD) - 9) / 10) {
				printError(usage, .{});
				return false;
			}
			process = process * 10 + (unit - '0');
		}
		if (process == 0) {
			printError(usage, .{});
			return false;
		}
		@import("agent.zig").pin(process);
		return true;
	}
	return true;
}

/// Reads stdin until it ends and hands what it reads to the main thread.
fn readInput(parameter: ?*anyopaque) callconv(.winapi) windows.DWORD {
	const input: windows.HANDLE = @ptrCast(parameter.?);
	var chunk: [4096]u8 = undefined;
	var length: windows.DWORD = 0;

	while (windows.ReadFile(input, &chunk, chunk.len, &length, null) != 0 and length != 0) {
		windows.EnterCriticalSection(&input_lock);
		input_read.append(chunk[0..length]);
		windows.LeaveCriticalSection(&input_lock);
		_ = windows.SetEvent(input_ready);
	}
	windows.EnterCriticalSection(&input_lock);
	input_ended = true;
	windows.LeaveCriticalSection(&input_lock);
	_ = windows.SetEvent(input_ready);
	return 0;
}

pub fn main() u8 {
	const game = chosenGame() orelse return 2;
	if (!pinChosenProcess())
		return 2;
	const input = windows.GetStdHandle(windows.STD_INPUT_HANDLE) orelse return 1;
	var line: json.Buffer = .{};
	defer line.free();
	var received: json.Buffer = .{};
	defer received.free();

	output = windows.GetStdHandle(windows.STD_OUTPUT_HANDLE) orelse return 1;
	// Window sizes and screenshots in real pixels, whatever the display scaling.
	_ = windows.SetProcessDpiAwarenessContext(windows.DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	windows.InitializeCriticalSection(&input_lock);
	input_ready = windows.CreateEventW(null, 0, 0, null) orelse return 1;
	const reader = windows.CreateThread(null, 0, &readInput, input, 0, null) orelse return 1;
	_ = windows.CloseHandle(reader);
	while (true) {
		_ = windows.WaitForSingleObject(input_ready, if (watch.isWaiting()) watch.poll_interval else windows.INFINITE);
		windows.EnterCriticalSection(&input_lock);
		received.append(input_read.items());
		input_read.clear();
		const ended = input_ended;
		windows.LeaveCriticalSection(&input_lock);

		var rest: []const u8 = received.items();
		while (std.mem.findScalar(u8, rest, '\n')) |newline| {
			line.append(rest[0..newline]);
			handleLine(game, line.items());
			line.clear();
			rest = rest[newline + 1 ..];
		}
		line.append(rest);
		received.clear();
		if (ended)
			break;
		watch.poll(game);
	}
	// The last line may end without a newline.
	if (line.length > 0)
		handleLine(game, line.items());
	return 0;
}
