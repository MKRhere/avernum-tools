//! Hooks at the start of a game's functions, for the C code of ddraw.dll and
//! the agent (hook.h), so that each can learn of the game's calls, before and
//! after, and both can hook the same function.
//!
//! A jump replaces the function's first instructions and leads to a stub,
//! which calls the hook's enter callback with the call's stack, then runs the
//! replaced instructions and jumps on into the function. When enter asks for
//! it, the stub also swaps the return address for an exit of its own, which
//! calls the exit callback when the function returns and then returns to the
//! caller. The functions must be cdecl, so that the caller removes the
//! arguments, and then the hook needs no knowledge of them.
//!
//! A function that another hook already starts with a jump is hooked in a
//! chain: the stub runs the callbacks and then follows that jump, so both
//! hooks run, the newer first. Removing a hook puts back the bytes it replaced
//! if its jump is still first, and in any case turns its stub into a plain
//! jump on, so a chain stays whole whichever hook goes first. The stubs are in
//! memory that is never freed, since a hooked call may still return through
//! one after its hook is gone.
//!
//! The hooks keep the callers' return addresses on one stack, so they must all
//! run on one thread: the enter callback leaves out calls on others.

const std = @import("std");
const windows = @import("windows.zig");

pub const Hook = extern struct {
	/// The function's address, its first bytes as the hook expects them, and how many: whole instructions that can
	/// run anywhere, 5 to 16 bytes.
	function: usize,
	start: [16]u8,
	length: usize,
	/// Called as the function starts, with its stack: the return address, then the arguments. Returns whether to
	/// call exit when this call returns.
	enter: ?*const fn (hook: *Hook, stack: [*]u32) callconv(.c) c_int,
	/// Called as a call that enter asked for returns, with returned 1 and what the function returned in eax, or with
	/// returned 0 and result 0 for one that a jump left instead, found when a call it was inside returns.
	exit: ?*const fn (hook: *Hook, returned: c_int, result: u32) callconv(.c) void,
	/// The user's, such as which kind of call the hook is for.
	data: c_int,
	/// Set by hook_install: the bytes the jump replaced, the stub, and whether the hook is installed.
	saved: [16]u8,
	saved_length: usize,
	stub: usize,
	installed: c_int,
};

const entry_size = 64;
const stub_size = 128;
/// The size of the code Code.callHandler writes, after which an entry stub goes on into the function.
const handler_call_size = 20;
/// The stubs, carved from pages that are never freed.
var page: ?[*]u8 = null;
var page_used: usize = 0;

/// The return addresses of the calls that enter asked to hear of and that haven't returned, and where each was on
/// the stack.
const Return = struct { slot: *u32, address: u32, hook: *Hook };
var returns: [64]Return = undefined;
var return_count: usize = 0;

fn enterCall(hook: *Hook, stack: [*]u32) callconv(.c) void {
	const enter = hook.enter orelse return;

	// With no room left to keep the return address, the call isn't told of, so that enter and exit stay paired.
	if (hook.exit != null and return_count == returns.len)
		return;
	if (enter(hook, stack) == 0 or hook.exit == null)
		return;
	returns[return_count] = .{ .slot = &stack[0], .address = stack[0], .hook = hook };
	return_count += 1;
	stack[0] = @intCast(hook.stub + entry_size);
}

fn returnCall(hook: *Hook, slot: *u32) callconv(.c) void {
	var found = return_count;

	_ = hook;
	while (found > 0) {
		found -= 1;
		if (returns[found].slot == slot)
			break;
	}
	// Until the return address goes in, the slot holds eax as the function returned it, which the exit pushed there.
	const result = slot.*;
	slot.* = returns[found].address;
	while (return_count > found) {
		return_count -= 1;
		const entry = returns[return_count];
		const returned = return_count == found;
		if (entry.hook.exit) |exit|
			exit(entry.hook, @intFromBool(returned), if (returned) result else 0);
	}
}

fn writeCode(address: [*]u8, bytes: []const u8) void {
	var protection: windows.DWORD = undefined;

	_ = windows.VirtualProtect(address, bytes.len, windows.PAGE_EXECUTE_READWRITE, &protection);
	@memcpy(address[0..bytes.len], bytes);
	_ = windows.VirtualProtect(address, bytes.len, protection, &protection);
	_ = windows.FlushInstructionCache(windows.GetCurrentProcess(), address, bytes.len);
}

/// Code put together in a buffer that will run at location.
const Code = struct {
	bytes: [*]u8,
	location: usize,
	length: usize = 0,

	fn put(code: *Code, bytes: []const u8) void {
		@memcpy(code.bytes[code.length..][0..bytes.len], bytes);
		code.length += bytes.len;
	}

	fn put32(code: *Code, value: u32) void {
		code.put(std.mem.asBytes(&value));
	}

	/// A CALL (0xE8) or JMP (0xE9) to target.
	fn branch(code: *Code, opcode: u8, target: usize) void {
		code.put(&.{opcode});
		code.put32(@bitCast(@as(i32, @intCast(@as(isize, @bitCast(target)) - @as(isize, @bitCast(code.location + code.length + 4))))));
	}

	/// Calls handler(hook, the stack above the registers that pushad saved), keeping every register.
	fn callHandler(code: *Code, hook: *Hook, handler: usize) void {
		code.put(&.{ 0x60, 0x8D, 0x44, 0x24, 0x20, 0x50 }); // pushad; lea eax, [esp + 0x20]; push eax
		code.put(&.{0x68}); // push hook
		code.put32(@intCast(@intFromPtr(hook)));
		code.branch(0xE8, handler);
		code.put(&.{ 0x83, 0xC4, 0x08, 0x61 }); // add esp, 8; popad
	}
};

/// Room for a hook's stub: the entry, then from entry_size the exit.
fn allocateStub() ?[*]u8 {
	if (page == null or page_used + stub_size > 4096) {
		const memory = windows.VirtualAllocEx(windows.GetCurrentProcess(), null, 4096, windows.MEM_COMMIT | windows.MEM_RESERVE, windows.PAGE_EXECUTE_READWRITE) orelse return null;
		page = @ptrCast(memory);
		page_used = 0;
	}
	const stub = page.? + page_used;
	page_used += stub_size;
	return stub;
}

/// The target of a JMP (0xE9) at address.
fn jumpTarget(address: [*]const u8) usize {
	const offset = std.mem.readInt(i32, address[1..5], .little);
	return @bitCast(@as(isize, @bitCast(@intFromPtr(address) + 5)) + offset);
}

/// Hooks the function, as hook.h describes. Returns 0 when its first bytes are neither the expected ones nor another
/// hook's jump, or when there is no memory for the stub.
export fn hook_install(hook: *Hook) c_int {
	if (hook.installed != 0)
		return 1;
	if (hook.length < 5 or hook.length > hook.start.len)
		return 0;
	const code: [*]u8 = @ptrFromInt(hook.function);
	const chained = code[0] == 0xE9 and !std.mem.eql(u8, code[0..hook.length], hook.start[0..hook.length]);
	if (!chained and !std.mem.eql(u8, code[0..hook.length], hook.start[0..hook.length]))
		return 0;
	const stub = allocateStub() orelse return 0;
	hook.stub = @intFromPtr(stub);
	var entry: Code = .{ .bytes = stub, .location = hook.stub };
	entry.callHandler(hook, @intFromPtr(&enterCall));
	if (chained) {
		// The other hook's jump, which the stub follows instead of running the function's own instructions.
		entry.branch(0xE9, jumpTarget(code));
		hook.saved_length = 5;
	} else {
		entry.put(hook.start[0..hook.length]);
		entry.branch(0xE9, hook.function + hook.length);
		hook.saved_length = hook.length;
	}
	// The exit: room for the return address, which returnCall writes, then a return to it.
	var exit: Code = .{ .bytes = stub + entry_size, .location = hook.stub + entry_size };
	exit.put(&.{0x50}); // push eax
	exit.callHandler(hook, @intFromPtr(&returnCall));
	exit.put(&.{0xC3}); // ret
	_ = windows.FlushInstructionCache(windows.GetCurrentProcess(), stub, stub_size);
	@memcpy(hook.saved[0..hook.saved_length], code[0..hook.saved_length]);
	var jump: [16]u8 = @splat(0x90);
	var patch: Code = .{ .bytes = &jump, .location = hook.function };
	patch.branch(0xE9, hook.stub);
	writeCode(code, jump[0..hook.saved_length]);
	hook.installed = 1;
	return 1;
}

/// Removes the hook, as hook.h describes.
export fn hook_remove(hook: *Hook) void {
	if (hook.installed == 0)
		return;
	const code: [*]u8 = @ptrFromInt(hook.function);
	const stub: [*]u8 = @ptrFromInt(hook.stub);
	// Past the handler call: the replaced instructions or the other hook's jump, from where the stub goes on.
	const go_on = hook.stub + handler_call_size;
	var bypass: [5]u8 = undefined;
	var jump: Code = .{ .bytes = &bypass, .location = hook.stub };

	if (code[0] == 0xE9 and jumpTarget(code) == hook.stub)
		writeCode(code, hook.saved[0..hook.saved_length]);
	jump.branch(0xE9, go_on);
	writeCode(stub, &bypass);
	hook.installed = 0;
}
