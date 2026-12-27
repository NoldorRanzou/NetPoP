/*
NetPoP: opciones de arranque relacionadas con la red.
Este archivo forma parte de NetPoP, basado en SDLPoP (GPL v3 o posterior).
*/
#include "net_cli.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

net_config_type net_config = {
	.mode = NET_MODE_OFF,
	.port = NET_DEFAULT_PORT,
	.player_name = "Jugador",
	.room_name = "Sala de NetPoP",
};

static bool parse_port(const char* text, uint16_t* port) {
	char* end = NULL;
	long value = strtol(text, &end, 10);
	if (end == text || *end != '\0' || value < 1 || value > 65535) return false;
	*port = (uint16_t)value;
	return true;
}

// Copia un texto. Devuelve false si esta vacio o no cabe.
static bool copy_text(char* dst, size_t size, const char* src) {
	size_t length = strlen(src);
	if (length == 0 || length >= size) return false;
	memcpy(dst, src, length + 1);
	return true;
}

// Copia un nombre. Si es demasiado largo lo recorta y si esta vacio deja el que habia:
// un apodo raro (por ejemplo, el que envia NukemNet) no debe impedir jugar.
static void copy_name(char* dst, size_t size, const char* src) {
	size_t length = strlen(src);
	if (length == 0) return;
	if (length >= size) {
		length = size - 1;
		// No cortar por la mitad una letra UTF-8 de varios bytes (acentos, enes...).
		while (length > 0 && ((unsigned char)src[length] & 0xC0) == 0x80) --length;
	}
	memcpy(dst, src, length);
	dst[length] = '\0';
}

// Separa "direccion:puerto". El puerto es opcional.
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
	int kept = 1; // argv[0] es el nombre del programa
	bool want_host = false;
	bool want_connect = false;

	for (int i = 1; i < *argc; ++i) {
		const char* option = argv[i];
		const char* value = (i + 1 < *argc) ? argv[i + 1] : NULL;

		if (strcmp(option, "-host") == 0) {
			want_host = true;
			// El puerto es opcional: "-host" o "-host 27015".
			if (value != NULL && value[0] >= '0' && value[0] <= '9') {
				if (!parse_port(value, &net_config.port)) {
					snprintf(error, error_size, "El puerto \"%s\" no es correcto. Debe ser un numero entre 1 y 65535.", value);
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

		if (!is_connect && !is_name && !is_room && !is_levelset) {
			argv[kept++] = argv[i]; // no es nuestra: se la dejamos a SDLPoP
			continue;
		}
		if (value == NULL) {
			snprintf(error, error_size, "Falta un valor despues de %s.", option);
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
		} else {
			ok = copy_text(net_config.levelset_path, sizeof(net_config.levelset_path), value);
		}
		if (!ok) {
			snprintf(error, error_size, "El valor \"%.100s\" no es correcto para %s (vacio, demasiado largo o mal escrito).", value, option);
			return false;
		}
	}

	argv[kept] = NULL;
	*argc = kept;

	if (want_host && want_connect) {
		snprintf(error, error_size, "Usa -host o -connect, pero no los dos a la vez.");
		return false;
	}
	if (want_host) net_config.mode = NET_MODE_HOST;
	if (want_connect) net_config.mode = NET_MODE_CLIENT;
	return true;
}
