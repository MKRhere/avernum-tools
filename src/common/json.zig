//! A small JSON reader and writer, shared by the agent and the MCP server.
//!
//! The reader splits a text into tokens without copying it, like jsmn. The
//! writer appends to a growable buffer and places commas itself.
//!
//! The C code uses the same functions through json.h, so the types are extern
//! structs laid out as json.h declares them, tokens are numbered with c_int and
//! -1 means none, and buffers grow with the C library's realloc.

const std = @import("std");

const max_depth = 64;
pub const writer_depth = 32;

pub const Type = enum(c_int) {
	none,
	object,
	array,
	string,
	number,
	true,
	false,
	null,
};

pub const Token = extern struct {
	type: Type,
	/// The token's text, without the quotes of a string.
	start: c_int,
	end: c_int,
	/// The number of members of an object or elements of an array.
	size: c_int,
	/// The index of the first token after this token and its children.
	next: c_int,
};

const Parser = struct {
	text: []const u8,
	position: usize = 0,
	tokens: []Token,
	count: usize = 0,

	fn skipSpace(p: *Parser) void {
		while (p.position < p.text.len) : (p.position += 1) {
			switch (p.text[p.position]) {
				' ', '\t', '\n', '\r' => {},
				else => return,
			}
		}
	}

	fn add(p: *Parser, token_type: Type, start: usize) ?usize {
		if (p.count >= p.tokens.len)
			return null;
		p.tokens[p.count] = .{ .type = token_type, .start = @intCast(start), .end = @intCast(start), .size = 0, .next = 0 };
		p.count += 1;
		return p.count - 1;
	}

	fn finish(p: *Parser, index: usize) void {
		p.tokens[index].end = @intCast(p.position);
		p.tokens[index].next = @intCast(p.count);
	}

	fn string(p: *Parser) ?usize {
		const index = p.add(.string, p.position + 1) orelse return null;

		p.position += 1;
		while (p.position < p.text.len) {
			const c = p.text[p.position];

			if (c == '"') {
				p.finish(index);
				p.position += 1;
				return index;
			}
			if (c < 0x20)
				return null;
			// An escape is skipped whole. The digits of \uXXXX are ordinary characters.
			p.position += if (c == '\\') 2 else 1;
		}
		return null;
	}

	fn literal(p: *Parser, word: []const u8, token_type: Type) ?usize {
		if (!std.mem.startsWith(u8, p.text[p.position..], word))
			return null;
		const index = p.add(token_type, p.position) orelse return null;
		p.position += word.len;
		p.finish(index);
		return index;
	}

	fn number(p: *Parser) ?usize {
		const index = p.add(.number, p.position) orelse return null;

		while (p.position < p.text.len and std.mem.findScalar(u8, "+-0123456789.eE", p.text[p.position]) != null)
			p.position += 1;
		p.finish(index);
		return if (p.tokens[index].end > p.tokens[index].start) index else null;
	}

	fn container(p: *Parser, depth: usize, comptime close: u8) ?usize {
		const index = p.add(if (close == '}') .object else .array, p.position) orelse return null;

		if (depth > max_depth)
			return null;
		p.position += 1;
		p.skipSpace();
		if (p.position < p.text.len and p.text[p.position] == close) {
			p.position += 1;
		} else while (true) {
			p.skipSpace();
			if (close == '}') {
				if (p.position >= p.text.len or p.text[p.position] != '"' or p.string() == null)
					return null;
				p.skipSpace();
				if (p.position >= p.text.len or p.text[p.position] != ':')
					return null;
				p.position += 1;
			}
			_ = p.value(depth + 1) orelse return null;
			p.tokens[index].size += 1;
			p.skipSpace();
			if (p.position >= p.text.len)
				return null;
			if (p.text[p.position] == ',') {
				p.position += 1;
				continue;
			}
			if (p.text[p.position] != close)
				return null;
			p.position += 1;
			break;
		}
		p.finish(index);
		return index;
	}

	fn value(p: *Parser, depth: usize) ?usize {
		p.skipSpace();
		if (p.position >= p.text.len)
			return null;
		return switch (p.text[p.position]) {
			'{' => p.container(depth, '}'),
			'[' => p.container(depth, ']'),
			'"' => p.string(),
			't' => p.literal("true", .true),
			'f' => p.literal("false", .false),
			'n' => p.literal("null", .null),
			'-', '0'...'9' => p.number(),
			else => null,
		};
	}
};

fn hexDigit(c: u8) ?u32 {
	return switch (c) {
		'0'...'9' => c - '0',
		'a'...'f' => c - 'a' + 10,
		'A'...'F' => c - 'A' + 10,
		else => null,
	};
}

fn readHex4(digits: []const u8) u32 {
	var value: u32 = 0;
	for (digits[0..4]) |c|
		value = value << 4 | (hexDigit(c) orelse return 0xFFFD);
	return value;
}

/// Writes a code point as UTF-8 and returns the number of bytes.
fn putUtf8(out: []u8, code: u32) usize {
	if (code < 0x80) {
		out[0] = @intCast(code);
		return 1;
	}
	if (code < 0x800) {
		out[0] = @intCast(0xC0 | code >> 6);
		out[1] = @intCast(0x80 | (code & 0x3F));
		return 2;
	}
	if (code < 0x10000) {
		out[0] = @intCast(0xE0 | code >> 12);
		out[1] = @intCast(0x80 | (code >> 6 & 0x3F));
		out[2] = @intCast(0x80 | (code & 0x3F));
		return 3;
	}
	out[0] = @intCast(0xF0 | code >> 18);
	out[1] = @intCast(0x80 | (code >> 12 & 0x3F));
	out[2] = @intCast(0x80 | (code >> 6 & 0x3F));
	out[3] = @intCast(0x80 | (code & 0x3F));
	return 4;
}

pub const Json = extern struct {
	text: [*]const u8,
	tokens: [*]Token,
	count: c_int,

	/// Returns the number of tokens, or -1 if the text isn't valid JSON or has more tokens than there is room for.
	pub fn parse(json: *Json, text: []const u8, tokens: []Token) c_int {
		var p = Parser{ .text = text, .tokens = tokens };

		json.* = .{ .text = text.ptr, .tokens = tokens.ptr, .count = 0 };
		_ = p.value(0) orelse return -1;
		p.skipSpace();
		if (p.position != text.len)
			return -1;
		json.count = @intCast(p.count);
		return json.count;
	}

	fn token(json: *const Json, index: c_int) Token {
		return json.tokens[@intCast(index)];
	}

	pub fn typeOf(json: *const Json, index: c_int) Type {
		if (index < 0 or index >= json.count)
			return .none;
		return json.token(index).type;
	}

	/// The token of an object member's value, or -1.
	pub fn get(json: *const Json, object: c_int, key: []const u8) c_int {
		if (json.typeOf(object) != .object)
			return -1;
		var member = object + 1;
		for (0..@intCast(json.token(object).size)) |_| {
			if (json.equals(member, key))
				return member + 1;
			member = json.token(member + 1).next;
		}
		return -1;
	}

	/// The token of an array element, or -1.
	pub fn element(json: *const Json, array: c_int, index: c_int) c_int {
		if (json.typeOf(array) != .array or index < 0 or index >= json.token(array).size)
			return -1;
		var current = array + 1;
		for (0..@intCast(index)) |_|
			current = json.token(current).next;
		return current;
	}

	/// The token's text as it stands in the JSON, without the quotes of a string.
	pub fn raw(json: *const Json, index: c_int) []const u8 {
		const t = json.token(index);
		return json.text[@intCast(t.start)..@intCast(t.end)];
	}

	/// Copies a string token, unescaped, as UTF-8, with a terminating zero.
	/// Returns its length, or -1 if the token isn't a string. A string too long for out is cut short.
	pub fn string(json: *const Json, index: c_int, out: []u8) c_int {
		if (json.typeOf(index) != .string or out.len == 0)
			return -1;
		const text = json.raw(index);
		var s: usize = 0;
		var length: usize = 0;
		while (s < text.len) {
			var bytes: [4]u8 = undefined;
			var count: usize = 1;

			if (text[s] != '\\') {
				bytes[0] = text[s];
				s += 1;
			} else {
				const c = if (s + 1 < text.len) text[s + 1] else 0;

				s += 2;
				switch (c) {
					'b' => bytes[0] = 8,
					'f' => bytes[0] = 12,
					'n' => bytes[0] = '\n',
					'r' => bytes[0] = '\r',
					't' => bytes[0] = '\t',
					'u' => {
						const left = text.len -| s;
						var code: u32 = if (left >= 4) readHex4(text[s..]) else 0xFFFD;

						s += @min(left, 4);
						if (code >= 0xD800 and code < 0xDC00 and text.len -| s >= 6 and text[s] == '\\' and text[s + 1] == 'u') {
							const low = readHex4(text[s + 2 ..]);

							if (low >= 0xDC00 and low < 0xE000) {
								code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
								s += 6;
							}
						}
						count = putUtf8(&bytes, code);
					},
					else => bytes[0] = c,
				}
			}
			if (length + count >= out.len)
				break;
			@memcpy(out[length..][0..count], bytes[0..count]);
			length += count;
		}
		out[length] = 0;
		return @intCast(length);
	}

	/// Compares a string token with text.
	pub fn equals(json: *const Json, index: c_int, text: []const u8) bool {
		var value: [512]u8 = undefined;
		const length = json.string(index, &value);

		return length >= 0 and length < value.len - 4 and std.mem.eql(u8, value[0..@intCast(length)], text);
	}

	pub fn number(json: *const Json, index: c_int, fallback: f64) f64 {
		if (json.typeOf(index) != .number)
			return fallback;
		return std.fmt.parseFloat(f64, json.raw(index)) catch 0;
	}

	pub fn int(json: *const Json, index: c_int, fallback: c_int) c_int {
		if (json.typeOf(index) != .number)
			return fallback;
		const value = json.number(index, @floatFromInt(fallback));
		if (std.math.isNan(value))
			return fallback;
		// Truncated towards zero, as C converts a double to an int, and kept within an int's range.
		return @intFromFloat(std.math.clamp(value, -2147483648.0, 2147483647.0));
	}

	pub fn boolean(json: *const Json, index: c_int, fallback: c_int) c_int {
		return switch (json.typeOf(index)) {
			.true => 1,
			.false => 0,
			else => fallback,
		};
	}
};

/// Windows-1252 code points for bytes 0x80 to 0x9F.
const windows_1252 = [32]u16{
	0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
	0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
	0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
	0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
};

const base64_digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

pub const Buffer = extern struct {
	data: ?[*]u8 = null,
	length: usize = 0,
	capacity: usize = 0,

	/// Appends bytes and keeps a terminating zero after them.
	pub fn append(buffer: *Buffer, bytes: []const u8) void {
		if (buffer.length + bytes.len + 1 > buffer.capacity) {
			var capacity: usize = if (buffer.capacity != 0) buffer.capacity else 256;

			while (capacity < buffer.length + bytes.len + 1)
				capacity *= 2;
			const data = std.c.realloc(@ptrCast(buffer.data), capacity) orelse @panic("out of memory");
			buffer.data = @ptrCast(data);
			buffer.capacity = capacity;
		}
		const data = buffer.data.?;
		@memcpy(data[buffer.length..][0..bytes.len], bytes);
		buffer.length += bytes.len;
		data[buffer.length] = 0;
	}

	pub fn items(buffer: *const Buffer) []u8 {
		return if (buffer.data) |data| data[0..buffer.length] else &.{};
	}

	pub fn clear(buffer: *Buffer) void {
		buffer.length = 0;
		if (buffer.data) |data|
			data[0] = 0;
	}

	pub fn free(buffer: *Buffer) void {
		std.c.free(@ptrCast(buffer.data));
		buffer.* = .{};
	}

	/// Appends a quoted JSON string. Bytes above 0x7F are read as Windows-1252, which the games use.
	pub fn jsonString(buffer: *Buffer, text: []const u8) void {
		buffer.append("\"");
		for (text) |c| {
			var bytes: [8]u8 = undefined;
			const count: usize = switch (c) {
				'"', '\\' => blk: {
					bytes[0] = '\\';
					bytes[1] = c;
					break :blk 2;
				},
				'\n' => copy(&bytes, "\\n"),
				'\r' => copy(&bytes, "\\r"),
				'\t' => copy(&bytes, "\\t"),
				0...8, 11, 12, 14...0x1F => (std.fmt.bufPrint(&bytes, "\\u{x:0>4}", .{c}) catch unreachable).len,
				0x20...0x21, 0x23...0x5B, 0x5D...0x7F => blk: {
					bytes[0] = c;
					break :blk 1;
				},
				0x80...0x9F => putUtf8(&bytes, windows_1252[c - 0x80]),
				0xA0...0xFF => putUtf8(&bytes, c),
			};
			buffer.append(bytes[0..count]);
		}
		buffer.append("\"");
	}

	fn copy(out: []u8, text: []const u8) usize {
		@memcpy(out[0..text.len], text);
		return text.len;
	}

	pub fn base64(buffer: *Buffer, data: []const u8) void {
		var i: usize = 0;
		while (i < data.len) : (i += 3) {
			var value: u32 = @as(u32, data[i]) << 16;
			if (i + 1 < data.len)
				value |= @as(u32, data[i + 1]) << 8;
			if (i + 2 < data.len)
				value |= data[i + 2];
			const quad = [4]u8{
				base64_digits[value >> 18 & 63],
				base64_digits[value >> 12 & 63],
				if (i + 1 < data.len) base64_digits[value >> 6 & 63] else '=',
				if (i + 2 < data.len) base64_digits[value & 63] else '=',
			};
			buffer.append(&quad);
		}
	}
};

/// Decodes base64 into out, which needs text.len * 3 / 4 bytes, and returns the number of bytes.
pub fn base64Decode(text: []const u8, out: []u8) usize {
	var count: usize = 0;
	var value: u32 = 0;
	var bits: u5 = 0;

	for (text) |c| {
		if (c == '=')
			break;
		const digit = std.mem.findScalar(u8, base64_digits, c) orelse continue;
		value = value << 6 | @as(u32, @intCast(digit));
		bits += 6;
		if (bits >= 8) {
			bits -= 8;
			out[count] = @truncate(value >> bits);
			count += 1;
		}
	}
	return count;
}

pub const Writer = extern struct {
	buffer: *Buffer,
	depth: c_int = 0,
	/// Whether the container at each depth has had a member or element yet.
	started: [writer_depth]u8 = @splat(0),
	/// A key was written and its value is next.
	after_key: c_int = 0,

	pub fn init(buffer: *Buffer) Writer {
		return .{ .buffer = buffer };
	}

	/// Writes the comma before a member or element, unless it is the first or follows its key.
	fn separate(writer: *Writer) void {
		if (writer.after_key != 0) {
			writer.after_key = 0;
			return;
		}
		if (writer.depth > 0 and writer.depth <= writer_depth) {
			const index: usize = @intCast(writer.depth - 1);
			if (writer.started[index] != 0)
				writer.buffer.append(",");
			writer.started[index] = 1;
		}
	}

	fn begin(writer: *Writer, bracket: []const u8) void {
		writer.separate();
		writer.buffer.append(bracket);
		if (writer.depth >= 0 and writer.depth < writer_depth)
			writer.started[@intCast(writer.depth)] = 0;
		writer.depth += 1;
	}

	fn end(writer: *Writer, bracket: []const u8) void {
		writer.depth -= 1;
		writer.buffer.append(bracket);
	}

	pub fn objectBegin(writer: *Writer) void {
		writer.begin("{");
	}

	pub fn objectEnd(writer: *Writer) void {
		writer.end("}");
	}

	pub fn arrayBegin(writer: *Writer) void {
		writer.begin("[");
	}

	pub fn arrayEnd(writer: *Writer) void {
		writer.end("]");
	}

	pub fn key(writer: *Writer, name: []const u8) void {
		writer.separate();
		writer.buffer.jsonString(name);
		writer.buffer.append(":");
		writer.after_key = 1;
	}

	pub fn string(writer: *Writer, text: []const u8) void {
		writer.separate();
		writer.buffer.jsonString(text);
	}

	pub fn int(writer: *Writer, value: i64) void {
		var digits: [24]u8 = undefined;

		writer.separate();
		writer.buffer.append(std.fmt.bufPrint(&digits, "{d}", .{value}) catch unreachable);
	}

	pub fn boolean(writer: *Writer, value: bool) void {
		writer.separate();
		writer.buffer.append(if (value) "true" else "false");
	}

	pub fn @"null"(writer: *Writer) void {
		writer.separate();
		writer.buffer.append("null");
	}

	/// Writes text that is already JSON.
	pub fn raw(writer: *Writer, json: []const u8) void {
		writer.separate();
		writer.buffer.append(json);
	}
};

// The C interface, as json.h declares it.

/// A C pointer and length as a slice; C passes NULL with a length of 0.
fn cSlice(data: ?[*]const u8, length: usize) []const u8 {
	return if (data) |d| d[0..length] else &.{};
}

export fn json_parse(json: *Json, text: [*]const u8, length: c_int, tokens: [*]Token, max: c_int) c_int {
	return json.parse(text[0..@intCast(length)], tokens[0..@intCast(max)]);
}

export fn json_get(json: *const Json, object: c_int, key: [*:0]const u8) c_int {
	return json.get(object, std.mem.span(key));
}

export fn json_element(json: *const Json, array: c_int, index: c_int) c_int {
	return json.element(array, index);
}

export fn json_type_of(json: *const Json, index: c_int) Type {
	return json.typeOf(index);
}

export fn json_string(json: *const Json, index: c_int, out: [*]u8, size: c_int) c_int {
	if (size <= 0)
		return -1;
	return json.string(index, out[0..@intCast(size)]);
}

export fn json_equals(json: *const Json, index: c_int, text: [*:0]const u8) c_int {
	return @intFromBool(json.equals(index, std.mem.span(text)));
}

export fn json_number(json: *const Json, index: c_int, fallback: f64) f64 {
	return json.number(index, fallback);
}

export fn json_int(json: *const Json, index: c_int, fallback: c_int) c_int {
	return json.int(index, fallback);
}

export fn json_bool(json: *const Json, index: c_int, fallback: c_int) c_int {
	return json.boolean(index, fallback);
}

export fn buffer_append(buffer: *Buffer, data: ?[*]const u8, length: usize) void {
	buffer.append(cSlice(data, length));
}

export fn buffer_puts(buffer: *Buffer, text: [*:0]const u8) void {
	buffer.append(std.mem.span(text));
}

export fn buffer_clear(buffer: *Buffer) void {
	buffer.clear();
}

export fn buffer_free(buffer: *Buffer) void {
	buffer.free();
}

export fn buffer_json_string(buffer: *Buffer, text: ?[*]const u8, length: usize) void {
	buffer.jsonString(cSlice(text, length));
}

export fn buffer_base64(buffer: *Buffer, data: ?[*]const u8, length: usize) void {
	buffer.base64(cSlice(data, length));
}

export fn base64_decode(text: ?[*]const u8, length: usize, out: [*]u8) usize {
	return base64Decode(cSlice(text, length), out[0 .. length * 3 / 4]);
}

export fn json_writer_init(writer: *Writer, buffer: *Buffer) void {
	writer.* = Writer.init(buffer);
}

export fn json_object_begin(writer: *Writer) void {
	writer.objectBegin();
}

export fn json_object_end(writer: *Writer) void {
	writer.objectEnd();
}

export fn json_array_begin(writer: *Writer) void {
	writer.arrayBegin();
}

export fn json_array_end(writer: *Writer) void {
	writer.arrayEnd();
}

export fn json_key(writer: *Writer, key: [*:0]const u8) void {
	writer.key(std.mem.span(key));
}

export fn json_write_string(writer: *Writer, text: [*:0]const u8) void {
	writer.string(std.mem.span(text));
}

export fn json_write_string_n(writer: *Writer, text: ?[*]const u8, length: usize) void {
	writer.string(cSlice(text, length));
}

export fn json_write_int(writer: *Writer, value: c_longlong) void {
	writer.int(value);
}

export fn json_write_bool(writer: *Writer, value: c_int) void {
	writer.boolean(value != 0);
}

export fn json_write_null(writer: *Writer) void {
	writer.@"null"();
}

export fn json_write_raw(writer: *Writer, json: [*:0]const u8) void {
	writer.raw(std.mem.span(json));
}
