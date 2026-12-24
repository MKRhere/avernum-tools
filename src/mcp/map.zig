//! What the map command (cli.zig) prints: the rows of the map tool's result as
//! coloured blocks, a legend of what is on them, and the features as a table.
//!
//! A tile is 4 columns by 2 lines, about square in a terminal. Its left column
//! is its west edge, and the upper half of its first line its north edge, so
//! walls and doors stand between tiles as they do in the rows.

const std = @import("std");
const common = @import("common");
const json = common.json;

/// What a colour stands for: yellow is the party alone, red to pink hurts, cyan leads somewhere, gold holds items, and
/// pink and violet are to use or part of a puzzle. The ground is deep, so that all of them stand out from it.
pub const Meaning = enum {
	party,
	hostile,
	ally,
	creature,
	entrance,
	vehicle,
	trapdoor,
	slope,
	container,
	items,
	lever,
	sign,
	event,
	object,
	mirror,
	beam_device,
	beam,
	spell_field,
	barrier,
	web,
	damaging,
	open_door,
	closed_door,
	locked_door,
	water,
	road,
	impassable,
	ground,
	far_sight,

	/// Terrain is colour alone; everything else keeps its letter.
	fn isTerrain(meaning: Meaning) bool {
		return switch (meaning) {
			.water, .road, .impassable, .ground, .far_sight => true,
			else => false,
		};
	}

	fn colour(meaning: Meaning, outdoors: bool) u24 {
		return switch (meaning) {
			.party => 0xFFF200,
			.hostile => 0xFF3B3B,
			.ally => 0x5CFFB1,
			.creature => 0xFFFFFF,
			.entrance => 0x22E0FF,
			.vehicle => 0x9EFCF2,
			.trapdoor => 0x12A5D8,
			.slope => if (outdoors) 0x6CCB3C else 0x8B78F0,
			.container => 0xFFB300,
			.lever => 0xFF84D8,
			.sign => 0xFFC2E8,
			.event => 0xD298FF,
			.object => 0xFF9F7A,
			.mirror => 0xBFD4FF,
			.beam_device => 0xB45CFF,
			.beam => 0xFF5FA2,
			.spell_field => 0xFF2E93,
			.barrier => 0x8A2BFF,
			.web => 0xC9C4DC,
			.damaging => 0xFF6A00,
			.open_door => 0xB6FF3C,
			.closed_door => 0xFF9500,
			.locked_door => 0xE3002B,
			.water => 0x1F6BFF,
			.road => 0xF7DDA4,
			.impassable => if (outdoors) 0x064534 else 0x1D1450,
			.ground, .items => if (outdoors) 0x0E8A4F else 0x41309B,
			.far_sight => 0x66608F,
		};
	}

	/// The colour of its letter.
	fn ink(meaning: Meaning) u24 {
		return switch (meaning) {
			.items => 0xFFD23F,
			.barrier, .locked_door => 0xFFFFFF,
			else => 0x000000,
		};
	}
};

const wall_colour: u24 = 0xFFF1D6;
const label_colour: u24 = 0x808080;

/// A symbol of the map tool's rows.
pub const Symbol = struct {
	/// The character, or several that the legend lists together, showing the first.
	symbols: []const u8,
	/// Its name in the legend.
	name: []const u8,
	meaning: Meaning,

	fn has(symbol: *const Symbol, point: u21) bool {
		var rest = symbol.symbols;

		while (rest.len > 0) {
			const character = common.text.decode(rest);
			if (character.point == point)
				return true;
			rest = rest[character.length..];
		}
		return false;
	}

	fn first(symbol: *const Symbol) []const u8 {
		return symbol.symbols[0..common.text.decode(symbol.symbols).length];
	}
};

/// A game's map tool, as the map command reads its result.
pub const Style = struct {
	/// The member of the result that holds the rows.
	rows: []const u8,
	/// The symbols of tiles, in the legend's order.
	tiles: []const Symbol,
	/// The symbols of doors between tiles.
	doors: []const Symbol = &.{},
	/// What | and - between tiles are.
	wall: []const u8,

	/// Draws the map tool's result into out, or returns false if it has no map. width is the terminal's, which keeps
	/// the map to the columns around the party that fit, since a line that wraps would break it up; null for no limit.
	pub fn draw(style: *const Style, out: *json.Buffer, reply: *const json.Json, width: ?usize) bool {
		const rows = reply.get(0, style.rows);
		var grid: Grid = undefined;

		if (rows < 0)
			return false;
		grid.read(reply, rows);
		var view = View.explored(&grid) orelse return false;
		// One column stays free, where a terminal keeps the cursor after a full line.
		const limit: usize = if (width) |characters| characters -| (label_width + 1) else std.math.maxInt(usize);
		const party_x = reply.int(reply.element(reply.get(0, "position"), 0), 0);
		const party_column: usize = @intCast(std.math.clamp(party_x - @as(c_int, @intCast(grid.x[0])), 0, max_tiles));

		view.narrow(party_column, @max(limit / tile_width, 1));
		// The map tool lists the items on the ground everywhere but outdoors.
		var drawing: Drawing = .{ .pen = .{ .out = out }, .style = style, .outdoors = reply.get(0, "items") < 0 };
		drawing.drawMap(&grid, view);
		drawing.drawLegend(@min(@max((view.right + 1 - view.left) * tile_width, 72), limit));
		drawing.drawFeatures(reply, reply.get(0, "features"));
		return true;
	}
};

fn find(symbols: []const Symbol, point: u21) ?usize {
	for (symbols, 0..) |*symbol, index| {
		if (symbol.has(point))
			return index;
	}
	return null;
}

/// The most tiles across and down, at the map tool's greatest radius.
const max_tiles = 41;
/// The columns of the labels with y.
const label_width = blank_label.len;
const blank_label = "     ";
const tile_width = 4;
const unexplored = ',';

const Tile = struct {
	symbol: u21 = unexplored,
	/// What the rows draw on its west and north edges and at the corner between them.
	west: u21 = ' ',
	north: u21 = ' ',
	corner: u21 = ' ',
};

const Grid = struct {
	tiles: [max_tiles][max_tiles]Tile,
	x: [max_tiles]u32,
	y: [max_tiles]u32,
	columns: usize,
	rows: usize,

	/// Reads the rows: ruler lines with the digits of x, the last of them labelled x, then each row of tiles with a line of edges between two rows.
	fn read(grid: *Grid, reply: *const json.Json, rows: c_int) void {
		var buffer: [512]u8 = undefined;
		var in_ruler = true;
		var line_number: usize = 0;
		var index: c_int = 0;

		// Filled here, since a default for the field would put the whole grid in the exe.
		for (&grid.tiles) |*row|
			for (row) |*tile| {
				tile.* = .{};
			};
		@memset(&grid.x, 0);
		@memset(&grid.y, 0);
		grid.columns = 0;
		grid.rows = 0;
		while (reply.element(rows, index) >= 0) : (index += 1) {
			const line = buffer[0..@intCast(@max(reply.string(reply.element(rows, index), &buffer), 0))];

			if (in_ruler) {
				grid.readRuler(line);
				in_ruler = !std.mem.startsWith(u8, line, "    x");
				continue;
			}
			defer line_number += 1;
			const is_edges = line_number % 2 == 1;
			const row = (line_number + 1) / 2;
			if (row >= max_tiles)
				return;
			if (!is_edges) {
				grid.y[row] = std.fmt.parseInt(u32, std.mem.trim(u8, line[0..@min(4, line.len)], " "), 10) catch 0;
				grid.rows = row + 1;
			}
			grid.readLine(row, is_edges, line[@min(label_width, line.len)..]);
		}
	}

	fn readRuler(grid: *Grid, line: []const u8) void {
		grid.columns = @min((line.len -| label_width) / 2, max_tiles);
		for (0..grid.columns) |column|
			grid.x[column] = grid.x[column] * 10 + (line[label_width + 2 * column + 1] -| '0');
	}

	fn readLine(grid: *Grid, row: usize, is_edges: bool, line: []const u8) void {
		var rest = line;
		var place: usize = 0;

		while (rest.len > 0 and place / 2 < grid.columns) : (place += 1) {
			const character = common.text.decode(rest);
			const tile = &grid.tiles[row][place / 2];
			const field = if (is_edges)
				(if (place % 2 == 0) &tile.corner else &tile.north)
			else
				(if (place % 2 == 0) &tile.west else &tile.symbol);

			field.* = character.point;
			rest = rest[character.length..];
		}
	}
};

/// The part of the grid to draw, both ends included.
const View = struct {
	left: usize,
	right: usize,
	top: usize,
	bottom: usize,

	/// The rows and columns from the first with an explored tile to the last.
	fn explored(grid: *const Grid) ?View {
		var view: ?View = null;

		for (0..grid.rows) |row| {
			for (0..grid.columns) |column| {
				if (grid.tiles[row][column].symbol == unexplored)
					continue;
				const seen = view orelse View{ .left = column, .right = column, .top = row, .bottom = row };
				view = .{ .left = @min(seen.left, column), .right = @max(seen.right, column), .top = seen.top, .bottom = row };
			}
		}
		return view;
	}

	/// Leaves the columns around one, as many as fit.
	fn narrow(view: *View, around: usize, fit: usize) void {
		if (view.right - view.left < fit)
			return;
		view.left = std.math.clamp(around -| fit / 2, view.left, view.right + 1 - fit);
		view.right = view.left + fit - 1;
	}
};

/// Appends text in colours, with an escape sequence only where one changes; null is the terminal's own colour.
const Pen = struct {
	out: *json.Buffer,
	back: ?u24 = null,
	ink: ?u24 = null,
	bold: bool = false,

	fn sequence(pen: *Pen, layer: u8, colour: ?u24) void {
		var buffer: [32]u8 = undefined;
		const rgb = colour orelse {
			pen.out.append(std.fmt.bufPrint(&buffer, "\x1b[{d}9m", .{layer}) catch unreachable);
			return;
		};

		pen.out.append(std.fmt.bufPrint(&buffer, "\x1b[{d}8;2;{d};{d};{d}m", .{ layer, rgb >> 16, rgb >> 8 & 0xFF, rgb & 0xFF }) catch unreachable);
	}

	fn setBack(pen: *Pen, colour: ?u24) void {
		if (pen.back == colour)
			return;
		pen.back = colour;
		pen.sequence(4, colour);
	}

	fn setInk(pen: *Pen, colour: ?u24) void {
		if (pen.ink == colour)
			return;
		pen.ink = colour;
		pen.sequence(3, colour);
	}

	fn setBold(pen: *Pen, bold: bool) void {
		if (pen.bold == bold)
			return;
		pen.bold = bold;
		pen.out.append(if (bold) "\x1b[1m" else "\x1b[22m");
	}

	fn text(pen: *Pen, ink: ?u24, bytes: []const u8) void {
		pen.setBack(null);
		pen.setInk(ink);
		pen.out.append(bytes);
	}

	fn heading(pen: *Pen, bytes: []const u8) void {
		pen.newline();
		pen.setBold(true);
		pen.text(null, "  ");
		pen.text(null, bytes);
		pen.setBold(false);
		pen.newline();
	}

	fn spaces(pen: *Pen, count: usize) void {
		for (0..count) |_|
			pen.out.append(" ");
	}

	fn newline(pen: *Pen) void {
		pen.setBack(null);
		pen.setInk(null);
		pen.out.append("\n");
	}

	/// One character with a colour in its upper half and one in its lower.
	fn halves(pen: *Pen, above: ?u24, below: ?u24) void {
		if (above == null and below != null) {
			pen.setBack(null);
			pen.setInk(below);
			pen.out.append("▄");
			return;
		}
		pen.setBack(below);
		if (above == below) {
			pen.out.append(" ");
			return;
		}
		pen.setInk(above);
		pen.out.append("▀");
	}

	fn letter(pen: *Pen, back: u24, ink: u24, symbol: []const u8) void {
		pen.setBack(back);
		pen.setInk(ink);
		pen.setBold(true);
		pen.out.append(symbol);
		pen.setBold(false);
	}

	/// A symbol's block in the legend and the features.
	fn swatch(pen: *Pen, symbol: *const Symbol, outdoors: bool) void {
		const back = symbol.meaning.colour(outdoors);

		pen.text(null, " ");
		pen.setBack(back);
		pen.out.append(" ");
		if (symbol.meaning.isTerrain())
			pen.out.append(" ")
		else
			pen.letter(back, symbol.meaning.ink(), symbol.first());
		pen.out.append(" ");
		pen.text(null, " ");
	}
};

/// Terrain alternates between its colour and a darker one, so that its tiles can be counted.
fn shade(colour: u24, x: u32, y: u32) u24 {
	if ((x + y) % 2 == 1)
		return colour;
	var darker: u24 = 0;
	for ([_]u5{ 16, 8, 0 }) |shift|
		darker |= @intCast(((@as(u32, colour) >> shift & 0xFF) * 93 + 50) / 100 << shift);
	return darker;
}

/// More than any game's symbols of tiles or of doors.
const max_symbols = 48;

const Drawing = struct {
	pen: Pen,
	style: *const Style,
	outdoors: bool,
	/// What the map shows, which the legend lists.
	tiles_shown: [max_symbols]bool = @splat(false),
	doors_shown: [max_symbols]bool = @splat(false),
	wall_shown: bool = false,
	ledge_shown: bool = false,

	fn tileColour(drawing: *Drawing, tile: Tile, x: u32, y: u32) ?u24 {
		if (tile.symbol == unexplored)
			return null;
		const index = find(drawing.style.tiles, tile.symbol) orelse return Meaning.ground.colour(drawing.outdoors);
		const meaning = drawing.style.tiles[index].meaning;
		const colour = meaning.colour(drawing.outdoors);

		drawing.tiles_shown[index] = true;
		return if (meaning.isTerrain() or meaning == .slope or meaning == .items) shade(colour, x, y) else colour;
	}

	/// The colour of an edge or a corner: the tile's own where the rows draw nothing.
	fn edgeColour(drawing: *Drawing, symbol: u21, tile: ?u24) ?u24 {
		switch (symbol) {
			' ' => return tile,
			':', '=' => {
				drawing.ledge_shown = true;
				return Meaning.impassable.colour(drawing.outdoors);
			},
			// A wall, or the wall that a door is in.
			else => {
				drawing.wall_shown = true;
				return wall_colour;
			},
		}
	}

	fn door(drawing: *Drawing, symbol: u21) ?*const Symbol {
		const index = find(drawing.style.doors, symbol) orelse return null;

		drawing.doors_shown[index] = true;
		return &drawing.style.doors[index];
	}

	fn doorLetter(drawing: *Drawing, symbol: *const Symbol) void {
		drawing.pen.letter(symbol.meaning.colour(drawing.outdoors), symbol.meaning.ink(), symbol.first());
	}

	fn drawMap(drawing: *Drawing, grid: *const Grid, view: View) void {
		const pen = &drawing.pen;
		var buffer: [32]u8 = undefined;

		pen.text(label_colour, blank_label);
		for (view.left..view.right + 1) |column|
			pen.text(label_colour, std.fmt.bufPrint(&buffer, "{d:3} ", .{grid.x[column]}) catch unreachable);
		pen.newline();
		for (view.top..view.bottom + 1) |row| {
			pen.text(label_colour, blank_label);
			for (view.left..view.right + 1) |column|
				drawing.drawUpper(grid.tiles[row][column], grid.x[column], grid.y[row]);
			pen.newline();
			pen.text(label_colour, std.fmt.bufPrint(&buffer, "{d:4} ", .{grid.y[row]}) catch unreachable);
			for (view.left..view.right + 1) |column|
				drawing.drawLower(grid.tiles[row][column], grid.x[column], grid.y[row]);
			pen.newline();
		}
	}

	/// A tile's first line: its north edge above and the tile below, after its corner and west edge.
	fn drawUpper(drawing: *Drawing, tile: Tile, x: u32, y: u32) void {
		const colour = drawing.tileColour(tile, x, y);

		drawing.pen.halves(drawing.edgeColour(tile.corner, colour), drawing.edgeColour(tile.west, colour));
		const north = drawing.edgeColour(tile.north, colour);
		drawing.pen.halves(north, colour);
		if (drawing.door(tile.north)) |symbol|
			drawing.doorLetter(symbol)
		else
			drawing.pen.halves(north, colour);
		drawing.pen.halves(north, colour);
	}

	/// A tile's second line, with its letter, after its west edge.
	fn drawLower(drawing: *Drawing, tile: Tile, x: u32, y: u32) void {
		const colour = drawing.tileColour(tile, x, y);

		if (drawing.door(tile.west)) |symbol| {
			drawing.doorLetter(symbol);
		} else {
			const west = drawing.edgeColour(tile.west, colour);
			drawing.pen.halves(west, west);
		}
		drawing.pen.halves(colour, colour);
		drawing.drawSymbol(tile.symbol, colour);
		drawing.pen.halves(colour, colour);
	}

	fn drawSymbol(drawing: *Drawing, point: u21, colour: ?u24) void {
		var bytes: [4]u8 = undefined;
		const back = colour orelse return drawing.pen.halves(null, null);
		// A symbol without a meaning here still shows its letter.
		const ink = if (find(drawing.style.tiles, point)) |index| ink: {
			const meaning = drawing.style.tiles[index].meaning;
			if (meaning.isTerrain())
				return drawing.pen.halves(colour, colour);
			break :ink meaning.ink();
		} else 0xFFFFFF;

		drawing.pen.letter(back, ink, bytes[0..common.text.encode(point, &bytes)]);
	}

	const Entry = union(enum) { symbol: *const Symbol, wall, ledge };

	/// The legend in columns, filled from the top down, in a width of so many characters.
	fn drawLegend(drawing: *Drawing, width: usize) void {
		const name_width = 19;
		const entry_width = label_width + name_width;
		var entries: [2 * max_symbols + 2]Entry = undefined;
		var count: usize = 0;

		for ([_][]const Symbol{ drawing.style.tiles, drawing.style.doors }, [_][]const bool{ &drawing.tiles_shown, &drawing.doors_shown }) |symbols, shown| {
			for (symbols, shown[0..symbols.len]) |*symbol, is_shown| {
				if (!is_shown)
					continue;
				entries[count] = .{ .symbol = symbol };
				count += 1;
			}
		}
		if (drawing.wall_shown) {
			entries[count] = .wall;
			count += 1;
		}
		if (drawing.ledge_shown) {
			entries[count] = .ledge;
			count += 1;
		}
		if (count == 0)
			return;
		const across = @max(1, width / entry_width);
		const down = std.math.divCeil(usize, count, across) catch unreachable;
		drawing.pen.heading("Legend");
		for (0..down) |line| {
			var index = line;

			drawing.pen.text(null, " ");
			while (index < count) : (index += down) {
				const name = drawing.drawEntry(entries[index]);

				drawing.pen.text(null, name);
				if (index + down < count)
					drawing.pen.spaces(@max(name_width -| name.len, 1));
			}
			drawing.pen.newline();
		}
	}

	/// Draws an entry's block and returns its name.
	fn drawEntry(drawing: *Drawing, entry: Entry) []const u8 {
		const pen = &drawing.pen;

		switch (entry) {
			.symbol => |symbol| {
				pen.swatch(symbol, drawing.outdoors);
				return symbol.name;
			},
			.wall, .ledge => {
				pen.text(null, " ");
				pen.setBack(if (entry == .ledge) Meaning.ground.colour(drawing.outdoors) else null);
				pen.setInk(if (entry == .ledge) Meaning.impassable.colour(drawing.outdoors) else wall_colour);
				pen.out.append("━━━");
				pen.text(null, " ");
				return if (entry == .ledge) "ledge" else drawing.style.wall;
			},
		}
	}

	fn drawFeatures(drawing: *Drawing, reply: *const json.Json, features: c_int) void {
		var name_width: usize = 0;
		var name_buffer: [256]u8 = undefined;
		var index: c_int = 0;

		while (reply.element(features, index) >= 0) : (index += 1)
			name_width = @max(name_width, featureName(reply, reply.element(features, index), &name_buffer).len);
		if (index == 0)
			return;
		drawing.pen.heading("Features");
		index = 0;
		while (reply.element(features, index) >= 0) : (index += 1) {
			const feature = reply.element(features, index);
			const pen = &drawing.pen;
			var buffer: [64]u8 = undefined;
			const position = positionText(reply, reply.get(feature, "position"), &buffer);
			const name = featureName(reply, feature, &name_buffer);

			pen.text(null, " ");
			drawing.drawFeatureSymbol(reply, reply.get(feature, "symbol"));
			pen.text(null, position);
			pen.spaces(@max(9 -| position.len, 1));
			pen.text(null, name);
			pen.spaces(name_width + 2 - name.len);
			drawing.drawDetails(reply, feature);
			pen.newline();
		}
	}

	fn drawFeatureSymbol(drawing: *Drawing, reply: *const json.Json, member: c_int) void {
		var buffer: [8]u8 = undefined;
		const length = reply.string(member, &buffer);

		if (length > 0) {
			const point = common.text.decode(buffer[0..@intCast(length)]).point;

			for ([_][]const Symbol{ drawing.style.tiles, drawing.style.doors }) |symbols| {
				if (find(symbols, point)) |index|
					return drawing.pen.swatch(&symbols[index], drawing.outdoors);
			}
		}
		drawing.pen.text(null, blank_label);
	}

	/// What a feature's other members say, after its position and name.
	fn drawDetails(drawing: *Drawing, reply: *const json.Json, feature: c_int) void {
		var details: Details = .{ .pen = &drawing.pen };
		var name: [256]u8 = undefined;
		var buffer: [256]u8 = undefined;
		var corner: [64]u8 = undefined;
		const town = reply.get(feature, "town_name");
		const id = reply.get(feature, "id");
		const kind = reply.get(feature, "kind");
		const side = reply.get(feature, "side");
		const area = reply.get(feature, "area");

		if (id >= 0)
			details.add(&.{ "id ", reply.raw(id) });
		if (town >= 0)
			details.add(&.{memberText(reply, feature, "name", &buffer)});
		if (kind >= 0 and !std.ascii.eqlIgnoreCase(reply.raw(kind), featureName(reply, feature, &name)))
			details.add(&.{reply.raw(kind)});
		if (side >= 0)
			details.add(&.{ reply.raw(side), " side" });
		if (area >= 0)
			details.add(&.{ positionText(reply, reply.element(area, 0), &buffer), " to ", positionText(reply, reply.element(area, 1), &corner) });
		if (reply.boolean(reply.get(feature, "not_yours"), 0) != 0)
			details.add(&.{"not yours"});
		if (reply.boolean(reply.get(feature, "far_sight"), 0) != 0)
			details.add(&.{"Far Sight"});
	}
};

const Details = struct {
	pen: *Pen,
	count: usize = 0,

	fn add(details: *Details, parts: []const []const u8) void {
		if (details.count > 0)
			details.pen.text(label_colour, " · ");
		details.count += 1;
		for (parts) |part|
			details.pen.text(label_colour, part);
	}
};

fn memberText(reply: *const json.Json, object: c_int, name: []const u8, buffer: []u8) []const u8 {
	return buffer[0..@intCast(@max(reply.string(reply.get(object, name), buffer), 0))];
}

/// The feature's name, or the town's for a town entrance.
fn featureName(reply: *const json.Json, feature: c_int, buffer: []u8) []const u8 {
	return memberText(reply, feature, if (reply.get(feature, "town_name") >= 0) "town_name" else "name", buffer);
}

fn positionText(reply: *const json.Json, position: c_int, buffer: []u8) []const u8 {
	return std.fmt.bufPrint(buffer, "{d},{d}", .{ reply.int(reply.element(position, 0), 0), reply.int(reply.element(position, 1), 0) }) catch "";
}
