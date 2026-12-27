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
	.kills = 10,
	.minutes = 10,
};

static bool parse_port(const char* text, uint16_t* port) {
	char* end = NULL;
	long value = strtol(text, &end, 10);
	if (end == text || *end != '\0' || value < 1 || value > 65535) return false;
	*port = (uint16_t)value;
	return true;
}

static bool parse_number(const char* text, int max, int* number) {
	char* end = NULL;
	long value = strtol(text, &end, 10);
	if (end == text || *end != '\0' || value < 1 || value > max) return false;
	*number = (int)value;
	return true;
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

bool net_cli_parse(int* argc, char** argv, char* error, int error_size) {
	int kept = 1; // argv[0] is the program name
	bool want_host = false;
	bool want_connect = false;

	for (int i = 1; i < *argc; ++i) {
		const char* option = argv[i];
		const char* value = (i + 1 < *argc) ? argv[i + 1] : NULL;

		if (strcmp(option, "-host") == 0) {
			want_host = true;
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

		bool is_connect = strcmp(option, "-connect") == 0;
		bool is_name = strcmp(option, "-name") == 0;
		bool is_room = strcmp(option, "-room") == 0;
		bool is_levelset = strcmp(option, "-levelset") == 0;
		bool is_mode = strcmp(option, "-mode") == 0;
		bool is_kills = strcmp(option, "-kills") == 0;
		bool is_minutes = strcmp(option, "-minutes") == 0;

		if (!is_connect && !is_name && !is_room && !is_levelset && !is_mode && !is_kills && !is_minutes) {
			argv[kept++] = argv[i]; // not ours: leave it for SDLPoP
			continue;
		}
		if (value == NULL) {
			snprintf(error, error_size, "Missing value after %s.", option);
			return false;
		}
		++i;

		bool ok = true;
		if (is_connect) {
			want_connect = true;
			ok = parse_address(value);
		} else if (is_name) {
			copy_name(net_config.player_name, sizeof(net_config.player_name), value);
		} else if (is_room) {
			copy_name(net_config.room_name, sizeof(net_config.room_name), value);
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
		} else if (is_kills || is_minutes) {
			int max = is_kills ? 99 : 60;
			if (!parse_number(value, max, is_kills ? &net_config.kills : &net_config.minutes)) {
				snprintf(error, error_size, "The value \"%.100s\" is not valid for %s. It must be a number between 1 and %d.", value, option, max);
				return false;
			}
		} else {
			ok = copy_text(net_config.levelset_path, sizeof(net_config.levelset_path), value);
		}
		if (!ok) {
			snprintf(error, error_size, "The value \"%.100s\" is not valid for %s (empty, too long or malformed).", value, option);
			return false;
		}
	}

	argv[kept] = NULL;
	*argc = kept;

	if (want_host && want_connect) {
		snprintf(error, error_size, "Use either -host or -connect, not both.");
		return false;
	}
	if (want_host) net_config.mode = NET_MODE_HOST;
	if (want_connect) net_config.mode = NET_MODE_CLIENT;
	return true;
}
