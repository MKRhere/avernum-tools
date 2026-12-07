//! Which Avernum game a process runs, for ddraw.dll and the agent, which both
//! run inside the game.

const image = @import("image.zig");

/// The games the tools support.
pub const Game = enum {
	unknown,
	avernum_1,
	avernum_2,
	avernum_3,
	avernum_4,
	avernum_5,
	avernum_6,
	blades,
};

const Executable = struct {
	game: Game,
	time_stamp: u32,
	image_size: u32,
};

/// The Windows releases that GOG sells.
const executables = [_]Executable{
	// Avernum v1.0.3, built in 2007.
	.{ .game = .avernum_1, .time_stamp = 0x45D451C2, .image_size = 0x9F5000 },
	// Avernum 2 v1.0.1, built in 2007.
	.{ .game = .avernum_2, .time_stamp = 0x45D45382, .image_size = 0x374000 },
	// Avernum 3 v1.0.0, built in 2002.
	.{ .game = .avernum_3, .time_stamp = 0x3D894425, .image_size = 0x89C000 },
	// Avernum 4 v1.0.1, built in 2006.
	.{ .game = .avernum_4, .time_stamp = 0x441583C1, .image_size = 0x11FE000 },
	// Avernum 5 v1.0.1, built in 2008.
	.{ .game = .avernum_5, .time_stamp = 0x47EBC19C, .image_size = 0x19BA000 },
	// Avernum 6 v1.0.1, built in 2010: Avernum 6.exe, which draws with OpenGL.
	.{ .game = .avernum_6, .time_stamp = 0x4BEC7050, .image_size = 0x1003000 },
	// Blades of Avernum v1.0.1, built in 2004.
	.{ .game = .blades, .time_stamp = 0x40D0F522, .image_size = 0x8AE000 },
};

/// The game whose executable this process runs, by the executable's link time
/// stamp and image size, so that a different build of a game counts as unknown.
pub fn identify() Game {
	const headers = image.headers();

	for (executables) |executable| {
		if (headers.file_header.time_date_stamp == executable.time_stamp and
			headers.optional_header.size_of_image == executable.image_size)
			return executable.game;
	}
	return .unknown;
}
