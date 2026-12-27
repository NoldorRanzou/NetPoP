/*
NetPoP: opciones de arranque relacionadas con la red.
Este archivo forma parte de NetPoP, basado en SDLPoP (GPL v3 o posterior).
*/
#ifndef NET_CLI_H
#define NET_CLI_H

#include <stdbool.h>
#include <stdint.h>

#define NET_DEFAULT_PORT 27015
#define NET_NAME_SIZE 32      // incluye el cero final
#define NET_ROOM_SIZE 48      // incluye el cero final
#define NET_HOSTNAME_SIZE 128 // incluye el cero final
#define NET_PATH_SIZE 200     // incluye el cero final

typedef enum net_mode_type {
	NET_MODE_OFF,    // juego normal, sin red
	NET_MODE_HOST,   // -host
	NET_MODE_CLIENT, // -connect
} net_mode_type;

typedef struct net_config_type {
	net_mode_type mode;
	uint16_t port;
	char address[NET_HOSTNAME_SIZE]; // solo con -connect
	char player_name[NET_NAME_SIZE];
	char room_name[NET_ROOM_SIZE];
	char levelset_path[NET_PATH_SIZE]; // vacio = niveles originales
} net_config_type;

extern net_config_type net_config;

// Lee las opciones de NetPoP y las QUITA de argv, para que SDLPoP no las confunda con las suyas
// (por ejemplo, SDLPoP entiende cualquier opcion que empiece por "-h" como "-help").
// Devuelve false si hay un error, y escribe la explicacion en "error".
bool net_cli_parse(int* argc, char** argv, char* error, int error_size);

#endif
