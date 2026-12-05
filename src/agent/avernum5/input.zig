//! Keys and clicks for Avernum 5, put into what the game reads from DirectInput.
//!
//! The game reads the keyboard's 256 scan-code bytes and the mouse's state once
//! per frame, and moves its own cursor by the mouse's movement. The agent
//! replaces GetDeviceState in the devices' vtable, after ddraw.dll's
//! replacement if there is one: it adds the keys it holds to what the keyboard
//! read returns and, while it has the mouse, puts the game's cursor where it
//! clicks and gives the game its buttons. Nothing reaches the real keyboard or
//! mouse, and the mouse is the user's again between clicks.

const std = @import("std");
const common = @import("common");
const directx = common.directx;
const direct_input = directx.direct_input;
const windows = common.windows;

/// The game's DirectInput devices, made before its main loop starts.
const keyboard: *const ?*anyopaque = @ptrFromInt(0x559284);
const mouse: *const ?*anyopaque = @ptrFromInt(0x559288);

/// The game's cursor, which it moves by the mouse's movement.
const cursor_x: *volatile i32 = @ptrFromInt(0x4A2768);
const cursor_y: *volatile i32 = @ptrFromInt(0x4A276C);

/// Where the input handler's keyboard read returns to. The game handles keys and
/// clicks in that handler (0x4556A0), which the frame calls only while the game
/// takes input; it reads the keyboard at other times too.
const handler_read_return = 0x4556C2;

var hooked = false;
var keyboard_previous: direct_input.GetDeviceState = undefined;
/// Null while the mouse shares the keyboard's vtable.
var mouse_previous: ?direct_input.GetDeviceState = null;

/// The scan codes that the agent holds down.
var held: [256]bool = @splat(false);
var mouse_taken = false;
var mouse_x: i32 = 0;
var mouse_y: i32 = 0;
var buttons: [4]u8 = @splat(0);

/// How many times the input handler has read the keyboard; each is one frame in which the game took input.
pub var handler_reads: u32 = 0;

fn getDeviceState(device: *anyopaque, size: windows.DWORD, data: [*]u8) callconv(.winapi) windows.HRESULT {
	const is_mouse = device == mouse.*;
	const previous = if (is_mouse) mouse_previous orelse keyboard_previous else keyboard_previous;
	const result = previous(device, size, data);

	if (device == keyboard.* and size == 256) {
		for (held, 0..) |down, code| {
			if (down)
				data[code] |= 0x80;
		}
		if (@returnAddress() == handler_read_return)
			handler_reads +%= 1;
	} else if (is_mouse and mouse_taken and size >= @sizeOf(direct_input.MouseState)) {
		const state: *align(1) direct_input.MouseState = @ptrCast(data);

		state.x = 0;
		state.y = 0;
		state.z = 0;
		state.buttons = buttons;
		cursor_x.* = mouse_x;
		cursor_y.* = mouse_y;
	}
	return result;
}

/// Why the agent can't put in its input, or null.
pub fn check() ?[*:0]const u8 {
	if (keyboard.* == null or mouse.* == null)
		return "the game hasn't set up its keyboard and mouse yet";
	return null;
}

/// Replaces GetDeviceState. Called on the game's thread, between frames, so the game is never inside it.
pub fn hook() void {
	if (hooked)
		return;
	hooked = true;
	const previous = directx.replaceMethod(keyboard.*.?, direct_input.get_device_state, @intFromPtr(&getDeviceState)) orelse return;
	keyboard_previous = @ptrFromInt(previous);
	if (directx.replaceMethod(mouse.*.?, direct_input.get_device_state, @intFromPtr(&getDeviceState))) |own|
		mouse_previous = @ptrFromInt(own);
}

/// Puts back what was in the vtables. Called on the game's thread, between frames.
pub fn unhook() void {
	if (!hooked)
		return;
	release();
	if (mouse_previous) |previous|
		_ = directx.replaceMethod(mouse.*.?, direct_input.get_device_state, @intFromPtr(previous));
	_ = directx.replaceMethod(keyboard.*.?, direct_input.get_device_state, @intFromPtr(keyboard_previous));
	hooked = false;
}

pub fn hold(code: u8, down: bool) void {
	held[code] = down;
}

/// Takes the mouse and puts the game's cursor at a point, with no button held.
pub fn takeMouse(x: i32, y: i32) void {
	mouse_x = x;
	mouse_y = y;
	buttons = @splat(0);
	mouse_taken = true;
}

/// Holds or lets go of a mouse button: 0 is the left one, 1 the right one.
pub fn holdButton(button: usize, down: bool) void {
	buttons[button] = if (down) 0x80 else 0;
}

/// Lets go of every key and gives the mouse back.
pub fn release() void {
	held = @splat(false);
	buttons = @splat(0);
	mouse_taken = false;
}
