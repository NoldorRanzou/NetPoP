/*
NetPoP: recorded matches (demos): recording them, the list of replays and watching them.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#include "../common.h"
#include "net.h"
#include "net_chat.h"
#include "net_cli.h"
#include "net_demo.h"
#include "net_game.h"

#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <wchar.h>
#endif

#define SHORTEST_DEMO_MS 5000 // shorter ones are deleted, for example if the match was started again at once
#define KEY_DELAY_MS 200
#define MAX_SPEED 8

extern int audio_speed; // seg009.c

byte net_demo_enabled = 1;
static byte saved_choice = 1;

static bool wants_recording = true;
static bool was_recording = false;
static char recording_path[POP_MAX_PATH];
static Uint32 recording_since;
static bool failed = false; // don't try again until the next match

static int speed = 1;
static bool is_stopped = false;
static bool exit_wanted = false;
static bool has_started = false;

// ---- Files ----

#ifdef _WIN32
static bool delete_file(const char* path) {
	wchar_t* path_UTF16 = (wchar_t*)SDL_iconv_string("UTF-16LE", "UTF-8", path, SDL_strlen(path) + 1);
	bool ok = path_UTF16 != NULL && _wremove(path_UTF16) == 0;
	SDL_free(path_UTF16);
	return ok;
}

static bool is_absolute(const char* path) {
	return path[0] == '/' || path[0] == '\\' || (path[0] != '\0' && path[1] == ':');
}
#else
static bool delete_file(const char* path) {
	return remove(path) == 0;
}

static bool is_absolute(const char* path) {
	return path[0] == '/';
}
#endif

static void make_folder(void) {
#ifdef _WIN32
	wchar_t* path_UTF16 = (wchar_t*)SDL_iconv_string("UTF-16LE", "UTF-8", replays_folder, SDL_strlen(replays_folder) + 1);
	if (path_UTF16 != NULL) _wmkdir(path_UTF16);
	SDL_free(path_UTF16);
#else
	mkdir(replays_folder, 0700);
#endif
}

void net_demo_start(void) {
	net_demo_enabled = net_config.demos != 0;
	saved_choice = net_demo_enabled;
	// Always next to the program, wherever it was started from.
	char* folder = SDL_GetBasePath();
	if (folder == NULL) return;
	if (!is_absolute(replays_folder) && strlen(folder) + strlen(replays_folder) < sizeof(replays_folder)) {
		char relative[POP_MAX_PATH];
		snprintf(relative, sizeof(relative), "%s", replays_folder);
		snprintf(replays_folder, sizeof(replays_folder), "%s%s", folder, relative);
	}
	SDL_free(folder);
}

void net_demo_setting_changed(void) {
	if (net_demo_enabled == saved_choice) return;
	saved_choice = net_demo_enabled;
	net_config.demos = net_demo_enabled;
	net_game_save_config();
}

// ---- Recording ----

static void begin_recording(void) {
	static const char* const modes[] = {"race", "coop", "deathmatch"};
	char date[32] = "";
	time_t now = time(NULL);
	const struct tm* local = localtime(&now);
	if (local != NULL) strftime(date, sizeof(date), "%Y-%m-%d_%H-%M-%S", local);
	const char* mode = net_has_teams() ? "teams" : modes[net_is_deathmatch() ? NET_GAME_DEATHMATCH : net_shares_level() ? NET_GAME_COOP : NET_GAME_RACE];
	make_folder();
	FILE* file = NULL;
	for (int i = 1; i <= 9 && file == NULL; ++i) { // another game on this computer may be recording too
		char number[8] = "";
		if (i > 1) snprintf(number, sizeof(number), "_%d", i);
		int length = snprintf(recording_path, sizeof(recording_path), "%s/%s_%s%s.npd", replays_folder, date, mode, number);
		if (length >= (int)sizeof(recording_path)) break;
		file = fopen(recording_path, "wbx");
	}
	recording_since = SDL_GetTicks();
	failed = file == NULL || !net_start_recording(file, current_level);
	if (failed) {
		net_log("Could not record the match in %s", recording_path);
		if (file != NULL) delete_file(recording_path);
		net_chat_add("THE MATCH CANNOT BE RECORDED IN THE FOLDER \"REPLAYS\"", color_12_brightred);
		return;
	}
	net_log("Recording %s", recording_path);
	net_chat_add("RECORDING THIS MATCH   CTRL+TAB: STOP", color_7_lightgray);
	was_recording = true;
}

static void finish_recording(void) {
	was_recording = false;
	if (SDL_GetTicks() - recording_since < SHORTEST_DEMO_MS) {
		delete_file(recording_path);
		return;
	}
	net_log("The match was saved in %s", recording_path);
	net_chat_add("REPLAY SAVED. ON THE TITLE SCREEN, F3: REPLAYS", color_7_lightgray);
}

bool net_demo_has_started(void) {
	return net_is_playing_demo() && has_started;
}

void net_demo_update(void) {
	if (net_is_playing_demo() && start_level >= 0) has_started = true;
	if (was_recording && !net_is_recording()) finish_recording(); // another match, or the room has closed
	bool can_record = !net_config.dedicated && net_get_my_id() >= 0 && !net_is_playing_demo() && net_allows_demos();
	if (!can_record) {
		failed = false;
		return;
	}
	// Wait until the level is loaded: the title may still be there.
	if (net_is_recording() || !wants_recording || failed || start_level < 0 || current_level < 1 || current_level > 15 || next_level != current_level) return;
	begin_recording();
}

void net_demo_toggle(void) {
	static Uint32 last_time = 0;
	if (last_time != 0 && SDL_GetTicks() - last_time < KEY_DELAY_MS) return;
	last_time = MAX(SDL_GetTicks(), 1);
	if (!net_allows_demos()) {
		net_chat_add("THE HOST DOES NOT ALLOW TO RECORD THIS MATCH", color_12_brightred);
		return;
	}
	wants_recording = !net_is_recording();
	failed = false;
	if (wants_recording) return; // net_demo_update() starts it
	net_stop_recording();
	net_chat_add("NOT RECORDING   CTRL+TAB: RECORD", color_7_lightgray);
}

// ---- The list ----

static net_demo_file_type* files = NULL;
static int file_count = 0;

static int compare_files(const void* a, const void* b) {
	time_t first = ((const net_demo_file_type*)a)->date;
	time_t second = ((const net_demo_file_type*)b)->date;
	return first < second ? 1 : first > second ? -1 : 0;
}

static void read_folder(const char* extension, bool is_demo) {
	directory_listing_type* listing = create_directory_listing_and_find_first_file(replays_folder, extension);
	if (listing == NULL) return;
	do {
		net_demo_file_type entry = {.is_demo = is_demo};
		int length = snprintf(entry.path, sizeof(entry.path), "%s/%s", replays_folder, get_current_filename_from_directory_listing(listing));
		if (length >= (int)sizeof(entry.path)) continue;
		FILE* file = fopen(entry.path, "rb");
		if (file == NULL) continue;
		struct stat info;
		char magic[3] = "";
		bool ok = is_demo ? net_record_read_info(file, &entry.info) : fread(magic, sizeof(magic), 1, file) == 1 && memcmp(magic, "P1R", 3) == 0;
		if (is_demo) entry.date = (time_t)entry.info.date;
		else if (fstat(fileno(file), &info) == 0) entry.date = info.st_mtime;
		fclose(file);
		if (!ok || (net_is_recording() && strcmp(entry.path, recording_path) == 0)) continue;
		net_demo_file_type* bigger = realloc(files, (size_t)(file_count + 1) * sizeof(files[0]));
		if (bigger == NULL) break;
		files = bigger;
		files[file_count++] = entry;
	} while (find_next_file(listing));
	close_directory_listing(listing);
}

void net_demo_read_list(void) {
	file_count = 0;
	read_folder("npd", true);
	read_folder("p1r", false);
	if (file_count > 1) qsort(files, (size_t)file_count, sizeof(files[0]), compare_files);
}

int net_demo_count(void) {
	return file_count;
}

const net_demo_file_type* net_demo_get(int index) {
	return &files[index];
}

bool net_demo_delete(int index) {
	return index >= 0 && index < file_count && delete_file(files[index].path);
}

static bool is_demo_path(const char* path) {
	size_t length = strlen(path);
	return length > 4 && SDL_strcasecmp(&path[length - 4], ".npd") == 0;
}

bool net_demo_play(const char* path, char* error, int error_size) {
	if (!is_demo_path(path)) return net_game_play_replay(path, error, error_size);
	FILE* file = fopen(path, "rb");
	if (file == NULL) {
		snprintf(error, error_size, "The replay could not be opened.");
		return false;
	}
	net_game_leave_room();
	if (!net_play_demo(file, error, error_size)) return false;
	net_config.mode = NET_MODE_CLIENT; // net_game_check_race() starts the match
	exit_wanted = is_stopped = has_started = false;
	speed = 1;
	net_log("Playing %s", path);
	return true;
}

// ---- Watching ----

static void set_speed(int new_speed) {
	speed = new_speed;
	net_set_demo_speed(is_stopped ? 0 : speed);
	init_timer(BASE_FPS * speed);
	audio_speed = speed;
}

bool net_demo_key(int key) {
	static Uint32 last_time = 0;
	static int last_key = 0;
	if (!net_is_playing_demo()) return false;
	if (key == 0 || (key == last_key && SDL_GetTicks() - last_time < KEY_DELAY_MS)) return true;
	last_time = SDL_GetTicks();
	last_key = key;
	switch (key & ~WITH_SHIFT) {
		case SDL_SCANCODE_ESCAPE:
		case SDL_SCANCODE_BACKSPACE:
			exit_wanted = true;
			break;
		case SDL_SCANCODE_SPACE:
			is_stopped = !is_stopped;
			set_speed(speed);
			break;
		case SDL_SCANCODE_F:
			set_speed(speed >= MAX_SPEED ? 1 : speed * 2);
			break;
		case SDL_SCANCODE_LEFT: // net_spec.c
		case SDL_SCANCODE_RIGHT:
		case SDL_SCANCODE_S | WITH_CTRL:
			last_key = 0;
			return false;
	}
	return true;
}

bool net_demo_check(void) {
	if (!net_is_playing_demo()) return false;
	while (is_stopped && !exit_wanted) {
		idle();
		net_demo_key(key_test_quit());
		update_screen(); // the line at the top
		delay_ticks(1);
	}
	if (!exit_wanted && !net_has_demo_ended()) return false;
	set_speed(1);
	return true;
}

void net_demo_get_label(char* text, int size) {
	uint32_t now, total;
	char end[16] = "", state[16] = "";
	net_get_demo_times(&now, &total);
	now /= 1000;
	total /= 1000;
	if (total > 0) snprintf(end, sizeof(end), " / %u:%02u", (unsigned)(total / 60), (unsigned)(total % 60));
	if (is_stopped) snprintf(state, sizeof(state), "   STOPPED");
	else if (speed > 1) snprintf(state, sizeof(state), "   %dX", speed);
	snprintf(text, size, "%u:%02u%s%s", (unsigned)(now / 60), (unsigned)(now % 60), end, state);
}
