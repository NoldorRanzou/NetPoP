/*
NetPoP: table of the race, with the level, the place and the wins of each player.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#include "net_race.h"
#include "net.h"
#include "net_browser.h"
#include "net_cli.h"
#include "net_game.h"
#include "net_spec.h"

#define CONFIRM_MS 5000
#define KEY_HELD_MS 300

static Uint32 asked_time = 0; // when the host was asked to press the key again

static bool is_racing(void) {
	return net_get_my_id() >= 0 && net_get_race(NULL) && !net_shares_level();
}

static bool has_finished(int id) {
	net_standing_type s;
	return net_get_standing(id, &s) && s.done_level == NET_GAME_END;
}

static bool is_somebody_racing(bool count_me) {
	for (int id = 0; id < NET_MAX_SEATS; ++id) {
		if (!count_me && id == net_get_my_id()) continue;
		net_standing_type s;
		if (net_get_standing(id, &s) && !net_is_spectator(id) && s.done_level != NET_GAME_END) return true;
	}
	return false;
}

static bool is_race_over(void) {
	bool somebody_finished = false;
	for (int id = 0; id < NET_MAX_SEATS; ++id) somebody_finished |= has_finished(id);
	return somebody_finished && !is_somebody_racing(true);
}

static bool was_asked(void) {
	return asked_time != 0 && SDL_GetTicks() - asked_time < CONFIRM_MS;
}

bool net_race_have_i_finished(void) {
	return is_racing() && has_finished(net_get_my_id());
}

bool net_race_is_asking(void) {
	return is_racing() && was_asked();
}

bool net_race_shows_table(void) {
	if (!is_racing()) return false;
	bool wants_it = (key_states[SDL_SCANCODE_TAB] & KEYSTATE_HELD) != 0 || is_race_over();
	if (start_level >= 0) return wants_it && !is_cutscene && !is_ending_sequence;
	if (!net_browser_is_shown() || net_browser_hides_chat() || net_browser_is_room_screen()) return false;
	return wants_it || has_finished(net_get_my_id());
}

bool net_race_may_start(void) {
	static Uint32 last_key_time = 0;
	if (!is_racing()) return true;
	if (net_config.mode != NET_MODE_HOST) return !has_finished(net_get_my_id());
	if (!is_somebody_racing(false)) return true;
	// A new race starts for the whole room: ask first. A key that is held down doesn't count twice.
	Uint32 now = MAX(SDL_GetTicks(), 1);
	bool is_held = last_key_time != 0 && now - last_key_time < KEY_HELD_MS;
	last_key_time = now;
	if (is_held) return false;
	if (was_asked()) {
		asked_time = 0;
		return true;
	}
	asked_time = now;
	return false;
}

// Returns true if "a" goes before "b" in the table.
static bool is_ahead(const net_standing_type* a, const net_standing_type* b) {
	bool a_finished = a->done_level == NET_GAME_END;
	bool b_finished = b->done_level == NET_GAME_END;
	if (a_finished != b_finished) return a_finished;
	if (!a_finished && a->level != b->level) return a->level > b->level;
	if (a->done_level != b->done_level) return a->done_level > b->done_level;
	return a->done_level != 0 && a->done_place < b->done_place;
}

static const char* get_footer(void) {
	if (net_is_playing_demo()) return "";
	if (is_race_over()) return net_host_is_dedicated() ? "NEXT RACE SOON" : start_level < 0 ? "PRESS A KEY: BACK TO THE LOBBY" : "";
	return start_level < 0 ? "THE OTHERS ARE STILL RACING" : "";
}

// Called by draw_overlay(), with overlay_surface as the target.
void net_race_draw_table(rect_type* drawn_rect) {
	int order[NET_MAX_SEATS];
	net_standing_type standings[NET_MAX_SEATS];
	int count = 0;
	for (int id = 0; id < NET_MAX_SEATS; ++id) {
		if (!net_get_standing(id, &standings[id])) continue;
		if (net_is_spectator(id) && standings[id].done_level != NET_GAME_END) continue;
		int i = count++;
		for (; i > 0 && is_ahead(&standings[id], &standings[order[i - 1]]); --i) order[i] = order[i - 1];
		order[i] = id;
	}
	const char* footer = get_footer();
	char text[48];
	bool pings = net_game_knows_pings();
	short half_ping = pings ? PING_COLUMN_WIDTH / 2 : 0;
	rect_type box = {30, (short)(45 - half_ping), (short)(30 + 24 + 12 * count + (footer[0] != '\0' ? 14 : 0)), (short)(275 + half_ping)};
	draw_rect_with_alpha(&box, color_0_black, 192);
	rect_type line = {(short)(box.top + 5), (short)(box.left + 8), (short)(box.top + 15), (short)(box.right - 8)};
	show_text_with_color(&line, halign_center, valign_top, is_race_over() ? "RACE RESULTS" : "RACE", color_14_brightyellow);
	if (pings) {
		show_text_with_color(&line, halign_right, valign_top, "PING", color_8_darkgray);
		line.right -= PING_COLUMN_WIDTH;
	}
	show_text_with_color(&line, halign_right, valign_top, "WINS", color_8_darkgray);
	line.top += 3;
	line.bottom += 3;
	for (int i = 0; i < count; ++i) {
		int id = order[i];
		const net_standing_type* s = &standings[id];
		line.top += 12;
		line.bottom += 12;
		int color = id == net_get_my_id() ? color_15_brightwhite : color_7_lightgray;
		snprintf(text, sizeof(text), "%d", i + 1);
		show_text_with_color(&line, halign_left, valign_top, text, color);
		rect_type sample = {(short)(line.top + 1), (short)(line.left + 14), (short)(line.top + 7), (short)(line.left + 20)};
		net_game_draw_color_sample(&sample, id);
		rect_type name = line;
		name.left += 26;
		name.right -= 88;
		net_game_copy_name(text, 17, net_game_get_name(id));
		for (int length = (int)strlen(text); length > 0 && get_line_width(text, length) > name.right - name.left; ) text[--length] = '\0';
		show_text_with_color(&name, halign_left, valign_top, text, color);
		rect_type result = line;
		result.right -= 34;
		if (s->done_level == NET_GAME_END) snprintf(text, sizeof(text), "%d:%02d", s->seconds / 60, s->seconds % 60);
		else snprintf(text, sizeof(text), "LEVEL %d", MIN(s->level, 12)); // the last ones are parts of level 12
		show_text_with_color(&result, halign_right, valign_top, text, s->done_level == NET_GAME_END ? color_10_brightgreen : color);
		snprintf(text, sizeof(text), "%d", s->wins);
		show_text_with_color(&line, halign_right, valign_top, text, color);
		if (pings) {
			rect_type ping = line;
			ping.right += PING_COLUMN_WIDTH;
			net_game_draw_ping(&ping, id);
		}
	}
	if (footer[0] != '\0') {
		line.right = (short)(box.right - 8);
		line.top += 15;
		line.bottom += 15;
		show_text_with_color(&line, halign_center, valign_top, footer, color_14_brightyellow);
	}
	*drawn_rect = box;
}
