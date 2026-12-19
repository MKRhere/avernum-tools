//! The MCP tools. Most tools pass their arguments to the agent as a request
//! with the tool's op; the agent does the work inside the game.

const std = @import("std");
const common = @import("common");
const json = common.json;
const windows = common.windows;
const agent = @import("agent.zig");
const screenshot = @import("screenshot.zig");
const Game = @import("game.zig").Game;
const Picture = @import("game.zig").Picture;

const picture_tokens = 512;

pub fn writeTools(game: *const Game, out: *json.Writer) void {
	out.key("tools");
	out.arrayBegin();
	for (game.tools) |tool| {
		out.objectBegin();
		out.key("name");
		out.string(tool.name);
		out.key("description");
		out.string(tool.description);
		out.key("inputSchema");
		out.raw(tool.schema);
		out.objectEnd();
	}
	out.arrayEnd();
}

fn writeResult(out: *json.Writer, text: []const u8, is_error: bool) void {
	out.key("content");
	out.arrayBegin();
	out.objectBegin();
	out.key("type");
	out.string("text");
	out.key("text");
	out.string(text);
	out.objectEnd();
	out.arrayEnd();
	out.key("isError");
	out.boolean(is_error);
}

/// Builds the agent request: the tool's arguments with the op added.
fn buildRequest(request: *json.Buffer, op: []const u8, message: *const json.Json, arguments: c_int) void {
	request.append("{\"op\":");
	request.jsonString(op);
	if (message.typeOf(arguments) == .object and message.tokens[@intCast(arguments)].size > 0) {
		const token = message.tokens[@intCast(arguments)];

		request.append(",");
		// The members, without the object's braces.
		request.append(message.text[@intCast(token.start + 1)..@intCast(token.end - 1)]);
	}
	request.append("}");
}

fn callAgent(game: *const Game, op: []const u8, message: *const json.Json, arguments: c_int, out: *json.Writer) void {
	var request: json.Buffer = .{};
	defer request.free();
	var response: json.Buffer = .{};
	defer response.free();
	var failure: agent.Failure = .{};

	buildRequest(&request, op, message, arguments);
	if (agent.request(game, request.items(), &response, &failure))
		writeResult(out, response.items(), std.mem.find(u8, response.items(), "\"error\":") != null)
	else
		writeResult(out, failure.text(), true);
}

fn launch(game: *const Game, message: *const json.Json, arguments: c_int, out: *json.Writer) void {
	var configured: [windows.MAX_PATH * 3]u8 = undefined;
	var given: [windows.MAX_PATH * 3]u8 = undefined;
	var result: [64]u8 = undefined;
	var failure: agent.Failure = .{};
	const pid = message.int(message.get(arguments, "pid"), 0);
	var process: ?windows.DWORD = null;

	if (message.get(arguments, "pid") >= 0) {
		if (pid <= 0)
			failure.set("pid must be a process id", .{})
		else if (agent.attach(game, @intCast(pid), &failure))
			process = @intCast(pid);
	} else {
		var executable = agent.configuredExecutable(game, &configured);
		const given_length = message.string(message.get(arguments, "executable"), &given);

		if (given_length >= 0)
			executable = given[0..@intCast(given_length)];
		process = agent.launch(game, executable, &failure);
	}
	if (process) |id|
		writeResult(out, std.fmt.bufPrint(&result, "{{\"running\":true,\"pid\":{d}}}", .{id}) catch unreachable, false)
	else
		writeResult(out, failure.text(), true);
}

fn writeImage(out: *json.Writer, png: *const json.Buffer) void {
	var encoded: json.Buffer = .{};
	defer encoded.free();

	encoded.base64(png.items());
	out.objectBegin();
	out.key("type");
	out.string("image");
	out.key("data");
	out.string(encoded.items());
	out.key("mimeType");
	out.string("image/png");
	out.objectEnd();
}

fn takeScreenshot(game: *const Game, message: *const json.Json, arguments: c_int, out: *json.Writer) void {
	var png: json.Buffer = .{};
	defer png.free();
	var failure: agent.Failure = .{};
	const max_width = message.int(message.get(arguments, "max_width"), 800);

	if (!screenshot.capturePng(game, max_width, &png, &failure)) {
		writeResult(out, failure.text(), true);
		return;
	}
	out.key("content");
	out.arrayBegin();
	writeImage(out, &png);
	out.arrayEnd();
}

var reply_tokens: [picture_tokens]json.Token = undefined;

/// The agent returns a picture's pixels with the party's summary; the
/// picture goes out as PNG, the summary as text.
fn picture(game: *const Game, kind: Picture, message: *const json.Json, arguments: c_int, out: *json.Writer) void {
	const op = kind.op;
	var scale = message.int(message.get(arguments, "scale"), kind.default_scale);
	var request: json.Buffer = .{};
	defer request.free();
	var response: json.Buffer = .{};
	defer response.free();
	var png: json.Buffer = .{};
	defer png.free();
	var text: json.Buffer = .{};
	defer text.free();
	var failure: agent.Failure = .{};
	var reply: json.Json = undefined;

	if (scale < 1 or scale > 4)
		scale = kind.default_scale;
	request.append("{\"op\":\"");
	request.append(op);
	request.append("\"}");
	if (!agent.request(game, request.items(), &response, &failure)) {
		writeResult(out, failure.text(), true);
		return;
	}
	const pixels = if (reply.parse(response.items(), &reply_tokens) < 0) -1 else reply.get(0, "pixels");
	if (pixels < 0) {
		writeResult(out, response.items(), true);
		return;
	}
	const width = reply.int(reply.get(0, "width"), 0);
	const height = reply.int(reply.get(0, "height"), 0);
	const encoded = reply.raw(pixels);
	const bgr = std.heap.c_allocator.alloc(u8, encoded.len * 3 / 4 + 3) catch {
		writeResult(out, "the agent returned a malformed picture", true);
		return;
	};
	defer std.heap.c_allocator.free(bgr);
	if (width <= 0 or height <= 0 or json.base64Decode(encoded, bgr) != @as(usize, @intCast(width)) * @as(usize, @intCast(height)) * 3) {
		writeResult(out, "the agent returned a malformed picture", true);
		return;
	}
	if (!screenshot.pixelsPng(@intCast(width), @intCast(height), bgr, @intCast(scale), &png, &failure)) {
		writeResult(out, failure.text(), true);
		return;
	}
	// The text part: the response without the pixels, the scale and, for a map, the pixels per tile.
	var field: [48]u8 = undefined;
	text.append(std.fmt.bufPrint(&field, "{{\"scale\":{d}", .{scale}) catch unreachable);
	if (kind.tile_pixels > 0)
		text.append(std.fmt.bufPrint(&field, ",\"tile_pixels\":{d}", .{kind.tile_pixels * scale}) catch unreachable);
	var member: c_int = 1;
	while (member < reply.count and member < reply.tokens[0].next) : (member = reply.tokens[@intCast(member + 1)].next) {
		const key = reply.tokens[@intCast(member)];
		const value = reply.tokens[@intCast(member + 1)];
		const quoted: c_int = @intFromBool(value.type == .string);

		if (reply.equals(member, "pixels"))
			continue;
		text.append(",");
		text.append(response.items()[@intCast(key.start - 1)..@intCast(key.end + 1)]);
		text.append(":");
		text.append(response.items()[@intCast(value.start - quoted)..@intCast(value.end + quoted)]);
	}
	text.append("}");
	out.key("content");
	out.arrayBegin();
	writeImage(out, &png);
	out.objectBegin();
	out.key("type");
	out.string("text");
	out.key("text");
	out.string(text.items());
	out.objectEnd();
	out.arrayEnd();
}

/// Set when the client should fetch the tool list again, after the response
/// to the call that sets it.
pub var tools_changed = false;

fn reloadAgent(game: *const Game, out: *json.Writer) void {
	var failure: agent.Failure = .{};

	// Also when the reload fails, so that a client that kept an older list of tools fetches this server's.
	tools_changed = true;
	if (agent.reload(game, &failure))
		writeResult(out, "{\"reloaded\":true}", false)
	else
		writeResult(out, failure.text(), true);
}

/// Whether the tool of this name is the watch tool, which main.zig answers later through watch.zig.
pub fn isWatch(game: *const Game, message: *const json.Json, name: c_int) bool {
	for (game.tools) |tool| {
		if (message.equals(name, tool.name))
			return tool.kind == .watch;
	}
	return false;
}

/// Runs a tool and writes the members of the tools/call result.
pub fn callTool(game: *const Game, message: *const json.Json, name: c_int, arguments: c_int, out: *json.Writer) void {
	for (game.tools) |tool| {
		if (!message.equals(name, tool.name))
			continue;
		switch (tool.kind) {
			.agent => |op| callAgent(game, op, message, arguments, out),
			.picture => |kind| picture(game, kind, message, arguments, out),
			.window_screenshot => takeScreenshot(game, message, arguments, out),
			.launch => launch(game, message, arguments, out),
			.reload_agent => reloadAgent(game, out),
			// main.zig sends watch calls to watch.zig.
			.watch => writeResult(out, "watch can't run here", true),
		}
		return;
	}
	writeResult(out, "unknown tool", true);
}
