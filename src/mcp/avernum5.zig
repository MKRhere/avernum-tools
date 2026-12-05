//! Avernum 5 v1.0.1 (Spiderweb Software, 2008), as GOG sells it for Windows.

const game = @import("game.zig");
const Tool = game.Tool;

pub const description = game.Game{
	.title = "Avernum 5",
	.server_name = "avernum5",
	.instructions = "Plays Avernum 5 (Spiderweb Software, 2008) through an agent inside the running game. " ++
		"So far the tools start the game and show its screen.",
	// Avernum 4 and 6 have windows of the same class.
	.window_class = "WINXCLASS",
	.window_title = "Avernum 5",
	.dialog_class = null,
	.default_executable = "C:\\GOG Games\\Avernum 5\\Avernum 5.exe",
	.executable_variable = "AVERNUM5_EXE",
	.tools = &tools,
};

const tools = [_]Tool{
	.{
		.name = "screenshot",
		.kind = .{ .picture = .{ .op = "screenshot", .default_scale = 1 } },
		.description = "Returns a picture of the game's screen as the game last drew it, 1024 by 768 game pixels " ++
			"before scaling. The game doesn't need to be in front.",
		.schema = "{\"type\":\"object\",\"properties\":{\"scale\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":2," ++
			"\"description\":\"Pixels per game pixel. Default 1.\"}}}",
	},
	.{
		.name = "launch",
		.kind = .launch,
		.description = "Starts Avernum 5 if it isn't running.",
		.schema = "{\"type\":\"object\",\"properties\":{\"executable\":{\"type\":\"string\"," ++
			"\"description\":\"Path of Avernum 5.exe. Default: C:\\\\GOG Games\\\\Avernum 5\\\\Avernum 5.exe.\"}}}",
	},
	.{
		.name = "reload_agent",
		.kind = .reload_agent,
		.description = "Unloads the agent from the running game and loads the current build of it. For development.",
		.schema = "{\"type\":\"object\",\"properties\":{}}",
	},
};
