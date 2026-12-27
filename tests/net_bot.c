/*
NetPoP: jugador falso para probar la red sin tener que jugar.
Uso: net_bot <ip:puerto> <nombre> <segundos> <habitacion> <x> <y> <fotograma> <nivel terminado o 0> [espada] [accion] [direccion] [fila]
Entra en la sala, espera la salida, se queda quieto en ese punto y muestra lo que recibe.
Este archivo forma parte de NetPoP, basado en SDLPoP (GPL v3 o posterior).
*/
#include "../src/net/net.h"
#include "../src/net/net_cli.h"
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>

int main(int argc, char** argv) {
	if (argc < 9) return 2;
	char error[256] = "";
	char* options[] = {argv[0], "-connect", argv[1], "-name", argv[2], NULL};
	int count = 5;
	unsigned crc = strtoul(getenv("LEVELS_CRC") ? getenv("LEVELS_CRC") : "70A84450", NULL, 16);
	if (!net_cli_parse(&count, options, error, sizeof(error)) || !net_start(crc, error, sizeof(error))) {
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
			printf("BOT salida: nivel %d, reloj %d:%d\n", race.level, race.minutes, race.ticks);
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
				printf("BOT ve al jugador %d: nivel %d habitacion %d x %d y %d fotograma %d direccion %d fila %d\n", id, s.level, s.room, s.x, s.y, s.frame, s.direction, s.curr_row);
			}
		}
		net_place_type p;
		while (net_take_place(&p)) printf("BOT resultado: %s nivel %d puesto %d\n", p.name, p.level, p.place);
		fflush(stdout);
		Sleep(83);
	}
	net_shutdown();
	return 0;
}
