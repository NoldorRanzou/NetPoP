/*
NetPoP: spectators. They watch the game through the "camera" of any of the players.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).

A spectator is in the room, but not in the level: the local Prince is taken out of it (Kid.room = 0), nothing
is simulated for him and his position is not sent. In the modes that share the level, the spectator's copy of it is
kept up to date like everybody else's. In a race each player has their own level, so while there are spectators
the players also send the tiles and the guard of the room they are in.
*/
#ifndef NET_SPEC_H
#define NET_SPEC_H

#include "../common.h"
#include "net.h"

// Returns true if the local player is watching. It only changes between frames.
bool net_spec_active(void);
// The player we are watching, or -1.
int net_spec_get_target(void);

// ---- Called by net_game.c and net_coop.c ----

void net_spec_new_game(int level);
void net_spec_level_loaded(void);
void net_spec_tick(void); // once per frame, before net_coop_tick()
void net_spec_after_tick(void);

// ---- Called by the game ----

// Returns true if the key was for us, or if it must not do anything while watching.
bool net_spec_key(int key);

// Returns true if we are going to another level only to follow somebody (race, or any demo): there is no cutscene and nothing to report.
bool net_spec_is_jumping(void);

// Line at the top of the screen with the name of the player we are watching.
bool net_spec_shows_label(void);
void net_spec_draw_label(rect_type* drawn_rect);

#endif
