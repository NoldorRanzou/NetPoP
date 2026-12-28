/*
NetPoP: messages on the screen: who comes and goes, and the chat.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
*/
#include "../common.h"
#include "net.h"
#include "net_browser.h"
#include "net_dm.h"
#include "net_race.h"
#include "net_chat.h"
#include "net_cli.h"
#include "net_dm.h"
#include "net_game.h"
#include "net_pad.h"

#define LINE_COUNT 6
#define LINE_HEIGHT 8
#define LINE_WIDTH 300
#define SHOW_MS 8000
#define NO_SAMPLE -1

typedef struct line_type {
	char text[80];
	int color;
	int sample; // the player whose color goes before the text, or NO_SAMPLE
	Uint32 time;
} line_type;

static line_type lines[LINE_COUNT]; // the last one is the newest
static int line_count = 0;

static void add_line(const char* text, int length, int color, int sample) {
	if (line_count == LINE_COUNT) memmove(&lines[0], &lines[1], --line_count * sizeof(lines[0]));
	line_type* line = &lines[line_count++];
	snprintf(line->text, sizeof(line->text), "%.*s", length, text);
	line->color = color;
	line->sample = sample;
	line->time = SDL_GetTicks();
}

// Splits the text between words if it doesn't fit in a line. The small font must be selected.
static void add_text(const char* source, int color, int sample) {
	char text[NET_CHAT_SIZE + 48];
	net_game_copy_name(text, sizeof(text), source);
	const char* start = text;
	while (*start != '\0') {
		int length = (int)strlen(start);
		while (length > 1 && (length >= (int)sizeof(lines[0].text) || get_line_width(start, length) > LINE_WIDTH)) --length;
		if (start[length] != '\0') {
			int space = length;
			while (space > length / 2 && start[space] != ' ') --space;
			if (start[space] == ' ') length = space;
		}
		add_line(start, length, color, sample);
		start += length;
		while (*start == ' ') ++start;
		sample = NO_SAMPLE;
	}
}

static void add_notice(const net_notice_type* notice) {
	char text[NET_CHAT_SIZE + 48];
	char name[17];
	net_game_copy_name(name, sizeof(name), notice->name);
	int color = color_14_brightyellow;
	switch (notice->kind) {
		case NET_NOTICE_WELCOME:
			if (net_is_playing_demo()) {
				snprintf(text, sizeof(text), "REPLAY OF %s", notice->text);
				add_text(text, color, NO_SAMPLE);
				if (net_pad_is_used()) snprintf(text, sizeof(text), "DOWN, UP: 10 SECONDS   A: STOP   RB, LB: FASTER, SLOWER   LEFT, RIGHT: PLAYER   Y: AUTOMATIC CAMERA   B: EXIT");
				else snprintf(text, sizeof(text), "DOWN, UP: 10 SECONDS   SPACE: STOP   F, S: FASTER, SLOWER   LEFT, RIGHT: PLAYER   C: AUTOMATIC CAMERA   ESC: EXIT");
				break;
			}
			snprintf(text, sizeof(text), "WELCOME TO %s", notice->text);
			add_text(text, color, NO_SAMPLE);
			snprintf(text, sizeof(text), "T: CHAT%s", net_has_teams() ? "   Y: ONLY FOR YOUR TEAM   F7: CHANGE YOUR TEAM" : "");
			color = color_7_lightgray;
			break;
		case NET_NOTICE_TEXT:
			net_game_copy_name(text, NET_CHAT_SIZE, notice->text);
			break;
		case NET_NOTICE_MAP: {
			char map[NET_MAP_NAME_SIZE];
			net_game_copy_name(map, sizeof(map), notice->text);
			snprintf(text, sizeof(text), "MAP: %s", map);
			break;
		}
		case NET_NOTICE_CLOSED:
			snprintf(text, sizeof(text), "YOU ARE NO LONGER IN THE ROOM: IT HAS CLOSED OR THE CONNECTION WAS LOST");
			break;
		case NET_NOTICE_JOINED:
			if (notice->spectator || notice->team == 0) snprintf(text, sizeof(text), "%s JOINED%s", name, notice->spectator ? " TO WATCH" : "");
			else snprintf(text, sizeof(text), "%s JOINED (%s TEAM)", name, net_dm_get_team_name(notice->team));
			break;
		case NET_NOTICE_LEFT:
			snprintf(text, sizeof(text), "%s LEFT", name);
			break;
		case NET_NOTICE_LOST:
			snprintf(text, sizeof(text), "%s LOST THE CONNECTION", name);
			break;
		case NET_NOTICE_WATCHES:
			snprintf(text, sizeof(text), "%s IS WATCHING NOW", name);
			break;
		case NET_NOTICE_PLAYS:
			snprintf(text, sizeof(text), "%s IS PLAYING NOW", name);
			break;
		case NET_NOTICE_RENAMED: {
			char new_name[17];
			net_game_copy_name(new_name, sizeof(new_name), notice->text);
			snprintf(text, sizeof(text), "%s IS NOW %s", name, new_name);
			break;
		}
		case NET_NOTICE_TEAM:
			snprintf(text, sizeof(text), "%s IS IN THE %s TEAM NOW", name, net_dm_get_team_name(notice->team));
			break;
		case NET_NOTICE_CHAT:
		case NET_NOTICE_TEAM_CHAT: {
			bool to_team = notice->kind == NET_NOTICE_TEAM_CHAT;
			snprintf(text, sizeof(text), "%s%s: %s", !to_team ? "" : notice->spectator ? "(SPECTATORS) " : "(TEAM) ", name, notice->text);
			add_text(text, to_team ? color_10_brightgreen : color_15_brightwhite, notice->spectator ? NO_SAMPLE : notice->id);
			return;
		}
	}
	add_text(text, color, NO_SAMPLE);
}

void net_chat_add(const char* text, int color) {
	font_type* saved_font = textstate.ptr_font;
	textstate.ptr_font = &hc_small_font;
	add_text(text, color, NO_SAMPLE);
	textstate.ptr_font = saved_font;
}

static void draw_box(const rect_type* box, int alpha, const char* text, int color, int sample) {
	draw_rect_with_alpha(box, color_0_black, (byte)alpha);
	if (sample != NO_SAMPLE) {
		const rect_type sample_rect = {(short)(box->top + 1), 2, (short)(box->top + 6), 7};
		net_game_draw_color_sample(&sample_rect, sample);
	}
	const rect_type rect = {(short)(box->top + 1), sample != NO_SAMPLE ? 10 : 3, box->bottom, 320};
	show_text_with_color(&rect, halign_left, valign_top, text, color);
}

// If it is too long, only the end is shown.
static void draw_typed(const char* typed, bool to_team, int top) {
	char text[NET_CHAT_SIZE + 2];
	net_game_copy_name(text, NET_CHAT_SIZE, typed);
	strcat(text, "_");
	bool is_spectator = net_is_spectator(net_get_my_id());
	const char* label = !to_team ? "SAY:" : is_spectator ? "SAY TO SPECTATORS:" : "SAY TO YOUR TEAM:";
	int left = 8 + get_line_width(label, (int)strlen(label));
	const char* visible = text;
	while (get_line_width(visible, (int)strlen(visible)) > 316 - left) ++visible;
	const rect_type box = {(short)top, 0, (short)(top + 10), 320};
	draw_rect_with_alpha(&box, color_1_blue, 255);
	const rect_type label_rect = {(short)(top + 2), 3, box.bottom, 320};
	show_text_with_color(&label_rect, halign_left, valign_top, label, to_team ? color_10_brightgreen : color_14_brightyellow);
	const rect_type text_rect = {(short)(top + 2), (short)left, box.bottom, 320};
	show_text_with_color(&text_rect, halign_left, valign_top, visible, color_15_brightwhite);
}

bool net_chat_draw(rect_type* drawn_rect) {
	font_type* saved_font = textstate.ptr_font;
	textstate.ptr_font = &hc_small_font;
	net_notice_type notice;
	while (net_take_notice(&notice)) add_notice(&notice);

	bool to_team = false;
	const char* typed = net_browser_get_chat(&to_team);
	bool in_room_screen = net_browser_is_room_screen();
	int first = line_count;
	// While typing, the last messages can be read again.
	while (first > 0 && (typed != NULL || in_room_screen || SDL_GetTicks() - lines[first - 1].time < SHOW_MS)) --first;
	bool is_shown = typed != NULL || first < line_count;
	if (is_shown) {
		// While playing, at the top, under the line that spectators have there. On the title, under its texts.
		bool at_bottom = typed == NULL && !in_room_screen && (net_dm_shows_scores() || net_race_shows_table()); // not over the table
		int top = at_bottom ? 189 - LINE_COUNT * LINE_HEIGHT : in_room_screen ? 176 - 11 - LINE_COUNT * LINE_HEIGHT : net_browser_is_shown() ? 35 : 11;
		const rect_type area = {(short)(typed != NULL && !in_room_screen ? 0 : top), 0, (short)(top + LINE_COUNT * LINE_HEIGHT + (in_room_screen ? 11 : 0)), 320};
		draw_rect_with_alpha(&area, color_0_black, 0);
		if (typed != NULL) draw_typed(typed, to_team, in_room_screen ? area.bottom - 10 : 0);
		for (int i = first; i < line_count; ++i) {
			const line_type* line = &lines[i];
			int y = top + (i - first + (at_bottom ? LINE_COUNT - (line_count - first) : 0)) * LINE_HEIGHT;
			int width = get_line_width(line->text, (int)strlen(line->text)) + (line->sample != NO_SAMPLE ? 13 : 6);
			const rect_type box = {(short)y, 0, (short)(y + LINE_HEIGHT), (short)MIN(width, 320)};
			draw_box(&box, in_room_screen ? 255 : 160, line->text, line->color, line->sample);
		}
		*drawn_rect = area;
	}
	textstate.ptr_font = saved_font;
	return is_shown;
}
