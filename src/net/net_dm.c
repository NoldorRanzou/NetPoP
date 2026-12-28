/*
NetPoP: deathmatch. Players fight against each other in a shared level.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#include "../common.h"
#include "net_cli.h"
#include "net_coop.h"
#include "net_dm.h"
#include "net_game.h"
#include "net_spec.h"

// Durations in frames: the game runs at 12 frames per second.
#define SECONDS(n) ((n) * 12)
#define SHIELD_FRAMES SECONDS(10)
#define SHADOW_FRAMES SECONDS(15)
#define FEATHER_FRAMES SECONDS(19)
#define INVERT_FRAMES SECONDS(10)
#define CREDIT_FRAMES SECONDS(3)       // a fall counts for whoever has hit us in this time
#define MATCH_OVER_FRAMES SECONDS(10)
#define LIFE_POTION_FACTOR 3           // the extra life takes longer than the other potions to come back
#define TILE_FRAMES SECONDS(30)        // floors come back after this long
#define NOBODY 0xFF
#define CHANGED_TEAM 0xFE              // like a killer, but nobody wins or loses anything
#define TEAM_KEY_DELAY_MS 2000

enum {
	EV_STRIKE = NET_DM_FIRST_EVENT, // room, x, row, direction, frame, is strong
	EV_PARRIED,   // attacker
	EV_STRONG_HIT, // attacker: their strength is used up
	EV_DIED,      // killer
	EV_INVERT,
	EV_MATCH_OVER, // winner
};

enum { POTION_LIFE = 2, POTION_FEATHER, POTION_INVERT, POTION_POISON, POTION_OPEN, POTION_STRENGTH, POTION_SHIELD, POTION_SHADOW };

static int scores[NET_MAX_PLAYERS];
static int team_scores[2]; // these include the players who have left
static net_match_type rules;
static bool match_over;
static int winner;
static int match_over_frames;
static bool restart_wanted = false;

static net_coop_place_type spawns[ROOMCOUNT + 1];
static int spawn_count;
static int last_spawn;

static int dead_frames;
static int spawn_shield, shield, shadow, feather, invert;
static bool is_strong;
static int attacker, attacked_frames; // the last player who has hit us
static int last_strike_frame;
static int parried_frames[NET_MAX_PLAYERS];
static int opponent; // the player that the game sees as the guard
static bool give_up, must_spawn, died_while_away;
static word tile_frames[720];
static int my_team;
static bool changed_team;

bool net_dm_active(void) {
	return net_is_deathmatch() && net_coop_active();
}

static bool get_opponent(int id, net_state_type* state) {
	return id != net_get_my_id() && net_get_player(id, state) && state->level == current_level;
}

static bool is_teammate(int id) {
	return net_has_teams() && net_get_team(id) == net_get_team(net_get_my_id());
}

#define SEND(type, ...) do { \
	const byte data_[] = {__VA_ARGS__}; \
	net_coop_send(type, sizeof(data_), data_); \
} while (0)

// ---- Spawn points ----

static void add_spawn(int room, int tilepos, int direction) {
	int col = tilepos % SCREEN_TILECOUNTX;
	int row = tilepos / SCREEN_TILECOUNTX;
	if (spawn_count >= COUNT(spawns) || !net_coop_is_safe_tile(room, col, row)) return;
	spawns[spawn_count++] = (net_coop_place_type){
		.room = (byte)room, .x = (byte)(x_bump[col + FIRST_ONSCREEN_COLUMN] + TILE_SIZEX),
		.direction = (sbyte)direction, .curr_col = (sbyte)col, .curr_row = (sbyte)row,
	};
}

static void find_spawns(void) {
	spawn_count = 0;
	for (int i = 0; i < ROOMCOUNT; ++i) {
		if (level.guards_tile[i] < 30) add_spawn(i + 1, level.guards_tile[i], level.guards_dir[i] == 0 ? dir_0_right : dir_FF_left);
	}
	if (spawn_count >= 2) return;
	// Not made for this mode: use the starting place and the first safe tile of each room.
	add_spawn(level.start_room, level.start_pos, level.start_dir == 0 ? dir_0_right : dir_FF_left);
	for (int room = 1; room <= ROOMCOUNT && spawn_count < COUNT(spawns); ++room) {
		int old_count = spawn_count;
		for (int tilepos = 0; tilepos < 30 && spawn_count == old_count; ++tilepos) add_spawn(room, tilepos, dir_0_right);
	}
}

// Prefers rooms far away from the other players.
static const net_coop_place_type* choose_spawn(void) {
	int best = 0;
	int best_value = -1;
	for (int i = 0; i < spawn_count; ++i) {
		const link_type* links = &level.roomlinks[spawns[i].room - 1];
		int value = 2000;
		for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
			net_state_type state;
			if (is_teammate(id) || !get_opponent(id, &state) || !state.alive) continue;
			if (state.room == spawns[i].room) value = 0;
			else if (state.room == links->left || state.room == links->right || state.room == links->up || state.room == links->down) value = MIN(value, 1000);
		}
		if (i == last_spawn) value /= 2;
		value += prandom(99);
		if (value > best_value) {
			best_value = value;
			best = i;
		}
	}
	last_spawn = best;
	return &spawns[best];
}

static void clear_effects(void) {
	shield = shadow = feather = invert = 0;
	is_feather_fall = 0;
	is_strong = false;
	attacked_frames = 0;
	give_up = false;
}

static void draw_my_hp(void) {
	const rect_type hp_rect = {194, 0, 200, 7 * 10};
	draw_rect(&hp_rect, color_0_black); // the maximum may be lower than before
	draw_kid_hp(hitp_curr, hitp_max);
}

static void spawn(bool full_health) {
	if (spawn_count > 0) net_coop_put_kid_at(choose_spawn());
	clear_effects();
	spawn_shield = SECONDS(rules.shield);
	dead_frames = 0;
	if (full_health) {
		hitp_max = hitp_curr = (word)rules.health;
	}
	hitp_delta = 0;
	draw_my_hp();
	erase_bottom_text(1);
}

// ---- Match ----

static bool is_in_room(int id) {
	return id == net_get_my_id() || net_player_exists(id);
}

static bool is_playing(int id) {
	return is_in_room(id) && !net_is_spectator(id);
}

static void log_scores(void) {
	if (net_has_teams()) net_log("Red team: %d, blue team: %d", team_scores[0], team_scores[1]);
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		if (is_playing(id)) net_log("%s: %d", net_game_get_name(id), scores[id]);
	}
}

static void end_match(int who) {
	if (match_over) return;
	match_over = true;
	match_over_frames = 0;
	winner = who;
	if (who == NOBODY) net_log("The match ends in a draw");
	else if (who >= NET_TEAM_WINNER) net_log("The %s team wins the match", who - NET_TEAM_WINNER == NET_TEAM_RED ? "red" : "blue");
	else net_log("%s wins the match", net_game_get_name(who));
	log_scores();
	if (who == NOBODY) {
		net_game_show_message("", "THE MATCH ENDS IN A DRAW");
	} else if (who >= NET_TEAM_WINNER) {
		net_game_show_message(net_dm_get_team_name(who - NET_TEAM_WINNER), " TEAM WINS THE MATCH");
	} else {
		net_game_show_message(net_game_get_name(who), " WINS THE MATCH");
	}
	int me = net_spec_active() ? net_spec_get_target() : net_get_my_id();
	if (me >= 0 && (who == me || (net_has_teams() && who == NET_TEAM_WINNER + net_get_team(me)))) play_sound(sound_41_end_level_music);
}

static void host_end_match(int who) {
	if (match_over) return;
	SEND(EV_MATCH_OVER, (byte)who);
	end_match(who);
	if (who >= NET_TEAM_WINNER && who != NOBODY) net_add_win(-1, who - NET_TEAM_WINNER);
	else if (who != NOBODY) net_add_win(who, 0);
}

static bool is_valid_winner(int who) {
	return who < NET_MAX_PLAYERS || who == NET_TEAM_WINNER + NET_TEAM_RED || who == NET_TEAM_WINNER + NET_TEAM_BLUE;
}

static void host_time_is_up(void) {
	if (net_has_teams()) {
		int difference = team_scores[0] - team_scores[1];
		host_end_match(difference == 0 ? NOBODY : NET_TEAM_WINNER + (difference > 0 ? NET_TEAM_RED : NET_TEAM_BLUE));
		return;
	}
	int best = NOBODY;
	bool is_draw = false;
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		if (!is_playing(id)) continue;
		if (best == NOBODY || scores[id] > scores[best]) {
			best = id;
			is_draw = false;
		} else if (scores[id] == scores[best]) {
			is_draw = true;
		}
	}
	host_end_match(is_draw ? NOBODY : best);
}

static void add_score(int id, int points) {
	scores[id] += points;
	if (net_has_teams()) team_scores[net_get_team(id) - NET_TEAM_RED] += points;
}

static void apply_death(int victim, int killer) {
	if (match_over) return;
	char text[48];
	char victim_name[11];
	net_game_copy_name(victim_name, sizeof(victim_name), net_game_get_name(victim));
	if (killer < NET_MAX_PLAYERS && killer != victim && is_in_room(killer)) {
		add_score(killer, 1);
		net_log("%s killed %s (%d)", net_game_get_name(killer), net_game_get_name(victim), scores[killer]);
		snprintf(text, sizeof(text), " KILLED %s", victim_name);
		net_game_show_message(net_game_get_name(killer), text);
		if (killer == net_get_my_id() || killer == net_spec_get_target()) play_sound(sound_37_victory);
		if (net_get_my_id() == 0 && rules.kills > 0) {
			int team = net_get_team(killer);
			if (net_has_teams() && team_scores[team - NET_TEAM_RED] >= rules.kills) host_end_match(NET_TEAM_WINNER + team);
			if (!net_has_teams() && scores[killer] >= rules.kills) host_end_match(killer);
		}
	} else if (killer != CHANGED_TEAM || !net_has_teams()) { // there is already a notice about the change of team
		if (rules.suicide) add_score(victim, -1);
		net_log("%s died alone (%d)", net_game_get_name(victim), scores[victim]);
		net_game_show_message(net_game_get_name(victim), " DIED ALONE");
	}
}

static void report_my_death(void) {
	int killer = attacked_frames > 0 ? attacker : changed_team ? CHANGED_TEAM : NOBODY;
	attacked_frames = 0;
	changed_team = false;
	SEND(EV_DIED, (byte)killer);
	apply_death(net_get_my_id(), killer);
}

// The clock follows the one of the network, and never gets to zero: the original game would end.
static void sync_clock(void) {
	net_race_type race;
	if (!net_get_race(&race) || race.minutes <= 0) return; // no limit
	int left = (race.minutes - 1) * 720 + race.ticks;
	int mine = (rem_min - 1) * 720 + rem_tick;
	if (net_get_my_id() == 0 && left <= SECONDS(1)) host_time_is_up();
	if (ABS(left - mine) > SECONDS(1)) mine = left;
	if (mine < SECONDS(2)) mine = SECONDS(2);
	rem_min = (short)(mine / 720 + 1);
	rem_tick = (word)(mine % 720);
	if (rem_tick == 0) rem_tick = 1;
	if (match_over) is_show_time = 0;
}

static bool is_somebody_near(int room, int col) {
	if (Kid.room == room && ABS(Kid.curr_col - col) <= 1) return true;
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		net_state_type state;
		if (get_opponent(id, &state) && state.room == room && ABS(state.curr_col - col) <= 1) return true;
	}
	return false;
}

// Host: potions and floors come back after a while, so the arena never runs out of them.
static void host_restore_tiles(void) {
	const level_type* original = net_coop_get_original_level();
	for (int i = 0; i < 720; ++i) {
		if (level.fg[i] == original->fg[i]) {
			tile_frames[i] = 0;
			continue;
		}
		bool is_potion = (original->fg[i] & 0x1F) == tiles_10_potion;
		if (is_potion && rules.potion_time == 0) continue;
		int limit = !is_potion ? TILE_FRAMES : SECONDS(rules.potion_time) * ((original->bg[i] >> 3) == POTION_LIFE ? LIFE_POTION_FACTOR : 1);
		if (++tile_frames[i] < limit) continue;
		int room = i / 30 + 1;
		int tilepos = i % 30;
		if (!is_potion && is_somebody_near(room, tilepos % SCREEN_TILECOUNTX)) continue;
		net_coop_set_tile(room, tilepos, original->fg[i], original->bg[i]);
		net_coop_tile_changed(room, tilepos);
	}
}

// ---- Fighting ----

// Shows the nearest opponent to the game as the guard of the room.
static void choose_opponent(void) {
	int best = -1;
	int best_distance = 0;
	net_state_type best_state = {0};
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		net_state_type state;
		if (is_teammate(id) || !get_opponent(id, &state) || !state.alive || state.room != drawn_room || Kid.room != drawn_room) continue;
		// The Prince must not react to somebody the player can hardly see.
		if ((state.effects & NET_EFFECT_SHADOW) && state.sword != sword_2_drawn) continue;
		int distance = ABS(state.x - Kid.x) + (state.curr_row == Kid.curr_row ? 0 : 1000);
		if (id == opponent) distance -= 10; // don't change all the time
		if (best < 0 || distance < best_distance) {
			best = id;
			best_distance = distance;
			best_state = state;
		}
	}
	if (best < 0) {
		if (Guard.direction != dir_56_none) net_coop_remove_guard();
		opponent = -1;
		return;
	}
	net_guard_type guard = {
		.charid = charid_2_guard, .x = best_state.x, .y = best_state.y, .frame = best_state.frame,
		.action = best_state.action, .sword = best_state.sword, .direction = best_state.direction,
		.curr_col = best_state.curr_col, .curr_row = best_state.curr_row, .alive = true,
		.hp = best_state.hp, .max_hp = best_state.max_hp, .color = 1,
	};
	net_coop_show_guard(&guard, best != opponent || Guard.direction == dir_56_none);
	opponent = best;
}

static void send_my_strike(void) {
	bool is_strike = Kid.alive < 0 && Kid.sword == sword_2_drawn &&
		(Kid.frame == frame_153_strike_3 || Kid.frame == frame_154_poking);
	int frame = is_strike ? Kid.frame : 0;
	if (is_strike && frame != last_strike_frame && Kid.room != 0) {
		spawn_shield = 0; // no attacking from behind it
		if (shadow > 0) { // the same
			shadow = 0;
			net_game_show_message("", "THE SHADOW IS GONE");
		}
		SEND(EV_STRIKE, Kid.room, Kid.x, (byte)Kid.curr_row, (byte)Kid.direction, (byte)frame, is_strong);
	}
	last_strike_frame = frame;
}

static bool can_be_hit(void) {
	if (net_spec_active() || match_over || Kid.alive >= 0 || hitp_curr == 0 || Kid.room != drawn_room || must_spawn) return false;
	switch (Kid.action) {
		case actions_2_hang_climb:
		case actions_3_in_midair:
		case actions_4_in_freefall:
		case actions_6_hang_straight:
			return false;
		default:
			return true;
	}
}

static void get_hurt(int from, bool strong) {
	short saved_delta = hitp_delta;
	attacker = from;
	attacked_frames = CREDIT_FRAMES;
	if (strong) {
		SEND(EV_STRONG_HIT, (byte)from);
		if (hitp_curr > 1) --hitp_curr;
	}
	hitp_delta = 0;
	loadkid_and_opp();
	if (!rules.unarmed) Char.sword = sword_2_drawn; // otherwise, a single hit would kill
	hurt_by_sword();
	savekid();
	offguard = 0;
	hitp_curr = MIN(MAX(hitp_curr + hitp_delta, 0), hitp_max);
	hitp_delta += saved_delta; // only used for drawing from here on
	if (hitp_delta == 0) hitp_delta = -1;
}

// Somebody has thrust their sword: does it reach us?
static void receive_strike(int from, const byte* data) {
	if (is_teammate(from) || !can_be_hit() || shadow > 0 || data[0] != Kid.room || (sbyte)data[2] != Kid.curr_row || parried_frames[from] > 0) return;
	if (data[4] != frame_153_strike_3 && data[4] != frame_154_poking) return;
	const char_type saved_char = Char, saved_opp = Opp;
	memset(&Char, 0, sizeof(Char));
	Char.charid = charid_0_kid;
	Char.room = data[0];
	Char.x = data[1];
	Char.curr_row = (sbyte)data[2];
	Char.direction = data[3] == 0 ? dir_0_right : dir_FF_left;
	Char.frame = data[4];
	Char.sword = sword_2_drawn;
	Char.alive = -1;
	Opp = Kid;
	check_hurting(); // the rules of the original game
	bool was_parried = Char.curr_seq != 0;
	bool was_hit = Opp.action == actions_99_hurt;
	if (was_parried) Kid.frame = Opp.frame;
	Char = saved_char;
	Opp = saved_opp;
	if (was_hit && (shield > 0 || spawn_shield > 0)) {
		play_sound(sound_10_sword_vs_sword);
		was_parried = true;
	} else if (was_hit) {
		get_hurt(from, data[5] != 0);
	}
	if (was_parried) {
		parried_frames[from] = 6; // the same strike has more frames
		SEND(EV_PARRIED, (byte)from);
	}
}

static void my_strike_was_parried(void) {
	if (Kid.alive >= 0 || Kid.sword != sword_2_drawn || Kid.frame < frame_151_strike_1 || Kid.frame > frame_156_guy_8) return;
	loadkid();
	seqtbl_offset_char(seq_69_attack_was_parried);
	play_seq();
	savekid();
}

void net_dm_apply_event(const net_event_type* event) {
	const byte* data = event->data;
	int me = net_get_my_id();
	switch (event->type) {
		case EV_STRIKE:
			receive_strike(event->player, data);
			break;
		case EV_PARRIED:
			if (data[0] == me) my_strike_was_parried();
			break;
		case EV_STRONG_HIT:
			if (data[0] == me) is_strong = false;
			break;
		case EV_DIED:
			apply_death(event->player, data[0]);
			break;
		case EV_INVERT:
			if (Kid.alive >= 0 || match_over || net_spec_active() || is_teammate(event->player)) return;
			invert = INVERT_FRAMES;
			net_game_show_message(net_game_get_name(event->player), " TURNED YOU UPSIDE DOWN");
			break;
		case EV_MATCH_OVER:
			if (event->player == 0) end_match(is_valid_winner(data[0]) ? data[0] : NOBODY);
			break;
	}
}

// ---- Potions ----

static void potion_effect(int color, const char* text) {
	stop_sounds();
	play_sound(sound_30_big_potion);
	flash_color = (word)color;
	flash_time = 4;
	net_game_show_message("", text);
}

bool net_dm_drink(int potion) {
	if (!net_dm_active()) return false;
	switch (potion) {
		case POTION_FEATHER:
			feather_fall();
			feather = FEATHER_FRAMES;
			return true;
		case POTION_INVERT:
			potion_effect(color_15_brightwhite, net_has_teams() ? "THE OTHER TEAM IS UPSIDE DOWN" : "THE OTHERS ARE UPSIDE DOWN");
			net_coop_send(EV_INVERT, 0, NULL);
			return true;
		case POTION_POISON:
			return shield > 0; // the shield also protects from this
		case POTION_STRENGTH:
			potion_effect(color_14_brightyellow, "STRENGTH: DOUBLE NEXT HIT");
			is_strong = true;
			return true;
		case POTION_SHIELD:
			potion_effect(color_11_brightcyan, "SHIELD FOR 10 SECONDS");
			shield = SHIELD_FRAMES;
			return true;
		case POTION_SHADOW:
			potion_effect(color_13_brightmagenta, "UNTOUCHABLE FOR 15 SECONDS");
			shadow = SHADOW_FRAMES;
			return true;
		default:
			return false;
	}
}

bool net_dm_is_untouchable(void) {
	return net_dm_active() && !net_spec_active() && shadow > 0;
}

bool net_dm_controls_feather(void) {
	if (!net_dm_active()) return false;
	is_feather_fall = feather > 0;
	return true;
}

static void count_down(int* frames) {
	if (*frames > 0) --*frames;
}

static void update_effects(void) {
	count_down(&spawn_shield);
	count_down(&shield);
	count_down(&shadow);
	count_down(&feather);
	count_down(&invert);
	count_down(&attacked_frames);
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) count_down(&parried_frames[id]);
	if ((invert > 0) != (upside_down != 0)) toggle_upside();
}

// ---- Drawing ----

static int get_look(int effects, int sword, bool is_me) {
	if ((effects & NET_EFFECT_SHIELD) && SDL_GetTicks() / 170 % 3 == 0) return NET_LOOK_SHIELD; // blinks
	if (effects & NET_EFFECT_SHADOW) return is_me || sword == sword_2_drawn ? NET_LOOK_HALF : NET_LOOK_FAINT;
	return 0;
}

static int get_my_effects(void) {
	return (shield > 0 || spawn_shield > 0 ? NET_EFFECT_SHIELD : 0) | (is_strong ? NET_EFFECT_STRENGTH : 0) |
		(shadow > 0 ? NET_EFFECT_SHADOW : 0);
}

int net_dm_get_kid_look(void) {
	return net_dm_active() ? get_look(get_my_effects(), Kid.sword, true) : 0;
}

int net_dm_get_player_look(int id, const net_state_type* state) {
	return net_dm_active() ? get_look(state->effects, state->sword, net_spec_active() || is_teammate(id)) : 0;
}

bool net_dm_shows_scores(void) {
	if (!net_dm_active() || is_cutscene) return false;
	return match_over || Kid.alive >= 0 || (key_states[SDL_SCANCODE_TAB] & KEYSTATE_HELD) != 0;
}

// ---- Status ----

void net_dm_get_status(net_dm_status_type* status) {
	memset(status, 0, sizeof(*status));
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) status->scores[id] = (int16_t)scores[id];
	for (int i = 0; i < 2; ++i) status->team_scores[i] = (int16_t)team_scores[i];
	status->is_over = match_over;
	status->winner = (byte)winner;
}

void net_dm_set_status(const net_dm_status_type* status) {
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) scores[id] = status->scores[id];
	for (int i = 0; i < 2; ++i) team_scores[i] = status->team_scores[i];
	if (status->is_over) end_match(is_valid_winner(status->winner) ? status->winner : NOBODY);
}

void net_dm_fill_state(net_state_type* state) {
	state->effects = (byte)get_my_effects();
}

// ---- Events of the game ----

static bool is_potion_allowed(int potion) {
	switch (rules.potions) {
		case NET_POTIONS_NONE:     return false;
		case NET_POTIONS_HEALING:  return potion == 1 || potion == POTION_LIFE || potion == POTION_OPEN;
		case NET_POTIONS_ORIGINAL: return potion < POTION_STRENGTH;
		default:                   return true;
	}
}

void net_dm_before_level(void) {
	net_race_type race;
	rules = net_get_race(&race) ? race.match : net_config.match;
	for (int i = 0; i < 720; ++i) {
		if ((level.fg[i] & 0x1F) != tiles_10_potion || is_potion_allowed(level.bg[i] >> 3)) continue;
		level.fg[i] = tiles_1_floor;
		level.bg[i] = 0;
	}
	find_spawns();
	memset(level.guards_tile, 0xFF, sizeof(level.guards_tile));
}

void net_dm_level_loaded(void) {
	memset(scores, 0, sizeof(scores));
	memset(team_scores, 0, sizeof(team_scores));
	my_team = net_get_team(net_get_my_id());
	changed_team = false;
	memset(tile_frames, 0, sizeof(tile_frames));
	memset(parried_frames, 0, sizeof(parried_frames));
	match_over = restart_wanted = false;
	match_over_frames = 0;
	winner = NOBODY;
	opponent = -1;
	last_strike_frame = 0;
	must_spawn = died_while_away = false;
	clear_effects();
	spawn_shield = SECONDS(rules.shield);
	dead_frames = 0;
	have_sword = (word)-1;
	need_level1_music = 0;
	hitp_max = hitp_curr = (word)rules.health;
	if (spawn_count > 0) {
		last_spawn = net_get_my_id() % spawn_count;
		net_coop_place_kid(&spawns[last_spawn]);
	}
}

void net_dm_give_up(void) {
	give_up = true; // done in the next tick, because now we are in the middle of a frame
}

void net_dm_leave(void) {
	bool is_dead = Kid.alive >= 0 || hitp_curr == 0;
	if ((is_dead && dead_frames == 0) || (!is_dead && attacked_frames > 0)) {
		report_my_death(); // watching is not a way to escape
		is_dead = true;
	}
	died_while_away = is_dead;
	clear_effects();
	net_coop_forget_guard();
	opponent = -1;
}

void net_dm_come_back(void) {
	my_team = net_get_team(net_get_my_id());
	must_spawn = true;
}

const char* net_dm_get_team_name(int team) {
	return team == NET_TEAM_RED ? "RED" : team == NET_TEAM_BLUE ? "BLUE" : "AUTO";
}

bool net_dm_key(int key) {
	static Uint32 last_time = 0;
	if (key != SDL_SCANCODE_F7 || !net_has_teams() || net_is_playing_demo()) return false;
	if (last_time != 0 && SDL_GetTicks() - last_time < TEAM_KEY_DELAY_MS) return true;
	last_time = MAX(SDL_GetTicks(), 1);
	int team = net_get_team(net_get_my_id()) == NET_TEAM_RED ? NET_TEAM_BLUE : NET_TEAM_RED;
	net_set_team(team);
	if (net_spec_active()) net_game_show_message("YOUR TEAM: ", net_dm_get_team_name(team));
	return true;
}

// Whoever changes their team comes back as after dying, in another place.
static void check_my_team(void) {
	int team = net_get_team(net_get_my_id());
	if (team == my_team) return;
	my_team = team;
	if (Kid.alive >= 0 || hitp_curr == 0 || match_over) return;
	changed_team = true;
	give_up = true;
}

bool net_dm_take_restart(void) {
	bool result = restart_wanted;
	restart_wanted = false;
	return result;
}

// What goes on even if the local player is only watching.
static void keep_match(void) {
	sync_clock();
	if (net_get_my_id() != 0) return;
	host_restore_tiles();
	if (match_over && ++match_over_frames == MATCH_OVER_FRAMES) restart_wanted = true;
}

void net_dm_tick(void) {
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		if (!is_in_room(id)) scores[id] = 0;
	}
	if (net_spec_active()) {
		keep_match();
		return;
	}
	if (next_level != current_level) { // there is nowhere to go through the exit
		next_level = current_level;
		must_spawn = true;
	}
	update_effects();
	check_my_team();

	if (Kid.alive >= 0 || hitp_curr == 0) {
		if (dead_frames == 0 && !died_while_away) {
			report_my_death();
			clear_effects();
		}
		if (++dead_frames > SECONDS(rules.respawn) && !match_over) must_spawn = true;
	} else {
		dead_frames = 0;
		if (give_up && !match_over) {
			hitp_curr = 0;
			hitp_delta = -1;
			loadkid();
			seqtbl_offset_char(seq_85_stabbed_to_death);
			play_seq();
			savekid();
		}
	}
	give_up = false;
	if (must_spawn) {
		spawn(died_while_away || Kid.alive >= 0 || hitp_curr == 0);
		must_spawn = died_while_away = false;
	}

	send_my_strike();
	choose_opponent();
	keep_match();
}

// Draws the scoreboard. Called by draw_overlay(), with overlay_surface as the target.
void net_dm_draw_scores(rect_type* drawn_rect) {
	bool teams = net_has_teams();
	int order[NET_MAX_PLAYERS];
	int count = 0;
	for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
		if (!is_playing(id)) continue;
		int i = count++;
		// With teams, first the red ones.
		int value = scores[id] - 10000 * net_get_team(id);
		for (; i > 0 && scores[order[i - 1]] - 10000 * net_get_team(order[i - 1]) < value; --i) order[i] = order[i - 1];
		order[i] = id;
	}
	char text[48];
	bool pings = net_game_knows_pings();
	short half_ping = pings ? PING_COLUMN_WIDTH / 2 : 0;
	rect_type box = {30, (short)(50 - half_ping), (short)(30 + 22 + 12 * count + (teams ? 14 : 0) + 11), (short)(270 + half_ping)};
	draw_rect_with_alpha(&box, color_0_black, 176);
	rect_type line = {(short)(box.top + 5), (short)(box.left + 8), (short)(box.top + 15), (short)(box.right - 8)};
	char next_map[NET_MAP_NAME_SIZE];
	net_game_copy_name(next_map, sizeof(next_map), net_get_next_map());
	if (match_over && next_map[0] != '\0') snprintf(text, sizeof(text), "NEXT MAP: %s", next_map);
	else if (match_over) snprintf(text, sizeof(text), "NEXT MATCH SOON");
	else if (rules.kills > 0) snprintf(text, sizeof(text), "FIRST TO %d", rules.kills);
	else snprintf(text, sizeof(text), "%s", teams ? "TEAM DEATHMATCH" : "DEATHMATCH");
	show_text_with_color(&line, halign_center, valign_top, text, color_14_brightyellow);
	line.top += 3;
	line.bottom += 3;
	if (teams) {
		line.top += 11;
		line.bottom += 11;
		snprintf(text, sizeof(text), "RED %d", team_scores[0]);
		show_text_with_color(&line, halign_left, valign_top, text, color_12_brightred);
		snprintf(text, sizeof(text), "BLUE %d", team_scores[1]);
		show_text_with_color(&line, halign_right, valign_top, text, color_9_brightblue);
		snprintf(text, sizeof(text), "WINS %d - %d", net_get_team_wins(NET_TEAM_RED), net_get_team_wins(NET_TEAM_BLUE));
		show_text_with_color(&line, halign_center, valign_top, text, color_7_lightgray);
		line.top += 3;
		line.bottom += 3;
	}
	line.top += 11;
	line.bottom += 11;
	if (pings) {
		show_text_with_color(&line, halign_right, valign_top, "PING", color_8_darkgray);
		line.right -= PING_COLUMN_WIDTH;
	}
	rect_type points = line;
	points.right -= 34;
	show_text_with_color(&points, halign_right, valign_top, "KILLS", color_8_darkgray);
	show_text_with_color(&line, halign_right, valign_top, "WINS", color_8_darkgray);
	for (int i = 0; i < count; ++i) {
		int id = order[i];
		line.top += 12;
		line.bottom += 12;
		rect_type name = line;
		rect_type sample = {(short)(line.top + 1), line.left, (short)(line.top + 7), (short)(line.left + 6)};
		net_game_draw_color_sample(&sample, id);
		name.left += 12;
		name.right -= 60;
		net_game_copy_name(text, 17, net_game_get_name(id));
		int color = id == net_get_my_id() ? color_15_brightwhite : color_7_lightgray;
		show_text_with_color(&name, halign_left, valign_top, text, color);
		points = line;
		points.right -= 34;
		snprintf(text, sizeof(text), "%d", scores[id]);
		show_text_with_color(&points, halign_right, valign_top, text, color);
		net_standing_type standing = {0};
		net_get_standing(id, &standing);
		snprintf(text, sizeof(text), "%d", standing.wins);
		show_text_with_color(&line, halign_right, valign_top, text, color);
		if (pings) {
			rect_type ping = line;
			ping.right += PING_COLUMN_WIDTH;
			net_game_draw_ping(&ping, id);
		}
	}
	*drawn_rect = box;
}
