/*
NetPoP: connection between players, using ENet.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).

The host is always player 0. After connecting, the client sends HELLO and
the host answers WELCOME, or disconnects it with one of the REASON_* codes.
*/
#include <enet/enet.h>

#include "net.h"
#include "net_cli.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define PROTOCOL_MAGIC 0x504F504Eu // "NPOP"
#define PROTOCOL_VERSION 2

enum { CHANNEL_UNRELIABLE = 0, CHANNEL_RELIABLE = 1, CHANNEL_COUNT = 2 };

enum {
	PKT_HELLO = 1,     // client -> host: magic, version, levels crc, name
	PKT_WELCOME,       // host -> client: your number, room, player list
	PKT_PLAYER_JOINED, // host -> clients: number, name
	PKT_PLAYER_LEFT,   // host -> clients: number
	PKT_STATE,         // client -> host: position. Unreliable channel
	PKT_PLAYER_STATE,  // host -> clients: number, position. Unreliable channel
	PKT_RACE_START,    // host -> clients: race number, level, remaining time
	PKT_LEVEL_DONE,    // client -> host: race number, level
	PKT_PLACE,         // host -> clients: player, level, place
};

enum {
	REASON_NONE = 0, // normal exit or connection lost
	REASON_FULL,
	REASON_VERSION,
	REASON_LEVELS,
	REASON_BAD_DATA,
};

#define HELLO_TIMEOUT_MS 5000
#define STATE_TIMEOUT_MS 2000 // after this long without news (pause, cutscene...) the player is not drawn
// Launchers such as NukemNet start all games almost at once: give the host some time.
#define CONNECT_TIMEOUT_MS 30000

typedef struct player_type {
	bool active;
	char name[NET_NAME_SIZE];
	ENetPeer* peer; // only used by the host; NULL for itself
	net_state_type state;
	bool has_state;
	enet_uint32 state_time;
	uint32_t finished_levels; // one bit per level; only used by the host
} player_type;

static ENetHost* host = NULL;
static ENetPeer* server_peer = NULL; // only used by the client
static player_type players[NET_MAX_PLAYERS];
static int my_id = -1;
static uint32_t my_levels_crc = 0;
static char room_name[NET_ROOM_SIZE];
static char status[160] = "";
static bool status_changed = false;

static struct {
	bool active;
	bool just_started; // the client hasn't reacted to the start yet
	uint8_t number;    // tells a race from the previous one
	net_race_type info;
	enet_uint32 start_time;
	int finished_count[NET_GAME_END + 1]; // only used by the host
} race;

static net_place_type places[16];
static int place_count = 0;

// ---- Status messages ----

static void set_status(const char* format, ...) {
	va_list args;
	va_start(args, format);
	vsnprintf(status, sizeof(status), format, args);
	va_end(args);
	status_changed = true;
	printf("[net] %s\n", status);
	fflush(stdout);
}

static void show_room_status(void) {
	int count = 0;
	for (int i = 0; i < NET_MAX_PLAYERS; ++i) count += players[i].active;
	const char* hint = "";
	if (!race.active) hint = (my_id == 0) ? " - Press any key to start" : " - Waiting for the host";
	set_status("%s (%d/%d)%s", room_name, count, NET_MAX_PLAYERS, hint);
}

// ---- Writing and reading packets. Numbers are always little-endian. ----

typedef struct buffer_type {
	uint8_t data[512];
	size_t size;
	size_t pos;
	bool error; // tried to read or write out of bounds
} buffer_type;

static void put_u8(buffer_type* b, uint8_t value) {
	if (b->size >= sizeof(b->data)) { b->error = true; return; }
	b->data[b->size++] = value;
}

static void put_u32(buffer_type* b, uint32_t value) {
	for (int i = 0; i < 4; ++i) put_u8(b, (uint8_t)(value >> (8 * i)));
}

static void put_text(buffer_type* b, const char* text) {
	size_t length = strlen(text);
	put_u8(b, (uint8_t)length);
	for (size_t i = 0; i < length; ++i) put_u8(b, (uint8_t)text[i]);
}

static uint8_t get_u8(buffer_type* b) {
	if (b->pos >= b->size) { b->error = true; return 0; }
	return b->data[b->pos++];
}

static uint32_t get_u32(buffer_type* b) {
	uint32_t value = 0;
	for (int i = 0; i < 4; ++i) value |= (uint32_t)get_u8(b) << (8 * i);
	return value;
}

static void get_text(buffer_type* b, char* dst, size_t dst_size) {
	size_t length = get_u8(b);
	if (length == 0 || length >= dst_size) { b->error = true; length = 0; }
	for (size_t i = 0; i < length; ++i) {
		uint8_t c = get_u8(b);
		dst[i] = (c < 32 || c == 127) ? '?' : (char)c; // no control characters
	}
	dst[length] = '\0';
}

static void send_on_channel(ENetPeer* peer, const buffer_type* b, int channel) {
	if (b->error) return;
	ENetPacket* packet = enet_packet_create(b->data, b->size, channel == CHANNEL_RELIABLE ? ENET_PACKET_FLAG_RELIABLE : 0);
	if (packet == NULL) return;
	if (enet_peer_send(peer, (enet_uint8)channel, packet) < 0) enet_packet_destroy(packet);
}

static void send_to(ENetPeer* peer, const buffer_type* b) {
	send_on_channel(peer, b, CHANNEL_RELIABLE);
}

static void send_to_others_on_channel(const buffer_type* b, int except_id, int channel) {
	for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
		if (i != except_id && players[i].active && players[i].peer != NULL) send_on_channel(players[i].peer, b, channel);
	}
}

static void send_to_others(const buffer_type* b, int except_id) {
	send_to_others_on_channel(b, except_id, CHANNEL_RELIABLE);
}

static void put_state(buffer_type* b, const net_state_type* s) {
	put_u8(b, s->level);
	put_u8(b, s->room);
	put_u8(b, s->x);
	put_u8(b, s->y);
	put_u8(b, s->frame);
	put_u8(b, s->action);
	put_u8(b, s->sword);
	put_u8(b, (uint8_t)s->direction);
	put_u8(b, (uint8_t)s->curr_col);
	put_u8(b, (uint8_t)s->curr_row);
}

// Reads a player's position. Discards it if it has impossible values, which could break the drawing code.
static void receive_state(buffer_type* b, int id) {
	net_state_type s;
	s.level = get_u8(b);
	s.room = get_u8(b);
	s.x = get_u8(b);
	s.y = get_u8(b);
	s.frame = get_u8(b);
	s.action = get_u8(b);
	s.sword = get_u8(b);
	s.direction = (int8_t)get_u8(b);
	s.curr_col = (int8_t)get_u8(b);
	s.curr_row = (int8_t)get_u8(b);
	if (b->error || id < 0 || id >= NET_MAX_PLAYERS || !players[id].active) return;
	if (s.level > 15 || s.room < 1 || s.room > 24 || s.frame > 240 || s.action > 7 || s.sword > 2) return;
	if ((s.direction != 0 && s.direction != -1) || s.curr_col < -10 || s.curr_col > 20 || s.curr_row < -1 || s.curr_row > 3) return;
	players[id].state = s;
	players[id].has_state = true;
	players[id].state_time = enet_time_get();
}

// ---- Race ----

#define TICKS_PER_MINUTE 720
#define TICKS_PER_SECOND 12

static void begin_race(uint8_t number, const net_race_type* info) {
	memset(&race, 0, sizeof(race));
	race.active = true;
	race.just_started = true;
	race.number = number;
	race.info = *info;
	race.start_time = enet_time_get();
	place_count = 0;
	for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
		players[i].finished_levels = 0;
		players[i].has_state = false;
	}
	printf("[net] Race %d starts on level %d\n", number, info->level);
}

static void put_race(buffer_type* b) {
	net_race_type now;
	net_get_race(&now);
	put_u8(b, PKT_RACE_START);
	put_u8(b, race.number);
	put_u8(b, now.level);
	put_u32(b, (uint32_t)now.minutes);
	put_u32(b, (uint32_t)now.ticks);
}

static void add_place(int id, uint8_t level, int place) {
	printf("[net] %s finished level %d in place %d\n", players[id].name, level, place);
	fflush(stdout);
	if (place_count == (int)(sizeof(places) / sizeof(places[0]))) return;
	net_place_type* p = &places[place_count++];
	memcpy(p->name, players[id].name, sizeof(p->name));
	p->level = level;
	p->place = place;
}

// The host decides the places, in the order in which the reports arrive.
static void host_level_finished(int id, uint8_t race_number, uint8_t level) {
	if (!race.active || race_number != race.number || level > NET_GAME_END) return;
	if (players[id].finished_levels & (1u << level)) return;
	players[id].finished_levels |= 1u << level;
	int place = ++race.finished_count[level];
	add_place(id, level, place);
	buffer_type out = {0};
	put_u8(&out, PKT_PLACE);
	put_u8(&out, (uint8_t)id);
	put_u8(&out, level);
	put_u8(&out, (uint8_t)place);
	send_to_others(&out, 0);
}

// ---- Host ----

static int find_player(const ENetPeer* peer) {
	for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
		if (players[i].active && players[i].peer == peer) return i;
	}
	return -1;
}

static void host_receive(ENetPeer* peer, buffer_type* in) {
	uint8_t type = get_u8(in);
	int sender = find_player(peer);
	if (sender >= 0) {
		if (type == PKT_STATE) {
			receive_state(in, sender);
			if (!players[sender].has_state) return;
			buffer_type out = {0};
			put_u8(&out, PKT_PLAYER_STATE);
			put_u8(&out, (uint8_t)sender);
			put_state(&out, &players[sender].state);
			send_to_others_on_channel(&out, sender, CHANNEL_UNRELIABLE);
		} else if (type == PKT_LEVEL_DONE) {
			uint8_t number = get_u8(in);
			uint8_t level = get_u8(in);
			if (!in->error) host_level_finished(sender, number, level);
		}
		return;
	}
	if (type != PKT_HELLO) return;

	char name[NET_NAME_SIZE];
	uint32_t magic = get_u32(in);
	uint8_t version = get_u8(in);
	if (in->error || magic != PROTOCOL_MAGIC) { enet_peer_disconnect(peer, REASON_BAD_DATA); return; }
	// Check the version first, because the rest can change between versions.
	if (version != PROTOCOL_VERSION) { enet_peer_disconnect(peer, REASON_VERSION); return; }
	uint32_t crc = get_u32(in);
	get_text(in, name, sizeof(name));
	if (in->error) { enet_peer_disconnect(peer, REASON_BAD_DATA); return; }
	if (crc != my_levels_crc) { enet_peer_disconnect(peer, REASON_LEVELS); return; }

	int id = 0;
	while (id < NET_MAX_PLAYERS && players[id].active) ++id;
	if (id == NET_MAX_PLAYERS) { enet_peer_disconnect(peer, REASON_FULL); return; }

	players[id].active = true;
	players[id].peer = peer;
	memcpy(players[id].name, name, sizeof(name));

	buffer_type out = {0};
	put_u8(&out, PKT_WELCOME);
	put_u8(&out, (uint8_t)id);
	put_text(&out, room_name);
	for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
		if (!players[i].active) continue;
		put_u8(&out, (uint8_t)i);
		put_text(&out, players[i].name);
	}
	send_to(peer, &out);

	out = (buffer_type){0};
	put_u8(&out, PKT_PLAYER_JOINED);
	put_u8(&out, (uint8_t)id);
	put_text(&out, name);
	send_to_others(&out, id);

	if (race.active) { // latecomers start right away, with the time that is left
		out = (buffer_type){0};
		put_race(&out);
		send_to(peer, &out);
	}

	printf("[net] %s joined (player %d)\n", name, id);
	show_room_status();
}

static void host_player_gone(ENetPeer* peer) {
	int id = find_player(peer);
	if (id < 0) return;
	printf("[net] %s left (player %d)\n", players[id].name, id);
	memset(&players[id], 0, sizeof(players[id]));
	buffer_type out = {0};
	put_u8(&out, PKT_PLAYER_LEFT);
	put_u8(&out, (uint8_t)id);
	send_to_others(&out, id);
	show_room_status();
}

// Drops peers that connect but never introduce themselves, so they don't take up a slot.
static void host_drop_silent_peers(void) {
	for (size_t i = 0; i < host->peerCount; ++i) {
		ENetPeer* peer = &host->peers[i];
		if (peer->state == ENET_PEER_STATE_CONNECTED && find_player(peer) < 0 &&
				enet_time_get() - (enet_uint32)(uintptr_t)peer->data > HELLO_TIMEOUT_MS) {
			enet_peer_disconnect(peer, REASON_BAD_DATA);
		}
	}
}

// ---- Client ----

static void client_send_hello(void) {
	buffer_type out = {0};
	put_u8(&out, PKT_HELLO);
	put_u32(&out, PROTOCOL_MAGIC);
	put_u8(&out, PROTOCOL_VERSION);
	put_u32(&out, my_levels_crc);
	put_text(&out, net_config.player_name);
	send_to(server_peer, &out);
}

static void client_receive(buffer_type* in) {
	uint8_t type = get_u8(in);
	if (type == PKT_WELCOME && my_id < 0) {
		player_type new_players[NET_MAX_PLAYERS] = {0};
		char new_room[NET_ROOM_SIZE];
		int id = get_u8(in);
		get_text(in, new_room, sizeof(new_room));
		while (!in->error && in->pos < in->size) {
			int i = get_u8(in);
			if (i >= NET_MAX_PLAYERS) return;
			get_text(in, new_players[i].name, sizeof(new_players[i].name));
			new_players[i].active = true;
		}
		if (in->error || id >= NET_MAX_PLAYERS || !new_players[id].active) return;
		memcpy(players, new_players, sizeof(players));
		memcpy(room_name, new_room, sizeof(room_name));
		my_id = id;
		enet_peer_timeout(server_peer, 0, 0, 0); // back to ENet's normal timeouts
		printf("[net] Connected as player %d\n", my_id);
		show_room_status();
	} else if (type == PKT_PLAYER_JOINED && my_id >= 0) {
		char name[NET_NAME_SIZE];
		int id = get_u8(in);
		get_text(in, name, sizeof(name));
		if (in->error || id >= NET_MAX_PLAYERS) return;
		memset(&players[id], 0, sizeof(players[id]));
		players[id].active = true;
		memcpy(players[id].name, name, sizeof(name));
		printf("[net] %s joined (player %d)\n", name, id);
		show_room_status();
	} else if (type == PKT_PLAYER_LEFT && my_id >= 0) {
		int id = get_u8(in);
		if (in->error || id >= NET_MAX_PLAYERS || !players[id].active) return;
		printf("[net] %s left (player %d)\n", players[id].name, id);
		memset(&players[id], 0, sizeof(players[id]));
		show_room_status();
	} else if (type == PKT_PLAYER_STATE && my_id >= 0) {
		int id = get_u8(in);
		if (id != my_id) receive_state(in, id);
	} else if (type == PKT_RACE_START && my_id >= 0) {
		net_race_type info;
		uint8_t number = get_u8(in);
		info.level = get_u8(in);
		info.minutes = (int)get_u32(in);
		info.ticks = (int)get_u32(in);
		if (in->error || info.level < 1 || info.level > 15 || info.minutes > 32767 || info.minutes < -32768 ||
			info.ticks < 0 || info.ticks >= TICKS_PER_MINUTE) return;
		begin_race(number, &info);
		show_room_status();
	} else if (type == PKT_PLACE && my_id >= 0) {
		int id = get_u8(in);
		uint8_t level = get_u8(in);
		int place = get_u8(in);
		if (in->error || id >= NET_MAX_PLAYERS || !players[id].active || level > NET_GAME_END) return;
		add_place(id, level, place);
	}
}

static void client_disconnected(uint32_t reason) {
	bool was_in_room = my_id >= 0;
	server_peer = NULL;
	my_id = -1;
	memset(players, 0, sizeof(players));
	memset(&race, 0, sizeof(race));
	switch (reason) {
		case REASON_FULL:     set_status("Could not join: the room is full"); break;
		case REASON_VERSION:  set_status("Could not join: the host uses a different version of NetPoP"); break;
		case REASON_LEVELS:   set_status("Could not join: the host uses different levels"); break;
		case REASON_BAD_DATA: set_status("Could not join: the host refused the connection"); break;
		default:
			if (was_in_room) set_status("Disconnected from the host");
			else set_status("No answer from %s:%d", net_config.address, net_config.port);
			break;
	}
}

// ---- Public functions ----

bool net_start(uint32_t levels_crc, char* error, int error_size) {
	if (net_config.mode == NET_MODE_OFF) return true;
	my_levels_crc = levels_crc;

	if (enet_initialize() != 0) {
		snprintf(error, error_size, "Could not start the network.");
		return false;
	}

	ENetAddress address = {0};
	address.port = net_config.port;

	if (net_config.mode == NET_MODE_HOST) {
		address.host = ENET_HOST_ANY;
		// The host doesn't connect to itself, so there is one spare slot.
		// It is used to answer "room full" to the 9th player.
		host = enet_host_create(&address, NET_MAX_PLAYERS, CHANNEL_COUNT, 0, 0);
		if (host == NULL) {
			enet_deinitialize();
			snprintf(error, error_size, "Could not open the room on port %d. Another program may be using it.", net_config.port);
			return false;
		}
		my_id = 0;
		players[0].active = true;
		memcpy(players[0].name, net_config.player_name, sizeof(players[0].name));
		memcpy(room_name, net_config.room_name, sizeof(room_name));
		printf("[net] Room open on port %d\n", net_config.port);
		show_room_status();
	} else {
		if (enet_address_set_host(&address, net_config.address) != 0) {
			enet_deinitialize();
			snprintf(error, error_size, "Could not find the address \"%s\".", net_config.address);
			return false;
		}
		host = enet_host_create(NULL, 1, CHANNEL_COUNT, 0, 0);
		if (host != NULL) server_peer = enet_host_connect(host, &address, CHANNEL_COUNT, 0);
		if (server_peer == NULL) {
			if (host != NULL) enet_host_destroy(host);
			host = NULL;
			enet_deinitialize();
			snprintf(error, error_size, "Could not set up the connection.");
			return false;
		}
		enet_peer_timeout(server_peer, 1u << 20, CONNECT_TIMEOUT_MS, CONNECT_TIMEOUT_MS);
		set_status("Connecting to %s:%d...", net_config.address, net_config.port);
	}
	host->maximumPacketSize = sizeof(((buffer_type*)0)->data);
	return true;
}

bool net_update(void) {
	if (host == NULL) return false;
	bool is_host = net_config.mode == NET_MODE_HOST;

	ENetEvent event;
	while (enet_host_service(host, &event, 0) > 0) {
		switch (event.type) {
			case ENET_EVENT_TYPE_CONNECT:
				if (is_host) event.peer->data = (void*)(uintptr_t)enet_time_get(); // arrival time
				else client_send_hello();
				break;
			case ENET_EVENT_TYPE_RECEIVE: {
				buffer_type in = {0};
				if (event.packet->dataLength <= sizeof(in.data)) {
					in.size = event.packet->dataLength;
					memcpy(in.data, event.packet->data, in.size);
					if (is_host) host_receive(event.peer, &in);
					else client_receive(&in);
				}
				enet_packet_destroy(event.packet);
				break;
			}
			case ENET_EVENT_TYPE_DISCONNECT:
				if (is_host) host_player_gone(event.peer);
				else client_disconnected(event.data);
				break;
			default:
				break;
		}
	}
	if (is_host) host_drop_silent_peers();

	bool changed = status_changed;
	status_changed = false;
	return changed;
}

void net_shutdown(void) {
	if (host == NULL) return;
	for (size_t i = 0; i < host->peerCount; ++i) {
		if (host->peers[i].state != ENET_PEER_STATE_DISCONNECTED) enet_peer_disconnect_now(&host->peers[i], REASON_NONE);
	}
	enet_host_destroy(host);
	host = NULL;
	server_peer = NULL;
	enet_deinitialize();
}

int net_get_my_id(void) {
	return my_id;
}

void net_send_state(const net_state_type* state) {
	if (host == NULL || my_id < 0) return;
	buffer_type out = {0};
	if (my_id == 0) {
		put_u8(&out, PKT_PLAYER_STATE);
		put_u8(&out, 0);
		put_state(&out, state);
		send_to_others_on_channel(&out, 0, CHANNEL_UNRELIABLE);
	} else {
		put_u8(&out, PKT_STATE);
		put_state(&out, state);
		send_on_channel(server_peer, &out, CHANNEL_UNRELIABLE);
	}
}

bool net_get_player(int id, net_state_type* state) {
	if (host == NULL || !players[id].active || !players[id].has_state) return false;
	if (enet_time_get() - players[id].state_time > STATE_TIMEOUT_MS) return false;
	*state = players[id].state;
	return true;
}

void net_start_race(const net_race_type* info) {
	if (host == NULL || my_id != 0) return;
	begin_race((uint8_t)(race.number + 1), info);
	race.just_started = false; // the host is already playing
	buffer_type out = {0};
	put_race(&out);
	send_to_others(&out, 0);
	show_room_status();
}

bool net_get_race(net_race_type* info) {
	if (!race.active) return false;
	if (info == NULL) return true;
	*info = race.info;
	if (info->minutes > 0) { // zero or less: no time limit
		int left = (info->minutes - 1) * TICKS_PER_MINUTE + info->ticks;
		left -= (int)((uint64_t)(enet_time_get() - race.start_time) * TICKS_PER_SECOND / 1000);
		if (left < 1) left = 1;
		info->minutes = left / TICKS_PER_MINUTE + 1;
		info->ticks = left % TICKS_PER_MINUTE;
	}
	return true;
}

bool net_take_race_start(void) {
	bool result = race.active && race.just_started;
	race.just_started = false;
	return result;
}

void net_send_level_finished(int level) {
	if (host == NULL || my_id < 0 || !race.active || level < 0 || level > NET_GAME_END) return;
	if (my_id == 0) {
		host_level_finished(0, race.number, (uint8_t)level);
		return;
	}
	buffer_type out = {0};
	put_u8(&out, PKT_LEVEL_DONE);
	put_u8(&out, race.number);
	put_u8(&out, (uint8_t)level);
	send_to(server_peer, &out);
}

bool net_take_place(net_place_type* place) {
	if (place_count == 0) return false;
	*place = places[0];
	--place_count;
	memmove(&places[0], &places[1], place_count * sizeof(places[0]));
	return true;
}

const char* net_get_status(void) {
	return status;
}
