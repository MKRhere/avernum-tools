//! The watch tool, through which a model follows a person playing. A call
//! waits until something happens in the game and then returns what happened
//! since the last result, so a model that calls it again after each result
//! sees the whole game, in any MCP client.
//!
//! The agent records events inside the game (the events request in
//! common/protocol.zig), and main.zig calls poll every poll_interval
//! milliseconds while a call waits, between the other requests, which it keeps
//! answering. The events wait here until the rules in due say the result goes
//! out: soon after an event worth telling at once, such as combat starting or a
//! conversation's text, after a pause in the log lines of a fight, now and then
//! while the party walks about, and never while the game sits idle.

const std = @import("std");
const common = @import("common");
const json = common.json;
const windows = common.windows;
const agent = @import("agent.zig");
const root = @import("root");
const Game = @import("game.zig").Game;

/// The tool's description, with the game's kinds of events and what its now holds.
pub fn description(comptime kinds: []const u8, comptime state: []const u8) []const u8 {
	return @import("game.zig").text(
		\\Follows a person playing the game: waits until something happens and returns what happened since the last result, as text with a line for each event, in order. The events are:
		\\{[kinds]s}
		\\A log line comes as the game wrote it, a dialog as "dialog:" and its text, a button picked in a dialog as "You pick" and its name, shops, trades and what happened to items as sentences, such as "Garrick buys Bread for 7 gold.", and any other event as its kind and what it holds, such as "area: Lair of Athron".
		\\A conversation comes as a script: "Talking to" the name and, where the game has it, "at" where they stand when it starts, each text as the name and what was said, each option picked as "You:" and the option, and "Conversation ended" at its end. A shop opened from a conversation comes in between, and then "Talking to" the name "again" when the conversation comes back.
		\\A reply or dialog text that a result gave in full in the last 15 minutes comes again as its start and "… (again)", except an item's information, which comes in full.
		\\Where the game gives the party's tile with its events, an event away from the last tile a result gave comes after "At" and the tile where it happened, as "At [25,36]:", unless its own first line gives a tile, as Look's does; the events of a fight keep the tile where it began.
		\\The last line, "now:", is the party's state as the result goes out: {[state]s}
		\\The first result gives all of it; after that, now has only what changed since the last result's now: not the turn, which each step changes, or the area, which area events tell, and of the party only the members whose line changed. Something that went away comes as none, and the screen as normal. In combat, results after the first have no now line: the log lines tell the fight.
		\\While the party walks about with nothing else happening, a result with only the now line says where the party is, every few minutes at most.
		\\Nothing is returned while the game sits idle: when wait seconds pass with nothing to report, the result is "nothing happened".
		\\The first call returns at once with now.
		\\To keep watching, call watch again straight after each result, with any comment in the same message as that call, since ending the turn stops the watching.
		\\Other tools answer while a watch call waits.
	, .{ .kinds = kinds, .state = state });
}

/// The events that the tool reports in every game, for description, one to a line.
pub const log_event =
	\\log (the game's message log lines: each attack, hit, spell, find and message; a fight comes over several results, each with the lines since the one before),
;
pub const common_events =
	\\mode (combat starting or ending, with the enemies' names),
	\\area (the party entering an area),
;
pub const last_events =
	\\quests (the current quests, when they change)
	\\and game (the game closing or starting).
;

pub const schema = "{\"type\":\"object\",\"properties\":{\"wait\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":3600," ++
	"\"description\":\"The most seconds to wait for something to happen. Default 50, or the server's " ++
	"AVERNUM_WATCH_WAIT environment variable. A client that allows long tool calls can wait longer.\"}," ++
	"\"skip_pending\":{\"type\":\"boolean\",\"description\":\"Leaves out what happened before this call. " ++
	"Pass true when this session has played through the other tools since its last watch result: " ++
	"their results already told what happened.\"}}}";

pub const poll_interval = 250;
/// How long the game stays quiet after an event worth telling at once before
/// the result goes out, so that what follows straight after comes with it.
const settle_time = 500;
/// How long the game stays quiet after log lines alone, such as a fight's attacks, before the result goes out.
const quiet_time = 2000;
/// The longest that events wait while more keep coming.
const longest_batch = 30_000;
/// How long the party walks about with nothing else happening before a result says where it is.
const place_interval = 180_000;
/// The most log lines in a row that a result lists; it counts the earlier ones instead.
const max_lines = 80;
const default_wait = 50;
const max_wait = 3600;
const wait_variable = "AVERNUM_WATCH_WAIT";
/// The most events responses read in one poll; the agent sends at most 64 events in each.
const max_fetches = 8;
const max_tokens = 16384;

/// The call that waits, if any: its JSON-RPC id as the client wrote it, and when it ends.
var waiting = false;
var call_id: json.Buffer = .{};
var call_start: u32 = 0;
var call_wait: u32 = 0;

/// The agent's load, and the number of the next event to ask it for; null before the server has heard from it.
var agent_load: ?f64 = null;
var next_event: i64 = 0;
/// Whether the next fetch starts from where the agent's events stand, as the first does, for a call with skip_pending.
var skipping = false;
/// Whether the game was running at the last poll, or null before the first poll.
var running: ?bool = null;

/// The events for the next result, as comma-separated JSON, and the log lines that follow them, which become one log event.
var events: json.Buffer = .{};
var event_count: usize = 0;
var lines: [max_lines]json.Buffer = @splat(.{});
var line_count: usize = 0;
/// The tile where the log lines in a row happened, as the agent's at gives it, or empty where the game has none.
var lines_place: json.Buffer = .{};
var missed: i64 = 0;
/// Whether an event worth telling at once waits.
var urgent = false;
var first_event_time: u32 = 0;
var last_event_time: u32 = 0;

/// The party's state that the agent last sent, and its position and date members.
var now: json.Buffer = .{};
var position: json.Buffer = .{};
var date: json.Buffer = .{};
var turn: json.Buffer = .{};
/// The party's state as the last result that gave now had it, which the next result's now is compared with, and its
/// date.
var sent_now: json.Buffer = .{};
var sent_date: json.Buffer = .{};
var now_tokens: [1024]json.Token = undefined;
var sent_tokens: [1024]json.Token = undefined;
/// Whether a result has gone out since the server started, and when and where the last one that said anything did.
var reported = false;
var result_time: u32 = 0;
var result_position: json.Buffer = .{};
/// The party's tile that a result last gave, in an "At" line or a now line outside combat, so that an event that
/// happened elsewhere gets "At" and its tile.
var told_place: json.Buffer = .{};

var tokens: [max_tokens]json.Token = undefined;

/// The conversation that results have told of and that hasn't ended: whom it is with, its last text, and whether a
/// shop opened from it since that text. A conversation spans results, so a result tells when it starts, each text after
/// that as the name and what was said, and its end.
var conversation_name: json.Buffer = .{};
var conversation_text: json.Buffer = .{};
var conversation_shopping = false;

pub fn isWaiting() bool {
	return waiting;
}

/// The wait for a call: its wait argument, or the server's default, in milliseconds.
fn waitTime(message: *const json.Json, arguments: c_int) u32 {
	var seconds: c_int = default_wait;
	var configured: [64]u8 = undefined;

	if (common.text.environment(wait_variable, &configured)) |value|
		seconds = std.fmt.parseInt(c_int, value, 10) catch default_wait;
	seconds = message.int(message.get(arguments, "wait"), seconds);
	return @intCast(std.math.clamp(seconds, 1, max_wait) * 1000);
}

/// Starts a call of the tool, which answers once due says so. A call that
/// still waits answers at once with what there is, and the new call waits.
pub fn begin(message: *const json.Json, id: []const u8, arguments: c_int) void {
	if (waiting)
		respond(windows.GetTickCount());
	call_id.clear();
	call_id.append(id);
	call_start = windows.GetTickCount();
	call_wait = waitTime(message, arguments);
	waiting = true;
	if (message.boolean(message.get(arguments, "skip_pending"), 0) != 0) {
		// Events left from a cancelled call go too; main.zig polls straight after this, so the skip ends where the call starts.
		events.clear();
		event_count = 0;
		line_count = 0;
		missed = 0;
		urgent = false;
		skipping = true;
		// The conversation may have ended in what was skipped; one still open starts again in the results.
		endConversation();
	}
}

/// Drops the waiting call if the client cancelled it; its events wait for the next call.
pub fn cancel(id: []const u8) void {
	if (waiting and std.mem.eql(u8, id, call_id.items()))
		waiting = false;
}

/// A token's JSON as it stands in the message, a string with its quotes.
fn rawValue(message: *const json.Json, index: c_int) []const u8 {
	const token = message.tokens[@intCast(index)];
	const quoted: c_int = @intFromBool(token.type == .string);

	return message.text[@intCast(token.start - quoted)..@intCast(token.end + quoted)];
}

/// Copies an event, as JSON, without the buttons of its dialog or the options of its conversation;
/// depth is 0 for the event and 1 for its dialog or conversation.
fn copyWithoutChoices(message: *const json.Json, object: c_int, depth: u8, out: *json.Buffer) void {
	var member = object + 1;
	var written: usize = 0;

	out.append("{");
	for (0..@intCast(message.tokens[@intCast(object)].size)) |_| {
		const value = member + 1;

		if (depth == 0 or !(message.equals(member, "buttons") or message.equals(member, "options"))) {
			if (written > 0)
				out.append(",");
			written += 1;
			out.append(rawValue(message, member));
			out.append(":");
			if (depth == 0 and message.typeOf(value) == .object and (message.equals(member, "dialog") or message.equals(member, "conversation")))
				copyWithoutChoices(message, value, 1, out)
			else
				out.append(rawValue(message, value));
		}
		member = message.tokens[@intCast(value)].next;
	}
	out.append("}");
}

const plain_buttons = [_][]const u8{ "OK", "Done", "Leave", "Cancel" };

/// Whether a chose event picked a button such as "1 - OK.", whose name is one of plain_buttons, or a button without a
/// label, such as the arrows that step through the items in the item information window.
fn isPlainButton(message: *const json.Json, event: c_int) bool {
	var label: [64]u8 = undefined;
	const index = message.get(event, "label");

	if (index < 0)
		return false;
	const length = message.string(index, &label);
	if (length == 0)
		return true;
	if (length < 0)
		return false;
	const text = buttonName(label[0..@intCast(length)]);
	for (plain_buttons) |name| {
		if (std.ascii.eqlIgnoreCase(text, name))
			return true;
	}
	return false;
}

/// A button's label without the key that comes first and the full stop at the end: "Take it" for "2 - Take it.".
fn buttonName(label: []const u8) []const u8 {
	var text = label;

	if (std.mem.find(u8, text, " - ")) |dash| {
		if (dash <= 2)
			text = text[dash + 3 ..];
	}
	while (text.len > 0 and (text[text.len - 1] == '.' or text[text.len - 1] == ' '))
		text = text[0 .. text.len - 1];
	return text;
}

fn noteEvent(time: u32) void {
	if (event_count == 0 and line_count == 0)
		first_event_time = time;
	last_event_time = time;
}

/// Ends the log lines in a row as one log event.
fn closeLines() void {
	if (line_count == 0)
		return;
	var out = json.Writer.init(&events);
	if (event_count > 0)
		events.append(",");
	out.objectBegin();
	out.key("kind");
	out.string("log");
	if (lines_place.length > 0) {
		out.key("at");
		out.raw(lines_place.items());
	}
	out.key("lines");
	out.arrayBegin();
	const first = line_count -| max_lines;
	for (first..line_count) |line|
		out.raw(lines[line % max_lines].items());
	out.arrayEnd();
	if (first > 0) {
		out.key("earlier_lines");
		out.int(@intCast(first));
	}
	out.objectEnd();
	event_count += 1;
	line_count = 0;
}

fn addLine(text: []const u8, time: u32) void {
	noteEvent(time);
	const line = &lines[line_count % max_lines];
	line.clear();
	line.append(text);
	line_count += 1;
}

/// Adds an event, as JSON, that is worth telling at once.
fn addEvent(text: []const u8, time: u32) void {
	noteEvent(time);
	closeLines();
	if (event_count > 0)
		events.append(",");
	events.append(text);
	event_count += 1;
	urgent = true;
}

/// Notes whether the game runs: a change is an event, and so is a game that isn't running when the server first looks.
fn setRunning(now_running: bool, time: u32) void {
	const was = running orelse true;

	if (was != now_running)
		addEvent(if (now_running) "{\"kind\":\"game\",\"running\":true}" else "{\"kind\":\"game\",\"running\":false}", time);
	running = now_running;
}

fn takeEvents(message: *const json.Json, list: c_int, time: u32) void {
	var element: c_int = 0;

	while (message.element(list, element) >= 0) : (element += 1) {
		const event = message.element(list, element);

		if (message.equals(message.get(event, "kind"), "log")) {
			const event_lines = message.get(event, "lines");
			const at = message.get(event, "at");
			const place = if (at >= 0) rawValue(message, at) else "";
			var line: c_int = 0;

			// Lines in a row from different tiles stay apart, so that each keeps its tile.
			if (line_count > 0 and !std.mem.eql(u8, place, lines_place.items()))
				closeLines();
			lines_place.clear();
			lines_place.append(place);
			while (message.element(event_lines, line) >= 0) : (line += 1)
				addLine(rawValue(message, message.element(event_lines, line)), time);
		} else if (message.equals(message.get(event, "kind"), "chose") and isPlainButton(message, event)) {
			// It says no more than that the dialog closed.
		} else if (message.equals(message.get(event, "kind"), "dialog") or message.equals(message.get(event, "kind"), "conversation")) {
			// The person playing answers it, and chose tells what they picked; state gives the buttons or options.
			var copy: json.Buffer = .{};
			defer copy.free();
			copyWithoutChoices(message, event, 0, &copy);
			addEvent(copy.items(), time);
		} else {
			addEvent(rawValue(message, event), time);
		}
	}
}

/// Reads the events that the agent recorded since the last poll. Returns false after answering the call with the failure.
fn fetch(game: *const Game, time: u32) bool {
	var request: json.Buffer = .{};
	defer request.free();
	var response: json.Buffer = .{};
	defer response.free();
	var failure: agent.Failure = .{};
	var message: json.Json = undefined;

	if (agent.gameWindow(game) == null) {
		setRunning(false, time);
		return true;
	}
	for (0..max_fetches) |_| {
		var number: [24]u8 = undefined;

		request.clear();
		request.append("{\"op\":\"events\"");
		if (agent_load != null and !skipping) {
			request.append(",\"since\":");
			request.append(std.fmt.bufPrint(&number, "{d}", .{next_event}) catch unreachable);
		}
		request.append("}");
		if (!agent.request(game, request.items(), &response, &failure)) {
			if (agent.gameWindow(game) == null) {
				setRunning(false, time);
				return true;
			}
			fail(failure.text());
			return false;
		}
		if (message.parse(response.items(), &tokens) < 0 or tokens[0].type != .object) {
			fail("the agent's events response isn't JSON that the server can read");
			return false;
		}
		if (message.get(0, "error") >= 0) {
			const reason = message.raw(message.get(0, "error"));

			// The game has only just started; the agent tries again on the next request.
			if (std.mem.find(u8, reason, "doesn't exist yet") != null)
				return true;
			if (std.mem.find(u8, reason, "unknown op") != null)
				fail("the agent in the game is a build that doesn't record events; reload_agent loads the current build")
			else
				fail(reason);
			return false;
		}
		setRunning(true, time);
		const load = message.number(message.get(0, "instance"), 0);
		const list = message.get(0, "events");
		const next = message.int(message.get(0, "next"), 0);
		const now_token = message.get(0, "now");

		if (message.typeOf(now_token) == .object) {
			now.clear();
			now.append(rawValue(&message, now_token));
			position.clear();
			if (message.get(now_token, "position") >= 0)
				position.append(rawValue(&message, message.get(now_token, "position")));
			date.clear();
			if (message.get(now_token, "date") >= 0)
				date.append(rawValue(&message, message.get(now_token, "date")));
			turn.clear();
			if (message.get(now_token, "turn") >= 0)
				turn.append(rawValue(&message, message.get(now_token, "turn")));
		}
		if (agent_load == null or skipping) {
			// The first answer only says where the agent's events stand; the call starts from there.
			agent_load = load;
			next_event = next;
			skipping = false;
			return true;
		}
		if (agent_load.? != load) {
			// The agent was loaded again and counts its events from 0.
			agent_load = load;
			next_event = 0;
			continue;
		}
		missed += message.int(message.get(0, "missed"), 0);
		takeEvents(&message, list, time);
		next_event = next;
		if (message.typeOf(list) != .array or message.tokens[@intCast(list)].size < 64)
			break;
	}
	return true;
}

/// Whether the waiting call's result goes out now.
fn due(time: u32) bool {
	if (event_count > 0 or line_count > 0) {
		const quiet = time -% last_event_time;
		return (urgent and quiet >= settle_time) or quiet >= quiet_time or time -% first_event_time >= longest_batch;
	}
	// The first result says at once where the party is, or that the game isn't running.
	if (!reported)
		return now.length > 0 or running == false;
	// A new day begins: a result's now line gives the date. In combat, the first now line after the fight gives it.
	if (running == true and !inCombat() and date.length > 0 and !std.mem.eql(u8, date.items(), sent_date.items()))
		return true;
	// While the party walks about with nothing else happening, now and then a result says where it is.
	return now.length > 0 and running == true and !inCombat() and
		!std.mem.eql(u8, position.items(), result_position.items()) and time -% result_time >= place_interval;
}

/// Whether the game is in combat. In combat, results leave out the now line: the log tells each move, and now would
/// change with every one of them.
fn inCombat() bool {
	return std.mem.indexOf(u8, now.items(), "\"mode\":\"combat\"") != null;
}

// A result is text, a line for each event and a last line for now: a model reads it as well as JSON, without the
// quotes, keys and brackets.

/// A string token unescaped, for writing it as text; a longer one is cut short.
var decoded: [16384]u8 = undefined;
var result_tokens: [max_tokens]json.Token = undefined;

fn newLine(out: *json.Buffer) void {
	if (out.length > 0)
		out.append("\n");
}

/// Appends a string token unescaped, without the spaces at its end.
fn appendString(message: *const json.Json, index: c_int, out: *json.Buffer) void {
	const length = message.string(index, &decoded);

	if (length <= 0)
		return;
	var text: []const u8 = decoded[0..@intCast(length)];
	while (text.len > 0 and text[text.len - 1] == ' ')
		text = text[0 .. text.len - 1];
	out.append(text);
}

/// Appends a string token as appendString does, with the lines after each of its line breaks indented by two spaces,
/// so that a text the game breaks into lines, such as a sign's, reads as one event.
fn appendIndented(message: *const json.Json, index: c_int, out: *json.Buffer) void {
	const length = message.string(index, &decoded);

	if (length <= 0)
		return;
	var parts = std.mem.splitScalar(u8, decoded[0..@intCast(length)], '\n');
	var first = true;
	while (parts.next()) |part| {
		const text = std.mem.trim(u8, part, " ");

		if (!first)
			out.append("\n  ");
		out.append(text);
		first = false;
	}
}

/// Appends a value as text: a string unescaped, an array of numbers, such as a position, as it stands, other
/// arrays' elements separated by " · ", and an object's members as "key value" separated by ", ", or for an object
/// with a name, such as an item, the name and its other members in brackets.
fn appendValue(message: *const json.Json, index: c_int, out: *json.Buffer) void {
	switch (message.typeOf(index)) {
		.string => appendString(message, index, out),
		.array => {
			var element: c_int = 0;
			var numbers = true;

			while (message.element(index, element) >= 0) : (element += 1) {
				if (message.typeOf(message.element(index, element)) != .number)
					numbers = false;
			}
			if (element == 0) {
				out.append("none");
				return;
			}
			if (numbers) {
				out.append(rawValue(message, index));
				return;
			}
			element = 0;
			while (message.element(index, element) >= 0) : (element += 1) {
				if (element > 0)
					out.append(" · ");
				appendValue(message, message.element(index, element), out);
			}
		},
		.object => {
			const name = message.get(index, "name");

			if (message.typeOf(name) != .string) {
				appendMembers(message, index, &.{}, out);
				return;
			}
			appendString(message, name, out);
			if (message.tokens[@intCast(index)].size > 1) {
				out.append(" (");
				appendMembers(message, index, &.{"name"}, out);
				out.append(")");
			}
		},
		else => out.append(rawValue(message, index)),
	}
}

/// Appends an object's members as "key value", separated by ", ", without the members named in skip.
fn appendMembers(message: *const json.Json, object: c_int, skip: []const []const u8, out: *json.Buffer) void {
	var member = object + 1;
	var written: usize = 0;

	for (0..@intCast(message.tokens[@intCast(object)].size)) |_| {
		const value = member + 1;
		const key = message.raw(member);
		const skipped = for (skip) |name| {
			if (std.mem.eql(u8, key, name))
				break true;
		} else false;

		if (!skipped) {
			if (written > 0)
				out.append(", ");
			written += 1;
			out.append(key);
			out.append(" ");
			appendValue(message, value, out);
		}
		member = message.tokens[@intCast(value)].next;
	}
}

/// The creature in a line that tells its move, as Avernum 3's agent writes one: "Wren" in "Wren moves to [19,30].".
fn mover(line: []const u8) ?[]const u8 {
	const at = std.mem.find(u8, line, " moves to [") orelse return null;
	return line[0..at];
}

/// Keeps one line for a creature's moves in a row: the agent writes a line for each of its results, such as each
/// move call, so steps that the agent told apart come as separate lines.
fn mergeMove(out: *json.Buffer, line_start: usize) void {
	const text = out.items();
	const name = mover(text[line_start..]) orelse return;

	if (line_start == 0)
		return;
	const previous_end = line_start - 1;
	const previous_start = if (std.mem.findScalarLast(u8, text[0..previous_end], '\n')) |newline| newline + 1 else 0;
	const previous_name = mover(text[previous_start..previous_end]) orelse return;
	if (!std.mem.eql(u8, name, previous_name))
		return;
	const length = text.len - line_start;
	std.mem.copyForwards(u8, text[previous_start..], text[line_start..]);
	out.length = previous_start + length;
	out.data.?[out.length] = 0;
}

/// Appends a dialog's or conversation's text lines, each after a space, and its other members in brackets.
fn appendText(message: *const json.Json, body: c_int, out: *json.Buffer) void {
	const text = message.get(body, "text");
	var rest: json.Buffer = .{};
	defer rest.free();
	var line: c_int = 0;

	while (message.element(text, line) >= 0) : (line += 1) {
		out.append(" ");
		appendIndented(message, message.element(text, line), out);
	}
	appendMembers(message, body, &.{ "with", "text", "speaker", "position", "template", "item_information", "at" }, &rest);
	if (rest.length > 0) {
		out.append(" (");
		out.append(rest.items());
		out.append(")");
	}
}

// A reply or a dialog that comes back, such as when the person playing goes through a conversation again for its other
// options, or steps onto a tile whose message shows each time, comes short if a result gave it in full a little
// earlier: its start and "… (again)". A list of the texts' hashes and when each last came tells the repeats.

/// How long a text that a result gave is remembered, in milliseconds: long enough for going through a conversation
/// again, short enough that the model reading the results still has the text in full.
const repeat_time = 15 * 60_000;
/// Texts up to this many bytes always come in full, since their short form would save nothing.
const repeat_length = 80;
/// How many bytes of a repeated text its short form keeps, before "… (again)".
const excerpt_length = 60;

/// A text that a result gave: a hash of whose text it is and the text, and when a result last gave it.
const SentText = struct {
	hash: u64 = 0,
	time: u32 = 0,
	used: bool = false,
};
var sent_texts: [64]SentText = @splat(.{});
/// The time of the result being written.
var result_clock: u32 = 0;

/// Appends text, or, where a result gave the same text from the same owner, such as a speaker or "dialog", within
/// repeat_time, its short form.
fn appendRepeatable(owner: []const u8, text: []const u8, out: *json.Buffer) void {
	if (text.len <= repeat_length) {
		out.append(text);
		return;
	}
	var hasher = std.hash.Wyhash.init(0);
	hasher.update(owner);
	hasher.update(&.{0});
	hasher.update(text);
	const hash = hasher.final();
	var free: usize = 0;

	for (&sent_texts, 0..) |*sent, i| {
		if (sent.used and sent.hash == hash) {
			const recent = result_clock -% sent.time < repeat_time;

			sent.time = result_clock;
			if (recent)
				appendExcerpt(text, out)
			else
				out.append(text);
			return;
		}
		// An unused entry, or else the one a result gave longest ago, takes the new text.
		if (!sent_texts[free].used)
			continue;
		if (!sent.used or result_clock -% sent.time > result_clock -% sent_texts[free].time)
			free = i;
	}
	sent_texts[free] = .{ .hash = hash, .time = result_clock, .used = true };
	out.append(text);
}

/// Appends the start of a text, up to excerpt_length bytes and cut where a word ends, then "… (again)". The text's
/// line breaks and indents come as single spaces.
fn appendExcerpt(text: []const u8, out: *json.Buffer) void {
	var flat: [excerpt_length + 1]u8 = undefined;
	var length: usize = 0;

	for (text) |c| {
		const byte: u8 = if (c == '\n') ' ' else c;

		if (length == flat.len)
			break;
		if (byte == ' ' and length > 0 and flat[length - 1] == ' ')
			continue;
		flat[length] = byte;
		length += 1;
	}
	var cut: usize = @min(length, excerpt_length);
	// One byte past the excerpt tells whether a word goes on; the leading space isn't a place to cut.
	if (length > excerpt_length) {
		if (std.mem.findScalarLast(u8, flat[1..cut], ' ')) |space| {
			cut = space + 1;
		} else {
			while (cut > 0 and flat[cut] & 0xC0 == 0x80)
				cut -= 1;
		}
	}
	// "coins.… (again)" would read oddly; the ellipsis stands in for the stop.
	out.append(std.mem.trimEnd(u8, flat[0..cut], " .,;:"));
	out.append("… (again)");
}

/// Appends a conversation's text as the name of whom it is with and what was said, after "Talking to" the name and
/// where they stand for its first text, or "Talking to" the name "again" after a shop opened from it closes. The
/// conversation shows its last text again then, which is left out.
fn appendConversation(message: *const json.Json, body: c_int, out: *json.Buffer) void {
	var heading: json.Buffer = .{};
	defer heading.free();
	var said: json.Buffer = .{};
	defer said.free();

	appendString(message, message.get(body, "with"), &heading);
	// The game heads a conversation "Talking to" and the name.
	const prefix = "Talking to ";
	const name = if (std.mem.startsWith(u8, heading.items(), prefix)) heading.items()[prefix.len..] else heading.items();
	appendText(message, body, &said);
	const starts = conversation_name.length == 0 or !std.mem.eql(u8, name, conversation_name.items());
	const resumes = !starts and conversation_shopping;

	conversation_shopping = false;
	if (starts or resumes) {
		const place = message.get(body, "position");

		out.append("Talking to ");
		out.append(name);
		if (starts and place >= 0) {
			out.append(" at ");
			out.append(message.raw(place));
		}
		if (resumes)
			out.append(" again");
		if (resumes and std.mem.eql(u8, said.items(), conversation_text.items()))
			return;
		newLine(out);
	}
	out.append(name);
	out.append(":");
	appendRepeatable(name, said.items(), out);
	conversation_name.clear();
	conversation_name.append(name);
	conversation_text.clear();
	conversation_text.append(said.items());
}

fn endConversation() void {
	conversation_name.clear();
	conversation_text.clear();
	conversation_shopping = false;
}

/// Appends a chose event: an option picked in a conversation as "You:" and its text, and a dialog's button as
/// "You pick" and its name in quotes.
fn appendChoice(message: *const json.Json, event: c_int, out: *json.Buffer) void {
	const label = message.get(event, "label");
	var name: json.Buffer = .{};
	defer name.free();

	if (label < 0) {
		out.append("You: ");
		appendValue(message, message.get(event, "text"), out);
		return;
	}
	appendString(message, label, &name);
	out.append("You pick \"");
	out.append(buttonName(name.items()));
	out.append("\".");
}

// Avernum 3's shop, trade and inventory events, as sentences: the game's log tells a find, such as "Wren gets Fish.",
// and these say who did what.

/// A member's text as it stands in the JSON, or nothing when the object doesn't have it.
fn memberText(message: *const json.Json, object: c_int, key: []const u8) []const u8 {
	const index = message.get(object, key);

	return if (index >= 0) message.raw(index) else "";
}

fn arrayLength(message: *const json.Json, array: c_int) usize {
	var length: usize = 0;

	while (message.element(array, @intCast(length)) >= 0)
		length += 1;
	return length;
}

/// The separator before the phrase at index among count: ", ", or " and " before the last.
fn appendSeparator(out: *json.Buffer, index: usize, count: usize) void {
	if (index > 0)
		out.append(if (index == count - 1) " and " else ", ");
}

/// An item of an event: its name, how many where more than one, as "Bread (2)", and a wand's charges, as "Wand of Ice
/// (3 charges)".
fn appendItem(message: *const json.Json, item: c_int, out: *json.Buffer) void {
	var number: [32]u8 = undefined;
	const count = message.int(message.get(item, "count"), 0);
	const charges = message.int(message.get(item, "charges"), 0);

	appendString(message, message.get(item, "name"), out);
	if (count > 1)
		out.append(std.fmt.bufPrint(&number, " ({d})", .{count}) catch unreachable);
	if (charges > 0)
		out.append(std.fmt.bufPrint(&number, " ({d} charge{s})", .{ charges, if (charges == 1) "" else "s" }) catch unreachable);
}

/// Leaves out the last line of the result that is "<member> gets <item>.": the game writes a find when a party member
/// gives an item to another or unequips one, which the inventory event tells as it happened.
fn dropFind(message: *const json.Json, member: c_int, name: c_int, out: *json.Buffer) void {
	var member_text: [64]u8 = undefined;
	var name_text: [128]u8 = undefined;
	var line_text: [256]u8 = undefined;
	const member_length = message.string(member, &member_text);
	const name_length = message.string(name, &name_text);

	if (member_length <= 0 or name_length <= 0)
		return;
	const line = std.fmt.bufPrint(&line_text, "{s} gets {s}.", .{
		member_text[0..@intCast(member_length)], name_text[0..@intCast(name_length)],
	}) catch return;
	const text = out.items();
	var end = text.len;
	while (end > 0) {
		const start = if (std.mem.findScalarLast(u8, text[0..end], '\n')) |newline| newline + 1 else 0;

		if (std.mem.eql(u8, text[start..end], line)) {
			// The line goes with the line break before it, or after it for the first line.
			const from = if (start > 0) start - 1 else start;
			const to = if (start == 0 and end < text.len) end + 1 else end;

			std.mem.copyForwards(u8, text[from..], text[to..]);
			out.length -= to - from;
			out.data.?[out.length] = 0;
			return;
		}
		if (start == 0)
			return;
		end = start - 1;
	}
}

/// Whether text starts with words, where any run of spaces and line breaks counts as one space in either: the log cuts
/// a long line in two, and a name of the game's can end in a space.
fn startsWithWords(text: []const u8, words: []const u8) bool {
	var i: usize = 0;

	for (words) |c| {
		if (c == ' ' and i > 0 and std.ascii.isWhitespace(text[i - 1]))
			continue;
		if (i >= text.len)
			return false;
		if (c == ' ') {
			if (!std.ascii.isWhitespace(text[i]))
				return false;
			while (i < text.len and std.ascii.isWhitespace(text[i]))
				i += 1;
		} else {
			if (text[i] != c)
				return false;
			i += 1;
		}
	}
	return true;
}

/// Whether the result has a line of the log that says where a party member put an item: "Garrick puts Bread on the
/// floor.", or "in the crate". ddraw.dll writes it, and the game itself writes nothing.
fn saysPut(message: *const json.Json, member: c_int, name: c_int, out: *const json.Buffer) bool {
	var member_text: [64]u8 = undefined;
	var name_text: [128]u8 = undefined;
	const member_length = message.string(member, &member_text);
	const name_length = message.string(name, &name_text);

	if (member_length <= 0 or name_length <= 0)
		return false;
	for ([_][]const u8{ "on", "in" }) |preposition| {
		var words_text: [256]u8 = undefined;
		const words = std.fmt.bufPrint(&words_text, "{s} puts {s} {s} the ", .{
			member_text[0..@intCast(member_length)], name_text[0..@intCast(name_length)], preposition,
		}) catch return false;
		const text = out.items();
		var start: usize = 0;

		while (true) {
			if (startsWithWords(text[start..], words))
				return true;
			start = 1 + (std.mem.findScalarPos(u8, text, start, '\n') orelse break);
		}
	}
	return false;
}

/// The items of one inventory list, a sentence for each party member and, for given items, each receiver: "Garrick
/// drops Bread (2) and Candle.", "Garrick gives Fish (6) to Wren.". For given and unequipped items, the game's own
/// find line goes, and a dropped item that the log tells of is left out.
fn appendActions(message: *const json.Json, list: c_int, verb: []const u8, given: bool, first: *bool, out: *json.Buffer) void {
	const member_key = if (given) "from" else "by";
	var told: [64]bool = @splat(false);
	const count = @min(arrayLength(message, list), told.len);

	if (given or std.mem.eql(u8, verb, "unequips")) {
		for (0..count) |i| {
			const item = message.element(list, @intCast(i));

			dropFind(message, message.get(item, if (given) "to" else "by"), message.get(item, "name"), out);
		}
	}
	if (std.mem.eql(u8, verb, "drops")) {
		for (0..count) |i| {
			const item = message.element(list, @intCast(i));

			told[i] = saysPut(message, message.get(item, "by"), message.get(item, "name"), out);
		}
	}
	for (0..count) |i| {
		if (told[i])
			continue;
		const item = message.element(list, @intCast(i));
		var group: [64]c_int = undefined;
		var group_count: usize = 0;

		for (i..count) |j| {
			const other = message.element(list, @intCast(j));

			if (told[j] or !std.mem.eql(u8, memberText(message, other, member_key), memberText(message, item, member_key)) or
				!std.mem.eql(u8, memberText(message, other, "to"), memberText(message, item, "to")))
				continue;
			told[j] = true;
			group[group_count] = other;
			group_count += 1;
		}
		if (!first.*)
			newLine(out);
		first.* = false;
		appendString(message, message.get(item, member_key), out);
		out.append(" ");
		out.append(verb);
		out.append(" ");
		for (group[0..group_count], 0..) |other, k| {
			appendSeparator(out, k, group_count);
			appendItem(message, other, out);
		}
		if (given) {
			out.append(" to ");
			appendString(message, message.get(item, "to"), out);
		}
		out.append(".");
	}
}

fn appendInventory(message: *const json.Json, event: c_int, out: *json.Buffer) void {
	const actions = [_]struct { key: []const u8, verb: []const u8 }{
		.{ .key = "used", .verb = "uses" },
		.{ .key = "given", .verb = "gives" },
		.{ .key = "equipped", .verb = "equips" },
		.{ .key = "unequipped", .verb = "unequips" },
		.{ .key = "dropped", .verb = "drops" },
		.{ .key = "thrown_away", .verb = "throws away" },
	};
	var first = true;

	for (actions) |action| {
		const list = message.get(event, action.key);

		if (message.typeOf(list) == .array)
			appendActions(message, list, action.verb, std.mem.eql(u8, action.key, "given"), &first, out);
	}
	// With nothing left to say, the line break before the event goes too.
	if (first and std.mem.endsWith(u8, out.items(), "\n")) {
		out.length -= 1;
		out.data.?[out.length] = 0;
	}
}

/// Skill levels bought in one visit to a training hall: "Ysolde trains Strength from 0 to 2 (4 with bonuses), with 1
/// skill point left.", a sentence for each member, then the gold paid and what the party has left, "Paid 40 gold,
/// 10513 left.".
fn appendTraining(message: *const json.Json, event: c_int, out: *json.Buffer) void {
	const members = message.get(event, "members");
	const count = arrayLength(message, members);
	const paid = message.int(message.get(event, "paid"), 0);
	const gold = message.int(message.get(event, "gold"), -1);
	var number: [64]u8 = undefined;

	for (0..count) |i| {
		const member = message.element(members, @intCast(i));
		const skills = message.get(member, "skills");
		const skill_count = arrayLength(message, skills);
		const points = message.int(message.get(member, "skill_points"), 0);

		if (i > 0)
			out.append(" ");
		appendString(message, message.get(member, "name"), out);
		out.append(" trains ");
		for (0..skill_count) |k| {
			const skill = message.element(skills, @intCast(k));

			const to = message.int(message.get(skill, "to"), 0);
			const level = message.int(message.get(skill, "level"), to);

			appendSeparator(out, k, skill_count);
			appendString(message, message.get(skill, "skill"), out);
			out.append(std.fmt.bufPrint(&number, " from {d} to {d}", .{ message.int(message.get(skill, "from"), 0), to }) catch unreachable);
			// The character screen shows the level with the bonuses of items and traits.
			if (level != to)
				out.append(std.fmt.bufPrint(&number, " ({d} with bonuses)", .{level}) catch unreachable);
		}
		out.append(std.fmt.bufPrint(&number, ", with {d} skill point{s} left.", .{ points, if (points == 1) "" else "s" }) catch unreachable);
	}
	if (paid > 0 and gold >= 0)
		out.append(std.fmt.bufPrint(&number, " Paid {d} gold, {d} left.", .{ paid, gold }) catch unreachable)
	else if (paid > 0)
		out.append(std.fmt.bufPrint(&number, " Paid {d} gold.", .{paid}) catch unreachable);
}

/// An item identified for a fee: "Garrick's Necklace is identified as Health Charm. Paid 15 gold, 7589 left.".
fn appendIdentified(message: *const json.Json, event: c_int, out: *json.Buffer) void {
	var number: [64]u8 = undefined;
	const gold = message.int(message.get(event, "gold"), -1);

	if (message.get(event, "by") >= 0) {
		appendString(message, message.get(event, "by"), out);
		out.append("'s ");
	}
	appendString(message, message.get(event, "name"), out);
	out.append(" is identified as ");
	appendString(message, message.get(event, "as"), out);
	out.append(std.fmt.bufPrint(&number, ". Paid {d} gold", .{message.int(message.get(event, "paid"), 0)}) catch unreachable);
	if (gold >= 0)
		out.append(std.fmt.bufPrint(&number, ", {d} left", .{gold}) catch unreachable);
	out.append(".");
}

/// A purchase or a sale: "Garrick buys Bread for 7 gold.", "Wren sells Iron Chain Mail for 270 gold.", with the
/// shop's own line where it says more than that an item was bought, such as "Paid 20 gold: You pay the healer.".
fn appendTrade(message: *const json.Json, event: c_int, purchase: bool, out: *json.Buffer) void {
	const items = message.get(event, "items");
	const member_key = if (purchase) "to" else "from";
	const count = arrayLength(message, items);
	const gold = message.int(message.get(event, if (purchase) "paid" else "price"), 0);
	var number: [48]u8 = undefined;
	var line: [256]u8 = undefined;
	var same = true;

	for (0..count) |i| {
		const item = message.element(items, @intCast(i));

		if (!std.mem.eql(u8, memberText(message, item, member_key), memberText(message, message.element(items, 0), member_key)))
			same = false;
	}
	if (count == 0) {
		out.append(std.fmt.bufPrint(&number, "{s} {d} gold", .{ if (purchase) "Paid" else "Sold for", gold }) catch unreachable);
	} else if (same) {
		appendString(message, message.get(message.element(items, 0), member_key), out);
		out.append(if (purchase) " buys " else " sells ");
		for (0..count) |i| {
			appendSeparator(out, i, count);
			appendItem(message, message.element(items, @intCast(i)), out);
		}
		out.append(std.fmt.bufPrint(&number, " for {d} gold", .{gold}) catch unreachable);
	} else {
		out.append(std.fmt.bufPrint(&number, "{s} for {d} gold: ", .{ if (purchase) "Bought" else "Sold", gold }) catch unreachable);
		for (0..count) |i| {
			const item = message.element(items, @intCast(i));

			appendSeparator(out, i, count);
			appendItem(message, item, out);
			out.append(" (");
			appendString(message, message.get(item, member_key), out);
			out.append(")");
		}
	}
	const length = message.string(message.get(event, "message"), &line);
	if (length > 0 and !std.mem.eql(u8, line[0..@intCast(length)], "You purchase an item.")) {
		out.append(": ");
		out.append(line[0..@intCast(length)]);
		return;
	}
	out.append(".");
}

/// Shop entries after heading, as "Gloves 17, Haste 300 (known at level 1)." for prices in gold.
fn appendEntries(message: *const json.Json, entries: c_int, heading: []const u8, out: *json.Buffer) void {
	var number: [48]u8 = undefined;
	const count = arrayLength(message, entries);

	if (count == 0)
		return;
	out.append(heading);
	for (0..count) |i| {
		const entry = message.element(entries, @intCast(i));
		const level = message.get(entry, "known_level");

		if (i > 0)
			out.append(", ");
		appendString(message, message.get(entry, "name"), out);
		out.append(std.fmt.bufPrint(&number, " {d}", .{message.int(message.get(entry, "price"), 0)}) catch unreachable);
		if (level >= 0)
			out.append(std.fmt.bufPrint(&number, " (known at level {d})", .{message.int(level, 0)}) catch unreachable);
	}
	out.append(".");
}

/// A shop opening: "Shop: Kendra's Gloves, with Garrick shopping." and on the next line what it sells.
fn appendShop(message: *const json.Json, shop: c_int, out: *json.Buffer) void {
	out.append("Shop: ");
	appendString(message, message.get(shop, "title"), out);
	out.append(", with ");
	appendString(message, message.get(shop, "shopper"), out);
	out.append(" shopping.");
	appendEntries(message, message.get(shop, "entries"), "\n  For sale, in gold: ", out);
}

/// What changed in the open shop: "Wren is shopping now. Now for sale, in gold: Iron Chain Mail 1320.".
fn appendShopChanged(message: *const json.Json, event: c_int, out: *json.Buffer) void {
	const gone = message.get(event, "gone");
	const start = out.length;

	if (message.get(event, "shopper") >= 0) {
		appendString(message, message.get(event, "shopper"), out);
		out.append(" is shopping now.");
	}
	if (arrayLength(message, gone) > 0) {
		if (out.length > start)
			out.append(" ");
		out.append("No longer for sale: ");
		for (0..arrayLength(message, gone)) |i| {
			if (i > 0)
				out.append(", ");
			appendString(message, message.element(gone, @intCast(i)), out);
		}
		out.append(".");
	}
	appendEntries(message, message.get(event, "added"), if (out.length > start) " Now for sale, in gold: " else "Now for sale, in gold: ", out);
	appendEntries(message, message.get(event, "changed"), if (out.length > start) " Changed, in gold: " else "Changed, in gold: ", out);
}

/// Appends an event as text: a log event's lines as the game wrote them; a dialog as "dialog:" and its text; a
/// conversation as a script (appendConversation), ending with "Conversation ended"; a choice as "You:" and the option,
/// or "You pick" and the button; Avernum 3's shop, trade and inventory events as sentences, such as "Garrick buys
/// Bread for 7 gold."; and any other event as its kind, the member of the same name, such as an area
/// event's area, and its other members.
fn appendEvent(message: *const json.Json, event: c_int, out: *json.Buffer) void {
	const kind_token = message.get(event, "kind");
	const kind = if (message.typeOf(kind_token) == .string) message.raw(kind_token) else "event";
	const body = message.get(event, kind);
	var rest: json.Buffer = .{};
	defer rest.free();

	if (std.mem.eql(u8, kind, "log")) {
		const event_lines = message.get(event, "lines");
		var line: c_int = 0;

		while (message.element(event_lines, line) >= 0) : (line += 1) {
			newLine(out);
			const line_start = out.length;
			appendString(message, message.element(event_lines, line), out);
			mergeMove(out, line_start);
		}
		if (message.get(event, "earlier_lines") >= 0) {
			newLine(out);
			out.append("(");
			out.append(rawValue(message, message.get(event, "earlier_lines")));
			out.append(" earlier lines left out)");
		}
		return;
	}
	newLine(out);
	if (std.mem.eql(u8, kind, "conversation") and message.typeOf(body) == .object) {
		appendConversation(message, body, out);
		return;
	}
	if (std.mem.eql(u8, kind, "conversation_ended")) {
		out.append("Conversation ended");
		endConversation();
		return;
	}
	if (std.mem.eql(u8, kind, "chose")) {
		appendChoice(message, event, out);
		return;
	}
	if (std.mem.eql(u8, kind, "dialog") and message.typeOf(body) == .object) {
		var shown: json.Buffer = .{};
		defer shown.free();

		out.append("dialog:");
		appendText(message, body, &shown);
		// An item's information is short already, and the start of it, which a repeat would keep, names only the item.
		if (message.get(body, "item_information") >= 0)
			out.append(shown.items())
		else
			appendRepeatable("dialog", shown.items(), out);
		return;
	}
	// A shop opened from a conversation goes back to it when it closes.
	if (std.mem.eql(u8, kind, "shop") and conversation_name.length > 0)
		conversation_shopping = true;
	if (std.mem.eql(u8, kind, "shop") and message.typeOf(body) == .object)
		return appendShop(message, body, out);
	if (std.mem.eql(u8, kind, "shop_changed"))
		return appendShopChanged(message, event, out);
	if (std.mem.eql(u8, kind, "shop_message")) {
		out.append("Shop: ");
		appendString(message, message.get(event, "message"), out);
		return;
	}
	if (std.mem.eql(u8, kind, "purchase") or std.mem.eql(u8, kind, "sale"))
		return appendTrade(message, event, std.mem.eql(u8, kind, "purchase"), out);
	if (std.mem.eql(u8, kind, "inventory"))
		return appendInventory(message, event, out);
	if (std.mem.eql(u8, kind, "training"))
		return appendTraining(message, event, out);
	if (std.mem.eql(u8, kind, "identified"))
		return appendIdentified(message, event, out);
	// A conversation doesn't outlast the game.
	if (std.mem.eql(u8, kind, "game"))
		endConversation();
	out.append(kind);
	if (body >= 0)
		appendValue(message, body, &rest);
	var members: json.Buffer = .{};
	defer members.free();
	appendMembers(message, event, &.{ "kind", kind, "at" }, &members);
	if (rest.length > 0 and members.length > 0)
		rest.append(", ");
	rest.append(members.items());
	if (rest.length > 0) {
		out.append(": ");
		out.append(rest.items());
	}
}

/// Appends the elements of a party list that differ from the list before.
fn appendChangedElements(current: *const json.Json, list: c_int, previous: *const json.Json, before: c_int, out: *json.Buffer) void {
	var element: c_int = 0;
	var written: usize = 0;

	while (current.element(list, element) >= 0) : (element += 1) {
		const old = previous.element(before, element);

		if (old >= 0 and std.mem.eql(u8, rawValue(previous, old), rawValue(current, current.element(list, element))))
			continue;
		if (written > 0)
			out.append(" · ");
		written += 1;
		appendValue(current, current.element(list, element), out);
	}
}

/// Appends the now line. The first result gives all of the party's state; after that the line has only what changed
/// since the last result's now: not the turn, which each step changes, or the area, which area events tell, and of
/// the party only the members whose line changed. A member that went away comes as none, or the screen as normal;
/// with nothing changed, there is no line.
fn appendNow(text: *json.Buffer) void {
	var current: json.Json = undefined;
	var previous: json.Json = undefined;
	var line: json.Buffer = .{};
	defer line.free();

	if (current.parse(now.items(), &now_tokens) < 0 or current.typeOf(0) != .object) {
		newLine(text);
		text.append("now: ");
		text.append(now.items());
		return;
	}
	const compared = previous.parse(sent_now.items(), &sent_tokens) >= 0 and previous.typeOf(0) == .object;
	var member: c_int = 1;
	for (0..@intCast(current.tokens[0].size)) |_| {
		const value = member + 1;
		const key = current.raw(member);
		const before = if (compared) previous.get(0, key) else -1;

		member = current.tokens[@intCast(value)].next;
		if (compared and (std.mem.eql(u8, key, "turn") or std.mem.eql(u8, key, "area")))
			continue;
		if (before >= 0 and std.mem.eql(u8, rawValue(&previous, before), rawValue(&current, value)))
			continue;
		if (line.length > 0)
			line.append(", ");
		line.append(key);
		line.append(" ");
		if (before >= 0 and std.mem.eql(u8, key, "party") and current.typeOf(value) == .array and previous.typeOf(before) == .array)
			appendChangedElements(&current, value, &previous, before, &line)
		else
			appendValue(&current, value, &line);
	}
	if (compared) {
		member = 1;
		for (0..@intCast(previous.tokens[0].size)) |_| {
			const key = previous.raw(member);

			member = previous.tokens[@intCast(member + 1)].next;
			if (current.get(0, key) >= 0)
				continue;
			if (line.length > 0)
				line.append(", ");
			line.append(key);
			line.append(if (std.mem.eql(u8, key, "screen")) " normal" else " none");
		}
	}
	if (line.length > 0) {
		newLine(text);
		text.append("now: ");
		text.append(line.items());
	}
}

/// Whether text holds a tile as the agent writes one, "[12,14]".
fn hasTile(text: []const u8) bool {
	var start: usize = 0;

	while (std.mem.findScalarPos(u8, text, start, '[')) |open| : (start = open + 1) {
		const close = std.mem.findScalarPos(u8, text, open, ']') orelse return false;
		const inside = text[open + 1 .. close];
		const comma = std.mem.findScalar(u8, inside, ',') orelse continue;

		if (comma > 0 and comma + 1 < inside.len and allDigits(inside[0..comma]) and allDigits(inside[comma + 1 ..]))
			return true;
	}
	return false;
}

fn allDigits(text: []const u8) bool {
	for (text) |c| {
		if (c < '0' or c > '9')
			return false;
	}
	return true;
}

/// Whether an event's own first line gives a tile, as Look's "You look at [12,14] and see:", the get items window's
/// and a conversation's start do, so that an "At" line before it would only repeat where the party is.
fn givesTile(message: *const json.Json, event: c_int) bool {
	const kind = message.get(event, "kind");

	if (message.equals(kind, "conversation"))
		return message.get(message.get(event, "conversation"), "position") >= 0;
	if (!message.equals(kind, "log"))
		return false;
	const first = message.element(message.get(event, "lines"), 0);
	return message.typeOf(first) == .string and hasTile(message.raw(first));
}

/// Answers the waiting call: the events, and the party's state with them, or after a
/// wait with nothing to report, "nothing happened".
fn respond(time: u32) void {
	var text: json.Buffer = .{};
	defer text.free();
	var list_text: json.Buffer = .{};
	defer list_text.free();
	var list: json.Json = undefined;

	closeLines();
	result_clock = time;
	const telling = event_count > 0 or !reported or due(time);
	list_text.append("[");
	list_text.append(events.items());
	list_text.append("]");
	if (list.parse(list_text.items(), &result_tokens) >= 0) {
		var element: c_int = 0;

		while (list.element(0, element) >= 0) : (element += 1) {
			const event = list.element(0, element);
			const at = list.get(event, "at");

			// An event waits for its result, by when the party may have walked on: an event elsewhere says where,
			// unless its own text does.
			if (at >= 0 and !std.mem.eql(u8, list.raw(at), told_place.items())) {
				if (!givesTile(&list, event)) {
					newLine(&text);
					text.append("At ");
					text.append(list.raw(at));
					text.append(":");
				}
				told_place.clear();
				told_place.append(list.raw(at));
			}
			appendEvent(&list, event, &text);
		}
	} else {
		// Too many tokens for the buffer: the events as JSON.
		text.append(list_text.items());
	}
	if (missed > 0) {
		var number: [48]u8 = undefined;
		newLine(&text);
		text.append(std.fmt.bufPrint(&number, "({d} events missed)", .{missed}) catch unreachable);
	}
	// The first result has now even in combat, so that the session knows where the party is.
	if (telling and now.length > 0 and (sent_now.length == 0 or !inCombat())) {
		appendNow(&text);
		sent_now.clear();
		sent_now.append(now.items());
		sent_date.clear();
		sent_date.append(date.items());
		// In combat, the position is on the combat map, and events keep the tile where the fight began.
		if (!inCombat()) {
			told_place.clear();
			told_place.append(position.items());
		}
	}
	if (text.length == 0)
		text.append("nothing happened");
	sendResult(text.items(), false);
	events.clear();
	event_count = 0;
	missed = 0;
	urgent = false;
	if (telling) {
		result_time = time;
		result_position.clear();
		result_position.append(position.items());
	}
	reported = true;
}

fn fail(text: []const u8) void {
	sendResult(text, true);
}

/// Where results go in place of the waiting call's response: the watch command prints them (cli.zig).
pub var on_result: ?*const fn (text: []const u8, is_error: bool) void = null;

/// The date and the turn in the party's state that the agent last sent, as JSON values, or empty before it has sent
/// any, for the watch command's time lines.
pub fn gameDate() []const u8 {
	return date.items();
}

pub fn gameTurn() []const u8 {
	return turn.items();
}

fn sendResult(text: []const u8, is_error: bool) void {
	var message: json.Buffer = .{};
	defer message.free();

	if (on_result) |handler| {
		waiting = false;
		handler(text, is_error);
		return;
	}
	message.append("{\"jsonrpc\":\"2.0\",\"id\":");
	message.append(call_id.items());
	message.append(",\"result\":{\"content\":[{\"type\":\"text\",\"text\":");
	message.jsonString(text);
	message.append(if (is_error) "}],\"isError\":true}}" else "}],\"isError\":false}}");
	root.send(&message);
	waiting = false;
}

/// Reads the agent's events and answers the waiting call when it is due or its wait has ended.
pub fn poll(game: *const Game) void {
	const time = windows.GetTickCount();

	if (!waiting or !fetch(game, time))
		return;
	if (due(time) or time -% call_start >= call_wait)
		respond(time);
}
