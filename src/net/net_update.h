/*
NetPoP: automatic updates.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).

When the game starts, it asks GitHub for the newest version. If there is one, it is downloaded in the background,
and installed when the player is on the title screen and not in a room. Then the game opens again.
Dedicated servers look for it every few hours too, and install it when nobody is in the room.
*/
#ifndef NET_UPDATE_H
#define NET_UPDATE_H

#include <stdbool.h>

// Linked to the settings menu: 1 = automatic updates.
extern unsigned char net_update_enabled;

// Call once, after reading the options.
void net_update_start(void);

// Call it after the player may have changed net_update_enabled. It saves the choice.
void net_update_setting_changed(void);

// Call it often while it would be fine to close the game. If the new version is ready, it installs it and doesn't return.
void net_update_tick(void);

// Dedicated server. Call it first of all, after reading the options: the program starts itself again as another process,
// which is the one that has the room, and waits for it. So, whoever started the server doesn't notice the updates:
// the window, the task or the script that opened it are still the same. It only returns in that other process, or
// if this folder can't be updated.
void net_update_supervise_server(void);

// Dedicated server. Call it very often.
void net_update_server_tick(void);

// Dedicated server: the command of its console. The choice is saved.
void net_update_turn_on(bool on);

// What to show on the title screen, or "".
const char* net_update_get_text(void);

#endif
