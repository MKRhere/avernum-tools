//! Builds the three parts into zig-out/bin:
//!
//! - ddraw.dll: the resizable window, which the game loads from its own folder.
//! - avernum3-agent.dll: runs inside the game; avernum3-mcp.exe loads it into the game process.
//! - avernum3-mcp.exe: the MCP server, which talks to the agent over a named pipe.
//!
//! README.md and LICENSE go next to them, so that zig-out/bin can be handed out as it is.
//!
//! The game is a 32-bit program, so everything is built for x86. The MCP server
//! is 32-bit as well, so that it can pass the 32-bit LoadLibraryA to the game.
//!
//! The shared code in src/common, the agent's core and ddraw.dll's entry are
//! Zig; the games' backends and the server are C, and use the shared code
//! through the C headers in src/common and src/agent.
const std = @import("std");

const c_flags = &.{ "-std=c11", "-Wall", "-Wextra", "-Wno-unused-parameter" };

pub fn build(b: *std.Build) void {
	const target = b.resolveTargetQuery(.{ .cpu_arch = .x86, .os_tag = .windows, .abi = .gnu });
	const optimize = b.option(std.lang.Optimize, "optimize", "Optimization mode (default: small)") orelse .small;
	const version = b.option([]const u8, "version", "Version the MCP server reports (default: dev)") orelse "dev";
	const common = module(b, target, optimize, b.path("src/common/common.zig"));

	const windowing = b.addLibrary(.{
		.name = "ddraw",
		.linkage = .dynamic,
		.root_module = module(b, target, optimize, b.path("src/windowing/main.zig")),
		.win32_module_definition = b.path("src/windowing/ddraw.def"),
	});
	windowing.root_module.addImport("common", common);
	windowing.root_module.addCSourceFiles(.{ .files = &.{"src/windowing/avernum3.c"}, .flags = c_flags });
	windowing.root_module.linkSystemLibrary("user32", .{});
	windowing.root_module.linkSystemLibrary("gdi32", .{});
	install(b, windowing);

	const agent = b.addLibrary(.{
		.name = "avernum3-agent",
		.linkage = .dynamic,
		.root_module = module(b, target, optimize, b.path("src/agent/core.zig")),
	});
	agent.root_module.addImport("common", common);
	agent.root_module.addIncludePath(b.path("src/common"));
	agent.root_module.addIncludePath(b.path("src/agent"));
	agent.root_module.addCSourceFiles(.{
		.files = &.{
			"src/agent/avernum3/backend.c",
			"src/agent/avernum3/actions.c",
			"src/agent/avernum3/state.c",
			"src/agent/avernum3/inventory.c",
			"src/agent/avernum3/shop.c",
			"src/agent/avernum3/party.c",
			"src/agent/avernum3/commands.c",
			"src/agent/avernum3/ui.c",
			"src/agent/avernum3/map.c",
			"src/agent/avernum3/pictures.c",
			"src/agent/avernum3/route.c",
		},
		.flags = c_flags,
	});
	agent.root_module.linkSystemLibrary("user32", .{});
	agent.root_module.linkSystemLibrary("gdi32", .{});
	install(b, agent);

	// The server is C for now, and links the JSON functions that json.h declares as a library.
	const json_library = b.addLibrary(.{
		.name = "json",
		.linkage = .static,
		.root_module = module(b, target, optimize, b.path("src/mcp/json_exports.zig")),
	});
	json_library.root_module.addImport("common", common);
	const server = b.addExecutable(.{
		.name = "avernum3-mcp",
		.root_module = b.createModule(.{
			.target = target,
			.optimize = optimize,
			.link_libc = true,
			.strip = optimize != .debug,
		}),
	});
	server.root_module.linkLibrary(json_library);
	server.root_module.addIncludePath(b.path("src/common"));
	server.root_module.addCMacro("SERVER_VERSION", b.fmt("\"{s}\"", .{version}));
	server.root_module.addCSourceFiles(.{
		.files = &.{ "src/mcp/main.c", "src/mcp/tools.c", "src/mcp/game.c", "src/mcp/screenshot.c" },
		.flags = c_flags,
	});
	server.root_module.linkSystemLibrary("user32", .{});
	server.root_module.linkSystemLibrary("gdi32", .{});
	server.root_module.linkSystemLibrary("ole32", .{});
	install(b, server);

	b.installBinFile("README.md", "README.md");
	b.installBinFile("LICENSE", "LICENSE");
}

fn module(b: *std.Build, target: std.Build.ResolvedTarget, optimize: std.lang.Optimize, root: std.Build.LazyPath) *std.Build.Module {
	return b.createModule(.{
		.root_source_file = root,
		.target = target,
		.optimize = optimize,
		.link_libc = true,
		.strip = optimize != .debug,
	});
}

/// Installs only the binary: no import library or debug database.
fn install(b: *std.Build, artifact: *std.Build.Step.Compile) void {
	b.getInstallStep().dependOn(&b.addInstallArtifact(artifact, .{
		.implib_dir = .disabled,
		.pdb_dir = .disabled,
	}).step);
}
