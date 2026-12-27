/*
NetPoP: room list on the title screen (F2).
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_BROWSER_H
#define NET_BROWSER_H

// Called when the title starts.
void net_browser_title_started(void);

// Called on the title screen every time the keyboard is read. Returns true if the game must ignore the key.
bool net_browser_key(int key);

// The list, or a line that tells how to open it.
bool net_browser_is_shown(void);
void net_browser_draw(rect_type* drawn_rect);

#endif
