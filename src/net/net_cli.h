/*
NetPoP: network-related command-line options.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_CLI_H
#define NET_CLI_H

#include <stdbool.h>
#include <stdint.h>

#define NET_DEFAULT_PORT 27015
#define NET_NAME_SIZE 32      // including the terminating zero
#define NET_ROOM_SIZE 48      // including the terminating zero
#define NET_HOSTNAME_SIZE 128 // including the terminating zero
#define NET_PATH_SIZE 200     // including the terminating zero

typedef enum net_mode_type {
	NET_MODE_OFF,    // normal game, no network
	NET_MODE_HOST,   // -host
	NET_MODE_CLIENT, // -connect
} net_mode_type;

typedef enum net_game_mode_type {
	NET_GAME_RACE,
	NET_GAME_COOP,
	NET_GAME_DEATHMATCH,
} net_game_mode_type;

typedef struct net_config_type {
	net_mode_type mode;
	uint16_t port;
	char address[NET_HOSTNAME_SIZE]; // only with -connect
	char player_name[NET_NAME_SIZE];
	char room_name[NET_ROOM_SIZE];
	char levelset_path[NET_PATH_SIZE]; // empty = original levels
	// Only the host's choices count:
	net_game_mode_type game_mode; // -mode
	int kills;   // -kills: a deathmatch ends when somebody gets this many
	int minutes; // -minutes: longest duration of a deathmatch
} net_config_type;

extern net_config_type net_config;

// Reads NetPoP's options and REMOVES them from argv, so SDLPoP doesn't mistake them for its own
// (for example, SDLPoP treats any option that starts with "-h" as "-help").
// Returns false if something is wrong, with an explanation in "error".
bool net_cli_parse(int* argc, char** argv, char* error, int error_size);

#endif
