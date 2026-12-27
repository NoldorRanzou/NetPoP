/*
NetPoP: messages about rooms, used by the game and by the master server (NetPoP-Master.exe).
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).

They are single UDP datagrams, outside of ENet's connections:
- A host sends PKT_MASTER_HEARTBEAT to the master server, from the port of its room.
  The first time it gets a token in PKT_MASTER_ACK, and must repeat it:
  this way nobody can announce a room in the name of another address.
- The room list sends PKT_MASTER_QUERY to the master server, which answers PKT_SERVER_LIST.
- The room list sends PKT_ROOM_PING to each room, which answers PKT_ROOM_PONG.
Questions are padded so that no answer is longer: they are useless to flood somebody else.
*/
#ifndef NET_ROOMS_H
#define NET_ROOMS_H

#include <stdbool.h>
#include <stdint.h>

#define NET_MASTER_PORT 27000
#define NET_HEARTBEAT_MS 10000
#define NET_ROOM_TIMEOUT_MS 35000 // the master server forgets rooms that are silent for this long
#define NET_ROOMS_PACKET_MAX 1200
#define NET_PING_SIZE 200

enum {
	PKT_MASTER_HEARTBEAT = 1, // host -> master: token, room
	PKT_MASTER_ACK,           // master -> host: token, listed
	PKT_MASTER_GOODBYE,       // host -> master: token
	PKT_MASTER_QUERY,         // list -> master: nonce, index of the first room. Padded
	PKT_SERVER_LIST,          // master -> list: nonce, total, index of the first room, count, {address, port, room}
	PKT_ROOM_PING,            // list -> host: nonce. Padded
	PKT_ROOM_PONG,            // host -> list: nonce, room
};

enum { NET_SOURCE_GAME, NET_SOURCE_DEDICATED, NET_SOURCE_NUKEMNET };

typedef struct net_room_info_type { // no gaps: it is compared with memcmp()
	uint32_t id;      // random, to recognize a room that is found in two ways
	uint8_t version;  // of the protocol between players
	uint8_t mode;     // net_game_mode_type or NET_ROOM_MODE_TEAMS
	uint8_t source;   // NET_SOURCE_*
	uint8_t players, max_players;
	uint8_t spectators, max_spectators;
	uint8_t playing;  // a match is in progress
	uint32_t levels_crc;
	char name[48];    // these two are never cut in the middle of a UTF-8 letter
	char levels[32];  // file name. Empty = original levels
} net_room_info_type;

typedef struct net_rooms_packet_type {
	uint8_t data[NET_ROOMS_PACKET_MAX];
	int size;
	int pos;
	bool error; // something didn't fit or was missing
} net_rooms_packet_type;

void net_rooms_begin(net_rooms_packet_type* p, int type);
// Returns the type, or 0 if it is not one of our messages.
int net_rooms_read_type(net_rooms_packet_type* p);
void net_rooms_put_u8(net_rooms_packet_type* p, uint8_t value);
void net_rooms_put_u16(net_rooms_packet_type* p, uint16_t value);
void net_rooms_put_u32(net_rooms_packet_type* p, uint32_t value);
uint8_t net_rooms_get_u8(net_rooms_packet_type* p);
uint16_t net_rooms_get_u16(net_rooms_packet_type* p);
uint32_t net_rooms_get_u32(net_rooms_packet_type* p);
void net_rooms_put_info(net_rooms_packet_type* p, const net_room_info_type* info);
void net_rooms_get_info(net_rooms_packet_type* p, net_room_info_type* info);
void net_rooms_pad(net_rooms_packet_type* p, int size);

// Copies a text without control characters. If it is too long it gets cut.
void net_rooms_copy_text(char* dst, int size, const char* src);

// Random number that others can't guess.
uint32_t net_rooms_random(void);

#endif
