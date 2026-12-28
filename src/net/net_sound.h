/*
NetPoP: sounds of the player we are watching, in the replays and for the spectators.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_SOUND_H
#define NET_SOUND_H

// Called once per frame, with the player that the camera follows.
void net_sound_play(int target);

// What comes next is not the continuation of what we have seen: no sounds for the difference.
void net_sound_forget(void);

#endif
