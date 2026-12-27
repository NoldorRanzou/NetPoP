/*
NetPoP: union entre el juego (SDLPoP) y el modulo de red.
Este archivo forma parte de NetPoP, basado en SDLPoP (GPL v3 o posterior).
*/
#include "../common.h"
#include "net.h"
#include "net_cli.h"
#include "net_game.h"

#define FIRST_LEVEL_RESOURCE 2000
#define LEVEL_RESOURCE_COUNT 16

static void fail(const char* message) {
	fprintf(stderr, "NetPoP: %s\n", message);
	fflush(stderr);
	SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "NetPoP", message, window_);
	quit(1);
}

void net_game_parse_options(int* argc, char** argv) {
	char error[256];
	if (!net_cli_parse(argc, argv, error, sizeof(error))) fail(error);
}

dat_type* net_game_open_levelset(void) {
	if (net_config.levelset_path[0] == '\0') return NULL;
	return open_dat(net_config.levelset_path, 1);
}

static bool has_any_level(const dat_type* dat) {
	if (dat->handle == NULL || dat->dat_table == NULL) return false;
	for (int i = 0; i < SDL_SwapLE16(dat->dat_table->res_count); ++i) {
		int id = SDL_SwapLE16(dat->dat_table->entries[i].id);
		if (id >= FIRST_LEVEL_RESOURCE && id < FIRST_LEVEL_RESOURCE + LEVEL_RESOURCE_COUNT) return true;
	}
	return false;
}

static uint32_t crc32_add(uint32_t crc, const byte* data, int size) {
	for (int i = 0; i < size; ++i) {
		crc ^= data[i];
		for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320u : 0);
	}
	return crc;
}

// Calcula una "huella" de los niveles tal como los carga el juego, vengan de un archivo .DAT o de una carpeta.
static uint32_t get_levels_crc(void) {
	uint32_t crc = 0xFFFFFFFFu;
	for (int i = 0; i < LEVEL_RESOURCE_COUNT; ++i) {
		int size = 0;
		data_location location = data_none;
		byte* data = load_from_opendats_alloc(FIRST_LEVEL_RESOURCE + i, "bin", &location, &size);
		byte number = (byte)i;
		if (data == NULL) continue;
		crc = crc32_add(crc, &number, 1);
		crc = crc32_add(crc, data, MIN(size, (int)sizeof(level_type)));
		free(data);
	}
	return ~crc;
}

void net_game_start(void) {
	char error[256];
	dat_type* original = open_dat("LEVELS.DAT", 0);
	dat_type* custom = net_game_open_levelset();
	if (custom != NULL && !has_any_level(custom)) {
		snprintf(error, sizeof(error), "\"%s\" no existe o no es un archivo de niveles.", net_config.levelset_path);
		fail(error);
	}
	uint32_t crc = get_levels_crc();
	if (custom != NULL) close_dat(custom);
	close_dat(original);

	if (net_config.mode == NET_MODE_OFF) return;
	printf("[red] Huella de los niveles: %08X\n", crc);
	if (!net_start(crc, error, sizeof(error))) fail(error);
	atexit(net_shutdown);
	net_game_update();
}

void net_game_update(void) {
	if (!net_update() || window_ == NULL) return;
	char title[200];
	snprintf(title, sizeof(title), "NetPoP - %s", net_get_status());
	SDL_SetWindowTitle(window_, title);
}
