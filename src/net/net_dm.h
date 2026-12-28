/*
NetPoP: deathmatch. Players fight against each other in a shared level.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).

The level is shared as in co-op mode (see net_coop.h), but it has no guards: their places are the spawn points.
Whoever attacks tells the others; whoever is attacked decides if the strike hits, because only they know
exactly what they were doing. The host decides when the match ends.
The game sees the nearest opponent as if it was the guard of the room. That is why the Prince draws his sword,
parries and turns around as in the original game.
*/
#ifndef NET_DM_H
#define NET_DM_H

#include "../common.h"
#include "net.h"

#define NET_DM_FIRST_EVENT 32 // event types from here on belong to this mode

#define NET_TEAM_WINNER 0x40

// Scores and match status, sent by the host now and then.
typedef struct net_dm_status_type {
	int16_t scores[NET_MAX_PLAYERS];
	int16_t team_scores[2];
	uint8_t is_over;
	uint8_t winner; // a player, NET_TEAM_WINNER + team, or 0xFF = draw
} net_dm_status_type;

// Returns true while playing a level in this mode.
bool net_dm_active(void);

// ---- Called by net_coop.c ----
void net_dm_before_level(void); // removes the guards from the level, which has just been loaded
void net_dm_level_loaded(void);
void net_dm_tick(void);
void net_dm_apply_event(const net_event_type* event);
void net_dm_fill_state(net_state_type* state);
void net_dm_get_status(net_dm_status_type* status);
void net_dm_set_status(const net_dm_status_type* status);

// ---- Called by net_spec.c ----

void net_dm_leave(void); // the local player is going to watch
void net_dm_come_back(void);

// ---- Called by net_game.c ----
void net_dm_set_paused(bool paused);
bool net_dm_take_restart(void); // host: returns true once when a new match must start

// ---- Called by the game ----

// The player asked to restart the level.
void net_dm_give_up(void);

// F7: change the team, also on the title screen. Returns true if the key was used.
bool net_dm_key(int key);
const char* net_dm_get_team_name(int team);

// The potion of shadow: swords and the traps of the floor go through the Prince, but falls still hurt.
bool net_dm_is_untouchable(void);

// Returns true if this mode has already done what the potion does.
bool net_dm_drink(int potion);

// Slow fall: in this mode its duration doesn't depend on the music.
bool net_dm_controls_feather(void);

// How to draw the local player and the others. These are types for add_objtable().
enum { NET_LOOK_SHIELD = 6, NET_LOOK_FAINT = 7, NET_LOOK_HALF = 8 };
int net_dm_get_kid_look(void);
int net_dm_get_player_look(int id, const net_state_type* state);

// Scoreboard, over the picture of the game.
bool net_dm_shows_scores(void);
void net_dm_draw_scores(rect_type* drawn_rect);

#endif
