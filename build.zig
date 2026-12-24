//! Builds the three parts into zig-out/bin:
//!
//! - ddraw.dll: the resizable window, which the game loads from its own folder.
//! - avernum-agent.dll: runs inside the game; avernum-mcp.exe loads it into the game process.
//! - avernum-mcp.exe: the MCP server, which talks to the agent over a named pipe.
//!
//! README.md and LICENSE go next to them, so that zig-out/bin can be handed out as it is.
//!
//! The games are 32-bit programs, so everything is built for x86. The MCP server
//! is 32-bit as well, so that it can pass the 32-bit LoadLibraryA to the game.
//!
//! Everything is Zig except Avernum 3's backend in the agent and its window
//! code in ddraw.dll, which are C and reach the Zig code through the headers in
//! src/common and src/agent.
const std = @import("std");

const c_flags = &.{ "-std=c11", "-Wall", "-Wextra", "-Wno-unused-parameter" };

pub fn build(b: *std.Build) void {
	const target = b.resolveTargetQuery(.{ .cpu_arch = .x86, .os_tag = .windows, .abi = .gnu });
	const optimize = b.option(std.lang.Optimize, "optimize", "Optimization mode (default: small)") orelse .small;
	const version = b.option([]const u8, "version", "Version the MCP server reports (default: the commit's short hash)") orelse
		gitVersion(b);
	const common = module(b, target, optimize, b.path("src/common/common.zig"));

	const windowing = b.addLibrary(.{
		.name = "ddraw",
		.linkage = .dynamic,
		.root_module = module(b, target, optimize, b.path("src/windowing/main.zig")),
		.win32_module_definition = b.path("src/windowing/ddraw.def"),
	});
	windowing.root_module.addImport("common", common);
	windowing.root_module.addIncludePath(b.path("src/common"));
	windowing.root_module.addCSourceFiles(.{ .files = &.{"src/windowing/gdi.c"}, .flags = c_flags });
	windowing.root_module.linkSystemLibrary("user32", .{});
	windowing.root_module.linkSystemLibrary("gdi32", .{});
	install(b, windowing);

	// It must not import from opengl32.dll, which would be itself.
	const opengl_windowing = b.addLibrary(.{
		.name = "opengl32",
		.linkage = .dynamic,
		.root_module = module(b, target, optimize, b.path("src/windowing/opengl32.zig")),
	});
	opengl_windowing.root_module.addImport("common", common);
	opengl_windowing.root_module.linkSystemLibrary("user32", .{});
	install(b, opengl_windowing);

	const agent = b.addLibrary(.{
		.name = "avernum-agent",
		.linkage = .dynamic,
		.root_module = module(b, target, optimize, b.path("src/agent/core.zig")),
	});
	agent.root_module.addImport("common", common);
	agent.root_module.addIncludePath(b.path("src/common"));
	agent.root_module.addIncludePath(b.path("src/agent"));
	agent.root_module.addCSourceFiles(.{
		.files = &.{
			"src/agent/avernum3/backend.c",
			"src/agent/avernum3/combat.c",
			"src/agent/avernum3/actions.c",
			"src/agent/avernum3/beams.c",
			"src/agent/avernum3/towns.c",
			"src/agent/avernum3/state.c",
			"src/agent/avernum3/inventory.c",
			"src/agent/avernum3/shop.c",
			"src/agent/avernum3/party.c",
			"src/agent/avernum3/commands.c",
			"src/agent/avernum3/events.c",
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

	const server_options = b.addOptions();
	server_options.addOption([]const u8, "version", version);
	const server = b.addExecutable(.{
		.name = "avernum-mcp",
		.root_module = module(b, target, optimize, b.path("src/mcp/main.zig")),
	});
	server.root_module.addImport("common", common);
	server.root_module.addImport("args", b.createModule(.{
		// Command-line arguments, copied from Gaze's lib/args.
		.root_source_file = b.path("lib/args/args.zig"),
		.target = target,
		.optimize = optimize,
	}));
	server.root_module.addOptions("build_options", server_options);
	server.root_module.linkSystemLibrary("user32", .{});
	server.root_module.linkSystemLibrary("gdi32", .{});
	server.root_module.linkSystemLibrary("ole32", .{});
	install(b, server);

	b.installBinFile("README.md", "README.md");
	b.installBinFile("LICENSE", "LICENSE");
}

/// The commit's short hash, with -dirty when tracked files differ from it, or
/// dev outside a git checkout, so that the version a client shows names the
/// build it is connected to.
fn gitVersion(b: *std.Build) []const u8 {
	// Zig would otherwise reuse this function's result in later builds, after new commits and changes too.
	b.graph.poisonCache();
	var code: u8 = 0;
	const output = b.runAllowFail(&.{ "git", "rev-parse", "--short", "HEAD" }, &code, .ignore) catch return "dev";
	const hash = std.mem.trim(u8, output, " \r\n");

	// git diff --quiet exits with 1 when there are changes.
	_ = b.runAllowFail(&.{ "git", "diff", "--quiet", "HEAD" }, &code, .ignore) catch return b.fmt("{s}-dirty", .{hash});
	return hash;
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
