//! The named pipe between an MCP server and the agent inside the game.
//!
//! The server writes one request per line and the agent answers each with one
//! line. Both are JSON objects. A request has an "op" member and the op's
//! arguments; a response has either the result members or "error". Several
//! servers can be connected at once, each with an instance of the pipe.

const std = @import("std");

/// Goes up whenever a request or response changes shape, or an op is added. A
/// server that is the only one connected to an agent with another version loads
/// its own agent instead.
pub const version = 2;

pub const request_max = 64 * 1024;

/// The pipe's name for the game's process: \\.\pipe\avernum-agent-<pid>.
pub fn pipeName(buffer: []u8, process_id: u32) [:0]const u8 {
	return format(buffer, "\\\\.\\pipe\\avernum-agent-{d}", process_id);
}

/// The name of the pipe that agents built before the rename to avernum-agent.dll listen on.
pub fn olderPipeName(buffer: []u8, process_id: u32) [:0]const u8 {
	return format(buffer, "\\\\.\\pipe\\avernum3-agent-{d}", process_id);
}

fn format(buffer: []u8, comptime pattern: []const u8, process_id: u32) [:0]const u8 {
	const name = std.fmt.bufPrint(buffer[0 .. buffer.len - 1], pattern, .{process_id}) catch unreachable;
	buffer[name.len] = 0;
	return buffer[0..name.len :0];
}
