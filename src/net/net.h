/*
NetPoP: conexion entre jugadores con ENet.
Este archivo forma parte de NetPoP, basado en SDLPoP (GPL v3 o posterior).
*/
#ifndef NET_H
#define NET_H

#include <stdbool.h>
#include <stdint.h>

#define NET_MAX_PLAYERS 8
#define NET_GAME_END 16 // "nivel" que indica que se ha terminado el juego entero

// Lo que hay que saber de un jugador para dibujarlo.
typedef struct net_state_type {
	uint8_t level, room, x, y, frame, action, sword;
	int8_t direction, curr_col, curr_row;
} net_state_type;

typedef struct net_race_type {
	uint8_t level; // nivel en el que empieza
	int minutes;   // tiempo restante, como rem_min y rem_tick de SDLPoP
	int ticks;
} net_race_type;

typedef struct net_place_type {
	char name[32];
	uint8_t level;
	int place; // 1 = primero
} net_place_type;

// Abre la sala o empieza a conectar, segun net_config. No espera a que termine la conexion.
// levels_crc identifica los niveles en uso: todos los jugadores deben tener los mismos.
bool net_start(uint32_t levels_crc, char* error, int error_size);

// Atiende los mensajes pendientes sin esperar. Hay que llamarla muy a menudo.
// Devuelve true si cambio el texto de net_get_status().
bool net_update(void);

// Avisa a los demas de que nos vamos y cierra la red. Se puede llamar aunque no haya red.
void net_shutdown(void);

// Numero de este jugador (0 = anfitrion), o -1 si no esta en ninguna sala.
int net_get_my_id(void);

// Envia la posicion del jugador local. Se llama una vez por fotograma del juego.
void net_send_state(const net_state_type* state);

// Devuelve false si ese jugador no existe o lleva un rato sin enviar su posicion.
bool net_get_player(int id, net_state_type* state);

// Anfitrion: empieza una carrera para toda la sala.
void net_start_race(const net_race_type* race);

// Devuelve true si hay una carrera en marcha. Si "race" no es NULL, copia sus datos con el tiempo que queda ahora.
bool net_get_race(net_race_type* race);

// Cliente: devuelve true una sola vez por cada carrera que empieza el anfitrion.
bool net_take_race_start(void);

// Avisa de que el jugador local ha terminado un nivel (o NET_GAME_END).
void net_send_level_finished(int level);

// Devuelve true si hay un nuevo resultado para mostrar.
bool net_take_place(net_place_type* place);

// Texto corto con el estado actual, para el titulo de la ventana.
const char* net_get_status(void);

#endif
