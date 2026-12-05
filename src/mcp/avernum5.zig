//! Avernum 5 v1.0.1 (Spiderweb Software, 2008), as GOG sells it for Windows.

const game = @import("game.zig");
const Tool = game.Tool;

pub const description = game.Game{
	.title = "Avernum 5",
	.server_name = "avernum5",
	.instructions = "Plays Avernum 5 (Spiderweb Software, 2008) through an agent inside the running game. " ++
		"So far the tools show the game's screen, press keys and click; each action returns once the game takes input " ++
		"again, with the new message log lines.",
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
		.name = "press",
		.kind = .{ .agent = "keys" },
		.description = "Presses keys in the game one at a time, waiting after each until the game takes input again, " ++
			"and returns the message log lines they caused. Key names: one character (\"g\", \"1\", \"?\"), left, " ++
			"right, up, down, escape, enter, space, tab, backspace, delete, home, end, pageup, pagedown, numpad0 to " ++
			"numpad9, f1 to f12, each with optional ctrl+ or shift+ prefixes.",
		.schema = "{\"type\":\"object\",\"properties\":{\"keys\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}," ++
			"\"minItems\":1,\"maxItems\":64}},\"required\":[\"keys\"]}",
	},
	.{
		.name = "click",
		.kind = .{ .agent = "click" },
		.description = "Clicks a point in the game, in the screenshot's 1024 by 768 coordinates, once the game takes " ++
			"input, and returns the message log lines it caused. The mouse is the user's again after the click.",
		.schema = "{\"type\":\"object\",\"properties\":{\"x\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":1023}," ++
			"\"y\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":767},\"button\":{\"type\":\"string\"," ++
			"\"enum\":[\"left\",\"right\"]}},\"required\":[\"x\",\"y\"]}",
	},
	.{
		.name = "wait",
		.kind = .{ .agent = "wait" },
		.description = "Waits until the game takes input, with nothing moving that keeps it from doing so, and returns " ++
			"the message log lines written meanwhile.",
		.schema = "{\"type\":\"object\",\"properties\":{}}",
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
