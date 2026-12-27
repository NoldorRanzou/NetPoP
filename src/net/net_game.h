/*
NetPoP: glue between the game (SDLPoP) and the network module.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_GAME_H
#define NET_GAME_H

// Called in main(), before SDLPoP reads its options.
void net_game_parse_options(int* argc, char** argv);

// Returns true if the game was started with -host or -connect.
bool net_game_is_online(void);

// Called once, when the window and the game options are ready.
void net_game_start(void);

// Called every time the game handles the keyboard, also while paused.
void net_game_update(void);

// Called when a new game starts, after the clock has been set to its initial value.
void net_game_new_game(int level);

// Called once per frame while playing a level.
void net_game_tick(void);

// Called when the characters are drawn: adds the other players who are in the same room.
void net_game_draw_players(void);

// Called on the title screen when a key is pressed. Returns false if we must wait for the host.
bool net_game_may_start(void);

// Called when the controls are read. If the host has started the race, starts the game and doesn't return.
void net_game_check_race(void);

// Called when a level is finished, or with NET_GAME_END when the game is finished.
#define NET_GAME_END 16
void net_game_level_finished(int level);

// Opens the -levelset file, or returns NULL if that option was not used.
// It must be opened after LEVELS.DAT: the last one opened takes precedence,
// and any levels it lacks are taken from the original ones.
dat_type* net_game_open_levelset(void);

#endif
