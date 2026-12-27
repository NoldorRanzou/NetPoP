/*
NetPoP master server: keeps the list of open rooms. It doesn't take part in the matches.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).

Usage: NetPoP-Master.exe [-port <port>]
See src/net/net_rooms.h for the messages.
*/
#include <enet/enet.h>

#include "../net/net_rooms.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_ROOMS 512
#define MAX_ROOMS_PER_ADDRESS 16
#define ROOM_MAX_BYTES 110 // of a room in PKT_SERVER_LIST

typedef struct room_type {
	ENetAddress address;
	enet_uint32 last_time;
	net_room_info_type info;
} room_type;

static ENetSocket sock = ENET_SOCKET_NULL;
static room_type rooms[MAX_ROOMS];
static int room_count = 0;
static uint64_t secret[2];

static void print_room(const char* what, const room_type* room) {
	char ip[64] = "?";
	char when[32];
	time_t now = time(NULL);
	enet_address_get_host_ip(&room->address, ip, sizeof(ip));
	strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", localtime(&now));
	printf("%s  %-7s %s:%d  \"%s\"  (%d rooms)\n", when, what, ip, room->address.port, room->info.name, room_count);
	fflush(stdout);
}

// SipHash-2-4 of the address: only we can calculate it, so we don't need to remember the tokens.
static uint32_t get_token(const ENetAddress* address) {
#define ROTATE(x, n) ((x) << (n) | (x) >> (64 - (n)))
#define ROUND \
	v0 += v1; v1 = ROTATE(v1, 13); v1 ^= v0; v0 = ROTATE(v0, 32); \
	v2 += v3; v3 = ROTATE(v3, 16); v3 ^= v2; \
	v0 += v3; v3 = ROTATE(v3, 21); v3 ^= v0; \
	v2 += v1; v1 = ROTATE(v1, 17); v1 ^= v2; v2 = ROTATE(v2, 32);
	uint64_t v0 = secret[0] ^ 0x736F6D6570736575u, v1 = secret[1] ^ 0x646F72616E646F6Du;
	uint64_t v2 = secret[0] ^ 0x6C7967656E657261u, v3 = secret[1] ^ 0x7465646279746573u;
	uint64_t block = (uint64_t)6 << 56 | (uint64_t)address->port << 32 | address->host;
	v3 ^= block; ROUND ROUND v0 ^= block;
	v2 ^= 0xFF; ROUND ROUND ROUND ROUND
	uint64_t result = v0 ^ v1 ^ v2 ^ v3;
	uint32_t token = (uint32_t)(result ^ result >> 32);
	return token != 0 ? token : 1; // 0 = the host doesn't have one yet
}

static void send_packet(const ENetAddress* to, net_rooms_packet_type* p) {
	if (p->error) return;
	ENetBuffer buffer = {.data = p->data, .dataLength = (size_t)p->size};
	enet_socket_send(sock, to, &buffer, 1);
}

static int find_room(const ENetAddress* address) {
	for (int i = 0; i < room_count; ++i) {
		if (rooms[i].address.host == address->host && rooms[i].address.port == address->port) return i;
	}
	return -1;
}

static void remove_room(int index, const char* what) {
	room_type room = rooms[index];
	memmove(&rooms[index], &rooms[index + 1], (size_t)(--room_count - index) * sizeof(rooms[0]));
	print_room(what, &room);
}

static bool add_room(const ENetAddress* from, const net_room_info_type* info) {
	int index = find_room(from);
	if (index < 0) {
		int same_address = 0;
		for (int i = 0; i < room_count; ++i) same_address += rooms[i].address.host == from->host;
		if (room_count == MAX_ROOMS || same_address >= MAX_ROOMS_PER_ADDRESS) return false;
		index = room_count++;
		rooms[index].address = *from;
		rooms[index].info = *info;
		print_room("opened", &rooms[index]);
	}
	rooms[index].info = *info;
	rooms[index].last_time = enet_time_get();
	return true;
}

static void send_list(const ENetAddress* to, uint32_t nonce, int first) {
	net_rooms_packet_type out;
	net_rooms_begin(&out, PKT_SERVER_LIST);
	if (first > room_count) first = room_count;
	net_rooms_put_u32(&out, nonce);
	net_rooms_put_u16(&out, (uint16_t)room_count);
	net_rooms_put_u16(&out, (uint16_t)first);
	int count_pos = out.size;
	net_rooms_put_u8(&out, 0);
	for (int i = first; i < room_count && out.size + ROOM_MAX_BYTES <= NET_ROOMS_PACKET_MAX; ++i) {
		const uint8_t* ip = (const uint8_t*)&rooms[i].address.host; // already in network order
		for (int j = 0; j < 4; ++j) net_rooms_put_u8(&out, ip[j]);
		net_rooms_put_u16(&out, rooms[i].address.port);
		net_rooms_put_info(&out, &rooms[i].info);
		++out.data[count_pos];
	}
	send_packet(to, &out);
}

static void handle_packet(const ENetAddress* from, net_rooms_packet_type* in) {
	net_rooms_packet_type out;
	int type = net_rooms_read_type(in);
	if (type == PKT_MASTER_HEARTBEAT) {
		net_room_info_type info;
		uint32_t token = net_rooms_get_u32(in);
		net_rooms_get_info(in, &info);
		if (in->error) return;
		uint32_t right_token = get_token(from);
		bool listed = token == right_token && add_room(from, &info);
		net_rooms_begin(&out, PKT_MASTER_ACK);
		net_rooms_put_u32(&out, right_token);
		net_rooms_put_u8(&out, listed);
		send_packet(from, &out);
	} else if (type == PKT_MASTER_GOODBYE) {
		uint32_t token = net_rooms_get_u32(in);
		int index = find_room(from);
		if (!in->error && token == get_token(from) && index >= 0) remove_room(index, "closed");
	} else if (type == PKT_MASTER_QUERY) {
		uint32_t nonce = net_rooms_get_u32(in);
		int first = net_rooms_get_u16(in);
		if (!in->error && in->size == NET_ROOMS_PACKET_MAX) send_list(from, nonce, first);
	}
}

int main(int argc, char* argv[]) {
	int port = NET_MASTER_PORT;
	if (argc == 3 && strcmp(argv[1], "-port") == 0) port = atoi(argv[2]);
	if ((argc != 1 && argc != 3) || port < 1 || port > 65535 || (argc == 3 && strcmp(argv[1], "-port") != 0)) {
		fprintf(stderr, "Usage: NetPoP-Master [-port <1 to 65535>]\n");
		return 1;
	}
	if (enet_initialize() != 0) {
		fprintf(stderr, "Could not start the network.\n");
		return 1;
	}
	for (int i = 0; i < 2; ++i) secret[i] = (uint64_t)net_rooms_random() << 32 | net_rooms_random();

	ENetAddress address = {.host = ENET_HOST_ANY, .port = (enet_uint16)port};
	sock = enet_socket_create(ENET_SOCKET_TYPE_DATAGRAM);
	if (sock == ENET_SOCKET_NULL || enet_socket_bind(sock, &address) < 0) {
		fprintf(stderr, "Could not open port %d. Another program may be using it.\n", port);
		return 1;
	}
	enet_socket_set_option(sock, ENET_SOCKOPT_NONBLOCK, 1);
	enet_socket_set_option(sock, ENET_SOCKOPT_RCVBUF, 256 * 1024);
	printf("NetPoP master server on UDP port %d. Press Ctrl+C to close it.\n", port);
	fflush(stdout);

	for (;;) {
		enet_uint32 condition = ENET_SOCKET_WAIT_RECEIVE;
		if (enet_socket_wait(sock, &condition, 1000) == 0 && (condition & ENET_SOCKET_WAIT_RECEIVE)) {
			for (int i = 0; i < 256; ++i) {
				ENetAddress from;
				net_rooms_packet_type in = {0};
				ENetBuffer buffer = {.data = in.data, .dataLength = sizeof(in.data)};
				in.size = enet_socket_receive(sock, &from, &buffer, 1);
				if (in.size == 0) break;
				if (in.size > 0) handle_packet(&from, &in);
			}
		}
		for (int i = room_count - 1; i >= 0; --i) {
			if (enet_time_get() - rooms[i].last_time > NET_ROOM_TIMEOUT_MS) remove_room(i, "lost");
		}
	}
}
