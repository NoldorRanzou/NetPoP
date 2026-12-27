/*
NetPoP: connection between players, using ENet.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_H
#define NET_H

#include <stdbool.h>
#include <stdint.h>

#define NET_MAX_PLAYERS 8
#define NET_GAME_END 16 // "level" number that means the whole game was finished

// What we need to know about a player to draw them.
typedef struct net_state_type {
	uint8_t level, room, x, y, frame, action, sword;
	int8_t direction, curr_col, curr_row;
} net_state_type;

typedef struct net_race_type {
	uint8_t level; // starting level
	int minutes;   // remaining time, like SDLPoP's rem_min and rem_tick
	int ticks;
} net_race_type;

typedef struct net_place_type {
	char name[32];
	uint8_t level;
	int place; // 1 = first
} net_place_type;

// Opens the room or starts connecting, depending on net_config. Doesn't wait for the connection to complete.
// levels_crc identifies the levels in use: all players must have the same ones.
bool net_start(uint32_t levels_crc, char* error, int error_size);

// Handles pending messages without waiting. Must be called very often.
// Returns true if the text of net_get_status() has changed.
bool net_update(void);

// Tells the others that we are leaving and closes the network. Safe to call when there is no network.
void net_shutdown(void);

// This player's number (0 = host), or -1 if not in a room.
int net_get_my_id(void);

// Sends the local player's position. Called once per game frame.
void net_send_state(const net_state_type* state);

// Returns false if that player doesn't exist or hasn't sent a position for a while.
bool net_get_player(int id, net_state_type* state);

// Host: starts a race for the whole room.
void net_start_race(const net_race_type* race);

// Returns true if a race is in progress. If "race" is not NULL, copies its data with the time that is left now.
bool net_get_race(net_race_type* race);

// Client: returns true only once for each race started by the host.
bool net_take_race_start(void);

// Reports that the local player has finished a level (or NET_GAME_END).
void net_send_level_finished(int level);

// Returns true if there is a new result to show.
bool net_take_place(net_place_type* place);

// Short text with the current status, for the window title.
const char* net_get_status(void);

#endif
