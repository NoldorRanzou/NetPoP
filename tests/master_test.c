/*
NetPoP: test of the master server. Run it against a NetPoP-Master that has no other rooms.
gcc -std=c99 tests/master_test.c src/net/net_rooms.c -o master_test.exe -lenet -lws2_32 -lwinmm
master_test.exe 127.0.0.1 27000
*/
#include <enet/enet.h>

#include "../src/net/net_rooms.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROOMS 18 // two more than the limit for each address

static ENetAddress master;
static int failures = 0;

static void check(bool ok, const char* what) {
	printf("%s: %s\n", ok ? "ok" : "FAILED", what);
	failures += !ok;
}

static ENetSocket open_socket(void) {
	ENetAddress any = {.host = ENET_HOST_ANY, .port = 0};
	ENetSocket sock = enet_socket_create(ENET_SOCKET_TYPE_DATAGRAM);
	enet_socket_bind(sock, &any);
	enet_socket_set_option(sock, ENET_SOCKOPT_NONBLOCK, 1);
	return sock;
}

// Sends the packet and returns the type of the answer, or 0 if there is none in 300 ms.
static int ask(ENetSocket sock, net_rooms_packet_type* p) {
	ENetBuffer buffer = {.data = p->data, .dataLength = (size_t)p->size};
	enet_socket_send(sock, &master, &buffer, 1);
	enet_uint32 condition = ENET_SOCKET_WAIT_RECEIVE;
	if (enet_socket_wait(sock, &condition, 300) != 0 || !(condition & ENET_SOCKET_WAIT_RECEIVE)) return 0;
	ENetAddress from;
	memset(p, 0, sizeof(*p));
	buffer.dataLength = sizeof(p->data);
	p->size = enet_socket_receive(sock, &from, &buffer, 1);
	return p->size > 0 ? net_rooms_read_type(p) : 0;
}

// Returns "listed", and the right token.
static bool announce(ENetSocket sock, int number, uint32_t* token) {
	net_rooms_packet_type p;
	net_room_info_type info = {.id = (uint32_t)number + 1};
	memset(info.name, 'x', sizeof(info.name) - 1); // the longest ones
	memset(info.levels, 'y', sizeof(info.levels) - 1);
	net_rooms_begin(&p, PKT_MASTER_HEARTBEAT);
	net_rooms_put_u32(&p, *token);
	net_rooms_put_info(&p, &info);
	if (ask(sock, &p) != PKT_MASTER_ACK) return false;
	*token = net_rooms_get_u32(&p);
	return net_rooms_get_u8(&p) != 0;
}

static int count_rooms(ENetSocket sock, int* packets, int* biggest) {
	int first = 0, total = 1;
	*packets = *biggest = 0;
	while (first < total) {
		net_rooms_packet_type p;
		net_rooms_begin(&p, PKT_MASTER_QUERY);
		net_rooms_put_u32(&p, 1234);
		net_rooms_put_u16(&p, (uint16_t)first);
		net_rooms_pad(&p, NET_ROOMS_PACKET_MAX);
		if (ask(sock, &p) != PKT_SERVER_LIST || net_rooms_get_u32(&p) != 1234) return -1;
		if (p.size > *biggest) *biggest = p.size;
		++*packets;
		total = net_rooms_get_u16(&p);
		if (net_rooms_get_u16(&p) != first) return -1;
		int count = net_rooms_get_u8(&p);
		for (int i = 0; i < count; ++i) {
			net_room_info_type info;
			net_rooms_get_u32(&p);
			net_rooms_get_u16(&p);
			net_rooms_get_info(&p, &info);
			if (p.error || strlen(info.name) != 47 || strlen(info.levels) != 31) return -1;
		}
		if (count == 0) break;
		first += count;
	}
	return first;
}

int main(int argc, char* argv[]) {
	if (argc != 3 || enet_initialize() != 0) return 1;
	enet_address_set_host(&master, argv[1]);
	master.port = (enet_uint16)atoi(argv[2]);
	ENetSocket sockets[ROOMS], list = open_socket();
	uint32_t tokens[ROOMS] = {0};
	int packets, biggest, listed = 0;

	check(count_rooms(list, &packets, &biggest) == 0, "the list starts empty");
	sockets[0] = open_socket();
	check(!announce(sockets[0], 0, &tokens[0]) && tokens[0] != 0, "without a token there is only a token");
	uint32_t wrong = tokens[0] + 1;
	check(!announce(sockets[0], 0, &wrong), "a wrong token is refused");
	for (int i = 0; i < ROOMS; ++i) {
		if (i > 0) {
			sockets[i] = open_socket();
			announce(sockets[i], i, &tokens[i]);
		}
		listed += announce(sockets[i], i, &tokens[i]);
	}
	check(listed == 16, "16 rooms for each address");
	int count = count_rooms(list, &packets, &biggest);
	printf("%d rooms in %d packets, the biggest one has %d bytes\n", count, packets, biggest);
	check(count == 16 && packets == 2 && biggest <= NET_ROOMS_PACKET_MAX, "the list arrives in several packets");

	net_rooms_packet_type p;
	net_rooms_begin(&p, PKT_MASTER_QUERY);
	net_rooms_put_u32(&p, 1);
	net_rooms_put_u16(&p, 0);
	check(ask(list, &p) == 0, "short questions have no answer");
	for (int i = 0; i < 20000; ++i) { // garbage, half of it with a right beginning
		net_rooms_begin(&p, rand() % 9);
		int start = i % 2 ? 0 : p.size;
		p.size = 1 + rand() % NET_ROOMS_PACKET_MAX;
		for (int j = start; j < p.size; ++j) p.data[j] = (uint8_t)rand();
		ENetBuffer buffer = {.data = p.data, .dataLength = (size_t)p.size};
		enet_socket_send(sockets[1], &master, &buffer, 1);
	}
	ENetSocket late = open_socket();
	enet_uint32 start = enet_time_get();
	while (enet_time_get() - start < 1000) {}
	check(count_rooms(late, &packets, &biggest) == 16, "garbage does nothing");

	for (int i = 0; i < ROOMS; ++i) {
		net_rooms_begin(&p, PKT_MASTER_GOODBYE);
		net_rooms_put_u32(&p, i == 0 ? tokens[0] + 1 : tokens[i]);
		ENetBuffer buffer = {.data = p.data, .dataLength = (size_t)p.size};
		enet_socket_send(sockets[i], &master, &buffer, 1);
	}
	check(count_rooms(late, &packets, &biggest) == 1, "rooms are closed only with their token");
	return failures != 0;
}
