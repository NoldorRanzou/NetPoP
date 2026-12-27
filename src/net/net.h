/*
NetPoP: connection between players, using ENet.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_H
#define NET_H

#include <stdbool.h>
#include <stdint.h>

#define NET_MAX_PLAYERS 8
#define NET_MAX_COOP_PLAYERS 4
#define NET_GAME_END 16 // "level" number that means the whole game was finished

// The guard of a room, sent by the player who simulates it (co-op only).
typedef struct net_guard_type {
	uint8_t charid, x, y, frame, action, sword, repeat;
	int8_t direction, curr_col, curr_row, fall_x, fall_y;
	bool alive;
	uint8_t hp, max_hp, color, skill;
	uint16_t seq;
} net_guard_type;

// What we need to know about a player to draw them.
typedef struct net_state_type {
	uint8_t level, room, x, y, frame, action, sword;
	int8_t direction, curr_col, curr_row;
	bool alive;
	uint8_t tick; // changes in every game frame
	bool has_guard; // this player simulates the guard of the room
	net_guard_type guard;
} net_state_type;

// Something a player did to the shared level (co-op only). net_coop.c defines the types.
#define NET_EVENT_DATA_SIZE 8
typedef struct net_event_type {
	uint8_t player, level, type;
	uint8_t data[NET_EVENT_DATA_SIZE];
} net_event_type;

// The whole shared level as the host has it (co-op only).
#define NET_SNAPSHOT_MAX 2048
typedef struct net_snapshot_type {
	uint8_t level;
	uint16_t size;
	uint8_t data[NET_SNAPSHOT_MAX];
} net_snapshot_type;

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

// Oldest guard position of that player that was not used yet. Returns false if there is none.
bool net_take_guard(int id, net_guard_type* guard);

// Name of a player, or an empty text.
const char* net_get_player_name(int id);

// Returns true if this room plays the campaign together. Only valid while net_get_race() returns true.
bool net_is_coop(void);

// Co-op: sends an event to all other players. They receive it in order and only once.
void net_send_event(const net_event_type* event);

// Co-op: returns the next event of this level. Events of earlier levels are dropped, those of later levels wait.
bool net_take_event(int level, net_event_type* event);

// Co-op, host: sends the shared level to the others.
void net_send_snapshot(const net_snapshot_type* snapshot);

// Co-op, client: returns true if there is a new snapshot which already includes everything we did.
bool net_take_snapshot(net_snapshot_type* snapshot);

// Co-op: the game stops for everyone while somebody has it paused.
void net_set_paused(bool paused);

// Returns the number of another player who has paused the game, or -1.
int net_get_paused_player(void);

// Changes the level where latecomers start.
void net_set_race_level(int level);

// Forgets the current race: the game has ended for this player.
void net_end_race(void);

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
