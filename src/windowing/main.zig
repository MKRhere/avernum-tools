//! ddraw.dll: windows for the Avernum games. Windows loads it from the game's
//! folder instead of the system's ddraw.dll.
//!
//! The DLL identifies the game by its executable and starts that game's window
//! code. In any other program it passes DirectDraw on to the system's ddraw.dll
//! and changes nothing.

const std = @import("std");
const common = @import("common");
const windows = common.windows;
const directdraw = @import("directdraw.zig");

/// Inside the game there is nowhere to show a panic's message, and the default handler's stack traces add over 300 KB.
pub const panic = std.debug.no_panic;

comptime {
	// gdi.c hooks the game's functions through hook.h.
	_ = common.hook;
}

/// The window code of the games that draw with GDI, in gdi.c.
extern fn avernum1_window_start(instance: windows.HINSTANCE) void;
extern fn avernum2_window_start(instance: windows.HINSTANCE) void;
extern fn avernum3_window_start(instance: windows.HINSTANCE) void;
extern fn blades_window_start(instance: windows.HINSTANCE) void;

const DirectDrawCreateFunction = *const fn (?*anyopaque, *?*anyopaque, ?*anyopaque) callconv(.winapi) windows.HRESULT;

var game: common.games.Game = .unknown;
var system_direct_draw_create: ?DirectDrawCreateFunction = null;

/// The system's DirectDrawCreate, loaded on the first call rather than in DllMain, where loading a library isn't safe.
fn systemDirectDrawCreate() ?DirectDrawCreateFunction {
	const file = std.unicode.utf8ToUtf16LeStringLiteral("\\ddraw.dll");
	var path: [windows.MAX_PATH:0]u16 = undefined;
	const length = windows.GetSystemDirectoryW(&path, windows.MAX_PATH);

	if (length == 0 or length + file.len >= windows.MAX_PATH)
		return null;
	@memcpy(path[length..][0 .. file.len + 1], file[0 .. file.len + 1]);
	const library = windows.LoadLibraryW(&path) orelse return null;
	return @ptrCast(windows.GetProcAddress(library, "DirectDrawCreate") orelse return null);
}

export fn DirectDrawCreate(guid: ?*anyopaque, ddraw: *?*anyopaque, outer: ?*anyopaque) callconv(.winapi) windows.HRESULT {
	ddraw.* = null;
	// Avernum 1, 2 and 3 and Blades of Avernum treat a failed DirectDrawCreate
	// as "DirectDraw is not installed": they don't ask about the resolution and
	// don't switch the display mode.
	if (game == .avernum_1 or game == .avernum_2 or game == .avernum_3 or game == .blades)
		return windows.E_FAIL;
	if (system_direct_draw_create == null)
		system_direct_draw_create = systemDirectDrawCreate();
	const create = system_direct_draw_create orelse return windows.E_FAIL;
	const result = create(guid, ddraw, outer);
	if ((game == .avernum_4 or game == .avernum_5) and result >= 0) {
		if (ddraw.*) |created|
			directdraw.directDrawCreated(created);
	}
	return result;
}

pub export fn DllMain(instance: windows.HINSTANCE, reason: windows.DWORD, reserved: ?*anyopaque) callconv(.winapi) windows.BOOL {
	_ = reserved;
	if (reason == windows.DLL_PROCESS_ATTACH) {
		game = common.games.identify();
		switch (game) {
			.avernum_1 => avernum1_window_start(instance),
			.avernum_2 => avernum2_window_start(instance),
			.avernum_3 => avernum3_window_start(instance),
			.avernum_4 => directdraw.start(&directdraw.avernum4),
			.avernum_5 => directdraw.start(&directdraw.avernum5),
			.blades => blades_window_start(instance),
			// Avernum 6 doesn't load ddraw.dll; its window is in opengl32.dll.
			.avernum_6, .unknown => {},
		}
	}
	return 1;
}
