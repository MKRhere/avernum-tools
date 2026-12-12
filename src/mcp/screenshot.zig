//! Captures the game's main window and its open dialogs as a PNG, without
//! bringing the game to the front. PrintWindow asks the compositor for each
//! window's content, so windows on top of the game don't matter.

const std = @import("std");
const common = @import("common");
const json = common.json;
const windows = common.windows;
const Failure = @import("agent.zig").Failure;
const Game = @import("game.zig").Game;

/// The flat GDI+ API, loaded at run time.
const StartupInput = extern struct {
	version: u32 = 1,
	debug_event_callback: ?*anyopaque = null,
	suppress_background_thread: windows.BOOL = 0,
	suppress_external_codecs: windows.BOOL = 0,
};

const Startup = *const fn (*usize, *const StartupInput, ?*anyopaque) callconv(.winapi) c_int;
const CreateBitmap = *const fn (windows.HBITMAP, ?*anyopaque, *?*anyopaque) callconv(.winapi) c_int;
const SaveToStream = *const fn (*anyopaque, *windows.IStream, *const windows.GUID, ?*const anyopaque) callconv(.winapi) c_int;
const Dispose = *const fn (*anyopaque) callconv(.winapi) c_int;
const StreamRelease = *const fn (*windows.IStream) callconv(.winapi) u32;
const StreamStat = *const fn (*windows.IStream, *windows.STATSTG, windows.DWORD) callconv(.winapi) windows.HRESULT;

/// image/png
const png_encoder = windows.GUID{ .data1 = 0x557CF406, .data2 = 0x1A04, .data3 = 0x11D3, .data4 = .{ 0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E } };

const GdiPlus = struct {
	create_bitmap: CreateBitmap,
	save_to_stream: SaveToStream,
	dispose: Dispose,
};

var gdiplus: ?GdiPlus = null;

fn startGdiPlus(failure: *Failure) ?GdiPlus {
	if (gdiplus) |loaded|
		return loaded;
	const library = windows.LoadLibraryW(std.unicode.utf8ToUtf16LeStringLiteral("gdiplus.dll")) orelse {
		failure.set("can't load gdiplus.dll", .{});
		return null;
	};
	const startup: ?Startup = @ptrCast(windows.GetProcAddress(library, "GdiplusStartup"));
	const create_bitmap: ?CreateBitmap = @ptrCast(windows.GetProcAddress(library, "GdipCreateBitmapFromHBITMAP"));
	const save_to_stream: ?SaveToStream = @ptrCast(windows.GetProcAddress(library, "GdipSaveImageToStream"));
	const dispose: ?Dispose = @ptrCast(windows.GetProcAddress(library, "GdipDisposeImage"));
	var token: usize = 0;
	const input = StartupInput{};

	if (startup == null or create_bitmap == null or save_to_stream == null or dispose == null or startup.?(&token, &input, null) != 0) {
		failure.set("can't start GDI+", .{});
		return null;
	}
	gdiplus = .{ .create_bitmap = create_bitmap.?, .save_to_stream = save_to_stream.?, .dispose = dispose.? };
	return gdiplus;
}

/// Encodes a bitmap as PNG with GDI+.
fn encodePng(bitmap: windows.HBITMAP, png: *json.Buffer, failure: *Failure) bool {
	const api = startGdiPlus(failure) orelse return false;
	var stream_pointer: ?*windows.IStream = null;

	if (windows.CreateStreamOnHGlobal(null, 1, &stream_pointer) != windows.S_OK or stream_pointer == null) {
		failure.set("can't create a memory stream", .{});
		return false;
	}
	const stream = stream_pointer.?;
	const release: StreamRelease = @ptrCast(stream.vtable[2]);
	const stat: StreamStat = @ptrCast(stream.vtable[12]);
	defer _ = release(stream);
	var image: ?*anyopaque = null;
	defer if (image) |created| {
		_ = api.dispose(created);
	};
	var memory: windows.HGLOBAL = undefined;
	var ok = false;

	if (api.create_bitmap(bitmap, null, &image) == 0 and api.save_to_stream(image.?, stream, &png_encoder, null) == 0 and
		windows.GetHGlobalFromStream(stream, &memory) == windows.S_OK)
	{
		var information: windows.STATSTG = undefined;

		if (stat(stream, &information, windows.STATFLAG_NONAME) == windows.S_OK) {
			if (windows.GlobalLock(memory)) |bytes| {
				png.append(bytes[0..@intCast(information.size)]);
				_ = windows.GlobalUnlock(memory);
				ok = true;
			}
		}
	}
	if (!ok)
		failure.set("can't encode the image as PNG", .{});
	return ok;
}

/// Makes a PNG of pixels in blue, green, red order, each pixel a scale by scale block, so the tiles stay sharp.
pub fn pixelsPng(width: usize, height: usize, bgr: []const u8, scale: usize, png: *json.Buffer, failure: *Failure) bool {
	const out_width = width * scale;
	const out_height = height * scale;
	const info = windows.BITMAPINFO{ .header = .{
		.width = @intCast(out_width),
		.height = -@as(i32, @intCast(out_height)),
		.bit_count = 32,
	} };
	var bits_pointer: ?*anyopaque = null;
	const bitmap = windows.CreateDIBSection(null, &info, windows.DIB_RGB_COLORS, &bits_pointer, null, 0) orelse {
		failure.set("can't create the bitmap", .{});
		return false;
	};
	defer _ = windows.DeleteObject(bitmap);
	const bits: [*]u32 = @ptrCast(@alignCast(bits_pointer.?));

	for (0..out_height) |y| {
		for (0..out_width) |x| {
			const pixel = bgr[((y / scale) * width + x / scale) * 3 ..][0..3];
			bits[y * out_width + x] = @as(u32, pixel[0]) | @as(u32, pixel[1]) << 8 | @as(u32, pixel[2]) << 16;
		}
	}
	return encodePng(bitmap, png, failure);
}

const Capture = struct {
	dc: windows.HDC,
	origin: windows.POINT,
	dialog_class: []const u8,
};

fn addDialog(window: windows.HWND, parameter: isize) callconv(.winapi) windows.BOOL {
	const capture: *const Capture = @ptrFromInt(@as(usize, @bitCast(parameter)));
	var wide_name: [64]u16 = undefined;
	var name: [256]u8 = undefined;
	var rect: windows.RECT = .{};

	if (windows.IsWindowVisible(window) == 0)
		return 1;
	const length = windows.GetClassNameW(window, &wide_name, wide_name.len);
	if (length <= 0 or !std.mem.eql(u8, common.text.fromWide(wide_name[0..@intCast(length)], &name), capture.dialog_class))
		return 1;
	_ = windows.GetWindowRect(window, &rect);
	const width = rect.right - rect.left;
	const height = rect.bottom - rect.top;
	// Created in this order so that the deferred calls free the device context before its bitmap.
	const bitmap = windows.CreateCompatibleBitmap(capture.dc, width, height) orelse return 1;
	defer _ = windows.DeleteObject(bitmap);
	const dc = windows.CreateCompatibleDC(capture.dc) orelse return 1;
	defer _ = windows.DeleteDC(dc);
	_ = windows.SelectObject(dc, bitmap);
	_ = windows.PrintWindow(window, dc, windows.PW_RENDERFULLCONTENT);
	_ = windows.BitBlt(capture.dc, rect.left - capture.origin.x, rect.top - capture.origin.y, width, height, dc, 0, 0, windows.SRCCOPY);
	return 1;
}

/// Captures the game's window, with its dialogs on top, scaled down to max_width if it is wider.
pub fn capturePng(game: *const Game, max_width: i32, png: *json.Buffer, failure: *Failure) bool {
	const window = @import("agent.zig").gameWindow(game) orelse {
		failure.set("{s} isn't running", .{game.title});
		return false;
	};
	var client: windows.RECT = .{};

	_ = windows.GetClientRect(window, &client);
	const width = client.right;
	const height = client.bottom;
	if (width <= 0 or height <= 0) {
		failure.set("the game window is minimised", .{});
		return false;
	}
	var origin: windows.POINT = .{};
	_ = windows.ClientToScreen(window, &origin);

	const screen = windows.GetDC(null).?;
	defer _ = windows.ReleaseDC(null, screen);
	// Created in this order so that the deferred calls free the device context before its bitmap.
	const bitmap = windows.CreateCompatibleBitmap(screen, width, height).?;
	defer _ = windows.DeleteObject(bitmap);
	const capture_dc = windows.CreateCompatibleDC(screen).?;
	defer _ = windows.DeleteDC(capture_dc);
	_ = windows.SelectObject(capture_dc, bitmap);
	_ = windows.PrintWindow(window, capture_dc, windows.PW_CLIENTONLY | windows.PW_RENDERFULLCONTENT);
	if (game.dialog_class) |dialog_class| {
		var capture = Capture{ .dc = capture_dc, .origin = origin, .dialog_class = dialog_class };
		_ = windows.EnumThreadWindows(windows.GetWindowThreadProcessId(window, null), &addDialog, @bitCast(@intFromPtr(&capture)));
	}

	var scaled_width = width;
	var scaled_height = height;
	if (max_width > 0 and width > max_width) {
		scaled_width = max_width;
		scaled_height = @intCast(@divTrunc(@as(i64, height) * max_width, width));
	}
	const scaled_dc = windows.CreateCompatibleDC(screen).?;
	const scaled = windows.CreateCompatibleBitmap(screen, scaled_width, scaled_height).?;
	defer _ = windows.DeleteObject(scaled);
	_ = windows.SelectObject(scaled_dc, scaled);
	_ = windows.SetStretchBltMode(scaled_dc, windows.HALFTONE);
	_ = windows.SetBrushOrgEx(scaled_dc, 0, 0, null);
	_ = windows.StretchBlt(scaled_dc, 0, 0, scaled_width, scaled_height, capture_dc, 0, 0, width, height, windows.SRCCOPY);
	// The bitmap must be out of a device context before GDI+ reads it.
	_ = windows.DeleteDC(scaled_dc);
	return encodePng(scaled, png, failure);
}
