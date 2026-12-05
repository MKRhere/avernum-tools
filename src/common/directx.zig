//! The parts of DirectDraw, DirectInput and DirectSound that the Avernum 4 to 6
//! engine uses, for ddraw.dll and the agent. Methods are called and replaced by
//! their index in the vtable of their interface.

const std = @import("std");
const windows = @import("windows.zig");

/// A COM object: its first field points to the methods of its interface.
const Object = extern struct {
	methods: [*]usize,
};

/// The address of a method of an object.
pub fn method(object: *anyopaque, index: usize) usize {
	return @as(*Object, @ptrCast(@alignCast(object))).methods[index];
}

/// Replaces a method in the vtable that all objects of an interface share, and returns the one that was there,
/// or null if it was already replaced through another object of the interface.
pub fn replaceMethod(object: *anyopaque, index: usize, replacement: usize) ?usize {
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

pub fn succeeded(result: windows.HRESULT) bool {
	return result >= 0;
}

/// IDirectDraw, version 1.
pub const direct_draw = struct {
	pub const create_surface = 6;
	pub const restore_display_mode = 19;
	pub const set_cooperative_level = 20;
	pub const set_display_mode = 21;

	pub const cooperative_normal = 0x8;
};

/// IDirectDrawSurface, version 1.
pub const surface = struct {
	pub const blt = 5;
	pub const blt_fast = 7;
	pub const get_dc = 17;
	pub const lock = 25;
	pub const release_dc = 26;
	pub const unlock = 32;

	pub const caps_flag = 0x1;
	pub const height_flag = 0x2;
	pub const width_flag = 0x4;
	pub const pixel_format_flag = 0x1000;
	pub const caps_offscreen_plain = 0x40;
	pub const caps_primary_surface = 0x200;
	pub const caps_system_memory = 0x800;
	pub const caps_video_memory = 0x4000;
	pub const pixel_format_rgb = 0x40;
	pub const lock_wait = 0x1;
	pub const lock_read_only = 0x10;

	pub const PixelFormat = extern struct {
		size: u32,
		flags: u32,
		four_cc: u32,
		bit_count: u32,
		red_mask: u32,
		green_mask: u32,
		blue_mask: u32,
		alpha_mask: u32,
	};

	/// DDSURFACEDESC, which the game passes as 0x6C bytes.
	pub const Desc = extern struct {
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
		std.debug.assert(@sizeOf(Desc) == 0x6C);
	}

	pub const rgb565 = PixelFormat{
		.size = @sizeOf(PixelFormat),
		.flags = pixel_format_rgb,
		.four_cc = 0,
		.bit_count = 16,
		.red_mask = 0xF800,
		.green_mask = 0x07E0,
		.blue_mask = 0x001F,
		.alpha_mask = 0,
	};

	pub const Lock = *const fn (*anyopaque, ?*windows.RECT, *Desc, windows.DWORD, ?windows.HANDLE) callconv(.winapi) windows.HRESULT;
	pub const Unlock = *const fn (*anyopaque, ?*anyopaque) callconv(.winapi) windows.HRESULT;
};

/// IDirectInput7 and IDirectInputDevice7.
pub const direct_input = struct {
	pub const create_device = 3;
	pub const acquire = 7;
	pub const get_device_state = 9;

	pub const keyboard_guid = windows.GUID{ .data1 = 0x6F1D2B61, .data2 = 0xD5A0, .data3 = 0x11CF, .data4 = .{ 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
	pub const mouse_guid = windows.GUID{ .data1 = 0x6F1D2B60, .data2 = 0xD5A0, .data3 = 0x11CF, .data4 = .{ 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };

	/// DIMOUSESTATE: movement since the last read, the wheel, and the buttons (0x80 while held).
	pub const MouseState = extern struct {
		x: i32,
		y: i32,
		z: i32,
		buttons: [4]u8,
	};

	pub const GetDeviceState = *const fn (*anyopaque, windows.DWORD, [*]u8) callconv(.winapi) windows.HRESULT;
	pub const Acquire = *const fn (*anyopaque) callconv(.winapi) windows.HRESULT;
};

/// IDirectSound.
pub const direct_sound = struct {
	pub const create_sound_buffer = 3;

	pub const buffer_primary = 0x1;
	pub const buffer_global_focus = 0x8000;

	/// DSBUFFERDESC; the algorithm is only there when size says so.
	pub const BufferDesc = extern struct {
		size: u32,
		flags: u32,
		buffer_bytes: u32,
		reserved: u32,
		format: ?*anyopaque,
		algorithm: windows.GUID,
	};
};
