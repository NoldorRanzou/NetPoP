/*
NetPoP: cooperative mode. All players share the same level.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).

Every game simulates the whole level. What a player does to it (stepping on a button, making a floor fall...)
is sent to the others, who repeat it in their own copy. Now and then the host sends its copy to fix differences.
Each guard is simulated by one of the players in its room; the others in that room show what that player sends.
*/
#ifndef NET_COOP_H
#define NET_COOP_H

#include "../common.h"
#include "net.h"

// Returns true while playing a level in a mode that shares it: co-op or deathmatch. All other functions do nothing if it returns false.
bool net_coop_active(void);

// Called when a level has just been loaded and the Prince is in his starting place.
void net_coop_level_loaded(void);

// Called once per frame, before and after sending the state of the local player.
void net_coop_tick(void);
void net_coop_fill_state(net_state_type* state);
void net_coop_fill_guard(net_state_type* state); // also used in a race, for the spectators
void net_coop_after_send(void);

// Called when the local player reaches the end of the game.
void net_coop_game_finished(void);

// Called instead of restarting the level (Ctrl+A). Returns false if the level must be restarted as usual.
bool net_coop_join_teammate(void);

// ---- What the local player does to the level ----

// Between quiet(true) and quiet(false) nothing is sent, because every game does the same by itself.
void net_coop_quiet(bool quiet);
void net_coop_button(int room, int tilepos, int button_type, int modifier);
void net_coop_loose_floor(int room, int tilepos, int modifier);
void net_coop_spike(int room, int tilepos);
void net_coop_chompers(int room, int row);
void net_coop_tile_changed(int room, int tilepos);
void net_coop_got_sword(void);
void net_coop_united_with_shadow(void);
void net_coop_jaffar_died(void);

// Returns true if another living player is in that room (and in that row).
bool net_coop_teammate_in_room(int room);
bool net_coop_teammate_in_row(int room, int row);

// ---- Guards ----

// The position of the guard of a room was saved or erased in level.guards_*.
void net_coop_guard_saved(int room);

// When entering a room: returns true if another player already simulates its guard.
bool net_coop_enter_room(void);

// When leaving a room: returns true if the guard has already been taken care of.
bool net_coop_leave_room(void);

// Returns true if another player simulates the guard we see.
bool net_coop_guard_is_remote(void);

// Before moving the guard: returns false if another player does it. If it returns true, the guard fights
// against the nearest player until net_coop_end_guard() is called.
bool net_coop_begin_guard(void);
void net_coop_end_guard(void);

// Returns false if this position of the guard has already been used to hurt us.
bool net_coop_guard_can_strike(void);
void net_coop_guard_was_parried(void);

// If the local player has hit a remote guard, sends the hit and returns true.
bool net_coop_send_guard_hit(void);

// ---- Used by net_spec.c ----

// The local player leaves the level to watch, or comes back to it.
void net_coop_leave_level(void);
void net_coop_come_back(bool heal);
// Shows the guard of the room, simulated by that player. -1 = by any of the players there.
void net_coop_watch_guard(int player);
void net_coop_forget_guard(void);

// ---- Used by net_dm.c ----

typedef struct net_coop_place_type {
	byte room, x;
	sbyte direction, curr_col, curr_row;
} net_coop_place_type;

void net_coop_send(int type, int size, const byte* data);
bool net_coop_is_safe_tile(int room, int col, int row);
void net_coop_place_kid(const net_coop_place_type* place);  // only changes his position
void net_coop_put_kid_at(const net_coop_place_type* place); // also enters the room
void net_coop_set_tile(int room, int tilepos, int tile, int modifier);
const level_type* net_coop_get_original_level(void);
void net_coop_show_guard(const net_guard_type* g, bool first_time);
// Watching a deathmatch: only the health at the right, where the one of the guards is. 0, 0 = nobody.
void net_coop_show_rival_hp(int hp, int max_hp);
void net_coop_remove_guard(void);

#endif
