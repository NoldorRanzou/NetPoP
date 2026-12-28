/*
NetPoP: votes and other commands that are written in the chat, like !map, and in the window of the dedicated server.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#ifndef NET_VOTE_H
#define NET_VOTE_H

#include "net.h"

// Host: player number "from" has written "text", which starts with "!". Those of the host don't need a vote.
void net_vote_command(int from, const char* text);

// Host: counts the votes, and reads what is written in the window of the server. Called all the time.
void net_vote_update(void);

// Dedicated server: starts to read what is written in its window.
void net_vote_open_console(void);

#endif
