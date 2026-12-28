/*
NetPoP: glue between the game (SDLPoP) and the network module.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#include "../common.h"
#include "net.h"
#include "net_ban.h"
#include "net_browser.h"
#include "net_cli.h"
#include "net_coop.h"
#include "net_demo.h"
#include "net_dm.h"
#include "net_game.h"
#include "net_race.h"
#include "net_spec.h"
#include "net_update.h"
#include "net_vote.h"

#include <signal.h>
#ifdef _WIN32
#include <windows.h>
#endif

#define FIRST_LEVEL_RESOURCE 2000
#define LEVEL_RESOURCE_COUNT NET_LEVEL_COUNT

static void fail(const char* message) {
	fprintf(stderr, "NetPoP: %s\n", message);
	fflush(stderr);
	if (!net_config.server_program) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "NetPoP", message, window_);
	quit(1);
}

// ---- Dedicated server ----

static volatile sig_atomic_t stop_wanted = 0;

static void on_stop_signal(int number) {
	(void)number; // not used in all systems
	stop_wanted = 1; // net_game_update() closes the room in an orderly way
#ifdef _WIN32
	if (number == SIGBREAK) Sleep(3000); // Windows ends the program as soon as this function returns
#endif
}

static void prepare_server(void) {
	// The game runs as usual, but SDL draws and plays nothing.
	if (!net_config.video) SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
	if (!net_config.audio) SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
#ifdef _WIN32
	// NetPoP.exe has no console. Without a window, there would be no way to see or close the server.
	bool has_output = GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) != FILE_TYPE_UNKNOWN;
	if (!net_config.server_program && !net_config.video && !has_output && AllocConsole()) {
		SetConsoleTitleA("NetPoP dedicated server");
		freopen("CONOUT$", "w", stdout);
		freopen("CONOUT$", "w", stderr);
	}
	SetConsoleOutputCP(CP_UTF8); // names and chat
	signal(SIGBREAK, on_stop_signal); // the console was closed
#else
	if (signal(SIGHUP, on_stop_signal) == SIG_IGN) signal(SIGHUP, SIG_IGN); // the terminal was closed, but nohup allows it
	signal(SIGTTIN, SIG_IGN); // in the background, it just has no commands
#endif
	signal(SIGINT, on_stop_signal);
	signal(SIGTERM, on_stop_signal);
	setvbuf(stdout, NULL, _IONBF, 0);
}

int net_game_filter_key(int key) {
	if (!net_config.dedicated) return key;
	switch (key) { // nothing that stops the game
		case SDL_SCANCODE_LEFT:
		case SDL_SCANCODE_RIGHT:
		case SDL_SCANCODE_S | WITH_CTRL:
			return key;
		default:
			return 0;
	}
}

// Next to the program.
static bool get_program_path(char* path, int size, const char* name) {
	char* folder = SDL_GetBasePath();
	if (folder == NULL) return false;
	snprintf(path, size, "%s%s", folder, name);
	SDL_free(folder);
	return true;
}

static bool get_config_path(char* path, int size) {
	return get_program_path(path, size, "netpop.cfg");
}

bool net_game_save_config(void) {
	char path[POP_MAX_PATH];
	return get_config_path(path, sizeof(path)) && net_config_save(fopen(path, "w"));
}

bool net_game_save_updates(void) {
	char path[POP_MAX_PATH];
	return get_config_path(path, sizeof(path)) && net_config_save_updates(path);
}

// Version 0.9 still used the names of SDLPoP: keep the settings of the player.
static void rename_old_files(void) {
#ifdef _WIN32
	static const struct { const wchar_t *old_name, *new_name; DWORD flags; } files[] = {
		{L"SDLPoP.ini", L"NetPoP.ini", MOVEFILE_REPLACE_EXISTING}, // the new one has just arrived with the update
		{L"SDLPoP.cfg", L"settings.cfg", 0},
	};
	wchar_t folder[MAX_PATH], old_path[MAX_PATH], new_path[MAX_PATH];
	DWORD length = GetModuleFileNameW(NULL, folder, MAX_PATH);
	if (length == 0 || length >= MAX_PATH - 20) return;
	while (length > 0 && folder[length - 1] != L'\\') --length;
	folder[length] = L'\0';
	for (int i = 0; i < COUNT(files); ++i) {
		swprintf(old_path, MAX_PATH, L"%ls%ls", folder, files[i].old_name);
		swprintf(new_path, MAX_PATH, L"%ls%ls", folder, files[i].new_name);
		MoveFileExW(old_path, new_path, files[i].flags); // usually there is nothing to rename
	}
#endif
}

void net_game_parse_options(int* argc, char** argv) {
	rename_old_files();
	char error[256];
	char path[POP_MAX_PATH];
	if (get_config_path(path, sizeof(path))) {
		FILE* file = fopen(path, "r");
		bool is_new_server = file == NULL && (net_config.server_program || (*argc > 1 && strcmp(argv[1], "-dedicated") == 0));
		net_config_load(file);
		if (is_new_server) net_config_save(fopen(path, "w")); // so that its owner sees what can be changed
	}
	if (!net_cli_parse(argc, argv, error, sizeof(error))) fail(error);
	if (net_config.dedicated) {
		net_update_supervise_server();
		prepare_server();
	}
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

static net_levels_type my_levels;

// Reads the levels as the game loads them, whether from a .DAT file or from a folder, and calculates their fingerprint.
static void read_levels(void) {
	memset(&my_levels, 0, sizeof(my_levels));
	uint32_t crc = 0xFFFFFFFFu;
	for (int i = 0; i < LEVEL_RESOURCE_COUNT; ++i) {
		int size = 0;
		data_location location = data_none;
		byte* data = load_from_opendats_alloc(FIRST_LEVEL_RESOURCE + i, "bin", &location, &size);
		byte number = (byte)i;
		if (data == NULL) continue;
		crc = crc32_add(crc, &number, 1);
		size = MIN(size, NET_LEVEL_SIZE);
		crc = crc32_add(crc, data, size);
		memcpy(my_levels.data[i], data, size);
		my_levels.sizes[i] = (uint16_t)size;
		free(data);
	}
	my_levels.crc = ~crc;
}

bool net_game_load_host_level(int number) {
	static byte data[NET_LEVEL_SIZE];
	int size = net_get_host_level(number, data);
	if (size == 0) return false;
	memset(&level, 0, sizeof(level));
	memcpy(&level, data, size);
	// It comes from another computer: impossible values must not break the game.
	if (level.start_room < 1 || level.start_room > ROOMCOUNT) level.start_room = 1;
	if (level.start_pos >= 30) level.start_pos = 0;
	if (level.start_dir != dir_0_right) level.start_dir = dir_FF_left;
	for (int i = 0; i < 720; ++i) {
		if ((level.fg[i] & 0x1F) == 31) level.fg[i] = tiles_0_empty;
	}
	for (int i = 0; i < 256; ++i) {
		int room = (level.doorlinks1[i] & 0x60) >> 5 | (level.doorlinks2[i] & 0xE0) >> 3;
		if (room < 1 || room > ROOMCOUNT) {
			level.doorlinks1[i] = (level.doorlinks1[i] & 0x80) | 1 << 5; // room 1, tile 0
			level.doorlinks2[i] = 0;
		} else if ((level.doorlinks1[i] & 0x1F) >= 30) {
			level.doorlinks1[i] &= 0xE0;
		}
	}
	for (int i = 0; i < ROOMCOUNT; ++i) {
		byte* links = (byte*)&level.roomlinks[i];
		for (int j = 0; j < 4; ++j) {
			if (links[j] > ROOMCOUNT) links[j] = 0;
		}
		if (level.guards_dir[i] != (byte)dir_0_right) level.guards_dir[i] = (byte)dir_FF_left;
		if (level.guards_skill[i] >= NUM_GUARD_SKILLS) level.guards_skill[i] = 3;
		if ((level.guards_color[i] & 0x0F) > 7) level.guards_color[i] = 0;
	}
	return true;
}

bool net_game_is_online(void) {
	return net_config.mode != NET_MODE_OFF;
}

bool net_game_skips_info(void) {
	return net_game_is_online() || net_config.show_rooms;
}

// The host's fixes, one bit for each.
static uint64_t pack_fixes(void) {
	uint64_t bits = 0;
	if (!use_fixes_and_enhancements) return 0;
	for (size_t i = 0; i < MIN(sizeof(fixes_saved), 64); ++i) {
		if (((const byte*)&fixes_saved)[i]) bits |= (uint64_t)1 << i;
	}
	return bits;
}

// ---- Maps of a deathmatch, one after the other ----

static char maps[128][NET_PATH_SIZE];
static int map_count = 0;
static int current_map = 0;
static bool is_cycle = false; // each match has the next map. Otherwise, only if somebody chooses another one
static int chosen_map = -1;

static bool can_open(const char* path) {
	FILE* file = fopen(path, "rb");
	if (file != NULL) fclose(file);
	return file != NULL;
}

// Without the folder and the extension.
static void get_map_name(const char* path, char* name, int size) {
	for (const char* c = path; *c != '\0'; ++c) {
		if (*c == '/' || *c == '\\') path = c + 1;
	}
	snprintf(name, size, "%s", path);
	char* dot = strrchr(name, '.');
	if (dot != NULL && dot != name) *dot = '\0';
}

static void add_map(const char* path) {
	for (int i = 0; i < map_count; ++i) {
		if (strcmp(maps[i], path) == 0) return;
	}
	if (map_count < COUNT(maps) && strlen(path) < NET_PATH_SIZE) strcpy(maps[map_count++], path);
}

static void add_all_maps(void) {
	char folder[POP_MAX_PATH], path[POP_MAX_PATH + 300];
	snprintf(folder, sizeof(folder), "%s", locate_file("levels"));
	directory_listing_type* listing = create_directory_listing_and_find_first_file(folder, "dat");
	if (listing == NULL) return;
	do {
		snprintf(path, sizeof(path), "%s/%s", folder, get_current_filename_from_directory_listing(listing));
		add_map(path);
	} while (find_next_file(listing));
	close_directory_listing(listing);
}

// Finds the files of the maps that the host has chosen.
static void find_maps(void) {
	map_count = current_map = 0;
	is_cycle = true;
	for (int i = 0; i < net_config.map_count; ++i) {
		const char* name = net_config.maps[i];
		if (strcmp(name, "all") == 0) {
			add_all_maps();
			continue;
		}
		static const char* const places[] = {"levels/%s.dat", "levels/%s", "%s", "%s.dat"};
		bool found = false;
		for (int j = 0; j < COUNT(places) && !found; ++j) {
			char path[POP_MAX_PATH];
			snprintf(path, sizeof(path), places[j], name);
			const char* located = locate_file(path);
			found = can_open(located);
			if (found) add_map(located);
		}
		if (!found) net_log("The map \"%s\" does not exist: ignored", name);
	}
}

static bool has_first_level(const dat_type* dat) {
	if (dat->handle == NULL || dat->dat_table == NULL) return false;
	for (int i = 0; i < SDL_SwapLE16(dat->dat_table->res_count); ++i) {
		if (SDL_SwapLE16(dat->dat_table->entries[i].id) == FIRST_LEVEL_RESOURCE + 1) return true;
	}
	return false;
}

// Reads the first map that works, starting with number "index". The others are forgotten.
static bool open_map(int index) {
	while (map_count > 0) {
		index %= map_count;
		dat_type* original = open_dat("LEVELS.DAT", 0);
		dat_type* map = open_dat(maps[index], 1);
		bool ok = has_first_level(map);
		if (ok) read_levels();
		close_dat(map);
		close_dat(original);
		if (ok) {
			current_map = index;
			snprintf(net_config.levelset_path, sizeof(net_config.levelset_path), "%s", maps[index]);
			return true;
		}
		net_log("The map \"%s\" can't be used, because it has no level 1: ignored", maps[index]);
		memmove(maps[index], maps[index + 1], (size_t)(map_count - index - 1) * sizeof(maps[0]));
		--map_count;
	}
	return false;
}

static int get_next_map(void) {
	return chosen_map >= 0 ? chosen_map : is_cycle ? (current_map + 1) % map_count : current_map;
}

static void announce_map(void) {
	if (map_count < 2) return;
	char name[NET_MAP_NAME_SIZE], next[NET_MAP_NAME_SIZE];
	get_map_name(maps[current_map], name, sizeof(name));
	get_map_name(maps[get_next_map()], next, sizeof(next));
	net_set_map(name, next);
}

// Host: another match is about to start.
static void go_to_next_map(void) {
	static net_levels_type old;
	if (net_config.mode != NET_MODE_HOST || map_count < 2) return;
	int next = get_next_map();
	chosen_map = -1;
	if (next == current_map) return;
	old = my_levels;
	if (!open_map(next)) return;
	net_levels_changed(&old);
	announce_map();
}

// The host has chosen only one map: a vote can still change it.
static void find_other_maps(void) {
	is_cycle = false;
	map_count = current_map = 0;
	add_map(net_config.levelset_path);
	add_all_maps();
	for (int i = 1; i < map_count; ++i) { // it may be there twice
		char first[NET_MAP_NAME_SIZE], name[NET_MAP_NAME_SIZE];
		get_map_name(maps[0], first, sizeof(first));
		get_map_name(maps[i], name, sizeof(name));
		if (SDL_strcasecmp(first, name) != 0) continue;
		memmove(maps[i], maps[i + 1], (size_t)(map_count - i - 1) * sizeof(maps[0]));
		--map_count;
		break;
	}
}

int net_game_get_next_map(void) {
	if (map_count == 0) return 0;
	return net_get_race(NULL) ? get_next_map() : current_map; // between two matches, it has already changed
}

int net_game_find_maps_for_room(int mode) {
	bool is_deathmatch = mode >= NET_GAME_DEATHMATCH;
	map_count = 0;
	if (!net_game_uses_sample_arena()) add_map(net_config.levelset_path); // chosen by the player with -levelset
	else if (!is_deathmatch) add_map("");
	add_all_maps();
	int usual = 0;
	for (int i = 1; i < map_count; ++i) {
		char name[NET_MAP_NAME_SIZE];
		get_map_name(maps[i], name, sizeof(name));
		bool is_arena = strcmp(name, "arena1") == 0 || strcmp(name, "arena2") == 0;
		if (is_deathmatch) {
			if (is_arena && net_game_uses_sample_arena() && name[5] == '0' + net_config.arena) usual = i;
		} else if (is_arena) { // these are only for fighting
			memmove(maps[i], maps[i + 1], (size_t)(map_count - i - 1) * sizeof(maps[0]));
			--map_count;
			--i;
		}
	}
	return usual;
}

int net_game_get_map_count(void) {
	return map_count;
}

void net_game_get_map(int index, char* name, int size) {
	get_map_name(maps[index], name, size);
}

void net_game_choose_map(int index) {
	if (index < 0 || index >= map_count) return;
	chosen_map = index;
	announce_map();
}

static enum { DONT_RESTART, RESTART, RESTART_WITH_NEXT_MAP } wanted_restart = DONT_RESTART;

void net_game_restart_match(bool next_map) {
	wanted_restart = next_map ? RESTART_WITH_NEXT_MAP : RESTART; // done in net_game_check_race()
}

void net_game_stop_server(void) {
	stop_wanted = 1;
}

static bool uses_default_arena = false;

bool net_game_uses_sample_arena(void) {
	return uses_default_arena || net_config.levelset_path[0] == '\0';
}

// Reads the levels again, because the default ones depend on the mode.
static bool open_room(char* error, int error_size) {
	if (uses_default_arena) net_config.levelset_path[0] = '\0';
	uses_default_arena = false;
	if (net_config.mode == NET_MODE_HOST && net_config.game_mode == NET_GAME_DEATHMATCH && net_config.levelset_path[0] == '\0') {
		uses_default_arena = true;
		snprintf(net_config.levelset_path, sizeof(net_config.levelset_path), "%s", locate_file(net_config.arena == 2 ? "levels/arena2.dat" : "levels/arena1.dat"));
	}
	map_count = 0;
	chosen_map = -1;
	wanted_restart = DONT_RESTART;
	if (net_config.mode == NET_MODE_HOST) {
		char path[POP_MAX_PATH];
		if (get_program_path(path, sizeof(path), "bans.txt")) net_ban_open(path);
	}
	if (net_config.mode == NET_MODE_HOST && net_config.game_mode == NET_GAME_DEATHMATCH && net_config.map_count > 0) {
		uses_default_arena = true; // another room chooses its levels again
		find_maps();
		if (!open_map(0)) {
			snprintf(error, error_size, "None of the chosen maps can be used. They must be files of the folder \"levels\", or complete paths.");
			return false;
		}
		net_log("Levels fingerprint: %08X", my_levels.crc);
		net_set_options(pack_fixes());
		if (!net_start(&my_levels, error, error_size)) return false;
		announce_map();
		return true;
	}
	dat_type* original = open_dat("LEVELS.DAT", 0);
	dat_type* levelset = net_game_open_levelset();
	bool ok = levelset == NULL || has_any_level(levelset);
	if (ok) read_levels();
	else snprintf(error, error_size, "\"%s\" does not exist or is not a level file.", net_config.levelset_path);
	if (levelset != NULL) close_dat(levelset);
	close_dat(original);

	if (!ok || net_config.mode == NET_MODE_OFF) return ok;
	net_log("Levels fingerprint: %08X", my_levels.crc);
	net_set_options(pack_fixes());
	if (net_config.mode == NET_MODE_HOST && net_config.game_mode == NET_GAME_DEATHMATCH) find_other_maps();
	return net_start(&my_levels, error, error_size);
}

void net_game_start(void) {
	char error[256];
	if (!open_room(error, sizeof(error))) fail(error);
	atexit(net_shutdown);
	net_demo_start();
	if (net_config.dedicated) net_vote_open_console();
	if (net_config.demo_path[0] != '\0' && !net_demo_play(net_config.demo_path, error, sizeof(error))) fail(error);
	if (check_param("validate") == NULL) net_update_start();
	// The server and the room list wait in the title.
	if (net_config.dedicated || net_config.show_rooms) custom->skip_title = 0;
	net_game_update();
}

void net_game_leave_room(void) {
	net_leave_room();
	net_config.mode = NET_MODE_OFF;
	net_config.spectate = false;
	if (window_ != NULL) SDL_SetWindowTitle(window_, "NetPoP");
}

bool net_game_join(int port, char* error, int error_size) {
	bool spectate = net_config.spectate;
	net_game_leave_room();
	net_config.spectate = spectate;
	net_config.port = (uint16_t)port;
	net_config.mode = NET_MODE_CLIENT;
	if (open_room(error, error_size)) return true;
	net_game_leave_room();
	return false;
}

bool net_game_create_room(int mode, const char* name, int map, char* error, int error_size) {
	static char path[NET_PATH_SIZE], user_path[NET_PATH_SIZE];
	bool has_user_path = !net_game_uses_sample_arena();
	snprintf(user_path, sizeof(user_path), "%s", net_config.levelset_path);
	snprintf(path, sizeof(path), "%s", map >= 0 && map < map_count ? maps[map] : "");
	net_game_leave_room();
	net_config.map_count = 0;
	if (map >= map_count && map_count > 1) {
		net_config.map_count = 1;
		strcpy(net_config.maps[0], "all");
	}
	net_config.mode = NET_MODE_HOST;
	net_config.teams = mode == NET_ROOM_MODE_TEAMS;
	net_config.game_mode = net_config.teams ? NET_GAME_DEATHMATCH : (net_game_mode_type)mode;
	snprintf(net_config.room_name, sizeof(net_config.room_name), "%s", name);
	bool is_user_path = has_user_path && strcmp(path, user_path) == 0;
	// Another room on this computer may be using the first port.
	for (int i = 0; i < 10; ++i) {
		net_config.port = (uint16_t)(NET_DEFAULT_PORT + i);
		uses_default_arena = false;
		snprintf(net_config.levelset_path, sizeof(net_config.levelset_path), "%s", path);
		bool ok = open_room(error, error_size);
		if (!is_user_path) uses_default_arena = true; // another room chooses its levels again
		if (ok) return true;
	}
	net_game_leave_room();
	return false;
}

// ---- Options ----

sbyte net_game_is_offline = 1;

// In a room, everybody uses the fixes of the host and the original values of everything else.
// The options of the player don't change: they come back when leaving the room.
static void update_options(void) {
	static fixes_options_type room_fixes;
	bool offline = net_get_my_id() < 0;
	if (!offline) {
		uint64_t bits = net_get_options();
		for (size_t i = 0; i < MIN(sizeof(room_fixes), 64); ++i) ((byte*)&room_fixes)[i] = (bits >> i) & 1;
		fixes = &room_fixes;
		custom = &custom_defaults;
	} else if (!net_game_is_offline) {
		turn_fixes_and_enhancements_on_off(use_fixes_and_enhancements);
		turn_custom_options_on_off(use_custom_options);
	}
	net_game_is_offline = offline;
}

bool net_game_cheats_enabled(void) {
	return cheats_enabled && net_get_my_id() < 0;
}

bool net_game_uses_copyprot(void) {
	return enable_copyprot && net_get_my_id() < 0;
}

bool net_game_blocks_key(int key) {
	if (net_get_my_id() < 0) return false;
	switch (key & ~WITH_SHIFT) {
		case SDL_SCANCODE_L:
			if (!(key & WITH_SHIFT)) return false;
			break;
		case SDL_SCANCODE_G | WITH_CTRL: // in co-op, it is useful to go on another day
			if (net_shares_level() && !net_is_deathmatch()) return false;
			break;
		case SDL_SCANCODE_R | WITH_CTRL:
			if (start_level < 0 || !net_game_must_confirm_lobby() || net_game_lobby_confirmed) return false;
			net_game_show_message("", "TO LEAVE, USE THE MENU: ESC");
			return true;
		case SDL_SCANCODE_TAB: // the title: play a recording
			return start_level < 0;
		case SDL_SCANCODE_TAB | WITH_CTRL:
			if (start_level >= 0 && !net_is_playing_demo()) net_demo_toggle();
			return true;
		default:
			return false;
	}
	if (start_level >= 0) net_game_show_message("", "NOT AVAILABLE ONLINE");
	return true;
}

static net_state_type last_state;
static Uint32 last_state_time;
static bool is_stopped = false; // this game or another one is paused

void net_game_update(void) {
	if (stop_wanted) {
		net_log("Closing the server");
		quit(0);
	}
	// While the game is stopped, show the others that we are still here.
	if (is_stopped && net_coop_active() && !net_spec_active() && SDL_GetTicks() - last_state_time > 400) {
		last_state_time = SDL_GetTicks();
		net_send_state(&last_state);
	}
	bool changed = net_update();
	net_update_server_tick();
	update_options();
	net_demo_update();
	net_vote_update();
	if (!changed || window_ == NULL) return;
	char title[200];
	snprintf(title, sizeof(title), "NetPoP - %s", net_get_status());
	SDL_SetWindowTitle(window_, title);
}

// ---- Race ----

static bool clock_pending = false; // the next new game must use the race clock

static void prepare_start(void) {
	dont_reset_time = 0;
	need_quotes = 0;
#ifdef USE_MENU
	if (is_menu_shown) menu_was_closed();
#endif
#ifdef USE_FADE
	if (is_global_fading) {
		fade_palette_buffer->proc_restore_free(fade_palette_buffer);
		is_global_fading = 0;
	}
#endif
}

#ifdef USE_REPLAY
extern byte replay_file_open; // replay.c
extern int current_replay_number;
byte open_replay_file(const char* filename);
#endif

bool net_game_play_replay(const char* path, char* error, int error_size) {
#ifdef USE_REPLAY
	if (!enable_replay) {
		snprintf(error, error_size, "Replays are disabled in the settings of the game");
		return false;
	}
	net_game_leave_room();
	if (open_replay_file(path)) {
		current_replay_number = -1; // Tab doesn't go to the next one
		start_replay();
	}
	if (replaying) {
		prepare_start();
		start_game(); // doesn't return
	}
	if (replay_file_open) snprintf(error, error_size, "The replay could not be played");
	else
#endif
	snprintf(error, error_size, "The replay could not be opened, or it comes from a different version");
	return false;
}

static void start_race_here(void) {
	net_race_type race;
	if (!net_get_race(&race)) return;
	clock_pending = true;
	start_level = race.level;
	prepare_start();
	start_game(); // doesn't return
}

#define START_DELAY 10    // seconds from the moment when there are enough players
#define FINISH_DELAY 30   // race: seconds to see the result
#define EMPTY_DELAY 10    // seconds without anybody before the match ends
static int start_delay = START_DELAY;

static bool has_passed(Uint32* since, int seconds) {
	if (*since == 0) *since = MAX(SDL_GetTicks(), 1);
	return SDL_GetTicks() - *since >= (Uint32)seconds * 1000;
}

void net_game_end_match(int next_delay) {
	if (!net_config.dedicated) return;
	net_log("The match has ended");
	start_delay = next_delay;
	net_end_race();
	start_level = -1;
	prepare_start();
	start_game(); // doesn't return
}

// A dedicated server starts and ends the matches by itself.
static void manage_matches(void) {
	static Uint32 ready_since = 0, empty_since = 0, finished_since = 0;
	if (net_get_race(NULL)) {
		ready_since = 0;
		if (net_count_players() + net_count_spectators() > 0) empty_since = 0;
		else if (has_passed(&empty_since, EMPTY_DELAY)) net_game_end_match(START_DELAY);
		if (net_shares_level() || !net_have_all_finished()) finished_since = 0;
		else if (has_passed(&finished_since, FINISH_DELAY)) net_game_end_match(START_DELAY);
		return;
	}
	empty_since = finished_since = 0;
	if (net_count_players() < MIN(net_config.min_players, net_get_max_players())) {
		ready_since = 0;
		return;
	}
	if (ready_since == 0) net_log("The match starts in %d seconds", start_delay);
	if (!has_passed(&ready_since, start_delay)) return;
	start_delay = START_DELAY;
	start_level = custom->first_level;
	prepare_start();
	start_game(); // doesn't return
}

void net_game_check_race(void) {
	if (net_demo_check()) {
		start_level = -1;
		prepare_start();
		start_game(); // doesn't return. The title shows the list of replays
	}
	if (chosen_map >= 0 && net_config.mode == NET_MODE_HOST && !net_get_race(NULL)) go_to_next_map(); // nobody is playing: now
	if (net_config.dedicated) manage_matches();
	if (wanted_restart != DONT_RESTART) {
		bool next_map = wanted_restart == RESTART_WITH_NEXT_MAP;
		wanted_restart = DONT_RESTART;
		if (net_config.mode == NET_MODE_HOST && net_get_race(NULL)) {
			if (next_map) go_to_next_map();
			start_level = custom->first_level;
			prepare_start();
			start_game(); // doesn't return
		}
	}
	if (net_dm_active() && net_dm_take_restart()) {
		go_to_next_map();
		start_level = current_level;
		prepare_start();
		start_game(); // doesn't return
	}
	if (net_take_race_stop() && start_level >= 0) net_game_back_to_lobby(); // doesn't return
	if (net_config.mode == NET_MODE_CLIENT && net_take_race_start()) start_race_here();
}

bool net_game_may_start(void) {
	if (net_config.dedicated) return false;
	if (net_get_my_id() < 0) return true; // outside a room you can play alone
	net_browser_open_lobby();
	return false;
}

bool net_game_lobby_confirmed = false;

bool net_game_must_confirm_lobby(void) {
	return net_config.mode == NET_MODE_HOST && net_get_race(NULL) && net_count_players() + net_count_spectators() > 1;
}

void net_game_show_title(void) {
	stop_sounds();
	start_level = -1;
	prepare_start();
	start_game(); // doesn't return
}

bool net_game_back_to_lobby(void) {
	net_game_lobby_confirmed = false;
	if (net_get_my_id() < 0 || net_is_playing_demo()) return false;
	if (net_config.mode == NET_MODE_HOST) {
		bool was_playing = net_get_race(NULL);
		net_stop_race();
		if (was_playing) go_to_next_map();
	}
	net_browser_open_lobby();
	start_level = -1;
	prepare_start();
	start_game(); // doesn't return
	return true;
}

void net_game_play_from_lobby(void) {
	if (net_config.dedicated || !net_race_may_start()) return;
	if (net_config.mode == NET_MODE_CLIENT) {
		start_race_here(); // a match in progress. Returns if there is none
		return;
	}
	start_level = custom->first_level;
	prepare_start();
	start_game(); // doesn't return
}

void net_game_new_game(int level) {
	if (level > 0) net_browser_is_shown(); // closes the lobby, also for a spectator
	net_spec_new_game(level);
	if (net_config.mode == NET_MODE_HOST && level > 0 && !demo_mode) {
		if (net_config.game_mode == NET_GAME_DEATHMATCH) {
			// Negative minutes: the clock counts the time that has passed, without a limit.
			rem_min = (short)(net_config.match.minutes > 0 ? net_config.match.minutes : -1);
			rem_tick = 719;
		}
		net_race_type race = {.level = (uint8_t)level, .minutes = rem_min, .ticks = rem_tick, .match = net_config.match, .demos = net_config.demos};
		net_start_race(&race);
	}
	if (clock_pending) {
		net_race_type race;
		clock_pending = false;
		if (net_get_race(&race)) {
			rem_min = (short)race.minutes;
			rem_tick = (word)race.ticks;
			if (rem_min == 1 && rem_tick < 48) rem_tick = 48; // time to load the level
		}
	}
}

void net_game_level_finished(int level) {
	if (net_spec_active() || net_spec_is_jumping()) return;
	if (net_config.mode == NET_MODE_OFF || level == 0) return; // level 0 is the demo
	if (net_shares_level()) {
		if (level == NET_GAME_END && !net_is_deathmatch()) net_coop_game_finished();
	} else {
		net_send_level_finished(level);
	}
	net_game_update(); // the next cutscene can take a while: send it now
}

// The game font only has English characters: replace accented letters with plain ones.
void net_game_copy_name(char* dst, int size, const char* src) {
	static const char from[] = "áéíóúüñÁÉÍÓÚÜÑ¿¡"; // two bytes each
	static const char to[] = "aeiouunAEIOUUN?!";
	int length = 0;
	while (*src != '\0' && length < size - 1) {
		byte c = (byte)*src;
		if (c < 0x80) {
			dst[length++] = *src++;
			continue;
		}
		char letter = '?';
		for (int i = 0; to[i] != '\0'; ++i) {
			if (from[2*i] == src[0] && from[2*i + 1] == src[1]) letter = to[i];
		}
		dst[length++] = letter;
		do ++src; while (((byte)*src & 0xC0) == 0x80);
	}
	dst[length] = '\0';
}

const char* net_game_get_name(int id) {
	return id == net_get_my_id() ? net_config.player_name : net_get_player_name(id);
}

void net_game_show_message(const char* name, const char* rest) {
	char short_name[17];
	char text[80];
	net_game_copy_name(short_name, sizeof(short_name), name);
	// If the notice doesn't fit in the bottom line, SDLPoP would only show its end: shorten the name until it fits.
	int length = (int)strlen(short_name);
	do {
		short_name[length] = '\0';
		snprintf(text, sizeof(text), "%s%s", short_name, rest);
	} while (get_line_width(text, (int)strlen(text)) > rect_bottom_text.right - rect_bottom_text.left - 4 && --length > 0);
	display_text_bottom(text);
	text_time_total = 60; // 5 seconds
	text_time_remaining = 60;
}

static void show_next_place(void) {
	static int wait_ticks = 0;
	if (wait_ticks > 0) {
		--wait_ticks;
		return;
	}
	net_place_type place;
	if (!net_take_place(&place)) return;
	char text[64];
	const char* ordinal = place.place == 1 ? "ST" : place.place == 2 ? "ND" : place.place == 3 ? "RD" : "TH";
	if (place.level != NET_GAME_END) {
		snprintf(text, sizeof(text), ": LEVEL %d, %d%s PLACE", place.level, place.place, ordinal);
	} else if (place.place == 1) {
		snprintf(text, sizeof(text), " WINS THE RACE");
	} else {
		snprintf(text, sizeof(text), " FINISHES IN %d%s PLACE", place.place, ordinal);
	}
	net_game_show_message(place.name, text);
	wait_ticks = 24;
}

void net_game_tick(void) {
	if (net_config.mode == NET_MODE_OFF || current_level == 0) return;
	static byte tick = 0;
	bool coop = net_coop_active();
	net_spec_tick();
	if (coop) net_coop_tick();
	if (net_spec_active()) {
		net_spec_after_tick();
		if (coop) net_coop_after_send();
		show_next_place();
		return;
	}
	net_state_type state = {
		.level = (uint8_t)current_level,
		.room = Kid.room,
		.x = Kid.x,
		.y = Kid.y,
		.frame = Kid.frame,
		.action = Kid.action,
		.sword = Kid.sword,
		.direction = Kid.direction,
		.curr_col = Kid.curr_col,
		.curr_row = Kid.curr_row,
		.alive = Kid.alive < 0 && hitp_curr > 0,
		.hp = (uint8_t)MIN(hitp_curr, 20),
		.max_hp = (uint8_t)MIN(hitp_max, 20),
		.tick = ++tick,
	};
	if (coop) {
		net_coop_fill_state(&state);
	} else if ((net_has_spectators() || net_allows_demos()) && Kid.room >= 1 && Kid.room <= ROOMCOUNT) {
		net_coop_fill_guard(&state);
		state.has_view = true;
		memcpy(state.view_fg, &level.fg[(Kid.room - 1) * NET_ROOM_TILES], NET_ROOM_TILES);
		memcpy(state.view_bg, &level.bg[(Kid.room - 1) * NET_ROOM_TILES], NET_ROOM_TILES);
	}
	last_state = state;
	last_state_time = SDL_GetTicks();
	net_send_state(&state);
	if (coop) net_coop_after_send();
	show_next_place();
}

// ---- Pausing and saving ----

void net_game_expired(void) {
	net_game_end_match(20); // time for the others to see their ending
	if (net_coop_active()) net_end_race();
}

bool net_game_block_quicksave(void) {
	if (net_get_my_id() < 0) return false;
	if (need_quick_save || need_quick_load) net_game_show_message("", "NOT AVAILABLE ONLINE");
	need_quick_save = 0;
	need_quick_load = 0;
	return true;
}

void net_game_set_paused(bool paused) {
	if (net_config.mode == NET_MODE_OFF) return;
	is_stopped = paused;
	net_set_paused(paused);
	net_game_update();
}

void net_game_wait_while_paused(void) {
	if (is_cutscene || !net_coop_active()) return;
	int id = net_get_paused_player();
	if (id < 0) return;
	net_game_show_message(net_get_player_name(id), " PAUSED THE GAME");
	is_stopped = true;
	while (net_coop_active() && net_get_paused_player() >= 0) {
		idle();
		key_test_quit(); // ignore the keys pressed meanwhile
		net_game_check_race();
		delay_ticks(1);
	}
	is_stopped = false;
	erase_bottom_text(1);
}

// ---- Drawing the other players ----

// Colors of the Prince's palette that make up the tunic.
#define TUNIC_LIGHT 15
#define TUNIC_DARK 7

// Light and dark tunic color of each player. The host wears the original one.
static const SDL_Color tunic_colors[NET_MAX_SEATS][2] = {
	{{252, 252, 216, 255}, {216, 184, 160, 255}}, // white
	{{236,  72,  72, 255}, {168,  40,  48, 255}}, // red
	{{ 96, 144, 252, 255}, { 56,  92, 196, 255}}, // blue
	{{ 88, 208,  88, 255}, { 48, 144,  56, 255}}, // green
	{{252, 224,  64, 255}, {200, 160,  32, 255}}, // yellow
	{{200, 104, 240, 255}, {140,  60, 180, 255}}, // purple
	{{ 72, 224, 224, 255}, { 32, 152, 160, 255}}, // turquoise
	{{252, 152,  48, 255}, {196, 100,  24, 255}}, // orange
	{{252, 156, 204, 255}, {204,  92, 148, 255}}, // pink
	{{176, 224, 120, 255}, {116, 164,  64, 255}}, // lime
	{{176, 120,  72, 255}, {120,  76,  40, 255}}, // brown
	{{160, 164, 176, 255}, {104, 108, 120, 255}}, // gray
	{{156,  40,  72, 255}, {104,  24,  48, 255}}, // maroon
};

// Which of them a player wears now. The colors of the teams are in the place of their number.
static int get_tunic(int id) {
	return net_has_teams() ? net_get_team(id) : id < NET_MAX_SEATS ? id : 0;
}

static bool has_tunic(const SDL_Palette* palette, int tunic) {
	if (palette == NULL || palette->ncolors <= TUNIC_LIGHT) return true;
	const SDL_Color* now = &palette->colors[TUNIC_LIGHT];
	const SDL_Color* wanted = &tunic_colors[tunic][0];
	return now->r == wanted->r && now->g == wanted->g && now->b == wanted->b;
}

static void set_tunic(SDL_Palette* palette, int tunic) {
	if (palette == NULL || palette->ncolors <= TUNIC_LIGHT) return;
	SDL_SetPaletteColors(palette, &tunic_colors[tunic][0], TUNIC_LIGHT, 1);
	SDL_SetPaletteColors(palette, &tunic_colors[tunic][1], TUNIC_DARK, 1);
}

// The local player wears their color too, so everyone sees the same.
static void color_local_kid(void) {
	chtab_type* kid = chtab_addrs[id_chtab_2_kid];
	int tunic = get_tunic(MAX(net_get_my_id(), 0));
	if (kid == NULL) return;
	// The images are loaded again with each match, in the original color.
	for (int i = 0; i < kid->n_images; ++i) {
		if (kid->images[i] == NULL) continue;
		SDL_Palette* palette = kid->images[i]->format->palette;
		if (!has_tunic(palette, tunic)) set_tunic(palette, tunic);
	}
}

bool net_game_knows_pings(void) {
	return net_get_ping(net_get_my_id()) >= 0;
}

void net_game_draw_ping(const rect_type* line, int id) {
	char text[16] = "-";
	int ping = net_get_ping(id);
	if (ping >= 0) snprintf(text, sizeof(text), "%d", MIN(ping, 999));
	int color = ping < 0 ? color_8_darkgray : ping < 100 ? color_10_brightgreen : ping < 200 ? color_14_brightyellow : color_12_brightred;
	show_text_with_color(line, halign_right, valign_top, text, color);
}

// Creates the copy of the Prince with a different tunic color, the first time it is needed.
static bool prepare_player_sprites(int tunic) {
	chtab_type** copy = &chtab_addrs[id_chtab_10_net_players + tunic];
	const chtab_type* kid = chtab_addrs[id_chtab_2_kid];
	if (*copy != NULL) return true;
	if (kid == NULL) return false;
	size_t size = sizeof(chtab_type) + kid->n_images * sizeof(image_type*);
	*copy = calloc(1, size);
	if (*copy == NULL) return false;
	(*copy)->n_images = kid->n_images;
	for (int i = 0; i < kid->n_images; ++i) {
		if (kid->images[i] == NULL) continue;
		image_type* image = SDL_DuplicateSurface(kid->images[i]);
		(*copy)->images[i] = image;
		if (image == NULL || image->format->palette == NULL) continue;
		// Separate palette: the copy could share it with the original image.
		const SDL_Palette* old_palette = kid->images[i]->format->palette;
		SDL_Palette* palette = SDL_AllocPalette(old_palette->ncolors);
		if (palette == NULL) continue;
		SDL_SetPaletteColors(palette, old_palette->colors, 0, old_palette->ncolors);
		set_tunic(palette, tunic);
		SDL_SetSurfacePalette(image, palette);
		SDL_FreePalette(palette); // the image keeps its own reference
	}
	return true;
}

typedef struct tile_area_type {
	short top_row, col_right, col_left;
} tile_area_type;

// Tiles each player covered in the previous frame: they must be redrawn.
static const tile_area_type empty_area = {99, -1, 99};
static tile_area_type previous_areas[NET_MAX_PLAYERS];

void net_game_draw_color_sample(const rect_type* rect, int player) {
	SDL_Rect dest;
	rect_to_sdlrect(rect, &dest);
	const SDL_Color* color = &tunic_colors[get_tunic(player)][0];
	SDL_FillRect(current_target_surface, &dest, SDL_MapRGBA(current_target_surface->format, color->r, color->g, color->b, 255));
}

static int previous_hp[NET_MAX_PLAYERS];

static void draw_player(int id, const net_state_type* state) {
	memset(&Char, 0, sizeof(Char));
	Char.frame = state->frame;
	Char.x = state->x;
	Char.y = state->y;
	Char.direction = state->direction;
	Char.curr_col = state->curr_col;
	Char.curr_row = state->curr_row;
	Char.action = state->action;
	Char.room = state->room;
	Char.sword = state->sword;
	Char.charid = charid_0_kid;
	Char.alive = -1;

	// Same steps as add_kid_to_objtable(), with this player's images.
	prev_char_top_row = previous_areas[id].top_row;
	prev_char_col_right = previous_areas[id].col_right;
	prev_char_col_left = previous_areas[id].col_left;
	load_fram_det_col();
	load_frame_to_obj();
	if (cur_frame.image == 0xFF) return;
	stuck_lower();
	set_char_collision();
	set_objtile_at_char();
	redraw_at_char();
	redraw_at_char2();
	clip_char();
	previous_areas[id].top_row = prev_char_top_row;
	previous_areas[id].col_right = prev_char_col_right;
	previous_areas[id].col_left = prev_char_col_left;
	obj_chtab = id_chtab_10_net_players + get_tunic(id);
	int look = net_dm_get_player_look(id, state);
	add_objtable(look != 0 ? look : 2); // 2: drawn the same way as a guard
	if (state->hp < previous_hp[id]) draw_hurt_splash();
	previous_hp[id] = state->hp;
	add_sword_to_objtable();
}

void net_game_draw_players(void) {
	if (net_config.mode == NET_MODE_OFF) return;
	color_local_kid();

	// The local game must not notice that we used its variables.
	const char_type saved_char = Char;
	const frame_type saved_frame = cur_frame;
	const tile_area_type saved_area = {prev_char_top_row, prev_char_col_right, prev_char_col_left};
	const short saved_rows[] = {char_col_right, char_col_left, char_top_row, char_bottom_row, char_x_left,
		char_x_left_coll, char_x_right_coll, char_x_right, char_top_y};
	const word saved_width = char_width_half, saved_height = char_height;

	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		net_state_type state;
		if (id != net_get_my_id() && net_get_player(id, &state) && state.level == current_level &&
				state.room == drawn_room && prepare_player_sprites(get_tunic(id))) {
			draw_player(id, &state);
		} else {
			previous_areas[id] = empty_area;
			previous_hp[id] = 0;
		}
	}

	Char = saved_char;
	cur_frame = saved_frame;
	prev_char_top_row = saved_area.top_row;
	prev_char_col_right = saved_area.col_right;
	prev_char_col_left = saved_area.col_left;
	char_col_right = saved_rows[0];
	char_col_left = saved_rows[1];
	char_top_row = saved_rows[2];
	char_bottom_row = saved_rows[3];
	char_x_left = saved_rows[4];
	char_x_left_coll = saved_rows[5];
	char_x_right_coll = saved_rows[6];
	char_x_right = saved_rows[7];
	char_top_y = saved_rows[8];
	char_width_half = saved_width;
	char_height = saved_height;
}
