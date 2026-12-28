/*
NetPoP: gamepad in the online screens, in the table of points and in the replays.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_PAD_H
#define NET_PAD_H

#include <stdbool.h>
#include <SDL2/SDL.h>

// Returns true if the event was used here, so the game must ignore it.
bool net_pad_event(const SDL_Event* event);
// Called all the time: a direction that is held down goes on in the lists.
void net_pad_update(void);

bool net_pad_is_connected(void);
// The last thing that was pressed is on the gamepad: the screens show its buttons.
bool net_pad_is_used(void);

#endif
