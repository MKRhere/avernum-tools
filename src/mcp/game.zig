//! What the server needs to know about the game it serves.

const std = @import("std");
const map = @import("map.zig");

/// A description from a template written one sentence per line, with the texts in args at its {[name]s}.
pub fn text(comptime template: []const u8, args: anytype) []const u8 {
	@setEvalBranchQuota(1_000_000);
	return std.fmt.comptimePrint(template, args);
}

pub const Tool = struct {
	name: []const u8,
	kind: Kind,
	/// One sentence per line, with a blank line after the first, which run's help lists the tool by (cli.zig).
	description: []const u8,
	/// The JSON schema of the arguments.
	schema: []const u8,
};

/// What runs a tool.
pub const Kind = union(enum) {
	/// The agent does the work: a request with this op and the tool's arguments.
	agent: []const u8,
	/// The agent returns a picture's pixels with a summary; the picture goes out as PNG.
	picture: Picture,
	/// The server captures the game's windows.
	window_screenshot,
	/// The server starts the game.
	launch,
	/// The server loads a new build of the agent into the game.
	reload_agent,
	/// The server waits for the game's events and answers later (watch.zig).
	watch,
};

pub const Picture = struct {
	/// The agent op, which takes no arguments.
	op: []const u8,
	/// Pixels per game pixel when the request doesn't say.
	default_scale: i32 = 2,
	/// Game pixels per map tile, which the text part gives scaled, or 0 for a picture without tiles.
	tile_pixels: i32 = 0,
};

pub const Game = struct {
	/// The game's name in messages, such as "Avernum 3".
	title: []const u8,
	/// The server's name in the MCP handshake.
	server_name: []const u8,
	/// What the server tells the client about itself in the MCP handshake.
	instructions: []const u8,
	/// The class of the game's main window, by which the server finds the game.
	window_class: [:0]const u8,
	/// The title of the game's main window, where other games share its class; null to match any title.
	window_title: ?[:0]const u8 = null,
	/// The class of the game's dialogs, which are windows of their own, or null.
	dialog_class: ?[]const u8,
	/// Where launch starts the game unless told otherwise.
	default_executable: []const u8,
	/// The environment variable that overrides default_executable.
	executable_variable: [:0]const u8,
	tools: []const Tool,
	/// How the map command draws the map tool's result.
	map: map.Style,
};
