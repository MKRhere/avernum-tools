//! ddraw.dll's window for the games that draw with DirectDraw: Avernum 4 and
//! Avernum 5, in the Windows versions that GOG sells, which run on the same
//! engine.
//!
//! The game takes the whole screen with DirectDraw: it asks for exclusive
//! fullscreen, switches the display to 16-bit colour, draws each frame into a
//! 1024x768 offscreen buffer and blits that onto the primary surface. Here it
//! runs in the scaled window of window.zig instead. DirectDraw stays in normal
//! (windowed) cooperative mode; every surface is RGB565 in system memory, so
//! that the game's 16-bit drawing works on any desktop; and the primary is an
//! offscreen surface, which is drawn scaled into the window after each blit to
//! it.
//!
//! The game reads the keyboard and mouse with DirectInput 7, in the background
//! too, and moves its own cursor by the mouse's movement. Here it reads nothing
//! while its window isn't in front, its cursor follows the Windows cursor over
//! the game, and in Avernum 5 the window's edges scroll the view as the
//! screen's edges do.
//!
//! DirectDraw, DirectInput and DirectSound methods are hooked by patching the
//! vtables that all objects of an interface share, so that DirectDraw's checks
//! of its own interface pointers still pass.

const std = @import("std");
const common = @import("common");
const windows = common.windows;
const directx = common.directx;
const surface = directx.surface;
const direct_input = directx.direct_input;
const direct_sound = directx.direct_sound;
const inventory = @import("inventory.zig");
const window = @import("window.zig");

const game_width = 1024;
const game_height = 768;

/// What differs between the games.
pub const Game = struct {
	/// The game's cursor, two i32s, which it moves by the mouse's movement.
	cursor_x: usize,
	cursor_y: usize,
	/// The band along the screen's edges in which the game scrolls its view
	/// while its cursor is there, in game pixels, or 0 for a game that doesn't.
	scroll_band: i32,
	/// The inventory window's code that Ctrl-click changes.
	inventory: *const inventory.Game,
};

/// Avernum 4 v1.0.1 moves its cursor at 0x407E96 and doesn't scroll at the screen's edges.
pub const avernum4: Game = .{ .cursor_x = 0x956260, .cursor_y = 0x956264, .scroll_band = 0, .inventory = &inventory.avernum4 };
/// Avernum 5 v1.0.1 moves its cursor at 0x454393 and scrolls within 30 pixels of the screen's edges (0x42F570).
pub const avernum5: Game = .{ .cursor_x = 0x4A2768, .cursor_y = 0x4A276C, .scroll_band = 30, .inventory = &inventory.avernum5 };

var game: *const Game = &avernum5;

fn cursorX() *volatile i32 {
	return @ptrFromInt(game.cursor_x);
}

fn cursorY() *volatile i32 {
	return @ptrFromInt(game.cursor_y);
}

/// The DirectInput scan code of F11, which switches the window mode instead of reaching the game.
const scan_code_f11 = 0x57;

var primary: ?*anyopaque = null;
var keyboard: ?*anyopaque = null;
var mouse: ?*anyopaque = null;

const succeeded = directx.succeeded;
const method = directx.method;
const replaceMethod = directx.replaceMethod;

// DirectDraw.

const CreateSurface = *const fn (*anyopaque, *surface.Desc, *?*anyopaque, ?*anyopaque) callconv(.winapi) windows.HRESULT;
const SetCooperativeLevel = *const fn (*anyopaque, ?windows.HWND, windows.DWORD) callconv(.winapi) windows.HRESULT;
const Blt = *const fn (*anyopaque, ?*windows.RECT, ?*anyopaque, ?*windows.RECT, windows.DWORD, ?*anyopaque) callconv(.winapi) windows.HRESULT;
const BltFast = *const fn (*anyopaque, windows.DWORD, windows.DWORD, ?*anyopaque, ?*windows.RECT, windows.DWORD) callconv(.winapi) windows.HRESULT;
const GetSurfaceDc = *const fn (*anyopaque, *?windows.HDC) callconv(.winapi) windows.HRESULT;
const ReleaseSurfaceDc = *const fn (*anyopaque, windows.HDC) callconv(.winapi) windows.HRESULT;

var real_create_surface: CreateSurface = undefined;
var real_set_cooperative_level: SetCooperativeLevel = undefined;
var real_blt: Blt = undefined;
var real_blt_fast: BltFast = undefined;

/// Draws the primary surface into the window, scaled to the view.
fn present() void {
	const target = window.handle orelse return;
	const source = primary orelse return;
	const get_dc: GetSurfaceDc = @ptrFromInt(method(source, surface.get_dc));
	const release_dc: ReleaseSurfaceDc = @ptrFromInt(method(source, surface.release_dc));
	var surface_dc: ?windows.HDC = null;

	if (windows.IsIconic(target) != 0 or !succeeded(get_dc(source, &surface_dc)))
		return;
	defer _ = release_dc(source, surface_dc.?);
	const window_dc = windows.GetDC(target) orelse return;
	defer _ = windows.ReleaseDC(target, window_dc);
	const view = window.view;
	const width = view.right - view.left;
	const height = view.bottom - view.top;

	// Whole multiples of the game's size stay sharp; other sizes are smoothed.
	if (window.wholeMultiple()) {
		_ = windows.SetStretchBltMode(window_dc, windows.COLORONCOLOR);
	} else {
		_ = windows.SetStretchBltMode(window_dc, windows.HALFTONE);
		_ = windows.SetBrushOrgEx(window_dc, 0, 0, null);
	}
	_ = windows.StretchBlt(window_dc, view.left, view.top, width, height, surface_dc.?, 0, 0, game_width, game_height, windows.SRCCOPY);
}

fn blt(target: *anyopaque, rect: ?*windows.RECT, source: ?*anyopaque, source_rect: ?*windows.RECT, flags: windows.DWORD, effects: ?*anyopaque) callconv(.winapi) windows.HRESULT {
	const result = real_blt(target, rect, source, source_rect, flags, effects);

	if (target == primary and succeeded(result))
		present();
	return result;
}

fn bltFast(target: *anyopaque, x: windows.DWORD, y: windows.DWORD, source: ?*anyopaque, source_rect: ?*windows.RECT, flags: windows.DWORD) callconv(.winapi) windows.HRESULT {
	const result = real_blt_fast(target, x, y, source, source_rect, flags);

	if (target == primary and succeeded(result))
		present();
	return result;
}

fn setCooperativeLevel(ddraw: *anyopaque, target: ?windows.HWND, flags: windows.DWORD) callconv(.winapi) windows.HRESULT {
	_ = flags;
	return real_set_cooperative_level(ddraw, target, directx.direct_draw.cooperative_normal);
}

fn setDisplayMode(ddraw: *anyopaque, width: windows.DWORD, height: windows.DWORD, bits: windows.DWORD) callconv(.winapi) windows.HRESULT {
	_ = ddraw;
	_ = width;
	_ = height;
	_ = bits;
	return windows.S_OK;
}

fn restoreDisplayMode(ddraw: *anyopaque) callconv(.winapi) windows.HRESULT {
	_ = ddraw;
	return windows.S_OK;
}

fn createSurface(ddraw: *anyopaque, desc: *surface.Desc, created_surface: *?*anyopaque, outer: ?*anyopaque) callconv(.winapi) windows.HRESULT {
	const is_primary = desc.flags & surface.caps_flag != 0 and desc.caps & surface.caps_primary_surface != 0;
	var copy = desc.*;

	if (is_primary) {
		copy.flags = surface.caps_flag | surface.width_flag | surface.height_flag;
		copy.caps = surface.caps_offscreen_plain;
		copy.width = game_width;
		copy.height = game_height;
	}
	copy.caps = (copy.caps & ~@as(u32, surface.caps_video_memory)) | surface.caps_system_memory;
	if (copy.flags & surface.pixel_format_flag == 0) {
		copy.flags |= surface.pixel_format_flag;
		copy.pixel_format = surface.rgb565;
	}
	const result = real_create_surface(ddraw, &copy, created_surface, outer);
	if (succeeded(result)) {
		if (created_surface.*) |created| {
			if (replaceMethod(created, surface.blt, @intFromPtr(&blt))) |previous|
				real_blt = @ptrFromInt(previous);
			if (replaceMethod(created, surface.blt_fast, @intFromPtr(&bltFast))) |previous|
				real_blt_fast = @ptrFromInt(previous);
			if (is_primary)
				primary = created;
		}
	}
	return result;
}

/// Hooks a new DirectDraw object; DirectDrawCreate in main.zig calls this.
pub fn directDrawCreated(ddraw: *anyopaque) void {
	if (replaceMethod(ddraw, directx.direct_draw.create_surface, @intFromPtr(&createSurface))) |previous|
		real_create_surface = @ptrFromInt(previous);
	if (replaceMethod(ddraw, directx.direct_draw.set_cooperative_level, @intFromPtr(&setCooperativeLevel))) |previous|
		real_set_cooperative_level = @ptrFromInt(previous);
	_ = replaceMethod(ddraw, directx.direct_draw.set_display_mode, @intFromPtr(&setDisplayMode));
	_ = replaceMethod(ddraw, directx.direct_draw.restore_display_mode, @intFromPtr(&restoreDisplayMode));
}

// DirectInput 7: Avernum 4 creates it with DirectInputCreateA, Avernum 5 with DirectInputCreateEx.

const DirectInputCreate = *const fn (windows.HINSTANCE, windows.DWORD, *?*anyopaque, ?*anyopaque) callconv(.winapi) windows.HRESULT;
const DirectInputCreateEx = *const fn (windows.HINSTANCE, windows.DWORD, *const windows.GUID, *?*anyopaque, ?*anyopaque) callconv(.winapi) windows.HRESULT;
const CreateDevice = *const fn (*anyopaque, *const windows.GUID, *?*anyopaque, ?*anyopaque) callconv(.winapi) windows.HRESULT;

var real_direct_input_create: DirectInputCreate = undefined;
var real_direct_input_create_ex: DirectInputCreateEx = undefined;
var real_create_device: CreateDevice = undefined;
var real_get_device_state: direct_input.GetDeviceState = undefined;

const inFront = window.inFront;

fn setCursor(x: i32, y: i32) void {
	cursorX().* = x;
	cursorY().* = y;
}

/// Puts the game's cursor nearest to a point, but out of the scroll band, so the view stays where it is.
fn keepOutOfBand(x: i32, y: i32) void {
	const band = game.scroll_band;
	setCursor(std.math.clamp(x, band, game_width - band), std.math.clamp(y, band, game_height - band));
}

/// Moves the game's cursor to follow the Windows cursor, and returns whether
/// the Windows cursor is over the game's picture, where the game takes the
/// buttons and the wheel too.
///
/// Over the bars beside a picture narrower than the client area, as in
/// borderless fullscreen on a wide monitor, the game's cursor stays on the
/// picture's nearest edge, so pushing at the screen's edge scrolls as it does
/// in fullscreen. Anywhere outside the client area, the title bar included,
/// and while another window is in front, the game's cursor stays out of the
/// scroll band, so the view stops scrolling as soon as the mouse leaves.
fn followCursor() bool {
	const target = window.handle orelse return false;
	const view = window.view;
	const width = view.right - view.left;
	const height = view.bottom - view.top;
	var point: windows.POINT = .{};
	var client: windows.RECT = .{};

	if (!inFront() or width <= 0 or height <= 0 or windows.GetCursorPos(&point) == 0) {
		keepOutOfBand(cursorX().*, cursorY().*);
		return false;
	}
	const over_window = window.cursorOverWindow(target);
	_ = windows.ScreenToClient(target, &point);
	_ = windows.GetClientRect(target, &client);
	const x = @divFloor((point.x - view.left) * game_width, width);
	const y = @divFloor((point.y - view.top) * game_height, height);
	const in_client = over_window and point.x >= 0 and point.x < client.right and point.y >= 0 and point.y < client.bottom;

	if (in_client and x >= 0 and x < game_width and y >= 0 and y < game_height) {
		setCursor(x, y);
		return true;
	}
	if (in_client)
		setCursor(std.math.clamp(x, 0, game_width - 1), std.math.clamp(y, 0, game_height - 1))
	else
		keepOutOfBand(x, y);
	return false;
}

fn getDeviceState(device: *anyopaque, size: windows.DWORD, data: [*]u8) callconv(.winapi) windows.HRESULT {
	const result = real_get_device_state(device, size, data);

	if (!succeeded(result)) {
		const acquire: direct_input.Acquire = @ptrFromInt(method(device, direct_input.acquire));
		_ = acquire(device);
		@memset(data[0..size], 0);
	}
	if (device == keyboard and size == 256) {
		// The device reads the whole system's keyboard: keys typed into other windows aren't the game's.
		if (!inFront())
			@memset(data[0..size], 0);
		data[scan_code_f11] = 0;
		return windows.S_OK;
	}
	if (device == mouse and size >= @sizeOf(direct_input.MouseState)) {
		const state: *align(1) direct_input.MouseState = @ptrCast(data);

		state.x = 0;
		state.y = 0;
		if (!followCursor()) {
			state.z = 0;
			state.buttons = .{ 0, 0, 0, 0 };
		}
		return windows.S_OK;
	}
	return result;
}

fn createDevice(input: *anyopaque, guid: *const windows.GUID, device: *?*anyopaque, outer: ?*anyopaque) callconv(.winapi) windows.HRESULT {
	const result = real_create_device(input, guid, device, outer);

	if (succeeded(result)) {
		if (device.*) |created| {
			if (replaceMethod(created, direct_input.get_device_state, @intFromPtr(&getDeviceState))) |previous|
				real_get_device_state = @ptrFromInt(previous);
			if (std.meta.eql(guid.*, direct_input.keyboard_guid))
				keyboard = created
			else if (std.meta.eql(guid.*, direct_input.mouse_guid))
				mouse = created;
		}
	}
	return result;
}

fn directInputCreated(input: *anyopaque) void {
	if (replaceMethod(input, direct_input.create_device, @intFromPtr(&createDevice))) |previous|
		real_create_device = @ptrFromInt(previous);
}

fn directInputCreateA(instance: windows.HINSTANCE, version: windows.DWORD, input: *?*anyopaque, outer: ?*anyopaque) callconv(.winapi) windows.HRESULT {
	const result = real_direct_input_create(instance, version, input, outer);

	if (succeeded(result)) {
		if (input.*) |created|
			directInputCreated(created);
	}
	return result;
}

fn directInputCreateEx(instance: windows.HINSTANCE, version: windows.DWORD, iid: *const windows.GUID, input: *?*anyopaque, outer: ?*anyopaque) callconv(.winapi) windows.HRESULT {
	const result = real_direct_input_create_ex(instance, version, iid, input, outer);

	if (succeeded(result)) {
		if (input.*) |created|
			directInputCreated(created);
	}
	return result;
}

// DirectSound: the game creates its sound buffers without DSBCAPS_GLOBALFOCUS,
// so DirectSound would mute them whenever another window is in front.

const DirectSoundCreate = *const fn (?*const windows.GUID, *?*anyopaque, ?*anyopaque) callconv(.winapi) windows.HRESULT;
const CreateSoundBuffer = *const fn (*anyopaque, *const direct_sound.BufferDesc, *?*anyopaque, ?*anyopaque) callconv(.winapi) windows.HRESULT;

var real_direct_sound_create: DirectSoundCreate = undefined;
var real_create_sound_buffer: CreateSoundBuffer = undefined;

fn createSoundBuffer(sound: *anyopaque, desc: *const direct_sound.BufferDesc, buffer: *?*anyopaque, outer: ?*anyopaque) callconv(.winapi) windows.HRESULT {
	var copy = std.mem.zeroes(direct_sound.BufferDesc);
	const size = @min(desc.size, @sizeOf(direct_sound.BufferDesc));

	@memcpy(std.mem.asBytes(&copy)[0..size], std.mem.asBytes(desc)[0..size]);
	// A primary buffer doesn't take the flag.
	if (copy.flags & direct_sound.buffer_primary == 0)
		copy.flags |= direct_sound.buffer_global_focus;
	return real_create_sound_buffer(sound, &copy, buffer, outer);
}

fn directSoundCreate(guid: ?*const windows.GUID, sound: *?*anyopaque, outer: ?*anyopaque) callconv(.winapi) windows.HRESULT {
	const result = real_direct_sound_create(guid, sound, outer);

	if (succeeded(result)) {
		if (sound.*) |created| {
			if (replaceMethod(created, direct_sound.create_sound_buffer, @intFromPtr(&createSoundBuffer))) |previous|
				real_create_sound_buffer = @ptrFromInt(previous);
		}
	}
	return result;
}

// The window.

/// Both games call their window class WINXCLASS.
const game_class = "WINXCLASS";

const game_size: window.Size = .{ .width = game_width, .height = game_height };

/// Avernum 4 creates its window with CreateWindowExA.
fn createWindowExA(extended_style: windows.DWORD, class_name: ?[*:0]const u8, title: ?[*:0]const u8, style: windows.DWORD, x: c_int, y: c_int,
	width: c_int, height: c_int, parent: ?windows.HWND, menu: ?*anyopaque, instance: ?windows.HINSTANCE, parameter: ?*anyopaque) callconv(.winapi) ?windows.HWND
{
	if (window.handle != null or !window.isClass(u8, class_name, game_class))
		return windows.CreateWindowExA(extended_style, class_name, title, style, x, y, width, height, parent, menu, instance, parameter);
	const created = windows.CreateWindowExA(extended_style, class_name, title, window.style(style),
		0, 0, game_width, game_height, parent, menu, instance, parameter) orelse return null;
	window.take(created, game_size);
	return created;
}

/// Avernum 5 creates its window with CreateWindowExW.
fn createWindowExW(extended_style: windows.DWORD, class_name: ?[*:0]const u16, title: ?[*:0]const u16, style: windows.DWORD, x: c_int, y: c_int,
	width: c_int, height: c_int, parent: ?windows.HWND, menu: ?*anyopaque, instance: ?windows.HINSTANCE, parameter: ?*anyopaque) callconv(.winapi) ?windows.HWND
{
	if (window.handle != null or !window.isClass(u16, class_name, game_class))
		return windows.CreateWindowExW(extended_style, class_name, title, style, x, y, width, height, parent, menu, instance, parameter);
	const created = windows.CreateWindowExW(extended_style, class_name, title, window.style(style),
		0, 0, game_width, game_height, parent, menu, instance, parameter) orelse return null;
	window.take(created, game_size);
	return created;
}

/// The game sizes its screen and its buffer by the desktop's rectangle; it gets the game's size instead.
fn getWindowRect(target: windows.HWND, rect: *windows.RECT) callconv(.winapi) windows.BOOL {
	if (target == windows.GetDesktopWindow()) {
		rect.* = .{ .right = game_width, .bottom = game_height };
		return 1;
	}
	return windows.GetWindowRect(target, rect);
}

fn replace(library: []const u8, function: common.image.Import, replacement: usize) usize {
	return common.image.replaceImport(library, function, replacement);
}

/// Hooks the game's imports; called once when the DLL is loaded into the game.
/// A function that the game doesn't import stays as it is.
pub fn start(started: *const Game) void {
	game = started;
	window.present = present;
	_ = windows.SetProcessDpiAwarenessContext(windows.DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	_ = replace("USER32.dll", .{ .name = "CreateWindowExA" }, @intFromPtr(&createWindowExA));
	_ = replace("USER32.dll", .{ .name = "CreateWindowExW" }, @intFromPtr(&createWindowExW));
	_ = replace("USER32.dll", .{ .name = "GetWindowRect" }, @intFromPtr(&getWindowRect));
	_ = replace("USER32.dll", .{ .name = "MoveWindow" }, @intFromPtr(&window.moveWindow));
	_ = replace("USER32.dll", .{ .name = "ShowCursor" }, @intFromPtr(&window.showCursor));
	const direct_input_create = replace("DINPUT.dll", .{ .name = "DirectInputCreateA" }, @intFromPtr(&directInputCreateA));
	if (direct_input_create != 0)
		real_direct_input_create = @ptrFromInt(direct_input_create);
	const direct_input_create_ex = replace("DINPUT.dll", .{ .name = "DirectInputCreateEx" }, @intFromPtr(&directInputCreateEx));
	if (direct_input_create_ex != 0)
		real_direct_input_create_ex = @ptrFromInt(direct_input_create_ex);
	// The game imports DirectSoundCreate by its ordinal.
	const direct_sound_create = replace("DSOUND.dll", .{ .ordinal = 1 }, @intFromPtr(&directSoundCreate));
	if (direct_sound_create != 0)
		real_direct_sound_create = @ptrFromInt(direct_sound_create);
	inventory.start(game.inventory);
}
