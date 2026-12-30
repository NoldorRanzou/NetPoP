/*
NetPoP: network-related command-line options.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#include "net_cli.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

net_config_type net_config = {
	.mode = NET_MODE_OFF,
	.port = NET_DEFAULT_PORT,
	.player_name = "Player",
	.room_name = "NetPoP room",
	.master = NET_DEFAULT_MASTER,
	.min_players = 1,
	.max_players = 8,
	.arena = 1,
	.updates = 1,
	.demos = 1,
	.votes = 1,
	.is_public = 1,
	.allow_spectators = 1,
	.max_spectators = 4,
	.match = {
		.kills = 10,
		.minutes = 10,
		.potion_time = 20,
		.potions = NET_POTIONS_ALL,
		.health = 3,
		.respawn = 3,
		.shield = 2,
		.suicide = 1,
		.unarmed = 0,
	},
};

static const struct {
	const char* option;
	int* value;
	int min, max;
} match_numbers[] = {
	{"-kills",      &net_config.match.kills,       0,  99},
	{"-minutes",    &net_config.match.minutes,     0,  60},
	{"-potiontime", &net_config.match.potion_time, 0, 300},
	{"-health",     &net_config.match.health,      1,  10},
	{"-respawn",    &net_config.match.respawn,     1,  30},
	{"-shield",     &net_config.match.shield,      0,  10},
	{"-suicide",    &net_config.match.suicide,     0,   1},
	{"-unarmed",    &net_config.match.unarmed,     0,   1},
	// The rest are not rules of the match:
	{"-maxplayers", &net_config.max_players,       2,   8},
	{"-allowspec",  &net_config.allow_spectators,  0,   1},
	{"-maxspec",    &net_config.max_spectators,    0,   4},
	{"-video",      &net_config.video,             0,   1},
	{"-audio",      &net_config.audio,             0,   1},
	{"-minplayers", &net_config.min_players,       1,   8},
	{"-public",     &net_config.is_public,         0,   1},
	{"-teams",      &net_config.teams,             0,   1},
	{"-arena",      &net_config.arena,             1,   2},
	{"-update",     &net_config.updates,           0,   1},
	{"-demos",      &net_config.demos,             0,   1},
	{"-votes",      &net_config.votes,             0,   1},
};
#define MATCH_RULE_COUNT (MATCH_NUMBER_COUNT - 12)
#define MATCH_NUMBER_COUNT ((int)(sizeof(match_numbers) / sizeof(match_numbers[0])))

// In the order of net_potions_type.
static const char* const potion_names[] = {"all", "original", "healing", "none"};
// In the order of net_team_type.
static const char* const team_names[] = {"auto", "red", "blue"};

static bool parse_team(const char* text) {
	for (int team = NET_TEAM_AUTO; team <= NET_TEAM_BLUE; ++team) {
		if (strcmp(text, team_names[team]) != 0) continue;
		net_config.team = team;
		return true;
	}
	return false;
}

bool net_match_is_valid(const net_match_type* match) {
	for (int i = 0; i < MATCH_RULE_COUNT; ++i) {
		// The table points to net_config: look at the same place of "match".
		int value = *(const int*)((const char*)match + ((const char*)match_numbers[i].value - (const char*)&net_config.match));
		if (value < match_numbers[i].min || value > match_numbers[i].max) return false;
	}
	return match->potions >= NET_POTIONS_ALL && match->potions <= NET_POTIONS_NONE;
}

static bool parse_port(const char* text, uint16_t* port) {
	char* end = NULL;
	long value = strtol(text, &end, 10);
	if (end == text || *end != '\0' || value < 1 || value > 65535) return false;
	*port = (uint16_t)value;
	return true;
}

static bool parse_number(const char* text, int min, int max, int* number) {
	char* end = NULL;
	long value = strtol(text, &end, 10);
	if (end == text || *end != '\0' || value < min || value > max) return false;
	*number = (int)value;
	return true;
}

net_change_type net_match_change(const char* rule, const char* value, bool apply, char* error, int error_size) {
	if (strcmp(rule, "potions") == 0) {
		int kind = NET_POTIONS_ALL;
		while (kind <= NET_POTIONS_NONE && strcmp(value, potion_names[kind]) != 0) ++kind;
		if (kind > NET_POTIONS_NONE) {
			snprintf(error, error_size, "!potions all, original, healing or none");
			return NET_CHANGE_WRONG;
		}
		if (apply) net_config.match.potions = kind;
		return NET_CHANGE_OK;
	}
	for (int i = 0; i < MATCH_RULE_COUNT; ++i) {
		if (strcmp(rule, match_numbers[i].option + 1) != 0) continue;
		int number;
		if (!parse_number(value, match_numbers[i].min, match_numbers[i].max, &number)) {
			snprintf(error, error_size, "!%s needs a number from %d to %d. Now it is %d", rule, match_numbers[i].min, match_numbers[i].max, *match_numbers[i].value);
			return NET_CHANGE_WRONG;
		}
		if (apply) *match_numbers[i].value = number;
		return NET_CHANGE_OK;
	}
	return NET_CHANGE_UNKNOWN;
}

// Copies a text. Returns false if it is empty or doesn't fit.
static bool copy_text(char* dst, size_t size, const char* src) {
	size_t length = strlen(src);
	if (length == 0 || length >= size) return false;
	memcpy(dst, src, length + 1);
	return true;
}

// Copies a name. If it is too long it gets cut, and if it is empty the previous one is kept:
// an unusual nickname (for example, one sent by NukemNet) must not prevent playing.
static void copy_name(char* dst, size_t size, const char* src) {
	size_t length = strlen(src);
	if (length == 0) return;
	if (length >= size) {
		length = size - 1;
		// Don't cut a multi-byte UTF-8 letter in half.
		while (length > 0 && ((unsigned char)src[length] & 0xC0) == 0x80) --length;
	}
	memcpy(dst, src, length);
	dst[length] = '\0';
}

// Splits "address:port". The port is optional.
static bool parse_address(const char* text) {
	char buffer[NET_HOSTNAME_SIZE + 8];
	if (!copy_text(buffer, sizeof(buffer), text)) return false;
	char* colon = strrchr(buffer, ':');
	if (colon != NULL) {
		*colon = '\0';
		if (!parse_port(colon + 1, &net_config.port)) return false;
	}
	return copy_text(net_config.address, sizeof(net_config.address), buffer);
}

void net_config_load(FILE* file) {
	char line[NET_MAP_LIST_SIZE + 40], key[16], value[NET_MAP_LIST_SIZE];
	if (file == NULL) return; // it is optional
	while (fgets(line, sizeof(line), file) != NULL) {
		if (sscanf(line, " %15[a-z] = %999[^\r\n]", key, value) != 2) continue; // comments and empty lines
		size_t length = strlen(value);
		while (length > 0 && value[length - 1] == ' ') value[--length] = '\0';
		if (strcmp(key, "name") == 0) copy_name(net_config.player_name, sizeof(net_config.player_name), value);
		if (strcmp(key, "updates") == 0) net_config.updates = strcmp(value, "off") != 0;
		if (strcmp(key, "demos") == 0) net_config.demos = strcmp(value, "off") != 0;
		if (strcmp(key, "votes") == 0) net_config.votes = strcmp(value, "off") != 0;
		if (strcmp(key, "team") == 0) parse_team(value);
		if (strcmp(key, "maps") == 0) copy_text(net_config.map_list, sizeof(net_config.map_list), value);
		if (strcmp(key, "master") == 0) copy_text(net_config.master, sizeof(net_config.master), value);
	}
	fclose(file);
}

bool net_config_save(FILE* file) {
	if (file == NULL) return false;
	fprintf(file, "# NetPoP settings\n");
	fprintf(file, "# name: what the other players see\n");
	fprintf(file, "# team: red, blue or auto, for deathmatch with teams\n");
	fprintf(file, "# master: another server with the list of rooms, for example 203.0.113.5:27100, or off\n");
	fprintf(file, "# updates: on or off. Look for new versions and install them\n");
	fprintf(file, "# demos: on or off. In the rooms that you create, the players may record the matches\n");
	fprintf(file, "# votes: on or off. In the rooms that you create, the players may vote with commands in the chat, like !map\n");
	fprintf(file, "# maps: only for the dedicated server, in deathmatch. They are played one after the other, in this order.\n");
	fprintf(file, "#   Names of the files in the folder \"levels\", separated by commas, or all\n");
	fprintf(file, "updates = %s\n", net_config.updates ? "on" : "off");
	fprintf(file, "demos = %s\n", net_config.demos ? "on" : "off");
	fprintf(file, "votes = %s\n", net_config.votes ? "on" : "off");
	fprintf(file, "name = %s\n", net_config.player_name);
	fprintf(file, "team = %s\n", team_names[net_config.team]);
	if (net_config.map_list[0] != '\0') fprintf(file, "maps = %s\n", net_config.map_list);
	else fprintf(file, "# maps = arena1, arena2\n");
	// The usual one is not saved: it may change in another version.
	fprintf(file, "%smaster = %s\n", strcmp(net_config.master, NET_DEFAULT_MASTER) != 0 ? "" : "# ", net_config.master);
	return fclose(file) == 0;
}

bool net_config_save_updates(const char* path) {
	static char lines[32 * 1024];
	size_t size = 0;
	FILE* file = fopen(path, "r");
	if (file != NULL) {
		char line[NET_MAP_LIST_SIZE + 40], key[16];
		while (fgets(line, sizeof(line), file) != NULL) {
			size_t length = strlen(line);
			if (sscanf(line, " %15[a-z] =", key) == 1 && strcmp(key, "updates") == 0) continue;
			if (size + length + 2 > sizeof(lines)) {
				fclose(file);
				return false;
			}
			memcpy(lines + size, line, length);
			size += length;
		}
		fclose(file);
		if (size > 0 && lines[size - 1] != '\n') lines[size++] = '\n';
	}
	file = fopen(path, "w");
	if (file == NULL) return false;
	bool ok = fwrite(lines, 1, size, file) == size;
	fprintf(file, "updates = %s\n", net_config.updates ? "on" : "off");
	return fclose(file) == 0 && ok;
}

static bool add_map(const char* text, size_t length) {
	while (length > 0 && text[0] == ' ') ++text, --length;
	while (length > 0 && text[length - 1] == ' ') --length;
	if (length == 0) return true;
	if (length >= NET_PATH_SIZE || net_config.map_count == NET_MAX_MAPS) return false;
	char* map = net_config.maps[net_config.map_count++];
	memcpy(map, text, length);
	map[length] = '\0';
	return true;
}

// The maps of netpop.cfg, separated by commas.
static void add_map_list(void) {
	for (const char* text = net_config.map_list; ; ) {
		size_t length = strcspn(text, ",");
		if (!add_map(text, length)) printf("[net] There are too many maps in netpop.cfg, or a name is too long: ignored\n");
		if (text[length] == '\0') break;
		text += length + 1;
	}
}

bool net_cli_parse(int* argc, char** argv, char* error, int error_size) {
	int kept = 1; // argv[0] is the program name
	bool want_host = false;
	bool want_connect = false;
	bool has_levels = false; // the levels were chosen in the command line

	for (int i = 1; i < *argc; ++i) {
		const char* option = argv[i];
		const char* value = (i + 1 < *argc) ? argv[i + 1] : NULL;

		if (strcmp(option, "-host") == 0 || strcmp(option, "-dedicated") == 0) {
			want_host = true;
			if (strcmp(option, "-dedicated") == 0) net_config.dedicated = true;
			// The port is optional: "-host" or "-host 27015".
			if (value != NULL && value[0] >= '0' && value[0] <= '9') {
				if (!parse_port(value, &net_config.port)) {
					snprintf(error, error_size, "The port \"%s\" is not valid. It must be a number between 1 and 65535.", value);
					return false;
				}
				++i;
			}
			continue;
		}

		if (strcmp(option, "-spectate") == 0) {
			net_config.spectate = true;
			continue;
		}

		// A replay dropped on the program, or opened with it.
		size_t length = strlen(option);
		if (i == 1 && length > 4 && strcmp(&option[length - 4], ".npd") == 0) {
			if (copy_text(net_config.demo_path, sizeof(net_config.demo_path), option)) continue;
			snprintf(error, error_size, "The name of the replay is too long.");
			return false;
		}

		if (strcmp(option, "-rooms") == 0) {
			net_config.show_rooms = true;
			continue;
		}
		if (strcmp(option, "-nukemnet") == 0) {
			net_config.from_nukemnet = true;
			continue;
		}

		bool is_connect = strcmp(option, "-connect") == 0;
		bool is_name = strcmp(option, "-name") == 0;
		bool is_room = strcmp(option, "-room") == 0;
		bool is_levelset = strcmp(option, "-levelset") == 0;
		bool is_mode = strcmp(option, "-mode") == 0;
		bool is_master = strcmp(option, "-master") == 0;
		bool is_team = strcmp(option, "-team") == 0;
		bool is_potions = strcmp(option, "-potions") == 0;
		bool is_map = strcmp(option, "-map") == 0;
		int number = 0;
		while (number < MATCH_NUMBER_COUNT && strcmp(option, match_numbers[number].option) != 0) ++number;
		bool is_number = number < MATCH_NUMBER_COUNT;

		if (!is_connect && !is_name && !is_room && !is_levelset && !is_mode && !is_master && !is_team && !is_potions && !is_map && !is_number) {
			argv[kept++] = argv[i]; // not ours: leave it for SDLPoP
			continue;
		}
		if (value == NULL) {
			snprintf(error, error_size, "Missing value after %s.", option);
			return false;
		}
		++i;
		if (is_levelset || strcmp(option, "-arena") == 0) has_levels = true;

		bool ok = true;
		if (is_connect) {
			want_connect = true;
			ok = parse_address(value);
		} else if (is_map) {
			ok = value[0] != '\0' && add_map(value, strlen(value));
		} else if (is_name) {
			copy_name(net_config.player_name, sizeof(net_config.player_name), value);
		} else if (is_room) {
			copy_name(net_config.room_name, sizeof(net_config.room_name), value);
		} else if (is_team) {
			if (!parse_team(value)) {
				snprintf(error, error_size, "The team \"%.100s\" is not valid. Use \"red\", \"blue\" or \"auto\".", value);
				return false;
			}
		} else if (is_master) {
			ok = copy_text(net_config.master, sizeof(net_config.master), value);
		} else if (is_mode) {
			if (strcmp(value, "race") == 0) {
				net_config.game_mode = NET_GAME_RACE;
			} else if (strcmp(value, "coop") == 0) {
				net_config.game_mode = NET_GAME_COOP;
			} else if (strcmp(value, "deathmatch") == 0) {
				net_config.game_mode = NET_GAME_DEATHMATCH;
			} else {
				snprintf(error, error_size, "The mode \"%.100s\" is not valid. Use \"race\", \"coop\" or \"deathmatch\".", value);
				return false;
			}
		} else if (is_number) {
			int min = match_numbers[number].min;
			int max = match_numbers[number].max;
			if (!parse_number(value, min, max, match_numbers[number].value)) {
				snprintf(error, error_size, "The value \"%.100s\" is not valid for %s. It must be a number between %d and %d.", value, option, min, max);
				return false;
			}
		} else if (is_potions) {
			int kind = NET_POTIONS_ALL;
			while (kind <= NET_POTIONS_NONE && strcmp(value, potion_names[kind]) != 0) ++kind;
			if (kind > NET_POTIONS_NONE) {
				snprintf(error, error_size, "The value \"%.100s\" is not valid for -potions. Use \"all\", \"original\", \"healing\" or \"none\".", value);
				return false;
			}
			net_config.match.potions = kind;
		} else {
			ok = copy_text(net_config.levelset_path, sizeof(net_config.levelset_path), value);
		}
		if (!ok) {
			snprintf(error, error_size, "The value \"%.100s\" is not valid for %s (empty, too long or malformed).", value, option);
			return false;
		}
	}

	argv[kept] = NULL;
	net_config.started_online = want_host || want_connect;
	*argc = kept;

	// NukemNet may still send the choices of the server after "Dedicated Server" was unticked.
	if (!net_config.dedicated && (net_config.video || net_config.audio || net_config.min_players != 1)) {
		printf("[net] -video, -audio and -minplayers only work with -dedicated: ignored\n");
		net_config.video = net_config.audio = 0;
		net_config.min_players = 1;
	}
	if (net_config.teams && net_config.game_mode != NET_GAME_DEATHMATCH) {
		printf("[net] -teams only works with -mode deathmatch: ignored\n");
		net_config.teams = 0;
	}
	if (net_config.map_count > 0 && (net_config.game_mode != NET_GAME_DEATHMATCH || want_connect)) {
		if (!want_connect) printf("[net] -map only works with -mode deathmatch: ignored\n");
		net_config.map_count = 0;
	}
	if (net_config.map_count == 0 && !has_levels && net_config.dedicated && net_config.game_mode == NET_GAME_DEATHMATCH) add_map_list();
	if (net_config.dedicated) {
		want_host = true;
		net_config.spectate = false; // it always watches
	}
	if (want_host && want_connect) {
		snprintf(error, error_size, "Use either -host (or -dedicated) or -connect, not both.");
		return false;
	}
	if (net_config.spectate && !want_host && !want_connect) {
		snprintf(error, error_size, "-spectate needs -connect or -host.");
		return false;
	}
	if (net_config.spectate && want_host && (!net_config.allow_spectators || net_config.max_spectators == 0)) {
		snprintf(error, error_size, "The host can't use -spectate if spectators are not allowed (-allowspec 0 or -maxspec 0).");
		return false;
	}
	if (net_config.show_rooms && (want_host || want_connect)) {
		snprintf(error, error_size, "-rooms can't be used with -host, -dedicated or -connect.");
		return false;
	}
	if (net_config.demo_path[0] != '\0' && (want_host || want_connect || net_config.show_rooms)) {
		snprintf(error, error_size, "A replay can't be opened with -host, -dedicated, -connect or -rooms.");
		return false;
	}
	if (want_host) net_config.mode = NET_MODE_HOST;
	if (want_connect) net_config.mode = NET_MODE_CLIENT;
	return true;
}
