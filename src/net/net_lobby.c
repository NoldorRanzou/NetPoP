/*
NetPoP: announces our room and finds the rooms of others. See net_rooms.h for the messages.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#include <enet/enet.h>

#include "net_lobby.h"
#include "net.h"
#include "net_cli.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RESOLVE_AGAIN_MS 60000
#define CHANGE_DELAY_MS 1000  // news of the room are not sent more often than this
#define REFRESH_MS 5000
#define NO_ANSWER_MS 2500
#define MAX_AGE 2
#define LAN_PORTS 10          // the local network is searched on ports 27015 to 27024
#define MAX_ROOMS 256

static bool send_packet(ENetSocket sock, const ENetAddress* to, net_rooms_packet_type* p) {
	if (p->error) return false;
	ENetBuffer buffer = {.data = p->data, .dataLength = (size_t)p->size};
	return enet_socket_send(sock, to, &buffer, 1) > 0;
}

static bool has_master(void) {
	return net_config.master[0] != '\0' && strcmp(net_config.master, "off") != 0;
}

// May take a few seconds if there is no Internet.
static bool find_master(ENetAddress* address) {
	char name[NET_HOSTNAME_SIZE];
	snprintf(name, sizeof(name), "%s", net_config.master);
	address->port = NET_MASTER_PORT;
	char* colon = strrchr(name, ':');
	if (colon != NULL) {
		*colon = '\0';
		int port = atoi(colon + 1);
		if (port < 1 || port > 65535) return false;
		address->port = (enet_uint16)port;
	}
	return enet_address_set_host(address, name) == 0;
}

// ---- Host ----

static struct {
	bool started;
	uint32_t room_id;
	bool has_address;
	ENetAddress address;
	enet_uint32 resolve_time;
	uint32_t token;
	bool sent;
	enet_uint32 send_time;
	int unanswered;
	enum { NOT_SAID, SAID_LISTED, SAID_REFUSED, SAID_NO_ANSWER } said;
	net_room_info_type last_info;
} announcer;

static void get_room_info(net_room_info_type* info) {
	net_get_room_info(info);
	info->id = announcer.room_id;
}

static void say(int what, const char* text) {
	if ((int)announcer.said == what) return;
	announcer.said = what;
	printf("[net] %s (master server %s)\n", text, net_config.master);
	fflush(stdout);
}

static void send_heartbeat(ENetHost* host) {
	net_rooms_packet_type out;
	get_room_info(&announcer.last_info);
	net_rooms_begin(&out, PKT_MASTER_HEARTBEAT);
	net_rooms_put_u32(&out, announcer.token);
	net_rooms_put_info(&out, &announcer.last_info);
	send_packet(host->socket, &announcer.address, &out);
	announcer.sent = true;
	announcer.send_time = enet_time_get();
	++announcer.unanswered;
}

// ENet calls this for every datagram that arrives at the port of the room. Returns 1 if it was for us.
static int ENET_CALLBACK intercept(ENetHost* host, ENetEvent* event) {
	(void)event;
	net_rooms_packet_type in = {0};
	if (host->receivedDataLength > sizeof(in.data)) return 0;
	in.size = (int)host->receivedDataLength;
	memcpy(in.data, host->receivedData, host->receivedDataLength);
	int type = net_rooms_read_type(&in);
	if (type == 0) return 0;
	if (type == PKT_ROOM_PING && in.size >= NET_PING_SIZE) {
		net_room_info_type info;
		net_rooms_packet_type out;
		get_room_info(&info);
		net_rooms_begin(&out, PKT_ROOM_PONG);
		net_rooms_put_u32(&out, net_rooms_get_u32(&in));
		net_rooms_put_info(&out, &info);
		send_packet(host->socket, &host->receivedAddress, &out);
	} else if (type == PKT_MASTER_ACK && announcer.has_address &&
			host->receivedAddress.host == announcer.address.host && host->receivedAddress.port == announcer.address.port) {
		uint32_t token = net_rooms_get_u32(&in);
		bool listed = net_rooms_get_u8(&in) != 0;
		if (in.error) return 1;
		announcer.unanswered = 0;
		if (token != announcer.token) {
			announcer.token = token;
			send_heartbeat(host);
		} else if (listed) {
			say(SAID_LISTED, "This room is in the public list");
		} else {
			say(SAID_REFUSED, "The public list is full");
		}
	}
	return 1;
}

void net_lobby_announce(ENetHost* host) {
	if (!net_config.is_public) return;
	if (!announcer.started) {
		memset(&announcer, 0, sizeof(announcer));
		announcer.started = true;
		announcer.room_id = net_rooms_random();
		host->intercept = intercept;
	}
	if (!has_master()) return;
	enet_uint32 now = enet_time_get();
	// The name of the server may have got a new address.
	if (announcer.has_address && announcer.unanswered >= 6 && now - announcer.resolve_time >= RESOLVE_AGAIN_MS && !net_get_race(NULL)) announcer.has_address = false;
	if (!announcer.has_address) {
		// Looking for it can stop the game for a moment: don't do it again in the middle of a match.
		if (announcer.resolve_time != 0 && (now - announcer.resolve_time < RESOLVE_AGAIN_MS || net_get_race(NULL))) return;
		announcer.has_address = find_master(&announcer.address);
		announcer.resolve_time = enet_time_get() | 1;
		announcer.unanswered = 0;
		if (!announcer.has_address) {
			say(SAID_NO_ANSWER, "Address not found");
			return;
		}
	}
	bool must_send = !announcer.sent || now - announcer.send_time >= NET_HEARTBEAT_MS;
	if (!must_send && now - announcer.send_time >= CHANGE_DELAY_MS) {
		net_room_info_type info;
		get_room_info(&info);
		must_send = memcmp(&info, &announcer.last_info, sizeof(info)) != 0;
	}
	if (!must_send) return;
	if (announcer.unanswered >= 3) say(SAID_NO_ANSWER, "No answer");
	send_heartbeat(host);
}

void net_lobby_stop_announcing(ENetHost* host) {
	if (announcer.started && announcer.has_address) {
		net_rooms_packet_type out;
		net_rooms_begin(&out, PKT_MASTER_GOODBYE);
		net_rooms_put_u32(&out, announcer.token);
		send_packet(host->socket, &announcer.address, &out);
	}
	announcer.started = false;
}

// ---- Room list ----

static ENetSocket list_socket = ENET_SOCKET_NULL;
static net_lobby_room_type rooms[MAX_ROOMS];
static int room_count = 0;
static ENetAddress master;
static net_lobby_status_type status;
static uint32_t nonce;
static enet_uint32 refresh_time;
static bool changed;

static void ask_master(int first) {
	net_rooms_packet_type out;
	net_rooms_begin(&out, PKT_MASTER_QUERY);
	net_rooms_put_u32(&out, nonce);
	net_rooms_put_u16(&out, (uint16_t)first);
	net_rooms_pad(&out, NET_ROOMS_PACKET_MAX);
	send_packet(list_socket, &master, &out);
}

static void send_ping(uint32_t to, uint16_t port) {
	ENetAddress address = {.host = to, .port = port};
	net_rooms_packet_type out;
	net_rooms_begin(&out, PKT_ROOM_PING);
	net_rooms_put_u32(&out, nonce);
	net_rooms_pad(&out, NET_PING_SIZE);
	send_packet(list_socket, &address, &out);
}

static net_lobby_room_type* find_or_add(const net_room_info_type* info, uint32_t host, uint16_t port, bool* is_new) {
	*is_new = false;
	for (int i = 0; i < room_count; ++i) {
		if (rooms[i].info.id == info->id) return &rooms[i];
	}
	if (room_count == MAX_ROOMS) return NULL;
	net_lobby_room_type* room = &rooms[room_count++];
	memset(room, 0, sizeof(*room));
	room->host = host;
	room->port = port;
	room->ping = -1;
	*is_new = true;
	return room;
}

static void receive_list(net_rooms_packet_type* in) {
	if (net_rooms_get_u32(in) != nonce) return; // answer to an old question
	int total = net_rooms_get_u16(in);
	int first = net_rooms_get_u16(in);
	int count = net_rooms_get_u8(in);
	if (in->error) return;
	status = NET_LOBBY_OK;
	for (int i = 0; i < count; ++i) {
		uint32_t host = 0;
		uint8_t* ip = (uint8_t*)&host;
		net_room_info_type info;
		bool is_new;
		for (int j = 0; j < 4; ++j) ip[j] = net_rooms_get_u8(in);
		uint16_t port = net_rooms_get_u16(in);
		net_rooms_get_info(in, &info);
		if (in->error) return;
		// The room is on the same computer as the master server.
		if (ip[0] == 127) host = master.host;
		net_lobby_room_type* room = find_or_add(&info, host, port, &is_new);
		if (room == NULL) return;
		if (room->ping < 0) { // else, what the room itself says is newer and its address works
			room->host = host;
			room->port = port;
			room->info = info;
		}
		room->age = 0;
		if (is_new) {
			room->ping_time = enet_time_get();
			send_ping(room->host, room->port);
		}
	}
	if (count > 0 && first + count < total) ask_master(first + count);
}

static void receive_pong(const ENetAddress* from, net_rooms_packet_type* in) {
	net_room_info_type info;
	bool is_new;
	if (net_rooms_get_u32(in) != nonce) return;
	net_rooms_get_info(in, &info);
	if (in->error) return;
	net_lobby_room_type* room = find_or_add(&info, from->host, from->port, &is_new);
	if (room == NULL) return;
	// The first answer of each question counts: a room can also hear the question sent to the whole local network.
	if (is_new) room->ping_time = refresh_time;
	if (room->ping_time != 0) {
		room->ping = (int)(enet_time_get() - room->ping_time);
		room->host = from->host;
		room->port = from->port;
	}
	room->ping_time = 0;
	room->info = info;
	room->age = 0;
}

bool net_lobby_open(void) {
	if (list_socket != ENET_SOCKET_NULL) return true;
	if (enet_initialize() != 0) return false;
	list_socket = enet_socket_create(ENET_SOCKET_TYPE_DATAGRAM);
	if (list_socket == ENET_SOCKET_NULL) {
		enet_deinitialize();
		return false;
	}
	ENetAddress any = {.host = ENET_HOST_ANY, .port = 0};
	enet_socket_bind(list_socket, &any);
	enet_socket_set_option(list_socket, ENET_SOCKOPT_NONBLOCK, 1);
	enet_socket_set_option(list_socket, ENET_SOCKOPT_BROADCAST, 1);
	room_count = 0;
	status = NET_LOBBY_NO_MASTER;
	if (has_master()) status = find_master(&master) ? NET_LOBBY_ASKING : NET_LOBBY_BAD_MASTER;
	net_lobby_refresh();
	return true;
}

void net_lobby_close(void) {
	if (list_socket == ENET_SOCKET_NULL) return;
	enet_socket_destroy(list_socket);
	list_socket = ENET_SOCKET_NULL;
	enet_deinitialize();
}

void net_lobby_refresh(void) {
	if (list_socket == ENET_SOCKET_NULL) return;
	nonce = net_rooms_random();
	refresh_time = enet_time_get() | 1; // 0 = not waiting for an answer
	int kept = 0;
	for (int i = 0; i < room_count; ++i) {
		if (++rooms[i].age > MAX_AGE) continue;
		rooms[kept] = rooms[i];
		rooms[kept].ping_time = refresh_time;
		send_ping(rooms[kept].host, rooms[kept].port);
		++kept;
	}
	room_count = kept;
	if (status >= NET_LOBBY_ASKING) ask_master(0);
	for (int i = 0; i < LAN_PORTS; ++i) send_ping(ENET_HOST_BROADCAST, (uint16_t)(NET_DEFAULT_PORT + i));
	changed = true;
}

bool net_lobby_update(void) {
	if (list_socket == ENET_SOCKET_NULL) return false;
	for (int i = 0; i < 256; ++i) {
		ENetAddress from;
		net_rooms_packet_type in = {0};
		ENetBuffer buffer = {.data = in.data, .dataLength = sizeof(in.data)};
		in.size = enet_socket_receive(list_socket, &from, &buffer, 1);
		if (in.size == 0) break;
		if (in.size < 0) continue;
		int type = net_rooms_read_type(&in);
		if (type == PKT_ROOM_PONG) {
			receive_pong(&from, &in);
			changed = true;
		} else if (type == PKT_SERVER_LIST && status >= NET_LOBBY_ASKING && from.host == master.host && from.port == master.port) {
			receive_list(&in);
			changed = true;
		}
	}
	enet_uint32 elapsed = enet_time_get() - refresh_time;
	if (status == NET_LOBBY_ASKING && elapsed > NO_ANSWER_MS) {
		status = NET_LOBBY_NO_ANSWER;
		changed = true;
	}
	if (elapsed > REFRESH_MS) net_lobby_refresh();
	bool result = changed;
	changed = false;
	return result;
}

net_lobby_status_type net_lobby_get_status(void) {
	return status;
}

int net_lobby_count(void) {
	return room_count;
}

const net_lobby_room_type* net_lobby_get(int index) {
	return &rooms[index];
}

void net_lobby_get_address(const net_lobby_room_type* room, char* text, int size) {
	ENetAddress address = {.host = room->host, .port = room->port};
	if (enet_address_get_host_ip(&address, text, (size_t)size) != 0) snprintf(text, (size_t)size, "?");
}
