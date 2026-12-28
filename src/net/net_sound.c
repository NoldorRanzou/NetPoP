/*
NetPoP: sounds of the player we are watching, in the replays and for the spectators.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).

The game plays the sounds while it moves the Prince, but here nobody moves him: we only receive how he looks in each frame.
So the sounds are found out from what has changed since the previous frame. Nothing else is sent or recorded, and old replays have sound too.
*/
#include "../common.h"
#include "net.h"
#include "net_sound.h"

#define MAX_LOST_FRAMES 4 // with a longer gap, it is not the same movement
#define SCREAM_SPEED 31   // as in do_fall()
#define DEATH_MUSIC_FRAMES 8

static net_state_type previous[NET_MAX_PLAYERS];
static bool has_previous[NET_MAX_PLAYERS];
static int previous_target = -1;
static bool is_falling_loudly;
static bool is_hard_bump;
static int potion; // the one that this player is drinking, or has in front
static int dead_frames;

void net_sound_forget(void) {
	memset(has_previous, 0, sizeof(has_previous));
	previous_target = -1;
	is_falling_loudly = is_hard_bump = false;
	potion = 0;
	dead_frames = 0;
}

static bool entered(const net_state_type* old, const net_state_type* new, int frame) {
	return new->frame == frame && old->frame != frame;
}

static bool is_drinking(int frame) {
	return frame >= frame_191_drink && frame <= frame_205_drink;
}

static bool is_in_air(int action) {
	return action == actions_3_in_midair || action == actions_4_in_freefall;
}

// ---- The Prince ----

static bool is_step(const net_state_type* old, const net_state_type* new) {
	static const byte frames[] = { // the ones that come after SND_FOOTSTEP in seqtbl.c
		frame_9_run, frame_13_run, frame_27_standing_jump_12, frame_30_standing_jump_15, frame_34_start_run_jump_1,
		frame_38_start_run_jump_5, frame_54_runturn, frame_56_runturn, frame_217_exit_stairs_1, frame_221_exit_stairs_5,
		frame_224_exit_stairs_8, frame_227_exit_stairs_11,
	};
	int lost = (byte)(new->tick - old->tick) - 1;
	for (int i = 0; i < COUNT(frames); ++i) {
		if (entered(old, new, frames[i])) return true;
		if (lost > 0 && old->frame < frames[i] && new->frame > frames[i] && new->frame - old->frame <= lost + 1) return true;
	}
	if (entered(old, new, frame_7_run) && old->frame >= frame_39_start_run_jump_6 && old->frame <= frame_44_running_jump_5) return true;
	if (entered(old, new, frame_116_stand_up_from_crouch_7) && old->frame == frame_86_test_foot) return true;
	return is_hard_bump && (entered(old, new, frame_107_fall_land_1) || entered(old, new, frame_109_crouch));
}

static bool is_bump(const net_state_type* old, const net_state_type* new) {
	if (new->action != actions_5_bumped) return false;
	if (entered(old, new, frame_50_turn)) return old->frame != frame_49_turn && old->frame != frame_118_stand_up_from_crouch_9;
	return entered(old, new, frame_102_start_fall_1) || entered(old, new, frame_160_fighting);
}

static bool is_grab(const net_state_type* old, const net_state_type* new) {
	if (is_in_air(old->action)) return entered(old, new, frame_80_jumphang) || entered(old, new, frame_91_hanging_5);
	// While jumping. After jumping up, it comes from frame 80.
	return entered(old, new, frame_91_hanging_5) && old->frame >= frame_16_standing_jump_1 && old->frame <= frame_44_running_jump_5;
}

static void listen_fall(const net_state_type* old, const net_state_type* new) {
	if (!is_in_air(new->action)) {
		is_falling_loudly = false;
		if (!is_in_air(old->action) || !new->alive) return;
		if (entered(old, new, frame_107_fall_land_1) || new->sword == sword_2_drawn) play_sound(sound_17_soft_land);
		else if (entered(old, new, frame_108_fall_land_2)) play_sound(sound_16_medium_land);
		return;
	}
	int frames = MAX((byte)(new->tick - old->tick), 1);
	int distance = new->y - old->y;
	if (new->room != old->room && distance < 0) distance += 3 * TILE_SIZEY; // to the room below
	if (new->action == actions_4_in_freefall && !is_falling_loudly && distance / frames >= SCREAM_SPEED) {
		is_falling_loudly = true;
		play_sound(sound_1_falling);
	}
}

static int find_potion(const net_state_type* state) {
	int step = state->direction == dir_0_right ? 1 : -1;
	for (int i = 0; i < 2; ++i) {
		int col = state->curr_col + step * i;
		if (col < 0 || col >= SCREEN_TILECOUNTX || state->curr_row < 0 || state->curr_row > 2) continue;
		int tile = (state->room - 1) * 30 + state->curr_row * SCREEN_TILECOUNTX + col;
		if ((level.fg[tile] & 0x1F) == tiles_10_potion) return level.bg[tile] >> 3;
	}
	return 0;
}

static void listen_potion(const net_state_type* old, const net_state_type* new) {
	if (!is_drinking(new->frame) && !is_drinking(old->frame)) {
		int seen = find_potion(new);
		if (seen != 0) potion = seen;
		return;
	}
	if (entered(old, new, frame_198_drink) && old->frame == frame_197_drink) play_sound(sound_18_drink);
	bool is_effect = (new->effects & ~old->effects & ~NET_EFFECT_SHIELD) != 0 || ((new->effects & ~old->effects) != 0 && old->frame == frame_205_drink);
	if (new->max_hp > old->max_hp || is_effect) {
		stop_sounds();
		play_sound(sound_30_big_potion);
	} else if (new->hp > old->hp) {
		stop_sounds();
		play_sound(sound_33_small_potion);
	}
	if (old->frame != frame_205_drink || new->frame == frame_205_drink) return;
	if (potion == 3) { // slow fall
		stop_sounds();
		play_sound(sound_39_low_weight);
	} else if (potion == 4 && net_is_deathmatch()) {
		stop_sounds();
		play_sound(sound_30_big_potion);
	}
	potion = 0;
}

static void listen_death(const net_state_type* new) {
	if (new->alive) {
		dead_frames = 0;
		return;
	}
	if (net_shares_level() || new->level == 15) return; // no music there
	if (dead_frames < DEATH_MUSIC_FRAMES) {
		if (++dead_frames == DEATH_MUSIC_FRAMES) play_sound(new->sword == sword_2_drawn ? sound_28_death_in_fight : sound_24_death_regular);
	}
}

static void listen_player(const net_state_type* old, const net_state_type* new) {
	if (is_step(old, new)) play_sound(sound_23_footstep);
	if (is_bump(old, new)) play_sound(sound_8_bumped);
	if (entered(old, new, frame_102_start_fall_1)) is_hard_bump = new->action == actions_5_bumped;
	else if (new->frame != frame_107_fall_land_1 && new->frame != frame_108_fall_land_2) is_hard_bump = false;
	if (is_grab(old, new)) play_sound(sound_9_grab);
	listen_fall(old, new);
	listen_potion(old, new);
	listen_death(new);

	if (entered(old, new, frame_207_draw_1)) play_sound(sound_19_draw_sword);
	if (entered(old, new, frame_229_found_sword)) play_sound(sound_37_victory);
	if (entered(old, new, frame_154_poking)) play_sound(sound_11_sword_moving);
	if (entered(old, new, frame_167_blocked)) play_sound(sound_10_sword_vs_sword);

	if (entered(old, new, frame_177_spiked)) play_sound(sound_48_spiked);
	else if (entered(old, new, frame_178_chomped)) play_sound(sound_46_chomped);
	else if (entered(old, new, frame_185_dead) && is_in_air(old->action)) play_sound(sound_0_fell_to_death);
	else if (new->hp < old->hp && old->alive && !is_in_air(old->action) && new->frame != frame_185_dead &&
			new->frame != frame_177_spiked && new->frame != frame_178_chomped && new->frame != frame_108_fall_land_2 && new->frame != frame_109_crouch) {
		play_sound(sound_13_kid_hurt);
	}

	if (entered(old, new, frame_224_exit_stairs_8) && !net_shares_level() && new->level != 13 && new->level != 15) { // net_coop.c does it
		play_sound(new->level == custom->mirror_level ? sound_32_shadow_music : sound_41_end_level_music);
	}
}

// Deathmatch: the rest of the players of the room. In the other modes, the guards are in net_coop.c.
static void listen_opponent(const net_state_type* old, const net_state_type* new) {
	if (new->hp < old->hp && old->alive) play_sound(sound_12_guard_hurt);
	if (entered(old, new, frame_167_blocked)) play_sound(sound_10_sword_vs_sword);
}

// ---- The room ----

static void listen_gate(int old, int new) {
	if (new > old) {
		if (new >= 188 && old < 188) play_sound(sound_7_gate_stop);
		else if (new < 188 && new >> 3 != old >> 3) play_sound(sound_5_gate_opening);
	} else if (old - new > 12) {
		if (new == 0) play_sound(sound_6_gate_closing_fast);
	} else if (new == 0) {
		play_sound(sound_7_gate_stop);
	} else if (new < 188 && (new + 1) >> 2 != (old + 1) >> 2) {
		play_sound(sound_4_gate_closing);
	}
}

static void listen_tile(int old_tile, int old, int tile, int new) {
	if (old_tile != tile) {
		if (tile == tiles_14_debris) play_sound(sound_2_tile_crashing);
		return;
	}
	if (old == new) return;
	switch (tile) {
		case tiles_4_gate:
			listen_gate(old, new);
			break;
		case tiles_16_level_door_left:
			if (new > old) play_sound(sound_15_leveldoor_sliding);
			else if (new == 0) play_sound(sound_14_leveldoor_closing);
			break;
		case tiles_2_spike:
			if (old == 0 && new != 0xFF) play_sound(sound_49_spikes);
			break;
		case tiles_18_chomper:
			if ((old & 0x7F) != 2 && (new & 0x7F) == 2) play_sound(sound_47_chomper);
			break;
		case tiles_11_loose:
			if (new != 0) play_sound(sound_20_loose_shake_1 + prandom(2));
			break;
	}
}

static bool is_on_button(const net_state_type* state) {
	if (is_in_air(state->action) || state->action == actions_2_hang_climb || state->action == actions_6_hang_straight) return false;
	if (state->frame >= frame_19_standing_jump_4 && state->frame <= frame_25_standing_jump_10) return false;
	if (state->frame >= frame_39_start_run_jump_6 && state->frame <= frame_42_running_jump_3) return false;
	if (state->curr_col < 0 || state->curr_col >= SCREEN_TILECOUNTX || state->curr_row < 0 || state->curr_row > 2) return false;
	int tile = state->view_fg[state->curr_row * SCREEN_TILECOUNTX + state->curr_col] & 0x1F;
	return tile == tiles_15_opener || tile == tiles_6_closer;
}

// Race: the tiles move in the game of that player. In the other modes, they move in ours.
static void listen_room(const net_state_type* old, const net_state_type* new) {
	if (net_shares_level() || old->room != new->room || !old->has_view || !new->has_view) return;
	for (int i = 0; i < NET_ROOM_TILES; ++i) {
		listen_tile(old->view_fg[i] & 0x1F, old->view_bg[i], new->view_fg[i] & 0x1F, new->view_bg[i]);
	}
	if (is_on_button(new) && !(is_on_button(old) && old->curr_col == new->curr_col && old->curr_row == new->curr_row)) {
		play_sound(sound_3_button_pressed);
	}
}

// ----

void net_sound_play(int target) {
	if (target != previous_target) {
		net_sound_forget();
		previous_target = target;
	}
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		net_state_type state;
		if (!net_player_exists(id) || net_is_spectator(id) || !net_get_player(id, &state) || state.room < 1 || state.room > 24) {
			has_previous[id] = false;
			continue;
		}
		const net_state_type* old = &previous[id];
		byte frames = (byte)(state.tick - old->tick);
		if (has_previous[id] && frames == 0) continue; // nothing new, or paused
		if (has_previous[id] && frames <= MAX_LOST_FRAMES && old->level == state.level) {
			if (id == target) {
				listen_player(old, &state);
				listen_room(old, &state);
			} else if (net_is_deathmatch() && state.room == drawn_room && old->room == state.room) {
				listen_opponent(old, &state);
			}
		}
		previous[id] = state;
		has_previous[id] = true;
	}
}
