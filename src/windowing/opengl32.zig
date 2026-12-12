//! opengl32.dll: the window of Avernum 6, which draws with OpenGL and doesn't
//! load ddraw.dll. Windows loads it from the game's folder instead of the
//! system's opengl32.dll.
//!
//! The DLL exports every function of the system's opengl32.dll, and each jumps
//! to the system's function. The system's DLL is loaded on the first call
//! rather than in DllMain, where loading a library isn't safe. In Avernum 6 a
//! few of the functions go to opengl.zig instead; in any other program the DLL
//! changes nothing.
//!
//! Other DLLs in the process can import their OpenGL functions from this DLL
//! too, since Windows matches an import of opengl32.dll with the one already
//! loaded, so it has to export all of them.

const std = @import("std");
const common = @import("common");
const windows = common.windows;
const opengl = @import("opengl.zig");
const names = @import("opengl32_exports.zig").names;

/// Inside the game there is nowhere to show a panic's message, and the default handler's stack traces add over 300 KB.
pub const panic = std.debug.no_panic;

/// Where each export jumps: to its resolver until the system's DLL is loaded,
/// then to the system's function or to its replacement.
var targets: [names.len]?*const anyopaque = initial: {
	@setEvalBranchQuota(10_000_000);
	var initial: [names.len]?*const anyopaque = undefined;
	for (&initial, 0..) |*target, i|
		target.* = &Export(i).resolve;
	break :initial initial;
};

/// The system's functions, once its DLL is loaded.
var functions: [names.len]?*const anyopaque = @splat(null);
var loaded = false;

/// The functions of Avernum 6 that opengl.zig replaces.
const replacements = [_]struct { name: []const u8, function: *const anyopaque }{
	.{ .name = "wglMakeCurrent", .function = &opengl.makeCurrent },
	.{ .name = "wglDeleteContext", .function = &opengl.deleteContext },
	.{ .name = "glReadBuffer", .function = &opengl.readBuffer },
	.{ .name = "glGetIntegerv", .function = &opengl.getIntegerv },
};

fn index(comptime name: []const u8) usize {
	@setEvalBranchQuota(100_000);
	for (names, 0..) |candidate, i| {
		if (std.mem.eql(u8, candidate, name))
			return i;
	}
	@compileError("opengl32.dll doesn't export " ++ name);
}

/// The system's function of this name, of type T.
pub fn system(comptime name: []const u8, comptime T: type) T {
	return @ptrCast(functions[comptime index(name)]);
}

fn load() callconv(.c) void {
	if (loaded)
		return;
	const file = std.unicode.utf8ToUtf16LeStringLiteral("\\opengl32.dll");
	var path: [windows.MAX_PATH:0]u16 = undefined;
	const length = windows.GetSystemDirectoryW(&path, windows.MAX_PATH);

	if (length != 0 and length + file.len < windows.MAX_PATH) {
		@memcpy(path[length..][0 .. file.len + 1], file[0 .. file.len + 1]);
		if (windows.LoadLibraryW(&path)) |library| {
			inline for (names, 0..) |name, i|
				functions[i] = @ptrCast(windows.GetProcAddress(library, name ++ "\x00"));
		}
	}
	// A function the system doesn't have jumps to address 0, which fails at once.
	targets = functions;
	if (opengl.started) {
		inline for (replacements) |replacement|
			targets[comptime index(replacement.name)] = replacement.function;
	}
	loaded = true;
}

/// The export of function i, and its resolver, which loads the system's DLL and then jumps where the export now goes.
///
/// The assembly names targets and load by their symbols, which on 32-bit
/// Windows start with an underscore: an operand of a naked function would be
/// copied onto the stack, over the caller's arguments.
fn Export(comptime i: usize) type {
	const target = std.fmt.comptimePrint("_opengl32_targets+{d}", .{i * @sizeOf(usize)});

	return struct {
		fn jump() callconv(.naked) noreturn {
			asm volatile ("jmp *" ++ target);
		}

		fn resolve() callconv(.naked) noreturn {
			// The registers are kept for the function, which takes its arguments on the stack.
			asm volatile (
				\\pushal
				\\call _opengl32_load
				\\popal
				\\jmp *
			++ target);
		}
	};
}

comptime {
	@export(&targets, .{ .name = "opengl32_targets", .visibility = .hidden });
	@export(&load, .{ .name = "opengl32_load", .visibility = .hidden });
	@setEvalBranchQuota(10_000_000);
	for (names, 0..) |name, i|
		@export(&Export(i).jump, .{ .name = name });
	// The C runtime's entry point calls DllMain; it isn't one of the DLL's exports.
	@export(&dllMain, .{ .name = "DllMain", .visibility = .hidden });
}

fn dllMain(instance: windows.HINSTANCE, reason: windows.DWORD, reserved: ?*anyopaque) callconv(.winapi) windows.BOOL {
	_ = instance;
	_ = reserved;
	if (reason == windows.DLL_PROCESS_ATTACH and common.games.identify() == .avernum_6)
		opengl.start();
	return 1;
}
