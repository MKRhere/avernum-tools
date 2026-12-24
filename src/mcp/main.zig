//! avernum-mcp.exe: an MCP server over stdio for playing an Avernum game, and
//! the run, map and watch commands beside it (cli.zig). `--game 3` or
//! `--game 5` chooses the game; each game has its own tools, and a server
//! serves one game. `--pid` and a process id keep the server to the game in
//! that process (agent.zig). Both come before the command.
//!
//! Messages are JSON-RPC 2.0, one per line on stdin and stdout. A thread reads
//! stdin, so that the main thread can poll the game for a watch call that
//! waits (watch.zig) while it answers the other requests in turn.

const std = @import("std");
const args = @import("args");
const common = @import("common");
const build_options = @import("build_options");
const json = common.json;
const windows = common.windows;
const avernum3 = @import("avernum3.zig");
const avernum5 = @import("avernum5.zig");
const cli = @import("cli.zig");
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

const usage =
	\\usage: avernum-mcp.exe --game <3|5> [--pid <id>]
	\\       avernum-mcp.exe --game <3|5> [--pid <id>] run <command> [options]
	\\       avernum-mcp.exe --game <3|5> [--pid <id>] map [options]
	\\       avernum-mcp.exe --game <3|5> [--pid <id>] watch
	\\       avernum-mcp.exe --game <3|5> --help
	\\       avernum-mcp.exe --version
	\\
;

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

/// The process id that --pid names, or null for text that isn't one.
fn processId(text: []const u8) ?windows.DWORD {
	const process = std.fmt.parseInt(windows.DWORD, text, 10) catch return null;
	return if (process == 0) null else process;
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

const serve_spec: args.Spec = .{
	.description = "Serves the game's tools over MCP: JSON-RPC 2.0 messages, one per line on stdin and stdout.\n\n" ++
		"With --pid, the server, run, map and watch keep to the game in that process.",
};

fn serve(game: *const Game, parsed: args.Parsed(serve_spec)) !void {
	_ = parsed;
	const input = windows.GetStdHandle(windows.STD_INPUT_HANDLE) orelse return error.NoStdin;
	var line: json.Buffer = .{};
	defer line.free();
	var received: json.Buffer = .{};
	defer received.free();

	output = windows.GetStdHandle(windows.STD_OUTPUT_HANDLE) orelse return error.NoStdout;
	windows.InitializeCriticalSection(&input_lock);
	input_ready = windows.CreateEventW(null, 0, 0, null) orelse return error.NoEvent;
	const reader = windows.CreateThread(null, 0, &readInput, input, 0, null) orelse return error.NoThread;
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
}

/// The value of a global option at the start of arguments, as `--name value` or `--name=value`, which it takes off
/// them. Returns null if they don't start with the option, and "" for the option without a value.
fn takeOption(arguments: *[]const []const u8, comptime name: []const u8) ?[]const u8 {
	const first = arguments.*[0];

	if (std.mem.startsWith(u8, first, name ++ "=")) {
		arguments.* = arguments.*[1..];
		return first[name.len + 1 ..];
	}
	if (!std.mem.eql(u8, first, name))
		return null;
	if (arguments.len < 2) {
		arguments.* = arguments.*[1..];
		return "";
	}
	defer arguments.* = arguments.*[2..];
	return arguments.*[1];
}

pub fn main(init: std.process.Init.Minimal) u8 {
	var arena: std.heap.ArenaAllocator = .init(std.heap.c_allocator);
	var rest = args.ofProcess(arena.allocator(), init.args) catch return 1;
	var number: ?[]const u8 = null;
	var process: ?[]const u8 = null;

	// --game and --pid come before the command, since the game decides which commands run has.
	while (rest.len > 0) {
		if (takeOption(&rest, "--game")) |value|
			number = value
		else if (takeOption(&rest, "--pid")) |value|
			process = value
		else
			break;
	}
	if (rest.len == 1 and std.mem.eql(u8, rest[0], "--version")) {
		cli.print("avernum-mcp.exe " ++ build_options.version ++ "\n");
		return 0;
	}
	if (number == null) {
		if (rest.len == 1 and (std.mem.eql(u8, rest[0], "--help") or std.mem.eql(u8, rest[0], "-h"))) {
			cli.print(usage);
			return 0;
		}
		cli.printError(usage, .{});
		return 2;
	}
	if (process) |text| {
		const id = processId(text) orelse {
			cli.printError("avernum-mcp.exe: `--pid` needs a process id\n\n" ++ usage, .{});
			return 2;
		};
		@import("agent.zig").pin(id);
	}
	// Window sizes and screenshots in real pixels, whatever the display scaling.
	_ = windows.SetProcessDpiAwarenessContext(windows.DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	inline for (games) |choice| {
		if (std.mem.eql(u8, number.?, choice.number)) {
			const game = choice.game orelse {
				cli.printError("avernum-mcp.exe doesn't support {s} yet\n", .{choice.title});
				return 2;
			};
			const program: args.Program = .{
				.name = "avernum-mcp.exe --game " ++ choice.number ++ " [--pid <id>]",
				.header = "avernum-mcp.exe " ++ build_options.version ++ ", for " ++ choice.title,
			};
			const commands = .{
				args.Command(null, serve_spec, serve),
				cli.Run(game),
				cli.Map(game).command,
				args.Command("watch", cli.watch_spec, cli.follow),
			};
			var problem: args.Problem = .{};

			args.dispatch(program, commands, cli.io, game, rest, &problem) catch |err| switch (err) {
				error.InvalidArguments => {
					cli.printError("avernum-mcp.exe: {f}\n\n{s}", .{ problem, problem.usage });
					return 2;
				},
				else => return 1,
			};
			return cli.status;
		}
	}
	cli.printError("avernum-mcp.exe: `--game` needs 3 or 5\n\n" ++ usage, .{});
	return 2;
}
