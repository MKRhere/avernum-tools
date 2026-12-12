//! Text encodings. The tools keep their text in UTF-8 and convert it here, in
//! one place, where it comes in or goes out in another encoding:
//!
//! - The games keep their text in Windows-1252: fromGame reads it and toGame
//!   writes it.
//! - Windows' wide functions take and return UTF-16: fromWide and toWide. The
//!   tools call the wide functions rather than the ones that use the system's
//!   code page.
//! - A path that a game got from Windows, such as its saved game's, is in the
//!   system's code page, since the games call the functions that use it:
//!   fromAnsi and toAnsi.
//!
//! Each function writes its result to out, cut short at a whole character if
//! out is too small, with a terminating zero after it.

const std = @import("std");
const windows = @import("windows.zig");

/// Room for the UTF-8 of any of the games' text fields, which are at most 256
/// bytes and take at most three bytes of UTF-8 for each.
pub const Buffer = [1024]u8;

/// U+FFFD, which stands for a character that can't be read.
pub const replacement: u21 = 0xFFFD;

/// The code points of Windows-1252's bytes 0x80 to 0x9F; its other bytes are Unicode's first 256 code points.
const windows_1252 = [32]u16{
	0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
	0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
	0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
	0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
};

pub const Character = struct {
	point: u21,
	/// The bytes the character takes; 1 for a byte that doesn't start a valid sequence, which reads as U+FFFD.
	length: usize,
	valid: bool,
};

/// The character at the start of UTF-8 text, which isn't empty.
pub fn decode(text: []const u8) Character {
	const invalid: Character = .{ .point = replacement, .length = 1, .valid = false };
	const length = std.unicode.utf8ByteSequenceLength(text[0]) catch return invalid;

	if (length > text.len)
		return invalid;
	const point = std.unicode.utf8Decode(text[0..length]) catch return invalid;
	return .{ .point = point, .length = length, .valid = true };
}

/// Writes a code point as UTF-8 into four bytes and returns how many it takes;
/// a surrogate, which UTF-8 can't hold, becomes U+FFFD.
pub fn encode(point: u21, out: *[4]u8) usize {
	const valid = if (point >= 0xD800 and point < 0xE000 or point > 0x10FFFF) replacement else point;

	return std.unicode.utf8Encode(valid, out) catch unreachable;
}

/// Appends a code point's UTF-8 to out at length, if it fits with a terminating zero after it.
fn put(point: u21, out: []u8, length: *usize) bool {
	var bytes: [4]u8 = undefined;
	const count = encode(point, &bytes);

	if (length.* + count >= out.len)
		return false;
	@memcpy(out[length.*..][0..count], bytes[0..count]);
	length.* += count;
	return true;
}

fn terminate(out: []u8, length: usize) [:0]const u8 {
	out[length] = 0;
	return out[0..length :0];
}

/// The text in a field up to its first zero. It reads one byte at a time and
/// stops there, since some of the game's texts are shorter than the size that
/// a caller gives, and the memory after them may not be there.
fn untilZero(field: []const u8) []const u8 {
	var length: usize = 0;

	while (length < field.len and field[length] != 0)
		length += 1;
	return field[0..length];
}

/// Reads the game's text in a field: Windows-1252 up to the field's first
/// zero, without the spaces that some of the game's texts end in.
pub fn fromGame(field: []const u8, out: []u8) [:0]const u8 {
	const text = std.mem.trimEnd(u8, untilZero(field), " ");
	var length: usize = 0;

	for (text) |byte| {
		const point: u21 = if (byte >= 0x80 and byte < 0xA0) windows_1252[byte - 0x80] else byte;
		if (!put(point, out, &length))
			break;
	}
	return terminate(out, length);
}

/// Reads the game's text in a field of size bytes at an address in its memory.
pub fn gameAt(address: usize, size: usize, out: []u8) [:0]const u8 {
	const field: [*]const u8 = @ptrFromInt(address);
	return fromGame(field[0..size], out);
}

/// Writes UTF-8 text as Windows-1252, for text that a tool gives the game; a
/// character that Windows-1252 doesn't have becomes a question mark.
pub fn toGame(text: []const u8, out: []u8) [:0]const u8 {
	var index: usize = 0;
	var length: usize = 0;

	while (index < text.len and length + 1 < out.len) {
		const character = decode(text[index..]);
		index += character.length;
		out[length] = if (character.point < 0x80 or (character.point >= 0xA0 and character.point < 0x100))
			@intCast(character.point)
		else if (std.mem.findScalar(u16, &windows_1252, @intCast(@min(character.point, 0xFFFF)))) |position|
			@intCast(0x80 + position)
		else
			'?';
		length += 1;
	}
	return terminate(out, length);
}

/// Reads UTF-16 from one of Windows' wide functions; a lone surrogate becomes U+FFFD.
pub fn fromWide(text: []const u16, out: []u8) [:0]const u8 {
	var index: usize = 0;
	var length: usize = 0;

	while (index < text.len) {
		const unit = text[index];
		var point: u21 = unit;

		index += 1;
		if (unit >= 0xD800 and unit < 0xDC00 and index < text.len and text[index] >= 0xDC00 and text[index] < 0xE000) {
			point = 0x10000 + ((@as(u21, unit) - 0xD800) << 10) + (text[index] - 0xDC00);
			index += 1;
		}
		if (!put(point, out, &length))
			break;
	}
	return terminate(out, length);
}

/// Writes UTF-8 text as UTF-16, for one of Windows' wide functions.
pub fn toWide(text: []const u8, out: []u16) [:0]const u16 {
	var index: usize = 0;
	var length: usize = 0;

	while (index < text.len) {
		const character = decode(text[index..]);
		const point = character.point;

		if (point >= 0x10000) {
			if (length + 2 >= out.len)
				break;
			out[length] = @intCast(0xD800 + ((point - 0x10000) >> 10));
			out[length + 1] = @intCast(0xDC00 + ((point - 0x10000) & 0x3FF));
			length += 2;
		} else {
			if (length + 1 >= out.len)
				break;
			out[length] = @intCast(point);
			length += 1;
		}
		index += character.length;
	}
	out[length] = 0;
	return out[0..length :0];
}

/// An environment variable's value, or null if it isn't set or doesn't fit in out.
pub fn environment(name: []const u8, out: []u8) ?[:0]const u8 {
	var wide_name: [128]u16 = undefined;
	var value: [windows.MAX_PATH * 4]u16 = undefined;
	const length = windows.GetEnvironmentVariableW(toWide(name, &wide_name), &value, value.len);

	if (length == 0 or length >= value.len)
		return null;
	return fromWide(value[0..length], out);
}

/// Reads text in the system's code page from a field, up to its first zero.
pub fn fromAnsi(field: []const u8, out: []u8) [:0]const u8 {
	const text = untilZero(field);
	var wide: [windows.MAX_PATH * 4]u16 = undefined;

	if (text.len == 0)
		return terminate(out, 0);
	const count = windows.MultiByteToWideChar(windows.CP_ACP, 0, text.ptr, @intCast(@min(text.len, wide.len)), &wide, wide.len);
	return fromWide(wide[0..@intCast(@max(count, 0))], out);
}

/// Writes UTF-8 text in the system's code page, for text that a tool gives a
/// game in place of Windows, such as a path; a character that the code page
/// doesn't have becomes a question mark.
pub fn toAnsi(text: []const u8, out: []u8) [:0]const u8 {
	var wide: [windows.MAX_PATH * 4]u16 = undefined;
	const units = toWide(text, &wide);

	if (units.len == 0)
		return terminate(out, 0);
	const count = windows.WideCharToMultiByte(windows.CP_ACP, 0, units.ptr, @intCast(units.len), out.ptr, @intCast(out.len - 1), null, null);
	return terminate(out, @intCast(@max(count, 0)));
}

// The C interface, as text.h declares it.

fn cField(field: ?[*]const u8, size: usize) []const u8 {
	return if (field) |bytes| bytes[0..size] else &.{};
}

export fn text_from_game(field: ?[*]const u8, size: usize, out: [*]u8, out_size: usize) usize {
	if (out_size == 0)
		return 0;
	return fromGame(cField(field, size), out[0..out_size]).len;
}

export fn text_from_ansi(field: ?[*]const u8, size: usize, out: [*]u8, out_size: usize) usize {
	if (out_size == 0)
		return 0;
	return fromAnsi(cField(field, size), out[0..out_size]).len;
}

export fn text_to_ansi(text: [*:0]const u8, out: [*]u8, out_size: usize) usize {
	if (out_size == 0)
		return 0;
	return toAnsi(std.mem.span(text), out[0..out_size]).len;
}

export fn text_from_wide(text: [*:0]const u16, out: [*]u8, out_size: usize) usize {
	if (out_size == 0)
		return 0;
	return fromWide(std.mem.span(text), out[0..out_size]).len;
}

export fn text_to_wide(text: [*:0]const u8, out: [*]u16, out_count: usize) usize {
	if (out_count == 0)
		return 0;
	return toWide(std.mem.span(text), out[0..out_count]).len;
}
