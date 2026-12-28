/*
NetPoP: table of the race, with the level, the place and the wins of each player.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_RACE_H
#define NET_RACE_H

#include "../common.h"

// Tab shows it while playing. On the title screen it appears by itself after finishing the race.
bool net_race_shows_table(void);
void net_race_draw_table(rect_type* drawn_rect);

// The local player has pressed a key on the title screen.
// Returns false if it must not start a game: they have already finished, or the others are still racing.
bool net_race_may_start(void);
// Returns true if this player has finished the race in progress.
bool net_race_have_i_finished(void);
// The host has to press the key again.
bool net_race_is_asking(void);

#endif
