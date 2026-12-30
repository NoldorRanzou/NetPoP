/*
NetPoP: connection between players, using ENet.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).

The host is always player 0. After connecting, the client sends HELLO and
the host answers WELCOME, or disconnects it with one of the REASON_* codes.
*/
#include <enet/enet.h>

#include "net.h"
#include "net_ban.h"
#include "net_cli.h"
#include "net_lobby.h"
#include "net_record.h"
#include "net_vote.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define PROTOCOL_MAGIC 0x504F504Eu // "NPOP"

enum { CHANNEL_UNRELIABLE = 0, CHANNEL_RELIABLE = 1, CHANNEL_COUNT = 2 };

enum {
	PKT_HELLO = 1,     // client -> host: magic, version, levels crc, spectator, team, name
	PKT_WELCOME,       // host -> client: your number, mode, max. spectators, kind of server, teams, options, room, player list
	PKT_PLAYER_JOINED, // host -> clients: number, spectator, team, name
	PKT_PLAYER_LEFT,   // host -> clients: number, connection lost
	PKT_STATE,         // client -> host: position. Unreliable channel
	PKT_PLAYER_STATE,  // host -> clients: number, position. Unreliable channel
	PKT_RACE_START,    // host -> clients: race number, level, remaining time, demos, rules
	PKT_LEVEL_DONE,    // client -> host: race number, level
	PKT_PLACE,         // host -> clients: player, level, place
	PKT_EVENT,         // both ways: player, race number, level, type, data
	PKT_SNAPSHOT,      // host -> client: race number, events received from you, level, shared level
	PKT_PAUSE,         // both ways: player, paused
	PKT_LEVEL,         // host -> client: number, contents. Only if the client has different levels
	PKT_SPECTATOR,     // both ways: player, spectator
	PKT_TEAM,          // client -> host: the team it wants. host -> clients: player, team
	PKT_NAME,          // client -> host: name. host -> clients: player, name
	PKT_CHAT,          // client -> host: only for the team, text. host -> clients: player, only for the team, text
	PKT_STANDINGS,     // host -> clients: wins of each team; for each player: number, wins, last level finished, place, seconds. Version 0.10 ignores it
	PKT_RACE_STOP,     // host -> clients: the match has ended, back to the lobby. Version 0.12 ignores it
	PKT_TEXT,          // host -> clients: a line for the chat. Version 0.10 ignores it
	PKT_MAP,           // host -> clients: name of this map and of the next one. Version 0.10 ignores it
	PKT_PINGS,         // host -> clients: for each player: number, ping. Unreliable channel. Version 0.17 ignores it
};

enum {
	REASON_NONE = 0, // connection lost
	REASON_FULL,
	REASON_VERSION,
	REASON_NO_SPECTATORS,
	REASON_BAD_DATA,
	REASON_LEFT, // normal exit
	REASON_KICKED, // version 0.10 shows these two as a lost connection
	REASON_BANNED,
};

#define HELLO_TIMEOUT_MS 5000
#define PING_INTERVAL_MS 2000 // how often the host tells everybody the pings
#define STATE_TIMEOUT_MS 2000 // after this long without news (pause, cutscene...) the player is not drawn
// Launchers such as NukemNet start all games almost at once: give the host some time.
#define CONNECT_TIMEOUT_MS 30000

#define GUARD_QUEUE_SIZE 3

#define CHAT_BURST 5 // messages in a row
#define CHAT_INTERVAL_MS 1500 // after them, one message in this time

typedef struct player_type {
	bool active;
	char name[NET_NAME_SIZE];
	ENetPeer* peer; // only used by the host; NULL for itself
	net_state_type state;
	bool has_state;
	enet_uint32 state_time;
	uint32_t finished_levels; // one bit per level; only used by the host
	uint16_t wins;
	uint8_t done_level, done_place; // the last level they have finished in this race
	uint16_t done_seconds;
	net_guard_type guards[GUARD_QUEUE_SIZE]; // positions that arrived since the last game frame
	int guard_count;
	bool paused;
	bool spectator;
	uint8_t team;   // NET_TEAM_*. 0 in rooms without teams
	bool auto_team; // only used by the host: it may choose another one
	uint16_t events_received; // only used by the host
	int chat_credit; // messages that they can send now
	enet_uint32 chat_time;
	bool has_ping;
	uint16_t ping;
} player_type;

static ENetHost* host = NULL;
static ENetPeer* server_peer = NULL; // only used by the client
static player_type players[NET_MAX_PLAYERS];
static int my_id = -1;
static const net_levels_type* my_levels = NULL;
static net_levels_type host_levels; // only used by the client. sizes = 0: we have the same ones
static char room_name[NET_ROOM_SIZE];
static char status[160] = "";
static bool refused_by_version = false;
static bool status_changed = false;

static struct {
	bool active;
	bool just_started; // the client hasn't reacted to the start yet
	uint8_t number;    // tells a race from the previous one
	net_race_type info;
	enet_uint32 start_time;
	int finished_count[NET_GAME_END + 1]; // only used by the host
	bool had_rivals; // only used by the host: two or more people have played
} race;

static uint16_t team_wins[2];
static char map_name[NET_MAP_NAME_SIZE], next_map[NET_MAP_NAME_SIZE]; // empty if there is only one

// Host: the wins of those who have left, in case they come back.
static struct {
	char name[NET_NAME_SIZE];
	enet_uint32 address;
	uint16_t wins;
} gone[32];
static int next_gone = 0;

static net_place_type places[16];
static int place_count = 0;

static net_game_mode_type game_mode = NET_GAME_RACE;
static int max_spectators = 0;
static int max_players = 0; // 0 = as many as the mode allows
static bool has_teams = false;
static uint64_t my_options = 0, room_options = 0;
static net_notice_type notices[32];
static int notice_count = 0;
// Player 0 of a dedicated server neither plays nor takes up a place. With video, it is a spectator that never leaves.
static enum { SERVER_PLAYS, SERVER_HEADLESS, SERVER_WATCHES } server_kind = SERVER_PLAYS;
static net_event_type events[512];
static int event_count = 0;
static uint16_t events_sent = 0; // only used by the client
static net_snapshot_type pending_snapshot;
static uint16_t snapshot_events; // how many of our events it includes
static bool has_snapshot = false;
static bool snapshot_first = false; // only in demos: the events in the queue are newer than the snapshot

// The demo that is being recorded or played.
#define DEMO_EMPTY_MS 1000
#define DEMO_EMPTY_SPEED 8
#define DEMO_LAST_MS 1500 // going forward stops this long before the end
#define DEMO_MAX_BYTES (200L * 1024 * 1024) // for a match that nobody ends
static struct {
	FILE* file;
	bool starting; // everything written now goes before the first moment
	enet_uint32 start_time;
	net_record_codec_type codec;
} recording;
static struct {
	bool active, ended;
	FILE* file;
	net_record_info_type info;
	net_record_codec_type codec;
	long first_message; // position in the file
	uint32_t clock; // everything about the match uses it, so that it can go faster or stop
	enet_uint32 last_time;
	int speed; // per cent
	uint32_t rest; // hundredths of a millisecond
	bool seeking;
	uint32_t next_time; // when the next message arrives
	uint8_t next[NET_RECORD_MAX_SIZE];
	int next_size;
} demo;

static bool is_open(void) {
	return host != NULL || demo.active;
}

static enet_uint32 get_match_time(void) {
	return demo.active ? demo.clock : enet_time_get();
}

int net_get_mode_max_players(int mode) {
	return mode == NET_GAME_COOP ? NET_MAX_COOP_PLAYERS : NET_MAX_PLAYING;
}

int net_get_max_players(void) {
	int most = net_get_mode_max_players(game_mode);
	return max_players > 0 && max_players < most ? max_players : most;
}

// ---- Status messages ----

void net_log(const char* format, ...) {
	va_list args;
	if (demo.seeking) return; // it has already been told, or it will be
	if (net_config.dedicated) {
		char text[32] = "";
		time_t now = time(NULL);
		const struct tm* local = localtime(&now);
		if (local != NULL) strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S ", local);
		printf("%s", text);
	}
	printf("[net] ");
	va_start(args, format);
	vprintf(format, args);
	va_end(args);
	printf("\n");
	fflush(stdout);
}

static void set_status(const char* format, ...) {
	va_list args;
	va_start(args, format);
	vsnprintf(status, sizeof(status), format, args);
	va_end(args);
	status_changed = true;
	net_log("%s", status);
}

int net_get_max_spectators(void) {
	return max_spectators;
}

int net_count_players(void) {
	int count = 0;
	for (int i = 0; i < NET_MAX_PLAYERS; ++i) count += players[i].active && !players[i].spectator;
	return count;
}

int net_count_spectators(void) {
	int count = 0;
	for (int i = 0; i < NET_MAX_PLAYERS; ++i) count += players[i].active && players[i].spectator;
	if (server_kind != SERVER_PLAYS && players[0].active) --count;
	return count;
}

static void show_room_status(void) {
	if (demo.active) {
		snprintf(status, sizeof(status), "Replay of %s", room_name);
		status_changed = true;
		return;
	}
	int spectators = net_count_spectators();
	char watching[24] = "";
	if (spectators > 0) snprintf(watching, sizeof(watching), " + %d watching", spectators);
	const char* hint = "";
	if (!race.active) {
		if (server_kind != SERVER_PLAYS) hint = " - Waiting for players";
		else hint = (my_id == 0) ? " - Ready to start" : " - Waiting for the host";
	}
	set_status("%s (%d/%d%s)%s", room_name, net_count_players(), net_get_max_players(), watching, hint);
}

// ---- Notices ----

static void add_notice(net_notice_kind_type kind, int id, const char* text) {
	if (notice_count == (int)(sizeof(notices) / sizeof(notices[0]))) memmove(&notices[0], &notices[1], --notice_count * sizeof(notices[0]));
	net_notice_type* n = &notices[notice_count++];
	memset(n, 0, sizeof(*n));
	n->kind = kind;
	n->id = id;
	n->team = players[id].team;
	n->spectator = players[id].spectator;
	memcpy(n->name, players[id].name, sizeof(n->name));
	snprintf(n->text, sizeof(n->text), "%s", text);
}

bool net_take_notice(net_notice_type* notice) {
	if (notice_count == 0) return false;
	*notice = notices[0];
	memmove(&notices[0], &notices[1], --notice_count * sizeof(notices[0]));
	return true;
}

static const char* get_team_text(int id) {
	return players[id].spectator ? "" : players[id].team == NET_TEAM_RED ? ", red team" : players[id].team == NET_TEAM_BLUE ? ", blue team" : "";
}

static void player_gone(int id, bool lost) {
	net_log(lost ? "%s lost the connection (player %d)" : "%s left (player %d)", players[id].name, id);
	add_notice(lost ? NET_NOTICE_LOST : NET_NOTICE_LEFT, id, "");
	if (players[id].peer != NULL && players[id].wins > 0) {
		memcpy(gone[next_gone].name, players[id].name, sizeof(gone[next_gone].name));
		gone[next_gone].address = players[id].peer->address.host;
		gone[next_gone].wins = players[id].wins;
		next_gone = (next_gone + 1) % (int)(sizeof(gone) / sizeof(gone[0]));
	}
	memset(&players[id], 0, sizeof(players[id]));
}

// ---- Writing and reading packets. Numbers are always little-endian. ----

typedef struct buffer_type {
	uint8_t data[NET_LEVEL_SIZE + 64]; // a level is the longest thing we send
	size_t size;
	size_t pos;
	bool error; // tried to read or write out of bounds
} buffer_type;

static void put_u8(buffer_type* b, uint8_t value) {
	if (b->size >= sizeof(b->data)) { b->error = true; return; }
	b->data[b->size++] = value;
}

static void put_u16(buffer_type* b, uint16_t value) {
	put_u8(b, (uint8_t)value);
	put_u8(b, (uint8_t)(value >> 8));
}

static void put_u32(buffer_type* b, uint32_t value) {
	for (int i = 0; i < 4; ++i) put_u8(b, (uint8_t)(value >> (8 * i)));
}

static void put_options(buffer_type* b, uint64_t options) {
	put_u32(b, (uint32_t)options);
	put_u32(b, (uint32_t)(options >> 32));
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

static uint16_t get_u16(buffer_type* b) {
	uint16_t low = get_u8(b);
	return (uint16_t)(low | get_u8(b) << 8);
}

static uint32_t get_u32(buffer_type* b) {
	uint32_t value = 0;
	for (int i = 0; i < 4; ++i) value |= (uint32_t)get_u8(b) << (8 * i);
	return value;
}

static uint64_t get_options(buffer_type* b) {
	uint64_t low = get_u32(b);
	return low | (uint64_t)get_u32(b) << 32;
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

static void record(const buffer_type* b); // in the demo that is being recorded, if any

static void send_on_channel(ENetPeer* peer, const buffer_type* b, int channel) {
	if (b->error || peer == NULL) return; // there is nobody else in a demo
	ENetPacket* packet = enet_packet_create(b->data, b->size, channel == CHANNEL_RELIABLE ? ENET_PACKET_FLAG_RELIABLE : 0);
	if (packet == NULL) return;
	if (enet_peer_send(peer, (enet_uint8)channel, packet) < 0) enet_packet_destroy(packet);
}

static void send_to(ENetPeer* peer, const buffer_type* b) {
	send_on_channel(peer, b, CHANNEL_RELIABLE);
}

// Only used by the host. Whoever watches a demo gets everything that the players get.
static void send_to_others_on_channel(const buffer_type* b, int except_id, int channel) {
	if (host == NULL) return;
	record(b);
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
	put_u8(b, s->alive);
	put_u8(b, s->hp);
	put_u8(b, s->max_hp);
	put_u8(b, s->effects);
	put_u8(b, s->tick);
	put_u8(b, (uint8_t)(s->has_guard | s->has_view << 1));
	if (s->has_view) {
		for (int i = 0; i < NET_ROOM_TILES; ++i) put_u8(b, s->view_fg[i]);
		for (int i = 0; i < NET_ROOM_TILES; ++i) put_u8(b, s->view_bg[i]);
	}
	if (!s->has_guard) return;
	const net_guard_type* g = &s->guard;
	const uint8_t bytes[] = {g->charid, g->x, g->y, g->frame, g->action, g->sword, g->repeat, (uint8_t)g->direction,
		(uint8_t)g->curr_col, (uint8_t)g->curr_row, (uint8_t)g->fall_x, (uint8_t)g->fall_y, g->alive, g->hp, g->max_hp, g->color, g->skill};
	for (size_t i = 0; i < sizeof(bytes); ++i) put_u8(b, bytes[i]);
	put_u16(b, g->seq);
}

static bool valid_position(int frame, int action, int sword, int direction, int col, int row) {
	return frame <= 240 && action <= 7 && sword <= 2 && (direction == 0 || direction == -1) &&
		col >= -10 && col <= 20 && row >= -1 && row <= 3;
}

static bool get_guard(buffer_type* b, net_guard_type* g) {
	g->charid = get_u8(b);
	g->x = get_u8(b);
	g->y = get_u8(b);
	g->frame = get_u8(b);
	g->action = get_u8(b);
	g->sword = get_u8(b);
	g->repeat = get_u8(b);
	g->direction = (int8_t)get_u8(b);
	g->curr_col = (int8_t)get_u8(b);
	g->curr_row = (int8_t)get_u8(b);
	g->fall_x = (int8_t)get_u8(b);
	g->fall_y = (int8_t)get_u8(b);
	g->alive = get_u8(b) != 0;
	g->hp = get_u8(b);
	g->max_hp = get_u8(b);
	g->color = get_u8(b);
	g->skill = get_u8(b);
	g->seq = get_u16(b);
	return !b->error && (g->charid == 1 || g->charid == 2 || g->charid == 4 || g->charid == 24) &&
		valid_position(g->frame, g->action, g->sword, g->direction, g->curr_col, g->curr_row) &&
		g->hp <= g->max_hp && g->max_hp <= 20 && g->color <= 7 && g->skill < 12;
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
	s.alive = get_u8(b) != 0;
	s.hp = get_u8(b);
	s.max_hp = get_u8(b);
	s.effects = get_u8(b);
	s.tick = get_u8(b);
	uint8_t parts = get_u8(b);
	s.has_guard = (parts & 1) != 0;
	s.has_view = (parts & 2) != 0;
	for (int i = 0; i < NET_ROOM_TILES; ++i) s.view_fg[i] = s.has_view ? get_u8(b) : 0;
	for (int i = 0; i < NET_ROOM_TILES; ++i) s.view_bg[i] = s.has_view ? get_u8(b) : 0;
	memset(&s.guard, 0, sizeof(s.guard));
	if (s.has_guard && !get_guard(b, &s.guard)) return;
	if (b->error || id < 0 || id >= NET_MAX_PLAYERS || !players[id].active || players[id].spectator) return;
	if (s.level > 15 || s.room < 1 || s.room > 24) return;
	if (s.max_hp > 20) s.max_hp = 20;
	if (s.hp > s.max_hp) s.hp = s.max_hp;
	if (!valid_position(s.frame, s.action, s.sword, s.direction, s.curr_col, s.curr_row)) return;
	player_type* p = &players[id];
	if (!s.has_guard || (p->has_state && (p->state.room != s.room || p->state.level != s.level))) p->guard_count = 0;
	if (s.has_guard && !(p->has_state && p->state.tick == s.tick)) {
		if (p->guard_count == GUARD_QUEUE_SIZE) memmove(&p->guards[0], &p->guards[1], --p->guard_count * sizeof(p->guards[0]));
		p->guards[p->guard_count++] = s.guard;
	}
	players[id].state = s;
	players[id].has_state = true;
	players[id].state_time = get_match_time();
}

// ---- Race ----

#define TICKS_PER_MINUTE 720
#define TICKS_PER_SECOND 12

static bool was_stopped = false;

static void begin_race(uint8_t number, const net_race_type* info) {
	was_stopped = false;
	net_stop_recording();
	snapshot_first = false;
	memset(&race, 0, sizeof(race));
	race.active = true;
	race.just_started = true;
	race.number = number;
	race.info = *info;
	race.start_time = get_match_time();
	place_count = 0;
	for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
		players[i].finished_levels = 0;
		players[i].done_level = players[i].done_place = 0;
		players[i].done_seconds = 0;
		players[i].has_state = false;
		players[i].guard_count = 0;
		players[i].paused = false;
		players[i].events_received = 0;
	}
	event_count = 0;
	events_sent = 0;
	has_snapshot = false;
	net_log("%s %d starts on level %d (demos: %s)", game_mode == NET_GAME_RACE ? "Race" : game_mode == NET_GAME_COOP ? "Co-op game" : "Match", number, info->level, info->demos ? "allowed" : "not allowed");
}

static bool is_team(int team);

static void put_race(buffer_type* b) {
	net_race_type now;
	net_get_race(&now);
	put_u8(b, PKT_RACE_START);
	put_u8(b, race.number);
	put_u8(b, now.level);
	put_u32(b, (uint32_t)now.minutes);
	put_u32(b, (uint32_t)now.ticks);
	put_u8(b, now.demos);
	const net_match_type* m = &now.match;
	const int rules[] = {m->kills, m->minutes, m->potion_time, m->potions, m->health, m->respawn, m->shield, m->suicide, m->unarmed};
	for (size_t i = 0; i < sizeof(rules) / sizeof(rules[0]); ++i) put_u16(b, (uint16_t)rules[i]);
}

static void add_place(int id, uint8_t level, int place) {
	if (level == NET_GAME_END) net_log("%s finished the game in place %d", players[id].name, place);
	else net_log("%s finished level %d in place %d", players[id].name, level, place);
	if (place_count == (int)(sizeof(places) / sizeof(places[0]))) return;
	net_place_type* p = &places[place_count++];
	memcpy(p->name, players[id].name, sizeof(p->name));
	p->level = level;
	p->place = place;
}

static void put_standings(buffer_type* b) {
	put_u8(b, PKT_STANDINGS);
	for (int i = 0; i < 2; ++i) put_u16(b, team_wins[i]);
	for (int id = 0; id < NET_MAX_SEATS; ++id) {
		const player_type* p = &players[id];
		if (!p->active) continue;
		put_u8(b, (uint8_t)id);
		put_u16(b, p->wins);
		put_u8(b, p->done_level);
		put_u8(b, p->done_place);
		put_u16(b, p->done_seconds);
	}
}

static void send_standings(void) {
	buffer_type out = {0};
	put_standings(&out);
	send_to_others(&out, 0);
}

static void receive_standings(buffer_type* b) {
	uint16_t new_team_wins[2];
	for (int i = 0; i < 2; ++i) new_team_wins[i] = get_u16(b);
	if (b->error) return;
	memcpy(team_wins, new_team_wins, sizeof(team_wins));
	while (b->pos < b->size) {
		int id = get_u8(b);
		uint16_t wins = get_u16(b);
		uint8_t level = get_u8(b);
		uint8_t place = get_u8(b);
		uint16_t seconds = get_u16(b);
		if (b->error || id >= NET_MAX_PLAYERS || !players[id].active || level > NET_GAME_END) return;
		players[id].wins = wins;
		players[id].done_level = level;
		players[id].done_place = place;
		players[id].done_seconds = seconds;
	}
}

static void give_win(int id) {
	if (players[id].wins < UINT16_MAX) ++players[id].wins;
	net_log("%s has won %d %s", players[id].name, players[id].wins, players[id].wins == 1 ? "time" : "times");
}

void net_add_win(int winner, int team) {
	if (host == NULL || my_id != 0 || !race.had_rivals) return;
	if (is_team(team)) {
		++team_wins[team - NET_TEAM_RED];
		for (int id = 0; id < NET_MAX_SEATS; ++id) {
			if (players[id].active && !players[id].spectator && players[id].team == team) give_win(id);
		}
	} else if (winner >= 0 && winner < NET_MAX_SEATS && players[winner].active) {
		give_win(winner);
	}
	send_standings();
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
	uint32_t seconds = (get_match_time() - race.start_time) / 1000;
	players[id].done_level = level;
	players[id].done_place = (uint8_t)place;
	players[id].done_seconds = (uint16_t)(seconds < UINT16_MAX ? seconds : UINT16_MAX);
	if (level == NET_GAME_END && place == 1) net_add_win(id, 0);
	send_standings();
}

// ---- Shared level ----

static void add_event(const net_event_type* event) {
	if (event_count == (int)(sizeof(events) / sizeof(events[0]))) {
		// Only possible if this game has been stopped for a long time. The next snapshot repairs what gets lost.
		memmove(&events[0], &events[1], --event_count * sizeof(events[0]));
	}
	events[event_count++] = *event;
}

static void put_event(buffer_type* b, const net_event_type* event) {
	put_u8(b, PKT_EVENT);
	put_u8(b, event->player);
	put_u8(b, race.number);
	put_u8(b, event->level);
	put_u8(b, event->type);
	for (int i = 0; i < NET_EVENT_DATA_SIZE; ++i) put_u8(b, event->data[i]);
}

// Returns false if the event is malformed or belongs to another race.
static bool get_event(buffer_type* b, net_event_type* event) {
	event->player = get_u8(b);
	uint8_t number = get_u8(b);
	event->level = get_u8(b);
	event->type = get_u8(b);
	for (int i = 0; i < NET_EVENT_DATA_SIZE; ++i) event->data[i] = get_u8(b);
	return !b->error && game_mode != NET_GAME_RACE && race.active && number == race.number && event->player < NET_MAX_PLAYERS;
}

static void put_pause(buffer_type* b, int id) {
	put_u8(b, PKT_PAUSE);
	put_u8(b, (uint8_t)id);
	put_u8(b, players[id].paused);
}

static void put_spectator(buffer_type* b, int id) {
	put_u8(b, PKT_SPECTATOR);
	put_u8(b, (uint8_t)id);
	put_u8(b, players[id].spectator);
}

static void set_spectator(int id, bool spectator) {
	if (players[id].spectator == spectator) return;
	players[id].spectator = spectator;
	players[id].has_state = false;
	players[id].guard_count = 0;
	players[id].paused = false;
	net_log(spectator ? "%s is watching now" : "%s is playing now", players[id].name);
	add_notice(spectator ? NET_NOTICE_WATCHES : NET_NOTICE_PLAYS, id, "");
	show_room_status();
}

// ---- Host ----

static int find_player(const ENetPeer* peer) {
	for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
		if (players[i].active && players[i].peer == peer) return i;
	}
	return -1;
}

static bool has_room_for(bool spectator) {
	return spectator ? net_count_spectators() < max_spectators : net_count_players() < net_get_max_players();
}

static bool is_team(int team) {
	return team == NET_TEAM_RED || team == NET_TEAM_BLUE;
}

// The team with fewer players, without counting this one.
static int choose_team(int except_id) {
	int counts[NET_TEAM_BLUE + 1] = {0};
	for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
		if (i != except_id && players[i].active && !players[i].spectator) ++counts[players[i].team];
	}
	return counts[NET_TEAM_BLUE] < counts[NET_TEAM_RED] ? NET_TEAM_BLUE : NET_TEAM_RED;
}

static void rename_player(int id, const char* name) {
	if (strcmp(players[id].name, name) == 0) return;
	net_log("%s is now %s", players[id].name, name);
	add_notice(NET_NOTICE_RENAMED, id, name);
	snprintf(players[id].name, sizeof(players[id].name), "%s", name);
}

static void host_send_name(int id) {
	buffer_type out = {0};
	put_u8(&out, PKT_NAME);
	put_u8(&out, (uint8_t)id);
	put_text(&out, players[id].name);
	send_to_others(&out, id);
}

static void host_init_team(int id, int wanted) {
	players[id].auto_team = has_teams && !is_team(wanted);
	players[id].team = !has_teams ? 0 : (uint8_t)(is_team(wanted) ? wanted : choose_team(id));
}

static void set_team(int id, int team) {
	if (players[id].team == team) return;
	players[id].team = (uint8_t)team;
	if (!players[id].spectator) add_notice(NET_NOTICE_TEAM, id, "");
	net_log("%s is in the %s team now", players[id].name, team == NET_TEAM_RED ? "red" : "blue");
}

static void host_change_team(int id, int team) {
	if (!has_teams || !is_team(team) || players[id].team == team) return;
	set_team(id, team);
	buffer_type out = {0};
	put_u8(&out, PKT_TEAM);
	put_u8(&out, (uint8_t)id);
	put_u8(&out, (uint8_t)team);
	send_to_others(&out, 0);
	status_changed = true;
}

// The teams may be different now that this player starts to play.
static void host_balance_team(int id) {
	if (players[id].auto_team && !players[id].spectator) host_change_team(id, choose_team(id));
}

// ---- Chat ----

static bool can_chat(int id, int burst) {
	player_type* p = &players[id];
	enet_uint32 earned = (enet_time_get() - p->chat_time) / CHAT_INTERVAL_MS;
	if (earned > 0) {
		p->chat_credit = earned >= (enet_uint32)burst ? burst : p->chat_credit + (int)earned;
		if (p->chat_credit > burst) p->chat_credit = burst;
		p->chat_time = enet_time_get();
	}
	if (p->chat_credit <= 0) return false;
	--p->chat_credit;
	return true;
}

static bool can_read_chat(int from, int to, bool to_team) {
	if (!to_team || from == to) return true;
	if (to == 0 && server_kind != SERVER_PLAYS) return false; // it may be streaming the match
	if (players[from].spectator || players[to].spectator) return players[from].spectator == players[to].spectator;
	return players[from].team == players[to].team;
}

static void host_chat(int from, bool to_team, const char* text) {
	if (text[0] == '!' && text[1] != '\0' && text[1] != '!') {
		net_vote_command(from, text);
		return;
	}
	if (!has_teams && !players[from].spectator) to_team = false;
	net_log("%s%s: %s", to_team ? players[from].spectator ? "(spectators) " : players[from].team == NET_TEAM_RED ? "(red) " : "(blue) " : "", players[from].name, text);
	buffer_type out = {0};
	put_u8(&out, PKT_CHAT);
	put_u8(&out, (uint8_t)from);
	put_u8(&out, to_team);
	put_text(&out, text);
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		if (!players[id].active || !can_read_chat(from, id, to_team)) continue;
		if (id == 0) record(&out);
		if (id == 0) add_notice(to_team ? NET_NOTICE_TEAM_CHAT : NET_NOTICE_CHAT, from, text);
		else send_to(players[id].peer, &out);
	}
}

void net_send_text(int id, const char* text) {
	if (host == NULL || my_id != 0 || text[0] == '\0') return;
	buffer_type out = {0};
	put_u8(&out, PKT_TEXT);
	put_text(&out, text);
	if (id < 0) {
		net_log("%s", text);
		send_to_others(&out, 0);
	} else if (id < NET_MAX_PLAYERS && players[id].peer != NULL) {
		send_to(players[id].peer, &out);
	}
	if (id <= 0) add_notice(NET_NOTICE_TEXT, 0, text);
}

static void get_peer_address(const ENetPeer* peer, char* text, size_t size) {
	char ip[64];
	if (enet_address_get_host_ip(&peer->address, ip, sizeof(ip)) != 0) snprintf(ip, sizeof(ip), "?");
	snprintf(text, size, "%s:%d", ip, peer->address.port);
}

static void host_refuse(ENetPeer* peer, int reason, const char* text) {
	char address[80];
	get_peer_address(peer, address, sizeof(address));
	net_log("Refused %s: %s", address, text);
	enet_peer_disconnect(peer, (enet_uint32)reason);
}

static void put_welcome(buffer_type* b, int id) {
	put_u8(b, PKT_WELCOME);
	put_u8(b, (uint8_t)id);
	put_u8(b, (uint8_t)game_mode);
	// Both in one byte, so that version 1.0 can enter too. 0 players = as many as the mode allows.
	put_u8(b, (uint8_t)(max_spectators | (max_players << 4)));
	put_u8(b, (uint8_t)server_kind);
	put_u8(b, has_teams);
	put_options(b, room_options);
	put_text(b, room_name);
	for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
		if (!players[i].active) continue;
		put_u8(b, (uint8_t)i);
		put_u8(b, players[i].spectator);
		put_u8(b, players[i].team);
		put_text(b, players[i].name);
	}
}

static void put_level(buffer_type* b, int number, const net_levels_type* levels) {
	put_u8(b, PKT_LEVEL);
	put_u8(b, (uint8_t)number);
	for (int i = 0; i < levels->sizes[number]; ++i) put_u8(b, levels->data[number][i]);
}

static void put_map(buffer_type* b) {
	put_u8(b, PKT_MAP);
	put_text(b, map_name);
	put_text(b, next_map);
}

static void change_map(const char* name, const char* next) {
	bool is_new = strcmp(map_name, name) != 0;
	snprintf(map_name, sizeof(map_name), "%s", name);
	snprintf(next_map, sizeof(next_map), "%s", next);
	if (!is_new) return;
	net_log("Map: %s", map_name);
	add_notice(NET_NOTICE_MAP, 0, map_name);
}

void net_set_map(const char* name, const char* next) {
	if (host == NULL || my_id != 0) return;
	change_map(name, next);
	buffer_type out = {0};
	put_map(&out);
	send_to_others(&out, 0);
}

const char* net_get_next_map(void) {
	return next_map;
}

void net_levels_changed(const net_levels_type* old) {
	if (host == NULL || my_id != 0) return;
	net_stop_recording();
	for (int i = 0; i < NET_LEVEL_COUNT; ++i) {
		if (my_levels->sizes[i] == 0) continue;
		if (my_levels->sizes[i] == old->sizes[i] && memcmp(my_levels->data[i], old->data[i], old->sizes[i]) == 0) continue;
		buffer_type out = {0};
		put_level(&out, i, my_levels);
		send_to_others(&out, 0);
	}
}

static void host_receive(ENetPeer* peer, buffer_type* in) {
	uint8_t type = get_u8(in);
	int sender = find_player(peer);
	if (sender >= 0) {
		if (type == PKT_STATE) {
			bool was_alive = players[sender].has_state && players[sender].state.alive;
			receive_state(in, sender);
			if (!players[sender].has_state) return;
			// In deathmatch, net_dm.c knows more about it.
			if (was_alive && !players[sender].state.alive && game_mode != NET_GAME_DEATHMATCH) net_log("%s died on level %d", players[sender].name, players[sender].state.level);
			buffer_type out = {0};
			put_u8(&out, PKT_PLAYER_STATE);
			put_u8(&out, (uint8_t)sender);
			put_state(&out, &players[sender].state);
			send_to_others_on_channel(&out, sender, CHANNEL_UNRELIABLE);
		} else if (type == PKT_LEVEL_DONE) {
			uint8_t number = get_u8(in);
			uint8_t level = get_u8(in);
			if (!in->error) host_level_finished(sender, number, level);
		} else if (type == PKT_EVENT) {
			net_event_type event;
			if (!get_event(in, &event)) return;
			event.player = (uint8_t)sender; // never trust the number that the client wrote
			++players[sender].events_received;
			add_event(&event);
			buffer_type out = {0};
			put_event(&out, &event);
			send_to_others(&out, sender);
		} else if (type == PKT_PAUSE) {
			get_u8(in);
			bool paused = get_u8(in) != 0;
			if (in->error) return;
			if (paused != players[sender].paused && game_mode == NET_GAME_COOP) net_log(paused ? "%s has paused the game" : "%s goes on with the game", players[sender].name);
			players[sender].paused = paused;
			buffer_type out = {0};
			put_pause(&out, sender);
			send_to_others(&out, sender);
		} else if (type == PKT_SPECTATOR) {
			get_u8(in);
			bool spectator = get_u8(in) != 0;
			if (in->error || spectator == players[sender].spectator) return;
			buffer_type out = {0};
			if (!has_room_for(spectator)) { // somebody else was faster
				put_spectator(&out, sender);
				send_to(peer, &out);
				return;
			}
			set_spectator(sender, spectator);
			put_spectator(&out, sender);
			send_to_others(&out, sender);
			host_balance_team(sender);
		} else if (type == PKT_TEAM) {
			int team = get_u8(in);
			if (in->error || !is_team(team)) return;
			players[sender].auto_team = false;
			host_change_team(sender, team);
		} else if (type == PKT_NAME) {
			char name[NET_NAME_SIZE];
			get_text(in, name, sizeof(name));
			if (in->error) return;
			rename_player(sender, name);
			host_send_name(sender);
		} else if (type == PKT_CHAT) {
			char text[NET_CHAT_SIZE];
			bool to_team = get_u8(in) != 0;
			get_text(in, text, sizeof(text));
			// The client has the same limit, but messages can arrive together.
			if (!in->error && can_chat(sender, CHAT_BURST * 2)) host_chat(sender, to_team, text);
		}
		return;
	}
	if (type != PKT_HELLO) return;

	char name[NET_NAME_SIZE];
	uint32_t magic = get_u32(in);
	uint8_t version = get_u8(in);
	if (in->error || magic != PROTOCOL_MAGIC) { host_refuse(peer, REASON_BAD_DATA, "it isn't NetPoP"); return; }
	// Check the version first, because the rest can change between versions.
	if (version != NET_PROTOCOL_VERSION) { host_refuse(peer, REASON_VERSION, "it has a different version of NetPoP"); return; }
	uint32_t crc = get_u32(in);
	bool spectator = get_u8(in) != 0;
	int team = get_u8(in);
	get_text(in, name, sizeof(name));
	if (in->error) { host_refuse(peer, REASON_BAD_DATA, "wrong data"); return; }

	if (net_ban_has(peer->address.host)) { host_refuse(peer, REASON_BANNED, "it is banned"); return; }
	if (net_ban_is_blocked(peer->address.host)) { host_refuse(peer, REASON_KICKED, "it was kicked out a moment ago"); return; }
	if (spectator && !has_room_for(true)) { host_refuse(peer, REASON_NO_SPECTATORS, "there is no room for spectators"); return; }
	if (!spectator && !has_room_for(false)) spectator = true; // maybe there is still room to watch
	int id = 0;
	while (id < NET_MAX_SEATS && players[id].active) ++id;
	if (id == NET_MAX_SEATS || !has_room_for(spectator)) { host_refuse(peer, REASON_FULL, "the room is full"); return; }

	players[id].active = true;
	players[id].spectator = spectator;
	players[id].peer = peer;
	memcpy(players[id].name, name, sizeof(name));
	for (size_t i = 0; i < sizeof(gone) / sizeof(gone[0]); ++i) {
		if (gone[i].wins == 0 || gone[i].address != peer->address.host || strcmp(gone[i].name, name) != 0) continue;
		players[id].wins = gone[i].wins;
		gone[i].wins = 0;
	}
	host_init_team(id, team);

	buffer_type out = {0};
	put_welcome(&out, id);
	send_to(peer, &out);

	out = (buffer_type){0};
	put_u8(&out, PKT_PLAYER_JOINED);
	put_u8(&out, (uint8_t)id);
	put_u8(&out, spectator);
	put_u8(&out, players[id].team);
	put_text(&out, name);
	send_to_others(&out, id);

	if (crc != my_levels->crc) {
		net_log("Sending the levels to %s", name);
		for (int i = 0; i < NET_LEVEL_COUNT; ++i) {
			if (my_levels->sizes[i] == 0) continue;
			out = (buffer_type){0};
			put_level(&out, i, my_levels);
			send_to(peer, &out);
		}
	}

	if (map_name[0] != '\0') {
		out = (buffer_type){0};
		put_map(&out);
		send_to(peer, &out);
	}

	if (race.active) { // latecomers start right away, with the time that is left
		out = (buffer_type){0};
		put_race(&out);
		send_to(peer, &out);
		for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
			if (!players[i].paused) continue;
			out = (buffer_type){0};
			put_pause(&out, i);
			send_to(peer, &out);
		}
	}
	send_standings();

	char address[80];
	get_peer_address(peer, address, sizeof(address));
	net_log("%s joined (player %d%s%s) from %s", name, id, spectator ? ", watching" : "", get_team_text(id), address);
	add_notice(NET_NOTICE_JOINED, id, "");
	show_room_status();
}

static void host_player_gone(ENetPeer* peer, uint32_t reason) {
	int id = find_player(peer);
	if (id < 0) return;
	bool lost = reason != REASON_LEFT;
	player_gone(id, lost);
	buffer_type out = {0};
	put_u8(&out, PKT_PLAYER_LEFT);
	put_u8(&out, (uint8_t)id);
	put_u8(&out, lost);
	send_to_others(&out, id);
	show_room_status();
}

void net_kick(int id, bool is_banned) {
	if (host == NULL || my_id != 0 || id <= 0 || id >= NET_MAX_PLAYERS || players[id].peer == NULL) return;
	ENetPeer* peer = players[id].peer;
	host_player_gone(peer, REASON_LEFT); // the event of ENet finds nobody later
	enet_peer_disconnect_later(peer, is_banned ? REASON_BANNED : REASON_KICKED);
}

bool net_is_in_room(int id) {
	return is_open() && id >= 0 && id < NET_MAX_SEATS && players[id].active && !(id == 0 && server_kind != SERVER_PLAYS);
}

uint32_t net_get_player_address(int id) {
	return id >= 0 && id < NET_MAX_PLAYERS && players[id].peer != NULL ? players[id].peer->address.host : 0;
}

// Drops peers that connect but never introduce themselves, so they don't take up a slot.
static void host_drop_silent_peers(void) {
	for (size_t i = 0; i < host->peerCount; ++i) {
		ENetPeer* peer = &host->peers[i];
		if (peer->state == ENET_PEER_STATE_CONNECTED && find_player(peer) < 0 &&
				enet_time_get() - (enet_uint32)(uintptr_t)peer->data > HELLO_TIMEOUT_MS) {
			host_refuse(peer, REASON_BAD_DATA, "it said nothing");
			peer->data = (void*)(uintptr_t)enet_time_get();
		}
	}
}

static void host_send_pings(void) {
	static enet_uint32 last_time = 0;
	if (enet_time_get() - last_time < PING_INTERVAL_MS) return;
	last_time = enet_time_get();
	buffer_type out = {0};
	put_u8(&out, PKT_PINGS);
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		if (!players[id].active) continue;
		enet_uint32 ping = players[id].peer == NULL ? 0 : players[id].peer->roundTripTime;
		players[id].ping = (uint16_t)(ping < 9999 ? ping : 9999);
		players[id].has_ping = true;
		put_u8(&out, (uint8_t)id);
		put_u16(&out, players[id].ping);
	}
	send_to_others_on_channel(&out, 0, CHANNEL_UNRELIABLE);
}

// ---- Client ----

static void client_send_hello(void) {
	buffer_type out = {0};
	put_u8(&out, PKT_HELLO);
	put_u32(&out, PROTOCOL_MAGIC);
	put_u8(&out, NET_PROTOCOL_VERSION);
	put_u32(&out, my_levels->crc);
	put_u8(&out, net_config.spectate);
	put_u8(&out, (uint8_t)net_config.team);
	put_text(&out, net_config.player_name);
	send_to(server_peer, &out);
}

static void client_receive(buffer_type* in) {
	uint8_t type = get_u8(in);
	if (type == PKT_WELCOME && my_id < 0) {
		player_type new_players[NET_MAX_PLAYERS] = {0};
		char new_room[NET_ROOM_SIZE];
		int id = get_u8(in);
		int mode = get_u8(in);
		int new_max = get_u8(in);
		int new_kind = get_u8(in);
		bool new_teams = get_u8(in) != 0;
		uint64_t new_options = get_options(in);
		get_text(in, new_room, sizeof(new_room));
		while (!in->error && in->pos < in->size) {
			int i = get_u8(in);
			if (i >= NET_MAX_PLAYERS) return;
			new_players[i].spectator = get_u8(in) != 0;
			new_players[i].team = get_u8(in);
			if (new_teams != is_team(new_players[i].team)) return;
			get_text(in, new_players[i].name, sizeof(new_players[i].name));
			new_players[i].active = true;
		}
		if (in->error || id >= NET_MAX_PLAYERS || !new_players[id].active || mode > NET_GAME_DEATHMATCH || new_kind > SERVER_WATCHES) return;
		memcpy(players, new_players, sizeof(players));
		memcpy(room_name, new_room, sizeof(room_name));
		memset(team_wins, 0, sizeof(team_wins));
		map_name[0] = next_map[0] = '\0';
		my_id = id;
		game_mode = (net_game_mode_type)mode;
		max_spectators = new_max & 15;
		max_players = new_max >> 4;
		server_kind = new_kind;
		has_teams = new_teams;
		room_options = new_options;
		if (!demo.active) enet_peer_timeout(server_peer, 0, 0, 0); // back to ENet's normal timeouts
		net_log("Connected as player %d", my_id);
		add_notice(NET_NOTICE_WELCOME, my_id, room_name);
		show_room_status();
	} else if (type == PKT_PLAYER_JOINED && my_id >= 0) {
		char name[NET_NAME_SIZE];
		int id = get_u8(in);
		bool spectator = get_u8(in) != 0;
		int team = get_u8(in);
		get_text(in, name, sizeof(name));
		if (in->error || id >= NET_MAX_PLAYERS || has_teams != is_team(team)) return;
		memset(&players[id], 0, sizeof(players[id]));
		players[id].active = true;
		players[id].spectator = spectator;
		players[id].team = (uint8_t)team;
		memcpy(players[id].name, name, sizeof(name));
		net_log("%s joined (player %d)", name, id);
		add_notice(NET_NOTICE_JOINED, id, "");
		show_room_status();
	} else if (type == PKT_PLAYER_LEFT && my_id >= 0) {
		int id = get_u8(in);
		bool lost = get_u8(in) != 0;
		if (in->error || id >= NET_MAX_PLAYERS || !players[id].active) return;
		player_gone(id, lost);
		show_room_status();
	} else if (type == PKT_PLAYER_STATE && my_id >= 0) {
		int id = get_u8(in);
		if (id != my_id) receive_state(in, id);
	} else if (type == PKT_RACE_START && my_id >= 0) {
		net_race_type info = {0};
		uint8_t number = get_u8(in);
		info.level = get_u8(in);
		info.minutes = (int)get_u32(in);
		info.ticks = (int)get_u32(in);
		info.demos = get_u8(in) != 0;
		net_match_type* m = &info.match;
		int* const rules[] = {&m->kills, &m->minutes, &m->potion_time, &m->potions, &m->health, &m->respawn, &m->shield, &m->suicide, &m->unarmed};
		for (size_t i = 0; i < sizeof(rules) / sizeof(rules[0]); ++i) *rules[i] = get_u16(in);
		if (in->error || info.level < 1 || info.level > 15 || info.minutes > 32767 || info.minutes < -32768 ||
			info.ticks < 0 || info.ticks >= TICKS_PER_MINUTE || !net_match_is_valid(&info.match)) return;
		begin_race(number, &info);
		show_room_status();
	} else if (type == PKT_PLACE && my_id >= 0) {
		int id = get_u8(in);
		uint8_t level = get_u8(in);
		int place = get_u8(in);
		if (in->error || id >= NET_MAX_PLAYERS || !players[id].active || level > NET_GAME_END) return;
		add_place(id, level, place);
	} else if (type == PKT_RACE_STOP && my_id >= 0) {
		uint8_t number = get_u8(in);
		if (in->error || !race.active || number != race.number) return;
		net_log("The host has ended the match");
		add_notice(NET_NOTICE_TEXT, 0, "The host has ended the match");
		net_end_race();
		was_stopped = true;
	} else if (type == PKT_TEXT && my_id >= 0) {
		char text[NET_CHAT_SIZE];
		get_text(in, text, sizeof(text));
		if (!in->error) add_notice(NET_NOTICE_TEXT, 0, text);
	} else if (type == PKT_MAP && my_id >= 0) {
		char name[NET_MAP_NAME_SIZE], next[NET_MAP_NAME_SIZE];
		get_text(in, name, sizeof(name));
		get_text(in, next, sizeof(next));
		if (!in->error) change_map(name, next);
	} else if (type == PKT_STANDINGS && my_id >= 0) {
		receive_standings(in);
	} else if (type == PKT_PINGS && my_id >= 0) {
		while (in->pos < in->size) {
			int id = get_u8(in);
			uint16_t ping = get_u16(in);
			if (in->error || id >= NET_MAX_PLAYERS || !players[id].active) continue;
			players[id].ping = ping;
			players[id].has_ping = true;
		}
	} else if (type == PKT_EVENT && my_id >= 0) {
		net_event_type event;
		if (get_event(in, &event) && event.player != my_id) add_event(&event);
	} else if (type == PKT_SNAPSHOT && my_id >= 0) {
		uint8_t number = get_u8(in);
		uint16_t count = get_u16(in);
		uint8_t level = get_u8(in);
		if (in->error || game_mode == NET_GAME_RACE || !race.active || number != race.number || in->size - in->pos > NET_SNAPSHOT_MAX) return;
		pending_snapshot.level = level;
		pending_snapshot.size = (uint16_t)(in->size - in->pos);
		memcpy(pending_snapshot.data, &in->data[in->pos], pending_snapshot.size);
		snapshot_events = count;
		has_snapshot = true;
	} else if (type == PKT_PAUSE && my_id >= 0) {
		int id = get_u8(in);
		bool paused = get_u8(in) != 0;
		if (in->error || id >= NET_MAX_PLAYERS || id == my_id || !players[id].active) return;
		players[id].paused = paused;
	} else if (type == PKT_SPECTATOR && my_id >= 0) {
		int id = get_u8(in);
		bool spectator = get_u8(in) != 0;
		// If it is about us, the host didn't let us change.
		if (in->error || id >= NET_MAX_PLAYERS || !players[id].active) return;
		set_spectator(id, spectator);
	} else if (type == PKT_TEAM && my_id >= 0) {
		int id = get_u8(in);
		int team = get_u8(in);
		if (in->error || id >= NET_MAX_PLAYERS || !players[id].active || !has_teams || !is_team(team)) return;
		set_team(id, team);
	} else if (type == PKT_CHAT && my_id >= 0) {
		char text[NET_CHAT_SIZE];
		int id = get_u8(in);
		bool to_team = get_u8(in) != 0;
		get_text(in, text, sizeof(text));
		if (in->error || id >= NET_MAX_PLAYERS || !players[id].active) return;
		add_notice(to_team ? NET_NOTICE_TEAM_CHAT : NET_NOTICE_CHAT, id, text);
	} else if (type == PKT_NAME && my_id >= 0) {
		char name[NET_NAME_SIZE];
		int id = get_u8(in);
		get_text(in, name, sizeof(name));
		if (in->error || id >= NET_MAX_PLAYERS || !players[id].active) return;
		rename_player(id, name);
	} else if (type == PKT_LEVEL && my_id >= 0) {
		int index = get_u8(in);
		size_t size = in->size - in->pos;
		if (in->error || index >= NET_LEVEL_COUNT || size == 0 || size > NET_LEVEL_SIZE) return;
		if (host_levels.sizes[index] == 0 && !demo.active) net_log("Level %d received from the host", index);
		memcpy(host_levels.data[index], &in->data[in->pos], size);
		host_levels.sizes[index] = (uint16_t)size;
	}
}

static void client_disconnected(uint32_t reason) {
	net_stop_recording();
	bool was_in_room = my_id >= 0;
	bool was_kicked = reason == REASON_KICKED || reason == REASON_BANNED;
	const char* kick_text = reason == REASON_BANNED ? "You are banned from this room" : "You have been kicked out of the room. Wait 5 minutes to come back";
	if (was_in_room && was_kicked) add_notice(NET_NOTICE_TEXT, my_id, kick_text);
	else if (was_in_room) add_notice(NET_NOTICE_CLOSED, my_id, "");
	server_peer = NULL;
	my_id = -1;
	memset(players, 0, sizeof(players));
	memset(&race, 0, sizeof(race));
	memset(&host_levels, 0, sizeof(host_levels));
	has_teams = false;
	game_mode = NET_GAME_RACE;
	server_kind = SERVER_PLAYS;
	refused_by_version = false;
	switch (reason) {
		case REASON_FULL:     set_status("Could not join: the room is full"); break;
		case REASON_NO_SPECTATORS: set_status("Could not join: there is no room for spectators"); break;
		case REASON_KICKED: case REASON_BANNED: set_status("%s", kick_text); break;
		case REASON_VERSION:  refused_by_version = true; set_status("Could not join: the host uses a different version of NetPoP"); break;
		case REASON_BAD_DATA: set_status("Could not join: the host refused the connection"); break;
		default:
			if (was_in_room) set_status("Disconnected from the host");
			else set_status("No answer from %s:%d", net_config.address, net_config.port);
			break;
	}
}

// ---- Demos ----

// Saves a message as somebody who only watches would receive it.
static void record(const buffer_type* b) {
	if (recording.file == NULL || b->error || b->size < 2) return;
	int slot = 0;
	switch (b->data[0]) {
		case PKT_PLAYER_STATE:
			if (b->data[1] >= NET_MAX_SEATS) return;
			slot = 1 + b->data[1];
			break;
		case PKT_SNAPSHOT:
			slot = 1 + NET_MAX_SEATS;
			break;
		case PKT_WELCOME: case PKT_LEVEL: case PKT_RACE_START: // only at the start: each match has its own file
		case PKT_PLAYER_JOINED: case PKT_PLAYER_LEFT: case PKT_PLACE: case PKT_EVENT: case PKT_PAUSE:
		case PKT_SPECTATOR: case PKT_TEAM: case PKT_NAME: case PKT_CHAT: case PKT_STANDINGS: case PKT_MAP: case PKT_TEXT:
			break;
		default:
			return;
	}
	enet_uint32 time = recording.starting ? 0 : enet_time_get() - recording.start_time;
	if (!net_record_write(recording.file, &recording.codec, time, slot, b->data, (int)b->size) || ftell(recording.file) > DEMO_MAX_BYTES) net_stop_recording();
}

// Client: what the host has sent. What we do ourselves is recorded when we send it.
static void record_received(const buffer_type* b) {
	if (b->size == 0) return;
	switch (b->data[0]) {
		case PKT_WELCOME: case PKT_LEVEL: case PKT_RACE_START:
			return; // already at the start of the file
		case PKT_SNAPSHOT:
			if (!has_snapshot || snapshot_events != events_sent) return; // we don't use it either
			break;
	}
	record(b);
}

bool net_allows_demos(void) {
	return is_open() && race.active && race.info.demos;
}

bool net_is_recording(void) {
	return recording.file != NULL;
}

void net_stop_recording(void) {
	if (recording.file == NULL) return;
	net_record_write_duration(recording.file, enet_time_get() - recording.start_time);
	fclose(recording.file);
	recording.file = NULL;
}

bool net_start_recording(FILE* file, int level) {
	net_stop_recording();
	if (host == NULL || my_id < 0 || !race.active) {
		fclose(file);
		return false;
	}
	net_record_info_type info = {
		.version = NET_PROTOCOL_VERSION,
		.mode = (uint8_t)(has_teams ? NET_ROOM_MODE_TEAMS : game_mode),
		.recorder = (uint8_t)my_id,
		.date = (uint64_t)time(NULL),
	};
	memcpy(info.room, room_name, sizeof(info.room));
	memcpy(info.player, players[my_id].name, sizeof(info.player));
	if (!net_record_write_info(file, &info)) {
		fclose(file);
		return false;
	}
	memset(&recording, 0, sizeof(recording));
	recording.file = file;
	recording.starting = true;
	recording.start_time = enet_time_get();

	// The same that a new spectator would receive now.
	buffer_type out = {0};
	players[NET_VIEWER] = (player_type){.active = true, .spectator = true, .team = has_teams ? NET_TEAM_RED : 0, .name = "Viewer"};
	put_welcome(&out, NET_VIEWER);
	memset(&players[NET_VIEWER], 0, sizeof(players[NET_VIEWER]));
	record(&out);
	for (int i = 0; i < NET_LEVEL_COUNT; ++i) {
		const net_levels_type* levels = host_levels.sizes[i] != 0 ? &host_levels : my_levels;
		if (levels->sizes[i] == 0) continue;
		out = (buffer_type){0};
		put_level(&out, i, levels);
		record(&out);
	}
	if (map_name[0] != '\0') {
		out = (buffer_type){0};
		put_map(&out);
		record(&out);
	}
	uint8_t first_level = race.info.level;
	if (game_mode != NET_GAME_RACE && level >= 1 && level <= 15) race.info.level = (uint8_t)level;
	out = (buffer_type){0};
	put_race(&out);
	record(&out);
	race.info.level = first_level;
	for (int i = 0; i < NET_MAX_SEATS; ++i) {
		if (!players[i].paused) continue;
		out = (buffer_type){0};
		put_pause(&out, i);
		record(&out);
	}
	out = (buffer_type){0};
	put_standings(&out);
	record(&out);
	recording.starting = false;
	return recording.file != NULL;
}

static void read_next(void) {
	if (!net_record_read(demo.file, &demo.codec, &demo.next_time, demo.next, &demo.next_size)) demo.ended = true;
}

// While all the players were loading a level or in a cutscene, there is nothing to see.
static bool is_demo_empty(void) {
	for (int id = 0; id < NET_MAX_SEATS; ++id) {
		if (players[id].active && players[id].has_state && demo.clock - players[id].state_time <= DEMO_EMPTY_MS) return false;
	}
	return true;
}

static void play_until(uint32_t time) {
	while (!demo.ended && demo.next_time <= time) {
		buffer_type in = {0};
		in.size = (size_t)demo.next_size <= sizeof(in.data) ? (size_t)demo.next_size : 0;
		memcpy(in.data, demo.next, in.size);
		demo.clock = demo.next_time;
		client_receive(&in);
		if (demo.seeking && has_snapshot && in.data[0] == PKT_SNAPSHOT) event_count = 0; // it includes the previous ones
		read_next();
	}
	demo.clock = time;
}

static void restart_demo(void) {
	fseek(demo.file, demo.first_message, SEEK_SET);
	memset(&demo.codec, 0, sizeof(demo.codec));
	demo.clock = 0;
	demo.ended = false;
	my_id = -1;
	memset(players, 0, sizeof(players));
	memset(&race, 0, sizeof(race));
	memset(&host_levels, 0, sizeof(host_levels));
	event_count = 0;
	has_snapshot = false;
	read_next();
}

static void update_demo(void) {
	enet_uint32 now = enet_time_get();
	enet_uint32 passed = now - demo.last_time;
	demo.last_time = now;
	if (passed > 250) passed = 250; // the game was busy, for example loading a level: don't miss anything
	if (is_demo_empty()) passed *= DEMO_EMPTY_SPEED;
	demo.rest += passed * (uint32_t)demo.speed;
	play_until(demo.clock + demo.rest / 100);
	demo.rest %= 100;
}

void net_seek_demo(uint32_t time) {
	if (!demo.active) return;
	uint32_t last = demo.info.duration > DEMO_LAST_MS ? demo.info.duration - DEMO_LAST_MS : 0;
	if (time > last) time = demo.clock > last ? demo.clock : last; // don't skip the end
	demo.seeking = true;
	if (time < demo.clock) restart_demo();
	play_until(time);
	demo.seeking = false;
	demo.last_time = enet_time_get();
	notice_count = place_count = 0;
	snapshot_first = has_snapshot;
	// The game starts again, on the level where the players are now.
	uint32_t newest = 0;
	for (int id = 0; id < NET_MAX_SEATS; ++id) {
		const player_type* p = &players[id];
		if (!p->active || !p->has_state || p->state_time < newest || p->state.level < 1 || p->state.level > 14) continue;
		newest = p->state_time;
		race.info.level = p->state.level;
	}
	race.just_started = race.active;
}

static void close_demo(void) {
	if (demo.file != NULL) fclose(demo.file);
	memset(&demo, 0, sizeof(demo));
}

bool net_play_demo(FILE* file, char* error, int error_size) {
	net_leave_room();
	demo.file = file;
	if (!net_record_read_info(file, &demo.info)) {
		snprintf(error, error_size, "This file is not a NetPoP replay.");
	} else if (demo.info.version != NET_PROTOCOL_VERSION) {
		snprintf(error, error_size, "This replay was recorded with a different version of NetPoP.");
	} else {
		demo.active = true;
		demo.speed = 100;
		demo.first_message = ftell(file);
		if (demo.info.duration == 0) { // the game was closed suddenly: look for the end
			while (net_record_read(file, &demo.codec, &demo.info.duration, demo.next, &demo.next_size)) {}
			fseek(file, demo.first_message, SEEK_SET);
			memset(&demo.codec, 0, sizeof(demo.codec));
		}
		demo.last_time = enet_time_get();
		read_next();
		update_demo(); // the first messages: the room, the levels and the start of the match
		if (my_id == NET_VIEWER && players[my_id].spectator && race.active) return true;
		snprintf(error, error_size, "This replay is damaged.");
	}
	net_leave_room();
	return false;
}

bool net_is_playing_demo(void) {
	return demo.active;
}

bool net_has_demo_ended(void) {
	return demo.active && demo.ended;
}

void net_set_demo_speed(int speed) {
	demo.speed = speed;
}

void net_get_demo_times(uint32_t* now, uint32_t* total) {
	*now = demo.clock;
	*total = demo.info.duration;
}

int net_get_demo_recorder(void) {
	return demo.info.recorder;
}

// ---- Public functions ----

bool net_was_refused_by_version(void) {
	return refused_by_version;
}

bool net_start(const net_levels_type* levels, char* error, int error_size) {
	if (net_config.mode == NET_MODE_OFF) return true;
	my_levels = levels;

	if (enet_initialize() != 0) {
		snprintf(error, error_size, "Could not start the network.");
		return false;
	}

	ENetAddress address = {0};
	address.port = net_config.port;

	if (net_config.mode == NET_MODE_HOST) {
		address.host = ENET_HOST_ANY;
		// The host doesn't connect to itself, so there is one spare slot.
		// It is used to answer "room full" to whoever comes when all the others are taken.
		host = enet_host_create(&address, NET_MAX_PLAYERS, CHANNEL_COUNT, 0, 0);
		if (host == NULL) {
			enet_deinitialize();
			snprintf(error, error_size, "Could not open the room on port %d. Another program may be using it.", net_config.port);
			return false;
		}
		my_id = 0;
		game_mode = net_config.game_mode;
		max_spectators = net_config.allow_spectators ? net_config.max_spectators : 0;
		max_players = net_config.max_players < net_get_mode_max_players(game_mode) ? net_config.max_players : 0;
		has_teams = net_config.teams && game_mode == NET_GAME_DEATHMATCH;
		room_options = my_options;
		players[0].active = true;
		host_init_team(0, net_config.team);
		if (net_config.dedicated) server_kind = net_config.video ? SERVER_WATCHES : SERVER_HEADLESS;
		players[0].spectator = net_config.spectate || net_config.dedicated;
		memcpy(players[0].name, net_config.player_name, sizeof(players[0].name));
		memcpy(room_name, net_config.room_name, sizeof(room_name));
		net_log("Room open on port %d", net_config.port);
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

static void update_network(void);

bool net_update(void) {
	if (demo.active) update_demo();
	else if (host != NULL) update_network();
	bool changed = status_changed;
	status_changed = false;
	return changed;
}

static void update_network(void) {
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
					else {
						client_receive(&in);
						record_received(&in);
					}
				}
				enet_packet_destroy(event.packet);
				break;
			}
			case ENET_EVENT_TYPE_DISCONNECT:
				if (is_host) host_player_gone(event.peer, event.data);
				else client_disconnected(event.data);
				break;
			default:
				break;
		}
	}
	if (is_host) {
		if (race.active && net_count_players() >= 2) race.had_rivals = true;
		host_drop_silent_peers();
		host_send_pings();
		net_lobby_announce(host);
	}
}

int net_get_ping(int id) {
	if (id < 0 || id >= NET_MAX_PLAYERS || !players[id].active || !players[id].has_ping) return -1;
	return players[id].ping;
}

void net_shutdown(void) {
	net_stop_recording();
	if (host == NULL) return;
	if (net_config.mode == NET_MODE_HOST) net_lobby_stop_announcing(host);
	for (size_t i = 0; i < host->peerCount; ++i) {
		if (host->peers[i].state != ENET_PEER_STATE_DISCONNECTED) enet_peer_disconnect_now(&host->peers[i], REASON_LEFT);
	}
	enet_host_destroy(host);
	host = NULL;
	server_peer = NULL;
	enet_deinitialize();
}

void net_leave_room(void) {
	net_shutdown();
	close_demo();
	my_id = -1;
	memset(players, 0, sizeof(players));
	memset(&race, 0, sizeof(race));
	memset(&host_levels, 0, sizeof(host_levels));
	has_teams = false;
	memset(team_wins, 0, sizeof(team_wins));
	memset(gone, 0, sizeof(gone));
	map_name[0] = next_map[0] = '\0';
	place_count = event_count = notice_count = 0;
	events_sent = 0;
	has_snapshot = false;
	game_mode = NET_GAME_RACE;
	server_kind = SERVER_PLAYS;
	status[0] = '\0';
	status_changed = true;
}

bool net_host_is_dedicated(void) {
	return server_kind != SERVER_PLAYS;
}

bool net_is_connecting(void) {
	return host != NULL && server_peer != NULL && my_id < 0;
}

void net_get_room_info(net_room_info_type* info) {
	memset(info, 0, sizeof(*info));
	info->version = NET_PROTOCOL_VERSION;
	info->mode = (uint8_t)(has_teams ? NET_ROOM_MODE_TEAMS : game_mode);
	info->source = net_config.from_nukemnet ? NET_SOURCE_NUKEMNET : net_config.dedicated ? NET_SOURCE_DEDICATED : NET_SOURCE_GAME;
	info->players = (uint8_t)net_count_players();
	info->max_players = (uint8_t)net_get_max_players();
	info->spectators = (uint8_t)net_count_spectators();
	info->max_spectators = (uint8_t)max_spectators;
	info->playing = race.active;
	info->levels_crc = my_levels->crc;
	net_rooms_copy_text(info->name, sizeof(info->name), room_name);
	const char* file = net_config.levelset_path;
	for (const char* c = file; *c != '\0'; ++c) {
		if (*c == '/' || *c == '\\') file = c + 1; // only the name: the folders are private
	}
	net_rooms_copy_text(info->levels, sizeof(info->levels), file);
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
		out = (buffer_type){0};
		put_u8(&out, PKT_PLAYER_STATE);
		put_u8(&out, (uint8_t)my_id);
		put_state(&out, state);
		record(&out);
	}
}

bool net_get_player(int id, net_state_type* state) {
	if (!is_open() || !players[id].active || !players[id].has_state) return false;
	if (get_match_time() - players[id].state_time > STATE_TIMEOUT_MS) return false;
	if (players[id].state.effects & NET_EFFECT_AWAY) return false;
	*state = players[id].state;
	return true;
}

bool net_take_guard(int id, net_guard_type* guard) {
	player_type* p = &players[id];
	if (!is_open() || !p->active || p->guard_count == 0) return false;
	*guard = p->guards[0];
	memmove(&p->guards[0], &p->guards[1], --p->guard_count * sizeof(p->guards[0]));
	return true;
}

const char* net_get_player_name(int id) {
	return (id >= 0 && id < NET_MAX_PLAYERS && players[id].active) ? players[id].name : "";
}

bool net_player_exists(int id) {
	return is_open() && id >= 0 && id < NET_MAX_PLAYERS && id != my_id && players[id].active;
}

bool net_is_spectator(int id) {
	return is_open() && id >= 0 && id < NET_MAX_PLAYERS && players[id].active && players[id].spectator;
}

bool net_has_spectators(void) {
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		if (net_is_spectator(id) && !(id == 0 && server_kind == SERVER_HEADLESS)) return true;
	}
	return false;
}

void net_set_spectator(bool spectator) {
	if (host == NULL || my_id < 0 || players[my_id].spectator == spectator) return;
	set_spectator(my_id, spectator);
	buffer_type out = {0};
	put_spectator(&out, my_id);
	if (my_id == 0) {
		send_to_others(&out, 0);
		host_balance_team(0);
	} else {
		send_to(server_peer, &out);
		record(&out);
	}
}

void net_update_my_name(void) {
	if (host == NULL || my_id < 0) return;
	rename_player(my_id, net_config.player_name);
	if (my_id == 0) {
		host_send_name(0);
		return;
	}
	buffer_type out = {0};
	put_u8(&out, PKT_NAME);
	put_text(&out, net_config.player_name);
	send_to(server_peer, &out);
	out = (buffer_type){0};
	put_u8(&out, PKT_NAME);
	put_u8(&out, (uint8_t)my_id);
	put_text(&out, net_config.player_name);
	record(&out);
}

bool net_send_chat(bool to_team, const char* text) {
	if (host == NULL || my_id < 0 || text[0] == '\0') return true;
	if (!can_chat(my_id, CHAT_BURST)) return false;
	if (my_id == 0) {
		host_chat(0, to_team, text);
		return true;
	}
	buffer_type out = {0};
	put_u8(&out, PKT_CHAT);
	put_u8(&out, to_team);
	put_text(&out, text);
	send_to(server_peer, &out);
	return true;
}

void net_set_options(uint64_t options) {
	my_options = options;
}

uint64_t net_get_options(void) {
	return room_options;
}

bool net_has_teams(void) {
	return is_open() && my_id >= 0 && has_teams;
}

int net_get_team(int id) {
	return net_has_teams() && id >= 0 && id < NET_MAX_PLAYERS ? players[id].team : 0;
}

void net_set_team(int team) {
	if (!net_has_teams() || !is_team(team)) return;
	if (my_id == 0) {
		players[0].auto_team = false;
		host_change_team(0, team);
		return;
	}
	buffer_type out = {0};
	put_u8(&out, PKT_TEAM);
	put_u8(&out, (uint8_t)team);
	send_to(server_peer, &out);
}

bool net_shares_level(void) {
	return is_open() && my_id >= 0 && game_mode != NET_GAME_RACE;
}

bool net_is_deathmatch(void) {
	return net_shares_level() && game_mode == NET_GAME_DEATHMATCH;
}

int net_get_host_level(int index, uint8_t* data) {
	if (index < 0 || index >= NET_LEVEL_COUNT || host_levels.sizes[index] == 0) return 0;
	memcpy(data, host_levels.data[index], host_levels.sizes[index]);
	return host_levels.sizes[index];
}

void net_send_event(const net_event_type* event) {
	if (!net_shares_level() || !race.active) return;
	net_event_type mine = *event;
	mine.player = (uint8_t)my_id;
	buffer_type out = {0};
	put_event(&out, &mine);
	if (my_id == 0) {
		send_to_others(&out, 0);
	} else {
		++events_sent;
		send_to(server_peer, &out);
		record(&out);
	}
}

bool net_take_event(int level, net_event_type* event) {
	if (snapshot_first) return false;
	bool found = false;
	int kept = 0;
	for (int i = 0; i < event_count; ++i) {
		if (events[i].level < level) continue;
		if (!found && events[i].level == level) {
			*event = events[i];
			found = true;
			continue;
		}
		events[kept++] = events[i];
	}
	event_count = kept;
	return found;
}

void net_send_snapshot(const net_snapshot_type* snapshot) {
	if (!net_shares_level() || !race.active || my_id != 0) return;
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		if (!players[id].active || (id != 0 && players[id].peer == NULL)) continue;
		buffer_type out = {0};
		put_u8(&out, PKT_SNAPSHOT);
		put_u8(&out, race.number);
		put_u16(&out, players[id].events_received);
		put_u8(&out, snapshot->level);
		for (int i = 0; i < snapshot->size; ++i) put_u8(&out, snapshot->data[i]);
		if (id == 0) record(&out);
		else send_to(players[id].peer, &out);
	}
}

bool net_take_snapshot(net_snapshot_type* snapshot) {
	snapshot_first = false;
	if (!has_snapshot) return false;
	has_snapshot = false;
	if (snapshot_events != events_sent && !demo.active) return false; // too old: the next one will do
	*snapshot = pending_snapshot;
	return true;
}

void net_set_paused(bool paused) {
	if (!net_shares_level() || net_is_deathmatch() || players[my_id].spectator || players[my_id].paused == paused) return;
	players[my_id].paused = paused;
	buffer_type out = {0};
	put_pause(&out, my_id);
	if (my_id == 0) {
		send_to_others(&out, 0);
	} else {
		send_to(server_peer, &out);
		record(&out);
	}
}

int net_get_paused_player(void) {
	if (!net_shares_level()) return -1;
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		if (id != my_id && players[id].active && players[id].paused) return id;
	}
	return -1;
}

void net_set_race_level(int level) {
	if (level >= 1 && level <= 15) race.info.level = (uint8_t)level;
}

void net_end_race(void) {
	net_stop_recording();
	race.active = false;
	show_room_status();
}

void net_stop_race(void) {
	if (host == NULL || my_id != 0 || !race.active) return;
	buffer_type out = {0};
	put_u8(&out, PKT_RACE_STOP);
	put_u8(&out, race.number);
	send_to_others(&out, 0);
	net_log("The host has ended the match");
	net_end_race();
}

bool net_take_race_stop(void) {
	bool result = was_stopped && !race.active;
	was_stopped = false;
	return result;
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
		left -= (int)((uint64_t)(get_match_time() - race.start_time) * TICKS_PER_SECOND / 1000);
		if (left < 1) left = 1;
		info->minutes = left / TICKS_PER_MINUTE + 1;
		info->ticks = left % TICKS_PER_MINUTE;
	}
	return true;
}

bool net_get_standing(int id, net_standing_type* standing) {
	if (!is_open() || id < 0 || id >= NET_MAX_SEATS || !players[id].active || (id == 0 && server_kind != SERVER_PLAYS)) return false;
	const player_type* p = &players[id];
	standing->wins = p->wins;
	standing->done_level = p->done_level;
	standing->done_place = p->done_place;
	standing->seconds = p->done_seconds;
	standing->level = p->done_level == 0 ? race.info.level : p->done_level + 1;
	if (p->has_state && p->state.level > standing->level) standing->level = p->state.level;
	return true;
}

int net_get_team_wins(int team) {
	return is_team(team) ? team_wins[team - NET_TEAM_RED] : 0;
}

bool net_have_all_finished(void) {
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		if (players[id].active && !players[id].spectator && !(players[id].finished_levels & (1u << NET_GAME_END))) return false;
	}
	return net_count_players() > 0;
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
