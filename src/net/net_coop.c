/*
NetPoP: cooperative mode. All players share the same level.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#include "../common.h"
#include "net_coop.h"
#include "net_dm.h"
#include "net_game.h"
#include "net_spec.h"

#define RESPAWN_FRAMES 36       // 3 seconds
#define SNAPSHOT_FRAMES 36      // the host sends the whole level this often
#define LATE_FRAMES 240         // if the host has been in the level for this long, we start next to a teammate
#define GATE_TOLERANCE 24       // small differences are normal, because messages take a while to arrive
#define FIRST_SEQUENCE 0x196E   // limits of the sequence table (see seqtbl.c)
#define LAST_SEQUENCE (FIRST_SEQUENCE + 2310 - 1)

enum {
	EV_BUTTON = 1,    // room, tile, button type, modifier
	EV_LOOSE_FLOOR,   // room, tile, modifier
	EV_SPIKE,         // room, tile
	EV_CHOMPERS,      // room, row
	EV_TILE,          // room, tile, new tile, new modifier
	EV_GUARD_SAVED,   // room, and its values of level.guards_*
	EV_GUARD_HIT,     // room
	EV_GUARD_PARRIED, // room
	EV_NEXT_LEVEL,    // level
	EV_SWORD,
	EV_UNITED,
	EV_JAFFAR_DIED,
	EV_GAME_END,
};

static bool level_ready = false;
static int quiet_count = 0;
static int level_frames;
static int dead_frames;
static bool next_level_sent;
static bool want_teammate;
static bool check_if_late;
static level_type original_level;
static net_coop_place_type safe_places[NET_MAX_PLAYERS]; // last safe place of each player. room = 0: none yet

static bool guard_is_remote = false;
static int guard_player; // who simulates the guard, if it is remote
static bool guard_is_new; // a new position has arrived in this frame

bool net_coop_active(void) {
	return level_ready && net_shares_level() && net_get_race(NULL);
}

static bool get_teammate(int id, net_state_type* state) {
	return id != net_get_my_id() && net_get_player(id, state) && state->level == current_level;
}

bool net_coop_teammate_in_row(int room, int row) {
	if (!net_coop_active()) return false;
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		net_state_type state;
		if (get_teammate(id, &state) && state.alive && state.room == room && (row < 0 || state.curr_row == row)) return true;
	}
	return false;
}

bool net_coop_teammate_in_room(int room) {
	return net_coop_teammate_in_row(room, -1);
}

// ---- Sending ----

void net_coop_send(int type, int size, const byte* data) {
	if (!net_coop_active() || quiet_count > 0) return;
	// A spectator does nothing to the level. But if it is the host's, its potions and floors still come back.
	if (net_spec_active() && type < NET_DM_FIRST_EVENT && !(type == EV_TILE && net_get_my_id() == 0)) return;
	net_event_type event = {.level = (byte)current_level, .type = (byte)type};
	if (size > 0) memcpy(event.data, data, size);
	net_send_event(&event);
}

#define SEND(type, ...) do { \
	const byte data_[] = {__VA_ARGS__}; \
	net_coop_send(type, sizeof(data_), data_); \
} while (0)

void net_coop_quiet(bool quiet) {
	quiet_count += quiet ? 1 : -1;
}

// Standing on a button or on spikes repeats the same event in every frame: sending half of them is enough.
static bool was_just_sent(uint32_t* last, int room, int tilepos, int value) {
	uint32_t key = (uint32_t)(room << 16 | tilepos << 8 | value);
	if (last[0] == key && last[1] + 1 == (uint32_t)level_frames) return true;
	last[0] = key;
	last[1] = (uint32_t)level_frames;
	return false;
}

void net_coop_button(int room, int tilepos, int button_type, int modifier) {
	static uint32_t last[2];
	if (!net_coop_active() || quiet_count > 0 || was_just_sent(last, room, tilepos, button_type)) return;
	SEND(EV_BUTTON, (byte)room, (byte)tilepos, (byte)button_type, (byte)modifier);
}

void net_coop_loose_floor(int room, int tilepos, int modifier) {
	SEND(EV_LOOSE_FLOOR, (byte)room, (byte)tilepos, (byte)modifier);
}

void net_coop_spike(int room, int tilepos) {
	static uint32_t last[2];
	if (!net_coop_active() || quiet_count > 0 || was_just_sent(last, room, tilepos, 0)) return;
	SEND(EV_SPIKE, (byte)room, (byte)tilepos);
}

void net_coop_chompers(int room, int row) {
	SEND(EV_CHOMPERS, (byte)room, (byte)row);
}

void net_coop_tile_changed(int room, int tilepos) {
	if (room < 1 || room > ROOMCOUNT) return;
	int index = (room - 1) * 30 + tilepos;
	SEND(EV_TILE, (byte)room, (byte)tilepos, level.fg[index], level.bg[index]);
}

void net_coop_got_sword(void) {
	net_coop_send(EV_SWORD, 0, NULL);
}

void net_coop_united_with_shadow(void) {
	net_coop_send(EV_UNITED, 0, NULL);
}

void net_coop_jaffar_died(void) {
	net_coop_send(EV_JAFFAR_DIED, 0, NULL);
}

void net_coop_guard_saved(int room) {
	if (room < 1 || room > ROOMCOUNT) return;
	int i = room - 1;
	SEND(EV_GUARD_SAVED, (byte)room, level.guards_tile[i], level.guards_dir[i], level.guards_x[i],
		level.guards_seq_lo[i], level.guards_seq_hi[i], level.guards_skill[i], level.guards_color[i]);
}

void net_coop_game_finished(void) {
	if (!net_coop_active()) return;
	net_coop_send(EV_GAME_END, 0, NULL);
	net_end_race();
}

// ---- Guards ----

static void show_guard_colors(void) {
	if (curr_guard_color == 0) return;
	set_chtab_palette(chtab_addrs[id_chtab_5_guard], &guard_palettes[0x30 * curr_guard_color - 0x30], 0x10);
}

void net_coop_remove_guard(void) {
	draw_guard_hp(0, guardhp_curr);
	Guard.direction = dir_56_none;
	guardhp_curr = 0;
}

void net_coop_show_rival_hp(int hp, int max_hp) {
	if (guardhp_curr == hp && (guardhp_max == max_hp || hp == 0)) return;
	Guard.charid = charid_2_guard;
	curr_guard_color = 1; // the same blue that the players see
	show_guard_colors();
	draw_guard_hp(0, MAX(guardhp_curr, guardhp_max));
	guardhp_curr = (word)hp;
	guardhp_max = (word)max_hp;
	draw_guard_hp((short)hp, (short)max_hp);
}

void net_coop_show_guard(const net_guard_type* g, bool first_time) {
	bool was_alive = !first_time && Guard.alive < 0;
	Guard.charid = g->charid;
	Guard.room = (byte)drawn_room;
	Guard.x = g->x;
	Guard.y = g->y;
	Guard.frame = g->frame;
	Guard.action = g->action;
	Guard.sword = g->sword;
	Guard.repeat = g->repeat;
	Guard.direction = g->direction;
	Guard.curr_col = g->curr_col;
	Guard.curr_row = g->curr_row;
	Guard.fall_x = g->fall_x;
	Guard.fall_y = g->fall_y;
	Guard.alive = g->alive ? -1 : 0;
	Guard.curr_seq = g->seq;
	guard_skill = g->skill;
	if (first_time || curr_guard_color != g->color) {
		curr_guard_color = g->color;
		show_guard_colors();
	}
	if (first_time || guardhp_curr != g->hp || guardhp_max != g->max_hp) {
		if (!first_time && g->hp < guardhp_curr) {
			guardhp_delta = (short)(g->hp - guardhp_curr); // draws the blood
			play_sound(sound_12_guard_hurt);
		}
		draw_guard_hp(0, MAX(guardhp_curr, guardhp_max));
		guardhp_curr = g->hp;
		guardhp_max = g->max_hp;
		draw_guard_hp(guardhp_curr, guardhp_max);
	}
	if (was_alive && !g->alive && g->charid != charid_1_shadow && current_level != custom->jaffar_victory_level) {
		play_sound(sound_37_victory);
	}
}

// In a deathmatch the "guard" is another player, whom we only see.
// Finds who simulates the guard of the room we are in, or returns -1.
static int find_guard_player(net_state_type* state) {
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		if (get_teammate(id, state) && state->room == drawn_room && state->has_guard) return id;
	}
	return -1;
}

static void follow_remote_guard(int id, const net_state_type* state) {
	net_guard_type guard = state->guard;
	guard_is_remote = true;
	guard_player = id;
	guard_is_new = true;
	while (net_take_guard(id, &guard)) {} // only the newest position matters now
	net_coop_show_guard(&guard, true);
}

bool net_coop_enter_room(void) {
	guard_is_remote = false;
	if (net_spec_active()) return true;
	if (!net_coop_active()) return false;
	if (net_is_deathmatch()) return true;
	net_state_type state;
	int id = find_guard_player(&state);
	if (id < 0) return false;
	offguard = 0;
	follow_remote_guard(id, &state);
	return true;
}

bool net_coop_leave_room(void) {
	if (!net_coop_active()) return false;
	if (guard_is_remote || net_is_deathmatch()) {
		guard_is_remote = false;
		net_coop_remove_guard();
		return true;
	}
	if (Guard.direction == dir_56_none) return false;
	// The guard doesn't follow us if there is somebody else to fight, or if the next room could have its own.
	if (!net_coop_teammate_in_room(Guard.room) && !net_coop_teammate_in_room(Kid.room)) return false;
	leave_guard();
	return true;
}

static void sync_guard(void) {
	guard_is_new = false;
	net_state_type state;
	int id = find_guard_player(&state);
	if (!guard_is_remote) {
		// If two players simulate the same guard, the one with the lowest number goes on.
		if (id >= 0 && (Guard.direction == dir_56_none || Guard.room != drawn_room || id < net_get_my_id())) follow_remote_guard(id, &state);
		return;
	}
	if (id >= 0) {
		net_guard_type guard;
		if (id != guard_player) {
			follow_remote_guard(id, &state);
		} else if (net_take_guard(id, &guard)) {
			guard_is_new = true;
			net_coop_show_guard(&guard, false);
		}
		return;
	}
	// Nobody simulates it anymore. If that player is still here, the guard is gone. Otherwise, we go on with it.
	guard_is_remote = false;
	if (get_teammate(guard_player, &state) && state.room == drawn_room) {
		net_coop_remove_guard();
	} else {
		justblocked = 0;
		guard_refrac = 0;
	}
}

void net_coop_forget_guard(void) {
	guard_is_remote = false;
	if (Guard.direction != dir_56_none) net_coop_remove_guard();
}

void net_coop_watch_guard(int player) {
	net_state_type state;
	net_guard_type guard;
	if (net_is_deathmatch()) return;
	if (player < 0) {
		player = find_guard_player(&state);
	} else if (!get_teammate(player, &state) || state.room != drawn_room || !state.has_guard) {
		player = -1;
	}
	if (player < 0) {
		net_coop_forget_guard();
	} else if (!guard_is_remote || player != guard_player || Guard.direction == dir_56_none) {
		follow_remote_guard(player, &state);
	} else if (net_take_guard(player, &guard)) {
		net_coop_show_guard(&guard, false);
	}
}

bool net_coop_guard_is_remote(void) {
	return net_coop_active() && (guard_is_remote || net_is_deathmatch());
}

static bool is_swapped = false;
static char_type saved_kid;
static word saved_can_see;

static int get_distance_to_guard(int x, int row) {
	return ABS(x - Guard.x) + (row == Guard.curr_row ? 0 : 1000);
}

bool net_coop_begin_guard(void) {
	static int target = -1;
	if (!net_coop_active()) return true;
	if (guard_is_remote || net_is_deathmatch()) return false;
	// The shadow and the mouse only care about the player who met them.
	if (Guard.direction == dir_56_none || Guard.charid == charid_1_shadow || Guard.charid == charid_24_mouse) return true;

	int me = net_get_my_id();
	int best = -1;
	int best_distance = 0;
	net_state_type best_state = {0};
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		net_state_type state = {0};
		int distance;
		if (id == me) {
			if (Kid.alive >= 0) continue;
			distance = get_distance_to_guard(Kid.x, Kid.curr_row);
		} else {
			if (!get_teammate(id, &state) || !state.alive || state.room != Guard.room) continue;
			distance = get_distance_to_guard(state.x, state.curr_row);
		}
		if (id == target) distance -= 20; // don't change your mind all the time
		if (best < 0 || distance < best_distance) {
			best = id;
			best_distance = distance;
			best_state = state;
		}
	}
	target = best;
	if (best < 0 || best == me) return true;

	// The guard's code always looks at Kid: put the other player there for a moment.
	saved_kid = Kid;
	saved_can_see = can_guard_see_kid;
	is_swapped = true;
	Kid.frame = best_state.frame;
	Kid.x = best_state.x;
	Kid.y = best_state.y;
	Kid.direction = best_state.direction;
	Kid.curr_col = best_state.curr_col;
	Kid.curr_row = best_state.curr_row;
	Kid.action = best_state.action;
	Kid.sword = best_state.sword;
	Kid.room = best_state.room;
	Kid.fall_x = Kid.fall_y = 0;
	Kid.alive = -1;
	check_can_guard_see_kid();
	if (Kid.frame >= frame_151_strike_1 && Kid.frame <= frame_154_poking) kid_sword_strike = 15;
	if (Kid.frame >= frame_1_start_run && Kid.frame < frame_15_stand) is_guard_notice = 1; // footsteps
	return true;
}

void net_coop_end_guard(void) {
	if (!is_swapped) return;
	is_swapped = false;
	Kid = saved_kid;
	can_guard_see_kid = saved_can_see;
}

bool net_coop_guard_can_strike(void) {
	return !net_coop_guard_is_remote() || guard_is_new;
}

void net_coop_guard_was_parried(void) {
	if (net_coop_guard_is_remote()) SEND(EV_GUARD_PARRIED, (byte)drawn_room);
}

bool net_coop_send_guard_hit(void) {
	if (!net_coop_guard_is_remote() || Guard.action != actions_99_hurt) return false;
	SEND(EV_GUARD_HIT, (byte)drawn_room);
	Guard.action = actions_1_run_jump;
	if (Kid.action == actions_99_hurt) Kid.action = actions_1_run_jump; // as in check_sword_hurt()
	return true;
}

static bool simulates_guard_of(int room) {
	return !guard_is_remote && Guard.direction != dir_56_none && Guard.room == room && room == drawn_room;
}

static void guard_was_hit(void) {
	short saved_delta = guardhp_delta;
	guardhp_delta = 0;
	loadshad_and_opp();
	hurt_by_sword();
	saveshad();
	guard_refrac = custom->refractimer[guard_skill];
	guardhp_curr = MIN(MAX(guardhp_curr + guardhp_delta, 0), guardhp_max);
	guardhp_delta += saved_delta; // only used for drawing from here on
}

static bool valid_sequence(int seq) {
	return seq >= FIRST_SEQUENCE && seq <= LAST_SEQUENCE;
}

// ---- Coming back after dying ----

bool net_coop_is_safe_tile(int room, int col, int row) {
	if (room < 1 || room > ROOMCOUNT || col < 0 || col > 9 || row < 0 || row > 2) return false;
	switch (level.fg[(room - 1) * 30 + row * 10 + col] & 0x1F) {
		case tiles_1_floor:
		case tiles_3_pillar:
		case tiles_5_stuck:
		case tiles_8_bigpillar_bottom:
		case tiles_14_debris:
		case tiles_16_level_door_left:
		case tiles_17_level_door_right:
		case tiles_19_torch:
		case tiles_30_torch_with_debris:
			return true;
		default:
			return false;
	}
}

static bool is_safe_place(const net_coop_place_type* place) {
	return place->room != 0 && net_coop_is_safe_tile(place->room, place->curr_col, place->curr_row);
}

static void remember_safe_places(void) {
	bool guard_is_near = Guard.direction != dir_56_none && Guard.alive < 0 && Guard.curr_row == Kid.curr_row;
	if (Kid.alive < 0 && Kid.frame == frame_15_stand && Kid.room == drawn_room && !guard_is_near &&
			net_coop_is_safe_tile(Kid.room, Kid.curr_col, Kid.curr_row)) {
		safe_places[net_get_my_id()] = (net_coop_place_type){Kid.room, Kid.x, Kid.direction, Kid.curr_col, Kid.curr_row};
	}
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		net_state_type s;
		if (get_teammate(id, &s) && s.alive && s.frame == frame_15_stand && net_coop_is_safe_tile(s.room, s.curr_col, s.curr_row)) {
			safe_places[id] = (net_coop_place_type){s.room, s.x, s.direction, s.curr_col, s.curr_row};
		}
	}
}

// Finds a safe place next to a living teammate. Repeated calls go through all teammates.
static bool find_teammate_place(net_coop_place_type* place) {
	static int last_id = 0;
	for (int i = 1; i <= NET_MAX_PLAYERS; ++i) {
		int id = (last_id + i) % NET_MAX_PLAYERS;
		net_state_type state;
		if (!get_teammate(id, &state) || !state.alive || !is_safe_place(&safe_places[id])) continue;
		last_id = id;
		*place = safe_places[id];
		return true;
	}
	return false;
}

void net_coop_place_kid(const net_coop_place_type* place) {
	loadkid();
	Char.charid = charid_0_kid;
	Char.room = place->room;
	Char.x = place->x;
	Char.direction = place->direction;
	Char.curr_col = place->curr_col;
	Char.curr_row = place->curr_row;
	Char.y = y_land[Char.curr_row + 1];
	Char.fall_x = Char.fall_y = 0;
	Char.repeat = 0;
	Char.sword = sword_0_sheathed;
	Char.alive = -1;
	seqtbl_offset_char(seq_2_stand);
	play_seq();
	savekid();

	is_screaming = 0;
	knock = 0;
	is_feather_fall = 0;
	offguard = 0;
	droppedout = 0;
	holding_sword = 0;
	grab_timer = 0;
	resurrect_time = 0;
	if (upside_down) {
		upside_down = 0;
		need_full_redraw = 1;
	}
	clear_coll_rooms();
	clear_saved_ctrl();
}

static void put_kid_at(const net_coop_place_type* place) {
	bool same_room = place->room == drawn_room;
	stop_sounds();
	if (!same_room) {
		Kid.room = place->room; // net_coop_leave_room() looks at the destination
		if (!net_coop_leave_room()) leave_guard();
	}
	net_coop_place_kid(place);
	if (same_room) {
		need_full_redraw = 1;
	} else {
		next_room = place->room;
		check_the_end(); // enters the room
	}
}

void net_coop_put_kid_at(const net_coop_place_type* place) {
	put_kid_at(place);
}

static void respawn(void) {
	net_coop_place_type place = safe_places[net_get_my_id()];
	if (!is_safe_place(&place) && !find_teammate_place(&place)) {
		place.room = level.start_room;
		place.curr_col = level.start_pos % SCREEN_TILECOUNTX;
		place.curr_row = level.start_pos / SCREEN_TILECOUNTX;
		place.x = (byte)(x_bump[place.curr_col + FIRST_ONSCREEN_COLUMN] + TILE_SIZEX);
		place.direction = level.start_dir;
	}
	dead_frames = 0;
	put_kid_at(&place);
	hitp_curr = hitp_max;
	hitp_delta = 0;
	draw_kid_hp(hitp_curr, hitp_max);
	erase_bottom_text(1);
}

bool net_coop_join_teammate(void) {
	if (!net_coop_active()) return false;
	if (net_is_deathmatch()) net_dm_give_up();
	else want_teammate = true; // done in the next tick, because now we are in the middle of a frame
	return true;
}

static void go_to_teammate(void) {
	net_coop_place_type place;
	want_teammate = false;
	if (next_level != current_level) return;
	if (!find_teammate_place(&place)) {
		net_game_show_message("", "NO TEAMMATE IN A SAFE PLACE");
		return;
	}
	put_kid_at(&place);
	if (dead_frames > 0 || hitp_curr == 0) {
		dead_frames = 0;
		hitp_curr = hitp_max;
		hitp_delta = 0;
		draw_kid_hp(hitp_curr, hitp_max);
		erase_bottom_text(1);
	}
}

void net_coop_leave_level(void) {
	Kid.room = 0; // net_coop_leave_room() looks at the destination
	if (!net_coop_leave_room()) leave_guard();
	want_teammate = false;
	dead_frames = 0;
}

void net_coop_come_back(bool heal) {
	net_coop_place_type place;
	if (!find_teammate_place(&place)) {
		respawn();
		return;
	}
	put_kid_at(&place);
	if (heal || hitp_curr == 0) hitp_curr = hitp_max;
	hitp_delta = 0;
	draw_kid_hp(hitp_curr, hitp_max);
}

// ---- Receiving ----

static void redraw_tile(int room, int tilepos) {
	trob.room = (byte)room;
	trob.tilepos = (byte)tilepos;
	redraw_height = 63;
	redraw_tile_height();
}

void net_coop_set_tile(int room, int tilepos, int tile, int modifier) {
	get_room_address(room);
	curr_room_tiles[tilepos] = (byte)tile;
	curr_room_modif[tilepos] = (byte)modifier;
	redraw_tile(room, tilepos);
	if (room == drawn_room && (tile & 0x1F) == tiles_10_potion) start_anim_potion((short)room, (short)tilepos);
}

const level_type* net_coop_get_original_level(void) {
	return &original_level;
}

static void go_to_next_level(int new_level, int player) {
	if (new_level != current_level + 1 || next_level != current_level) return;
	next_level = (word)new_level;
	next_level_sent = true;
	stop_sounds();
	if (custom->tbl_seamless_exit[current_level] >= 0) {
		seamless = 1;
	} else if (is_sound_on) {
		play_sound(current_level == custom->mirror_level ? sound_32_shadow_music : sound_41_end_level_music);
	}
	net_log("%s found the exit of level %d", net_get_player_name(player), current_level);
	net_game_show_message(net_get_player_name(player), " FOUND THE EXIT");
}

static void apply_event(const net_event_type* event) {
	const byte* data = event->data;
	int room = data[0];
	int tilepos = data[1];
	if (event->type >= NET_DM_FIRST_EVENT) {
		// Unlike changes in the level, these events have answers, which must be sent.
		int saved_count = quiet_count;
		quiet_count = 0;
		if (net_is_deathmatch()) net_dm_apply_event(event);
		quiet_count = saved_count;
		return;
	}
	if (net_is_deathmatch() && event->type > EV_TILE) return; // only what happens to the tiles is the same
	bool has_room = event->type <= EV_GUARD_PARRIED;
	bool has_tile = event->type <= EV_SPIKE || event->type == EV_TILE;
	if (has_room && (room < 1 || room > ROOMCOUNT)) return;
	if (has_tile && tilepos >= 30) return;
	if (has_room) {
		get_room_address(room);
		curr_room = (short)room;
		curr_tilepos = (byte)tilepos;
	}

	switch (event->type) {
		case EV_BUTTON:
			if (data[2] != tiles_6_closer && data[2] != tiles_15_opener && data[2] != tiles_14_debris) return;
			trigger_button(room == drawn_room, data[2], data[3]);
			break;
		case EV_LOOSE_FLOOR:
			if (get_curr_tile(curr_tilepos) == tiles_11_loose) make_loose_fall(data[2]);
			break;
		case EV_SPIKE:
			if (room == drawn_room && get_curr_tile(curr_tilepos) == tiles_2_spike) start_anim_spike((short)room, (short)tilepos);
			break;
		case EV_CHOMPERS:
			if (room == drawn_room && data[1] < 3) {
				char_type saved_char = Char;
				Char.room = (byte)room;
				Char.curr_row = (sbyte)data[1];
				start_chompers();
				Char = saved_char;
			}
			break;
		case EV_TILE:
			net_coop_set_tile(room, tilepos, data[2], data[3]);
			break;
		case EV_GUARD_SAVED: {
			int i = room - 1;
			if (room == drawn_room) return; // here we know better
			if (data[5] != 0 && !valid_sequence(data[4] | data[5] << 8)) return;
			if ((data[7] & 0x0F) > 7 || (data[2] != (byte)dir_0_right && data[2] != (byte)dir_FF_left)) {
				if (data[1] < 30) return;
			}
			level.guards_tile[i] = data[1];
			level.guards_dir[i] = data[2];
			level.guards_x[i] = data[3];
			level.guards_seq_lo[i] = data[4];
			level.guards_seq_hi[i] = data[5];
			level.guards_skill[i] = data[6];
			level.guards_color[i] = data[7];
			break;
		}
		case EV_GUARD_HIT:
			if (simulates_guard_of(room)) guard_was_hit();
			break;
		case EV_GUARD_PARRIED:
			if (simulates_guard_of(room) && Guard.alive < 0) {
				loadshad();
				seqtbl_offset_char(seq_69_attack_was_parried);
				play_seq();
				saveshad();
			}
			break;
		case EV_NEXT_LEVEL:
			go_to_next_level(data[0], event->player);
			break;
		case EV_SWORD:
			if (have_sword) return;
			have_sword = (word)-1;
			play_sound(sound_37_victory);
			flash_color = color_14_brightyellow;
			flash_time = 8;
			net_game_show_message(net_get_player_name(event->player), " FOUND A SWORD FOR ALL");
			break;
		case EV_UNITED:
			if (united_with_shadow) return;
			flash_color = color_15_brightwhite;
			flash_time = 18;
			add_life();
			hitp_curr = hitp_max; // do_delta_hp() has already been called in this frame
			united_with_shadow = 42;
			if (!guard_is_remote && Guard.direction != dir_56_none && Guard.charid == charid_1_shadow) net_coop_remove_guard();
			break;
		case EV_JAFFAR_DIED:
			if (leveldoor_open != 0) return;
			leveldoor_open = 2;
			is_show_time = 1;
			flash_color = color_15_brightwhite;
			flash_time = custom->jaffar_victory_flash_time;
			play_sound(sound_43_victory_Jaffar);
			break;
		case EV_GAME_END:
			net_game_end_match(60); // a dedicated server doesn't watch the ending
			net_end_race();
			end_sequence(); // doesn't return
			break;
	}
}

// ---- Snapshots ----

typedef struct snapshot_type {
	word level_frames;
	short rem_min;
	word rem_tick;
	byte leveldoor_open; // 0: closed, 1: open, 2: Jaffar is dead
	byte have_sword;
	byte fg[720];
	byte bg[720];
	byte guards[7][ROOMCOUNT];
	byte trobs_count;
	trob_type trobs[TROBS_MAX];
	net_dm_status_type deathmatch;
} snapshot_type;
SDL_COMPILE_TIME_ASSERT(snapshot_size, sizeof(snapshot_type) <= NET_SNAPSHOT_MAX);

static byte* const guard_arrays[7] = {level.guards_tile, level.guards_dir, level.guards_x, level.guards_seq_lo,
	level.guards_skill, level.guards_seq_hi, level.guards_color};

static void send_snapshot(void) {
	static net_snapshot_type packet;
	static snapshot_type s;
	s.level_frames = (word)MIN(level_frames, 0xFFFF);
	s.rem_min = rem_min;
	s.rem_tick = rem_tick;
	s.leveldoor_open = leveldoor_open == 0 ? 0 : leveldoor_open == 2 ? 2 : 1;
	s.have_sword = have_sword != 0;
	memcpy(s.fg, level.fg, sizeof(s.fg));
	memcpy(s.bg, level.bg, sizeof(s.bg));
	for (int i = 0; i < 7; ++i) memcpy(s.guards[i], guard_arrays[i], ROOMCOUNT);
	s.trobs_count = (byte)trobs_count;
	memcpy(s.trobs, trobs, sizeof(s.trobs));
	if (net_is_deathmatch()) net_dm_get_status(&s.deathmatch);
	packet.level = (byte)current_level;
	packet.size = sizeof(s);
	memcpy(packet.data, &s, sizeof(s));
	net_send_snapshot(&packet);
}

static void apply_door(const snapshot_type* s, int index, int tolerance) {
	int mine = level.bg[index];
	int theirs = s->bg[index];
	if (mine == theirs || mine == 0xFF) return; // 0xFF: open forever
	if (theirs != 0xFF && ABS(mine - theirs) <= tolerance) return;
	int room = index / 30 + 1;
	int tilepos = index % 30;
	level.bg[index] = (byte)theirs;
	for (int i = 0; i < s->trobs_count; ++i) {
		if (s->trobs[i].room == room && s->trobs[i].tilepos == tilepos) add_trob((byte)room, (byte)tilepos, s->trobs[i].type);
	}
	need_full_redraw = 1;
}

static void apply_snapshot(const snapshot_type* s) {
	if (s->trobs_count > TROBS_MAX) return;
	for (int i = 0; i < 720; ++i) {
		if (level.fg[i] == s->fg[i]) {
			int type = level.fg[i] & 0x1F;
			if (type == tiles_4_gate) apply_door(s, i, GATE_TOLERANCE);
			else if (type == tiles_16_level_door_left) apply_door(s, i, GATE_TOLERANCE / 2);
		} else if (s->fg[i] != original_level.fg[i]) {
			// If the host still has the original tile, it is the host who is behind.
			level.fg[i] = s->fg[i];
			level.bg[i] = s->bg[i];
			need_full_redraw = 1;
		}
	}
	if (net_is_deathmatch()) {
		net_dm_set_status(&s->deathmatch);
		return;
	}
	for (int room = 1; room <= ROOMCOUNT; ++room) {
		if (room == drawn_room || net_coop_teammate_in_room(room)) continue;
		int seq = s->guards[3][room - 1] | s->guards[5][room - 1] << 8;
		if (seq > 0xFF && !valid_sequence(seq)) continue;
		if ((s->guards[6][room - 1] & 0x0F) > 7) continue;
		for (int i = 0; i < 7; ++i) guard_arrays[i][room - 1] = s->guards[i][room - 1];
	}
	if (leveldoor_open == 0) leveldoor_open = s->leveldoor_open;
	if (s->have_sword && !have_sword) have_sword = (word)-1;
	int my_ticks = (rem_min - 1) * 720 + rem_tick;
	int host_ticks = (s->rem_min - 1) * 720 + s->rem_tick;
	if (ABS(my_ticks - host_ticks) > 24 && s->rem_min != 0 && s->rem_tick <= 720) {
		rem_min = s->rem_min;
		rem_tick = s->rem_tick;
	}
	if (check_if_late && s->level_frames > LATE_FRAMES + level_frames) want_teammate = true;
	check_if_late = false;
}

// ---- Every frame ----

void net_coop_level_loaded(void) {
	level_ready = current_level > 0 && current_level < 15 && !demo_mode;
#ifdef USE_REPLAY
	if (recording || replaying) level_ready = false;
#endif
	level_frames = 0;
	dead_frames = 0;
	next_level_sent = false;
	want_teammate = false;
	check_if_late = net_get_my_id() > 0;
	guard_is_remote = false;
	is_swapped = false;
	bool deathmatch = net_coop_active() && net_is_deathmatch();
	if (deathmatch) net_dm_before_level();
	original_level = level;
	memset(safe_places, 0, sizeof(safe_places));
	if (!net_coop_active()) return;
	if (deathmatch) {
		net_dm_level_loaded();
		return;
	}
	if (hitp_curr == 0) hitp_curr = hitp_max; // died just before going to the next level without a pause
	net_set_race_level(current_level);
}

void net_coop_tick(void) {
	++level_frames;
	net_event_type event;
	net_coop_quiet(true);
	while (net_take_event(current_level, &event)) apply_event(&event);
	net_coop_quiet(false);
	static net_snapshot_type packet;
	if (net_take_snapshot(&packet) && packet.level == current_level && packet.size == sizeof(snapshot_type)) {
		static snapshot_type snapshot;
		memcpy(&snapshot, packet.data, sizeof(snapshot));
		apply_snapshot(&snapshot);
	}

	if (net_is_deathmatch()) {
		net_dm_tick();
		return;
	}
	if (net_spec_active()) {
		remember_safe_places();
		want_teammate = false;
		return;
	}
	sync_guard();
	remember_safe_places();
	if (Kid.alive >= 0) {
		if (dead_frames == 0) net_game_show_message("", "YOU WILL BE BACK IN 3 SECONDS");
		if (++dead_frames > RESPAWN_FRAMES && next_level == current_level) respawn();
	} else {
		dead_frames = 0;
	}
	if (want_teammate) go_to_teammate();

	if (next_level != current_level && !next_level_sent) {
		// Two players may have reached the exit at the same time: never skip a level.
		if (next_level > current_level + 1) next_level = current_level + 1;
		next_level_sent = true;
		SEND(EV_NEXT_LEVEL, (byte)next_level);
	}
	if (next_level > current_level + 1) next_level = current_level + 1;
}

void net_coop_fill_state(net_state_type* state) {
	if (state->room == 0) { // fell out of the level
		state->room = (byte)drawn_room;
		state->y = 250;
	}
	if (net_is_deathmatch()) {
		net_dm_fill_state(state);
		return;
	}
	net_coop_fill_guard(state);
}

void net_coop_fill_guard(net_state_type* state) {
	state->has_guard = simulates_guard_of(Kid.room == 0 ? drawn_room : Kid.room);
	if (!state->has_guard) return;
	state->guard = (net_guard_type){
		.charid = Guard.charid, .x = Guard.x, .y = Guard.y, .frame = Guard.frame, .action = Guard.action,
		.sword = Guard.sword, .repeat = Guard.repeat, .direction = Guard.direction, .curr_col = Guard.curr_col,
		.curr_row = Guard.curr_row, .fall_x = Guard.fall_x, .fall_y = Guard.fall_y, .alive = Guard.alive < 0,
		.hp = (byte)guardhp_curr, .max_hp = (byte)guardhp_max, .color = (byte)curr_guard_color,
		.skill = (byte)guard_skill, .seq = Guard.curr_seq,
	};
}

void net_coop_after_send(void) {
	if (net_get_my_id() == 0 && level_frames % SNAPSHOT_FRAMES == 0) send_snapshot();
}
