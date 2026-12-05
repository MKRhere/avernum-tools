#include <windows.h>

#include "games.h"

/* The Windows releases that GOG sells. */
static const struct {
	enum game game;
	DWORD time_stamp;
	DWORD image_size;
} executables[] = {
	/* Avernum 3 (2002). */
	{GAME_AVERNUM_3, 0x3D894425, 0x89C000},
	/* Avernum 5 v1.0.1 (2008). */
	{GAME_AVERNUM_5, 0x47EBC19C, 0x19BA000},
};

enum game identify_game(void)
{
	BYTE *base = (BYTE *)GetModuleHandleA(NULL);
	IMAGE_NT_HEADERS *headers = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
	size_t i;

	for (i = 0; i < sizeof(executables) / sizeof(executables[0]); i++)
		if (headers->FileHeader.TimeDateStamp == executables[i].time_stamp &&
			headers->OptionalHeader.SizeOfImage == executables[i].image_size)
			return executables[i].game;
	return GAME_UNKNOWN;
}
