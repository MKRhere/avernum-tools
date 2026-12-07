//! The window of the games that take the whole screen: a normal, resizable
//! window, with borderless fullscreen on F11. A game whose picture has a fixed
//! size is shown scaled, in the picture's aspect; a game that can fit what it
//! shows to any size is shown unscaled, and fits it to the window.
//!
//! Each game's window code creates the window, takes it here, and draws the
//! picture into the view when the window repaints and after each frame.
//!
//! The game keeps running while another window is in front: the messages that
//! tell it that it was deactivated don't reach it.

const std = @import("std");
const common = @import("common");
const windows = common.windows;

pub const Size = struct {
	width: i32,
	height: i32,
};

pub const Sizing = enum {
	/// The picture keeps its size, and the window shows it scaled, in its aspect.
	scaled,
	/// The window shows the picture unscaled, and the game fits what it shows to the window.
	unscaled,
};

/// The game's window, once the game has created it.
pub var handle: ?windows.HWND = null;
/// The size of the game's picture.
pub var size: Size = .{ .width = 1024, .height = 768 };
pub var sizing: Sizing = .scaled;
/// The smallest client area of an unscaled window.
pub var minimum: Size = .{ .width = 0, .height = 0 };
/// Whether borderless fullscreen reaches one row below the monitor. A graphics
/// driver can take an OpenGL window that covers the monitor exactly for
/// exclusive fullscreen, and then blacks the screen out for a moment whenever
/// the window comes in front or goes behind another.
pub var overhang = false;
/// The part of the client area that shows the picture: scaled, in the
/// picture's aspect, or unscaled, the part of the picture that fits.
pub var view: windows.RECT = .{};
/// Draws the picture into the view; the game's window code sets it.
pub var present: *const fn () void = nothing;
/// Tells the game's window code that the view has changed.
pub var resized: *const fn () void = nothing;

var game_proc: windows.WNDPROC = undefined;
var fullscreen = false;
/// Where the window was when it last left windowed mode; empty until then.
var windowed_rect: windows.RECT = .{};

fn nothing() void {}

/// Whether the game's window is in front.
pub fn inFront() bool {
	const target = handle orelse return false;
	return windows.GetForegroundWindow() == target;
}

/// Whether the Windows cursor is over a window rather than over one in front of it.
pub fn cursorOverWindow(target: windows.HWND) bool {
	var point: windows.POINT = .{};

	if (windows.GetCursorPos(&point) == 0)
		return false;
	const under = windows.WindowFromPoint(point) orelse return false;
	return windows.GetAncestor(under, windows.GA_ROOT) == target;
}

/// The largest size in the picture's aspect that fits in an area.
/// A whole multiple of the picture's size fits exactly.
fn fit(width: i32, height: i32) Size {
	const fitted_height = @max(@min(height, @divTrunc(width * size.height, size.width)), 1);
	const fitted_width = @max(@divTrunc(fitted_height * size.width + @divTrunc(size.height, 2), size.height), 1);

	return .{ .width = fitted_width, .height = fitted_height };
}

/// Centres the view in a client area of this size.
fn setView(width: i32, height: i32) void {
	const fitted: Size = switch (sizing) {
		.scaled => fit(width, height),
		.unscaled => .{ .width = @min(width, size.width), .height = @min(height, size.height) },
	};

	view.left = @divTrunc(width - fitted.width, 2);
	view.top = @divTrunc(height - fitted.height, 2);
	view.right = view.left + fitted.width;
	view.bottom = view.top + fitted.height;
}

/// Whether the view shows the picture at a whole multiple of its size, which stays sharp.
pub fn wholeMultiple() bool {
	const height = view.bottom - view.top;
	return height > 0 and @mod(height, size.height) == 0 and view.right - view.left == @divExact(height, size.height) * size.width;
}

fn frameSize(target: windows.HWND, window_style: windows.DWORD) windows.POINT {
	var rect: windows.RECT = .{};

	_ = windows.AdjustWindowRectExForDpi(&rect, window_style, 0, 0, windows.GetDpiForWindow(target));
	return .{ .x = rect.right - rect.left, .y = rect.bottom - rect.top };
}

fn monitorOf(target: windows.HWND) windows.MONITORINFO {
	var information: windows.MONITORINFO = .{};

	if (windows.MonitorFromWindow(target, windows.MONITOR_DEFAULTTONEAREST)) |monitor|
		_ = windows.GetMonitorInfoW(monitor, &information);
	return information;
}

/// A scaled window centred in the work area, with the largest whole-number
/// scale of the picture that fits, or the picture made smaller if it doesn't
/// fit at all. An unscaled window covers the work area.
fn defaultWindowedRect(target: windows.HWND) windows.RECT {
	const work = monitorOf(target).work;
	if (sizing == .unscaled)
		return work;
	const frame = frameSize(target, windows.WS_OVERLAPPEDWINDOW);
	const work_width = work.right - work.left;
	const work_height = work.bottom - work.top;
	const factor = @min(@divTrunc(work_width - frame.x, size.width), @divTrunc(work_height - frame.y, size.height));
	const client = if (factor >= 1)
		Size{ .width = size.width * factor, .height = size.height * factor }
	else
		fit(work_width - frame.x, work_height - frame.y);
	const width = client.width + frame.x;
	const height = client.height + frame.y;
	const left = work.left + @divTrunc(work_width - width, 2);
	const top = work.top + @divTrunc(work_height - height, 2);

	return .{ .left = left, .top = top, .right = left + width, .bottom = top + height };
}

fn setFullscreen(enable: bool) void {
	const target = handle orelse return;
	var rect: windows.RECT = undefined;

	if (enable) {
		_ = windows.GetWindowRect(target, &windowed_rect);
		rect = monitorOf(target).monitor;
		if (overhang)
			rect.bottom += 1;
	} else if (windowed_rect.right == windowed_rect.left) {
		rect = defaultWindowedRect(target);
	} else {
		rect = windowed_rect;
	}
	fullscreen = enable;
	const current: u32 = @bitCast(windows.GetWindowLongW(target, windows.GWL_STYLE));
	const new_style = (current & windows.WS_VISIBLE) | windows.WS_CLIPCHILDREN | (if (enable) windows.WS_POPUP else windows.WS_OVERLAPPEDWINDOW);
	_ = windows.SetWindowLongW(target, windows.GWL_STYLE, @bitCast(new_style));
	_ = windows.SetWindowPos(target, null, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
		windows.SWP_NOZORDER | windows.SWP_NOACTIVATE | windows.SWP_FRAMECHANGED);
}

/// Changes the window rectangle that the user is dragging so that the client area is in the picture's aspect.
fn keepAspect(target: windows.HWND, edge: usize, rect: *windows.RECT) void {
	const frame = frameSize(target, @bitCast(windows.GetWindowLongW(target, windows.GWL_STYLE)));
	var width = rect.right - rect.left - frame.x;
	var height = rect.bottom - rect.top - frame.y;

	if (edge != windows.WMSZ_TOP and edge != windows.WMSZ_BOTTOM)
		height = @divTrunc(width * size.height + @divTrunc(size.width, 2), size.width);
	height = @max(height, 1);
	width = @max(@divTrunc(height * size.width + @divTrunc(size.height, 2), size.height), 1);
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
		windows.WM_ACTIVATE => if (wparam & 0xFFFF == windows.WA_INACTIVE) {
			// The game no longer follows the mouse, so a cursor resting over it shows again without waiting for a move.
			if (cursorOverWindow(target))
				_ = windows.SetCursor(windows.LoadCursorW(null, windows.IDC_ARROW));
			return 0;
		},
		windows.WM_KILLFOCUS => return 0,
		// Bit 30 marks auto-repeat.
		windows.WM_KEYDOWN => if (wparam == windows.VK_F11) {
			if (lparam & (1 << 30) == 0)
				setFullscreen(!fullscreen);
			return 0;
		},
		windows.WM_SIZING => if (!fullscreen and sizing == .scaled) {
			keepAspect(target, wparam, @ptrFromInt(@as(usize, @bitCast(lparam))));
			return 1;
		},
		windows.WM_GETMINMAXINFO => if (!fullscreen and sizing == .unscaled) {
			const limits: *windows.MINMAXINFO = @ptrFromInt(@as(usize, @bitCast(lparam)));
			const frame = frameSize(target, @bitCast(windows.GetWindowLongW(target, windows.GWL_STYLE)));
			limits.min_track_size = .{ .x = minimum.width + frame.x, .y = minimum.height + frame.y };
			return 0;
		},
		windows.WM_SIZE => if (wparam != windows.SIZE_MINIMIZED) {
			const client: usize = @bitCast(lparam);
			setView(@intCast(client & 0xFFFF), @intCast(client >> 16 & 0xFFFF));
			resized();
			_ = windows.InvalidateRect(target, null, 1);
		},
		// The game draws its own cursor while it follows the mouse, which is while the window is in front;
		// the Windows one shows outside the client area, and over it while another window is in front.
		windows.WM_SETCURSOR => if (lparam & 0xFFFF == windows.HTCLIENT) {
			_ = windows.SetCursor(if (inFront()) null else windows.LoadCursorW(null, windows.IDC_ARROW));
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

/// Whether a class name, in u8 or u16 characters, is the expected one.
pub fn isClass(comptime Char: type, class_name: ?[*:0]const Char, expected: []const u8) bool {
	const name = class_name orelse return false;
	// A class can also be given as an atom, a number below 0x10000.
	if (@intFromPtr(name) < 0x10000)
		return false;
	const text = std.mem.span(name);
	if (text.len != expected.len)
		return false;
	for (text, expected) |w, c| {
		if (w != c)
			return false;
	}
	return true;
}

/// The style the game's window gets in place of the one the game asks for.
pub fn style(requested: windows.DWORD) windows.DWORD {
	return (requested & windows.WS_VISIBLE) | windows.WS_OVERLAPPEDWINDOW;
}

/// Takes the game's window, created with a normal frame, and places it.
///
/// The window procedure is replaced with SetWindowLongW also for an ANSI
/// window: CallWindowProcW passes the game's procedure its messages in ANSI.
pub fn take(created: windows.HWND, picture: Size) void {
	handle = created;
	size = picture;
	game_proc = @ptrFromInt(@as(u32, @bitCast(windows.SetWindowLongW(created, windows.GWL_WNDPROC, @bitCast(@as(u32, @intCast(@intFromPtr(&windowProc))))))));
	const rect = defaultWindowedRect(created);
	_ = windows.SetWindowPos(created, null, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, windows.SWP_NOZORDER);
}

/// The game moves its window over the whole screen; the window stays where it is.
pub fn moveWindow(target: windows.HWND, x: c_int, y: c_int, width: c_int, height: c_int, repaint: windows.BOOL) callconv(.winapi) windows.BOOL {
	if (target == handle)
		return 1;
	return windows.MoveWindow(target, x, y, width, height, repaint);
}

/// The game hides the Windows cursor for good; the window procedure hides it over the client area only.
pub fn showCursor(show: windows.BOOL) callconv(.winapi) c_int {
	return if (show != 0) 0 else -1;
}
