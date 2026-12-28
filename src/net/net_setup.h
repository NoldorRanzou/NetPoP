/*
NetPoP: options of a room: when creating it, and between two matches.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_SETUP_H
#define NET_SETUP_H

#include <stdbool.h>

typedef enum net_setup_action_type {
	NET_SETUP_NOTHING,
	NET_SETUP_ACCEPT,
	NET_SETUP_BACK,
	NET_SETUP_TYPE_NAME, // the name of the room has to be typed
} net_setup_action_type;

// in_room: the room is open already, so only what can still be changed is shown.
void net_setup_open(bool in_room);
net_setup_action_type net_setup_key(int key);
void net_setup_draw(void);

const char* net_setup_get_name(void);
void net_setup_set_name(const char* name); // empty: the usual one

// Creates the room with the chosen options.
bool net_setup_create_room(char* error, int error_size);
// Applies the choices that wait until the screen closes.
void net_setup_close(void);

#endif
