//! The JSON functions that json.h declares, for the server's C code, which
//! links this as a library until the server is ported to Zig.

const std = @import("std");

/// A panic stops the server without the default handler's stack traces, which add over 300 KB.
pub const panic = std.debug.no_panic;

comptime {
	_ = @import("common").json;
}
