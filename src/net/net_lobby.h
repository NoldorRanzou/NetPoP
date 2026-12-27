/*
NetPoP: announces our room and finds the rooms of others.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_LOBBY_H
#define NET_LOBBY_H

#include "net_rooms.h"

struct _ENetHost;

// ---- Host ----

// Called very often while the room is open: tells the master server about it and answers the room lists.
void net_lobby_announce(struct _ENetHost* host);
// Called before closing the room.
void net_lobby_stop_announcing(struct _ENetHost* host);

// ---- Room list ----

typedef struct net_lobby_room_type {
	uint32_t host; // address, as ENet stores it
	uint16_t port;
	net_room_info_type info;
	int ping; // milliseconds, or -1 if the room hasn't answered
	// Only for net_lobby.c:
	uint32_t ping_time;
	int age; // refreshes since the last news
} net_lobby_room_type;

typedef enum net_lobby_status_type {
	NET_LOBBY_NO_MASTER,  // no address: only the local network is searched
	NET_LOBBY_BAD_MASTER, // the address was not found
	NET_LOBBY_ASKING,
	NET_LOBBY_NO_ANSWER,
	NET_LOBBY_OK,
} net_lobby_status_type;

// Starts searching. Returns false if the network is not available.
bool net_lobby_open(void);
void net_lobby_close(void);
void net_lobby_refresh(void);
// Must be called very often while the list is open. Returns true if something has changed.
bool net_lobby_update(void);
net_lobby_status_type net_lobby_get_status(void);
int net_lobby_count(void);
const net_lobby_room_type* net_lobby_get(int index);
void net_lobby_get_address(const net_lobby_room_type* room, char* text, int size);

#endif
