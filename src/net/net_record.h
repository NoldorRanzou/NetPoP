/*
NetPoP: files with recorded matches (demos).
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).

A demo contains the messages that somebody who watches the match would receive, with the moment when each one arrived.
Most of them are almost the same as the previous one of the same player, so only the differences are saved.
*/
#ifndef NET_RECORD_H
#define NET_RECORD_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "net_cli.h"

#define NET_RECORD_SLOTS 16
#define NET_RECORD_MAX_SIZE 2400 // the longest message

// What the list of replays shows.
typedef struct net_record_info_type {
	uint8_t version;  // NET_PROTOCOL_VERSION. Only the same version can play it
	uint8_t mode;     // like in the room list: NET_GAME_* or NET_ROOM_MODE_TEAMS
	uint8_t recorder; // number of the player who has recorded it
	uint64_t date;    // seconds since 1970
	uint32_t duration; // in milliseconds. 0 = unknown, because the game was closed suddenly
	char room[NET_ROOM_SIZE];
	char player[NET_NAME_SIZE]; // the name of the recorder
} net_record_info_type;

// The last message of each slot, to save or restore only what has changed.
typedef struct net_record_codec_type {
	uint8_t last[NET_RECORD_SLOTS][NET_RECORD_MAX_SIZE];
	uint32_t time;
} net_record_codec_type;

// All of these return false if something goes wrong. For reading, that includes the end of the file.
bool net_record_write_info(FILE* file, const net_record_info_type* info);
bool net_record_write_duration(FILE* file, uint32_t duration);
bool net_record_read_info(FILE* file, net_record_info_type* info);

// Messages of the same kind should use the same slot. Those in slot 0 are saved whole.
bool net_record_write(FILE* file, net_record_codec_type* codec, uint32_t time, int slot, const uint8_t* data, int size);
bool net_record_read(FILE* file, net_record_codec_type* codec, uint32_t* time, uint8_t* data, int* size);

#endif
