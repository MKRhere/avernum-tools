/*
 * The names of towns, for entrances seen outdoors. The game keeps a town's
 * strings only while the party is in it, so the agent reads string 0, the
 * town's name, from the data file, where the game's loader (0x425F80) finds
 * the town: towns 0 to 199 in Town.dat and from 200 in Avernum3.dat, after a
 * header of numbers stored big-endian, the sizes of the towns before it.
 */
#include <stdio.h>
#include <string.h>

#include "avernum3.h"
#include "game.h"

#define MAX_TOWNS 400
#define TOWNS_PER_FILE 200
/* The file's header, which the loader reads into 0xC7B97C. */
#define HEADER_SIZE 0xDBEA
/* Bytes from the header's end to the first town, besides the 200 sizes at HEADER_BLOCK_SIZES. */
#define FIRST_TOWN 0xE7E0
#define HEADER_BLOCK_SIZES 0x89E
/* Five sizes for each town. */
#define HEADER_TOWN_SIZES 0xCE
/* A byte for each town: 0, 1 or 2 for 64, 48 or 32 tiles across, or 3 for a town whose terrain takes 0xF8 bytes. */
#define HEADER_SIZE_CLASSES 6
/* The town record, which the loader reads into 0xC89570, and the lengths of the town's 140 strings in it. */
#define TOWN_RECORD_SIZE 0x18F2
#define TOWN_STRING_LENGTHS 0x920
#define NAME_SIZE GAME_TEXT_SIZE(64)

static char names[MAX_TOWNS][NAME_SIZE];
static unsigned char looked_up[MAX_TOWNS];
static unsigned char header[HEADER_SIZE];

static int read_at(HANDLE file, LONGLONG offset, void *buffer, DWORD size)
{
	LARGE_INTEGER position;
	DWORD done = 0;

	position.QuadPart = offset;
	return SetFilePointerEx(file, position, NULL, FILE_BEGIN) && ReadFile(file, buffer, size, &done, NULL) && done == size;
}

static int big_endian16(const unsigned char *bytes)
{
	return (int16_t)(bytes[0] << 8 | bytes[1]);
}

static void read_name(int town, char *name, int size)
{
	/* Bytes of terrain between the town record and its strings, by size class (0x426185); 60 towns, such as Delan, are class 3. */
	static const int terrain_sizes[] = {0x4000, 0x2400, 0x1000, 0xF8};
	char folder[MAX_PATH * 3], path[MAX_PATH * 3];
	wchar_t wide[MAX_PATH * 2];
	unsigned char length, text[255];
	int index = town % TOWNS_PER_FILE, size_class, i;
	LONGLONG offset;
	HANDLE file;

	name[0] = '\0';
	/* The data folder that the game puts in front of its file names (0x425F20). */
	text_from_ansi((const void *)(uintptr_t)DATA_FOLDER, DATA_FOLDER_SIZE, folder, sizeof(folder));
	snprintf(path, sizeof(path), "%s%s", folder, town < TOWNS_PER_FILE ? "Town.dat" : "Avernum3.dat");
	text_to_wide(path, wide, sizeof(wide) / sizeof(wide[0]));
	file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return;
	if (read_at(file, 0, header, sizeof(header)) && header[HEADER_SIZE_CLASSES + index] < 4) {
		size_class = header[HEADER_SIZE_CLASSES + index];
		offset = HEADER_SIZE + FIRST_TOWN;
		for (i = 0; i < TOWNS_PER_FILE; i++)
			offset += big_endian16(header + HEADER_BLOCK_SIZES + 2 * i);
		for (i = 0; i < 5 * index; i++)
			offset += big_endian16(header + HEADER_TOWN_SIZES + 2 * i);
		if (read_at(file, offset + TOWN_STRING_LENGTHS, &length, 1) &&
			read_at(file, offset + TOWN_RECORD_SIZE + terrain_sizes[size_class], text, length))
			text_from_game(text, length, name, (size_t)size);
	}
	CloseHandle(file);
}

int town_name(int town, char *name, int size)
{
	if (town < 0 || town >= MAX_TOWNS) {
		name[0] = '\0';
		return 0;
	}
	if (!looked_up[town]) {
		read_name(town, names[town], NAME_SIZE);
		looked_up[town] = 1;
	}
	snprintf(name, (size_t)size, "%s", names[town]);
	return name[0] != '\0';
}
