/*
NetPoP: addresses that can't enter the rooms of this computer. They are in bans.txt, next to the program.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_BAN_H
#define NET_BAN_H

#include "net.h"

typedef struct net_ban_type {
	uint32_t address; // as in ENet
	char name[NET_NAME_SIZE]; // who it was
} net_ban_type;

// The file can also be edited by hand while the room is open.
void net_ban_open(const char* path);
void net_ban_update(void);

bool net_ban_has(uint32_t address);
bool net_ban_add(uint32_t address, const char* name); // false if the list is full or can't be saved
bool net_ban_remove(uint32_t address); // false if it wasn't there
int net_ban_count(void);
const net_ban_type* net_ban_get(int index);

// "203.0.113.9". Return false if it isn't an address like that.
bool net_ban_read_address(const char* text, uint32_t* address);
void net_ban_write_address(uint32_t address, char* text, int size);

// After being kicked, the address can't come back for a while. This is not saved.
void net_ban_block(uint32_t address);
bool net_ban_is_blocked(uint32_t address);

#endif
