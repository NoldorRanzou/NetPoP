/*
NetPoP: addresses that can't enter the rooms of this computer. They are in bans.txt, next to the program.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#include "../common.h" // fopen() with UTF-8 names
#include "net_ban.h"

#include <time.h>

#define MAX_BANS 1000
#define MAX_BLOCKS 32
#define BLOCK_MS (5 * 60 * 1000)
#define CHECK_MS 3000

static char file_path[POP_MAX_PATH] = "";
static net_ban_type bans[MAX_BANS];
static int ban_count = 0;
static char last_contents[64 * 1024];
static size_t last_size = 0;
static Uint32 check_time = 0;
static struct { uint32_t address; Uint32 time; } blocks[MAX_BLOCKS];
static int next_block = 0;

bool net_ban_read_address(const char* text, uint32_t* address) {
	unsigned int n[4];
	char rest;
	if (sscanf(text, "%3u.%3u.%3u.%3u%c", &n[0], &n[1], &n[2], &n[3], &rest) != 4) return false;
	byte bytes[4];
	for (int i = 0; i < 4; ++i) {
		if (n[i] > 255) return false;
		bytes[i] = (byte)n[i];
	}
	memcpy(address, bytes, 4); // network order
	return true;
}

void net_ban_write_address(uint32_t address, char* text, int size) {
	byte n[4];
	memcpy(n, &address, 4);
	snprintf(text, size, "%d.%d.%d.%d", n[0], n[1], n[2], n[3]);
}

static int find(uint32_t address) {
	for (int i = 0; i < ban_count; ++i) {
		if (bans[i].address == address) return i;
	}
	return -1;
}

static bool insert(uint32_t address, const char* name) {
	if (find(address) >= 0) return true;
	if (ban_count == MAX_BANS) return false;
	net_ban_type* ban = &bans[ban_count++];
	ban->address = address;
	snprintf(ban->name, sizeof(ban->name), "%s", name);
	return true;
}

static void read_file(void) {
	static char contents[sizeof(last_contents)];
	size_t size = 0;
	FILE* file = fopen(file_path, "rb");
	if (file != NULL) {
		size = fread(contents, 1, sizeof(contents) - 1, file);
		fclose(file);
	}
	if (size == last_size && memcmp(contents, last_contents, size) == 0) return;
	memcpy(last_contents, contents, size);
	last_size = size;
	contents[size] = '\0';
	ban_count = 0;
	for (char* line = strtok(contents, "\r\n"); line != NULL; line = strtok(NULL, "\r\n")) {
		char ip[32], name[NET_NAME_SIZE] = "";
		uint32_t address;
		if (line[0] == '#') continue;
		int fields = sscanf(line, "%31s %31[^\n]", ip, name);
		if (fields >= 1 && net_ban_read_address(ip, &address)) insert(address, name);
	}
}

static bool write_file(void) {
	if (file_path[0] == '\0') return false;
	FILE* file = fopen(file_path, "wb");
	if (file == NULL) return false;
	fprintf(file, "# NetPoP: these addresses can't enter the rooms of this computer. One in each line, and then the name.\r\n");
	for (int i = 0; i < ban_count; ++i) {
		char ip[20];
		net_ban_write_address(bans[i].address, ip, sizeof(ip));
		fprintf(file, "%s %s\r\n", ip, bans[i].name);
	}
	bool ok = fclose(file) == 0;
	read_file();
	return ok;
}

void net_ban_open(const char* path) {
	snprintf(file_path, sizeof(file_path), "%s", path);
	ban_count = 0;
	last_size = 0;
	read_file();
}

void net_ban_update(void) {
	if (file_path[0] == '\0' || SDL_GetTicks() - check_time < CHECK_MS) return;
	check_time = SDL_GetTicks();
	read_file();
}

bool net_ban_has(uint32_t address) {
	return find(address) >= 0;
}

bool net_ban_add(uint32_t address, const char* name) {
	return insert(address, name) && write_file();
}

bool net_ban_remove(uint32_t address) {
	int index = find(address);
	if (index < 0) return false;
	memmove(&bans[index], &bans[index + 1], (size_t)(ban_count - index - 1) * sizeof(bans[0]));
	--ban_count;
	write_file();
	return true;
}

int net_ban_count(void) {
	return ban_count;
}

const net_ban_type* net_ban_get(int index) {
	return &bans[index];
}

void net_ban_block(uint32_t address) {
	blocks[next_block].address = address;
	blocks[next_block].time = MAX(SDL_GetTicks(), 1);
	next_block = (next_block + 1) % MAX_BLOCKS;
}

bool net_ban_is_blocked(uint32_t address) {
	for (int i = 0; i < MAX_BLOCKS; ++i) {
		if (blocks[i].time != 0 && blocks[i].address == address && SDL_GetTicks() - blocks[i].time < BLOCK_MS) return true;
	}
	return false;
}
