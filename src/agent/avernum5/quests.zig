//! quests: the party's current quests, as the game's quest list shows them
//! (0x41C17D), with the texts it shows for the one selected (0x41C691).

const core = @import("root");
const game = @import("game.zig");

/// Each quest's state: 0 not given, 1 or 2 current, 3 completed, 4 given up
/// on; scripts move a quest on with the game's routine (0x407FD0).
const states: *const volatile [quest_count]u8 = @ptrFromInt(0x161DD0C);
const quest_count = 250;
const current_first = 1;
const current_last = 2;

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
		const state = states[quest];
		if (state < current_first or state > current_last)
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
