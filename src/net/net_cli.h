/*
NetPoP: network-related command-line options.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_CLI_H
#define NET_CLI_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define NET_DEFAULT_PORT 27015
#define NET_DEFAULT_MASTER "bdbros.ddns.net" // the list of rooms. Its port is NET_MASTER_PORT
#define NET_NAME_SIZE 32      // including the terminating zero
#define NET_ROOM_SIZE 48      // including the terminating zero
#define NET_HOSTNAME_SIZE 128 // including the terminating zero
#define NET_MAX_MAPS 32
#define NET_MAP_LIST_SIZE 1000
#define NET_PATH_SIZE 260     // including the terminating zero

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

// Teams of a deathmatch.
typedef enum net_team_type {
	NET_TEAM_AUTO, // the host chooses the one with fewer players
	NET_TEAM_RED,
	NET_TEAM_BLUE,
} net_team_type;

typedef enum net_potions_type {
	NET_POTIONS_ALL,
	NET_POTIONS_ORIGINAL, // without strength, shield and shadow
	NET_POTIONS_HEALING,  // only healing, extra life and the one that opens the gate
	NET_POTIONS_NONE,
} net_potions_type;

// Rules of a deathmatch. The host sends them to the others when the match starts.
typedef struct net_match_type {
	int kills;       // -kills: the match ends when somebody gets this many. 0 = no limit
	int minutes;     // -minutes: longest duration. 0 = no limit
	int potion_time; // -potiontime: seconds until a potion comes back. 0 = never
	int potions;     // -potions: NET_POTIONS_*
	int health;      // -health: hit points when starting and coming back
	int respawn;     // -respawn: seconds until a dead player comes back
	int shield;      // -shield: seconds of protection after coming back
	int suicide;     // -suicide: 1 = dying alone takes one point
	int unarmed;     // -unarmed: 1 = a hit kills whoever has the sword put away, as in the original game
} net_match_type;

typedef struct net_config_type {
	net_mode_type mode;
	uint16_t port;
	char address[NET_HOSTNAME_SIZE]; // only with -connect
	char player_name[NET_NAME_SIZE];
	char room_name[NET_ROOM_SIZE];
	char levelset_path[NET_PATH_SIZE]; // empty = original levels
	int team;      // -team: NET_TEAM_*, only used in rooms with teams
	bool spectate; // -spectate: start watching instead of playing
	// Dedicated server: a host that doesn't play. Matches start and end by themselves.
	bool dedicated;      // -dedicated
	bool server_program; // this is NetPoP-Server.exe: everything goes to the console
	int video;           // -video 1: opens the window and follows the players, for streaming
	int audio;           // -audio 1
	int min_players;     // -minplayers: a match starts when there are this many
	bool show_rooms;    // -rooms: opens the room list at the start
	int updates;        // -update: 1 = look for new versions at the start and install them
	bool started_online; // -host or -connect was used
	char demo_path[256]; // a replay (.npd) to play at the start
	bool from_nukemnet; // -nukemnet: only for the room list
	char master[NET_HOSTNAME_SIZE]; // -master <address>[:<port>] or "off"
	int is_public;      // -public: 0 = the room doesn't appear in any list
	// Only the host's choices count:
	net_game_mode_type game_mode; // -mode
	int votes;            // -votes: 0 = the players can't vote with !commands in the chat
	int demos;            // -demos: 1 = the players may record the matches
	// Deathmatch: these maps are played one after the other. Names of the folder "levels", or paths, or "all".
	int map_count;
	char maps[NET_MAX_MAPS][NET_PATH_SIZE]; // -map, once for each
	char map_list[NET_MAP_LIST_SIZE];       // "maps" in netpop.cfg, only for the dedicated server
	int arena;            // -arena: which sample arena is used in deathmatch without -levelset. 1 = big, 2 = small
	int teams;            // -teams: 1 = red against blue. Only in deathmatch
	int max_players;      // -maxplayers: how many can play. In co-op, never more than 4
	int allow_spectators; // -allowspec: 0 = nobody can watch
	int max_spectators;   // -maxspec
	net_match_type match;
} net_config_type;

extern net_config_type net_config;

// Changes a rule of the next match, with the name of its option without "-". "value" is a text. With apply = false it only checks it.
typedef enum { NET_CHANGE_OK, NET_CHANGE_WRONG, NET_CHANGE_UNKNOWN } net_change_type;
net_change_type net_match_change(const char* rule, const char* value, bool apply, char* error, int error_size);

// Returns false if any rule is out of range.
bool net_match_is_valid(const net_match_type* match);

// netpop.cfg: the player's name and team, the address of the master server, the maps of the dedicated server... The options of the command line win.
// Both close the file. It can be NULL.
void net_config_load(FILE* file);
bool net_config_save(FILE* file);

// Changes only the line "updates" of the file, or adds it.
bool net_config_save_updates(const char* path);

// Reads NetPoP's options and REMOVES them from argv, so SDLPoP doesn't mistake them for its own
// (for example, SDLPoP treats any option that starts with "-h" as "-help").
// Returns false if something is wrong, with an explanation in "error".
bool net_cli_parse(int* argc, char** argv, char* error, int error_size);

#endif
