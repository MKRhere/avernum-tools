//! quests: the party's current quests, as the game's quest list shows them
//! (0x41C17D), with the texts it shows for the one selected (0x41C691).

const json = @import("common").json;
const core = @import("root");
const game = @import("game.zig");

/// Each quest's state: 0 not given, 1 or 2 current, 3 completed, 4 given up
/// on; scripts move a quest on with the game's routine (0x407FD0).
pub const states: *const volatile [quest_count]u8 = @ptrFromInt(0x161DD0C);
pub const quest_count = 250;
const current_first = 1;
const current_last = 2;

fn current(quest: usize) bool {
	return states[quest] >= current_first and states[quest] <= current_last;
}

/// The current quests' names, as the quests member of an object.
pub fn writeNames(out: *json.Writer) void {
	var buffer: game.Text = undefined;

	out.key("quests");
	out.arrayBegin();
	for (0..quest_count) |quest| {
		if (current(quest))
			out.string(game.text(names, @intCast(quest), &buffer));
	}
	out.arrayEnd();
}

/// The groups of the game's texts that hold each quest's name, its
/// description and a note, which many quests don't have.
const names = 16;
const descriptions = 17;
const notes = 18;

fn questsStep(action: *core.Action) callconv(.c) core.StepResult {
	var buffer: game.Text = undefined;

	action.out.key("quests");
	action.out.arrayBegin();
	for (0..quest_count) |quest| {
		if (!current(quest))
			continue;
		const number: i32 = @intCast(quest);
		action.out.objectBegin();
		action.out.key("name");
		action.out.string(game.text(names, number, &buffer));
		action.out.key("description");
		action.out.string(game.text(descriptions, number, &buffer));
		const note = game.text(notes, number, &buffer);
		if (note.len > 0) {
			action.out.key("note");
			action.out.string(note);
		}
		action.out.objectEnd();
	}
	action.out.arrayEnd();
	return .done;
}

pub fn beginQuests(action: *core.Action) bool {
	action.step = &questsStep;
	return true;
}
