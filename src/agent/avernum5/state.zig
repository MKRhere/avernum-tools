//! Avernum 5's state as JSON: the mode, what the game is asking, the party and
//! the creatures around it.

const json = @import("common").json;
const game = @import("game.zig");

/// How far from the party the state lists creatures, in tiles in any direction;
/// about as far as the game's view shows.
const creature_range = 12;

fn writeMode(out: *json.Writer) void {
	const mode = game.mode.*;

	out.key("mode");
	switch (mode) {
		game.mode_title => out.string("title"),
		game.mode_world => out.string("world"),
		game.mode_combat => out.string("combat"),
		else => out.int(mode),
	}
	if (game.screen.* != 0) {
		out.key("screen");
		out.int(game.screen.*);
	}
	if (game.screen.* == game.screen_dialog)
		writeDialog(out);
}

/// A script's message and its options, which the number keys choose from 1.
fn writeDialog(out: *json.Writer) void {
	out.key("dialog");
	out.objectBegin();
	out.key("text");
	out.arrayBegin();
	for (0..game.dialog_lines) |index| {
		const text = game.dialogText(index);
		if (text.len != 0)
			out.string(text);
	}
	out.arrayEnd();
	out.key("options");
	out.arrayBegin();
	for (0..game.dialog_lines) |index| {
		const text = game.dialogOption(index);
		if (text.len != 0)
			out.string(text);
	}
	out.arrayEnd();
	out.objectEnd();
}

fn writePosition(out: *json.Writer, creature: game.Creature) void {
	out.key("position");
	out.arrayBegin();
	out.int(creature.x());
	out.int(creature.y());
	out.arrayEnd();
}

fn writeHealth(out: *json.Writer, creature: game.Creature) void {
	out.key("hp");
	out.int(creature.health());
	out.key("hp_max");
	out.int(creature.healthMax());
}

fn distance(a: game.Creature, b: game.Creature) u32 {
	return @max(@abs(a.x() - b.x()), @abs(a.y() - b.y()));
}

/// What every action returns besides its own results: the mode, what the game
/// is asking, and where the party member who moves stands.
pub fn writeBrief(out: *json.Writer) void {
	writeMode(out);
	if (game.mode.* != game.mode_title) {
		if (game.mover()) |index|
			writePosition(out, game.creature(index));
	}
}

pub fn write(out: *json.Writer) void {
	writeMode(out);
	if (game.mode.* == game.mode_title)
		return;
	if (game.mover()) |index| {
		const member = game.creature(index);
		out.key("area");
		out.string(game.area(member.x(), member.y()));
	}
	out.key("coins");
	out.int(game.coins.*);
	if (game.mode.* == game.mode_combat) {
		out.key("acting");
		out.int(game.acting.*);
	}

	out.key("party");
	out.arrayBegin();
	for (0..game.party_slots) |index| {
		const member = game.creature(index);
		if (!member.exists())
			continue;
		out.objectBegin();
		out.key("slot");
		out.int(@intCast(index));
		out.key("name");
		out.string(member.name());
		if (!game.inParty(index)) {
			out.key("dead");
			out.boolean(true);
		}
		writePosition(out, member);
		writeHealth(out, member);
		out.key("energy");
		out.int(member.energy());
		out.key("energy_max");
		out.int(member.energyMax());
		out.objectEnd();
	}
	out.arrayEnd();

	const centre = game.creature(game.mover() orelse return);
	out.key("creatures");
	out.arrayBegin();
	for (game.party_slots..game.creature_count) |index| {
		const creature = game.creature(index);
		if (!creature.exists() or !creature.onLevel() or distance(creature, centre) > creature_range)
			continue;
		out.objectBegin();
		out.key("id");
		out.int(@intCast(index));
		out.key("name");
		out.string(creature.name());
		out.key("attitude");
		out.string(@tagName(creature.attitude()));
		writePosition(out, creature);
		out.key("distance");
		out.int(distance(creature, centre));
		writeHealth(out, creature);
		out.objectEnd();
	}
	out.arrayEnd();
}
