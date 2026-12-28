/*
NetPoP: recorded matches (demos): recording them, the list of replays and watching them.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).

If the host allows it, every match is recorded by each player's game in the folder "replays".
They are watched like a spectator does. The list also has the replays of SDLPoP, for a single player.
*/
#ifndef NET_DEMO_H
#define NET_DEMO_H

#include <stdbool.h>
#include <time.h>

#include "net_record.h"

typedef struct net_demo_file_type {
	char path[256]; // POP_MAX_PATH
	time_t date;
	bool is_demo; // false: a replay of SDLPoP
	net_record_info_type info; // only of demos
} net_demo_file_type;

// Linked to the settings menu: 1 = the players may record the matches of the rooms that we create.
extern unsigned char net_demo_enabled;

// Call once, after reading the options.
void net_demo_start(void);

// Call it after the player may have changed net_demo_enabled. It saves the choice.
void net_demo_setting_changed(void);

// Starts and stops recording. Must be called very often.
void net_demo_update(void);

// Ctrl+Tab in a room: stop recording, or start again.
void net_demo_toggle(void);

// ---- The list ----

// Reads the folder again. The newest one is the first.
void net_demo_read_list(void);
int net_demo_count(void);
const net_demo_file_type* net_demo_get(int index);
bool net_demo_delete(int index);

// Opens a replay of any kind. Returns false if it isn't possible. If it is one of SDLPoP, it doesn't return.
bool net_demo_play(const char* path, char* error, int error_size);

// ---- While watching a demo ----

// Returns true if the key was for us. No other key does anything, except Tab.
bool net_demo_key(int key);

// Returns false on the title screen that comes before.
bool net_demo_has_started(void);

// The camera: the player that was being watched before going to another moment. At the start, whoever recorded it.
void net_demo_set_followed(int id);
int net_demo_get_followed(void);
bool net_demo_moves_camera(void); // it goes from one player to another by itself
bool net_demo_hides_label(void);

// Waits while it is stopped. Returns true if it is time to go back to the list.
bool net_demo_check(void);

// Time and speed.
void net_demo_get_label(char* text, int size);

#endif
