/*
NetPoP: spectators. They watch the game through the "camera" of any of the players.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#include "../common.h"
#include "net_cli.h"
#include "net_coop.h"
#include "net_demo.h"
#include "net_dm.h"
#include "net_game.h"
#include "net_pad.h"
#include "net_sound.h"
#include "net_spec.h"

#define LOST_FRAMES 36   // after this long without news from a player, watch somebody else
#define RETURN_FRAMES 36 // deathmatch: leaving for a moment must not be better than dying
#define KEY_DELAY_MS 200
// Dedicated server: the camera goes from one player to another by itself.
#define CAMERA_FRAMES (12 * 12)
#define MANUAL_CAMERA_FRAMES (60 * 12) // after the arrows have been used

static bool watching = false;
static bool toggle_wanted = false;
static int camera_step = 0; // -1 or 1: the user wants to see another player
static int target = -1;     // the player we are watching
static int lost_frames;
static int camera_frames;
static int watching_frames;
static bool was_dead;
static bool jumping = false;
static int own_level; // race: the level to go back to
static int shown_hp, shown_max_hp;
static int rival = -1; // deathmatch: the opponent of the player we are watching

bool net_spec_active(void) {
	return watching;
}

int net_spec_get_target(void) {
	return watching ? target : -1;
}

bool net_spec_is_jumping(void) {
	return jumping || net_is_playing_demo();
}

static bool can_watch(void) {
	return net_get_my_id() >= 0 && net_get_race(NULL) && current_level > 0 && current_level < 15 && !demo_mode;
}

// ---- Choosing the player ----

static bool is_player(int id) {
	return net_player_exists(id) && !net_is_spectator(id);
}

static int find_player(int from, int step, bool must_be_seen) {
	for (int i = 1; i <= NET_MAX_PLAYERS; ++i) {
		int id = (from + step * i + NET_MAX_PLAYERS * 2) % NET_MAX_PLAYERS;
		net_state_type state;
		if (is_player(id) && (!must_be_seen || net_get_player(id, &state))) return id;
	}
	return -1;
}

// How much there is to see with this player.
static int get_interest(int id) {
	net_state_type state, other;
	if (!is_player(id) || !net_get_player(id, &state)) return 0;
	int interest = state.alive ? 2 : 1;
	if (state.has_guard && state.sword == sword_2_drawn) interest = 4;
	for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
		if (i == id || !is_player(i) || !net_get_player(i, &other) || other.level != state.level || other.room != state.room) continue;
		interest = MAX(interest, state.sword == sword_2_drawn && other.sword == sword_2_drawn ? 5 : 3);
	}
	return interest;
}

static void move_camera(void) {
	if (--camera_frames > 0) return;
	camera_frames = CAMERA_FRAMES;
	int best = -1;
	int best_interest = 0;
	for (int i = 1; i <= NET_MAX_PLAYERS; ++i) { // the current one is the last, so that all get their turn
		int id = (MAX(target, 0) + i) % NET_MAX_PLAYERS;
		int interest = get_interest(id);
		if (interest > best_interest) {
			best = id;
			best_interest = interest;
		}
	}
	if (best >= 0) target = best;
}

static void choose_target(void) {
	net_state_type state;
	if (net_config.dedicated || net_demo_moves_camera()) move_camera();
	if (camera_step != 0) {
		camera_frames = MANUAL_CAMERA_FRAMES;
		target = find_player(MAX(target, 0), camera_step, false);
		lost_frames = 0;
	}
	camera_step = 0;
	if (target < 0 && net_is_playing_demo() && is_player(net_demo_get_followed())) target = net_demo_get_followed();
	if (target < 0 || !is_player(target)) {
		target = find_player(NET_MAX_PLAYERS - 1, 1, true);
		if (target < 0) target = find_player(NET_MAX_PLAYERS - 1, 1, false);
		lost_frames = 0;
	}
	if (target < 0) return;
	net_demo_set_followed(target);
	if (net_get_player(target, &state)) {
		lost_frames = 0;
	} else if (++lost_frames > LOST_FRAMES) {
		int other = find_player(target, 1, true);
		if (other >= 0) target = other;
		lost_frames = 0;
	}
}

// ---- Following the player ----

// The game must not find the local Prince anywhere.
static void hide_kid(void) {
	Kid.room = 0;
	Kid.curr_col = -3;
	Kid.curr_row = -1;
	Kid.frame = frame_15_stand;
	Kid.action = actions_0_stand;
	Kid.sword = sword_0_sheathed;
	Kid.alive = -1;
	Kid.fall_x = Kid.fall_y = 0;
	is_feather_fall = 0;
	resurrect_time = 0;
	offguard = 0;
	if (upside_down) toggle_upside();
}

static void show_room(int room) {
	net_coop_quiet(true);
	net_coop_forget_guard();
	next_room = (word)room;
	check_the_end(); // enters the room
	net_coop_quiet(false);
}

static void jump_to_level(int new_level) {
	jumping = true;
	stop_sounds();
	if (new_level == current_level) is_restart_level = 1;
	else next_level = (word)new_level;
}

// Race: the level of that player is not like ours.
static void copy_room(const net_state_type* state) {
	int first = (state->room - 1) * 30;
	for (int i = 0; i < 30; ++i) {
		byte fg = state->view_fg[i];
		byte bg = state->view_bg[i];
		int tile = fg & 0x1F;
		if (tile == 31) continue; // doesn't exist
		if (fg == level.fg[first + i]) {
			if (bg == level.bg[first + i]) continue;
			// These are always moving, in every game by itself.
			if (tile == tiles_19_torch || tile == tiles_30_torch_with_debris || tile == tiles_22_sword) continue;
			if (tile == tiles_10_potion && bg >> 3 == level.bg[first + i] >> 3) continue;
		}
		level.fg[first + i] = fg;
		level.bg[first + i] = bg;
		need_full_redraw = 1;
	}
}

static void show_hp(int hp, int max_hp) {
	if (hp == shown_hp && max_hp == shown_max_hp) return;
	const rect_type hp_rect = {194, 0, 200, 7 * 10};
	shown_hp = hp;
	shown_max_hp = max_hp;
	draw_rect(&hp_rect, color_0_black);
	if (max_hp > 0) draw_kid_hp((short)hp, (short)max_hp);
}

// Deathmatch: the health of the nearest opponent, as the player we are watching sees it.
static void show_rival(const net_state_type* state) {
	if (!net_is_deathmatch()) return;
	net_state_type other, best_state = {0};
	int best = -1;
	int best_distance = 0;
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		if (id == target || !is_player(id) || !net_get_player(id, &other)) continue;
		if (!other.alive || other.level != state->level || other.room != state->room) continue;
		if (net_has_teams() && net_get_team(id) == net_get_team(target)) continue;
		int distance = ABS(other.x - state->x) + (other.curr_row == state->curr_row ? 0 : 1000);
		if (id == rival) distance -= 10; // don't change all the time
		if (best >= 0 && distance >= best_distance) continue;
		best = id;
		best_distance = distance;
		best_state = other;
	}
	rival = best;
	net_coop_show_rival_hp(best_state.hp, best_state.max_hp);
}

static void follow_target(void) {
	net_state_type state;
	if (net_config.dedicated && !net_config.video && !net_config.audio) return; // nobody is looking
	choose_target();
	if (target < 0) {
		net_coop_forget_guard();
		show_hp(0, 0);
		if (net_is_deathmatch()) net_coop_show_rival_hp(0, 0);
		return;
	}
	if (next_level != current_level || !net_get_player(target, &state)) return;
	if (state.level != current_level) {
		// In the other modes, all go to the next level together.
		if (!net_shares_level() && state.level > 0 && state.level < 15) jump_to_level(state.level);
		return;
	}
	if (state.room != drawn_room) show_room(state.room);
	net_sound_play(target); // before copying the room, to notice what has changed in it
	if (!net_shares_level() && state.has_view) copy_room(&state);
	net_coop_watch_guard(net_shares_level() ? -1 : target);
	show_hp(state.hp, state.max_hp);
	show_rival(&state);
}

// ---- Starting and stopping ----

static void begin_watching(void) {
	watching = true;
	watching_frames = 0;
	target = -1;
	camera_step = 0;
	camera_frames = 0;
	shown_hp = shown_max_hp = -1;
	net_sound_forget();
	hide_kid();
}

static void refuse(const char* text) {
	toggle_wanted = false;
	net_game_show_message("", text);
}

// "forced": the host has already decided it.
static bool may_start_watching(bool forced) {
	int max = net_get_max_spectators();
	if (forced || net_count_spectators() < max) return true;
	refuse(max == 0 ? "SPECTATORS ARE NOT ALLOWED" : "TOO MANY SPECTATORS");
	return false;
}

static bool may_stop_watching(bool forced) {
	char text[48];
	if (forced) return true;
	if (net_count_players() >= net_get_max_players()) {
		snprintf(text, sizeof(text), "THERE ARE ALREADY %d PLAYERS", net_get_max_players());
		refuse(text);
		return false;
	}
	return !net_is_deathmatch() || watching_frames >= RETURN_FRAMES; // if it is too soon, later
}

static void start_watching(void) {
	was_dead = Kid.alive >= 0 || hitp_curr == 0;
	own_level = current_level;
	stop_sounds();
	if (net_dm_active()) net_dm_leave(); // may count as a death
	else if (net_coop_active()) net_coop_leave_level();
	net_set_spectator(true);
	erase_bottom_text(1);
	begin_watching();
}

static void stop_watching(void) {
	net_set_spectator(false);
	watching = false;
	show_hp(0, 0);
	if (net_is_deathmatch()) net_coop_show_rival_hp(0, 0);
	net_coop_forget_guard();
	erase_bottom_text(1);
	if (net_shares_level()) {
		drawn_room = 0; // enter the room again, even if it is the same one
		if (net_is_deathmatch()) net_dm_come_back();
		else net_coop_come_back(was_dead);
	} else {
		jump_to_level(own_level);
	}
}

// ---- Called from other files ----

void net_spec_new_game(int level) {
	watching = false;
	jumping = false;
	toggle_wanted = false;
	was_dead = false;
	own_level = level;
}

void net_spec_level_loaded(void) {
	jumping = false;
	if (!can_watch() || !net_is_spectator(net_get_my_id())) {
		watching = false;
		return;
	}
	int old_target = watching ? target : -1;
	begin_watching();
	target = old_target;
	Kid.room = level.start_room; // draw_level_first() needs a room to show
}

void net_spec_tick(void) {
	if (watching && !can_watch()) { // the connection was lost: go on alone, playing
		watching = false;
		jump_to_level(current_level);
		return;
	}
	if (!can_watch()) return;
	bool forced = watching != net_is_spectator(net_get_my_id());
	if ((toggle_wanted || forced) && next_level == current_level) {
		if (watching ? may_stop_watching(forced) : may_start_watching(forced)) {
			toggle_wanted = false;
			if (watching) stop_watching();
			else start_watching();
		}
	}
	if (watching) {
		++watching_frames;
		hide_kid();
	}
}

void net_spec_after_tick(void) {
	if (!watching) return;
	follow_target();
}

bool net_spec_key(int key) {
	static Uint32 last_times[2] = {0, 0}; // F8 and arrows
	if (net_demo_key(key)) return true; // also during the cutscenes
	if (is_paused || is_cutscene || is_ending_sequence || start_level < 0 || !can_watch()) return false;
	if ((key == SDL_SCANCODE_F8 && !net_is_playing_demo()) || (watching && (key == SDL_SCANCODE_LEFT || key == SDL_SCANCODE_RIGHT))) {
		Uint32* last_time = &last_times[key == SDL_SCANCODE_F8 ? 0 : 1];
		if (SDL_GetTicks() - *last_time < KEY_DELAY_MS) return true;
		*last_time = SDL_GetTicks();
		// Done in the next tick, because now we are in the middle of a frame.
		if (key == SDL_SCANCODE_F8) toggle_wanted = true;
		else camera_step = key == SDL_SCANCODE_LEFT ? -1 : 1;
		return true;
	}
	if (!watching) return false;
	if (net_is_playing_demo()) return true;
	switch (key) {
		case SDL_SCANCODE_ESCAPE:
		case SDL_SCANCODE_ESCAPE | WITH_SHIFT:
		case SDL_SCANCODE_BACKSPACE:
		case SDL_SCANCODE_SPACE:
		case SDL_SCANCODE_R | WITH_CTRL:
		case SDL_SCANCODE_S | WITH_CTRL:
		case SDL_SCANCODE_V | WITH_CTRL:
			return false;
		default:
			return true; // restarting, skipping the level, cheats...
	}
}

bool net_spec_shows_label(void) {
	return watching && !net_demo_hides_label() && !is_cutscene && !is_ending_sequence && start_level >= 0;
}

void net_spec_draw_label(rect_type* drawn_rect) {
	char name[17];
	char text[96];
	if (net_is_playing_demo()) {
		char label[48];
		net_demo_get_label(label, sizeof(label));
		net_game_copy_name(name, sizeof(name), target >= 0 ? net_game_get_name(target) : "NOBODY");
		snprintf(text, sizeof(text), "< %s >   %s", name, label);
	} else if (target >= 0) {
		net_game_copy_name(name, sizeof(name), net_game_get_name(target));
		snprintf(text, sizeof(text), net_config.dedicated ? "WATCHING %s" : net_pad_is_used() ? "< WATCHING %s >   Y: PLAY" : "< WATCHING %s >   F8: PLAY", name);
	} else {
		snprintf(text, sizeof(text), "%s", net_config.dedicated ? "NOBODY IS PLAYING" : net_pad_is_used() ? "NOBODY IS PLAYING   Y: PLAY" : "NOBODY IS PLAYING   F8: PLAY");
	}
	int width = get_line_width(text, (int)strlen(text));
	rect_type box = {0, 0, 11, (short)MIN(width + 18, 320)};
	draw_rect_with_alpha(&box, color_0_black, 176);
	if (target >= 0) {
		const rect_type sample = {2, 3, 8, 9};
		net_game_draw_color_sample(&sample, target);
	}
	const rect_type line = {2, 13, 10, 320};
	show_text_with_color(&line, halign_left, valign_top, text, color_15_brightwhite);
	*drawn_rect = box;
}
