/*
NetPoP: votes and other commands that are written in the chat, like !map, and in the window of the dedicated server.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#include "../common.h"
#include "net_update.h"
#include "net_vote.h"
#include "net_ban.h"
#include "net_cli.h"
#include "net_game.h"

#include <ctype.h>
#include <stdarg.h>
#ifdef _WIN32
#include <windows.h>
#endif

#define CONSOLE (-1) // "from" of what is written in the window of the server
#define EVERYBODY (-2)
#define VOTE_MS 30000
#define WAIT_AFTER_FAILED_MS 60000

typedef enum { NO_VOTE, VOTE_MAP, VOTE_NEXT, VOTE_RESTART, VOTE_RULE, VOTE_KICK } vote_kind_type;

typedef struct proposal_type {
	vote_kind_type kind;
	int target;       // map or player
	uint32_t address; // of the player: another one could take the same number
	char rule[16], value[16];
	char text[80];    // what it does
} proposal_type;

static proposal_type vote; // the one in progress
static Uint32 vote_start;
static int vote_caller;
static enum { NOT_YET, YES, NO } votes[NET_MAX_SEATS];
static Uint32 failed_times[NET_MAX_SEATS]; // when a vote of this player failed, or 0

// ---- Answers ----

static void say(int to, const char* format, ...) {
	char text[NET_CHAT_SIZE];
	va_list args;
	va_start(args, format);
	vsnprintf(text, sizeof(text), format, args);
	va_end(args);
	if (to == CONSOLE) net_log("%s", text);
	else if (to == EVERYBODY) net_send_text(-1, text);
	else net_send_text(to, text);
}

static bool is_voter(int id) {
	return net_is_in_room(id) && !net_is_spectator(id) && !(vote.kind == VOTE_KICK && id == vote.target);
}

// ---- What can be proposed ----

static bool equals(const char* a, const char* b) {
	return SDL_strcasecmp(a, b) == 0;
}

// A number, or the start of the name. Returns -1 if there isn't exactly one.
static int find_player(const char* text) {
	char* end;
	long number = strtol(text, &end, 10);
	if (end != text && *end == '\0') return number >= 0 && number < NET_MAX_SEATS && net_is_in_room((int)number) ? (int)number : -1;
	int found = -1;
	for (int id = 0; id < NET_MAX_SEATS; ++id) {
		if (!net_is_in_room(id)) continue;
		const char* name = net_get_player_name(id);
		if (equals(name, text)) return id;
		if (SDL_strncasecmp(name, text, strlen(text)) != 0) continue;
		if (found >= 0) return -1;
		found = id;
	}
	return found;
}

static int find_map(const char* text) {
	char name[NET_MAP_NAME_SIZE];
	char* end;
	long number = strtol(text, &end, 10);
	if (end != text && *end == '\0' && number >= 1 && number <= net_game_get_map_count()) return (int)number - 1;
	for (int i = 0; i < net_game_get_map_count(); ++i) {
		net_game_get_map(i, name, sizeof(name));
		if (equals(name, text)) return i;
	}
	return -1;
}

static void show_players(int to) {
	for (int id = 0; id < NET_MAX_SEATS; ++id) {
		if (!net_is_in_room(id)) continue;
		char ip[20] = "";
		// Only the host sees the addresses.
		if (id != 0 && to <= 0) net_ban_write_address(net_get_player_address(id), ip, sizeof(ip));
		say(to, "%d: %s%s  %s", id, net_get_player_name(id), net_is_spectator(id) ? " (watching)" : "", ip);
	}
}

// The chat has little room: several in each line.
static void show_maps(int to) {
	char line[NET_CHAT_SIZE] = "";
	for (int i = 0; i < net_game_get_map_count(); ++i) {
		char name[NET_MAP_NAME_SIZE], item[NET_MAP_NAME_SIZE + 20];
		net_game_get_map(i, name, sizeof(name));
		snprintf(item, sizeof(item), "%d: %s   ", i + 1, name);
		if (strlen(line) + strlen(item) > 60) {
			say(to, "%s", line);
			line[0] = '\0';
		}
		strcat(line, item);
	}
	say(to, "%s", line);
}

static void show_bans(int to) {
	if (net_ban_count() == 0) say(to, "Nobody is banned");
	for (int i = 0; i < net_ban_count(); ++i) {
		char ip[20];
		net_ban_write_address(net_ban_get(i)->address, ip, sizeof(ip));
		say(to, "%s  %s", ip, net_ban_get(i)->name);
	}
}

static void show_help(int to) {
	bool is_boss = to <= 0;
	if (!is_boss) say(to, "Votes: !yes  !no");
	if (net_is_deathmatch()) {
		say(to, "!map <name or number>: next map.  !next: go to it now");
		say(to, "!kills !minutes !health !respawn !shield !potiontime <number>");
		say(to, "!potions all, original, healing or none.  !suicide !unarmed 0 or 1");
	}
	say(to, "!restart: start again.  !kick <name or number>  !players");
	if (is_boss) say(to, "!ban <player or address>  !unban <address>  !bans  !votes on or off");
	if (to == CONSOLE) say(to, "updates on or off: install the new versions of NetPoP when the room is empty");
	if (to == CONSOLE) say(to, "say <text>: write in the chat.  quit: close the server.  Here the ! is not needed");
}

// Reads a command that can be voted. Returns false if there is nothing to vote, after explaining why.
static bool read_proposal(int from, const char* command, const char* value, proposal_type* p) {
	memset(p, 0, sizeof(*p));
	if (equals(command, "map")) {
		if (!net_is_deathmatch()) {
			say(from, "The maps can only be changed in deathmatch");
			return false;
		}
		if (value[0] == '\0') {
			show_maps(from);
			return false;
		}
		p->kind = VOTE_MAP;
		p->target = find_map(value);
		if (p->target < 0) {
			say(from, "There is no map called %.30s. !map shows them", value);
			return false;
		}
		char name[NET_MAP_NAME_SIZE];
		net_game_get_map(p->target, name, sizeof(name));
		snprintf(p->text, sizeof(p->text), "next map %s", name);
		return true;
	}
	if (equals(command, "next") || equals(command, "restart")) {
		if (!net_get_race(NULL)) {
			say(from, "No match is being played now");
			return false;
		}
		bool is_next = equals(command, "next") && net_is_deathmatch();
		p->kind = is_next ? VOTE_NEXT : VOTE_RESTART;
		snprintf(p->text, sizeof(p->text), is_next ? "end this match and go to the next one" : "start the match again");
		return true;
	}
	if (equals(command, "kick")) {
		p->kind = VOTE_KICK;
		p->target = value[0] == '\0' ? -1 : find_player(value);
		if (p->target < 0) {
			say(from, "Which player? Use the name or the number:");
			show_players(from);
			return false;
		}
		if (p->target == 0) {
			say(from, "The host can't be kicked out");
			return false;
		}
		p->address = net_get_player_address(p->target);
		snprintf(p->text, sizeof(p->text), "kick out %s", net_get_player_name(p->target));
		return true;
	}
	char error[NET_CHAT_SIZE];
	switch (net_match_change(command, value, false, error, sizeof(error))) {
		case NET_CHANGE_UNKNOWN:
			say(from, "Unknown command. !help shows them");
			return false;
		case NET_CHANGE_WRONG:
			say(from, "%s", error);
			return false;
		case NET_CHANGE_OK:
			break;
	}
	if (!net_is_deathmatch()) {
		say(from, "That can only be changed in deathmatch");
		return false;
	}
	p->kind = VOTE_RULE;
	snprintf(p->rule, sizeof(p->rule), "%s", command);
	snprintf(p->value, sizeof(p->value), "%s", value);
	snprintf(p->text, sizeof(p->text), "%s %s from the next match", p->rule, p->value);
	return true;
}

static void carry_out(const proposal_type* p) {
	char error[NET_CHAT_SIZE];
	switch (p->kind) {
		case NO_VOTE:      break;
		case VOTE_MAP:     net_game_choose_map(p->target); break;
		case VOTE_NEXT:    net_game_restart_match(true); break;
		case VOTE_RESTART: net_game_restart_match(false); break;
		case VOTE_RULE:    net_match_change(p->rule, p->value, true, error, sizeof(error)); break;
		case VOTE_KICK:
			if (!net_is_in_room(p->target) || net_get_player_address(p->target) != p->address) break; // already gone
			net_ban_block(p->address);
			net_kick(p->target, false);
			break;
	}
	say(EVERYBODY, "Done: %s", p->text);
}

// ---- Votes ----

static void count_votes(void) {
	int voters = 0, yes = 0, no = 0;
	for (int id = 0; id < NET_MAX_SEATS; ++id) {
		if (!is_voter(id)) {
			votes[id] = NOT_YET;
			continue;
		}
		++voters;
		yes += votes[id] == YES;
		no += votes[id] == NO;
	}
	bool is_kick = vote.kind == VOTE_KICK;
	bool is_over = SDL_GetTicks() - vote_start >= VOTE_MS;
	if (is_kick && (!net_is_in_room(vote.target) || net_get_player_address(vote.target) != vote.address)) {
		vote.kind = NO_VOTE; // they have left
		return;
	}
	// More than half of all. When the time is up, more "yes" than "no" is enough, but not to kick somebody out.
	bool passes = yes * 2 > voters || (is_over && !is_kick && yes > no && yes >= 2);
	if (is_kick && yes < 2) passes = false;
	if (passes) {
		proposal_type accepted = vote;
		vote.kind = NO_VOTE;
		say(EVERYBODY, "The vote passes: %d yes, %d no", yes, no);
		carry_out(&accepted);
	} else if (is_over || (voters - no) * 2 <= voters) {
		say(EVERYBODY, "The vote fails: %d yes, %d no", yes, no);
		vote.kind = NO_VOTE;
		failed_times[vote_caller] = MAX(SDL_GetTicks(), 1);
	}
}

static void cast_vote(int id, bool is_yes) {
	if (vote.kind == NO_VOTE) {
		say(id, "There is no vote now. !help shows what can be voted");
		return;
	}
	if (!is_voter(id)) {
		say(id, net_is_spectator(id) ? "Spectators can't vote" : "You can't vote about yourself");
		return;
	}
	votes[id] = is_yes ? YES : NO;
	int yes = 0, no = 0;
	for (int i = 0; i < NET_MAX_SEATS; ++i) {
		yes += votes[i] == YES;
		no += votes[i] == NO;
	}
	say(EVERYBODY, "%s votes %s (%d yes, %d no)", net_get_player_name(id), is_yes ? "yes" : "no", yes, no);
	count_votes();
}

static void call_vote(int id, const proposal_type* p) {
	if (!net_config.votes) {
		say(id, "The host doesn't allow votes");
		return;
	}
	if (net_is_spectator(id)) {
		say(id, "Spectators can't vote");
		return;
	}
	if (vote.kind != NO_VOTE) {
		say(id, "Wait until the other vote ends");
		return;
	}
	if (failed_times[id] != 0 && SDL_GetTicks() - failed_times[id] < WAIT_AFTER_FAILED_MS) {
		say(id, "Your last vote failed: wait a minute");
		return;
	}
	if (p->kind == VOTE_KICK && p->target == id) {
		say(id, "You can't vote about yourself");
		return;
	}
	if (p->kind == VOTE_KICK) {
		int others = 0;
		for (int i = 0; i < NET_MAX_SEATS; ++i) others += net_is_in_room(i) && !net_is_spectator(i) && i != p->target;
		if (others < 2) {
			say(id, "At least two players are needed to kick somebody out");
			return;
		}
	}
	vote = *p;
	vote_start = SDL_GetTicks();
	vote_caller = id;
	memset(votes, 0, sizeof(votes));
	votes[id] = YES;
	say(EVERYBODY, "%s wants to %s%s", net_get_player_name(id), vote.kind == VOTE_MAP || vote.kind == VOTE_RULE ? "set: " : "", vote.text);
	say(EVERYBODY, "Write !yes or !no in the chat (T). There are 30 seconds");
	count_votes();
}

// ---- Bans ----

static void ban(int from, const char* value) {
	uint32_t address;
	char name[NET_NAME_SIZE] = "";
	char ip[20];
	if (!net_ban_read_address(value, &address)) {
		int id = value[0] == '\0' ? -1 : find_player(value);
		if (id <= 0) {
			say(from, "Which player? Use the name, the number or the address:");
			show_players(from);
			return;
		}
		address = net_get_player_address(id);
		snprintf(name, sizeof(name), "%s", net_get_player_name(id));
	}
	bool ok = net_ban_add(address, name);
	net_ban_write_address(address, ip, sizeof(ip));
	say(from, ok ? "Banned: %s %s" : "Banned until the room closes, because bans.txt can't be written: %s %s", ip, name);
	// All those who have this address.
	for (int id = 1; id < NET_MAX_SEATS; ++id) {
		if (net_is_in_room(id) && net_get_player_address(id) == address) net_kick(id, true);
	}
}

static void unban(int from, const char* value) {
	uint32_t address;
	if (!net_ban_read_address(value, &address)) {
		bool found = false;
		for (int i = 0; i < net_ban_count() && !found && value[0] != '\0'; ++i) {
			found = equals(net_ban_get(i)->name, value);
			if (found) address = net_ban_get(i)->address;
		}
		if (!found) {
			say(from, "Which address?");
			show_bans(from);
			return;
		}
	}
	char ip[20];
	net_ban_write_address(address, ip, sizeof(ip));
	say(from, net_ban_remove(address) ? "%s can come back" : "%s was not banned", ip);
}

// ---- Commands ----

void net_vote_command(int from, const char* text) {
	char command[16] = "", value[NET_CHAT_SIZE] = "";
	while (*text == '!' || *text == ' ') ++text;
	int fields = sscanf(text, "%15s %95[^\n]", command, value);
	if (fields < 1) return;
	size_t length = strlen(value);
	while (length > 0 && value[length - 1] == ' ') value[--length] = '\0';
	bool is_boss = from == CONSOLE || from == 0;
	if (from >= 0) net_log("%s: !%s %s", net_get_player_name(from), command, value);

	if (equals(command, "help") || equals(command, "h")) {
		show_help(from);
	} else if (equals(command, "players")) {
		show_players(from);
	} else if (equals(command, "yes") || equals(command, "y") || equals(command, "no") || equals(command, "n")) {
		if (from >= 0) cast_vote(from, tolower((byte)command[0]) == 'y');
	} else if (equals(command, "ban") || equals(command, "unban") || equals(command, "bans")) {
		if (!is_boss) say(from, "Only the host can do that");
		else if (equals(command, "ban")) ban(from, value);
		else if (equals(command, "unban")) unban(from, value);
		else show_bans(from);
	} else if (is_boss && equals(command, "votes") && (equals(value, "on") || equals(value, "off"))) {
		net_config.votes = equals(value, "on");
		if (!net_config.votes) vote.kind = NO_VOTE;
		say(EVERYBODY, "Votes are %s now", net_config.votes ? "allowed" : "not allowed");
	} else if (from == CONSOLE && (equals(command, "updates") || equals(command, "update"))) {
		bool on = equals(value, "on");
		if (on || equals(value, "off")) net_update_turn_on(on);
		else if (value[0] != '\0') say(from, "Write updates on, or updates off");
		const char* news = net_update_get_text();
		say(from, "Automatic updates are %s. This is NetPoP %s%s%s", net_update_enabled ? "on" : "off", NETPOP_VERSION, news[0] != '\0' ? ". " : "", news);
	} else if (from == CONSOLE && equals(command, "say")) {
		say(EVERYBODY, "SERVER: %s", value);
	} else if (from == CONSOLE && (equals(command, "quit") || equals(command, "exit"))) {
		net_game_stop_server();
	} else {
		proposal_type p;
		if (!read_proposal(from, command, value, &p)) return;
		if (is_boss) carry_out(&p);
		else call_vote(from, &p);
	}
}

// ---- Window of the server ----

static SDL_mutex* console_mutex = NULL;
static char console_lines[16][NET_CHAT_SIZE];
static int console_count = 0;

static void add_console_line(const char* text) {
	SDL_LockMutex(console_mutex);
	if (console_count < COUNT(console_lines)) snprintf(console_lines[console_count++], sizeof(console_lines[0]), "%s", text);
	SDL_UnlockMutex(console_mutex);
}

// Another thread, because it waits until something is written.
static int read_console(void* unused) {
	(void)unused;
	char line[NET_CHAT_SIZE] = "";
#ifdef _WIN32
	// Not fgets(): the program could not close while it waits.
	HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
	DWORD mode;
	if (GetFileType(input) == FILE_TYPE_UNKNOWN) {
		input = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
	}
	if (input == INVALID_HANDLE_VALUE) return 0;
	if (GetConsoleMode(input, &mode)) {
		wchar_t wide[NET_CHAT_SIZE];
		while (true) {
			DWORD count = 0;
			if (!ReadConsoleW(input, wide, COUNT(wide) - 1, &count, NULL)) return 0;
			if (count == 0) { // Ctrl+C
				Sleep(100);
				continue;
			}
			wide[count] = L'\0';
			wide[wcscspn(wide, L"\r\n")] = L'\0';
			if (WideCharToMultiByte(CP_UTF8, 0, wide, -1, line, sizeof(line), NULL, NULL) > 0 && line[0] != '\0') add_console_line(line);
		}
	}
	size_t length = 0;
	char c;
	DWORD count;
	while (ReadFile(input, &c, 1, &count, NULL) && count == 1) {
		if (c == '\r') continue;
		if (c != '\n') {
			if (length < sizeof(line) - 1) line[length++] = c;
			continue;
		}
		line[length] = '\0';
		if (length > 0) add_console_line(line);
		length = 0;
	}
#else
	while (fgets(line, sizeof(line), stdin) != NULL) {
		line[strcspn(line, "\r\n")] = '\0';
		if (line[0] != '\0') add_console_line(line);
	}
#endif
	return 0;
}

void net_vote_open_console(void) {
	if (console_mutex != NULL) return;
	console_mutex = SDL_CreateMutex();
	SDL_Thread* thread = SDL_CreateThread(read_console, "console", NULL);
	if (thread != NULL) SDL_DetachThread(thread);
	net_log("Write help here to see the commands");
}

void net_vote_update(void) {
	if (net_config.mode != NET_MODE_HOST || net_get_my_id() != 0) {
		vote.kind = NO_VOTE;
		return;
	}
	net_ban_update();
	if (console_mutex != NULL) {
		char lines[COUNT(console_lines)][NET_CHAT_SIZE];
		SDL_LockMutex(console_mutex);
		int count = console_count;
		memcpy(lines, console_lines, sizeof(lines));
		console_count = 0;
		SDL_UnlockMutex(console_mutex);
		for (int i = 0; i < count; ++i) net_vote_command(CONSOLE, lines[i]);
	}
	for (int id = 0; id < NET_MAX_SEATS; ++id) {
		if (!net_is_in_room(id)) failed_times[id] = 0;
	}
	if (vote.kind != NO_VOTE) count_votes();
}
