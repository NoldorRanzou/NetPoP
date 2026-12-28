/*
NetPoP: fake player to test the network without having to play.
Usage: net_bot <ip:port> <name> <seconds> <room> <x> <y> <frame> <finished level or 0> [sword] [action] [direction] [row]
Joins the room, waits for the start, stands still at that spot and prints what it receives.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#include "../src/net/net.h"
#include "../src/net/net_cli.h"
#include "../src/net/net_ban.h"
#include "../src/net/net_vote.h"

// The bot has no votes and no bans: these are part of the game.
void net_vote_command(int from, const char* text) { (void)from; (void)text; }
bool net_ban_has(uint32_t address) { (void)address; return false; }
bool net_ban_is_blocked(uint32_t address) { (void)address; return false; }
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>

int main(int argc, char** argv) {
	if (argc < 9) return 2;
	char error[256] = "";
	char* options[] = {argv[0], "-connect", argv[1], "-name", argv[2], NULL};
	int count = 5;
	static net_levels_type levels;
	levels.crc = strtoul(getenv("LEVELS_CRC") ? getenv("LEVELS_CRC") : "70A84450", NULL, 16);
	if (!net_cli_parse(&count, options, error, sizeof(error)) || !net_start(&levels, error, sizeof(error))) {
		printf("%s\n", error);
		return 1;
	}
	net_state_type me = {.level = 1, .room = atoi(argv[4]), .x = atoi(argv[5]), .y = atoi(argv[6]), .frame = atoi(argv[7]),
		.sword = argc > 9 ? atoi(argv[9]) : 0, .action = argc > 10 ? atoi(argv[10]) : 0,
		.direction = argc > 11 ? atoi(argv[11]) : 0, .curr_row = argc > 12 ? atoi(argv[12]) : 0};
	bool racing = false, reported = false, seen[NET_MAX_PLAYERS] = {0};
	for (int i = 0; i < atoi(argv[3]) * 12; ++i) {
		net_update();
		if (net_take_race_start()) {
			net_race_type race;
			net_get_race(&race);
			printf("BOT start: level %d, clock %d:%d\n", race.level, race.minutes, race.ticks);
			me.level = race.level;
			racing = true;
		}
		if (racing) net_send_state(&me);
		if (racing && !reported && i > 24 && atoi(argv[8]) != 0) {
			net_send_level_finished(atoi(argv[8]));
			reported = true;
		}
		for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
			net_state_type s;
			if (net_get_player(id, &s) && !seen[id]) {
				seen[id] = true;
				printf("BOT sees player %d: level %d room %d x %d y %d frame %d direction %d row %d\n", id, s.level, s.room, s.x, s.y, s.frame, s.direction, s.curr_row);
			}
		}
		net_place_type p;
		while (net_take_place(&p)) printf("BOT result: %s level %d place %d\n", p.name, p.level, p.place);
		fflush(stdout);
		Sleep(83);
	}
	net_shutdown();
	return 0;
}
