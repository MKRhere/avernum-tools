/*
 * Which Avernum game a process runs, shared by ddraw.dll and the agent, which
 * both run inside the game.
 */
#ifndef GAMES_H
#define GAMES_H

/* The games the tools support. */
enum game {
	GAME_UNKNOWN,
	GAME_AVERNUM_3,
	GAME_AVERNUM_5,
};

/*
 * The game whose executable this process runs, by the executable's link time
 * stamp and image size, so that a different build of a game counts as unknown.
 */
enum game identify_game(void);

#endif
