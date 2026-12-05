//! What the server needs to know about the game it serves.

pub const Tool = struct {
	name: []const u8,
	/// The agent op, or null for a tool the server handles itself.
	op: ?[]const u8,
	description: []const u8,
	/// The JSON schema of the arguments.
	schema: []const u8,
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
	/// The class of the game's dialogs, which are windows of their own, or null.
	dialog_class: ?[]const u8,
	/// Where launch starts the game unless told otherwise.
	default_executable: []const u8,
	/// The environment variable that overrides default_executable.
	executable_variable: [:0]const u8,
	tools: []const Tool,
};
