//! opengl32.dll's window for Avernum 6, in the Windows version that GOG sells,
//! which draws with OpenGL.
//!
//! The game asks for a resolution in a dialog at startup and draws its screen
//! at that size, after switching the display to it or in a window with a
//! frame. On a large screen it draws its game area, where everything happens,
//! at most 1600 by 1200 pixels in the middle, as its Game Area Size setting
//! says. Here the game skips the dialog and its screen has the size of the
//! desktop, which it draws into a framebuffer object without switching the
//! display. Its game area is the window's client area, and follows the window
//! as it changes size; each time the game swaps its buffers, the game area is
//! copied unscaled into the window of window.zig. The game also reads pixels
//! back from the front buffer, so a second framebuffer object keeps the last
//! frame.
//!
//! The game takes the mouse's position from GetCursorPos and ScreenToClient,
//! so ScreenToClient returns positions in the game's screen. The game stops
//! while its window isn't the foreground window, so GetForegroundWindow
//! returns its window, and GetAsyncKeyState reads nothing while another window
//! is in front. The game's sounds already keep playing while another window is
//! in front.

const std = @import("std");
const common = @import("common");
const windows = common.windows;
const opengl32 = @import("opengl32.zig");
const window = @import("window.zig");

/// Whether the DLL runs in Avernum 6, where opengl32.zig sends the replaced functions here.
pub var started = false;

// Avernum 6 v1.0.1.

/// The game area, a RECT, and the same less 5 pixels on each side.
const game_area: *[4]i32 = @ptrFromInt(0x76A4FC);
const game_area_inside: *[4]i32 = @ptrFromInt(0x76A4EC);
/// Set while the game area is smaller than the screen, which makes the game tell the player how to enlarge it.
const game_area_smaller: *u8 = @ptrFromInt(0x6A80A2);
/// The routine that sets the game area from the Game Area Size setting, at startup and when the setting changes.
const set_game_area_routine = 0x428B20;
/// The smallest screen that the startup dialog offers.
const smallest_screen: window.Size = .{ .width = 1024, .height = 768 };

const CodePatch = struct {
	address: usize,
	expected: []const u8,
	replacement: []const u8,
};

const code_patches = [_]CodePatch{
	// The startup dialog shows while Resolution at Startup is Ask At Start: jne becomes jmp.
	.{ .address = 0x4704AE, .expected = "\x75\x1C", .replacement = "\xEB\x1C" },
	// The screen's size becomes the desktop's, which the game read at 0x470482,
	// in place of the chosen resolution, and xor eax, eax leaves the flags that
	// choose the fullscreen window, in place of Play Game in Window.
	.{
		.address = 0x470542,
		.expected = "\x66\x83\x3D\x4C\xA5\x76\x00\x00" ++ "\x66\x8B\x3D\x4A\xA5\x76\x00" ++ "\x0F\xB7\x35\x48\xA5\x76\x00",
		.replacement = "\x66\x8B\x3D\x7C\x20\x76\x00" ++ "\x0F\xB7\x35\x78\x20\x76\x00" ++ "\x33\xC0" ++ "\x90\x90\x90\x90\x90\x90",
	},
};

const GL_FRONT = 0x0404;
const GL_BACK = 0x0405;
const GL_READ_BUFFER = 0x0C02;
const GL_SCISSOR_TEST = 0x0C11;
const GL_COLOR_CLEAR_VALUE = 0x0C22;
const GL_COLOR_BUFFER_BIT = 0x4000;
const GL_NEAREST = 0x2600;
const GL_RGBA8 = 0x8058;
const GL_DEPTH_COMPONENT24 = 0x81A6;
const GL_READ_FRAMEBUFFER = 0x8CA8;
const GL_DRAW_FRAMEBUFFER = 0x8CA9;
const GL_FRAMEBUFFER_COMPLETE = 0x8CD5;
const GL_COLOR_ATTACHMENT0 = 0x8CE0;
const GL_DEPTH_ATTACHMENT = 0x8D00;
const GL_FRAMEBUFFER = 0x8D40;
const GL_RENDERBUFFER = 0x8D41;

/// The framebuffer object functions, from OpenGL 3.0 or the EXT extensions.
const Framebuffers = struct {
	glGenFramebuffers: *const fn (i32, *u32) callconv(.winapi) void,
	glBindFramebuffer: *const fn (u32, u32) callconv(.winapi) void,
	glFramebufferRenderbuffer: *const fn (u32, u32, u32, u32) callconv(.winapi) void,
	glCheckFramebufferStatus: *const fn (u32) callconv(.winapi) u32,
	glGenRenderbuffers: *const fn (i32, *u32) callconv(.winapi) void,
	glBindRenderbuffer: *const fn (u32, u32) callconv(.winapi) void,
	glRenderbufferStorage: *const fn (u32, u32, i32, i32) callconv(.winapi) void,
	glBlitFramebuffer: *const fn (i32, i32, i32, i32, i32, i32, i32, i32, u32, u32) callconv(.winapi) void,
};

const SwapBuffers = *const fn (windows.HDC) callconv(.winapi) windows.BOOL;
const WglGetProcAddress = *const fn ([*:0]const u8) callconv(.winapi) isize;

var gl: Framebuffers = undefined;
/// The game's rendering context, once it is current with the game's window.
var context: ?windows.HGLRC = null;
/// The framebuffer that the game draws into, or 0 while the game draws into the window.
var back: u32 = 0;
/// The framebuffer that holds the last frame the game swapped.
var front: u32 = 0;
/// Whether the game reads from the front buffer.
var reading_front = false;
var real_swap_buffers: SwapBuffers = undefined;

// The game area.

/// The game area for the window's view: as large as the view, in the middle of the screen,
/// where the game also puts what it shows outside the game area, such as its title screen.
fn area() windows.RECT {
	const view = window.view;
	const width = view.right - view.left;
	const height = view.bottom - view.top;
	const left = @divTrunc(window.size.width - width, 2);
	const top = @divTrunc(window.size.height - height, 2);

	return .{ .left = left, .top = top, .right = left + width, .bottom = top + height };
}

/// Replaces the game's routine at set_game_area_routine.
fn setGameArea() callconv(.c) void {
	const rect = area();

	if (rect.right <= rect.left or rect.bottom <= rect.top)
		return;
	game_area.* = .{ rect.left, rect.top, rect.right, rect.bottom };
	game_area_inside.* = .{ rect.left + 5, rect.top + 5, rect.right - 5, rect.bottom - 5 };
	game_area_smaller.* = 0;
}

fn resized() void {
	setGameArea();
}

/// Writes code over the game's, if the game's is what the patch expects.
fn patchCode(address: usize, expected: []const u8, replacement: []const u8) bool {
	const code: [*]u8 = @ptrFromInt(address);
	var protection: windows.DWORD = undefined;

	if (!std.mem.eql(u8, code[0..expected.len], expected))
		return false;
	if (windows.VirtualProtect(code, replacement.len, windows.PAGE_EXECUTE_READWRITE, &protection) == 0)
		return false;
	@memcpy(code[0..replacement.len], replacement);
	_ = windows.VirtualProtect(code, replacement.len, protection, &protection);
	_ = windows.FlushInstructionCache(windows.GetCurrentProcess(), code, replacement.len);
	return true;
}

/// Makes the game's routine jump to setGameArea.
fn replaceSetGameArea() void {
	const offset: i32 = @intCast(@as(isize, @intCast(@intFromPtr(&setGameArea))) - @as(isize, set_game_area_routine + 5));
	var jump: [7]u8 = .{ 0xE9, 0, 0, 0, 0, 0x90, 0x90 };

	std.mem.writeInt(i32, jump[1..5], offset, .little);
	// mov cx, word ptr [0x76A55A], which reads Game Area Size.
	_ = patchCode(set_game_area_routine, "\x66\x8B\x0D\x5A\xA5\x76\x00", &jump);
}

// The framebuffers.

fn extension(comptime T: type, comptime name: [:0]const u8) ?T {
	const get = opengl32.system("wglGetProcAddress", WglGetProcAddress);

	inline for (.{ name, name ++ "EXT" }) |candidate| {
		const address = get(candidate);
		// Some drivers return small numbers or -1 for a function they don't have.
		if (address > 3 or address < -1)
			return @ptrFromInt(@as(usize, @bitCast(address)));
	}
	return null;
}

fn loadFramebuffers() ?Framebuffers {
	var loaded: Framebuffers = undefined;

	const fields = @typeInfo(Framebuffers).@"struct";
	inline for (fields.field_names, fields.field_types) |name, T|
		@field(loaded, name) = extension(T, name) orelse return null;
	return loaded;
}

/// A framebuffer of the game's screen size, or null if the driver can't make one.
fn framebuffer(with_depth: bool) ?u32 {
	const size = window.size;
	var id: u32 = 0;
	var colour: u32 = 0;
	var depth: u32 = 0;

	gl.glGenFramebuffers(1, &id);
	gl.glBindFramebuffer(GL_FRAMEBUFFER, id);
	gl.glGenRenderbuffers(1, &colour);
	gl.glBindRenderbuffer(GL_RENDERBUFFER, colour);
	gl.glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, size.width, size.height);
	gl.glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, colour);
	if (with_depth) {
		gl.glGenRenderbuffers(1, &depth);
		gl.glBindRenderbuffer(GL_RENDERBUFFER, depth);
		gl.glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, size.width, size.height);
		gl.glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
	}
	const complete = gl.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
	gl.glBindFramebuffer(GL_FRAMEBUFFER, 0);
	return if (complete) id else null;
}

/// Points the game's drawing and reading at the framebuffers.
fn bindForGame() void {
	gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, back);
	gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, if (reading_front) front else back);
}

/// Sets up the framebuffers for a context that has just become current with the game's window.
/// Without them, as with Windows' own software OpenGL, the game draws into the window.
fn setUp(made_current: windows.HGLRC) void {
	if (made_current == context) {
		if (back != 0)
			bindForGame();
		return;
	}
	context = made_current;
	back = 0;
	front = 0;
	gl = loadFramebuffers() orelse return;
	const drawn = framebuffer(true) orelse return;
	front = framebuffer(false) orelse return;
	back = drawn;
	bindForGame();
}

/// Whether the game's context is current and draws into the framebuffers.
fn drawingOffscreen() bool {
	const current = opengl32.system("wglGetCurrentContext", *const fn () callconv(.winapi) ?windows.HGLRC)();
	return back != 0 and current != null and current == context;
}

/// Copies the game area of the last frame into the window's view and swaps the window's buffers.
/// With copy, the frame that the game has just drawn becomes the last frame first.
fn present(dc: windows.HDC, copy: bool) windows.BOOL {
	const target = window.handle orelse return real_swap_buffers(dc);
	const size = window.size;
	const view = window.view;
	const source = area();
	const isEnabled = opengl32.system("glIsEnabled", *const fn (u32) callconv(.winapi) u8);
	const enable = opengl32.system("glEnable", *const fn (u32) callconv(.winapi) void);
	const disable = opengl32.system("glDisable", *const fn (u32) callconv(.winapi) void);
	const getFloatv = opengl32.system("glGetFloatv", *const fn (u32, *[4]f32) callconv(.winapi) void);
	const clearColor = opengl32.system("glClearColor", *const fn (f32, f32, f32, f32) callconv(.winapi) void);
	const clear = opengl32.system("glClear", *const fn (u32) callconv(.winapi) void);
	var client: windows.RECT = .{};
	var clear_colour: [4]f32 = undefined;

	// The scissor test limits blits too.
	const scissor = isEnabled(GL_SCISSOR_TEST) != 0;
	if (scissor)
		disable(GL_SCISSOR_TEST);
	if (copy) {
		gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, back);
		gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, front);
		gl.glBlitFramebuffer(0, 0, size.width, size.height, 0, 0, size.width, size.height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	}
	_ = windows.GetClientRect(target, &client);
	gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, front);
	gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
	getFloatv(GL_COLOR_CLEAR_VALUE, &clear_colour);
	clearColor(0, 0, 0, 1);
	clear(GL_COLOR_BUFFER_BIT);
	clearColor(clear_colour[0], clear_colour[1], clear_colour[2], clear_colour[3]);
	// Rows count from the bottom, in the framebuffer and in the window.
	gl.glBlitFramebuffer(source.left, size.height - source.bottom, source.right, size.height - source.top,
		view.left, client.bottom - view.bottom, view.right, client.bottom - view.top, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	if (scissor)
		enable(GL_SCISSOR_TEST);
	const result = real_swap_buffers(dc);
	bindForGame();
	return result;
}

/// Shows the last frame again when the window repaints, as while the user resizes it and the game waits.
fn repaint() void {
	const target = window.handle orelse return;

	if (!drawingOffscreen())
		return;
	const dc = opengl32.system("wglGetCurrentDC", *const fn () callconv(.winapi) ?windows.HDC)() orelse return;
	_ = present(dc, false);
	// The game leaves the window to repaint while it is the foreground window, which it now always is.
	_ = windows.ValidateRect(target, null);
}

fn swapBuffers(dc: windows.HDC) callconv(.winapi) windows.BOOL {
	if (!drawingOffscreen())
		return real_swap_buffers(dc);
	return present(dc, true);
}

// The OpenGL functions that opengl32.zig sends here.

pub fn makeCurrent(dc: ?windows.HDC, made_current: ?windows.HGLRC) callconv(.winapi) windows.BOOL {
	const result = opengl32.system("wglMakeCurrent", *const fn (?windows.HDC, ?windows.HGLRC) callconv(.winapi) windows.BOOL)(dc, made_current);

	if (result != 0 and made_current != null and dc != null and window.handle != null and windows.WindowFromDC(dc.?) == window.handle)
		setUp(made_current.?);
	return result;
}

pub fn deleteContext(deleted: ?windows.HGLRC) callconv(.winapi) windows.BOOL {
	// The framebuffers go with the context.
	if (deleted != null and deleted == context) {
		context = null;
		back = 0;
		front = 0;
	}
	return opengl32.system("wglDeleteContext", *const fn (?windows.HGLRC) callconv(.winapi) windows.BOOL)(deleted);
}

/// The game reads its back buffer, and once its front buffer; a framebuffer has neither.
pub fn readBuffer(mode: u32) callconv(.winapi) void {
	if (!drawingOffscreen())
		return opengl32.system("glReadBuffer", *const fn (u32) callconv(.winapi) void)(mode);
	reading_front = mode == GL_FRONT;
	gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, if (reading_front) front else back);
}

/// The game saves the buffer it reads and sets it again later.
pub fn getIntegerv(name: u32, values: [*]i32) callconv(.winapi) void {
	opengl32.system("glGetIntegerv", *const fn (u32, [*]i32) callconv(.winapi) void)(name, values);
	if (name == GL_READ_BUFFER and drawingOffscreen())
		values[0] = if (reading_front) GL_FRONT else GL_BACK;
}

// The window.

const game_class = "PTK windowTitle";

/// The game creates its window at the size of its screen, without a frame.
/// It creates no other visible window of its class.
fn createWindowExW(extended_style: windows.DWORD, class_name: ?[*:0]const u16, title: ?[*:0]const u16, style: windows.DWORD, x: c_int, y: c_int,
	width: c_int, height: c_int, parent: ?windows.HWND, menu: ?*anyopaque, instance: ?windows.HINSTANCE, parameter: ?*anyopaque) callconv(.winapi) ?windows.HWND
{
	if (window.handle != null or style & windows.WS_VISIBLE == 0 or !window.isClass(u16, class_name, game_class))
		return windows.CreateWindowExW(extended_style, class_name, title, style, x, y, width, height, parent, menu, instance, parameter);
	var frame: windows.RECT = .{};
	_ = windows.AdjustWindowRectEx(&frame, style, 0, extended_style);
	const screen: window.Size = .{ .width = width - (frame.right - frame.left), .height = height - (frame.bottom - frame.top) };
	const created = windows.CreateWindowExW(extended_style, class_name, title, window.style(style),
		0, 0, screen.width, screen.height, parent, menu, instance, parameter) orelse return null;
	window.take(created, screen);
	return created;
}

/// The game gives its window a frame or takes it away when it switches between fullscreen and a window.
fn setWindowLongW(target: windows.HWND, index: c_int, value: i32) callconv(.winapi) i32 {
	if (target == window.handle and index == windows.GWL_STYLE)
		return windows.GetWindowLongW(target, index);
	return windows.SetWindowLongW(target, index, value);
}

/// The display keeps its resolution.
fn changeDisplaySettingsW(mode: ?*anyopaque, flags: windows.DWORD) callconv(.winapi) i32 {
	_ = mode;
	_ = flags;
	return windows.DISP_CHANGE_SUCCESSFUL;
}

/// Converts a point in the window's client area to the game's screen, where the view shows the game area.
fn screenToClient(target: windows.HWND, point: *windows.POINT) callconv(.winapi) windows.BOOL {
	const result = windows.ScreenToClient(target, point);
	const shown = area();

	if (result == 0 or target != window.handle or back == 0)
		return result;
	point.x += shown.left - window.view.left;
	point.y += shown.top - window.view.top;
	return result;
}

fn getForegroundWindow() callconv(.winapi) ?windows.HWND {
	return window.handle orelse windows.GetForegroundWindow();
}

/// The keyboard reads the whole system's keys: keys typed into other windows aren't the game's.
fn getAsyncKeyState(key: c_int) callconv(.winapi) i16 {
	if (window.handle != null and !window.inFront())
		return 0;
	return windows.GetAsyncKeyState(key);
}

fn replace(library: []const u8, function: []const u8, replacement: usize) usize {
	return common.image.replaceImport(library, .{ .name = function }, replacement);
}

/// Hooks the game's imports and patches its code; called once when the DLL is loaded into the game.
pub fn start() void {
	started = true;
	window.sizing = .unscaled;
	window.minimum = smallest_screen;
	window.overhang = true;
	window.present = repaint;
	window.resized = resized;
	_ = windows.SetProcessDpiAwarenessContext(windows.DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	for (code_patches) |code_patch|
		_ = patchCode(code_patch.address, code_patch.expected, code_patch.replacement);
	replaceSetGameArea();
	_ = replace("USER32.dll", "CreateWindowExW", @intFromPtr(&createWindowExW));
	_ = replace("USER32.dll", "SetWindowLongW", @intFromPtr(&setWindowLongW));
	_ = replace("USER32.dll", "MoveWindow", @intFromPtr(&window.moveWindow));
	_ = replace("USER32.dll", "ShowCursor", @intFromPtr(&window.showCursor));
	_ = replace("USER32.dll", "ChangeDisplaySettingsW", @intFromPtr(&changeDisplaySettingsW));
	_ = replace("USER32.dll", "ScreenToClient", @intFromPtr(&screenToClient));
	_ = replace("USER32.dll", "GetForegroundWindow", @intFromPtr(&getForegroundWindow));
	_ = replace("USER32.dll", "GetAsyncKeyState", @intFromPtr(&getAsyncKeyState));
	real_swap_buffers = @ptrFromInt(replace("GDI32.dll", "SwapBuffers", @intFromPtr(&swapBuffers)));
}
