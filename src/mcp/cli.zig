//! The commands beside the MCP server: run, which calls one tool and prints its
//! result, map, which draws the map tool's result in colour (map.zig), and
//! watch, which follows the game as the watch tool does and prints each result.
//! args.zig (lib/args) reads the command line. Each game's tools become run's
//! commands at compile time, with their schemas' properties as options of the
//! same names, and the calls go through the server's own code in tools.zig and
//! watch.zig.

const std = @import("std");
const args = @import("args");
const common = @import("common");
const json = common.json;
const windows = common.windows;
const tools = @import("tools.zig");
const watch = @import("watch.zig");
const Game = @import("game.zig").Game;
const Tool = @import("game.zig").Tool;

/// The exit code: 1 after a call fails, 2 after arguments the tool can't take.
pub var status: u8 = 0;

/// Writes text to stdout or stderr. A console gets it as UTF-16, since it would show UTF-8 bytes in its own code page.
pub fn write(handle: ?windows.HANDLE, text: []const u8) void {
	const output = handle orelse return;
	var mode: windows.DWORD = 0;
	var written: windows.DWORD = 0;

	if (windows.GetConsoleMode(output, &mode) == 0) {
		_ = windows.WriteFile(output, text.ptr, @intCast(text.len), &written, null);
		return;
	}
	var wide: [1024]u16 = undefined;
	var index: usize = 0;

	while (index < text.len) {
		var length: usize = 0;

		while (index < text.len and length + 2 <= wide.len) {
			const character = common.text.decode(text[index..]);
			const point: u21 = character.point;

			if (point >= 0x10000) {
				wide[length] = @intCast(0xD800 + ((point - 0x10000) >> 10));
				wide[length + 1] = @intCast(0xDC00 + ((point - 0x10000) & 0x3FF));
				length += 2;
			} else {
				wide[length] = @intCast(point);
				length += 1;
			}
			index += character.length;
		}
		_ = windows.WriteConsoleW(output, &wide, @intCast(length), &written, null);
	}
}

pub fn print(text: []const u8) void {
	write(windows.GetStdHandle(windows.STD_OUTPUT_HANDLE), text);
}

pub fn printError(comptime format: []const u8, arguments: anytype) void {
	var buffer: [4096]u8 = undefined;
	const text = std.fmt.bufPrint(&buffer, format, arguments) catch blk: {
		const cut = "...\n";
		@memcpy(buffer[buffer.len - cut.len ..], cut);
		break :blk buffer[0..];
	};

	write(windows.GetStdHandle(windows.STD_ERROR_HANDLE), text);
}

/// The std.Io that args.zig prints help through: std.Io.failing, but writing files with write. std's own
/// implementations would bring the rest of std.Io into the exe.
pub const io: std.Io = .{ .userdata = null, .vtable = &io_vtable };

const io_vtable: std.Io.VTable = vtable: {
	var vtable = std.Io.failing.vtable.*;
	vtable.operate = operate;
	break :vtable vtable;
};

fn operate(userdata: ?*anyopaque, operation: std.Io.Operation) std.Io.Cancelable!std.Io.Operation.Result {
	switch (operation) {
		.file_write_streaming => |file_write| {
			const handle: windows.HANDLE = @ptrCast(file_write.file.handle);
			var length = file_write.header.len;

			write(handle, file_write.header);
			for (file_write.data, 0..) |part, i| {
				const times = if (i + 1 == file_write.data.len) file_write.splat else 1;

				for (0..times) |_|
					write(handle, part);
				length += part.len * times;
			}
			return .{ .file_write_streaming = length };
		},
		else => return std.Io.failing.vtable.operate(userdata, operation),
	}
}

/// A tool's argument as the command line takes it, from its schema.
const Argument = struct {
	name: []const u8,
	/// The schema's type: integer, number, string, boolean, array or object.
	type: []const u8,
	/// The type of an array's items.
	items: []const u8,
};

// The schema functions below run at compile time, from ToolCommand.

fn schemaText(schema: *const json.Json, index: c_int) []const u8 {
	return if (schema.typeOf(index) == .string) schema.raw(index) else "";
}

/// A string of the schema, unescaped; one without escapes stays a part of the schema rather than a copy in the exe.
fn schemaString(schema: *const json.Json, index: c_int) []const u8 {
	if (schema.typeOf(index) != .string)
		return "";
	if (std.mem.findScalar(u8, schema.raw(index), '\\') == null)
		return schema.raw(index);
	var buffer: [4096]u8 = undefined;
	const length: usize = @intCast(schema.string(index, &buffer));
	const text: [length]u8 = buffer[0..length].*;
	return &text;
}

/// What help shows for an option's value: its choices, x,y for a position, or the kind of value.
fn valueName(schema: *const json.Json, property: c_int) []const u8 {
	const choices = schema.get(property, "enum");
	if (choices >= 0) {
		var text: []const u8 = "";
		for (0..@intCast(schema.tokens[@intCast(choices)].size)) |i|
			text = text ++ (if (i > 0) "|" else "") ++ schema.raw(schema.element(choices, @intCast(i)));
		return text;
	}
	const kind = schemaText(schema, schema.get(property, "type"));
	if (std.mem.eql(u8, kind, "array")) {
		const pair = schema.int(schema.get(property, "minItems"), 0) == 2 and schema.int(schema.get(property, "maxItems"), 0) == 2;
		return if (pair) "x,y" else "list";
	}
	if (std.mem.eql(u8, kind, "integer") or std.mem.eql(u8, kind, "number"))
		return kind;
	if (std.mem.eql(u8, kind, "string"))
		return "text";
	return "json";
}

/// The tool's description for help, which shows its first sentence as a paragraph of its own and lists only that in
/// run's list of tools. A paragraph takes a blank line after it, which the tool tables write in the descriptions
/// themselves, since copies with one would add 50 KB to the exe.
fn helpDescription(comptime tool: Tool) []const u8 {
	@setEvalBranchQuota(1_000_000);
	const end = std.mem.findScalar(u8, tool.description, '\n') orelse return tool.description;
	if (!std.mem.startsWith(u8, tool.description[end..], "\n\n"))
		@compileError("the description of " ++ tool.name ++ " needs a blank line after its first sentence, which help shows on its own");
	return tool.description;
}

const out_option: args.Option = .{ .name = "out", .value = "file.png", .description = "Where to write the picture, as PNG." };

fn isPicture(comptime tool: Tool) bool {
	return tool.kind == .picture or tool.kind == .window_screenshot;
}

/// A tool as a command of run.
fn ToolCommand(comptime tool: Tool) type {
	return struct {
		const lists = lists: {
			@setEvalBranchQuota(1_000_000);
			var tokens: [256]json.Token = undefined;
			var schema: json.Json = undefined;
			if (schema.parse(tool.schema, &tokens) < 0)
				@compileError("the schema of " ++ tool.name ++ " isn't JSON that json.zig can read");
			var argument_list: []const Argument = &.{};
			var option_list: []const args.Option = &.{};
			const properties = schema.get(0, "properties");
			if (properties >= 0) {
				var member = properties + 1;
				for (0..@intCast(schema.tokens[@intCast(properties)].size)) |_| {
					const property = member + 1;
					const kind = schemaText(&schema, schema.get(property, "type"));
					argument_list = argument_list ++ &[_]Argument{.{
						.name = schema.raw(member),
						.type = kind,
						.items = schemaText(&schema, schema.get(schema.get(property, "items"), "type")),
					}};
					option_list = option_list ++ &[_]args.Option{.{
						.name = schema.raw(member),
						.value = if (std.mem.eql(u8, kind, "boolean")) null else valueName(&schema, property),
						.description = schemaString(&schema, schema.get(property, "description")),
					}};
					member = schema.tokens[@intCast(property)].next;
				}
			}
			if (isPicture(tool))
				option_list = option_list ++ &[_]args.Option{out_option};
			break :lists .{ argument_list, option_list };
		};
		const arguments = lists[0];
		const options = lists[1];

		const spec: args.Spec = .{ .options = options, .description = helpDescription(tool) };
		pub const command = args.Command(tool.name, spec, run);

		fn run(game: *const Game, parsed: args.Parsed(spec)) !void {
			// The options after --help, in the order of arguments.
			call(game, &tool, arguments, parsed.options[1 .. 1 + arguments.len], if (comptime isPicture(tool)) parsed.value("out") else null);
		}
	};
}

/// run, with a command for each of the game's tools but watch, whose results need the server's place in the game's
/// events from one call to the next; the watch command keeps it.
pub fn Run(comptime game: *const Game) type {
	comptime {
		var commands: []const type = &.{};
		for (game.tools) |tool| {
			if (tool.kind != .watch)
				commands = commands ++ &[_]type{ToolCommand(tool).command};
		}
		return args.Group("run", "Calls one tool and prints its result, or its error on stderr.", commands);
	}
}

fn refuse(comptime format: []const u8, arguments: anytype) void {
	printError("avernum-mcp.exe: " ++ format ++ "\n", arguments);
	status = 2;
}

fn isJson(text: []const u8) bool {
	var tokens: [256]json.Token = undefined;
	var value: json.Json = undefined;

	return value.parse(text, &tokens) >= 0;
}

/// Whether text is a JSON number, and for an integer, one without a fraction or exponent.
fn isNumber(text: []const u8, integer: bool) bool {
	var tokens: [1]json.Token = undefined;
	var value: json.Json = undefined;

	if (value.parse(text, &tokens) < 0 or tokens[0].type != .number)
		return false;
	return !integer or std.mem.findAny(u8, text, ".eE") == null;
}

/// Appends a value of the type as JSON, or returns false if text isn't one.
fn appendValue(message: *json.Buffer, kind: []const u8, text: []const u8) bool {
	if (std.mem.eql(u8, kind, "integer") or std.mem.eql(u8, kind, "number")) {
		if (!isNumber(text, std.mem.eql(u8, kind, "integer")))
			return false;
		message.append(text);
	} else if (std.mem.eql(u8, kind, "string")) {
		message.jsonString(text);
	} else {
		if (!isJson(text))
			return false;
		message.append(text);
	}
	return true;
}

/// What a value of the type should look like, for the message about one that isn't.
fn expected(argument: Argument) []const u8 {
	if (std.mem.eql(u8, argument.type, "array")) {
		if (std.mem.eql(u8, argument.items, "integer"))
			return "integers separated by commas, or a JSON array";
		if (std.mem.eql(u8, argument.items, "number"))
			return "numbers separated by commas, or a JSON array";
		return "a JSON array, or its items separated by commas";
	}
	if (std.mem.eql(u8, argument.type, "integer"))
		return "an integer";
	if (std.mem.eql(u8, argument.type, "number"))
		return "a number";
	return "JSON";
}

/// Appends the arguments' members of the tools/call request, or returns false after saying which value is wrong.
fn appendArguments(message: *json.Buffer, arguments: []const Argument, values: []const ?[]const u8) bool {
	var count: usize = 0;

	for (arguments, values) |argument, given| {
		const text = given orelse continue;

		if (count > 0)
			message.append(",");
		count += 1;
		message.jsonString(argument.name);
		message.append(":");
		var ok = true;
		if (std.mem.eql(u8, argument.type, "boolean")) {
			message.append("true");
		} else if (std.mem.eql(u8, argument.type, "array") and !std.mem.startsWith(u8, text, "[")) {
			// A list separated by commas, such as 12,14.
			var items = std.mem.splitScalar(u8, text, ',');
			var first = true;

			message.append("[");
			while (items.next()) |item| {
				if (!first)
					message.append(",");
				first = false;
				ok = ok and appendValue(message, if (argument.items.len > 0) argument.items else "string", item);
			}
			message.append("]");
		} else {
			ok = appendValue(message, argument.type, text);
		}
		if (!ok) {
			refuse("`--{s}` needs {s}", .{ argument.name, expected(argument) });
			return false;
		}
	}
	return true;
}

fn writePicture(path: []const u8, png: []const u8) bool {
	var wide: [windows.MAX_PATH]u16 = undefined;
	const file = windows.CreateFileW(common.text.toWide(path, &wide), windows.GENERIC_WRITE, 0, null, windows.CREATE_ALWAYS, 0, null);
	var written: windows.DWORD = 0;

	if (file == windows.INVALID_HANDLE_VALUE)
		return false;
	defer _ = windows.CloseHandle(file);
	return windows.WriteFile(file, png.ptr, @intCast(png.len), &written, null) != 0 and written == png.len;
}

/// Calls a tool and appends its result to result, or returns false after saying which argument is wrong.
fn callTool(game: *const Game, tool: *const Tool, arguments: []const Argument, values: []const ?[]const u8, result: *json.Buffer) bool {
	var message: json.Buffer = .{};
	defer message.free();

	message.append("{\"name\":");
	message.jsonString(tool.name);
	message.append(",\"arguments\":{");
	if (!appendArguments(&message, arguments, values))
		return false;
	message.append("}}");

	var tokens: [256]json.Token = undefined;
	var request: json.Json = undefined;
	if (request.parse(message.items(), &tokens) < 0) {
		refuse("the arguments don't make a JSON object", .{});
		return false;
	}
	var writer = json.Writer.init(result);
	writer.objectBegin();
	tools.callTool(game, &request, request.get(0, "name"), request.get(0, "arguments"), &writer);
	writer.objectEnd();
	return true;
}

fn failUnreadable() void {
	printError("avernum-mcp.exe: the result isn't JSON that the server can read\n", .{});
	status = 1;
}

/// Calls a tool and prints its result: text on stdout, a picture in the file at out, and an error on stderr.
fn call(game: *const Game, tool: *const Tool, arguments: []const Argument, values: []const ?[]const u8, out: ?[]const u8) void {
	var result: json.Buffer = .{};
	defer result.free();

	if ((tool.kind == .picture or tool.kind == .window_screenshot) and out == null) {
		refuse("`--out` is missing: {s} returns a picture", .{tool.name});
		return;
	}
	if (callTool(game, tool, arguments, values, &result))
		printContent(result.items(), out);
}

fn printContent(result: []const u8, out: ?[]const u8) void {
	var tokens: [64]json.Token = undefined;
	var reply: json.Json = undefined;

	if (reply.parse(result, &tokens) < 0) {
		failUnreadable();
		return;
	}
	const failed = reply.typeOf(reply.get(0, "isError")) == .true;
	const content = reply.get(0, "content");
	var element: c_int = 0;

	if (failed)
		status = 1;
	while (reply.element(content, element) >= 0) : (element += 1) {
		const part = reply.element(content, element);
		const data = reply.get(part, "data");
		const text = reply.get(part, "text");

		if (data >= 0) {
			const encoded = reply.raw(data);
			const png = std.heap.c_allocator.alloc(u8, encoded.len * 3 / 4 + 3) catch continue;
			defer std.heap.c_allocator.free(png);

			if (!writePicture(out.?, png[0..json.base64Decode(encoded, png)])) {
				printError("avernum-mcp.exe: can't write {s}\n", .{out.?});
				status = 1;
			}
		} else if (text >= 0) {
			const unescaped = std.heap.c_allocator.alloc(u8, reply.raw(text).len + 1) catch continue;
			defer std.heap.c_allocator.free(unescaped);
			const length: usize = @intCast(@max(reply.string(text, unescaped), 0));

			write(windows.GetStdHandle(if (failed) windows.STD_ERROR_HANDLE else windows.STD_OUTPUT_HANDLE), unescaped[0..length]);
			write(windows.GetStdHandle(if (failed) windows.STD_ERROR_HANDLE else windows.STD_OUTPUT_HANDLE), "\n");
		}
	}
}

/// The map command, with the map tool's options.
pub fn Map(comptime game: *const Game) type {
	const tool = comptime for (game.tools) |tool| {
		if (std.mem.eql(u8, tool.name, "map"))
			break tool;
	} else @compileError(game.title ++ " has no map tool");
	const MapTool = ToolCommand(tool);

	return struct {
		const spec: args.Spec = .{
			.options = MapTool.options,
			.description = "Draws the map around the party in colour, with a legend and its features.\n\n" ++
				"Terrain is colour alone, and everything else keeps the letter that `run map` gives it. " ++
				"In a window too narrow for the map, it draws the columns around the party that fit. " ++
				"A file or a pipe gets the colours too, as escape sequences.",
		};
		pub const command = args.Command("map", spec, run);

		fn run(_: *const Game, parsed: args.Parsed(spec)) !void {
			var result: json.Buffer = .{};
			defer result.free();

			if (callTool(game, &tool, MapTool.arguments, parsed.options[1 .. 1 + MapTool.arguments.len], &result))
				drawMap(game, result.items());
		}
	};
}

/// Draws the map tool's result on stdout, or prints its error.
fn drawMap(game: *const Game, result: []const u8) void {
	const allocator = std.heap.c_allocator;
	var reply_tokens: [64]json.Token = undefined;
	var reply: json.Json = undefined;

	if (reply.parse(result, &reply_tokens) < 0)
		return failUnreadable();
	const text = reply.get(reply.element(reply.get(0, "content"), 0), "text");
	if (text < 0 or reply.typeOf(reply.get(0, "isError")) == .true)
		return printContent(result, null);

	const map_text = allocator.alloc(u8, reply.raw(text).len + 1) catch return failUnreadable();
	defer allocator.free(map_text);
	const length: usize = @intCast(@max(reply.string(text, map_text), 0));
	// JSON has at most one token to each two characters, as in [1,1], and the outer pair.
	const map_tokens = allocator.alloc(json.Token, length / 2 + 2) catch return failUnreadable();
	defer allocator.free(map_tokens);
	var map_result: json.Json = undefined;
	if (map_result.parse(map_text[0..length], map_tokens) < 0)
		return failUnreadable();

	const output = windows.GetStdHandle(windows.STD_OUTPUT_HANDLE);
	var mode: windows.DWORD = 0;
	const is_console = output != null and windows.GetConsoleMode(output.?, &mode) != 0;
	var drawing: json.Buffer = .{};
	defer drawing.free();

	if (!game.map.draw(&drawing, &map_result, if (is_console) consoleWidth(output.?) else null)) {
		printError("avernum-mcp.exe: the result has no map\n", .{});
		status = 1;
		return;
	}
	// A console reads escape sequences only when told to, and keeps the setting for the programs after this one.
	if (is_console and windows.SetConsoleMode(output.?, mode | windows.ENABLE_VIRTUAL_TERMINAL_PROCESSING) == 0) {
		printError("avernum-mcp.exe: this console doesn't take colours; `run map` draws the map without them\n", .{});
		status = 1;
		return;
	}
	print(drawing.items());
	if (is_console)
		_ = windows.SetConsoleMode(output.?, mode);
}

/// The width of a console's window in characters, or null if it doesn't say.
fn consoleWidth(console: windows.HANDLE) ?usize {
	var info: windows.CONSOLE_SCREEN_BUFFER_INFO = undefined;

	if (windows.GetConsoleScreenBufferInfo(console, &info) == 0)
		return null;
	return @intCast(@max(@as(i32, info.window.right) - info.window.left + 1, 1));
}

pub const watch_spec: args.Spec = .{
	.description = "Follows the game as the watch tool does and prints each result, until stopped with Ctrl+C. " ++
		"Results that say nothing happened are left out, and at most every 5 minutes a result comes after a line " ++
		"with the time, the game's date and the turn.\n\n" ++
		"Errors, such as another MCP server holding the game, go to stderr, once until the error changes, and watch " ++
		"tries again every 10 seconds.",
};

const stamp_interval = 5 * 60 * 1000;
const retry_interval = 10 * 1000;

var stamped = false;
var stamp_time: u32 = 0;
var last_error: json.Buffer = .{};

/// Writes "--- ", the local date and time, and the game's date and turn where the agent has sent them.
fn printTimeLine() void {
	var local: windows.SYSTEMTIME = undefined;
	var line: [256]u8 = undefined;
	var date_tokens: [1]json.Token = undefined;
	var date: json.Json = undefined;
	var game_date: [128]u8 = undefined;

	windows.GetLocalTime(&local);
	print(std.fmt.bufPrint(&line, "--- {d:0>4}-{d:0>2}-{d:0>2} {d:0>2}:{d:0>2}", .{ local.year, local.month, local.day, local.hour, local.minute }) catch unreachable);
	if (date.parse(watch.gameDate(), &date_tokens) >= 0 and date.string(0, &game_date) >= 0) {
		const length: usize = @intCast(date.string(0, &game_date));
		print(std.fmt.bufPrint(&line, " · {s} · turn {s}", .{ game_date[0..length], watch.gameTurn() }) catch "");
	}
	print("\n");
}

fn printResult(text: []const u8, is_error: bool) void {
	if (is_error) {
		if (!std.mem.eql(u8, text, last_error.items()))
			printError("avernum-mcp.exe: {s}\n", .{text});
		last_error.clear();
		last_error.append(text);
		return;
	}
	last_error.clear();
	if (std.mem.eql(u8, text, "nothing happened"))
		return;
	const time = windows.GetTickCount();
	if (!stamped or time -% stamp_time >= stamp_interval) {
		printTimeLine();
		stamped = true;
		stamp_time = time;
	}
	print(text);
	print("\n");
}

pub fn follow(game: *const Game, parsed: args.Parsed(watch_spec)) !void {
	_ = parsed;
	const call_arguments = "{\"wait\":3600}";
	var tokens: [4]json.Token = undefined;
	var request: json.Json = undefined;

	_ = request.parse(call_arguments, &tokens);
	watch.on_result = printResult;
	while (true) {
		watch.begin(&request, "0", 0);
		while (watch.isWaiting()) {
			watch.poll(game);
			if (watch.isWaiting())
				windows.Sleep(watch.poll_interval);
		}
		if (last_error.length > 0)
			windows.Sleep(retry_interval);
	}
}
