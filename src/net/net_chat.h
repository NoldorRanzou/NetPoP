/*
NetPoP: messages on the screen: who comes and goes, and the chat.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_CHAT_H
#define NET_CHAT_H

// Shows a line for some seconds.
void net_chat_add(const char* text, int color);

// Draws the latest messages, and the one that is being typed, on overlay_surface.
// Returns false if there is nothing to show.
bool net_chat_draw(rect_type* drawn_rect);

#endif
