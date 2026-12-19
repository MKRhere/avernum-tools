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
		\\Follows a person playing the game: waits until something happens and returns what happened since the last result.
		\\events lists, in order:
		\\{[kinds]s}
		\\now is the party's state as the result goes out, with only the members that changed since the previous result's now, and null for one that went away; the first result gives all of it: {[state]s}
		\\While the party walks about with nothing else happening, a result with no events and only now says where the party is, every few minutes at most.
		\\Nothing is returned while the game sits idle: when wait seconds pass with nothing to report, events is empty and now is left out.
		\\The first call returns at once with now.
		\\To keep watching, call watch again straight after each result, with any comment in the same message as that call, since ending the turn stops the watching.
		\\Other tools answer while a watch call waits.
	, .{ .kinds = kinds, .state = state });
}

/// The events that the tool reports in every game, for description, one to a line.
pub const log_event =
	\\log (the game's message log lines: each attack, hit, spell, find and message, but not the prompts that ask for a space or a target; a fight comes over several results, each with the lines since the one before),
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
/// The by of those lines, as JSON, or empty for a game that doesn't tell it; lines with another by start a new log event.
var lines_by: json.Buffer = .{};
var missed: i64 = 0;
/// Whether an event worth telling at once waits.
var urgent = false;
var first_event_time: u32 = 0;
var last_event_time: u32 = 0;

/// The party's state that the agent last sent, and its position member.
var now: json.Buffer = .{};
var position: json.Buffer = .{};
/// The party's state as the last result that gave now had it, which the next result's now is compared with.
var sent_now: json.Buffer = .{};
var now_tokens: [1024]json.Token = undefined;
var sent_tokens: [1024]json.Token = undefined;
/// Whether a result has gone out since the server started, and when and where the last one that said anything did.
var reported = false;
var result_time: u32 = 0;
var result_position: json.Buffer = .{};

var tokens: [max_tokens]json.Token = undefined;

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

/// Whether a log line only asks the player to pick something, such as a space to look at or a target.
/// The lines after it tell what came of it, so results leave it out.
fn isPrompt(line: []const u8) bool {
	return std.mem.find(u8, line, "Press Escape to cancel") != null or std.mem.startsWith(u8, line, "\"Look: Select a space.");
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
	if (lines_by.items().len > 0) {
		out.key("by");
		out.raw(lines_by.items());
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
			const by = message.get(event, "by");
			const source = if (by >= 0) rawValue(message, by) else "";
			var line: c_int = 0;

			if (line_count > 0 and !std.mem.eql(u8, source, lines_by.items()))
				closeLines();
			lines_by.clear();
			lines_by.append(source);
			while (message.element(event_lines, line) >= 0) : (line += 1) {
				const text = rawValue(message, message.element(event_lines, line));
				if (!isPrompt(text))
					addLine(text, time);
			}
		} else if (message.equals(message.get(event, "by"), "player") and
			(message.equals(message.get(event, "kind"), "dialog") or message.equals(message.get(event, "kind"), "conversation")))
		{
			// The player answers what their own input brought up, so its buttons or options would only fill the result.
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
	// While the party walks about with nothing else happening, now and then a result says where it is.
	return now.length > 0 and running == true and !std.mem.eql(u8, position.items(), result_position.items()) and
		time -% result_time >= place_interval;
}

/// Appends now with only the members that changed since the last result's now, and null for one that went away,
/// such as the enemies after a fight; it leaves now out when nothing changed. The first result gives all of it.
fn appendNowChanges(text: *json.Buffer) void {
	var current: json.Json = undefined;
	var previous: json.Json = undefined;
	var changes: json.Buffer = .{};
	defer changes.free();

	if (current.parse(now.items(), &now_tokens) < 0 or current.typeOf(0) != .object) {
		text.append(",\"now\":");
		text.append(now.items());
		return;
	}
	const compared = previous.parse(sent_now.items(), &sent_tokens) >= 0 and previous.typeOf(0) == .object;
	var member: c_int = 1;
	for (0..@intCast(current.tokens[0].size)) |_| {
		const value = member + 1;
		const key = current.tokens[@intCast(member)];
		const before = if (compared) previous.get(0, current.text[@intCast(key.start)..@intCast(key.end)]) else -1;

		if (before < 0 or !std.mem.eql(u8, rawValue(&previous, before), rawValue(&current, value))) {
			if (changes.length > 0)
				changes.append(",");
			changes.append(rawValue(&current, member));
			changes.append(":");
			changes.append(rawValue(&current, value));
		}
		member = current.tokens[@intCast(value)].next;
	}
	if (compared) {
		member = 1;
		for (0..@intCast(previous.tokens[0].size)) |_| {
			const key = previous.tokens[@intCast(member)];
			if (current.get(0, previous.text[@intCast(key.start)..@intCast(key.end)]) < 0) {
				if (changes.length > 0)
					changes.append(",");
				changes.append(rawValue(&previous, member));
				changes.append(":null");
			}
			member = previous.tokens[@intCast(member + 1)].next;
		}
	}
	if (changes.length > 0) {
		text.append(",\"now\":{");
		text.append(changes.items());
		text.append("}");
	}
}

/// Answers the waiting call: the events, and the party's state with them, or after a
/// wait with nothing to report, an empty list of events alone.
fn respond(time: u32) void {
	var text: json.Buffer = .{};
	defer text.free();

	closeLines();
	const telling = event_count > 0 or !reported or due(time);
	text.append("{\"events\":[");
	text.append(events.items());
	text.append("]");
	if (missed > 0) {
		var number: [48]u8 = undefined;
		text.append(std.fmt.bufPrint(&number, ",\"missed_events\":{d}", .{missed}) catch unreachable);
	}
	if (telling and now.length > 0) {
		appendNowChanges(&text);
		sent_now.clear();
		sent_now.append(now.items());
	}
	text.append("}");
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

fn sendResult(text: []const u8, is_error: bool) void {
	var message: json.Buffer = .{};
	defer message.free();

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
