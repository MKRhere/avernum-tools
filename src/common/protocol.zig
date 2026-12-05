//! The named pipe between the MCP server and the agent inside the game.
//!
//! The server writes one request per line and the agent answers each with one
//! line. Both are JSON objects. A request has an "op" member and the op's
//! arguments; a response has either the result members or "error".
//!
//! protocol.h holds the same values for the server, until it is ported.

const std = @import("std");

/// Changes whenever a request or response changes shape.
pub const version = 1;

pub const request_max = 64 * 1024;

/// The pipe's name for the game's process: \\.\pipe\avernum3-agent-<pid>.
pub fn pipeName(buffer: []u8, process_id: u32) [:0]const u8 {
	const name = std.fmt.bufPrint(buffer[0 .. buffer.len - 1], "\\\\.\\pipe\\avernum3-agent-{d}", .{process_id}) catch unreachable;
	buffer[name.len] = 0;
	return buffer[0..name.len :0];
}
