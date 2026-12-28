/*
NetPoP: glue between the game (SDLPoP) and the network module.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_GAME_H
#define NET_GAME_H

// Called in main(), before SDLPoP reads its options.
void net_game_parse_options(int* argc, char** argv);

// Returns true if we are in a room or trying to join one.
bool net_game_is_online(void);

// Returns true if the title must be shown at once, without the screen that waits for a key.
bool net_game_skips_info(void);

// Called once, when the window and the game options are ready.
void net_game_start(void);

// Room list: these can be used on the title screen. They return false if something is wrong, with an explanation in "error".
bool net_game_join(int port, char* error, int error_size); // the address is in net_config
bool net_game_create_room(int mode, const char* name, int map, char* error, int error_size);
void net_game_leave_room(void);
bool net_game_save_config(void);

// Called every time the game handles the keyboard, also while paused.
void net_game_update(void);

// Called when a new game starts, after the clock has been set to its initial value.
void net_game_new_game(int level);

// Called once per frame while playing a level.
void net_game_tick(void);

// Plays a replay of SDLPoP (.p1r). Only returns if it isn't possible, always with false.
bool net_game_play_replay(const char* path, char* error, int error_size);

// Called when the characters are drawn: adds the other players who are in the same room.
void net_game_draw_players(void);

// Called on the title screen when a key is pressed. Returns false if we must wait for the host.
bool net_game_may_start(void);

// Called when the controls are read. If the host has started the race, starts the game and doesn't return.
void net_game_check_race(void);

// Called when a level is finished, or with NET_GAME_END when the game is finished.
#define NET_GAME_END 16
void net_game_level_finished(int level);

// Called when the 60 minutes are over.
void net_game_expired(void);

// Returns true if a quicksave or quickload was requested but we are in a room: it would only change our own game.
bool net_game_block_quicksave(void);

// Co-op: while somebody has the game paused, nobody can go on.
bool net_game_save_updates(void); // only that line of netpop.cfg

void net_game_set_paused(bool paused);

// The column of the pings, the last one of both score tables.
#define PING_COLUMN_WIDTH 34
bool net_game_knows_pings(void); // false: don't draw it. In demos, and with hosts before version 0.18
void net_game_draw_ping(const rect_type* line, int id);
void net_game_wait_while_paused(void);

// Loads a level sent by the host. Returns false if we must use our own file.
bool net_game_load_host_level(int number);

// Name of any player, also our own, and a copy with only the letters that the game can show.
const char* net_game_get_name(int id);
void net_game_copy_name(char* dst, int size, const char* src);

// Draws a small square with the color of a player.
void net_game_draw_color_sample(const rect_type* rect, int player);

// Shows a notice in the bottom line. The name is shortened if it doesn't fit.
void net_game_show_message(const char* name, const char* text);

// Cheats and the options that change the game only exist outside a room.
bool net_game_cheats_enabled(void);
bool net_game_uses_copyprot(void);
extern sbyte net_game_is_offline; // for the menu, which hides some items
// Returns true if the key does nothing in a room.
bool net_game_blocks_key(int key);

// Opens the -levelset file, or returns NULL if that option was not used.
// It must be opened after LEVELS.DAT: the last one opened takes precedence,
// and any levels it lacks are taken from the original ones.
dat_type* net_game_open_levelset(void);
// Returns true if a deathmatch here would use one of the sample arenas.
bool net_game_uses_sample_arena(void);

// To choose the levels of a new room: fills the list of maps for this mode (NET_GAME_* or NET_ROOM_MODE_TEAMS), and returns the usual one.
// A map without a name: the original levels.
int net_game_find_maps_for_room(int mode);
int net_game_get_next_map(void); // while in a room

// In a room: leaves the match and shows the room. If it is the host, the match ends for all.
// Returns false if not in a room. Otherwise, it doesn't return.
bool net_game_back_to_lobby(void);

// Starts the title screen again. Doesn't return.
void net_game_show_title(void);
// Leaving would end the match of other people: ask first. The answer counts for the next key.
bool net_game_must_confirm_lobby(void);
extern bool net_game_lobby_confirmed;
// In the lobby: starts the match, or goes to the one in progress. It only returns if that is not possible now.
void net_game_play_from_lobby(void);

// Host, deathmatch: the maps that can be played. Without a cycle, the current one and those of the folder "levels".
int net_game_get_map_count(void);
void net_game_get_map(int index, char* name, int size);
void net_game_choose_map(int index); // for the next match
// Host: the match ends and another one starts, in a moment.
void net_game_restart_match(bool next_map);
void net_game_stop_server(void);

// ---- Dedicated server ----

// The keyboard of the server can only move the camera.
int net_game_filter_key(int key);

// Dedicated server: goes back to the title and starts another match after this many seconds. Doesn't return.
// In any other case it does nothing.
void net_game_end_match(int next_delay);

#endif
