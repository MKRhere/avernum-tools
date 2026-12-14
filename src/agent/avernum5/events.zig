//! What happens in Avernum 5 while a person plays, for the events request that
//! the MCP server's watch tool reads (core.zig).
//!
//! record runs before each frame, from the backend's hook, when the game's
//! state is consistent. It compares the state with what it saw before the last
//! frame and records what changed: new message log lines, which tell each
//! attack, spell and find, the mode, the area, the script's message or
//! conversation on the screen that the two share, a party member dying, and the
//! quests. While nothing changes, as while the game sits idle, nothing is
//! recorded.

const std = @import("std");
const common = @import("common");
const json = common.json;
const windows = common.windows;
const core = @import("root");
const game = @import("game.zig");
const quests = @import("quests.zig");
const state = @import("state.zig");

/// How often the snapshot is written again while nothing else is recorded, in milliseconds.
const snapshot_interval = 1000;

var started = false;
var last_log: usize = 0;
var last_mode: i16 = game.mode_title;
var last_area: game.Text = undefined;
var last_area_length: usize = 0;
var last_exists: [game.party_slots]bool = @splat(false);
var last_alive: [game.party_slots]bool = @splat(false);
var last_quests: [quests.quest_count]u8 = @splat(0);
/// The message or conversation on screen as JSON, compared whole, since its text changes in place.
var last_dialog: json.Buffer = .{};
var current: json.Buffer = .{};
var last_snapshot: u32 = 0;

/// What the snapshot shows that changes without an event, such as a step: the
/// mode, the screen, the position and in combat the party member who moves.
/// The snapshot is written again when one changes, so watch's now doesn't lag
/// behind an action that has finished.
const Moment = struct {
	mode: i16 = 0,
	screen: i16 = 0,
	x: i32 = -1,
	y: i32 = -1,
	mover: ?usize = null,
};

var last_moment: Moment = .{};

fn modeName(mode: i16) ?[]const u8 {
	return switch (mode) {
		game.mode_title => "title",
		game.mode_world => "world",
		game.mode_combat => "combat",
		else => null,
	};
}

/// The party member whose place the events go by: the one who moves, or on a
/// creature's turn in combat, when no party member moves, the leader.
fn centre() ?game.Creature {
	const index = game.mover() orelse game.leader() orelse return null;
	return game.creature(index);
}

fn writeMode(out: *json.Writer, mode: i16) void {
	out.key("mode");
	if (modeName(mode)) |name|
		out.string(name)
	else
		out.int(mode);
}

/// The names of the hostile creatures that the party can see, which say how a fight goes.
fn writeEnemyNames(out: *json.Writer) void {
	var buffer: game.Text = undefined;
	const party = centre() orelse return;

	out.key("enemies");
	out.arrayBegin();
	for (game.party_slots..game.creature_count) |index| {
		const creature = game.creature(index);
		const away = @max(@abs(creature.x() - party.x()), @abs(creature.y() - party.y()));

		if (creature.exists() and creature.onLevel() and creature.health() >= 0 and creature.attitude() == .hostile and
			away <= state.creature_range and creature.visible())
			out.string(creature.name(&buffer));
	}
	out.arrayEnd();
}

/// The log index that the game writes next, or the last one seen if the game's is out of range.
fn logNext() usize {
	const next = game.log_next.*;
	return if (next >= 0 and next < game.log_lines) @intCast(next) else last_log;
}

/// Adds a line to the log event, which starts with the first line.
fn writeLine(writer: ?*json.Writer, text: []const u8) *json.Writer {
	const out = writer orelse started: {
		const event = core.event_begin("log");
		event.key("lines");
		event.arrayBegin();
		break :started event;
	};
	out.string(text);
	return out;
}

fn recordLog() bool {
	const next = logNext();
	var line: game.Text = undefined;
	// The game breaks a long message into lines, each after the first starting with two spaces; they come joined.
	var message: json.Buffer = .{};
	defer message.free();
	var writer: ?*json.Writer = null;
	var index = last_log;

	while (index != next) : (index = (index + 1) % game.log_lines) {
		const text = game.logLine(index, &line);
		if (text.len == 0)
			continue;
		if (std.mem.startsWith(u8, text, "  ") and message.length > 0) {
			message.append(" ");
			message.append(std.mem.trimStart(u8, text, " "));
			continue;
		}
		if (message.length > 0)
			writer = writeLine(writer, message.items());
		message.clear();
		message.append(std.mem.trimStart(u8, text, " "));
	}
	if (message.length > 0)
		writer = writeLine(writer, message.items());
	last_log = next;
	const out = writer orelse return false;
	out.arrayEnd();
	core.event_end();
	return true;
}

fn recordModeAndArea(mode: i16) bool {
	var recorded = false;
	var area: game.Text = undefined;
	var text: []const u8 = "";

	if (mode != game.mode_title) {
		if (centre()) |party|
			text = game.area(party.x(), party.y(), &area);
	}
	if (started and mode != last_mode) {
		const out = core.event_begin("mode");
		writeMode(out, mode);
		if (mode == game.mode_combat)
			writeEnemyNames(out);
		core.event_end();
		recorded = true;
	}
	if (started and text.len > 0 and !std.mem.eql(u8, text, last_area[0..last_area_length])) {
		const out = core.event_begin("area");
		out.key("area");
		out.string(text);
		core.event_end();
		recorded = true;
	}
	// An area that can't be read, as on the title screen, keeps the last one, so that it isn't news when it comes back.
	if (text.len > 0) {
		@memcpy(last_area[0..text.len], text);
		last_area_length = text.len;
	}
	return recorded;
}

/// A party member dying or coming back to life. Members who join or leave, as when a game loads, aren't news.
fn recordParty(news: bool) bool {
	var recorded = false;
	var buffer: game.Text = undefined;

	for (0..game.party_slots) |index| {
		const exists = game.creature(index).exists();
		const alive = game.inParty(index);

		if (news and exists and last_exists[index] and alive != last_alive[index]) {
			const out = core.event_begin("party");
			out.key("name");
			out.string(game.creature(index).name(&buffer));
			out.key("status");
			out.string(if (alive) "alive" else "dead");
			core.event_end();
			recorded = true;
		}
		last_exists[index] = exists;
		last_alive[index] = alive;
	}
	return recorded;
}

fn recordQuests(news: bool) bool {
	var changed = false;

	for (0..quests.quest_count) |quest| {
		const quest_state = quests.states[quest];
		if (quest_state != last_quests[quest])
			changed = true;
		last_quests[quest] = quest_state;
	}
	if (!news or !changed)
		return false;
	quests.writeNames(core.event_begin("quests"));
	core.event_end();
	return true;
}

/// The script's message or conversation on screen, when it appears or its text changes.
fn recordDialog() bool {
	var out = json.Writer.init(&current);

	current.clear();
	if (game.screen.* == game.screen_dialog) {
		out.objectBegin();
		state.writeDialog(&out);
		out.objectEnd();
	}
	const changed = !std.mem.eql(u8, current.items(), last_dialog.items());
	last_dialog.clear();
	last_dialog.append(current.items());
	if (!changed or !started or current.length == 0)
		return false;
	state.writeDialog(core.event_begin("dialog"));
	core.event_end();
	return true;
}

/// Whether the moment changed since the last call.
fn momentChanged(mode: i16) bool {
	var moment: Moment = .{ .mode = mode, .screen = game.screen.* };

	if (mode != game.mode_title) {
		if (centre()) |party| {
			moment.x = party.x();
			moment.y = party.y();
		}
		if (mode == game.mode_combat)
			moment.mover = game.mover();
	}
	const changed = !std.meta.eql(moment, last_moment);
	last_moment = moment;
	return changed;
}

/// The party's state that the events request returns with the events.
fn writeSnapshot(mode: i16) void {
	const out = core.snapshot_begin();
	var buffer: game.Text = undefined;
	var line: [256]u8 = undefined;

	writeMode(out, mode);
	if (game.screen.* != 0) {
		out.key("screen");
		out.int(game.screen.*);
	}
	if (mode != game.mode_title) {
		if (last_area_length > 0) {
			out.key("area");
			out.string(last_area[0..last_area_length]);
		}
		if (centre()) |party| {
			out.key("position");
			out.arrayBegin();
			out.int(party.x());
			out.int(party.y());
			out.arrayEnd();
		}
		// The party member whose turn it is, by name; on a creature's turn, none.
		if (mode == game.mode_combat) {
			if (game.mover()) |index| {
				out.key("acting");
				out.string(game.creature(index).name(&buffer));
			}
		}
		out.key("party");
		out.arrayBegin();
		for (0..game.party_slots) |index| {
			const member = game.creature(index);
			if (!member.exists())
				continue;
			out.string(std.fmt.bufPrint(&line, "{s} {d}/{d} HP {d}/{d} energy{s}", .{
				member.name(&buffer), member.health(),    member.healthMax(),
				member.energy(),      member.energyMax(), if (game.inParty(index)) "" else " dead",
			}) catch "");
		}
		out.arrayEnd();
		if (mode == game.mode_combat)
			writeEnemyNames(out);
	}
	core.snapshot_end();
	last_snapshot = windows.GetTickCount();
}

/// Records what changed since the last frame; called from the backend's hook before each frame.
pub fn record() void {
	const mode = game.mode.*;
	// Loading a game from the title screen brings in its party and quests, which aren't news.
	const news = started and mode != game.mode_title and last_mode != game.mode_title;
	var recorded = false;

	if (!started)
		last_log = logNext();
	if (recordLog())
		recorded = true;
	if (recordModeAndArea(mode))
		recorded = true;
	if (recordParty(news))
		recorded = true;
	if (recordQuests(news))
		recorded = true;
	if (recordDialog())
		recorded = true;
	last_mode = mode;
	const moved = momentChanged(mode);
	if (!started or recorded or moved or windows.GetTickCount() -% last_snapshot >= snapshot_interval)
		writeSnapshot(mode);
	started = true;
}
