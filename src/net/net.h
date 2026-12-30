/*
NetPoP: connection between players, using ENet.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_H
#define NET_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "net_cli.h"

#define NET_PROTOCOL_VERSION 12 // must change when the messages do
#define NET_MAX_SEATS 13 // in a room: 8 players, 4 spectators and the dedicated server
#define NET_VIEWER NET_MAX_SEATS // whoever is watching a demo, who was not in the room
#define NET_MAX_PLAYERS (NET_MAX_SEATS + 1)
#define NET_MAX_PLAYING 8
#define NET_MAX_COOP_PLAYERS 4
#define NET_ROOM_MODE_TEAMS 3 // in the room list, deathmatch with teams looks like one more mode
#define NET_GAME_END 16 // "level" number that means the whole game was finished

// The guard of a room, sent by the player who simulates it (co-op only).
typedef struct net_guard_type {
	uint8_t charid, x, y, frame, action, sword, repeat;
	int8_t direction, curr_col, curr_row, fall_x, fall_y;
	bool alive;
	uint8_t hp, max_hp, color, skill;
	uint16_t seq;
} net_guard_type;

// Deathmatch: what is happening to a player.
enum {
	NET_EFFECT_SHIELD = 1,   // can't be hurt
	NET_EFFECT_STRENGTH = 2, // the next hit takes two hit points
	NET_EFFECT_SHADOW = 4,   // almost invisible
	NET_EFFECT_AWAY = 8,     // paused the game: out of the arena. Only sent by versions before 0.17
};

// The levels of the host are sent to the players who have different ones.
#define NET_LEVEL_COUNT 16
#define NET_LEVEL_SIZE 2305
typedef struct net_levels_type {
	uint32_t crc;
	uint16_t sizes[NET_LEVEL_COUNT]; // 0 = this level doesn't exist
	uint8_t data[NET_LEVEL_COUNT][NET_LEVEL_SIZE];
} net_levels_type;

#define NET_ROOM_TILES 30

// What we need to know about a player to draw them.
typedef struct net_state_type {
	uint8_t level, room, x, y, frame, action, sword;
	int8_t direction, curr_col, curr_row;
	bool alive;
	uint8_t hp, max_hp;
	uint8_t effects; // NET_EFFECT_*
	uint8_t tick; // changes in every game frame
	bool has_guard; // this player simulates the guard of the room
	net_guard_type guard;
	bool has_view; // race: the tiles of the room, for the spectators and the demos
	uint8_t view_fg[NET_ROOM_TILES], view_bg[NET_ROOM_TILES];
} net_state_type;

// Something a player did to the shared level (co-op and deathmatch). net_coop.c and net_dm.c define the types.
#define NET_EVENT_DATA_SIZE 8
typedef struct net_event_type {
	uint8_t player, level, type;
	uint8_t data[NET_EVENT_DATA_SIZE];
} net_event_type;

// The whole shared level as the host has it (co-op and deathmatch).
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
	net_match_type match; // only used in deathmatch
	bool demos;    // the players may record this match. Chosen by the host
} net_race_type;

// Something to tell the player: who comes and goes, and the chat.
#define NET_CHAT_SIZE 96 // bytes, with the final zero
#define NET_MAP_NAME_SIZE 32
typedef enum net_notice_kind_type {
	NET_NOTICE_WELCOME,  // we have entered the room called "text"
	NET_NOTICE_CLOSED,   // the room no longer exists for us
	NET_NOTICE_JOINED,
	NET_NOTICE_LEFT,
	NET_NOTICE_LOST,     // left without saying goodbye
	NET_NOTICE_WATCHES,
	NET_NOTICE_PLAYS,
	NET_NOTICE_RENAMED,  // "text" is the new name
	NET_NOTICE_TEAM,
	NET_NOTICE_CHAT,
	NET_NOTICE_TEAM_CHAT,
	NET_NOTICE_MAP,      // "text" is the map that is going to be played
	NET_NOTICE_TEXT,     // "text" is all there is to say
} net_notice_kind_type;
typedef struct net_notice_type {
	net_notice_kind_type kind;
	int id; // of the player. They may have left already
	int team;
	bool spectator;
	char name[NET_NAME_SIZE];
	char text[NET_CHAT_SIZE];
} net_notice_type;

typedef struct net_place_type {
	char name[32];
	uint8_t level;
	int place; // 1 = first
} net_place_type;

// Opens the room or starts connecting, depending on net_config. Doesn't wait for the connection to complete.
// The levels must remain in memory.
bool net_start(const net_levels_type* levels, char* error, int error_size);

// The gameplay options of the host, one bit for each. They count for the whole room.
void net_set_options(uint64_t options); // before net_start()
uint64_t net_get_options(void);

// Prints an event in the console. A dedicated server also writes the time.
void net_log(const char* format, ...);

// Client: copies a level sent by the host. Returns its size, or 0 if we must use our own levels.
int net_get_host_level(int index, uint8_t* data);

// Handles pending messages without waiting. Must be called very often.
// Returns true if the text of net_get_status() has changed.
bool net_update(void);

// Tells the others that we are leaving and closes the network. Safe to call when there is no network.
void net_shutdown(void);

// Like net_shutdown(), and forgets everything about the room, so that net_start() can be used again.
void net_leave_room(void);

// Client: returns true while there is still no answer from the host.
bool net_is_connecting(void);

// Host: what others can see in the room list.
struct net_room_info_type;
void net_get_room_info(struct net_room_info_type* info);

// This player's number (0 = host), or -1 if not in a room.
int net_get_my_id(void);

// Sends the local player's position. Called once per game frame.
void net_send_state(const net_state_type* state);

// Returns false if that player doesn't exist, is a spectator, is away or hasn't sent a position for a while.
bool net_get_player(int id, net_state_type* state);

// Oldest guard position of that player that was not used yet. Returns false if there is none.
bool net_take_guard(int id, net_guard_type* guard);

// Name of a player, or an empty text.
const char* net_get_player_name(int id);

// Changes the name of the local player to the one in net_config, and tells the others.
void net_update_my_name(void);

// Returns the oldest notice that was not used yet. Returns false if there is none.
bool net_take_notice(net_notice_type* notice);

// Sends a message to everybody or only to the own team. Spectators are a team of their own.
// Returns false if there were too many in a short time.
bool net_send_chat(bool to_team, const char* text);

// Returns true if there is another player with that number, even if we don't know where they are.
bool net_player_exists(int id);

// Returns true if player 0 is a dedicated server.
bool net_host_is_dedicated(void);

// Spectators are in the room, but not in the level. They can be the local player too.
bool net_is_spectator(int id);
bool net_has_spectators(void);
// How many people play or watch now, and how many can. These include the local player, but not a dedicated server.
int net_count_players(void);
int net_count_spectators(void);
int net_get_max_players(void); // chosen by the host
int net_get_mode_max_players(int mode); // the most that a mode allows
// Host: returns true if all the players have finished the whole game (race).
bool net_have_all_finished(void);
int net_get_max_spectators(void); // chosen by the host. 0 = watching is not allowed
// The local player starts or stops watching. If there is no room, the host will undo it.
void net_set_spectator(bool spectator);

// Returns true if all players share the same level: co-op and deathmatch.
bool net_shares_level(void);
bool net_is_deathmatch(void);

// Deathmatch with teams. The host has the last word, so changes take a moment.
bool net_has_teams(void);
int net_get_team(int id); // NET_TEAM_RED or NET_TEAM_BLUE. Without teams, 0
void net_set_team(int team); // of the local player

// Shared level: sends an event to all other players. They receive it in order and only once.
void net_send_event(const net_event_type* event);

// Shared level: returns the next event of this level. Events of earlier levels are dropped, those of later levels wait.
bool net_take_event(int level, net_event_type* event);

// Shared level, host: sends the shared level to the others.
void net_send_snapshot(const net_snapshot_type* snapshot);

// Shared level, client: returns true if there is a new snapshot which already includes everything we did.
bool net_take_snapshot(net_snapshot_type* snapshot);

// Co-op: the game stops for everyone while somebody has it paused.
void net_set_paused(bool paused);

// Returns the number of another player who has paused the game, or -1.
int net_get_paused_player(void);

// Changes the level where latecomers start.
void net_set_race_level(int level);

// Forgets the current race: the game has ended for this player.
void net_end_race(void);

// Host: the race ends for the whole room, and all go back to the lobby.
void net_stop_race(void);
// Client: returns true only once after the host has done that.
bool net_take_race_stop(void);

// Host: starts a race for the whole room.
void net_start_race(const net_race_type* race);

// Returns true if a race is in progress. If "race" is not NULL, copies its data with the time that is left now.
bool net_get_race(net_race_type* race);

// Client: returns true only once for each race started by the host.
bool net_take_race_start(void);

// Reports that the local player has finished a level (or NET_GAME_END).
void net_send_level_finished(int level);

// How a player is doing in the race, and in the room.
typedef struct net_standing_type {
	int wins;       // matches won since they entered the room
	int level;      // where they are now
	int done_level; // the last one they have finished: 0 = none, NET_GAME_END = the whole game
	int done_place; // in which place
	int seconds;    // and when, since the start of the race
} net_standing_type;
// Host: the levels passed to net_start() have changed. "old" is a copy of the previous ones. The others receive the new ones.
void net_levels_changed(const net_levels_type* old);

// Deathmatch with several maps: the names of this one and the next one. Empty if there is only one.
void net_set_map(const char* name, const char* next);
const char* net_get_next_map(void);

// The local player counts too, but not a dedicated server.
bool net_is_in_room(int id);
uint32_t net_get_player_address(int id); // host only. As in ENet

// Host: a line in the chat that nobody has written. id = -1: for all.
void net_send_text(int id, const char* text);
// Host: the player has to leave the room.
void net_kick(int id, bool is_banned);

bool net_get_standing(int id, net_standing_type* standing);

// Milliseconds that a message takes to go from the host to the player and back. 0 for the host itself.
// -1 if it isn't known: just joined, a host before version 0.18, or a demo.
int net_get_ping(int id);
int net_get_team_wins(int team);

// Host: somebody has won the match. "winner" is -1 if it was a team, and "team" is 0 if it was a player.
// It doesn't count if nobody else was playing. Races are counted by net.c itself.
void net_add_win(int winner, int team);

// Returns true if there is a new result to show.
bool net_take_place(net_place_type* place);

// ---- Recorded matches (demos) ----

// Returns true if there is a match and its host lets the players record it.
bool net_allows_demos(void);

// Starts recording the current match in this file, which must be empty. "level": where the local player is now.
// It stops by itself when the match ends or another one starts. The file gets closed even if this returns false.
bool net_start_recording(FILE* file, int level);
void net_stop_recording(void);
bool net_is_recording(void);

// Enters the room of a demo to watch it. The file gets closed even if this returns false. Not while being in a room.
bool net_play_demo(FILE* file, char* error, int error_size);
bool net_is_playing_demo(void);
bool net_has_demo_ended(void);
// How fast it goes, per cent: 0 = stopped, 100 = normal.
void net_set_demo_speed(int speed);
// Goes to another moment, in milliseconds. net_take_race_start() returns true again: the game must start again there.
void net_seek_demo(uint32_t time);
// In milliseconds. The total is 0 if it is unknown.
void net_get_demo_times(uint32_t* now, uint32_t* total);
// The player who recorded it.
int net_get_demo_recorder(void);

// Short text with the current status, for the window title.
const char* net_get_status(void);

// Returns true if the last room didn't let us in because it uses another version.
bool net_was_refused_by_version(void);

#endif
