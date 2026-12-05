//! ddraw.dll's window for Avernum 5 v1.0.1 (2008).
//!
//! The game takes the whole screen with DirectDraw: it asks for exclusive
//! fullscreen, switches the display to 16-bit colour, draws each frame into a
//! 1024x768 offscreen buffer and blits that onto the primary surface. Here it
//! runs in a normal window instead. DirectDraw stays in normal (windowed)
//! cooperative mode; every surface is RGB565 in system memory, so that the
//! game's 16-bit drawing works on any desktop; and the primary is an offscreen
//! surface, which is drawn scaled into the window after each blit to it.
//!
//! The game reads the keyboard and mouse with DirectInput 7, in the background
//! too, and moves its own cursor by the mouse's movement. Here it reads nothing
//! while its window isn't in front, and its cursor follows the Windows cursor
//! over the game.
//!
//! DirectDraw, DirectInput and DirectSound methods are hooked by patching the
//! vtables that all objects of an interface share, so that DirectDraw's checks
//! of its own interface pointers still pass.

const std = @import("std");
const common = @import("common");
const windows = common.windows;

const game_width = 1024;
const game_height = 768;

/// The game's cursor, which it moves by the mouse's movement (0x454393).
const cursor_x: *volatile i32 = @ptrFromInt(0x4A2768);
const cursor_y: *volatile i32 = @ptrFromInt(0x4A276C);

/// The DirectInput scan code of F11, which switches the window mode instead of reaching the game.
const scan_code_f11 = 0x57;

var window: ?windows.HWND = null;
var game_proc: windows.WNDPROC = undefined;
var primary: ?*anyopaque = null;
var keyboard: ?*anyopaque = null;
var mouse: ?*anyopaque = null;
/// The part of the client area that shows the game, in 4:3.
var view: windows.RECT = .{};
var fullscreen = false;
/// Where the window was when it last left windowed mode; empty until then.
var windowed_rect: windows.RECT = .{};

// COM interfaces, by the index of each method in their vtables.

/// A COM object: its first field points to the methods of its interface.
const Object = extern struct {
	methods: [*]usize,
};

fn method(object: *anyopaque, index: usize) usize {
	return @as(*Object, @ptrCast(@alignCast(object))).methods[index];
}

/// Replaces a method in the vtable of an object's interface and returns the one that was there,
/// or null if it was already replaced through another object of the interface.
fn replaceMethod(object: *anyopaque, index: usize, replacement: usize) ?usize {
	const slot = &@as(*Object, @ptrCast(@alignCast(object))).methods[index];
	var protection: windows.DWORD = undefined;

	if (slot.* == replacement)
		return null;
	const previous = slot.*;
	_ = windows.VirtualProtect(slot, @sizeOf(usize), windows.PAGE_EXECUTE_READWRITE, &protection);
	slot.* = replacement;
	_ = windows.VirtualProtect(slot, @sizeOf(usize), protection, &protection);
	return previous;
}

fn succeeded(result: windows.HRESULT) bool {
	return result >= 0;
}

// DirectDraw (version 1 interfaces).

const direct_draw_create_surface = 6;
const direct_draw_restore_display_mode = 19;
const direct_draw_set_cooperative_level = 20;
const direct_draw_set_display_mode = 21;
const surface_blt = 5;
const surface_blt_fast = 7;
const surface_get_dc = 17;
const surface_release_dc = 26;

const caps_flag = 0x1;
const height_flag = 0x2;
const width_flag = 0x4;
const pixel_format_flag = 0x1000;
const caps_offscreen_plain = 0x40;
const caps_primary_surface = 0x200;
const caps_system_memory = 0x800;
const caps_video_memory = 0x4000;
const pixel_format_rgb = 0x40;
const cooperative_normal = 0x8;

const PixelFormat = extern struct {
	size: u32,
	flags: u32,
	four_cc: u32,
	bit_count: u32,
	red_mask: u32,
	green_mask: u32,
	blue_mask: u32,
	alpha_mask: u32,
};

const SurfaceDesc = extern struct {
	size: u32,
	flags: u32,
	height: u32,
	width: u32,
	pitch: i32,
	back_buffer_count: u32,
	refresh_rate: u32,
	alpha_bit_depth: u32,
	reserved: u32,
	surface: ?*anyopaque,
	color_keys: [4][2]u32,
	pixel_format: PixelFormat,
	caps: u32,
};

comptime {
	// DDSURFACEDESC, which the game passes as 0x6C bytes.
	std.debug.assert(@sizeOf(SurfaceDesc) == 0x6C);
}

const rgb565 = PixelFormat{
	.size = @sizeOf(PixelFormat),
	.flags = pixel_format_rgb,
	.four_cc = 0,
	.bit_count = 16,
	.red_mask = 0xF800,
	.green_mask = 0x07E0,
	.blue_mask = 0x001F,
	.alpha_mask = 0,
};

const CreateSurface = *const fn (*anyopaque, *SurfaceDesc, *?*anyopaque, ?*anyopaque) callconv(.winapi) windows.HRESULT;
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
	const target = window orelse return;
	const surface = primary orelse return;
	const get_dc: GetSurfaceDc = @ptrFromInt(method(surface, surface_get_dc));
	const release_dc: ReleaseSurfaceDc = @ptrFromInt(method(surface, surface_release_dc));
	var surface_dc: ?windows.HDC = null;

	if (windows.IsIconic(target) != 0 or !succeeded(get_dc(surface, &surface_dc)))
		return;
	defer _ = release_dc(surface, surface_dc.?);
	const window_dc = windows.GetDC(target) orelse return;
	defer _ = windows.ReleaseDC(target, window_dc);
	const width = view.right - view.left;
	const height = view.bottom - view.top;

	// Whole multiples of the game's size stay sharp; other sizes are smoothed.
	if (@mod(height, game_height) == 0) {
		_ = windows.SetStretchBltMode(window_dc, windows.COLORONCOLOR);
	} else {
		_ = windows.SetStretchBltMode(window_dc, windows.HALFTONE);
		_ = windows.SetBrushOrgEx(window_dc, 0, 0, null);
	}
	_ = windows.StretchBlt(window_dc, view.left, view.top, width, height, surface_dc.?, 0, 0, game_width, game_height, windows.SRCCOPY);
}

fn blt(surface: *anyopaque, rect: ?*windows.RECT, source: ?*anyopaque, source_rect: ?*windows.RECT, flags: windows.DWORD, effects: ?*anyopaque) callconv(.winapi) windows.HRESULT {
	const result = real_blt(surface, rect, source, source_rect, flags, effects);

	if (surface == primary and succeeded(result))
		present();
	return result;
}

fn bltFast(surface: *anyopaque, x: windows.DWORD, y: windows.DWORD, source: ?*anyopaque, source_rect: ?*windows.RECT, flags: windows.DWORD) callconv(.winapi) windows.HRESULT {
	const result = real_blt_fast(surface, x, y, source, source_rect, flags);

	if (surface == primary and succeeded(result))
		present();
	return result;
}

fn setCooperativeLevel(ddraw: *anyopaque, target: ?windows.HWND, flags: windows.DWORD) callconv(.winapi) windows.HRESULT {
	_ = flags;
	return real_set_cooperative_level(ddraw, target, cooperative_normal);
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

fn createSurface(ddraw: *anyopaque, desc: *SurfaceDesc, surface: *?*anyopaque, outer: ?*anyopaque) callconv(.winapi) windows.HRESULT {
	const is_primary = desc.flags & caps_flag != 0 and desc.caps & caps_primary_surface != 0;
	var copy = desc.*;

	if (is_primary) {
		copy.flags = caps_flag | width_flag | height_flag;
		copy.caps = caps_offscreen_plain;
		copy.width = game_width;
		copy.height = game_height;
	}
	copy.caps = (copy.caps & ~@as(u32, caps_video_memory)) | caps_system_memory;
	if (copy.flags & pixel_format_flag == 0) {
		copy.flags |= pixel_format_flag;
		copy.pixel_format = rgb565;
	}
	const result = real_create_surface(ddraw, &copy, surface, outer);
	if (succeeded(result)) {
		if (surface.*) |created| {
			if (replaceMethod(created, surface_blt, @intFromPtr(&blt))) |previous|
				real_blt = @ptrFromInt(previous);
			if (replaceMethod(created, surface_blt_fast, @intFromPtr(&bltFast))) |previous|
				real_blt_fast = @ptrFromInt(previous);
			if (is_primary)
				primary = created;
		}
	}
	return result;
}

/// Hooks a new DirectDraw object; DirectDrawCreate in main.zig calls this.
pub fn directDrawCreated(ddraw: *anyopaque) void {
	if (replaceMethod(ddraw, direct_draw_create_surface, @intFromPtr(&createSurface))) |previous|
		real_create_surface = @ptrFromInt(previous);
	if (replaceMethod(ddraw, direct_draw_set_cooperative_level, @intFromPtr(&setCooperativeLevel))) |previous|
		real_set_cooperative_level = @ptrFromInt(previous);
	_ = replaceMethod(ddraw, direct_draw_set_display_mode, @intFromPtr(&setDisplayMode));
	_ = replaceMethod(ddraw, direct_draw_restore_display_mode, @intFromPtr(&restoreDisplayMode));
}

// DirectInput 7.

const input_create_device = 3;
const device_acquire = 7;
const device_get_device_state = 9;

const keyboard_guid = windows.GUID{ .data1 = 0x6F1D2B61, .data2 = 0xD5A0, .data3 = 0x11CF, .data4 = .{ 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const mouse_guid = windows.GUID{ .data1 = 0x6F1D2B60, .data2 = 0xD5A0, .data3 = 0x11CF, .data4 = .{ 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };

/// DIMOUSESTATE: movement since the last read, the wheel, and the buttons (0x80 while held).
const MouseState = extern struct {
	x: i32,
	y: i32,
	z: i32,
	buttons: [4]u8,
};

const DirectInputCreateEx = *const fn (windows.HINSTANCE, windows.DWORD, *const windows.GUID, *?*anyopaque, ?*anyopaque) callconv(.winapi) windows.HRESULT;
const CreateDevice = *const fn (*anyopaque, *const windows.GUID, *?*anyopaque, ?*anyopaque) callconv(.winapi) windows.HRESULT;
const GetDeviceState = *const fn (*anyopaque, windows.DWORD, [*]u8) callconv(.winapi) windows.HRESULT;
const Acquire = *const fn (*anyopaque) callconv(.winapi) windows.HRESULT;

var real_direct_input_create_ex: DirectInputCreateEx = undefined;
var real_create_device: CreateDevice = undefined;
var real_get_device_state: GetDeviceState = undefined;

fn inFront() bool {
	const target = window orelse return false;
	return windows.GetForegroundWindow() == target;
}

/// The Windows cursor in game coordinates, if the window is in front and the cursor is over the game.
fn cursorOverGame() ?windows.POINT {
	const target = window orelse return null;
	var point: windows.POINT = .{};

	if (!inFront() or windows.GetCursorPos(&point) == 0 or windows.ScreenToClient(target, &point) == 0)
		return null;
	if (point.x < view.left or point.x >= view.right or point.y < view.top or point.y >= view.bottom)
		return null;
	return .{
		.x = @divTrunc((point.x - view.left) * game_width, view.right - view.left),
		.y = @divTrunc((point.y - view.top) * game_height, view.bottom - view.top),
	};
}

fn getDeviceState(device: *anyopaque, size: windows.DWORD, data: [*]u8) callconv(.winapi) windows.HRESULT {
	const result = real_get_device_state(device, size, data);

	if (!succeeded(result)) {
		const acquire: Acquire = @ptrFromInt(method(device, device_acquire));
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
	if (device == mouse and size >= @sizeOf(MouseState)) {
		const state: *align(1) MouseState = @ptrCast(data);

		state.x = 0;
		state.y = 0;
		if (cursorOverGame()) |point| {
			cursor_x.* = point.x;
			cursor_y.* = point.y;
		} else {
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
			if (replaceMethod(created, device_get_device_state, @intFromPtr(&getDeviceState))) |previous|
				real_get_device_state = @ptrFromInt(previous);
			if (std.meta.eql(guid.*, keyboard_guid))
				keyboard = created
			else if (std.meta.eql(guid.*, mouse_guid))
				mouse = created;
		}
	}
	return result;
}

fn directInputCreateEx(instance: windows.HINSTANCE, version: windows.DWORD, iid: *const windows.GUID, input: *?*anyopaque, outer: ?*anyopaque) callconv(.winapi) windows.HRESULT {
	const result = real_direct_input_create_ex(instance, version, iid, input, outer);

	if (succeeded(result)) {
		if (input.*) |created| {
			if (replaceMethod(created, input_create_device, @intFromPtr(&createDevice))) |previous|
				real_create_device = @ptrFromInt(previous);
		}
	}
	return result;
}

// DirectSound: the game creates its sound buffers without DSBCAPS_GLOBALFOCUS,
// so DirectSound would mute them whenever another window is in front.

const sound_create_sound_buffer = 3;
const buffer_primary = 0x1;
const buffer_global_focus = 0x8000;

/// DSBUFFERDESC; the algorithm is only there when size says so.
const BufferDesc = extern struct {
	size: u32,
	flags: u32,
	buffer_bytes: u32,
	reserved: u32,
	format: ?*anyopaque,
	algorithm: windows.GUID,
};

const DirectSoundCreate = *const fn (?*const windows.GUID, *?*anyopaque, ?*anyopaque) callconv(.winapi) windows.HRESULT;
const CreateSoundBuffer = *const fn (*anyopaque, *const BufferDesc, *?*anyopaque, ?*anyopaque) callconv(.winapi) windows.HRESULT;

var real_direct_sound_create: DirectSoundCreate = undefined;
var real_create_sound_buffer: CreateSoundBuffer = undefined;

fn createSoundBuffer(sound: *anyopaque, desc: *const BufferDesc, buffer: *?*anyopaque, outer: ?*anyopaque) callconv(.winapi) windows.HRESULT {
	var copy = std.mem.zeroes(BufferDesc);
	const size = @min(desc.size, @sizeOf(BufferDesc));

	@memcpy(std.mem.asBytes(&copy)[0..size], std.mem.asBytes(desc)[0..size]);
	// A primary buffer doesn't take the flag.
	if (copy.flags & buffer_primary == 0)
		copy.flags |= buffer_global_focus;
	return real_create_sound_buffer(sound, &copy, buffer, outer);
}

fn directSoundCreate(guid: ?*const windows.GUID, sound: *?*anyopaque, outer: ?*anyopaque) callconv(.winapi) windows.HRESULT {
	const result = real_direct_sound_create(guid, sound, outer);

	if (succeeded(result)) {
		if (sound.*) |created| {
			if (replaceMethod(created, sound_create_sound_buffer, @intFromPtr(&createSoundBuffer))) |previous|
				real_create_sound_buffer = @ptrFromInt(previous);
		}
	}
	return result;
}

// The window.

/// Fits the largest 4:3 rectangle in a client area of this size.
fn setView(width: i32, height: i32) void {
	var view_height = @min(height, @divTrunc(width * 3, 4));
	// A height that is a multiple of 3 has a whole 4:3 width.
	view_height = @max(view_height - @mod(view_height, 3), 3);
	const view_width = @divExact(view_height, 3) * 4;

	view.left = @divTrunc(width - view_width, 2);
	view.top = @divTrunc(height - view_height, 2);
	view.right = view.left + view_width;
	view.bottom = view.top + view_height;
}

fn frameSize(target: windows.HWND, style: windows.DWORD) windows.POINT {
	var rect: windows.RECT = .{};

	_ = windows.AdjustWindowRectExForDpi(&rect, style, 0, 0, windows.GetDpiForWindow(target));
	return .{ .x = rect.right - rect.left, .y = rect.bottom - rect.top };
}

fn monitorOf(target: windows.HWND) windows.MONITORINFO {
	var information: windows.MONITORINFO = .{};

	if (windows.MonitorFromWindow(target, windows.MONITOR_DEFAULTTONEAREST)) |monitor|
		_ = windows.GetMonitorInfoW(monitor, &information);
	return information;
}

/// A window rectangle centred in the work area, with the largest whole-number scale that fits.
fn defaultWindowedRect(target: windows.HWND) windows.RECT {
	const work = monitorOf(target).work;
	const frame = frameSize(target, windows.WS_OVERLAPPEDWINDOW);
	const work_width = work.right - work.left;
	const work_height = work.bottom - work.top;
	const factor = @max(@min(@divTrunc(work_width - frame.x, game_width), @divTrunc(work_height - frame.y, game_height)), 1);
	const width = game_width * factor + frame.x;
	const height = game_height * factor + frame.y;
	const left = work.left + @divTrunc(work_width - width, 2);
	const top = work.top + @divTrunc(work_height - height, 2);

	return .{ .left = left, .top = top, .right = left + width, .bottom = top + height };
}

fn setFullscreen(enable: bool) void {
	const target = window orelse return;
	var rect: windows.RECT = undefined;

	if (enable) {
		_ = windows.GetWindowRect(target, &windowed_rect);
		rect = monitorOf(target).monitor;
	} else if (windowed_rect.right == windowed_rect.left) {
		rect = defaultWindowedRect(target);
	} else {
		rect = windowed_rect;
	}
	fullscreen = enable;
	const style: u32 = @bitCast(windows.GetWindowLongW(target, windows.GWL_STYLE));
	const new_style = (style & windows.WS_VISIBLE) | windows.WS_CLIPCHILDREN | (if (enable) windows.WS_POPUP else windows.WS_OVERLAPPEDWINDOW);
	_ = windows.SetWindowLongW(target, windows.GWL_STYLE, @bitCast(new_style));
	_ = windows.SetWindowPos(target, null, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
		windows.SWP_NOZORDER | windows.SWP_NOACTIVATE | windows.SWP_FRAMECHANGED);
}

/// Changes the window rectangle that the user is dragging so that the client area is 4:3.
fn keepAspect(target: windows.HWND, edge: usize, rect: *windows.RECT) void {
	const frame = frameSize(target, @bitCast(windows.GetWindowLongW(target, windows.GWL_STYLE)));
	var width = rect.right - rect.left - frame.x;
	var height = rect.bottom - rect.top - frame.y;

	if (edge != windows.WMSZ_TOP and edge != windows.WMSZ_BOTTOM)
		height = @divTrunc(width * 3, 4);
	// A height that is a multiple of 3 has a whole 4:3 width.
	height = @max(height - @mod(height, 3), 3);
	width = @divExact(height, 3) * 4;
	if (edge == windows.WMSZ_LEFT or edge == windows.WMSZ_TOPLEFT or edge == windows.WMSZ_BOTTOMLEFT)
		rect.left = rect.right - width - frame.x
	else
		rect.right = rect.left + width + frame.x;
	if (edge == windows.WMSZ_TOP or edge == windows.WMSZ_TOPLEFT or edge == windows.WMSZ_TOPRIGHT)
		rect.top = rect.bottom - height - frame.y
	else
		rect.bottom = rect.top + height + frame.y;
}

fn windowProc(target: windows.HWND, message: windows.UINT, wparam: usize, lparam: isize) callconv(.winapi) isize {
	switch (message) {
		// The game stops running while it isn't active, and it isn't told when another window comes in front.
		windows.WM_ACTIVATEAPP => if (wparam == 0) return 0,
		windows.WM_ACTIVATE => if (wparam & 0xFFFF == windows.WA_INACTIVE) return 0,
		windows.WM_KILLFOCUS => return 0,
		// Bit 30 marks auto-repeat.
		windows.WM_KEYDOWN => if (wparam == windows.VK_F11) {
			if (lparam & (1 << 30) == 0)
				setFullscreen(!fullscreen);
			return 0;
		},
		windows.WM_SIZING => if (!fullscreen) {
			keepAspect(target, wparam, @ptrFromInt(@as(usize, @bitCast(lparam))));
			return 1;
		},
		windows.WM_SIZE => if (wparam != windows.SIZE_MINIMIZED) {
			const size: usize = @bitCast(lparam);
			setView(@intCast(size & 0xFFFF), @intCast(size >> 16 & 0xFFFF));
			_ = windows.InvalidateRect(target, null, 1);
		},
		// The game draws its own cursor; the Windows one shows only outside the client area.
		windows.WM_SETCURSOR => if (lparam & 0xFFFF == windows.HTCLIENT) {
			_ = windows.SetCursor(null);
			return 1;
		},
		windows.WM_PAINT => {
			const result = windows.CallWindowProcW(game_proc, target, message, wparam, lparam);
			present();
			return result;
		},
		else => {},
	}
	return windows.CallWindowProcW(game_proc, target, message, wparam, lparam);
}

fn isGameClass(class_name: ?[*:0]const u16) bool {
	const name = class_name orelse return false;
	// A class can also be given as an atom, a number below 0x10000.
	if (@intFromPtr(name) < 0x10000)
		return false;
	const expected = "WINXCLASS";
	const text = std.mem.span(name);
	if (text.len != expected.len)
		return false;
	for (text, expected) |w, c| {
		if (w != c)
			return false;
	}
	return true;
}

fn createWindowExW(extended_style: windows.DWORD, class_name: ?[*:0]const u16, title: ?[*:0]const u16, style: windows.DWORD, x: c_int, y: c_int,
	width: c_int, height: c_int, parent: ?windows.HWND, menu: ?*anyopaque, instance: ?windows.HINSTANCE, parameter: ?*anyopaque) callconv(.winapi) ?windows.HWND
{
	if (window != null or !isGameClass(class_name))
		return windows.CreateWindowExW(extended_style, class_name, title, style, x, y, width, height, parent, menu, instance, parameter);
	const created = windows.CreateWindowExW(extended_style, class_name, title, (style & windows.WS_VISIBLE) | windows.WS_OVERLAPPEDWINDOW,
		0, 0, game_width, game_height, parent, menu, instance, parameter) orelse return null;
	window = created;
	game_proc = @ptrFromInt(@as(u32, @bitCast(windows.SetWindowLongW(created, windows.GWL_WNDPROC, @bitCast(@as(u32, @intCast(@intFromPtr(&windowProc))))))));
	const rect = defaultWindowedRect(created);
	_ = windows.SetWindowPos(created, null, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, windows.SWP_NOZORDER);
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

/// The game moves its window over the whole screen; the window stays where it is.
fn moveWindow(target: windows.HWND, x: c_int, y: c_int, width: c_int, height: c_int, repaint: windows.BOOL) callconv(.winapi) windows.BOOL {
	if (target == window)
		return 1;
	return windows.MoveWindow(target, x, y, width, height, repaint);
}

/// The game hides the Windows cursor for good; the window procedure hides it over the client area only.
fn showCursor(show: windows.BOOL) callconv(.winapi) c_int {
	return if (show != 0) 0 else -1;
}

fn replace(library: []const u8, function: common.image.Import, replacement: usize) usize {
	return common.image.replaceImport(library, function, replacement);
}

/// Hooks the game's imports; called once when the DLL is loaded into the game.
pub fn start() void {
	_ = windows.SetProcessDpiAwarenessContext(windows.DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	_ = replace("USER32.dll", .{ .name = "CreateWindowExW" }, @intFromPtr(&createWindowExW));
	_ = replace("USER32.dll", .{ .name = "GetWindowRect" }, @intFromPtr(&getWindowRect));
	_ = replace("USER32.dll", .{ .name = "MoveWindow" }, @intFromPtr(&moveWindow));
	_ = replace("USER32.dll", .{ .name = "ShowCursor" }, @intFromPtr(&showCursor));
	const direct_input = replace("DINPUT.dll", .{ .name = "DirectInputCreateEx" }, @intFromPtr(&directInputCreateEx));
	if (direct_input != 0)
		real_direct_input_create_ex = @ptrFromInt(direct_input);
	// The game imports DirectSoundCreate by its ordinal.
	const direct_sound = replace("DSOUND.dll", .{ .ordinal = 1 }, @intFromPtr(&directSoundCreate));
	if (direct_sound != 0)
		real_direct_sound_create = @ptrFromInt(direct_sound);
}
