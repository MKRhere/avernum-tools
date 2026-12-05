/* Party actions: choosing the active member, switching places and training skills. */
#include <stdio.h>

#include "avernum3.h"
#include "game.h"

#define CHARACTER_SCREEN_TRAIN 1

static struct {
	int pc;
	int other;
	int skill;
	int levels;
	int changed;
} request;

static void run_select(void)
{
	set_active_pc(request.pc);
	if (GAME_I16(SCREEN) == SCREEN_SHOP) {
		shop_build_list();
		shop_draw(0);
	}
}

static void run_switch_places(void)
{
	leave_screen();
	switch_places(request.pc);
	switch_places(request.other);
}

static void run_train(void)
{
	char message[160];
	int i;

	request.changed = 0;
	open_character_screen(CHARACTER_SCREEN_TRAIN, request.pc);
	/* Levels bought in one visit can be given back in it; leaving the screen keeps them. */
	for (i = 0; i < request.levels; i++) {
		if (!can_change_skill(request.skill, 0))
			break;
		change_skill(request.skill, 0);
		request.changed++;
	}
	close_character_screen(0);
	if (!request.changed) {
		call_failed("the skill can't be raised here: not enough skill points or gold, at its limit, or not taught here");
		return;
	}
	snprintf(message, sizeof(message), "%s raised by %d level%s to %d (%d with bonuses)%s", skill_name(request.skill),
		request.changed, request.changed == 1 ? "" : "s",
		GAME_I16((uintptr_t)creature(request.pc) + CREATURE_BASE_SKILLS + 2 * request.skill),
		GAME_I16((uintptr_t)creature(request.pc) + CREATURE_SKILLS + 2 * request.skill),
		request.changed < request.levels ? "; fewer than asked, as skill points, gold or the limit ran out" : "");
	call_note(message);
}

int party_begin(struct action *action, const char *op)
{
	int mode = GAME_I16(MODE);

	request.pc = request_int(action, "pc", -1);
	if (!check_pc(action, request.pc))
		return 0;
	if (strcmp(op, "select") == 0) {
		if (mode == MODE_COMBAT) {
			fail(action, "in combat the game chooses whose turn it is");
			return 0;
		}
		return begin_game_call(action, run_select);
	}
	if (mode == MODE_COMBAT) {
		fail(action, "not in combat");
		return 0;
	}
	if (strcmp(op, "switch_places") == 0) {
		request.other = request_int(action, "with", -1);
		if (request.other == request.pc || !check_pc(action, request.other))
			return 0;
		return begin_game_call(action, run_switch_places);
	}
	/* train */
	{
		char name[64];
		int token = json_get(action->request, 0, "skill");

		if (json_string(action->request, token, name, sizeof(name)) >= 0)
			request.skill = skill_number(name);
		else
			request.skill = json_int(action->request, token, -1);
		if (!skill_name(request.skill)) {
			fail(action, "skill must be a skill name such as \"Melee Weapons\" or its number");
			return 0;
		}
	}
	request.levels = request_int(action, "levels", 1);
	if (request.levels < 1 || request.levels > 20) {
		fail(action, "levels must be between 1 and 20");
		return 0;
	}
	if (GAME_I16(SCREEN) != SCREEN_NORMAL) {
		fail(action, "close the conversation, shop or other screen first");
		return 0;
	}
	if (!can_train_here()) {
		fail(action, "training is only possible in a training hall");
		return 0;
	}
	return begin_game_call(action, run_train);
}
